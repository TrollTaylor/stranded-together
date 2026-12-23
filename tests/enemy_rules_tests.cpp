// Enemy sync P1a (native/mod/enemy_rules.hpp): the schedule, the pose slots, the interpolation, the band, entry, the lease (and
// the cutscene hold), the lock-free entity set, the enemy shots' gate, the damage policy and the fingerprint gate. No game.
#include <limits>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "config_values.hpp"
#include "enemy_rules.hpp"

using namespace st;
using namespace st::erules;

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

void TestClasses() {
    CHECK(ClassOf(10, 250) == Class::near10);
    CHECK(ClassOf(250, 250) == Class::near10);
    CHECK(ClassOf(251, 250) == Class::mid2);
    CHECK(ClassOf(1000, 250) == Class::mid2);
    CHECK(ClassOf(1001, 250) == Class::far02);
    CHECK(ClassOf(-1, 250) == Class::far02);
    CHECK(PeriodOf(Class::near10) == 100 && PeriodOf(Class::mid2) == 500 && PeriodOf(Class::far02) == 5000);
    CHECK(FreshMs(Class::near10) == 300 && FreshMs(Class::mid2) == 1500);
}

void TestSchedule() {
    // 150 enemies: 10 near, 40 mid, 100 far
    std::vector<Cand> c;
    for (unsigned i = 0; i < 150; ++i) c.push_back(Cand{0x2000u | (i + 1), i < 10 ? 50.0 + i : i < 50 ? 400.0 + i : 2000.0 + i});
    Schedule s;
    std::vector<double> first(150, -1), lastsent(150, -1), maxgap(150, 0);
    unsigned out[64];
    unsigned max_tick = 0;
    for (double t = 0; t <= 20000; t += 33) {
        const unsigned n = s.Pick(c.data(), 150, t, 250, out, 64);
        if (n > max_tick) max_tick = n;
        for (unsigned k = 0; k < n; ++k) {
            const unsigned i = out[k];
            if (first[i] < 0) first[i] = t;
            if (lastsent[i] >= 0 && t - lastsent[i] > maxgap[i]) maxgap[i] = t - lastsent[i];
            lastsent[i] = t;
        }
    }
    CHECK(max_tick <= 64);
    bool all = true;
    for (unsigned i = 0; i < 150; ++i) all = all && first[i] >= 0 && first[i] <= 5500;
    CHECK(all);  // the whole set within 5.5 s
    // the near class about every 100 ms (a 33 ms tick: within 133 ms), the mid about every 500, the far about every 5 s
    double near_gap = 0, mid_gap = 0, far_gap = 0;
    for (unsigned i = 0; i < 10; ++i) near_gap = std::fmax(near_gap, maxgap[i]);
    for (unsigned i = 10; i < 50; ++i) mid_gap = std::fmax(mid_gap, maxgap[i]);
    for (unsigned i = 50; i < 150; ++i) far_gap = std::fmax(far_gap, maxgap[i]);
    CHECK(near_gap <= 133.0 + 1e-9);
    CHECK(mid_gap <= 533.0 + 1e-9);
    CHECK(far_gap <= 5500.0);
    // the cap: everything due at once (a new schedule) gives 64, the near class first
    Schedule s2;
    const unsigned n = s2.Pick(c.data(), 150, 0, 250, out, 64);
    CHECK(n == 64);
    bool near_first = true;
    for (unsigned k = 0; k < 10; ++k) near_first = near_first && out[k] < 10;
    CHECK(near_first);
    // a smaller cap
    Schedule s3;
    CHECK(s3.Pick(c.data(), 150, 0, 250, out, 32) == 32);
}

void TestPoseSlots() {
    PoseSlots p;
    PoseCand c[10];
    for (unsigned i = 0; i < 10; ++i) c[i] = PoseCand{0x2000u | (i + 1), 20.0 + 10.0 * i, true};  // 20, 30, ... 110 m
    p.Update(c, 10, 6);
    CHECK(p.Used() == 6);
    for (unsigned i = 0; i < 6; ++i) CHECK(p.SlotOf(c[i].id) >= 0);
    CHECK(p.SlotOf(c[6].id) < 0);
    // the nearest 3 at 10 Hz, the next 3 at 5 Hz
    for (unsigned i = 0; i < 6; ++i) CHECK(p.Period(static_cast<unsigned>(p.SlotOf(c[i].id))) == (i < 3 ? 100.0 : 200.0));
    const int slot5 = p.SlotOf(c[5].id);
    // hysteresis: #6 (80 m) moves to 75 m: #5 (70 m) stays (a member ranks 10 m nearer)
    c[6].dist = 75;
    p.Update(c, 10, 6);
    CHECK(p.SlotOf(c[5].id) == slot5 && p.SlotOf(c[6].id) < 0);
    // ... at 55 m it takes the slot of the farthest member
    c[6].dist = 55;
    p.Update(c, 10, 6);
    CHECK(p.SlotOf(c[6].id) == slot5 && p.SlotOf(c[5].id) < 0);
    // not realized on the host: no slot; beyond 120 m (+10 for a member): none
    c[0].realized = false;
    p.Update(c, 10, 6);
    CHECK(p.SlotOf(c[0].id) < 0);
    PoseSlots q;
    PoseCand far[2] = {PoseCand{0x2001, 121, true}, PoseCand{0x2002, 119, true}};
    q.Update(far, 2, 6);
    CHECK(q.Used() == 1 && q.SlotOf(0x2002) >= 0);
    far[1].dist = 129;  // a member: kept to 130 m
    q.Update(far, 2, 6);
    CHECK(q.SlotOf(0x2002) >= 0);
    far[1].dist = 131;
    q.Update(far, 2, 6);
    CHECK(q.Used() == 0);
    // count 0: none
    PoseSlots z;
    z.Update(c, 10, 0);
    CHECK(z.Used() == 0);
    // count above 8: 8
    PoseCand many[12];
    for (unsigned i = 0; i < 12; ++i) many[i] = PoseCand{0x2100u + i, 5.0 + i, true};
    z.Update(many, 12, 12);
    CHECK(z.Used() == 8);
    // round 29 T2: seated V3 occupants rank ahead of nearer idle ones, out to kPoseSeatedRadiusM
    PoseSlots s;
    PoseCand sc[9];
    for (unsigned i = 0; i < 6; ++i) sc[i] = PoseCand{0x2200u + i, 10.0 + i, true};
    sc[6] = PoseCand{0x2300, 100.0, true, false, true};
    sc[7] = PoseCand{0x2301, 110.0, true, false, true};
    sc[8] = PoseCand{0x2302, 280.0, true, false, true};  // beyond the seated radius: not posed
    s.Update(sc, 9, 6);
    CHECK(s.Used() == 6 && s.SlotOf(0x2300) >= 0 && s.SlotOf(0x2301) >= 0 && s.SlotOf(0x2302) < 0);
    PoseSlots s2;
    PoseCand trk[2] = {PoseCand{0x2400, 145.0, true, false, true}, PoseCand{0x2401, 145.0, true}};  // the truck's start
    s2.Update(trk, 2, 6);
    CHECK(s2.SlotOf(0x2400) >= 0 && s2.SlotOf(0x2401) < 0);
    CHECK(s.SlotOf(0x2204) < 0 && s.SlotOf(0x2205) < 0 && s.SlotOf(0x2200) >= 0);
    CHECK(s.Period(static_cast<unsigned>(s.SlotOf(0x2300))) == kPoseSlowMs);  // periods still by the real distance
}

void TestClock() {
    SenderClock k;
    CHECK(!k.have);
    const double t0 = k.Unwrap(0xFFFFFF00u);
    k.Note(t0, 1000);
    const double t1 = k.Unwrap(0x00000064u);  // wrapped: 0x164 ms later
    CHECK(std::fabs(t1 - t0 - 0x164) < 1e-6);
    k.Note(t1, 1000 + 0x164 + 30);  // a slower path: the offset stays the fastest
    CHECK(std::fabs(k.offset - (1000 - t0)) < 1e-6);
    CHECK(std::fabs(k.Render(2000) - (2000 - k.offset - 100)) < 1e-9);
}

void TestInterp() {
    Track tr;
    Sample a;
    a.t = 1000, a.pos[0] = 0, a.yaw = static_cast<float>(kPi - 0.1);
    a.vel[0] = 2.0f;
    Sample b = a;
    b.t = 1100, b.pos[0] = 0.2, b.yaw = static_cast<float>(-kPi + 0.1);
    CHECK(tr.Push(a, 0) && tr.Push(b, 0));
    CHECK(!tr.Push(a, 0));  // older: dropped
    double p[3];
    float y = 0;
    bool ex = false;
    CHECK(tr.At(1050, p, &y, &ex) && std::fabs(p[0] - 0.1) < 1e-9 && !ex);
    CHECK(YawDiffDeg(y, static_cast<float>(kPi)) < 0.01);  // across +-180 the short way
    // extrapolation, capped at 300 ms
    CHECK(tr.At(1200, p, &y, &ex) && ex && std::fabs(p[0] - (0.2 + 2.0 * 0.1)) < 1e-6);
    CHECK(tr.At(5000, p, &y, &ex) && std::fabs(p[0] - (0.2 + 2.0 * 0.3)) < 1e-6);
    // before the oldest: the oldest
    CHECK(tr.At(0, p, &y) && p[0] == 0);
    // a jump of more than 5 m: a snap (the earlier place until the later's time)
    Sample c = b;
    c.t = 1200, c.pos[0] = 10.2;
    tr.Push(c, 0);
    CHECK(tr.At(1150, p, &y) && std::fabs(p[0] - 0.2) < 1e-9);
    CHECK(tr.At(1200, p, &y) && std::fabs(p[0] - 10.2) < 1e-9);
    // the ring keeps the newest 8
    Track r;
    for (int i = 0; i < 12; ++i) {
        Sample s;
        s.t = i * 100.0;
        r.Push(s, 0);
    }
    CHECK(r.n == Track::kN && r.s[0].t == 400);
    CHECK(YawDiffDeg(static_cast<float>(kPi - 0.01), static_cast<float>(-kPi + 0.01)) < 1.2);
}

void TestBand() {
    CHECK(Band(0.01, 1, 0, -1e9) == Drive::none);
    CHECK(Band(0.01, 5, 0, -1e9) == Drive::set);
    CHECK(Band(1.5, 0, 0, -1e9) == Drive::set);
    CHECK(Band(2.5, 0, 1000, 0) == Drive::teleport);
    CHECK(Band(2.5, 0, 1200, 1000) == Drive::set);  // 2 a second at most
    // a second's worth of big errors at 30 ticks a second: 2 teleports
    double last = -1e9;
    int tps = 0;
    for (int i = 0; i < 30; ++i) {
        const double now = i * 33.4;
        if (Band(10, 0, now, last) == Drive::teleport) ++tps, last = now;
    }
    CHECK(tps == 2);
}

void TestEligible() {
    EligibleIn e;
    CHECK(Eligible(e) == Refusal::ok);
    EligibleIn x = e;
    x.fresh = false;
    CHECK(Eligible(x) == Refusal::stale);
    x = e, x.realized = false;
    CHECK(Eligible(x) == Refusal::not_realized);
    x = e, x.dead = true;
    CHECK(Eligible(x) == Refusal::dead);
    x = e, x.hidden_or_asleep = true;
    CHECK(Eligible(x) == Refusal::hidden_or_asleep);
    x = e, x.sequence_only = true;
    CHECK(Eligible(x) == Refusal::sequence_only);
    x = e, x.held_here = true;
    CHECK(Eligible(x) == Refusal::held_here);
    CHECK(std::strcmp(RefusalText(Refusal::held_here), "a real sequence holds it") == 0);
    x = e, x.held_on_host = true;
    CHECK(Eligible(x) == Refusal::held_on_host);
    x = e, x.cutscene = true;
    CHECK(Eligible(x) == Refusal::cutscene);
    // a MULE seated in a vehicle (untested: refused, review rv-safety 13)
    x = e, x.in_vehicle = true;
    CHECK(Eligible(x) == Refusal::in_vehicle);
    CHECK(std::strcmp(RefusalText(Refusal::in_vehicle), "in a vehicle") == 0);
    x.cutscene = true;
    CHECK(Eligible(x) == Refusal::cutscene);
    // M0 "no statues" (round 20): the host's copy unloaded or hidden there, or its place far from ours at entry
    x = e, x.host_realized = false;
    CHECK(Eligible(x) == Refusal::host_unrealized);
    CHECK(std::strstr(RefusalText(Refusal::host_unrealized), "host") != nullptr);
    x = e, x.host_hidden = true;
    CHECK(Eligible(x) == Refusal::host_hidden);
    x = e, x.entry_err_max_m = 30, x.entry_err_m = 30.0;
    CHECK(Eligible(x) == Refusal::ok);
    x.entry_err_m = 30.1;
    CHECK(Eligible(x) == Refusal::entry_far);
    x.entry_err_m = 198.58;  // the user's 02039 at 140.67
    CHECK(Eligible(x) == Refusal::entry_far);
    x.entry_err_max_m = 0;  // off
    CHECK(Eligible(x) == Refusal::ok);
    x = e, x.entry_err_max_m = 30, x.entry_err_m = -1;  // unknown: not refused
    CHECK(Eligible(x) == Refusal::ok);
    // the local refusals keep their order before the host's
    x = e, x.host_realized = false, x.hidden_or_asleep = true;
    CHECK(Eligible(x) == Refusal::hidden_or_asleep);
    x = e, x.host_realized = false, x.host_hidden = true;
    CHECK(Eligible(x) == Refusal::host_unrealized);
    // M0's quick path (enemy_host_far): the host's Sam beyond the distance (2035 m after the statues gate's teleport)
    x = e, x.host_far_m = 1500, x.host_dist_m = 2035;
    CHECK(Eligible(x) == Refusal::host_far);
    CHECK(std::strstr(RefusalText(Refusal::host_far), "enemy_host_far") != nullptr);
    x.host_dist_m = 1500;
    CHECK(Eligible(x) == Refusal::ok);
    x.host_dist_m = -1;  // unknown (no partner body here): not refused
    CHECK(Eligible(x) == Refusal::ok);
    x = e, x.host_far_m = 0, x.host_dist_m = 5000;  // off
    CHECK(Eligible(x) == Refusal::ok);
    CHECK(HostFar(1500.1, 1500) && !HostFar(1500, 1500) && !HostFar(-1, 1500) && !HostFar(9999, 0));
}

// The session.ini values with ranges (config_values.hpp; review rv-tests 13).
void TestConfigValues() {
    CHECK(cfgval::ShotsSound("auto") == -1 && cfgval::ShotsSound("1") == 1 && cfgval::ShotsSound("on") == 1 && cfgval::ShotsSound("0") == 0 &&
          cfgval::ShotsSound("x") == 0);
    CHECK(cfgval::EnemyFreeze("occupied") == 1 && cfgval::EnemyFreeze("1") == 1 && cfgval::EnemyFreeze("0") == 0 && cfgval::EnemyFreeze("hold") == 0 &&
          cfgval::EnemyFreeze("") == 0);
    CHECK(cfgval::MirrorRadius("300", 250.0) == 300.0 && cfgval::MirrorRadius("20", 250.0) == 20.0 && cfgval::MirrorRadius("1000", 250.0) == 1000.0);
    CHECK(cfgval::MirrorRadius("19.9", 250.0) == 250.0 && cfgval::MirrorRadius("1001", 250.0) == 250.0 && cfgval::MirrorRadius("", 250.0) == 250.0 &&
          cfgval::MirrorRadius("300m", 250.0) == 250.0 && cfgval::MirrorRadius("abc", 250.0) == 250.0);
    CHECK(cfgval::EntryErrMax("30", 30.0) == 30.0 && cfgval::EntryErrMax("0", 30.0) == 0.0 && cfgval::EntryErrMax("5", 30.0) == 5.0 &&
          cfgval::EntryErrMax("1000", 30.0) == 1000.0);
    CHECK(cfgval::EntryErrMax("4", 30.0) == 30.0 && cfgval::EntryErrMax("1001", 30.0) == 30.0 && cfgval::EntryErrMax("", 30.0) == 30.0 &&
          cfgval::EntryErrMax("30m", 30.0) == 30.0 && cfgval::EntryErrMax("-5", 30.0) == 30.0);
    CHECK(cfgval::HostFar("1500", 1500.0) == 1500.0 && cfgval::HostFar("0", 1500.0) == 0.0 && cfgval::HostFar("300", 1500.0) == 300.0 &&
          cfgval::HostFar("10000", 1500.0) == 10000.0 && cfgval::HostFar("299", 1500.0) == 1500.0 && cfgval::HostFar("10001", 1500.0) == 1500.0 &&
          cfgval::HostFar("", 1500.0) == 1500.0 && cfgval::HostFar("1km", 1500.0) == 1500.0);
    CHECK(cfgval::PoseCount("0", 6) == 0 && cfgval::PoseCount("8", 6) == 8 && cfgval::PoseCount("9", 6) == 6 && cfgval::PoseCount("-1", 6) == 6 &&
          cfgval::PoseCount("", 6) == 6 && cfgval::PoseCount("4x", 6) == 6);
    // P2
    CHECK(cfgval::HitOwner("credit", 1) == 0 && cfgval::HitOwner("body", 0) == 1 && cfgval::HitOwner("none", 0) == 2 && cfgval::HitOwner("sam", 0) == 3 &&
          cfgval::HitOwner("player", 0) == 0 && cfgval::HitOwner("", 1) == 1);
    CHECK(std::strcmp(cfgval::HitOwnerName(0), "credit") == 0 && std::strcmp(cfgval::HitOwnerName(3), "sam") == 0);
    CHECK(cfgval::HitPath("direct", 1) == 0 && cfgval::HitPath("query", 0) == 1 && cfgval::HitPath("sphere", 0) == 0);
    CHECK(cfgval::HitRate("30", 10) == 30 && cfgval::HitRate("1", 10) == 1 && cfgval::HitRate("120", 10) == 120 && cfgval::HitRate("0", 10) == 10 &&
          cfgval::HitRate("121", 10) == 10 && cfgval::HitRate("3x", 10) == 10);
    // the defaults once every line is read: enemy_sync follows host_save, enemy_hits follows enemy_sync, enemy_owner off unless given
    for (int hs = 0; hs < 2; ++hs)
        for (int ss = 0; ss < 2; ++ss)
            for (int sv = 0; sv < 2; ++sv)
                for (int hset = 0; hset < 2; ++hset)
                    for (int hv = 0; hv < 2; ++hv) {
                        const cfgval::EnemyKeys k = cfgval::EnemyDefaults(hs != 0, ss != 0, sv != 0, hset != 0, hv != 0, false, true);
                        const bool sync = ss ? sv != 0 : hs != 0;
                        CHECK(k.sync == sync);
                        CHECK(k.hits == (hset ? hv != 0 : sync));
                        CHECK(k.owner == (cfgval::kOwnerDefaultOn && k.hits));  // unset: the default (whatever the field held)
                    }
    CHECK(cfgval::EnemyDefaults(true, false, false, false, false, true, true).owner && !cfgval::EnemyDefaults(true, false, false, false, false, true, false).owner);
    CHECK(cfgval::EnemyDefaults(true, false, false, false, false, false, false).hits);   // host_save alone: sync and hits on
    CHECK(!cfgval::EnemyDefaults(true, true, false, false, true, false, false).hits);    // enemy_sync=0: hits follow it off
    CHECK(cfgval::EnemyDefaults(false, false, false, true, true, false, false).hits);    // enemy_hits=1 given: kept
    // the P1c keys: each on by default, each set alone, an unknown key untouched (review rv-correctness N9)
    {
        const cfgval::OwnerKeys d;
        CHECK(d.outcomes && d.follow_guard && d.attack_registry && d.hits);
        const char* const keys[4] = {"enemy_owner_outcomes", "enemy_follow_guard", "enemy_attack_registry", "enemy_owner_hits"};
        for (int i = 0; i < 4; ++i) {
            cfgval::OwnerKeys k;
            CHECK(cfgval::SetOwnerKey(k, keys[i], false));
            CHECK(k.outcomes == (i != 0) && k.follow_guard == (i != 1) && k.attack_registry == (i != 2) && k.hits == (i != 3));
            CHECK(cfgval::SetOwnerKey(k, keys[i], true) && k.outcomes && k.follow_guard && k.attack_registry && k.hits);
        }
        cfgval::OwnerKeys u;
        CHECK(!cfgval::SetOwnerKey(u, "enemy_owner", false) && !cfgval::SetOwnerKey(u, "enemy_owner_outcome", false) && u.outcomes && u.hits);
    }
}

void TestLease() {
    LeaseIn l;
    l.frozen_by_us = true;
    CHECK(Lease(l) == LeaseVerdict::keep);
    LeaseIn x = l;
    x.frozen_by_us = false;
    x.off = true;
    CHECK(Lease(x) == LeaseVerdict::none);  // never one we did not freeze
    x = l, x.frame_age_ms = 1600;
    CHECK(Lease(x) == LeaseVerdict::release_silence);
    x.cls = Class::mid2;
    CHECK(Lease(x) == LeaseVerdict::keep);
    x.frame_age_ms = 3100;
    CHECK(Lease(x) == LeaseVerdict::release_silence);
    x = l, x.dist_m = 269;
    CHECK(Lease(x) == LeaseVerdict::keep);
    x.dist_m = 271;
    CHECK(Lease(x) == LeaseVerdict::release_range);
    x = l, x.realized_here = false;
    CHECK(Lease(x) == LeaseVerdict::release_unrealized);
    x = l, x.off = true;
    CHECK(Lease(x) == LeaseVerdict::release_off);
    x = l, x.bit14_now = false;
    CHECK(Lease(x) == LeaseVerdict::forget_taken);  // forgotten, nothing posted
    CHECK(!Releases(LeaseVerdict::forget_taken) && Releases(LeaseVerdict::release_off));
    x = l, x.hold = true, x.off = true, x.frame_age_ms = 99999;
    CHECK(Lease(x) == LeaseVerdict::hold);  // a cutscene: nothing given back
    // the cutscene hold: held through it and 2 s after, then one release-all
    CutsceneHold h;
    CHECK(h.Step(false, 0) == 0);
    CHECK(h.Step(true, 100) == 1);
    CHECK(h.Step(true, 5000) == 1);
    CHECK(h.Step(false, 6000) == 1);
    CHECK(h.Step(false, 7999) == 1);
    CHECK(h.Step(false, 8000) == 2);
    CHECK(h.Step(false, 8100) == 0);
    // idempotence: a released mirror is not ours any more, the next verdict is none
    x = l, x.off = true;
    CHECK(Releases(Lease(x)));
    x.frozen_by_us = false;
    CHECK(Lease(x) == LeaseVerdict::none);
    // M0 "no statues": the host unloaded or hid its copy (the newest frame, within the silence window)
    x = l, x.host_realized = false;
    CHECK(Lease(x) == LeaseVerdict::keep);  // the guard off: the bits are not read
    x.host_guard = true;
    CHECK(Lease(x) == LeaseVerdict::release_host_unrealized);
    CHECK(Releases(Lease(x)) && !HideOnRelease(Lease(x), true, true));  // given back alive: her own game runs it
    CHECK(std::strcmp(LeaseText(Lease(x)), "host unrealized") == 0);
    x = l, x.host_guard = true, x.host_hidden = true;
    CHECK(Lease(x) == LeaseVerdict::release_host_hidden);
    CHECK(Releases(Lease(x)) && HideOnRelease(Lease(x), true, true));  // hidden here while hidden there (enemy_host_hide 1)
    CHECK(!HideOnRelease(Lease(x), false, true));  // enemy_host_hide 0 (the default): given back alive
    CHECK(!HideOnRelease(Lease(x), true, false));  // held by a cutscene (still frozen): never hidden (review r20 enemy 3)
    x = l, x.host_guard = true, x.host_realized = false, x.host_hidden = true;
    CHECK(Lease(x) == LeaseVerdict::release_host_unrealized);
    x = l, x.host_guard = true, x.host_realized = false, x.frame_age_ms = 1600;
    CHECK(Lease(x) == LeaseVerdict::release_silence);  // silence first (the same give-back)
    x = l, x.host_guard = true, x.host_realized = false, x.bit14_now = false;
    CHECK(Lease(x) == LeaseVerdict::forget_taken);
    x = l, x.host_guard = true, x.host_hidden = true, x.hold = true;
    CHECK(Lease(x) == LeaseVerdict::hold);
    x = l, x.host_guard = true;
    CHECK(Lease(x) == LeaseVerdict::keep);
    // M0's quick path: the host's Sam far (his frames stopped while his world loads; the silence window would take 3 s)
    x = l, x.host_guard = true, x.host_far_m = 1500, x.host_dist_m = 2064.6;
    CHECK(Lease(x) == LeaseVerdict::release_host_far);
    CHECK(Releases(Lease(x)) && !HideOnRelease(Lease(x), true, true));  // given back alive
    CHECK(std::strcmp(LeaseText(Lease(x)), "host far") == 0);
    x.host_guard = false;  // the guard off: not read
    CHECK(Lease(x) == LeaseVerdict::keep);
    x = l, x.host_guard = true, x.host_far_m = 1500, x.host_dist_m = 900;
    CHECK(Lease(x) == LeaseVerdict::keep);
    x = l, x.host_guard = true, x.host_far_m = 0, x.host_dist_m = 5000;  // enemy_host_far=0
    CHECK(Lease(x) == LeaseVerdict::keep);
    x = l, x.host_guard = true, x.host_far_m = 1500, x.host_dist_m = 2064.6, x.host_realized = false;
    CHECK(Lease(x) == LeaseVerdict::release_host_unrealized);  // the host's own bits first
    CHECK(!HideOnRelease(LeaseVerdict::release_silence, true, true) && !HideOnRelease(LeaseVerdict::release_range, true, true));
    // a copy hidden for the host: kept hidden only while the host's fresh frame says realized and hidden
    CHECK(KeepHostHidden(true, 100, true, true));
    CHECK(!KeepHostHidden(true, 100, true, false));   // shown there again
    CHECK(!KeepHostHidden(true, 100, false, true));   // unloaded there: hers is given back
    CHECK(!KeepHostHidden(true, 3001, true, true));   // the frames stopped
    CHECK(KeepHostHidden(true, 3000, true, true));
    CHECK(!KeepHostHidden(false, 0, true, true));     // no track
}

void TestKeySet() {
    KeySet s;
    CHECK(!s.Find(0x1000) && s.Size() == 0);
    std::uint64_t k[3] = {0x10000, 0x20000, 0x30000};
    std::uint32_t v[3] = {0x2001, 0x2002, 0x2003};
    s.Publish(k, v, 3);
    std::uint32_t got = 0;
    CHECK(s.Find(0x20000, &got) && got == 0x2002);
    CHECK(s.Find(0x20020, &got) && got == 0x2002);   // + 0x20
    CHECK(s.Find(0x30000 - 0x20, &got) && got == 0x2003);  // the key is the value + 0x20
    CHECK(!s.Find(0x20020, &got, false));            // exact only
    CHECK(!s.Find(0x20010));
    // removal
    s.Publish(k, v, 1);
    CHECK(s.Find(0x10000) && !s.Find(0x20000) && s.Size() == 1);
    // capacity 64
    std::uint64_t many[80];
    std::uint32_t mv[80];
    for (unsigned i = 0; i < 80; ++i) many[i] = 0x100000 + 0x1000ull * i, mv[i] = 0x2000 + i;
    s.Publish(many, mv, 80);
    CHECK(s.Size() == 64 && s.Find(many[63]) && !s.Find(many[64]));
    s.Clear();
    CHECK(s.Size() == 0 && !s.Find(many[0]));
}

void TestShotGate() {
    CHECK(EnemyShotGate(false, 0, 1000) == shotw::Gate::now_no_body);
    CHECK(EnemyShotGate(true, 900, 1000) == shotw::Gate::hold);
    CHECK(EnemyShotGate(true, 1100, 1000) == shotw::Gate::fire);
    CHECK(EnemyShotGate(true, 1600, 1000) == shotw::Gate::late);
    CHECK(EnemyShotGate(true, 1000, 3500) == shotw::Gate::now_ahead);
}

void TestDamagePolicy() {
    DamageIn d;
    // kind 1 (the partner's): dropped unless friendly fire
    d.replay = true, d.kind = 1;
    CHECK(SamPolicy(d) == Dmg::drop);
    d.friendly_fire = true;
    CHECK(SamPolicy(d) == Dmg::keep);
    // kind 4 (the aimed test) as kind 1
    d.kind = 4, d.friendly_fire = false;
    CHECK(SamPolicy(d) == Dmg::drop);
    // kind 2 (an enemy's): kept when enemy_shots_hurt, dropped without it or under a nohurt test
    d.kind = 2, d.enemy_hurt = true;
    CHECK(SamPolicy(d) == Dmg::keep);
    d.nohurt_once = true;
    CHECK(SamPolicy(d) == Dmg::drop);
    d.nohurt_once = false, d.enemy_hurt = false;
    CHECK(SamPolicy(d) == Dmg::drop);
    d.friendly_fire = true;  // friendly fire never keeps an enemy's
    CHECK(SamPolicy(d) == Dmg::drop);
    // a kind-2 replay is never dropped by the mirror rule
    d.enemy_hurt = true, d.mirror_attacker = true, d.guard = true;
    CHECK(SamPolicy(d) == Dmg::keep);
    // kind 3 (a test): dropped unless the test keeps it; friendly fire does not keep it
    d = DamageIn{};
    d.replay = true, d.kind = 3, d.friendly_fire = true;
    CHECK(SamPolicy(d) == Dmg::drop);
    d.test_nofilter = true;
    CHECK(SamPolicy(d) == Dmg::keep);
    // not a replay: a frozen mirror's hit dropped (guard on), counted only with the guard off; any other hit kept
    d = DamageIn{};
    d.mirror_attacker = true;
    CHECK(SamPolicy(d) == Dmg::drop);
    d.guard = false;
    CHECK(SamPolicy(d) == Dmg::keep);
    d.mirror_attacker = false, d.guard = true;
    CHECK(SamPolicy(d) == Dmg::keep);
}

void TestFingerprintGate() {
    Print a{shotw::kPartMirror | shotw::kPartFire, 150, 0x40624894u, 0x55AD7620u};
    Print b = a;
    CHECK(FingerprintGate(a, b, true, 1000) == FpGate::on);
    CHECK(FingerprintGate(a, b, false, 0) == FpGate::no_peer);
    CHECK(FingerprintGate(a, b, true, 25000) == FpGate::stale);
    Print c = b;
    c.parts = shotw::kPartFire;
    CHECK(FingerprintGate(a, c, true, 0) == FpGate::not_theirs);
    CHECK(FingerprintGate(c, b, true, 0) == FpGate::not_ours);
    c = b, c.ids ^= 1;
    CHECK(FingerprintGate(a, c, true, 0) == FpGate::differ);
    c = b, c.guids ^= 1;
    CHECK(FingerprintGate(a, c, true, 0) == FpGate::differ);
    c = b, c.count = 149;
    CHECK(FingerprintGate(a, c, true, 0) == FpGate::differ);
    c = b, c.guids = 0;
    CHECK(FingerprintGate(a, c, true, 0) == FpGate::unready);
    Print z = a;
    z.count = 0, z.ids = 0, z.guids = 0;
    CHECK(FingerprintGate(z, z, true, 0) == FpGate::unready);  // equal zeros never turn it on
}

void TestPulls() {
    shotw::PullGroups g;
    CHECK(g.Next(0x2001, 0, 12));      // the first of 0x2001's pull
    CHECK(g.Next(0x2002, 5, 12));      // another MULE: its own pull
    CHECK(!g.Next(0x2001, 10, 12));    // 0x2001's pellet within 16 ms
    CHECK(!g.Next(0x2002, 15, 12));
    CHECK(g.Next(0x2001, 100, 12));    // a new pull
    for (unsigned i = 0; i < 20; ++i) g.Next(0x3000u + i, 200.0 + i, 1);  // 20 more shooters: the LRU keeps 16
    CHECK(g.Next(0x2001, 230, 12));    // pushed out: a new pull
    shotw::EnemyRateCap cap;
    int took = 0;
    for (int i = 0; i < 40; ++i) took += cap.Take(i * 2.0) ? 1 : 0;  // 40 within 80 ms
    CHECK(took == 24);
    CHECK(cap.Take(150.0));
}


// ---------------------------------------------------------------- P2 (round 17): hits and outcomes
void TestHitVerdict() {
    CHECK(AttackOk(1) && AttackOk(0x47) && AttackOk(0x18C) && !AttackOk(0x18D) && !AttackOk(0) && !AttackOk(0x180) && !AttackOk(0x18E));
    CHECK(HitVerdict(false, true, true) == HitV::pass);    // not a mirror: the game's
    CHECK(HitVerdict(false, false, false) == HitV::pass);
    CHECK(HitVerdict(true, true, true) == HitV::capture);  // hers on a mirror, hits on: dropped and sent
    CHECK(HitVerdict(true, true, false) == HitV::drop);    // hits off: dropped (the host decides)
    CHECK(HitVerdict(true, false, true) == HitV::drop);    // another's hit on a mirror: dropped, never sent
    CHECK(HitVerdict(true, false, false) == HitV::drop);
    CHECK(LethalRefused(true, false) && !LethalRefused(true, true) && !LethalRefused(false, false));
}
void TestHitDedupe() {
    HitDedupe d;
    CHECK(!d.Seen(0x2001, 77, 0x47, 1000));
    CHECK(d.Seen(0x2001, 77, 0x47, 1200));    // within 300 ms
    CHECK(!d.Seen(0x2001, 77, 0x48, 1200));   // another attack
    CHECK(!d.Seen(0x2002, 77, 0x47, 1200));   // another enemy
    CHECK(!d.Seen(0x2001, 77, 0x47, 1301));   // past the window: new (remembered again)
    CHECK(d.Seen(0x2001, 77, 0x47, 1500));
    CHECK(!d.Seen(0x2001, 0, 0x47, 2000) && !d.Seen(0x2001, 0, 0x47, 2000));  // serial 0 never dedupes
    d.Reset();
    CHECK(!d.Seen(0x2001, 77, 0x47, 1550));
}
void TestFrames() {
    const double root[3] = {1500.0, 990.0, 170.0};
    const double p[3] = {1501.0, 990.5, 171.2};
    for (double yaw : {0.0, 1.0, -2.5, 3.14159, -3.14159, 7.0}) {
        double l[3], w[3];
        ToLocal(root, yaw, p, l);
        ToWorld(root, yaw, l, w);
        CHECK(std::fabs(w[0] - p[0]) < 1e-9 && std::fabs(w[1] - p[1]) < 1e-9 && std::fabs(w[2] - p[2]) < 1e-9);
        CHECK(std::fabs(l[2] - 1.2) < 1e-9 && std::fabs(std::hypot(l[0], l[1]) - std::hypot(1.0, 0.5)) < 1e-9);
    }
    // the same local point on a copy turned by yaw + 2 pi (the wrap) lands at the same place
    double l[3], a[3], b[3];
    ToLocal(root, 0.3, p, l);
    ToWorld(root, 0.3, l, a);
    ToWorld(root, 0.3 + 2 * kPi, l, b);
    CHECK(std::fabs(a[0] - b[0]) < 1e-9 && std::fabs(a[1] - b[1]) < 1e-9);
    // a point 1 m ahead (its forward row = (cos yaw, sin yaw)) is local +x
    const double yaw = 1.2;
    const double ahead[3] = {root[0] + std::cos(yaw), root[1] + std::sin(yaw), root[2]};
    ToLocal(root, yaw, ahead, l);
    CHECK(std::fabs(l[0] - 1) < 1e-9 && std::fabs(l[1]) < 1e-9);
    // the host's copy turned 90 deg: the hit follows the body (a body shot stays a body shot)
    const double host_root[3] = {1500.5, 990.2, 170.0};
    double w[3];
    ToWorld(host_root, yaw + kPi / 2, l, w);
    CHECK(std::fabs(w[0] - (host_root[0] + std::cos(yaw + kPi / 2))) < 1e-9 && std::fabs(w[1] - (host_root[1] + std::sin(yaw + kPi / 2))) < 1e-9);
}
void TestHostSerial() {
    CHECK(HostSerial(0x1234, 9) == 0x5C001234u);
    CHECK(HostSerial(0x1234, 10) == HostSerial(0x1234, 9));  // the same guest serial, the same host serial
    CHECK(HostSerial(0xAB123456u, 1) == 0x5C123456u);
    CHECK(HostSerial(0, 5) == 0x5D000005u && HostSerial(0, 6) != HostSerial(0, 5));
    CHECK(HostSerial(0, 0) != 0 && HostSerial(0, 0x1000000) != 0);
    // more than two players: the same serial from two guests is two hits; the first guest's stays as it was
    CHECK(HostSerial(0x243, 1, 0) == HostSerial(0x243, 1) && HostSerial(0, 7, 0) == HostSerial(0, 7));
    for (unsigned a = 0; a < 7; ++a)
        for (unsigned b = 0; b < 7; ++b) {
            CHECK((HostSerial(0x243, 1, a) == HostSerial(0x243, 2, b)) == (a == b));
            CHECK((HostSerial(0, 7, a) == HostSerial(0, 7, b)) == (a == b) && HostSerial(0, 0x243, a) != HostSerial(0x243, 0, b));
        }
    CHECK(HostSerial(0xFFFFFFFFu, 0, 6) == 0x5CDFFFFFu);
}
void TestRateLimit() {
    RateLimit r;
    int ok = 0;
    for (int i = 0; i < 40; ++i) ok += r.Allow(0x2001, 1000.0 + i, 30, 60) ? 1 : 0;
    CHECK(ok == 30);                          // 30 a second per enemy
    for (int i = 0; i < 40; ++i) ok += r.Allow(0x2002, 1100.0 + i, 30, 60) ? 1 : 0;
    CHECK(ok == 60);                          // 60 in all
    CHECK(!r.Allow(0x2003, 1500, 30, 60));
    CHECK(r.Allow(0x2001, 2100, 30, 60));     // a second later: room again
}
void TestApplyGate() {
    ApplyIn a;
    CHECK(ApplyGate(a) == HitResult::applied);
    ApplyIn b = a;
    b.host = false;
    CHECK(ApplyGate(b) == HitResult::off);
    b = a, b.mirroring = false;
    CHECK(ApplyGate(b) == HitResult::off);
    b = a, b.hits_on = false;
    CHECK(ApplyGate(b) == HitResult::off);
    b = a, b.fp_equal = false;
    CHECK(ApplyGate(b) == HitResult::world);
    b = a, b.attack_ok = false;
    CHECK(ApplyGate(b) == HitResult::attack);
    b = a, b.kind_ok = false;  // a test HIT outside a hidden run
    CHECK(ApplyGate(b) == HitResult::attack);
    b = a, b.values_ok = false;
    CHECK(ApplyGate(b) == HitResult::values);
    // the host's own lethal setting decides
    b = a, b.lethal = true, b.lethal_allowed = false;
    CHECK(ApplyGate(b) == HitResult::lethal);
    b = a, b.lethal = true, b.lethal_allowed = true;
    CHECK(ApplyGate(b) == HitResult::applied);
    b = a, b.lethal = false, b.lethal_allowed = false;
    CHECK(ApplyGate(b) == HitResult::applied);
    CHECK(std::strcmp(HitResultText(static_cast<std::uint8_t>(HitResult::lethal)), "lethal") == 0 &&
          std::strcmp(HitResultText(static_cast<std::uint8_t>(HitResult::values)), "values") == 0 && std::strcmp(HitResultText(kHitResults), "?") == 0);
    b = a, b.found = false;
    CHECK(ApplyGate(b) == HitResult::unrealized);
    b = a, b.realized = false;
    CHECK(ApplyGate(b) == HitResult::unrealized);
    b = a, b.state = 3;
    CHECK(ApplyGate(b) == HitResult::dead);
    b = a, b.state = 5;
    CHECK(ApplyGate(b) == HitResult::dead);
    b = a, b.state = 4;  // down: still hit (a fainted MULE takes hits; the game decides)
    CHECK(ApplyGate(b) == HitResult::applied);
    b = a, b.hidden_or_asleep = true;
    CHECK(ApplyGate(b) == HitResult::hidden);
    b = a, b.held = true;
    CHECK(ApplyGate(b) == HitResult::hidden);
    b = a, b.rate_ok = false;
    CHECK(ApplyGate(b) == HitResult::rate);
    b = a, b.point_m = 3.01;
    CHECK(ApplyGate(b) == HitResult::too_far);
    b = a, b.point_m = std::nan("");
    CHECK(ApplyGate(b) == HitResult::too_far);
    CHECK(std::strcmp(HitResultText(0), "applied") == 0 && std::strcmp(HitResultText(10), "hidden") == 0 && std::strcmp(HitResultText(14), "?") == 0);
}
void TestOutcomes() {
    for (std::uint32_t st : {1u, 2u}) CHECK(OutcomeOf(st, kDownFaint | kDownSleep) == Defeat::none);
    for (std::uint32_t st : {3u, 5u}) {
        CHECK(OutcomeOf(st, 0) == Defeat::dead);
        CHECK(OutcomeOf(st, kDownFaint) == Defeat::dead);
    }
    CHECK(OutcomeOf(4, kDownFaint) == Defeat::faint);
    CHECK(OutcomeOf(4, kDownSleep) == Defeat::sleep);
    CHECK(OutcomeOf(4, kDownRestrained) == Defeat::restrained);
    CHECK(OutcomeOf(4, kDownOther) == Defeat::other);
    CHECK(OutcomeOf(4, 0) == Defeat::other);
    CHECK(OutcomeOf(4, kDownFaint | kDownRestrained) == Defeat::faint);
    CHECK(DownBits(kDownFaint) == 1 && DownBits(kDownSleep) == 2 && DownBits(kDownRestrained) == 4 && DownBits(kDownOther) == 0x20 && DownBits(0x400) == 0);
    // the guest's merge
    OutcomeRec r;
    CHECK(MergeOutcome(r, 1, 1, 1) && r.defeat == 1 && r.ver == 1);   // none -> faint
    CHECK(!MergeOutcome(r, 0, 1, 0));                                   // the same version: ignored
    CHECK(!MergeOutcome(r, 0, 0, 0));                                   // older: ignored
    CHECK(MergeOutcome(r, 0, 2, 0) && r.defeat == 0);                   // faint -> none (it got up)
    CHECK(MergeOutcome(r, 4, 3, 1) && r.defeat == 4);                   // dead
    CHECK(!MergeOutcome(r, 0, 4, 0) && r.defeat == 4 && r.ver == 3);    // dead is sticky
    CHECK(!MergeOutcome(r, 1, 5, 2) && r.defeat == 4);                  // a resync cannot lift it either
    CHECK(MergeOutcome(r, 0, 6, 3) && r.defeat == 0);                   // only a revive
    OutcomeRec w;
    w.have = true, w.defeat = 1, w.ver = 65535;
    CHECK(MergeOutcome(w, 0, 0, 0));                                    // the version wraps
    CHECK(!MergeOutcome(w, 9, 1, 0));                                   // a defeat beyond 5
    CHECK(std::strcmp(DefeatText(1), "faint") == 0 && std::strcmp(DefeatText(4), "dead") == 0 && std::strcmp(CauseText(1), "guest") == 0);
}
void TestDeadRelease() {
    CHECK(DeadRelease(static_cast<std::uint8_t>(Defeat::dead)) == ReleaseAs::hide_sleep);
    for (int d : {0, 1, 2, 3, 5}) CHECK(DeadRelease(static_cast<std::uint8_t>(d)) == ReleaseAs::alive);
}
void TestPoseDead() {
    // a dead or down enemy is still posed (realized), in the 5 Hz half whatever its rank, and it does not take a live one's fast rank
    PoseSlots s;
    PoseCand c[5] = {PoseCand{0x2001, 10, true, true}, PoseCand{0x2002, 20, true}, PoseCand{0x2003, 30, true}, PoseCand{0x2004, 40, true},
                     PoseCand{0x2005, 50, true}};
    s.Update(c, 5, 6);
    CHECK(s.Used() == 5 && s.SlotOf(0x2001) >= 0);
    CHECK(s.Period(static_cast<unsigned>(s.SlotOf(0x2001))) == kPoseSlowMs);
    CHECK(s.Period(static_cast<unsigned>(s.SlotOf(0x2002))) == kPoseFastMs && s.Period(static_cast<unsigned>(s.SlotOf(0x2003))) == kPoseFastMs);
    CHECK(s.Period(static_cast<unsigned>(s.SlotOf(0x2004))) == kPoseFastMs);  // the third live one
    CHECK(s.Period(static_cast<unsigned>(s.SlotOf(0x2005))) == kPoseSlowMs);
    // two down near her: the three nearest live ones still fast
    PoseCand d[5] = {PoseCand{0x3001, 5, true, true}, PoseCand{0x3002, 6, true, true}, PoseCand{0x3003, 30, true}, PoseCand{0x3004, 40, true},
                     PoseCand{0x3005, 50, true}};
    PoseSlots t;
    t.Update(d, 5, 6);
    for (std::uint32_t id : {0x3003u, 0x3004u, 0x3005u}) CHECK(t.Period(static_cast<unsigned>(t.SlotOf(id))) == kPoseFastMs);
    for (std::uint32_t id : {0x3001u, 0x3002u}) CHECK(t.Period(static_cast<unsigned>(t.SlotOf(id))) == kPoseSlowMs);
}
// Round 23: the tie-up relay's decisions (docs/enemy-sync.md 14).
void TestRestrain() {
    // what a captured HIT starts
    CHECK(RestrainTrigger(0x15C, 3) == RestrainTrig::strand);
    CHECK(RestrainTrigger(0x47, 41) == RestrainTrig::strand);  // the strand's weapon, whatever its attack
    CHECK(RestrainTrigger(0x102, 45) == RestrainTrig::bola);
    CHECK(RestrainTrigger(0x47, 45) == RestrainTrig::none);
    // the fallback's evidence: attack 0x15C AND weapon 41 at contact; a test waives weapon and distance
    CHECK(RestrainFallback(0x15C, 41, 0.0, false));
    CHECK(RestrainFallback(0x15C, 41, 2.5, false));
    CHECK(!RestrainFallback(0x15C, 41, 2.6, false));
    CHECK(!RestrainFallback(0x15C, 45, 0.0, false));
    CHECK(!RestrainFallback(0x102, 41, 0.0, false));
    CHECK(!RestrainFallback(0x15C, 41, -1.0, false));
    CHECK(RestrainFallback(0x15C, 0, 50.0, true));
    CHECK(!RestrainFallback(0x102, 0, 0.0, true));
    // when to send
    const std::uint8_t none = 0, faint = 1, sleep = 2, restrained = 3, dead = 4;
    WatchIn w;
    w.held_hit = true;
    w.age_ms = 100;
    CHECK(RestrainWatch(w) == WatchDo::wait);
    w.copy = restrained;
    CHECK(RestrainWatch(w) == WatchDo::send_restrain);  // the native read: bit 21
    w.copy_was = restrained;
    CHECK(RestrainWatch(w) == WatchDo::wait);  // no edge: it was restrained before
    w.copy_was = none, w.copy = faint;
    CHECK(RestrainWatch(w) == WatchDo::send_faint);
    w.copy = sleep;
    CHECK(RestrainWatch(w) == WatchDo::wait);  // sleep is not ours to send
    w.copy = restrained, w.owner = faint;
    CHECK(RestrainWatch(w) == WatchDo::drop);  // the owner has it down already
    w.owner = none, w.frozen = false;
    CHECK(RestrainWatch(w) == WatchDo::drop);  // no longer a copy here
    w.frozen = true, w.copy = none, w.age_ms = 1499;
    CHECK(RestrainWatch(w) == WatchDo::wait);
    w.age_ms = 1500;
    CHECK(RestrainWatch(w) == WatchDo::release);  // nothing seen, no fallback: the held HIT goes as before
    w.fallback = true;
    CHECK(RestrainWatch(w) == WatchDo::fallback);
    w.held_hit = false, w.fallback = false;
    CHECK(RestrainWatch(w) == WatchDo::drop);  // a scan's watch with nothing seen
    w.copy = dead;
    CHECK(RestrainWatch(w) == WatchDo::drop);  // dead is never sent as a restrain
    // the owner's gate (the validator: kind 5 only from a peer with the part)
    RestrainIn r;
    CHECK(RestrainGate(r) == HitResult::applied);
    r.peer_part = false;
    CHECK(RestrainGate(r) == HitResult::attack);
    r = RestrainIn{}, r.on = false;
    CHECK(RestrainGate(r) == HitResult::off);
    r = RestrainIn{}, r.k_ok = false;
    CHECK(RestrainGate(r) == HitResult::attack);
    r = RestrainIn{}, r.fp_equal = false;
    CHECK(RestrainGate(r) == HitResult::world);
    r = RestrainIn{}, r.owned = false;
    CHECK(RestrainGate(r) == HitResult::receiver);  // not that game's (the other owns it)
    r = RestrainIn{}, r.found = false;
    CHECK(RestrainGate(r) == HitResult::unrealized);  // not that MULE
    r = RestrainIn{}, r.realized = false;
    CHECK(RestrainGate(r) == HitResult::unrealized);
    r = RestrainIn{}, r.state = 3;
    CHECK(RestrainGate(r) == HitResult::dead);
    r = RestrainIn{}, r.state = 5;
    CHECK(RestrainGate(r) == HitResult::dead);
    r = RestrainIn{}, r.hidden_or_asleep = true;
    CHECK(RestrainGate(r) == HitResult::hidden);
    r = RestrainIn{}, r.defeat_now = faint;
    CHECK(RestrainGate(r) == HitResult::down);  // already down
    r.defeat_now = restrained;
    CHECK(RestrainGate(r) == HitResult::down);
    CHECK(RestrainSetResult(1) == HitResult::applied && RestrainSetResult(0) == HitResult::applied && RestrainSetResult(-2) == HitResult::down &&
          RestrainSetResult(-1) == HitResult::fault);
    CHECK(kHitResults == 14 && std::strcmp(HitResultText(13), "down already") == 0 && std::strcmp(HitResultText(14), "?") == 0);
    // the hold
    CHECK(HoldStep(100, false, false) == HoldEnd::none);
    CHECK(HoldStep(100, true, false) == HoldEnd::outcome);
    CHECK(HoldStep(100, true, true) == HoldEnd::refused);
    CHECK(HoldStep(2999, false, false) == HoldEnd::none);
    CHECK(HoldStep(3000, false, false) == HoldEnd::timeout);
    CHECK(BlendBack(-5) == 0.0f && BlendBack(125) == 0.5f && BlendBack(250) == 1.0f && BlendBack(1000) == 1.0f);
    // the replay flush: only on the edge into a down outcome
    CHECK(FlushOnDefeat(none, faint) && FlushOnDefeat(none, sleep) && FlushOnDefeat(none, restrained) && FlushOnDefeat(none, dead) && FlushOnDefeat(none, 5));
    CHECK(!FlushOnDefeat(none, none) && !FlushOnDefeat(restrained, dead) && !FlushOnDefeat(faint, none) && !FlushOnDefeat(none, 6));
    // the ini keys
    cfgval::RestrainKeys k;
    CHECK(k.relay && k.flush);
    CHECK(cfgval::SetRestrainKey(k, "enemy_restrain_relay", false) && !k.relay && k.flush);
    CHECK(cfgval::SetRestrainKey(k, "enemy_replay_flush", false) && !k.flush);
    CHECK(!cfgval::SetRestrainKey(k, "enemy_restrain", true));
}

void TestHitValues() {
    const std::uint32_t p1 = 0x3F800000u, p125 = 0x41480000u;  // 1.0, 12.5
    CHECK(HitValuesOk(0, 1, 1, p125, 5) && HitValuesOk(0, 0.11f, 0.4f, p125, 0xFFFFFFFFu) && HitValuesOk(0, 1, 1, p1, 1));
    CHECK(HitValuesOk(kHitAmountMax, kHitMultMax, kHitA20Max, 0x42C80000u, kHitPartMax - 1));  // the limits themselves (power 100)
    CHECK(!HitValuesOk(-1, 1, 1, p1, 1) && !HitValuesOk(kHitAmountMax + 1, 1, 1, p1, 1));
    CHECK(!HitValuesOk(0, 1e6f, 1, p1, 1) && !HitValuesOk(0, -0.1f, 1, p1, 1));
    CHECK(!HitValuesOk(0, 1, 2.5f, p1, 1) && !HitValuesOk(0, 1, -1, p1, 1));
    CHECK(!HitValuesOk(0, 1, 1, 0x42CA0000u, 1) && !HitValuesOk(0, 1, 1, 0xBF800000u, 1) && !HitValuesOk(0, 1, 1, 0x7FC00000u, 1));  // 101, -1, NaN
    CHECK(!HitValuesOk(0, 1, 1, p1, kHitPartMax) && !HitValuesOk(0, 1, 1, p1, 0x80000000u));
    CHECK(!HitValuesOk(std::nanf(""), 1, 1, p1, 1) && !HitValuesOk(0, std::nanf(""), 1, p1, 1) && !HitValuesOk(0, 1, std::nanf(""), p1, 1));
}

// ---------------------------------------------------------------- P1b: ownership
OwnIn TakeIn() {
    OwnIn in;
    in.owner = Owner::host;
    in.d_g = 12, in.d_h = 48, in.phase = 0, in.cp_phase = 0;
    return in;
}
OwnIn GuestIn() {
    OwnIn in;
    in.owner = Owner::guest;
    in.d_g = 12, in.d_h = 48, in.phase = 0;
    in.silence_ms = 100, in.range_m = 270;
    return in;
}
void TestHostDecideTake() {
    CHECK(HostDecide(TakeIn()).act == OwnAct::take && HostDecide(TakeIn()).reason == OwnReason::proximity);
    // every condition alone
    auto refused = [](void (*f)(OwnIn&)) {
        OwnIn in = TakeIn();
        f(in);
        return HostDecide(in).act == OwnAct::none;
    };
    CHECK(refused([](OwnIn& i) { i.d_g = 40.1; }));
    CHECK(!refused([](OwnIn& i) { i.d_g = 40.0, i.d_h = 60; }));
    CHECK(refused([](OwnIn& i) { i.d_g = -1; }));             // unknown
    CHECK(refused([](OwnIn& i) { i.d_h = -1; }));             // unknown
    CHECK(refused([](OwnIn& i) { i.d_h = 26.9; }));            // the tie: 12 + 15 = 27
    CHECK(!refused([](OwnIn& i) { i.d_h = 27.0; }));           // exactly the margin takes (the host wins only below it)
    CHECK(refused([](OwnIn& i) { i.d_g = 3, i.d_h = 25.0; })); // the host within 25 m: never (the overlap, plan 8.2)
    CHECK(!refused([](OwnIn& i) { i.d_g = 3, i.d_h = 25.1; }));
    CHECK(refused([](OwnIn& i) { i.d_g = 3, i.d_h = 19; }));   // host 19 m, guest 3 m: no take (back would win)
    CHECK(!refused([](OwnIn& i) { i.phase = 1; }));            // Return: calm
    CHECK(!refused([](OwnIn& i) { i.phase = 2; }));            // PreCaution: calm
    CHECK(refused([](OwnIn& i) { i.phase = 3; }));
    CHECK(!refused([](OwnIn& i) { i.cp_phase = 1; }));
    CHECK(Calm(0) && Calm(1) && Calm(2) && !Calm(3) && !Calm(kPhaseUnknown));
    {
        OwnIn w = TakeIn();
        CHECK(TakeBlock(w) == nullptr);
        w.d_h = 20;
        CHECK(TakeBlock(w) && std::strcmp(TakeBlock(w), "the host not 15 m farther") == 0);
        w = TakeIn();
        w.damaged = true;
        CHECK(std::strcmp(TakeBlock(w), "damaged") == 0);
    }
    CHECK(refused([](OwnIn& i) { i.phase = kPhaseUnknown; }));
    CHECK(!refused([](OwnIn& i) { i.cp_phase = 2; }));           // a camp at PreCaution with calm members: taken
    CHECK(refused([](OwnIn& i) { i.cp_phase = 3; }));
    CHECK(CampAlerted(3) && CampAlerted(5) && !CampAlerted(2) && !CampAlerted(kPhaseUnknown));
    CHECK(!refused([](OwnIn& i) { i.cp_phase = kPhaseUnknown; }));  // unknown camp: ignored
    CHECK(refused([](OwnIn& i) { i.damaged = true; }));
    CHECK(refused([](OwnIn& i) { i.terminal = true; }));
    CHECK(refused([](OwnIn& i) { i.guest_ok = false; }));
    CHECK(refused([](OwnIn& i) { i.host_ok = false; }));
    CHECK(refused([](OwnIn& i) { i.hold_over = false; }));
    CHECK(refused([](OwnIn& i) { i.guest_owned = kMaxGuestOwned; }));
    CHECK(!refused([](OwnIn& i) { i.guest_owned = kMaxGuestOwned - 1; }));
    CHECK(refused([](OwnIn& i) { i.changes_this_sec = kMaxChangesPerSec; }));
    CHECK(refused([](OwnIn& i) { i.parts_ok = false; }));
    CHECK(refused([](OwnIn& i) { i.pending = true; }));
    // a host-owned enemy never gets a back or a forced back
    OwnIn in = TakeIn();
    in.forced = in.refused = true, in.silence_ms = 1e9, in.d_g = 1000;
    CHECK(HostDecide(in).act == OwnAct::none);
}
void TestHostDecideBack() {
    CHECK(HostDecide(GuestIn()).act == OwnAct::none);
    OwnIn in = GuestIn();
    in.d_g = 60.0;
    CHECK(HostDecide(in).act == OwnAct::none);
    in.d_g = 60.1;
    CHECK(HostDecide(in).act == OwnAct::back && HostDecide(in).reason == OwnReason::far_off);
    in = GuestIn();
    in.d_h = 20.1;
    CHECK(HostDecide(in).act == OwnAct::none);
    in.d_h = 20.0;
    CHECK(HostDecide(in).act == OwnAct::back && HostDecide(in).reason == OwnReason::host_near);
    in.d_h = -1;  // unknown: no host-near
    CHECK(HostDecide(in).act == OwnAct::none);
    // the overlap: host 19 m, guest 3 m -> back (host near)
    in = GuestIn();
    in.d_g = 3, in.d_h = 19;
    CHECK(HostDecide(in).reason == OwnReason::host_near);
    // alerted: never back by proximity, wherever she goes
    in = GuestIn();
    in.d_g = 200, in.d_h = 5, in.phase = 5;
    CHECK(HostDecide(in).act == OwnAct::none);
    in.phase = 3;
    CHECK(HostDecide(in).act == OwnAct::none);
    in.phase = 2;  // PreCaution: calm
    CHECK(HostDecide(in).act == OwnAct::back);
    in.phase = kPhaseUnknown;
    CHECK(HostDecide(in).act == OwnAct::none);
    // calm again after a hit: the proximity rules apply
    in.phase = 0, in.damaged = true;
    CHECK(HostDecide(in).act == OwnAct::back);
    // the hold
    in.hold_over = false;
    CHECK(HostDecide(in).act == OwnAct::none);
    // the forced rules ignore phase, damage and the hold
    auto forced = [](void (*f)(OwnIn&), OwnReason r) {
        OwnIn x = GuestIn();
        x.phase = 5, x.damaged = true, x.hold_over = false;
        f(x);
        const OwnVerdict v = HostDecide(x);
        return v.act == OwnAct::forced_back && v.reason == r;
    };
    CHECK(forced([](OwnIn& x) { x.silence_ms = 3000.1; }, OwnReason::silence));
    CHECK(!forced([](OwnIn& x) { x.silence_ms = 3000.0; }, OwnReason::silence));
    CHECK(forced([](OwnIn& x) { x.unrealized_guest = true; }, OwnReason::unrealized));
    CHECK(forced([](OwnIn& x) { x.d_g = 270.1; }, OwnReason::range));
    CHECK(!forced([](OwnIn& x) { x.d_g = 270.0; }, OwnReason::range));
    CHECK(forced([](OwnIn& x) { x.d_g = 450, x.unrealized_guest = true; }, OwnReason::range));  // range first
    CHECK(forced([](OwnIn& x) { x.refused = true; }, OwnReason::refused));
    CHECK(forced([](OwnIn& x) { x.forced = true; }, OwnReason::forced));
    // dead or down on her side: hers (never back by proximity: the host's copy would get up alive); the forced rules still end it
    in = GuestIn();
    in.terminal = true, in.d_g = 200, in.d_h = 5;
    CHECK(HostDecide(in).act == OwnAct::none);
    CHECK(forced([](OwnIn& x) { x.terminal = true, x.d_g = 270.1; }, OwnReason::range));
    CHECK(forced([](OwnIn& x) { x.terminal = true, x.silence_ms = 3000.1; }, OwnReason::silence));
    CHECK(forced([](OwnIn& x) { x.pending = true, x.ack_wait_ms = 3000.1; }, OwnReason::ack_timeout));
    // pending within the ack time: nothing (not even silence)
    in = GuestIn();
    in.pending = true, in.ack_wait_ms = 2999, in.silence_ms = 1e9, in.d_g = 1000;
    CHECK(HostDecide(in).act == OwnAct::none);
    // the place a return gives the host's copy: within 10 m of its follower, at most 3 m below
    CHECK(BackPlaceOk(0, 0) && BackPlaceOk(10.0, -3.0) && BackPlaceOk(2, 8));
    CHECK(!BackPlaceOk(10.01, 0) && !BackPlaceOk(5, -3.01) && !BackPlaceOk(-1, 0) && !BackPlaceOk(std::nan(""), 0) && !BackPlaceOk(1, std::nan("")));
    // the phase a forced return carries
    CHECK(ReturnPhase(0) == 0 && ReturnPhase(2) == 2 && ReturnPhase(3) == 3 && ReturnPhase(4) == 3 && ReturnPhase(5) == 3 && ReturnPhase(kPhaseUnknown) == kPhaseUnknown);
    CHECK(std::strcmp(PhaseText(5), "alert") == 0 && std::strcmp(OwnReasonText(OwnReason::far_off), "far") == 0);
}
void TestHostOwnMachine() {
    HostOwn e;
    CHECK(!HostTake(e, 1000, false) && e.owner == Owner::host && e.hold_until == 1000 + kRefuseHoldMs && e.epoch == 0);
    e = HostOwn{};
    CHECK(HostTake(e, 1000, true) && e.owner == Owner::guest && e.pending && e.frozen && e.epoch == 1 && e.hold_until == 1000 + kHoldMs);
    CHECK(!HostTake(e, 1100, true));                                  // already hers
    CHECK(HostOnAck(e, 0, 0, 1100) == AckAct::ignore);                // another epoch
    CHECK(HostOnAck(e, 1, 0, 1100) == AckAct::taken && !e.pending && e.frozen);
    CHECK(HostOnAck(e, 1, 0, 1200) == AckAct::ignore);                // a repeat
    CHECK(HostBack(e, 20000) && e.owner == Owner::host && e.pending && e.frozen && e.epoch == 2);
    CHECK(!HostBackTimedOut(e, 23000) && HostBackTimedOut(e, 23001) && !e.pending && !e.frozen);
    e = HostOwn{};
    HostTake(e, 0, true);
    CHECK(HostOnAck(e, 1, 2, 300) == AckAct::refused_back && e.owner == Owner::host && !e.pending && !e.frozen && e.epoch == 2 && e.hold_until == 300 + kRefuseHoldMs);
    e = HostOwn{};
    HostTake(e, 0, true);
    HostOnAck(e, 1, 0, 100);
    HostBack(e, 15000);
    CHECK(HostOnAck(e, 2, 1, 15200) == AckAct::release && !e.frozen && !e.pending && e.owner == Owner::host);
    // a reset
    e = HostOwn{};
    HostTake(e, 0, true);
    HostResetEntry(e, 50);
    CHECK(e.owner == Owner::host && !e.pending && !e.frozen && e.epoch == 2);
    // the epoch wraps
    e = HostOwn{};
    e.epoch = 65535;
    CHECK(HostTake(e, 0, true) && e.epoch == 0);
}
void TestGuestOnOwn() {
    GuestOwn g;
    CHECK(GuestOnOwn(g, 1, Owner::guest) == GuestAct::take && g.known && g.epoch == 1);
    g.owned = true;  // (the caller, after the release)
    CHECK(GuestOnOwn(g, 1, Owner::guest) == GuestAct::ack_taken);   // equal: idempotent
    CHECK(GuestOnOwn(g, 0, Owner::host) == GuestAct::ignore);       // older
    CHECK(GuestOnOwn(g, 2, Owner::host) == GuestAct::release && g.epoch == 2);
    g.owned = false;
    CHECK(GuestOnOwn(g, 2, Owner::host) == GuestAct::ack_released);
    CHECK(GuestOnOwn(g, 3, Owner::host) == GuestAct::ack_released);  // a back for one she never took
    // the u16 wrap: 65535 -> 0 is newer
    GuestOwn w;
    CHECK(GuestOnOwn(w, 65535, Owner::guest) == GuestAct::take);
    w.owned = true;
    CHECK(GuestOnOwn(w, 0, Owner::host) == GuestAct::release);
    CHECK(GuestOnOwn(w, 65534, Owner::guest) == GuestAct::ignore);
    CHECK(EpochNewer(0, 65535) && !EpochNewer(65535, 0) && !EpochNewer(5, 5));
    CHECK(GenNewer(1, 0xFFFFFFFFu) && GenNewer(7, 6) && !GenNewer(6, 7));
}
// 10 000 random sequences of one enemy's hand-overs: the host's decisions through HostDecide (random distances, phases, damage,
// outcomes, holds), both directions' reliable in-order messages delayed 0..400 ms and one in 20 by 2.5..6 s (a stalled link),
// the guest refusing one take in 10, resets (OWNRESET). Two thinking copies only inside a bounded window: a reset's announce
// window (until she has the OWNRESET) or a back whose OWNACK timed out while her OWN(host) is still in flight (until she has
// it); both at most the longest delay. Zero thinking only while a hand-over is in flight (two ack timeouts and a 2 Hz decision at most); both
// tables equal at the end.
void TestOwnProperty() {
    std::uint32_t rng = 12345;
    auto rnd = [&](unsigned n) {
        rng = rng * 1664525u + 1013904223u;
        return (rng >> 8) % n;
    };
    constexpr double kLongMin = 2500, kLongMax = 6000;
    auto delay = [&]() { return rnd(20) == 0 ? kLongMin + rnd(static_cast<unsigned>(kLongMax - kLongMin) + 1) : static_cast<double>(rnd(401)); };
    struct Msg {
        int type;  // 0 OWN, 1 ACK, 2 RESET
        std::uint16_t epoch;
        Owner owner;
        std::uint8_t result;
        std::uint32_t gen;
        double at;
    };
    unsigned two_thinking = 0, bad_end = 0, takes = 0, backs = 0, refusals = 0, timeouts = 0, timeout_two = 0, reset_two = 0;
    double worst_zero = 0, worst_reset_window = 0, worst_timeout_window = 0;
    for (int run = 0; run < 10000; ++run) {
        HostOwn e;
        GuestOwn g;
        std::uint32_t hgen = 1, ggen = 1;
        std::vector<Msg> to_g, to_h;
        double now = 0, zero_since = -1, reset_since = -1, timeout_since = -1;
        std::uint16_t timeout_epoch = 0;
        const int steps = 200 + static_cast<int>(rnd(400));
        auto ack = [&](std::uint16_t ep, Owner o, std::uint8_t res) { to_h.push_back(Msg{1, ep, o, res, ggen, now + delay()}); };
        auto send = [&](Owner o) { to_g.push_back(Msg{0, e.epoch, o, 0, hgen, now + delay()}); };
        for (int st = 0; st <= steps + 400; ++st, now += 50) {
            const bool live = st < steps;  // then only drain
            // deliveries (in order: a later message never overtakes)
            for (auto* q : {&to_g, &to_h}) {
                for (std::size_t i = 1; i < q->size(); ++i) (*q)[i].at = (std::max)((*q)[i].at, (*q)[i - 1].at);
            }
            while (!to_g.empty() && to_g.front().at <= now) {
                const Msg m = to_g.front();
                to_g.erase(to_g.begin());
                if (m.type == 2) {
                    if (GenNewer(m.gen, ggen)) ggen = m.gen, g = GuestOwn{}, timeout_since = -1;  // frozen again
                    if (m.gen == hgen) reset_since = -1;  // the newest reset is in (an older one's window runs on)
                    continue;
                }
                if (m.gen != ggen) continue;
                switch (GuestOnOwn(g, m.epoch, m.owner)) {
                    case GuestAct::take:
                        if (rnd(10) == 0) ++refusals, ack(m.epoch, Owner::host, 2);  // refused: hers never unfroze
                        else g.owned = true, ack(m.epoch, Owner::guest, 0);
                        break;
                    case GuestAct::release: g.owned = false, ack(m.epoch, Owner::host, 1); break;
                    case GuestAct::ack_taken: ack(m.epoch, Owner::guest, 0); break;
                    case GuestAct::ack_released: ack(m.epoch, Owner::host, 1); break;
                    case GuestAct::ignore: break;
                }
                // she has the timed-out back (or a newer OWN): that window is over
                if (timeout_since >= 0 && (m.epoch == timeout_epoch || EpochNewer(m.epoch, timeout_epoch))) timeout_since = -1;
            }
            while (!to_h.empty() && to_h.front().at <= now) {
                const Msg m = to_h.front();
                to_h.erase(to_h.begin());
                if (m.gen == hgen) HostOnAck(e, m.epoch, m.result, now);
            }
            // the host's decisions (2 Hz, as OwnHostTick), through HostDecide
            if (live && st % 10 == 0) {
                OwnIn oi;
                oi.owner = e.owner, oi.pending = e.pending;
                oi.d_g = rnd(30) == 0 ? -1.0 : static_cast<double>(rnd(800)) / 10.0;
                oi.d_h = rnd(30) == 0 ? -1.0 : oi.d_g + static_cast<double>(rnd(1200)) / 10.0 - 30.0;
                const unsigned ph = rnd(8) < 6 ? rnd(3) : rnd(7);  // mostly calm; 6: unknown
                oi.phase = ph == 6 ? kPhaseUnknown : static_cast<std::uint8_t>(ph);
                oi.cp_phase = static_cast<std::uint8_t>(rnd(4) == 0 ? rnd(6) : 0);
                oi.damaged = rnd(8) == 0;
                oi.terminal = rnd(15) == 0;
                oi.guest_ok = rnd(20) != 0, oi.host_ok = rnd(20) != 0;
                oi.hold_over = now >= e.hold_until;
                oi.silence_ms = rnd(40) == 0 ? 3500.0 : 100.0;
                oi.unrealized_guest = rnd(60) == 0;
                oi.range_m = 270, oi.ack_wait_ms = now - e.t_sent;
                oi.forced = rnd(80) == 0;
                const OwnVerdict v = HostDecide(oi);
                if (e.owner == Owner::host && !e.pending && v.act == OwnAct::take) {
                    if (HostTake(e, now, rnd(20) != 0)) ++takes, send(Owner::guest);
                } else if (e.owner == Owner::guest && (v.act == OwnAct::back || v.act == OwnAct::forced_back)) {
                    if (HostBack(e, now)) ++backs, send(Owner::host);
                }
                if (rnd(400) == 0) {
                    HostResetEntry(e, now);
                    ++hgen;
                    to_g.push_back(Msg{2, 0, Owner::host, 0, hgen, now + delay()});
                    reset_since = now;  // until she has the OWNRESET (what was in flight before it still lands first)
                    timeout_since = -1;
                }
            }
            if (HostBackTimedOut(e, now)) ++timeouts, timeout_since = now, timeout_epoch = e.epoch;
            const bool host_thinks = !e.frozen, guest_thinks = g.owned;
            if (host_thinks && guest_thinks) {
                if (reset_since >= 0) ++reset_two, worst_reset_window = (std::max)(worst_reset_window, now - reset_since);
                else if (timeout_since >= 0) ++timeout_two, worst_timeout_window = (std::max)(worst_timeout_window, now - timeout_since);
                else ++two_thinking;
            }
            if (!host_thinks && !guest_thinks) {
                if (zero_since < 0) zero_since = now;
                worst_zero = (std::max)(worst_zero, now - zero_since);
            } else {
                zero_since = -1;
            }
        }
        // the end: nothing in flight, both tables agree
        if (!to_g.empty() || !to_h.empty() || e.pending || ((e.owner == Owner::guest) != g.owned)) ++bad_end;
    }
    CHECK(two_thinking == 0);
    CHECK(bad_end == 0);
    // a take whose OWN or OWNACK is stalled: forced back at the ack timeout (at the next 2 Hz decision), released at the back's
    // timeout: two ack timeouts and one decision period at most
    CHECK(worst_zero <= 2 * kAckTimeoutMs + 500 + 100);
    CHECK(worst_reset_window <= kLongMax + 50);    // a reset's announce window: the delay of its OWNRESET
    CHECK(worst_timeout_window <= kLongMax + 50);  // a timed-out back: the delay of her OWN(host)
    // the paths are reached: takes, backs, refusals, timeouts, and both windows
    CHECK(takes > 1000 && backs > 100 && refusals > 50 && timeouts > 20 && timeout_two > 0 && reset_two > 0);
    std::printf("own property: two-thinking outside a window %u (in a timeout window %u ticks, max %.0f ms; in a reset window %u ticks, max %.0f ms), bad end %u, "
                "worst zero %.0f ms (takes %u backs %u refusals %u timeouts %u)\n",
                two_thinking, timeout_two, worst_timeout_window, reset_two, worst_reset_window, bad_end, worst_zero, takes, backs, refusals, timeouts);
}
void TestPoseAlloc() {
    PoseAlloc a;
    // capture takes up to its limit
    for (int i = 0; i < 6; ++i) CHECK(a.Take(PoseAlloc::kCapture, 6) == i);
    CHECK(a.Take(PoseAlloc::kCapture, 6) == -1);
    // apply first: the 2 free, then a capture's (stolen, from the top)
    bool stolen = true;
    CHECK(a.Take(PoseAlloc::kApply, 6, &stolen) == 6 && !stolen);
    CHECK(a.Take(PoseAlloc::kApply, 6, &stolen) == 7 && !stolen);
    CHECK(a.Take(PoseAlloc::kApply, 6, &stolen) == 5 && stolen);
    CHECK(a.Count(PoseAlloc::kApply) == 3 && a.Count(PoseAlloc::kCapture) == 5);
    // the apply limit
    for (int i = 0; i < 3; ++i) a.Take(PoseAlloc::kApply, 6);
    CHECK(a.Count(PoseAlloc::kApply) == 6 && a.Take(PoseAlloc::kApply, 6) == -1);
    CHECK(a.Count(PoseAlloc::kApply) + a.Count(PoseAlloc::kCapture) <= kPoseSlots);
    a.Free(5);
    CHECK(a.At(5) == PoseAlloc::kFree && a.Count(PoseAlloc::kApply) == 5);
    // the probe's slot 7
    {  // round 35 S1: the boss slot takes a free one only and yields to any MULE take that finds none free
        PoseAlloc c;
        CHECK(c.Take(PoseAlloc::kBoss, 1) == 0 && c.At(0) == PoseAlloc::kBoss && c.Take(PoseAlloc::kBoss, 1) == -1);
        for (int i = 1; i < 8; ++i) CHECK(c.Take(PoseAlloc::kCapture, 8) == i);
        bool st = true;
        CHECK(c.Take(PoseAlloc::kApply, 6, &st) == 0 && !st && c.At(0) == PoseAlloc::kApply && c.Count(PoseAlloc::kBoss) == 0);
        PoseAlloc d;
        for (int i = 0; i < 7; ++i) CHECK(d.Take(PoseAlloc::kCapture, 8) == i);
        CHECK(d.Take(PoseAlloc::kBoss, 1) == 7 && d.Take(PoseAlloc::kCapture, 8) == 7 && d.Count(PoseAlloc::kCapture) == 8);
        CHECK(d.Take(PoseAlloc::kBoss, 1) == -1);  // nothing free: the boss never steals
        PoseAlloc e;
        e.SetProbing(true);
        for (int i = 0; i < 7; ++i) CHECK(e.Take(PoseAlloc::kApply, 8) == i);
        CHECK(e.Take(PoseAlloc::kBoss, 1) == -1 && e.At(7) == PoseAlloc::kFree);  // the probe's slot 7 stays
    }
    PoseAlloc b;
    b.SetProbing(true);
    for (int i = 0; i < 7; ++i) CHECK(b.Take(PoseAlloc::kApply, 8) == i);
    CHECK(b.Take(PoseAlloc::kApply, 8) == -1 && b.At(7) == PoseAlloc::kFree);
    b.SetProbing(false);
    CHECK(b.Take(PoseAlloc::kApply, 8) == 7);
    CHECK(b.Take(PoseAlloc::kFree, 8) == -1);
}
// Round 23 B (design 7.2): the mirror diagnostics' gates, the not-holding rule, the in-vehicle test and the keys.
void TestMirrorsB() {
    // diagnostics: the worst line while p95 is above 5 m; one full line per id the first time it is above 20 m
    CHECK(!MirrorWorstDue(5.0) && MirrorWorstDue(5.01) && !MirrorWorstDue(0));
    CHECK(MirrorFirstFull(20.5, false) && !MirrorFirstFull(20.5, true) && !MirrorFirstFull(20.0, false));
    // the teleport ring: the newest 3 within the window
    TeleportRing r;
    CHECK(r.Within(0, 2000) == 0);
    r.Note(1000);
    r.Note(1500);
    CHECK(r.Within(1500, 2000) == 2);
    CHECK(!NotHolding(true, 50.0, r.Within(1500, 2000)));  // 2 teleports: not yet
    r.Note(2000);
    CHECK(r.Within(2000, 2000) == 3);
    CHECK(NotHolding(true, 10.5, r.Within(2000, 2000)));
    CHECK(!NotHolding(true, 10.0, r.Within(2000, 2000)));  // 10 m: holding (above 10 only)
    CHECK(!NotHolding(false, 200.0, r.Within(2000, 2000)));  // enemy_mirror_hold_check=0
    CHECK(r.Within(3000, 2000) == 3);                         // 1000 is exactly 2 s old: in
    CHECK(r.Within(3001, 2000) == 2);                         // ... and out a millisecond later
    CHECK(!NotHolding(true, 100.0, r.Within(3001, 2000)));
    r.Note(3001);  // the ring keeps the newest 3: 1500 2000 3001
    CHECK(r.Within(3001, 2000) == 3 && r.Within(3600, 2000) == 2);
    // the 500 ms teleport gap allows at most 5 in 2 s; 3 is reached after 1 s of not holding
    TeleportRing g;
    for (int i = 0; i < 5; ++i) g.Note(10000 + 500.0 * i);
    CHECK(g.Within(12000, 2000) == 3);
    CHECK(g.Within(9000, 2000) == 0);  // none at or before 9000
    g.Reset();
    CHECK(g.Within(12000, 2000) == 0 && g.head == 0);
    // retried every 5 s
    CHECK(!NotHoldRetry(4999) && NotHoldRetry(5000) && NotHoldRetry(60000));
    // the in-vehicle test: the parent chain first, else the ride fields (the byte checks passed)
    CHECK(!SeatedByRide(kVehicleIdNone, 0));        // the constructor's none
    CHECK(!SeatedByRide(0xFFFFFFFFu, 0));           // none in the low 21 bits
    CHECK(!SeatedByRide(0, 0));                     // zero (never a vehicle id seen)
    CHECK(!SeatedByRide(0x1234, -1));               // no seat
    CHECK(!SeatedByRide(0x1234, 16));               // out of range
    CHECK(SeatedByRide(0x1234, 0) && SeatedByRide(0xFFE01234u, 15));
    CHECK(VehicleTest(true, false, kVehicleIdNone, -1) == VehTest::parent);
    CHECK(VehicleTest(true, true, 0x1234, 0) == VehTest::parent);  // the parent wins
    CHECK(VehicleTest(false, true, 0x1234, 1) == VehTest::ride);
    CHECK(VehicleTest(false, false, 0x1234, 1) == VehTest::none);  // ride fields off (a byte check failed, or a read fault)
    CHECK(VehicleTest(false, true, kVehicleIdNone, -1) == VehTest::none);
    // round 23 D: the truck rules name it a driver (last: the parent chain and the ride fields first)
    CHECK(VehicleTest(false, false, kVehicleIdNone, -1, true) == VehTest::driver);
    CHECK(VehicleTest(false, true, 0x1234, 1, true) == VehTest::ride);
    CHECK(VehicleTest(true, true, 0x1234, 1, true) == VehTest::parent);
    CHECK(VehicleTest(false, true, kVehicleIdNone, -1, false) == VehTest::none);
    CHECK(std::strcmp(VehTestText(VehTest::driver), "a truck's driver seat (unit +0x158)") == 0);
    CHECK(std::strcmp(VehTestText(VehTest::ride), "the actor's +0xE20 / +0x3C0") == 0 && std::strcmp(VehTestText(VehTest::none), "none") == 0);
    CHECK(std::strcmp(VehicleSideText(true, true), "both copies") == 0 && std::strcmp(VehicleSideText(false, true), "the owner's copy") == 0 &&
          std::strcmp(VehicleSideText(true, false), "our copy") == 0 && std::strcmp(VehicleSideText(false, false), "neither") == 0);
    // the lease: released to its own game when either copy is in a vehicle (only with the check on)
    LeaseIn l;
    l.frozen_by_us = true;
    l.in_vehicle_host = true;
    CHECK(Lease(l) == LeaseVerdict::keep);  // vehicle_check off: the old behaviour
    l.vehicle_check = true;
    CHECK(Lease(l) == LeaseVerdict::release_vehicle && Releases(LeaseVerdict::release_vehicle));
    l.in_vehicle_host = false, l.in_vehicle_here = true;
    CHECK(Lease(l) == LeaseVerdict::release_vehicle);
    l.in_vehicle_here = false;
    CHECK(Lease(l) == LeaseVerdict::keep);
    l.in_vehicle_here = true, l.frame_age_ms = 1600;
    CHECK(Lease(l) == LeaseVerdict::release_silence);  // silence first
    l.frame_age_ms = 0, l.off = true;
    CHECK(Lease(l) == LeaseVerdict::release_off);
    CHECK(std::strcmp(LeaseText(LeaseVerdict::release_vehicle), "in a vehicle") == 0);
    // entry: refused while the owner's entry says in a vehicle
    EligibleIn e;
    e.host_in_vehicle = true;
    CHECK(Eligible(e) == Refusal::host_in_vehicle);
    CHECK(std::strstr(RefusalText(Refusal::host_in_vehicle), "in a vehicle on the host") != nullptr);
    e.in_vehicle = true;
    CHECK(Eligible(e) == Refusal::in_vehicle);
    // round 28 T1 (vehicle_mule_v3): the host's copy seated in the truck she follows
    {
        LeaseIn s;
        s.frozen_by_us = true, s.vehicle_check = true, s.in_vehicle_host = true;
        CHECK(Lease(s) == LeaseVerdict::release_vehicle);  // V3 not live: as before
        s.v3_live = true, s.v3_seat = true;
        CHECK(Lease(s) == LeaseVerdict::seated && !Releases(LeaseVerdict::seated) && SeatedV3(s));
        CHECK(std::strcmp(LeaseText(LeaseVerdict::seated), "seated in a V3 truck") == 0);
        CHECK(DownLease(true, true, LeaseVerdict::seated, DownIn{}) == DownAct::usual);  // the down hold leaves it to the seat rule
        LeaseIn x = s;
        x.v3_seat = false, x.v3_unseated_ms = 0;
        CHECK(Lease(x) == LeaseVerdict::seated);  // boarded before the follower attached: it waits
        x.v3_unseated_ms = kV3SeatWaitMs - 1;
        CHECK(Lease(x) == LeaseVerdict::seated);
        x.v3_unseated_ms = kV3SeatWaitMs;
        CHECK(Lease(x) == LeaseVerdict::release_vehicle);  // no truck of hers came: the V2 release
        x = s, x.v3_live = false;
        CHECK(Lease(x) == LeaseVerdict::release_vehicle);
        x = s, x.in_vehicle_here = true;
        CHECK(Lease(x) == LeaseVerdict::release_vehicle);  // our copy in a vehicle here: not ours to hide
        x = s, x.vehicle_check = false;
        CHECK(Lease(x) == LeaseVerdict::keep);  // enemy_mirror_vehicle 0: the old behaviour
        x = s, x.in_vehicle_host = false;
        CHECK(Lease(x) == LeaseVerdict::keep);  // out of the truck on the host: driven again
        x = s, x.host_guard = true, x.host_realized = false;
        CHECK(Lease(x) == LeaseVerdict::release_host_unrealized);  // unloaded there: given back
        x = s, x.host_guard = true, x.host_hidden = true;
        CHECK(Lease(x) == LeaseVerdict::seated);  // seated MULEs may read hidden there: the seat wins
        x = s, x.host_guard = true, x.host_far_m = 1500, x.host_dist_m = 2000;
        CHECK(Lease(x) == LeaseVerdict::seated);  // the truck drove away from the host's Sam
        x = s, x.dist_m = 400;
        CHECK(Lease(x) == LeaseVerdict::seated);  // beyond her radius: still the same truck
        x = s, x.frame_age_ms = 1600;
        CHECK(Lease(x) == LeaseVerdict::release_silence);  // silence first
        x = s, x.off = true;
        CHECK(Lease(x) == LeaseVerdict::release_off);
        x = s, x.bit14_now = false;
        CHECK(Lease(x) == LeaseVerdict::forget_taken);
        x = s, x.hold = true;
        CHECK(Lease(x) == LeaseVerdict::hold);
        x = s, x.hold_vehicle_single = true;
        CHECK(Lease(x) == LeaseVerdict::seated);
        // entry: a host copy in a vehicle is taken when it sits in her V3 truck (then seated), not when hers sits in one
        EligibleIn ev;
        ev.host_in_vehicle = true;
        CHECK(Eligible(ev) == Refusal::host_in_vehicle);
        ev.v3_seat = true;
        CHECK(Eligible(ev) == Refusal::ok);
        ev.host_hidden = true, ev.entry_err_max_m = 20, ev.entry_err_m = 200, ev.host_dist_m = 5000, ev.host_far_m = 1500;
        CHECK(Eligible(ev) == Refusal::ok);  // seated: not placed, hidden here
        ev.v3_seat = false, ev.host_in_vehicle = false;
        CHECK(Eligible(ev) == Refusal::host_hidden);
        ev.v3_seat = true, ev.host_in_vehicle = true, ev.host_realized = false;
        CHECK(Eligible(ev) == Refusal::host_unrealized);  // unloaded there: never
        ev.host_realized = true;
        ev.in_vehicle = true;
        CHECK(Eligible(ev) == Refusal::in_vehicle);
    }
    // round 45 (M11 G99): the follower's lag and the MULE's exit as a seat verdict
    {
        CHECK(SeatLagKeeps(true, 0) && SeatLagKeeps(true, kV3SeatLagM) && !SeatLagKeeps(true, kV3SeatLagM + 0.1));
        CHECK(!SeatLagKeeps(false, 6) && !SeatLagKeeps(true, -1));
        LeaseIn s;
        s.frozen_by_us = true, s.vehicle_check = true, s.in_vehicle_host = true, s.v3_live = true;
        s.v3_seat = false, s.v3_unseated_ms = kV3SeatWaitMs + 500;
        CHECK(Lease(s) == LeaseVerdict::release_vehicle);  // no truck within 5 m for 3 s: the round 28 release
        s.v3_lag_seat = true;
        CHECK(Lease(s) == LeaseVerdict::seated && SeatedV3(s));  // her follower of its truck lags: still seated
        s.host_guard = true, s.host_realized = false;
        CHECK(Lease(s) == LeaseVerdict::release_host_unrealized);  // unloaded there: given back, lag or not
        // the exit clock
        CHECK(SeatExitSince(0, true, false, 5000) == 5000);    // out of the vehicle while seated here: starts
        CHECK(SeatExitSince(5000, true, false, 6000) == 5000); // kept
        CHECK(SeatExitSince(5000, true, true, 6000) == 0);     // in a vehicle again
        CHECK(SeatExitSince(5000, false, false, 6000) == 0);   // no longer seated here (shown, released)
        CHECK(SeatExitSince(0, false, false, 6000) == 0);
        CHECK(SeatExitSince(0, true, false, 0) > 0);           // a clock at 0 still starts
        LeaseIn x;
        x.frozen_by_us = true, x.vehicle_check = true, x.v3_live = true, x.in_vehicle_host = false;
        x.v3_exit_ms = 0, x.v3_exit_clear = false;
        CHECK(Lease(x) == LeaseVerdict::seat_exit && SeatExitV3(x) && !Releases(LeaseVerdict::seat_exit));
        CHECK(std::strcmp(LeaseText(LeaseVerdict::seat_exit), "getting out of a V3 truck") == 0);
        x.v3_exit_ms = kV3ExitWaitMs - 1;
        CHECK(Lease(x) == LeaseVerdict::seat_exit);
        x.v3_exit_ms = kV3ExitWaitMs;
        CHECK(Lease(x) == LeaseVerdict::keep);  // the wait ended: shown and placed at the host's frames
        x.v3_exit_ms = 500, x.v3_exit_clear = true;
        CHECK(Lease(x) == LeaseVerdict::keep);  // clear of her truck: shown at once
        x.v3_exit_clear = false, x.v3_exit_ms = -1;
        CHECK(Lease(x) == LeaseVerdict::keep);  // never seated here: no exit wait
        x.v3_exit_ms = 500, x.v3_live = false;
        CHECK(Lease(x) == LeaseVerdict::keep);  // V3 not live
        x.v3_live = true, x.in_vehicle_here = true;
        CHECK(Lease(x) == LeaseVerdict::release_vehicle);  // her own copy in a vehicle: not ours
        x.in_vehicle_here = false, x.host_guard = true, x.host_realized = false;
        CHECK(Lease(x) == LeaseVerdict::release_host_unrealized);
        x.host_guard = false, x.frame_age_ms = 1600;
        CHECK(Lease(x) == LeaseVerdict::release_silence);  // silence first
        x.frame_age_ms = 0, x.in_vehicle_host = true, x.v3_seat = true;
        CHECK(Lease(x) == LeaseVerdict::seated);  // back in: seated wins
        // the corpse and carry rules leave it to the seat rule
        CorpseIn ci;
        ci.on = true, ci.dead = true, ci.lease = LeaseVerdict::seat_exit;
        CHECK(CorpseLease(ci) == CorpseAct::usual);
        DownCarryIn di;
        di.on = true, di.down = true, di.have_rec = true, di.state = CorpseState::carried, di.lease = LeaseVerdict::seat_exit;
        CHECK(DownCarryLease(di) == CarryAct::usual);
        CHECK(DownLease(true, true, LeaseVerdict::seat_exit, DownIn{}) == DownAct::usual);
        // the host's ride fields still name the truck after the MULE got out: out here after 1 s clear and unlisted
        CHECK(V3GotOutNow(true, true, true, false));
        CHECK(!V3GotOutNow(false, true, true, false));  // never seated here
        CHECK(!V3GotOutNow(true, false, true, false));  // her truck unknown: cannot tell
        CHECK(!V3GotOutNow(true, true, false, false));  // within her truck's box
        CHECK(!V3GotOutNow(true, true, true, true));    // a fresh occupant record names it
        double since = V3GotOutSince(0, true, 10000);
        CHECK(since == 10000 && !V3GotOut(since, 10000) && !V3GotOut(since, 10000 + kV3GotOutMs - 1) && V3GotOut(since, 10000 + kV3GotOutMs));
        CHECK(V3GotOutSince(since, true, 10500) == 10000 && V3GotOutSince(since, false, 10500) == 0 && !V3GotOut(0, 99999));
        CHECK(V3GotOutSince(0, true, 0) > 0);
        CHECK(V3GotOutKeep(true, true, false));    // his test still stale: kept out
        CHECK(!V3GotOutKeep(true, false, false));  // his test says out: the flag is done
        CHECK(!V3GotOutKeep(true, true, true));    // named in a record again: boarded again
        CHECK(!V3GotOutKeep(false, true, false));
    }
    // the keys
    cfgval::MirrorKeys k;
    CHECK(k.hold_check && k.vehicle);
    CHECK(cfgval::SetMirrorKey(k, "enemy_mirror_hold_check", false) && !k.hold_check && k.vehicle);
    CHECK(cfgval::SetMirrorKey(k, "enemy_mirror_vehicle", false) && !k.vehicle);
    CHECK(!cfgval::SetMirrorKey(k, "enemy_mirror", true) && !k.hold_check);
}

}  // namespace

// ---------------------------------------------------------------- P1c (round 21): ownership per camp
void TestCampGeometry() {
    // a loose MULE (a camp of one, r 10 m) gets P1b's distances exactly
    CHECK(CampR(0) == kCampRMinM && CampR(500) == kCampRMaxM && CampR(55) == 55);
    CHECK(CampEngage(CampR(0)) == kTakeM);
    CHECK(CampMargin(CampR(0)) == kTakeMarginM);
    CHECK(CampLeft(CampR(0)) == kBackFarM);
    // a big camp: wider, capped
    CHECK(CampEngage(60) == 90 && CampMargin(60) == 28 && CampLeft(60) == 110);
    CHECK(CampEngage(120) == kCampEngageMaxM && CampMargin(120) == kCampMarginMaxM);
    // monotonic in r
    for (double r = 10; r < 120; r += 5) {
        CHECK(CampEngage(r) <= CampEngage(r + 5));
        CHECK(CampMargin(r) <= CampMargin(r + 5));
        CHECK(CampLeft(r) > CampEngage(r));  // hysteresis: she leaves farther out than she engages
    }
}

CampIn CalmCamp() {
    CampIn c;
    c.owner = Owner::host, c.r = 10, c.d_g = 20, c.d_h = 80, c.phase = 0, c.cp_phase = 0, c.members = 4, c.takeable = 4;
    return c;
}

bool TakeBlocked(const CampIn& in, const char* want) {
    const char* b = CampTakeBlock(in);
    return b && std::strcmp(b, want) == 0 && CampDecide(in).act == OwnAct::none;
}

// (round 27 M4) take first: a calm host camp she is closing on, our Sam far, holds her stimulus off until the take (20 s at most)
void TestCampTakeFirst() {
    const CampIn c = CalmCamp();
    CHECK(CampTakeFirst(c, 0));
    CHECK(CampTakeFirst(c, kTakeFirstCloseMaxMs - 1));
    CHECK(!CampTakeFirst(c, kTakeFirstCloseMaxMs));  // a blocked take never hides her for good
    { CampIn x = c; x.d_g = 200, x.d_h = 400; CHECK(CampTakeFirst(x, 0)); }  // her approach: no engage distance in the rule
    { CampIn x = c; x.cp_phase = kPhaseCaution; CHECK(!CampTakeFirst(x, 0)); }  // alerted
    { CampIn x = c; x.cp_phase = kPhaseUnknown; CHECK(CampTakeFirst(x, 0)); }   // a loose camp: no CP phase
    { CampIn x = c; x.phase = kPhaseCaution; CHECK(!CampTakeFirst(x, 0)); }
    { CampIn x = c; x.phase = kPhaseUnknown; CHECK(!CampTakeFirst(x, 0)); }
    { CampIn x = c; x.d_g = 5, x.d_h = 24; CHECK(!CampTakeFirst(x, 0)); }  // Sam within 25 m
    { CampIn x = c; x.d_h = 34.9; CHECK(!CampTakeFirst(x, 0)); }           // the margin short
    { CampIn x = c; x.d_h = 35; CHECK(CampTakeFirst(x, 0)); }              // exactly the margin
    { CampIn x = c; x.owner = Owner::guest; CHECK(!CampTakeFirst(x, 0)); }
    { CampIn x = c; x.pending = true; CHECK(!CampTakeFirst(x, 0)); }
    { CampIn x = c; x.parts_ok = false; CHECK(!CampTakeFirst(x, 0)); }
    { CampIn x = c; x.members = kCampMaxMembers + 1; CHECK(!CampTakeFirst(x, 0)); }
    { CampIn x = c; x.takeable = 0; CHECK(!CampTakeFirst(x, 0)); }
    { CampIn x = c; x.host_loaded = false; CHECK(!CampTakeFirst(x, 0)); }
    { CampIn x = c; x.d_g = -1; CHECK(!CampTakeFirst(x, 0)); }
    { CampIn x = c; x.d_h = -1; CHECK(!CampTakeFirst(x, 0)); }
    { CampIn x = c; x.guest_ok = false; CHECK(!CampTakeFirst(x, 0)); }
    { CampIn x = c; x.host_ok = false; CHECK(!CampTakeFirst(x, 0)); }
    // the hold, her cap and one-at-a-time do not end it (the take waits; close_ms bounds that)
    { CampIn x = c; x.hold_over = false; CHECK(CampTakeFirst(x, 0)); }
}

void TestCampTake() {
    const CampIn c = CalmCamp();
    CHECK(CampTakeBlock(c) == nullptr);
    CHECK(CampDecide(c).act == OwnAct::take && CampDecide(c).reason == OwnReason::proximity);
    // the log order: each block shows while every earlier one is clear
    { CampIn x = c; x.owner = Owner::guest; CHECK(CampTakeBlock(x) && std::strcmp(CampTakeBlock(x), "not the host's") == 0); }
    { CampIn x = c; x.pending = true; CHECK(TakeBlocked(x, "pending")); }
    { CampIn x = c; x.parts_ok = false; CHECK(TakeBlocked(x, "parts")); }
    { CampIn x = c; x.members = kCampMaxMembers + 1; CHECK(TakeBlocked(x, "too big")); }
    { CampIn x = c; x.takeable = 0; CHECK(TakeBlocked(x, "nothing to take (down, held or unread on the host)")); }
    { CampIn x = c; x.d_g = 41; CHECK(TakeBlocked(x, "the guest beyond its engage distance")); }
    { CampIn x = c; x.d_g = -1; CHECK(TakeBlocked(x, "the guest beyond its engage distance")); }
    { CampIn x = c; x.d_h = 34.9; CHECK(TakeBlocked(x, "the host not its margin farther")); }
    { CampIn x = c; x.d_h = 35; CHECK(CampTakeBlock(x) == nullptr); }  // exactly the margin: taken
    { CampIn x = c; x.d_g = 5, x.d_h = 24; CHECK(TakeBlocked(x, "the host within 25 m")); }
    { CampIn x = c; x.phase = kPhaseCaution; CHECK(TakeBlocked(x, "a member's phase")); }
    { CampIn x = c; x.phase = kPhaseUnknown; CHECK(TakeBlocked(x, "a member's phase")); }
    { CampIn x = c; x.cp_phase = kPhaseCaution; CHECK(TakeBlocked(x, "the camp's phase")); }
    { CampIn x = c; x.cp_phase = kPhaseUnknown; CHECK(CampTakeBlock(x) == nullptr); }  // a loose camp: no CP phase
    { CampIn x = c; x.guest_ok = false; CHECK(TakeBlocked(x, "the guest (a cutscene, refusals)")); }
    { CampIn x = c; x.host_ok = false; CHECK(TakeBlocked(x, "the host (a cutscene, a save, the guards)")); }
    { CampIn x = c; x.hold_over = false; CHECK(TakeBlocked(x, "the hold")); }
    { CampIn x = c; x.guest_owned = kMaxGuestOwnedMembers - 3; CHECK(TakeBlocked(x, "her cap")); }
    { CampIn x = c; x.guest_owned = kMaxGuestOwnedMembers - 4; CHECK(CampTakeBlock(x) == nullptr); }
    { CampIn x = c; x.since_change_ms = 500; CHECK(TakeBlocked(x, "one change at a time")); }
    { CampIn x = c; x.other_pending = true; CHECK(TakeBlocked(x, "one change at a time")); }
    // a big camp: her 80 m out is within its engage distance (r 60: 90 m), the host 28 m farther
    {
        CampIn x = c;
        x.r = 60, x.d_g = 80, x.d_h = 108;
        CHECK(CampTakeBlock(x) == nullptr);
        x.d_h = 107;
        CHECK(CampTakeBlock(x) != nullptr);
    }
    // a camp the host has not loaded: her distance alone, reason "unloaded"
    {
        CampIn x = c;
        x.host_loaded = false, x.d_h = -1;
        CHECK(CampDecide(x).act == OwnAct::take && CampDecide(x).reason == OwnReason::unloaded);
        x.d_h = 10;
        CHECK(CampDecide(x).act == OwnAct::take);
        // its phases are stale on the host (the AI does not run there): not a block
        x.d_g = 20, x.phase = 4, x.cp_phase = 4;
        CHECK(CampDecide(x).act == OwnAct::take && CampDecide(x).reason == OwnReason::unloaded);
        x.host_loaded = true, x.d_h = 80;  // loaded again: the phases count
        CHECK(TakeBlocked(x, "a member's phase"));
        x.host_loaded = false;
        x.d_g = 41;
        CHECK(CampDecide(x).act == OwnAct::none);
    }
}

CampIn HerCamp() {
    CampIn c = CalmCamp();
    c.owner = Owner::guest;
    return c;
}

bool Says(const char* got, const char* want) { return got && std::strcmp(got, want) == 0; }

void TestCampBack() {
    const CampIn c = HerCamp();
    CHECK(CampDecide(c).act == OwnAct::none);
    CHECK(Says(CampStaysWhy(c), "she is nearer"));
    // forced, in this order, whatever the phase and the hold
    {
        CampIn x = c;
        x.refused = true, x.forced = true, x.phase = 4, x.hold_over = false;
        CHECK(CampDecide(x).act == OwnAct::forced_back && CampDecide(x).reason == OwnReason::refused);
    }
    { CampIn x = c; x.forced = true, x.phase = 4; CHECK(CampDecide(x).act == OwnAct::forced_back && CampDecide(x).reason == OwnReason::forced); }
    { CampIn x = c; x.pending = true, x.ack_wait_ms = kAckTimeoutMs + 1; CHECK(CampDecide(x).reason == OwnReason::ack_timeout); }
    { CampIn x = c; x.pending = true, x.ack_wait_ms = 100, x.d_g = 500; CHECK(CampDecide(x).act == OwnAct::none); }  // pending: wait
    { CampIn x = c; x.silence_ms = kOwnSilenceMs + 1, x.phase = 4; CHECK(CampDecide(x).reason == OwnReason::silence); }
    { CampIn x = c; x.d_g = 271, x.phase = 4; CHECK(CampDecide(x).reason == OwnReason::range); }
    { CampIn x = c; x.unrealized_guest = true, x.phase = 4; CHECK(CampDecide(x).reason == OwnReason::unrealized); }
    { CampIn x = c; x.unrealized_guest = true, x.host_loaded = false; CHECK(CampDecide(x).act == OwnAct::none); }  // nowhere better to run
    // a member down on her side and no carry: hers
    {
        CampIn x = c;
        x.down_guest = true, x.outcomes_ok = false, x.d_g = 200;
        CHECK(CampDecide(x).act == OwnAct::none);
        CHECK(Says(CampStaysWhy(x), "a member down on her side (no outcome carry)"));
    }
    { CampIn x = c; x.down_guest = true, x.outcomes_ok = true, x.d_g = 61; CHECK(CampDecide(x).act == OwnAct::back); }
    // by proximity only calm and after the hold: the host walking into her fight does not take it
    {
        CampIn x = c;
        x.phase = kPhaseCaution, x.d_h = 5;
        CHECK(CampDecide(x).act == OwnAct::none);
        CHECK(Says(CampStaysWhy(x), "alerted on her side"));
    }
    {
        CampIn x = c;
        x.hold_over = false, x.d_g = 100;
        CHECK(CampDecide(x).act == OwnAct::none);
        CHECK(Says(CampStaysWhy(x), "the hold"));
    }
    { CampIn x = c; x.d_g = 60; CHECK(CampDecide(x).act == OwnAct::none); x.d_g = 60.1; CHECK(CampDecide(x).reason == OwnReason::far_off); }
    { CampIn x = c; x.d_h = 20; CHECK(CampDecide(x).reason == OwnReason::host_near); }
    // the host nearer by the margin, within engage
    { CampIn x = c; x.d_g = 38, x.d_h = 23; CHECK(CampDecide(x).act == OwnAct::back && CampDecide(x).reason == OwnReason::host_nearer); }
    { CampIn x = c; x.d_g = 38, x.d_h = 24; CHECK(CampDecide(x).act == OwnAct::none); }
    {
        CampIn x = c;
        x.r = 60, x.d_g = 100, x.d_h = 72;
        CHECK(CampDecide(x).reason == OwnReason::host_nearer);
        x.d_h = 73;
        CHECK(CampDecide(x).act == OwnAct::none);
    }
    // an unloaded camp: the host's distances do not count for a back either (review rv-correctness R9)
    { CampIn x = c; x.host_loaded = false, x.d_h = 20; CHECK(CampDecide(x).act == OwnAct::none); }
    { CampIn x = c; x.host_loaded = false, x.d_g = 38, x.d_h = 23; CHECK(CampDecide(x).act == OwnAct::none); }
    { CampIn x = c; x.host_loaded = false, x.d_g = 60.1; CHECK(CampDecide(x).reason == OwnReason::far_off); }
    // hysteresis: no place is both a take and a back by proximity, loaded or not
    int both = 0;
    for (bool loaded : {true, false})
        for (double r : {10.0, 40.0, 120.0})
            for (double dg = 0; dg <= 200; dg += 2.5)
                for (double dh = 0; dh <= 200; dh += 2.5) {
                    CampIn t = CalmCamp();
                    t.r = r, t.d_g = dg, t.d_h = dh, t.host_loaded = loaded;
                    CampIn b = HerCamp();
                    b.r = r, b.d_g = dg, b.d_h = dh, b.host_loaded = loaded;
                    if (CampDecide(t).act == OwnAct::take && CampDecide(b).act == OwnAct::back) {
                        if (both++ < 3) std::printf("  take and back at once: loaded %d r %.0f d_g %.1f d_h %.1f\n", loaded ? 1 : 0, r, dg, dh);
                    }
                }
    CHECK(both == 0);
}

void TestCampSplits() {
    // one member's state there splits (review rv-correctness B2, rv-gameplay 1); a cutscene, her cap, an alerted camp, a fault do not
    for (OwnRefuse r : {OwnRefuse::not_mirror, OwnRefuse::not_realized, OwnRefuse::dead, OwnRefuse::held, OwnRefuse::hidden}) {
        CHECK(CampRefuseSplits(static_cast<std::uint8_t>(r)));
        CHECK(!CampRefuseCounts(static_cast<std::uint8_t>(r)));
    }
    for (OwnRefuse r : {OwnRefuse::cutscene, OwnRefuse::cap, OwnRefuse::camp_alerted, OwnRefuse::fault}) {
        CHECK(!CampRefuseSplits(static_cast<std::uint8_t>(r)));
        CHECK(CampRefuseCounts(static_cast<std::uint8_t>(r)));
    }
    // a member dead there stays out of its camp's takes for the world; the other splits 15 s
    CHECK(CampNoTakeMs(static_cast<std::uint8_t>(OwnRefuse::dead)) < 0);
    CHECK(CampNoTakeMs(static_cast<std::uint8_t>(OwnRefuse::held)) == kCampRefuseHoldMs);
    CHECK(CampNoTakeMs(static_cast<std::uint8_t>(OwnRefuse::not_realized)) == kCampRefuseHoldMs);
    CHECK(Says(OwnReasonText(OwnReason::unloaded), "not loaded on the host"));
    CHECK(Says(OwnReasonText(OwnReason::host_nearer), "the host nearer"));
    CHECK(Says(OwnReasonText(static_cast<OwnReason>(15)), "?"));
}

// CampAggregate (review rv-gameplay 15): the per-camp glue, from member states.
CampMember Mem(bool hers, double x, double y = 0) {
    CampMember m;
    m.hers = hers, m.realized_host = true, m.phase = 0, m.takeable = !hers;
    m.pos[0] = x, m.pos[1] = y, m.pos[2] = 0;
    return m;
}
void TestCampAggregate() {
    const double guest[3] = {0, 0, 0}, host[3] = {200, 0, 0};
    {
        // four of the host's, standing: the nearest member's distances, r from the spread, everything takeable
        CampMember m[4] = {Mem(false, 30), Mem(false, 35), Mem(false, 38), Mem(false, 35, 3)};
        CampIn c;
        const CampAgg g = CampAggregate(m, 4, guest, host, c);
        CHECK(g.hers == 0 && g.pend == 0 && c.owner == Owner::host && !c.pending);
        CHECK(c.members == 4 && c.takeable == 4 && c.host_loaded);
        CHECK(std::fabs(c.d_g - 30) < 1e-9 && std::fabs(c.d_h - 162) < 1e-9);
        CHECK(c.r == kCampRMinM && c.phase == 0);
        // unknown places: d_g -1 for a host camp, d_h -1
        CampIn u;
        CampAggregate(m, 4, nullptr, nullptr, u);
        CHECK(u.d_g == -1 && u.d_h == -1);
    }
    {
        // a member she killed (rv-gameplay 1): down there, not standing; the camp's distances from the standing ones; her phase
        // from the standing ones; nothing forced
        CampMember m[3] = {Mem(true, 30), Mem(true, 80), Mem(true, 90)};
        m[0].standing = false, m[0].phase = 4;
        m[1].phase = 1, m[2].phase = 0;
        CampIn c;
        const CampAgg g = CampAggregate(m, 3, guest, host, c);
        CHECK(g.hers == 3 && c.owner == Owner::guest && c.down_guest && !c.forced);
        CHECK(std::fabs(c.d_g - 80) < 1e-9 && c.phase == 1);
        CHECK(!c.unrealized_guest);
        // her place unknown: a range back's 1e9
        CampIn u;
        CampAggregate(m, 3, nullptr, host, u);
        CHECK(u.d_g == 1e9 && CampDecide(u).reason == OwnReason::range);
        // every member down: every member counts for the distances
        for (CampMember& x : m) x.standing = false;
        CampIn d;
        CampAggregate(m, 3, guest, host, d);
        CHECK(std::fabs(d.d_g - 30) < 1e-9 && d.phase == 0);
    }
    {
        // one member seq-held there (a cargo theft, a truck: rv-gameplay 3): never the whole camp back; every settled member for
        // 2 s: back
        CampMember m[3] = {Mem(true, 20), Mem(true, 25), Mem(true, 30)};
        m[0].bad_guest = true, m[0].bad_for_ms = 60000;
        CampIn c;
        CampAggregate(m, 3, guest, host, c);
        CHECK(!c.unrealized_guest && CampDecide(c).act == OwnAct::none);
        for (CampMember& x : m) x.bad_guest = true, x.bad_for_ms = kCampUnrealizedMs - 1;
        CampAggregate(m, 3, guest, host, c);
        CHECK(!c.unrealized_guest);
        for (CampMember& x : m) x.bad_for_ms = kCampUnrealizedMs;
        CampAggregate(m, 3, guest, host, c);
        CHECK(c.unrealized_guest && CampDecide(c).reason == OwnReason::unrealized);
        // a pending member does not count (it sent no frame yet); a camp with none settled is never "unrealized"
        m[0].bad_guest = false, m[0].pending = true;
        CampAggregate(m, 3, guest, host, c);
        CHECK(c.unrealized_guest && c.pending);
        for (CampMember& x : m) x.pending = true;
        CampAggregate(m, 3, guest, host, c);
        CHECK(!c.unrealized_guest);
    }
    {
        // a split camp (rv-gameplay 5): hers plus a straggler of the host's that stands again: taken alone when calm and settled
        CampMember m[3] = {Mem(true, 20), Mem(true, 25), Mem(false, 30)};
        CampIn c;
        CampAggregate(m, 3, guest, host, c);
        CHECK(c.owner == Owner::guest && c.takeable == 1);
        CHECK(CampStragglerOk(c));
        { CampIn x = c; x.pending = true; CHECK(!CampStragglerOk(x)); }
        { CampIn x = c; x.phase = kPhaseCaution; CHECK(!CampStragglerOk(x)); }
        { CampIn x = c; x.since_change_ms = 500; CHECK(!CampStragglerOk(x)); }
        { CampIn x = c; x.guest_owned = kMaxGuestOwnedMembers; CHECK(!CampStragglerOk(x)); }
        { CampIn x = c; x.host_ok = false; CHECK(!CampStragglerOk(x)); }
        m[2].takeable = false;  // down, held or on the no-take list
        CampAggregate(m, 3, guest, host, c);
        CHECK(c.takeable == 0 && !CampStragglerOk(c));
        CampIn h = CalmCamp();
        CHECK(!CampStragglerOk(h));  // the host's camp: a take, not a straggler
    }
    {
        // an orphan (rv-gameplay 11): one of hers in no camp of the host's view, unloaded there: a loose camp of one, her frames
        CampMember o = Mem(true, 300);
        o.realized_host = false;
        CampIn c;
        c.range_m = 270;
        CampAggregate(&o, 1, guest, host, c);
        CHECK(!c.host_loaded && c.members == 1 && c.r == kCampRMinM);
        CHECK(CampDecide(c).reason == OwnReason::range);
        o.pos[0] = 100;
        CampAggregate(&o, 1, guest, host, c);
        CHECK(CampDecide(c).reason == OwnReason::far_off);
        o.pos[0] = 30, o.silence_ms = kOwnSilenceMs + 1;
        CampAggregate(&o, 1, guest, host, c);
        CHECK(CampDecide(c).reason == OwnReason::silence);
        // the host's distance does not count unloaded (rv-correctness R9)
        const double near_host[3] = {35, 0, 0};
        o.silence_ms = 0;
        CampAggregate(&o, 1, guest, near_host, c);
        CHECK(c.d_h < kBackHostNearM && CampDecide(c).act == OwnAct::none);
    }
    {
        // a forced member forces the camp
        CampMember m[2] = {Mem(true, 20), Mem(true, 25)};
        m[1].forced = true;
        CampIn c;
        CampAggregate(m, 2, guest, host, c);
        CHECK(c.forced && CampDecide(c).reason == OwnReason::forced);
    }
}

// The camp machine end to end (review rv-correctness R11; the model of TestOwnProperty): a camp of 1..6 members, each with
// P1b's HostOwn / GuestOwn, delayed in-order messages (one channel each way), her split and hard refusals, a member that dies on
// her side, random places and load, the host's 2 Hz decision through CampAggregate / CampDecide / CampStragglerOk as
// CampHostTick runs them. Invariants: no two thinking copies outside the protocol's windows; zero thinking bounded; no
// proximity take / back sooner than the hold after the camp's last change; a split refusal never sends the camp back; a member
// dead on her side never offered again.
void TestCampOwnProperty() {
    std::uint32_t rng = 777;
    auto rnd = [&](unsigned n) {
        rng = rng * 1664525u + 1013904223u;
        return (rng >> 8) % n;
    };
    constexpr double kLongMin = 2500, kLongMax = 6000;
    auto delay = [&]() { return rnd(25) == 0 ? kLongMin + rnd(static_cast<unsigned>(kLongMax - kLongMin) + 1) : static_cast<double>(rnd(401)); };
    struct Msg {
        int m;  // the member
        bool own;  // OWN (else OWNACK)
        std::uint16_t epoch;
        Owner owner;
        std::uint8_t result, refusal;
        double at;
    };
    unsigned two = 0, timeout_two = 0, bad_end = 0, takes = 0, backs = 0, splits = 0, hards = 0, stragglers = 0, split_backs = 0, quick = 0,
             dead_offers = 0, unreal_backs = 0, prox_backs = 0, timeouts = 0;
    double worst_zero = 0;
    for (int run = 0; run < 3000; ++run) {
        const int n = 1 + static_cast<int>(rnd(6));
        std::vector<HostOwn> e(n);
        std::vector<GuestOwn> g(n);
        std::vector<double> no_take(n, -1e18), zero_since(n, -1), timeout_since(n, -1), bad_since(n, -1);
        std::vector<std::uint16_t> timeout_epoch(n, 0);
        std::vector<bool> dead_there(n, false), dead_known(n, false), down_host(n, false);
        std::vector<std::array<double, 3>> pos(n);
        const double spread = 5 + rnd(60);
        for (int i = 0; i < n; ++i) pos[i] = {static_cast<double>(rnd(static_cast<unsigned>(spread))), static_cast<double>(rnd(static_cast<unsigned>(spread))), 0};
        double gp[3] = {static_cast<double>(rnd(200)), 0, 0}, hp[3] = {static_cast<double>(rnd(300)), 50, 0};
        double hold_until = -1e18, last_change = -1e18, last_take = -1e18, last_back = -1e18;
        bool refused = false, hard_seen = false, loaded = rnd(4) != 0;
        double unreal_from = -1;
        std::vector<Msg> to_g, to_h;
        double now = 0;
        const int steps = 400 + static_cast<int>(rnd(600));
        const int dies = rnd(3) == 0 ? static_cast<int>(rnd(static_cast<unsigned>(n))) : -1;
        auto send = [&](int i, Owner o) { to_g.push_back(Msg{i, true, e[i].epoch, o, 0, 0, now + delay()}); };
        auto ack = [&](int i, std::uint16_t ep, Owner o, std::uint8_t res, std::uint8_t refusal) { to_h.push_back(Msg{i, false, ep, o, res, refusal, now + delay()}); };
        for (int st = 0; st <= steps + 400; ++st, now += 50) {
            const bool live = st < steps;
            for (auto* q : {&to_g, &to_h})
                for (std::size_t k = 1; k < q->size(); ++k) (*q)[k].at = (std::max)((*q)[k].at, (*q)[k - 1].at);
            // the world moves: her walk, the host's walk, the load, a death on her side, a whole-camp unrealized spell there
            if (live) {
                gp[0] = (std::max)(0.0, (std::min)(300.0, gp[0] + static_cast<double>(rnd(9)) - 4.0));
                hp[0] = (std::max)(0.0, (std::min)(300.0, hp[0] + static_cast<double>(rnd(9)) - 4.0));
                if (rnd(400) == 0) loaded = !loaded;
                if (dies >= 0 && g[dies].owned && rnd(100) == 0) dead_there[dies] = true;
                if (unreal_from < 0 && rnd(1500) == 0) unreal_from = now;
                else if (unreal_from >= 0 && rnd(80) == 0) unreal_from = -1;
                for (int i = 0; i < n; ++i)
                    if (rnd(3000) == 0) down_host[i] = !down_host[i];
            }
            while (!to_g.empty() && to_g.front().at <= now) {
                const Msg m = to_g.front();
                to_g.erase(to_g.begin());
                const int i = m.m;
                switch (GuestOnOwn(g[i], m.epoch, m.owner)) {
                    case GuestAct::take: {
                        if (dead_there[i] && dead_known[i]) ++dead_offers;
                        std::uint8_t refusal = 0;
                        if (dead_there[i]) refusal = static_cast<std::uint8_t>(OwnRefuse::dead);
                        else if (rnd(12) == 0) refusal = static_cast<std::uint8_t>(OwnRefuse::not_realized);
                        else if (rnd(30) == 0) refusal = static_cast<std::uint8_t>(OwnRefuse::held);
                        else if (rnd(60) == 0) refusal = static_cast<std::uint8_t>(OwnRefuse::cutscene);
                        if (refusal) ack(i, m.epoch, Owner::host, 2, refusal);
                        else g[i].owned = true, ack(i, m.epoch, Owner::guest, 0, 0);
                        break;
                    }
                    case GuestAct::release: g[i].owned = false, ack(i, m.epoch, Owner::host, 1, 0); break;
                    case GuestAct::ack_taken: ack(i, m.epoch, Owner::guest, 0, 0); break;
                    case GuestAct::ack_released: ack(i, m.epoch, Owner::host, 1, 0); break;
                    case GuestAct::ignore: break;
                }
                if (timeout_since[i] >= 0 && (m.epoch == timeout_epoch[i] || EpochNewer(m.epoch, timeout_epoch[i]))) timeout_since[i] = -1;
            }
            while (!to_h.empty() && to_h.front().at <= now) {
                const Msg m = to_h.front();
                to_h.erase(to_h.begin());
                const int i = m.m;
                const bool was_back = e[i].owner == Owner::host && e[i].pending;
                const AckAct a = HostOnAck(e[i], m.epoch, m.result, now, kCampRefuseHoldMs);
                if (a == AckAct::refused_back) {
                    if (CampRefuseSplits(m.refusal)) {
                        ++splits;
                        const double ms = CampNoTakeMs(m.refusal);
                        no_take[i] = ms < 0 ? 1e18 : now + ms;
                        if (m.refusal == static_cast<std::uint8_t>(OwnRefuse::dead)) dead_known[i] = true;
                    } else {
                        ++hards, hard_seen = true, refused = true;
                    }
                } else if (a == AckAct::release && was_back && dead_there[i]) {
                    // a back of one dead there: her outcome carried, never taken again this world (CarryOutcomeTo)
                    no_take[i] = 1e18, dead_known[i] = true, down_host[i] = true;
                }
            }
            // the host's decision (2 Hz)
            if (live && st % 10 == 0) {
                std::vector<CampMember> mm(n);
                for (int i = 0; i < n; ++i) {
                    CampMember& c = mm[i];
                    c.hers = e[i].owner == Owner::guest;
                    c.pending = e[i].pending;
                    c.ack_wait_ms = now - e[i].t_sent;
                    c.realized_host = loaded;
                    c.pos[0] = pos[i][0], c.pos[1] = pos[i][1], c.pos[2] = 0;
                    c.phase = 0;
                    if (c.hers) {
                        c.standing = !dead_there[i];
                        c.silence_ms = rnd(200) == 0 ? kOwnSilenceMs + 500 : 100;
                        const bool bad = unreal_from >= 0;
                        if (bad && bad_since[i] < 0) bad_since[i] = now;
                        if (!bad) bad_since[i] = -1;
                        c.bad_guest = bad, c.bad_for_ms = bad ? now - bad_since[i] : 0;
                        c.phase = rnd(10) == 0 ? kPhaseCaution : 0;
                    } else {
                        c.standing = !down_host[i];
                        c.takeable = c.standing && now >= no_take[i];
                    }
                }
                CampIn ci;
                const CampAgg ag = CampAggregate(mm.data(), mm.size(), gp, hp, ci);
                ci.guest_ok = rnd(30) != 0, ci.host_ok = rnd(30) != 0;
                ci.hold_over = now >= hold_until;
                ci.since_change_ms = now - last_change;
                ci.range_m = 270;
                ci.refused = refused;
                ci.outcomes_ok = true;
                ci.cp_phase = 0;
                const OwnVerdict v = CampDecide(ci);
                if (v.act == OwnAct::take) {
                    if (now - last_back < kCampHoldMs) ++quick;
                    unsigned took = 0, failed = 0;
                    for (int i = 0; i < n; ++i) {
                        if (e[i].owner != Owner::host || e[i].pending || !mm[i].takeable) continue;
                        if (HostTake(e[i], now, rnd(40) != 0, kCampHoldMs, kCampRefuseHoldMs)) ++took, ++takes, send(i, Owner::guest);
                        else ++failed;
                    }
                    if (failed && took)
                        for (int i = 0; i < n; ++i)
                            if (e[i].owner == Owner::guest && HostBack(e[i], now, kCampHoldMs)) ++backs, send(i, Owner::host);
                    hold_until = now + kCampHoldMs, last_change = last_take = now, refused = false, hard_seen = false;
                } else if (v.act == OwnAct::back || v.act == OwnAct::forced_back) {
                    if (v.reason == OwnReason::refused && !hard_seen) ++split_backs;
                    if (v.reason == OwnReason::unrealized) ++unreal_backs;
                    if (v.reason == OwnReason::far_off || v.reason == OwnReason::host_near || v.reason == OwnReason::host_nearer) {
                        ++prox_backs;
                        if (now - last_take < kCampHoldMs) ++quick;
                    }
                    for (int i = 0; i < n; ++i)
                        if (e[i].owner == Owner::guest && HostBack(e[i], now, kCampHoldMs)) ++backs, send(i, Owner::host);
                    hold_until = now + kCampHoldMs, last_change = last_back = now, refused = false, hard_seen = false;
                } else if (ag.hers && CampStragglerOk(ci)) {
                    for (int i = 0; i < n; ++i) {
                        if (e[i].owner != Owner::host || e[i].pending || !mm[i].takeable) continue;
                        if (HostTake(e[i], now, true, kCampHoldMs, kCampRefuseHoldMs)) ++stragglers, ++takes, send(i, Owner::guest);
                        last_change = now;
                        break;
                    }
                }
            }
            for (int i = 0; i < n; ++i) {
                if (HostBackTimedOut(e[i], now)) ++timeouts, timeout_since[i] = now, timeout_epoch[i] = e[i].epoch;
                const bool host_thinks = !e[i].frozen, guest_thinks = g[i].owned;
                if (host_thinks && guest_thinks) {
                    if (timeout_since[i] >= 0) ++timeout_two;
                    else ++two;
                }
                if (!host_thinks && !guest_thinks) {
                    if (zero_since[i] < 0) zero_since[i] = now;
                    worst_zero = (std::max)(worst_zero, now - zero_since[i]);
                } else {
                    zero_since[i] = -1;
                }
            }
        }
        if (!to_g.empty() || !to_h.empty()) ++bad_end;
        for (int i = 0; i < n; ++i)
            if (e[i].pending || ((e[i].owner == Owner::guest) != g[i].owned)) ++bad_end;
    }
    CHECK(two == 0);
    CHECK(bad_end == 0);
    CHECK(worst_zero <= 2 * kAckTimeoutMs + 500 + 100);
    CHECK(quick == 0);         // no proximity take / back within the hold of the camp's last change
    CHECK(split_backs == 0);   // a split refusal never sends the camp back
    CHECK(dead_offers == 0);   // a member known dead on her side is never offered again
    CHECK(takes > 1000 && backs > 300 && splits > 100 && hards > 20 && stragglers > 20 && unreal_backs > 5 && prox_backs > 100 && timeouts > 5);
    std::printf("camp own property: two-thinking %u (in a timeout window %u ticks), bad end %u, worst zero %.0f ms, quick cycles %u, split backs %u, dead offers %u "
                "(takes %u backs %u splits %u hard %u stragglers %u unrealized backs %u proximity backs %u timeouts %u)\n",
                two, timeout_two, bad_end, worst_zero, quick, split_backs, dead_offers, takes, backs, splits, hards, stragglers, unreal_backs, prox_backs, timeouts);
}

void TestCarryOutcome() {
    CHECK(CarryOutcome(Defeat::none, true) == -1);
    CHECK(CarryOutcome(Defeat::faint, true) == 0);
    CHECK(CarryOutcome(Defeat::sleep, true) == 1);
    CHECK(CarryOutcome(Defeat::restrained, true) == 2);
    CHECK(CarryOutcome(Defeat::dead, true) == 0);  // lethal refused (the opt-out): never a standing MULE back, a kill carried as a faint
    CHECK(CarryOutcome(Defeat::other, true) == 0);
    for (std::uint8_t d = 0; d < kDefeats; ++d) {
        const Defeat dd = static_cast<Defeat>(d);
        CHECK(CarryOutcome(dd, false) == -1);
        CHECK(CarryOutcome(dd, true) <= 2);                  // never k 3 (dead) with lethal refused
        CHECK((CarryOutcome(dd, true) >= 0) == (d != 0));  // every down is carried
    }
}

void TestFollowerGuard() {
    CHECK(FollowerGuard(0, 0) == Guard::show);
    CHECK(FollowerGuard(kNoEntryHideMs, 0) == Guard::show);
    CHECK(FollowerGuard(kNoEntryHideMs + 1, 0) == Guard::hide);
    CHECK(FollowerGuard(100, kMemberGuardMs - 1) == Guard::show);
    CHECK(FollowerGuard(100, kMemberGuardMs) == Guard::hide);
}

// Round 23 C (docs/enemy-sync.md 14.9): a player down (death or KnotSpace): hold, hide or the usual rules.
void TestSamDown() {
    // down from the game state: GameOver (death) or KnotSpace; a faint, a stagger or nothing never
    CHECK(DownOfState(0) == 0);
    CHECK(DownOfState(kGsFaint) == 0);
    CHECK(DownOfState(kGsKnotSpace) == static_cast<std::uint8_t>(PlayerDown::knot));
    CHECK(DownOfState(kGsGameOver) == static_cast<std::uint8_t>(PlayerDown::dead));
    CHECK(DownOfState(kGsGameOver | kGsKnotSpace | kGsFaint) == static_cast<std::uint8_t>(PlayerDown::dead));
    CHECK(DownOfState(kGsKnotSpace | kGsFaint) == static_cast<std::uint8_t>(PlayerDown::knot));
    CHECK(DownOfState(1ull << 8) == 0);  // Subspace alone: not down
    // round 38 (G37): PlayerDied (bit 42) is down at once (sent as the Knot Space code), before the Knot Space bit comes
    static_assert(kGsPlayerDied == (1ull << 42));
    CHECK(DownOfState(kGsPlayerDied) == static_cast<std::uint8_t>(PlayerDown::knot));
    CHECK(DownOfState(kGsPlayerDied | kGsKnotSpace) == static_cast<std::uint8_t>(PlayerDown::knot));
    CHECK(DownOfState(kGsPlayerDied | kGsGameOver) == static_cast<std::uint8_t>(PlayerDown::dead));
    CHECK(DownOfState(kGsPlayerDied | kGsFaint) == static_cast<std::uint8_t>(PlayerDown::knot));
    for (std::uint8_t c = 0; c <= kPlayerDownMax; ++c) CHECK(std::strcmp(PlayerDownText(c), "?") != 0);
    CHECK(std::strcmp(PlayerDownText(kPlayerDownMax + 1), "?") == 0);
    // round 38 (G35): the faint code: a notice, never a hold; sent only to a partner that takes it, a hold code first
    static_assert(static_cast<std::uint8_t>(PlayerDown::faint) == 5 && kPlayerDownMax == 5, "the faint code");
    CHECK(!DownHolds(0) && !DownHolds(5) && DownHolds(1) && DownHolds(2) && DownHolds(3) && DownHolds(4));
    CHECK(BeaconDown(0, true, true) == 5 && BeaconDown(0, true, false) == 0 && BeaconDown(0, false, true) == 0);
    CHECK(BeaconDown(2, true, true) == 2 && BeaconDown(1, false, false) == 1);
    // the sender's latch: down at once, back after 1 s of not down; a flicker under 1 s keeps it down
    DownLatch l;
    CHECK(l.Step(0, 0) == 0);
    CHECK(l.Step(2, 100) == 2);
    CHECK(l.Step(0, 200) == 2);
    CHECK(l.Step(0, 1100) == 2);
    CHECK(l.Step(2, 1150) == 2);  // flicker: the clock starts again
    CHECK(l.Step(0, 1200) == 2);
    CHECK(l.Step(0, 2199) == 2);
    CHECK(l.Step(0, 2200) == 0);
    CHECK(l.Step(1, 3000) == 1);
    CHECK(l.Step(2, 3010) == 2);  // a new reason at once
    l.Reset();
    CHECK(l.code == 0 && l.clear_since < 0);
    // the receiver's changes
    CHECK(DownStep(0, 0) == DownChange::none && DownStep(2, 2) == DownChange::none);
    CHECK(DownStep(0, 2) == DownChange::down && DownStep(2, 0) == DownChange::back && DownStep(2, 1) == DownChange::reason);
    // review: no beacon keeps the code in force ("unknown", never "back"); the fake wins; a beacon's 0 is "back"
    CHECK(PeerDownNow(-1, false, 0, 1) == 1 && PeerDownNow(-1, false, 0, 0) == 0 && PeerDownNow(-1, false, 3, 2) == 2);
    CHECK(DownStep(1, PeerDownNow(-1, false, 0, 1)) == DownChange::none);
    CHECK(PeerDownNow(-1, true, 0, 1) == 0 && DownStep(1, PeerDownNow(-1, true, 0, 1)) == DownChange::back);
    CHECK(PeerDownNow(-1, true, 2, 0) == 2 && PeerDownNow(3, true, 0, 0) == 3 && PeerDownNow(0, false, 0, 4) == 0);
    // review: sync off / no local Sam while the host's Sam is down keeps the guest's mirrors (never the host, never with the key off)
    CHECK(DownKeepsOff(true, 1, true) && DownKeepsOff(true, 2, true) && DownKeepsOff(true, 3, true));
    CHECK(!DownKeepsOff(true, 0, true) && !DownKeepsOff(false, 1, true) && !DownKeepsOff(true, 1, false));
    // review: the not-holding retry waits while he is down; the final unhides never wait
    CHECK(NotHoldUnhideNow(false, false) && !NotHoldUnhideNow(false, true) && NotHoldUnhideNow(true, true) && NotHoldUnhideNow(true, false));
    // ownership: frozen while either player is down, only with the key on
    CHECK(!DownFreezesOwnership(true, false, false));
    CHECK(DownFreezesOwnership(true, true, false) && DownFreezesOwnership(true, false, true) && DownFreezesOwnership(true, true, true));
    CHECK(!DownFreezesOwnership(false, true, true));
    // the decision for one frozen copy
    DownIn d;
    d.radius_m = 120.0;
    // near, posed: held in its last pose
    d.dist_m = 30.0, d.posed = true;
    CHECK(DownHold(d) == DownAct::hold);
    // near, never posed: hidden (kept frozen)
    d.posed = false;
    CHECK(DownHold(d) == DownAct::hide);
    // near, never posed but our own game hides it already: held (never touched)
    d.hidden_here = true;
    CHECK(DownHold(d) == DownAct::hold);
    d.hidden_here = false;
    // an unknown distance counts as near
    d.dist_m = -1;
    CHECK(DownHold(d) == DownAct::hide);
    d.posed = true;
    CHECK(DownHold(d) == DownAct::hold);
    // the radius edge: within, inclusive
    d.dist_m = 120.0;
    CHECK(DownHold(d) == DownAct::hold);
    // far and standing: the usual rules (M0's release, as before)
    d.dist_m = 120.5;
    CHECK(DownHold(d) == DownAct::usual);
    d.posed = false;
    CHECK(DownHold(d) == DownAct::usual);
    // far and down (faint, sleep, restrained, dead): hidden, never given back alive (it would stand up)
    for (std::uint8_t df : {static_cast<std::uint8_t>(Defeat::faint), static_cast<std::uint8_t>(Defeat::sleep), static_cast<std::uint8_t>(Defeat::restrained),
                            static_cast<std::uint8_t>(Defeat::dead)}) {
        d.defeat = df;
        CHECK(DownHold(d) == DownAct::hide);
        d.dist_m = 10.0, d.posed = true;
        CHECK(DownHold(d) == DownAct::hold);  // near and down: held lying (it stays down)
        d.dist_m = 120.5, d.posed = false;
    }
    d.defeat = static_cast<std::uint8_t>(Defeat::none);
    // the lease verdicts the hold overrides
    for (LeaseVerdict v : {LeaseVerdict::keep, LeaseVerdict::release_silence, LeaseVerdict::release_host_unrealized, LeaseVerdict::release_host_hidden,
                           LeaseVerdict::release_host_far, LeaseVerdict::release_range})
        CHECK(DownOverrides(v));
    for (LeaseVerdict v : {LeaseVerdict::none, LeaseVerdict::hold, LeaseVerdict::release_off, LeaseVerdict::release_unrealized, LeaseVerdict::forget_taken,
                           LeaseVerdict::release_vehicle})
        CHECK(!DownOverrides(v));
    DownIn n;
    n.dist_m = 5.0, n.posed = true;
    CHECK(DownLease(true, true, LeaseVerdict::release_host_hidden, n) == DownAct::hold);   // the KnotSpace hide: held, not released alive
    CHECK(DownLease(true, true, LeaseVerdict::release_silence, n) == DownAct::hold);       // his frames stopped: held
    CHECK(DownLease(true, true, LeaseVerdict::keep, n) == DownAct::hold);                  // frames still come: held all the same
    CHECK(DownLease(true, false, LeaseVerdict::release_host_hidden, n) == DownAct::usual); // he is up: the old rules
    CHECK(DownLease(false, true, LeaseVerdict::release_host_hidden, n) == DownAct::usual); // enemy_down_hold=0: the old rules
    CHECK(DownLease(true, true, LeaseVerdict::forget_taken, n) == DownAct::usual);         // a game sequence took ours: forgotten as before
    CHECK(DownLease(true, true, LeaseVerdict::release_vehicle, n) == DownAct::usual);
    CHECK(DownLease(true, true, LeaseVerdict::release_unrealized, n) == DownAct::usual);
    n.posed = false;
    CHECK(DownLease(true, true, LeaseVerdict::release_host_hidden, n) == DownAct::hide);
    CHECK(std::strcmp(DownActText(DownAct::hold), "held") == 0 && std::strcmp(DownActText(DownAct::hide), "hidden") == 0 &&
          std::strcmp(DownActText(DownAct::usual), "usual") == 0);
    // no new mirror while the owner's player is down (after the cutscene refusal)
    EligibleIn e;
    e.owner_down = true;
    CHECK(Eligible(e) == Refusal::owner_down);
    CHECK(std::strcmp(RefusalText(Refusal::owner_down), "?") != 0);
    e.cutscene = true;
    CHECK(Eligible(e) == Refusal::cutscene);
    // the keys
    bool hold = true;
    CHECK(cfgval::SetDownKey(hold, "enemy_down_hold", false) && !hold);
    CHECK(cfgval::SetDownKey(hold, "enemy_down_hold", true) && hold);
    CHECK(!cfgval::SetDownKey(hold, "enemy_down", false) && hold);
    static_assert(cfgval::kDownHoldRadiusDefault == 120.0, "the default radius");
    CHECK(cfgval::DownRadius("200", 120.0) == 200.0 && cfgval::DownRadius("19", 120.0) == 120.0 && cfgval::DownRadius("x", 120.0) == 120.0);
}

void TestSingleRule() {
    erules::SingleIn s;
    CHECK(erules::SingleRule(s) == erules::SingleVerdict::single);  // off
    s.rule_on = true;
    s.cp_phase = 2, s.off_deg = 20, s.dist_m = 10, s.alerted = true;
    CHECK(erules::SingleRule(s) == erules::SingleVerdict::single);
    s.cp_phase = 5;
    CHECK(erules::SingleRule(s) == erules::SingleVerdict::hold_walk);
    s.camp_allowed = true;
    CHECK(erules::SingleRule(s) == erules::SingleVerdict::camp);
    s.cp_phase = -1, s.earlier_hers = 1;
    CHECK(erules::SingleRule(s) == erules::SingleVerdict::camp);
    s.earlier_hers = 0;
    CHECK(erules::SingleRule(s) == erules::SingleVerdict::single);
    s.off_deg = 61;
    CHECK(erules::SingleRule(s) == erules::SingleVerdict::hold_behind);
    s.off_deg = 60, s.dist_m = 26;
    CHECK(erules::SingleRule(s) == erules::SingleVerdict::hold_behind);
    s.dist_m = 25, s.alerted = false;
    CHECK(erules::SingleRule(s) == erules::SingleVerdict::hold_behind);
    s.alerted = true;
    CHECK(erules::SingleRule(s) == erules::SingleVerdict::single);
    s.off_deg = -1;
    CHECK(erules::SingleRule(s) == erules::SingleVerdict::hold_behind);
    CHECK(std::strcmp(erules::SingleVerdictText(erules::SingleVerdict::hold_walk), "RULE-W") == 0);
    // V1: the lease's vehicle release waits while a single of its camp is ours
    erules::LeaseIn l;
    l.frozen_by_us = true, l.vehicle_check = true, l.in_vehicle_host = true;
    CHECK(erules::Lease(l) == erules::LeaseVerdict::release_vehicle);
    l.hold_vehicle_single = true;
    CHECK(erules::Lease(l) == erules::LeaseVerdict::keep);
    l.frame_age_ms = 5000;
    CHECK(erules::Lease(l) == erules::LeaseVerdict::release_silence);
}

// ---------------------------------------------------------------- round 34 D/E: sections (the section print, the id map)
// The open-world gate as it was before round 34 (a copy): FingerprintGate must answer exactly this.
static FpGate OldFingerprintGate(const Print& ours, const Print& theirs, bool have_peer, double peer_age_ms) {
    if (!(ours.parts & shotw::kPartMirror)) return FpGate::not_ours;
    if (!have_peer) return FpGate::no_peer;
    if (!(peer_age_ms <= kPeerFreshMs)) return FpGate::stale;
    if (!(theirs.parts & shotw::kPartMirror)) return FpGate::not_theirs;
    if (!ours.count || !ours.ids || !ours.guids || !theirs.count || !theirs.ids || !theirs.guids) return FpGate::unready;
    if (ours.count != theirs.count || ours.ids != theirs.ids || ours.guids != theirs.guids) return FpGate::differ;
    return FpGate::on;
}

void TestFingerprintGateUnchanged() {
    const std::uint8_t parts = shotw::kPartMirror | shotw::kPartFire;
    // the runs' vectors: the open world (150 enemies) both sides
    const Print open{parts, 150, 0x40624894u, 0x55AD7620u};
    CHECK(FingerprintGate(open, open, true, 1000) == FpGate::on);
    // run 151244 (WW1 by section follow): her GUID set empty (the seed), the ids equal: differ in the open world's gate
    const Print h151{parts, 6, 0x2FBAA5D4u, 0xA338F96Du}, g151{parts, 6, 0x2FBAA5D4u, kPrintSeed};
    CHECK(FingerprintGate(h151, g151, true, 1000) == FpGate::differ);
    CHECK(FingerprintGate(g151, h151, true, 1000) == FpGate::differ);
    // run 200523 (WW1): the GUIDs equal, the ids differ: differ (exact ids); and one side still in the open world: differ
    const Print h200{parts, 6, 0x17480FD4u, 0xA338F96Du}, g200{parts, 6, 0x2FBAA5D4u, 0xA338F96Du};
    CHECK(FingerprintGate(h200, g200, true, 1000) == FpGate::differ);
    CHECK(FingerprintGate(open, g200, true, 1000) == FpGate::differ);
    // a grid against the pre-round-34 copy: the same answer everywhere, never no_map
    const std::uint8_t ps[] = {0, shotw::kPartMirror, parts};
    const std::uint16_t cs[] = {0, 6, 150};
    const std::uint32_t is[] = {0, 0x2FBAA5D4u, 0x17480FD4u};
    const std::uint32_t gs[] = {0, kPrintSeed, 0xA338F96Du};
    const double ages[] = {0, 20000, 20001, -1, std::nan("")};
    unsigned n = 0, same = 0, no_map = 0;
    for (std::uint8_t pa : ps)
        for (std::uint16_t ca : cs)
            for (std::uint32_t ia : is)
                for (std::uint32_t ga : gs)
                    for (std::uint16_t cb : cs)
                        for (std::uint32_t ib : is)
                            for (std::uint32_t gb : gs)
                                for (double age : ages)
                                    for (int peer = 0; peer < 2; ++peer) {
                                        const Print a{pa, ca, ia, ga}, b{parts, cb, ib, gb};
                                        const FpGate g = FingerprintGate(a, b, peer != 0, age);
                                        ++n;
                                        same += g == OldFingerprintGate(a, b, peer != 0, age) ? 1u : 0u;
                                        no_map += g == FpGate::no_map ? 1u : 0u;
                                    }
    CHECK(n == 3u * 3 * 3 * 3 * 3 * 3 * 3 * 5 * 2 && same == n && no_map == 0);
    // the theirs-parts branch too
    Print t = open;
    t.parts = shotw::kPartFire;
    CHECK(FingerprintGate(open, t, true, 0) == FpGate::not_theirs && OldFingerprintGate(open, t, true, 0) == FpGate::not_theirs);
    CHECK(std::strcmp(FpGateText(FpGate::differ), "fingerprints differ") == 0 && std::strcmp(FpGateText(FpGate::unready), "fingerprints not ready") == 0);
}

void TestSectionGate() {
    const std::uint32_t cls = 0x5EC7C1A5u;
    const SectionPrint host{6, 0xA338F96Du, cls};
    SectionPrint her = host;
    CHECK(SectionGate(host, her, true, 1000, true) == FpGate::on);
    // run 200523: equal GUIDs with differing ids (the open world's gate says differ; the section's ignores the ids)
    const Print h200{shotw::kPartMirror, 6, 0x17480FD4u, 0xA338F96Du}, g200{shotw::kPartMirror, 6, 0x2FBAA5D4u, 0xA338F96Du};
    CHECK(FingerprintGate(h200, g200, true, 1000) == FpGate::differ);
    const SectionPrint s200h{h200.count, h200.guids, cls}, s200g{g200.count, g200.guids, cls};
    CHECK(SectionGate(s200h, s200g, true, 1000, true) == FpGate::on);
    // run 151244: her GUID set empty (the seed): unready, either side
    her.guids = kPrintSeed;
    CHECK(SectionGate(host, her, true, 1000, true) == FpGate::unready);
    CHECK(SectionGate(her, host, true, 1000, true) == FpGate::unready);
    CHECK(SectionGate(her, her, true, 1000, true) == FpGate::unready);  // equal seeds never turn it on
    her.guids = 0;
    CHECK(SectionGate(host, her, true, 1000, true) == FpGate::unready);
    // differing classes, count or GUIDs: differ
    her = host, her.classes ^= 1;
    CHECK(SectionGate(host, her, true, 1000, true) == FpGate::differ);
    her = host, her.count = 5;
    CHECK(SectionGate(host, her, true, 1000, true) == FpGate::differ);
    her = host, her.guids ^= 0x100;
    CHECK(SectionGate(host, her, true, 1000, true) == FpGate::differ);
    CHECK(SectionGate(host, her, true, 1000, false) == FpGate::differ);  // differ before no_map
    // the map not complete: no_map
    her = host;
    CHECK(SectionGate(host, her, true, 1000, false) == FpGate::no_map);
    CHECK(std::strcmp(FpGateText(FpGate::no_map), "the actor id map is not complete") == 0);
    // stale / no peer as FingerprintGate (and before everything else)
    CHECK(SectionGate(host, her, false, 0, true) == FpGate::no_peer);
    CHECK(SectionGate(host, her, true, 20000, true) == FpGate::on);
    CHECK(SectionGate(host, her, true, 20001, true) == FpGate::stale);
    CHECK(SectionGate(host, her, true, std::nan(""), true) == FpGate::stale);
    her.guids = kPrintSeed;
    CHECK(SectionGate(host, her, false, 0, false) == FpGate::no_peer);
    CHECK(SectionGate(host, her, true, 25000, false) == FpGate::stale);
    // the same have_peer / age answers as FingerprintGate
    const Print po{shotw::kPartMirror, 6, 1, 0xA338F96Du};
    for (double age : {0.0, 19999.0, 20000.0, 20000.5, 1e9})
        for (int peer = 0; peer < 2; ++peer) CHECK(FingerprintGate(po, po, peer != 0, age) == SectionGate(host, host, peer != 0, age, true));
}

void TestClassSetPrint() {
    std::uint32_t a[] = {0x1111u, 0x2222u, 0x1111u, 0xABCDu};
    std::uint32_t b[] = {0xABCDu, 0x1111u, 0x2222u, 0x1111u};
    std::uint32_t c[] = {0xABCDu, 0x1111u, 0x2222u};
    const std::uint32_t pa = ClassSetPrint(a, 4), pb = ClassSetPrint(b, 4), pc = ClassSetPrint(c, 3);
    CHECK(pa == pb && pa != pc && pa != kPrintSeed);
    CHECK(a[0] == 0x1111u && a[3] == 0xABCDu);  // sorted in place
    CHECK(ClassSetPrint(a, 0) == kPrintSeed && ClassSetPrint(nullptr, 3) == kPrintSeed);
    // FNV-1a over the little-endian bytes
    std::uint32_t z[] = {0x04030201u};
    std::uint32_t h = kPrintSeed;
    for (std::uint32_t byte : {1u, 2u, 3u, 4u}) h = (h ^ byte) * 16777619u;
    CHECK(ClassSetPrint(z, 1) == h);
}

void TestSectionLethal() {
    for (std::uint32_t a : {500u, 510u, 520u, 600u}) CHECK(InSection(a));
    for (std::uint32_t a : {0u, 1u, 100u, 499u, 501u, 530u, 700u, 1100u, 1200u, 1400u, 0xFFFFFFFFu}) CHECK(!InSection(a));
    // (lethal_cfg, section_cfg, in_section)
    CHECK(!LethalAllowed(false, false, false) && !LethalAllowed(false, false, true));
    CHECK(LethalAllowed(true, false, false) && !LethalAllowed(true, false, true));
    CHECK(!LethalAllowed(false, true, false) && LethalAllowed(false, true, true));
    CHECK(LethalAllowed(true, true, false) && LethalAllowed(true, true, true));
    // it feeds the guest's refusal and ApplyGate's lethal_allowed
    CHECK(LethalRefused(true, LethalAllowed(true, false, true)) && !LethalRefused(true, LethalAllowed(true, false, false)));
    CHECK(!LethalRefused(false, LethalAllowed(false, false, true)));
    ApplyIn a;
    a.lethal = true, a.lethal_allowed = LethalAllowed(true, false, true);
    CHECK(ApplyGate(a) == HitResult::lethal);
    a.lethal_allowed = LethalAllowed(false, true, true);
    CHECK(ApplyGate(a) != HitResult::lethal);
    // round 34 E: the far entry (> 25 m, sections only) and the dead release (3 s, sections only)
    CHECK(!SectionFarEntry(true, 25.0) && SectionFarEntry(true, 25.01) && SectionFarEntry(true, 60.0));
    CHECK(!SectionFarEntry(false, 60.0) && !SectionFarEntry(true, -1.0) && !SectionFarEntry(true, 0.1));
    CHECK(!SectionDeadReleaseDue(true, true, 2999.0) && SectionDeadReleaseDue(true, true, 3000.0));
    CHECK(!SectionDeadReleaseDue(false, true, 10000.0) && !SectionDeadReleaseDue(true, false, 10000.0));
    // the entry rules have no section input: the held soldiers stay refused, the rest as before
    EligibleIn e;
    CHECK(Eligible(e) == Refusal::ok);
    e.sequence_only = true;
    CHECK(Eligible(e) == Refusal::sequence_only);
    e.sequence_only = false, e.held_here = true;
    CHECK(Eligible(e) == Refusal::held_here);
    e.held_here = false, e.held_on_host = true;
    CHECK(Eligible(e) == Refusal::held_on_host);
    e.held_on_host = false, e.cutscene = true;
    CHECK(Eligible(e) == Refusal::cutscene);
}

struct IdPairT {
    std::uint32_t id = 0;
    std::uint8_t guid[16] = {};
};
static IdPairT MakeIdPair(std::uint32_t id, unsigned g) {
    IdPairT p;
    p.id = id;
    for (unsigned k = 0; k < 16; ++k) p.guid[k] = static_cast<std::uint8_t>(g * 31u + k * 7u + 1u);
    return p;
}

void TestIdMap() {
    static IdMap m;  // not on the stack
    // a permutation: the host's ids 0x2001..0x2006, hers 0x2101.. in another order, the same GUIDs
    IdPairT host[6], her[6];
    for (unsigned i = 0; i < 6; ++i) host[i] = MakeIdPair(0x2001u + i, i);
    const unsigned perm[6] = {3, 0, 5, 1, 4, 2};
    for (unsigned i = 0; i < 6; ++i) her[i] = MakeIdPair(0x2101u + i, perm[i]);
    IdMapStats s = m.Build(host, 6, her, 6);
    CHECK(s.mapped == 6 && s.missing == 0 && s.dup == 0 && s.refused == 0 && s.host == 6 && s.complete);
    bool all = true;
    for (unsigned i = 0; i < 6; ++i) {
        unsigned j = 0;
        while (perm[j] != i) ++j;
        all = all && m.Lookup(0x2001u + i) == 0x2101u + j;
    }
    CHECK(all && m.Size() == 6);
    CHECK(m.Lookup(0x2007) == 0 && m.Lookup(0x2101) == 0);  // not a host id
    CHECK(m.Lookup(0) == 0 && m.Lookup(0x1FFFFF) == 0 && m.Lookup(0xFFFFFFFFu) == 0);
    // a missing GUID: she lacks one
    s = m.Build(host, 6, her, 5);
    CHECK(s.mapped == 5 && s.missing == 1 && s.dup == 0 && !s.complete);
    CHECK(m.Lookup(0x2001u + perm[5]) == 0 && m.Lookup(0x2001u + perm[0]) == 0x2101u);
    // a duplicate GUID on her side: that host id is not mapped
    IdPairT her7[7];
    for (unsigned i = 0; i < 6; ++i) her7[i] = her[i];
    her7[6] = MakeIdPair(0x2200, 2);
    s = m.Build(host, 6, her7, 7);
    CHECK(s.mapped == 5 && s.dup == 1 && s.missing == 0 && !s.complete && m.Lookup(0x2003) == 0);
    // a duplicate GUID on the host's side: both refused as dup
    IdPairT hd[6];
    for (unsigned i = 0; i < 6; ++i) hd[i] = host[i];
    hd[5] = MakeIdPair(0x2006, 0);
    s = m.Build(hd, 6, her, 6);
    CHECK(s.mapped == 4 && s.dup == 2 && !s.complete && m.Lookup(0x2001) == 0 && m.Lookup(0x2006) == 0 && m.Lookup(0x2002) != 0);
    // a duplicate host id with two GUIDs: both refused
    for (unsigned i = 0; i < 6; ++i) hd[i] = host[i];
    hd[5].id = 0x2001;
    s = m.Build(hd, 6, her, 6);
    CHECK(s.mapped == 4 && s.dup == 2 && !s.complete && m.Lookup(0x2001) == 0);
    // a 0x1FFFFF (none) or 0 host id: refused, never mapped
    for (unsigned i = 0; i < 6; ++i) hd[i] = host[i];
    hd[2].id = 0x1FFFFF;
    s = m.Build(hd, 6, her, 6);
    CHECK(s.refused == 1 && s.mapped == 5 && !s.complete && m.Lookup(0x1FFFFF) == 0);
    hd[2].id = 0;
    s = m.Build(hd, 6, her, 6);
    CHECK(s.refused == 1 && s.mapped == 5 && !s.complete && m.Lookup(0) == 0);
    hd[2].id = 0x200000;
    s = m.Build(hd, 6, her, 6);
    CHECK(s.refused == 1 && s.mapped == 5 && !s.complete);
    hd[2].id = 0x1FFFFE;  // the largest id
    s = m.Build(hd, 6, her, 6);
    CHECK(s.refused == 0 && s.mapped == 6 && s.complete && m.Lookup(0x1FFFFE) != 0);
    // her bad ids are not candidates
    IdPairT hz[6];
    for (unsigned i = 0; i < 6; ++i) hz[i] = her[i];
    hz[0].id = 0x1FFFFF;
    s = m.Build(host, 6, hz, 6);
    CHECK(s.mapped == 5 && s.missing == 1);
    // a zero GUID on the host's side: missing
    for (unsigned i = 0; i < 6; ++i) hd[i] = host[i];
    std::memset(hd[4].guid, 0, 16);
    s = m.Build(hd, 6, her, 6);
    CHECK(s.mapped == 5 && s.missing == 1 && !s.complete && m.Lookup(0x2005) == 0);
    // a rebuild replaces the map
    s = m.Build(host, 6, her, 6);
    CHECK(s.complete);
    s = m.Build(host, 3, her, 6);
    CHECK(s.complete && s.mapped == 3 && m.Size() == 3 && m.Lookup(0x2005) == 0 && m.Lookup(0x2002) != 0);
    // empty / null (an empty map is complete; SectionGate is unready for the seed anyway)
    s = m.Build(host, 0, her, 6);
    CHECK(s.complete && s.mapped == 0 && m.Size() == 0);
    s = m.Build(static_cast<const IdPairT*>(nullptr), 6, her, 6);
    CHECK(!s.complete && s.host == 6 && s.mapped == 0);
    s = m.Build(host, 6, static_cast<const IdPairT*>(nullptr), 6);
    CHECK(!s.complete && s.missing == 6);
    m.Clear();
    CHECK(m.Size() == 0 && m.Lookup(0x2001) == 0);
    // the capacity: 512 map; one more is not mapped (incomplete)
    static IdPairT bh[IdMap::kMax + 1], bg[IdMap::kMax + 1];
    for (unsigned i = 0; i <= IdMap::kMax; ++i) {
        bh[i] = MakeIdPair(0x2000u + i + 1, i % 7), bg[i] = MakeIdPair(0x10000u + i, i % 7);
        bh[i].guid[15] = bg[i].guid[15] = static_cast<std::uint8_t>(i);
        bh[i].guid[14] = bg[i].guid[14] = static_cast<std::uint8_t>(i >> 8);
    }
    s = m.Build(bh, IdMap::kMax, bg, IdMap::kMax);
    CHECK(s.complete && s.mapped == IdMap::kMax && m.Lookup(0x2000u + IdMap::kMax) == 0x10000u + IdMap::kMax - 1);
    s = m.Build(bh, IdMap::kMax + 1, bg, IdMap::kMax + 1);
    CHECK(!s.complete && s.mapped == IdMap::kMax && s.host == IdMap::kMax + 1);
}

// Round 45 (M11 G87): the per-GUID id table
// Round 45 (M11 G92 / G97): the hit's source, a case of hers by the cargo rule, one HIT per ram, the hit-pose boost, the feedback line.
// Round 45 (M11 G94 + G95): the co-op pause policy and her camp alerts
void TestPauseKeep() {
    // the keep: fresh, within the cap; 0 = off
    CHECK(PauseKeeps(true, 0, 120000) && PauseKeeps(true, 120000, 120000) && !PauseKeeps(true, 120001, 120000));
    CHECK(!PauseKeeps(false, 1000, 120000) && !PauseKeeps(true, 1000, 0) && !PauseKeeps(true, -1, 120000));
    CHECK(ClampPauseKeepS(-5) == 0 && ClampPauseKeepS(0) == 0 && ClampPauseKeepS(120) == 120 && ClampPauseKeepS(9999) == kPauseKeepMaxS);
    CHECK(HoldGuestPlace(2999, false) && HoldGuestPlace(kGuestPlaceHoldMs, false) && !HoldGuestPlace(3001, false) && HoldGuestPlace(60000, true));
    CHECK(PauseGuardHide(true, false) && !PauseGuardHide(true, true) && !PauseGuardHide(false, false));
    // her camp while she is stopped: no silence, range, unrealized or proximity back; the forced ones still go
    CampIn g;
    g.owner = Owner::guest, g.r = 40, g.d_g = 10, g.d_h = 200, g.phase = 0, g.hold_over = true;
    g.silence_ms = 9000, g.paused = false;
    CHECK(CampDecide(g).act == OwnAct::forced_back && CampDecide(g).reason == OwnReason::silence);
    g.paused = true;
    CHECK(CampDecide(g).act == OwnAct::none);
    g.silence_ms = 0, g.d_g = 5000;  // her held place far beyond the range
    CHECK(CampDecide(g).act == OwnAct::none);
    g.paused = false;
    CHECK(CampDecide(g).act == OwnAct::forced_back && CampDecide(g).reason == OwnReason::range);
    g.paused = true, g.d_g = 10, g.d_h = 5;  // the host walks in, calm: kept while she is stopped
    CHECK(CampDecide(g).act == OwnAct::none && std::strcmp(CampStaysWhy(g), "her game is stopped (the pause keep)") == 0);
    g.paused = false;
    CHECK(CampDecide(g).act == OwnAct::back && CampDecide(g).reason == OwnReason::host_near);
    g.paused = true, g.unrealized_guest = true;
    CHECK(CampDecide(g).act == OwnAct::none);
    g.forced = true;
    CHECK(CampDecide(g).act == OwnAct::forced_back && CampDecide(g).reason == OwnReason::forced);
    g.forced = false, g.refused = true;
    CHECK(CampDecide(g).act == OwnAct::forced_back && CampDecide(g).reason == OwnReason::refused);
    g.refused = false, g.pending = true, g.ack_wait_ms = kAckTimeoutMs + 1;
    CHECK(CampDecide(g).act == OwnAct::forced_back && CampDecide(g).reason == OwnReason::ack_timeout);
    // no take while she is stopped
    CampIn h;
    h.owner = Owner::host, h.r = 10, h.d_g = 10, h.d_h = 100, h.host_loaded = true, h.phase = 0, h.cp_phase = 0;
    CHECK(CampDecide(h).act == OwnAct::take && CampTakeFirst(h, 0));
    h.paused = true;
    CHECK(CampDecide(h).act == OwnAct::none && CampTakeBlock(h) && std::strstr(CampTakeBlock(h), "stopped") && !CampTakeFirst(h, 0));
    // the notice: once per run, after 3 s, at most a minute apart, only while something waits
    CHECK(!PauseNoticeDue(true, 2999, true, false, 1e9) && PauseNoticeDue(true, 3000, true, false, 1e9));
    CHECK(!PauseNoticeDue(false, 5000, true, false, 1e9) && !PauseNoticeDue(true, 5000, false, false, 1e9) && !PauseNoticeDue(true, 5000, true, true, 1e9));
    CHECK(!PauseNoticeDue(true, 5000, true, false, 59999) && PauseNoticeDue(true, 5000, true, false, 60000));
    CHECK(std::strstr(PauseNoticeText(1), "partner paused") && std::strstr(PauseNoticeText(2), "host paused"));
}
void TestSeparate() {
    const double her[3] = {10, 20, 5};
    double t[3] = {10.3, 20, 5.2};
    CHECK(std::fabs(Separate(her, 0, t) - 0.3) < 1e-9);
    CHECK(std::fabs(t[0] - 10.6) < 1e-9 && std::fabs(t[1] - 20) < 1e-9 && t[2] == 5.2);  // pushed along the line, its height kept
    double far[3] = {10, 20.7, 5};
    CHECK(Separate(her, 0, far) == 0 && far[1] == 20.7);  // already clear
    double above[3] = {10.1, 20, 6.5};
    CHECK(Separate(her, 0, above) == 0 && above[0] == 10.1);  // another level (a ledge)
    double same[3] = {10, 20, 5};
    CHECK(std::fabs(Separate(her, 1.5707963267948966, same) - kSeparateM) < 1e-9);  // on top of her: ahead of her facing (+y)
    CHECK(std::fabs(same[0] - 10) < 1e-9 && std::fabs(same[1] - 20.6) < 1e-9);
    double diag[3] = {10.3, 20.4, 5};
    CHECK(std::fabs(Separate(her, 0, diag) - 0.1) < 1e-9);  // 0.5 m off: out to 0.6 m on the same line
    CHECK(std::fabs(diag[0] - 10.36) < 1e-9 && std::fabs(diag[1] - 20.48) < 1e-9);
    // review fix: only a standing, conscious mirror is kept out of her body
    CHECK(SeparateApplies(true, 0, false, false, 0));
    CHECK(!SeparateApplies(false, 0, false, false, 0));                                         // no host frame
    CHECK(!SeparateApplies(true, static_cast<std::uint8_t>(Defeat::faint), false, false, 0));   // knocked out on the host
    CHECK(!SeparateApplies(true, static_cast<std::uint8_t>(Defeat::sleep), false, false, 0));   // asleep
    CHECK(!SeparateApplies(true, static_cast<std::uint8_t>(Defeat::restrained), false, false, 0));  // tied
    CHECK(!SeparateApplies(true, 0, true, false, 0));                                           // dead
    CHECK(!SeparateApplies(true, 0, false, true, 0));                                           // a sequence holds it (grab, carry)
    CHECK(!SeparateApplies(true, 0, false, false, static_cast<std::uint8_t>(Defeat::other)));   // down in her merged outcome
}

void TestCampAlert() {
    AlertCampIn c;
    c.cp_phase = 3, c.members = 5, c.mirrors = 5, c.hers = 0, c.her_dist_m = 40, c.since_sent_ms = 1e18;
    CHECK(AlertBlock(c) == nullptr);
    AlertCampIn x = c;
    x.cp_phase = 2;
    CHECK(AlertBlock(x) && std::strcmp(AlertBlock(x), "not alerted here") == 0);
    x = c, x.cp_phase = kPhaseUnknown;
    CHECK(AlertBlock(x) != nullptr);
    x = c, x.mirrors = 4;  // a member runs here (not the host's mirror)
    CHECK(AlertBlock(x) && std::strcmp(AlertBlock(x), "not wholly the host's") == 0);
    x = c, x.hers = 1, x.mirrors = 4;
    CHECK(AlertBlock(x) != nullptr);
    x = c, x.mirrors = 0;
    CHECK(AlertBlock(x) && std::strcmp(AlertBlock(x), "no mirror of the host's") == 0);
    x = c, x.her_dist_m = kAlertNearM + 1;
    CHECK(AlertBlock(x) && std::strcmp(AlertBlock(x), "her Sam not near it") == 0);
    x = c, x.her_dist_m = -1;
    CHECK(AlertBlock(x) != nullptr);
    x = c, x.since_sent_ms = kAlertGapMs - 1;
    CHECK(AlertBlock(x) && std::strcmp(AlertBlock(x), "sent within 10 s") == 0);
    x.since_sent_ms = kAlertGapMs;
    CHECK(AlertBlock(x) == nullptr);
    x = c, x.cp_phase = 5;
    CHECK(AlertBlock(x) == nullptr);
    // the host's raise: to Caution at most, escalation only, his own realized members
    CHECK(AlertRaiseTo(3) == kPhaseCaution && AlertRaiseTo(5) == kPhaseCaution && AlertRaiseTo(2) == kPhaseUnknown && AlertRaiseTo(6) == kPhaseUnknown);
    CHECK(AlertRaises(true, false, true, 0, 3) && AlertRaises(true, false, true, 2, 3));
    CHECK(!AlertRaises(true, false, true, 3, 3) && !AlertRaises(true, false, true, 5, 3));       // already alerted: never lowered
    CHECK(!AlertRaises(false, false, true, 0, 3) && !AlertRaises(true, true, true, 0, 3));       // hers, in flight
    CHECK(!AlertRaises(true, false, false, 0, 3) && !AlertRaises(true, false, true, kPhaseUnknown, 3) && !AlertRaises(true, false, true, 0, kPhaseUnknown));
}
void TestHitSources() {
    CHECK(HitSourceOf(0x47, true, false) == HitSource::bullet);   // inside a bullet: a round whatever its attack
    CHECK(HitSourceOf(0x117, false, false) == HitSource::melee && HitSourceOf(0x10B, false, false) == HitSource::melee);
    CHECK(HitSourceOf(0x11E, false, false) == HitSource::melee && HitSourceOf(0x129, false, false) == HitSource::melee);
    CHECK(HitSourceOf(0x157, false, false) == HitSource::ram && HitSourceOf(0x158, false, false) == HitSource::ram);
    CHECK(HitSourceOf(0x15E, false, true) == HitSource::ram);     // our vehicle the attacker
    CHECK(HitSourceOf(0x15E, false, false) == HitSource::other);  // her Push: body contact, not a punch (G92 review fix)
    CHECK(!MeleeAttack(0x15E) && PushAttack(0x15E) && !PushAttack(0x117) && MeleeAttack(0x117));
    // her push is never sent (review 2): not a melee or ram source, and PushAttack marks it for the drop
    CHECK(PushAttack(kAttackPush) && !RamAttack(0x15E) && !CargoAttack(0x15E));
    CHECK(HitSourceOf(0x106, false, false) == HitSource::cargo && HitSourceOf(0x104, false, false) == HitSource::cargo);
    CHECK(HitSourceOf(0x15C, false, false) == HitSource::other && HitSourceOf(0x47, false, false) == HitSource::other);
    CHECK(std::strcmp(HitSourceText(HitSource::ram), "a vehicle ram") == 0 && std::strcmp(HitSourceText(HitSource::cargo), "cargo") == 0);
    // a case of hers: a cargo attack, the attacker a cargo entity, her Sam within 40 m
    CHECK(ThrownOurs(0x106, true, 12.0) && ThrownOurs(0x104, true, 0.0) && ThrownOurs(0x105, true, kThrownOursM));
    CHECK(!ThrownOurs(0x106, false, 12.0) && !ThrownOurs(0x106, true, 41.0) && !ThrownOurs(0x106, true, -1.0) && !ThrownOurs(0x117, true, 2.0));
    // one HIT per ram per mirror (sliding 800 ms)
    RamDedupe rd;
    CHECK(rd.Take(0x2029, 1000.0));
    CHECK(!rd.Take(0x2029, 1100.0) && !rd.Take(0x2029, 1850.0));  // the same ram (the window slides)
    CHECK(rd.Take(0x2030, 1100.0));                                 // another mirror
    CHECK(rd.Take(0x2029, 1850.0 + kRamDedupeMs));                  // a new ram after a gap
    for (std::uint32_t i = 0; i < 40; ++i) rd.Take(0x2100 + i, 5000.0 + i);  // a full table reuses the oldest
    CHECK(rd.Take(0x2029, 5100.0));
    rd.Reset();
    CHECK(rd.Take(0x2029, 5101.0));
    // the hit-pose boost: within 5 s of her applied HIT, with the key
    CHECK(HitPoseBoost(true, 1000.0, 1000.0) && HitPoseBoost(true, 1000.0, 1000.0 + kHitPoseMs));
    CHECK(!HitPoseBoost(true, 1000.0, 1001.0 + kHitPoseMs) && !HitPoseBoost(false, 1000.0, 1500.0) && !HitPoseBoost(true, -1e18, 0.0));
    CHECK(!HitPoseBoost(true, 2000.0, 1000.0));  // a clock behind the hit
    {
        // the MULE she hit (60 m) takes a pose slot from a nearer one when the count is full; a seated one keeps its lead
        PoseSlots ps;
        PoseCand c[4] = {{0x2001, 10.0, true}, {0x2002, 12.0, true}, {0x2003, 60.0, true}, {0x2004, 90.0, true, false, true}};
        ps.Update(c, 4, 2);
        CHECK(ps.SlotOf(0x2004) >= 0 && ps.SlotOf(0x2001) >= 0 && ps.SlotOf(0x2003) < 0);
        c[2].hit = true;
        ps.Update(c, 4, 2);
        CHECK(ps.SlotOf(0x2004) >= 0 && ps.SlotOf(0x2003) >= 0 && ps.SlotOf(0x2001) < 0);
        c[2].dist = 131.0;  // beyond the 120 m radius (+ 10 m for a member): the boost does not reach past it
        ps.Update(c, 4, 2);
        CHECK(ps.SlotOf(0x2003) < 0);
    }
    // her feedback line: an applied HITRES (not a restrain's), once a second per mirror, with the key
    CHECK(FeedbackDue(true, 0, false, -1e18, 0.0) && FeedbackDue(true, 0, false, 1000.0, 1000.0 + kFeedbackGapMs));
    CHECK(!FeedbackDue(true, 0, false, 1000.0, 1500.0) && !FeedbackDue(false, 0, false, -1e18, 0.0) && !FeedbackDue(true, 3, false, -1e18, 0.0));
    CHECK(!FeedbackDue(true, 0, true, -1e18, 0.0) && FeedbackDue(true, 0, false, 5000.0, 100.0));  // a clock reset: due again
}

// Round 49 (r12-health): shared MULE vitals (VITALS): the owner's send decision and the copy's clamped write
void TestVitals() {
    const float max[3] = {1000, 1000, 100};
    const float full[3] = {1000, 1000, 0};
    VitalsSent s;
    CHECK(VitalsAtRest(full, max) && !VitalsSendDue(s, full, max, 0.0));  // never sent and at rest: nothing
    const float hurt[3] = {600, 1000, 0};
    CHECK(!VitalsAtRest(hurt, max) && VitalsSendDue(s, hurt, max, 0.0));
    VitalsNoteSent(s, hurt, 0.0);
    CHECK(!VitalsSendDue(s, hurt, max, 100.0) && !VitalsSendDue(s, hurt, max, 1999.0));  // the same, before the refresh
    CHECK(VitalsSendDue(s, hurt, max, kVitalsRefreshMs));                                // off its rest: again every 2 s
    const float hurt2[3] = {590, 1000, 0};
    CHECK(!VitalsSendDue(s, hurt2, max, 150.0) && VitalsSendDue(s, hurt2, max, 250.0));  // a 10 step: after the 200 ms gap
    const float tiny[3] = {598, 1000, 0};
    CHECK(!VitalsSendDue(s, tiny, max, 500.0));                                          // below the step, before the refresh
    VitalsNoteSent(s, hurt2, 250.0);
    const float back[3] = {1000, 1000, 0};
    CHECK(VitalsSendDue(s, back, max, 600.0));  // back at rest: the exact values once
    VitalsNoteSent(s, back, 600.0);
    CHECK(!VitalsSendDue(s, back, max, 5000.0));  // at rest and sent: quiet
    const float nan[3] = {std::numeric_limits<float>::quiet_NaN(), 1000, 0};
    CHECK(!VitalsSendDue(VitalsSent{}, nan, max, 0.0));
    const float unknown_max[3] = {0, 0, 0};
    CHECK(VitalsAtRest(hurt, unknown_max));  // the maxima unknown: at rest by the sleep gauge alone
    // the copy's write: clamped, only what differs
    const float copy[3] = {1000, 1000, 0};
    VitalsWrite w = VitalsWriteFor(copy, hurt, max);
    CHECK(w.mask == 1u && w.v[0] == 600.0f);
    const float down[3] = {0, 0, 150};
    w = VitalsWriteFor(copy, down, max);
    CHECK(w.mask == 7u && w.v[0] == kVitalsFloor && w.v[1] == kVitalsFloor && w.v[2] == 99.0f);  // never 0, the gauge below full
    const float over[3] = {5000, 1000, 0};
    w = VitalsWriteFor(hurt, over, max);
    CHECK(w.mask == 1u && w.v[0] == 1000.0f);
    w = VitalsWriteFor(copy, down, unknown_max);
    CHECK(w.mask == 3u);  // the gauge's max unknown: never written
    const float near[3] = {1000.3f, 999.8f, 0.2f};
    CHECK(VitalsWriteFor(copy, near, max).mask == 0u);
    CHECK(VitalsWriteFor(copy, nan, max).mask == 0u);
}

void TestIdtab() {
    Idtab t;
    IdPairT host[6], her[6];
    for (unsigned i = 0; i < 6; ++i) host[i] = MakeIdPair(0x2001u + i, i), her[i] = MakeIdPair(0x2001u + i, i);
    // no table until both sides listed
    CHECK(t.Verdict(0x2001) == IdBind::no_table && !t.HaveHost() && !t.HaveHer());
    t.SetHost(host, 6);
    CHECK(t.Verdict(0x2001) == IdBind::no_table && t.HaveHost());
    t.SetHer(her, 6);
    // the same ids and GUIDs: every one bound
    std::uint32_t hid = 0;
    CHECK(t.Verdict(0x2003, &hid) == IdBind::bind && hid == 0x2003);
    CHECK(t.Stats().bound == 6 && t.Stats().host_only == 0 && t.Stats().moved == 0 && t.Stats().collide == 0 && t.Stats().her_only == 0);
    CHECK(t.Verdict(0x2007) == IdBind::unlisted && t.Verdict(0) == IdBind::unlisted && t.Verdict(0x1FFFFF) == IdBind::unlisted);
    // her id 0x2002 is ANOTHER enemy (a GUID the host does not list): host 0x2002 is never bound (the id alone would have bound it)
    her[1] = MakeIdPair(0x2002, 40);
    t.SetHer(her, 6);
    CHECK(t.Verdict(0x2002) == IdBind::host_only && t.Collides(0x2002) && !t.Collides(0x2001));
    CHECK(t.Stats().bound == 5 && t.Stats().host_only == 1 && t.Stats().collide == 1 && t.Stats().her_only == 1);
    // the host's GUID 1 is her 0x2101 (an id that moved): never bound, her id said
    her[1] = MakeIdPair(0x2101, 1);
    t.SetHer(her, 6);
    CHECK(t.Verdict(0x2002, &hid) == IdBind::moved && hid == 0x2101 && !t.Collides(0x2002));
    CHECK(t.Stats().moved == 1 && t.Stats().bound == 5 && t.Stats().collide == 0);
    // moved AND her old id reused by another GUID: moved, and a collide
    IdPairT her7[7];
    for (unsigned i = 0; i < 6; ++i) her7[i] = her[i];
    her7[6] = MakeIdPair(0x2002, 41);
    t.SetHer(her7, 7);
    CHECK(t.Verdict(0x2002) == IdBind::moved && t.Collides(0x2002) && t.Stats().collide == 1);
    // a GUID twice on her side: dup, never bound
    for (unsigned i = 0; i < 6; ++i) her7[i] = MakeIdPair(0x2001u + i, i);
    her7[6] = MakeIdPair(0x2300, 4);
    t.SetHer(her7, 7);
    CHECK(t.Verdict(0x2005) == IdBind::dup && t.Verdict(0x2004) == IdBind::bind && t.Stats().dup == 1);
    // a host id twice (two GUIDs): dup for that id
    for (unsigned i = 0; i < 6; ++i) her[i] = MakeIdPair(0x2001u + i, i);
    t.SetHer(her, 6);
    IdPairT hd[7];
    for (unsigned i = 0; i < 6; ++i) hd[i] = host[i];
    hd[6] = MakeIdPair(0x2001, 50);
    t.SetHost(hd, 7);
    CHECK(t.Verdict(0x2001) == IdBind::dup && t.Verdict(0x2002) == IdBind::bind);
    // zero GUIDs and bad ids are dropped on both sides
    IdPairT z[3];
    z[0] = MakeIdPair(0x2001, 0);
    z[1] = MakeIdPair(0x2002, 1);
    std::memset(z[1].guid, 0, 16);
    z[2] = MakeIdPair(0x1FFFFF, 2);
    t.SetHost(z, 3);
    CHECK(t.Stats().host == 1 && t.Verdict(0x2002) == IdBind::unlisted && t.Verdict(0x2001) == IdBind::bind);
    // List: the host-only ids, in id order
    for (unsigned i = 0; i < 6; ++i) host[i] = MakeIdPair(0x2001u + i, i);
    t.SetHost(host, 6);
    IdPairT her3[3] = {MakeIdPair(0x2001, 0), MakeIdPair(0x2004, 3), MakeIdPair(0x2009, 5)};
    t.SetHer(her3, 3);
    std::uint32_t ids[4] = {};
    CHECK(t.List(IdBind::host_only, ids, 4) == 3 && ids[0] == 0x2002 && ids[1] == 0x2003 && ids[2] == 0x2005);
    CHECK(t.List(IdBind::moved, ids, 4) == 1 && ids[0] == 0x2006);
    CHECK(t.List(IdBind::bind, nullptr, 0) == 2);
    std::uint8_t g[16] = {};
    CHECK(t.HostGuid(0x2002, g) && std::memcmp(g, host[1].guid, 16) == 0 && !t.HostGuid(0x2010, g));
    // an empty list still counts as listed (a world with no enemies): every host id host only
    t.SetHer(her3, 0);
    CHECK(t.HaveHer() && t.Verdict(0x2001) == IdBind::host_only && t.Stats().host_only == 6);
    t.ClearHer();
    CHECK(!t.HaveHer() && t.Verdict(0x2001) == IdBind::no_table && t.Stats().bound == 0 && t.Stats().host == 6);
    t.Clear();
    CHECK(!t.HaveHost() && t.Stats().host == 0);
    // the adoption: the host takes it, her table complete, its print the host's beacon's
    IdtabStats all{};
    all.host = all.her = all.bound = 150;
    CHECK(IdtabAdopt(true, true, 0x1234, 0x1234, all, false, false));
    CHECK(!IdtabAdopt(false, true, 0x1234, 0x1234, all, false, false) && !IdtabAdopt(true, false, 0x1234, 0x1234, all, false, false) &&
          !IdtabAdopt(true, true, 0x1234, 0x1235, all, false, false) && !IdtabAdopt(true, true, 0, 0, all, false, false));
    // round 45 review (G87 fix): 0 bound pairs never adopts (the finding: her old world's pairs against his new table)
    IdtabStats none{};
    none.host = 150, none.her = 120, none.host_only = 150, none.her_only = 120;
    CHECK(!IdtabAdopt(true, true, 0x1234, 0x1234, none, false, false) && !IdtabAdopt(true, true, 0x1234, 0x1234, none, true, false));
    IdtabStats empty{};
    CHECK(!IdtabBoundEnough(empty, false) && !IdtabBoundEnough(empty, true));  // no pairs: no evidence
    // the share: 50 % of the host's pairs and of hers to adopt, 25 % to keep
    IdtabStats s{};
    s.host = 100, s.her = 100, s.bound = 50;
    CHECK(IdtabBoundEnough(s, false));
    s.bound = 49;
    CHECK(!IdtabBoundEnough(s, false) && IdtabBoundEnough(s, true));
    s.bound = 25;
    CHECK(IdtabBoundEnough(s, true));
    s.bound = 24;
    CHECK(!IdtabBoundEnough(s, true));
    s.host = 10, s.her = 200, s.bound = 10;  // every host pair bound, but her world has 20x more (a much bigger old world)
    CHECK(!IdtabBoundEnough(s, false));
    s.her = 20;
    CHECK(IdtabBoundEnough(s, false));
    s.host = 1, s.her = 1, s.bound = 1;
    CHECK(IdtabBoundEnough(s, false));
    // the one test fake (one collide of 150) stays adopted
    IdtabStats one = all;
    one.bound = 149, one.collide = 1;
    CHECK(IdtabAdopt(true, true, 0x1234, 0x1234, one, false, false) && IdtabAdopt(true, true, 0x1234, 0x1234, one, true, false));
    // the host's world moved on without hers: refused even with every pair bound
    CHECK(!IdtabAdopt(true, true, 0x5678, 0x5678, all, true, true));
    CHECK(!IdtabHostMoved(0, 7, 0x5678, 0x5678, 8));        // nothing pinned in her world yet
    CHECK(!IdtabHostMoved(0x1234, 7, 0x1234, 0x1234, 7));    // the same print, the same host world
    CHECK(!IdtabHostMoved(0x1234, 7, 0, 0, 0) && !IdtabHostMoved(0x1234, 7, 0x1234, 0, 0));  // 0: not known (his load / fingerprint not done)
    // his world counter moved on (he loaded another save, or reloaded the same one: the same print): moved
    CHECK(IdtabHostMoved(0x1234, 7, 0x1234, 0x1234, 8) && IdtabHostMoved(0x1234, 7, 0x5678, 0x5678, 8));
    // both counters known and equal: his counter decides (a print recomputed in the same world, e.g. after his private room: not moved)
    CHECK(!IdtabHostMoved(0x1234, 7, 0x5678, 0x5678, 7));
    // his counter not known now, or an older host (world 0): the print alone
    CHECK(IdtabHostMoved(0x1234, 7, 0x5678, 0x1234, 0) && IdtabHostMoved(0x1234, 7, 0x1234, 0x5678, 0) && IdtabHostMoved(0x1234, 7, 0, 0x5678, 0));
    // review 2: his counter and hers known and different: not his world, even with no pin yet; 0 on either side: not known
    CHECK(IdtabWorldsDiffer(8, 7) && IdtabWorldsDiffer(7, 8) && !IdtabWorldsDiffer(7, 7) && !IdtabWorldsDiffer(0, 7) && !IdtabWorldsDiffer(8, 0));
    CHECK(!IdtabHostMoved(0x1234, 0, 0x1234, 0x1234, 0) && !IdtabHostMoved(0x1234, 0, 0x1234, 0x1234, 8) && IdtabHostMoved(0x1234, 0, 0x5678, 0x5678, 8));
    // the guest's gate: on / differ wait for the table while the host takes it (or its caps are not known yet)
    CHECK(IdtabGuestGate(FpGate::on, true, false) == FpGate::no_table && IdtabGuestGate(FpGate::differ, true, false) == FpGate::no_table);
    CHECK(IdtabGuestGate(FpGate::on, true, true) == FpGate::on && IdtabGuestGate(FpGate::differ, true, true) == FpGate::differ);
    CHECK(IdtabGuestGate(FpGate::differ, false, false) == FpGate::differ && IdtabGuestGate(FpGate::on, false, false) == FpGate::on);
    CHECK(IdtabGuestGate(FpGate::stale, true, false) == FpGate::stale && IdtabGuestGate(FpGate::no_peer, true, false) == FpGate::no_peer);
    CHECK(std::strcmp(FpGateText(FpGate::no_table), "the host's per-GUID id table is not here yet") == 0);
    // the host's sends: a change, a new link, every 30 s
    CHECK(IdtabSendDue(true, false, 1000, 900) && IdtabSendDue(false, true, 1000, 900) && !IdtabSendDue(false, false, 1000, 900));
    CHECK(IdtabSendDue(false, false, 31000, 1000) && !IdtabSendDue(false, false, 30999, 1000));
    CHECK(std::strcmp(IdBindText(IdBind::host_only), "host only (its GUID is not in her world)") == 0);
}

// Round 45 (M11 G90 + G89): the host decides every death (CORPSE), her lethal rounds (refused, or staggered opt-in), her owned kills.
void TestCorpses() {
    // the host's state from its own read
    CHECK(HostCorpseState({}) == CorpseState::none);
    CorpseHostIn h;
    h.dead = true;
    CHECK(HostCorpseState(h) == CorpseState::lying);
    h.hidden = true;
    CHECK(HostCorpseState(h) == CorpseState::hidden);
    h.realized = false;
    CHECK(HostCorpseState(h) == CorpseState::unloaded);
    h.carried = true;
    CHECK(HostCorpseState(h) == CorpseState::carried);  // carried wins over unrealized and hidden
    h.listed = false;
    CHECK(HostCorpseState(h) == CorpseState::gone);     // missing from the walk wins over everything
    CorpseHostIn alive;
    alive.dead = false, alive.carried = true, alive.hidden = true;
    CHECK(HostCorpseState(alive) == CorpseState::none);
    for (unsigned i = 0; i < kCorpseStates; ++i) CHECK(std::strcmp(CorpseStateText(static_cast<std::uint8_t>(i)), "?") != 0);
    CHECK(std::strcmp(CorpseStateText(kCorpseStates), "?") == 0);
    static_assert(kCorpseFreshMs >= 3 * kCorpseResendMs && kCorpseForgetMs >= kCorpseResendMs);

    // freshness and the merge
    CHECK(CorpseFresh(0) && CorpseFresh(kCorpseFreshMs) && !CorpseFresh(kCorpseFreshMs + 1) && !CorpseFresh(-1));
    CHECK(CorpseNewer(false, 1, 5, 1, 5));
    CHECK(!CorpseNewer(true, 1, 5, 1, 5));
    CHECK(!CorpseNewer(true, 1, 5, 1, 4));
    CHECK(CorpseNewer(true, 1, 5, 1, 6));
    CHECK(CorpseNewer(true, 1, 0xFFFF, 1, 0));  // the version wraps
    CHECK(CorpseNewer(true, 1, 9, 2, 1));       // a new epoch replaces
    CHECK(CorpseNewer(true, 2, 9, 1, 1));       // any other epoch replaces (the host's reset)

    // the guest's lease
    CorpseIn c;
    c.on = true, c.dead = true, c.have_rec = true, c.state = CorpseState::lying, c.lease = LeaseVerdict::keep, c.have_pose = true;
    CHECK(CorpseLease(c) == CorpseAct::keep);
    {
        CorpseIn o = c;
        o.on = false;
        CHECK(CorpseLease(o) == CorpseAct::usual);
        o = c, o.dead = false;
        CHECK(CorpseLease(o) == CorpseAct::usual);
    }
    // every verdict, lying with a pose
    const LeaseVerdict usual_v[] = {LeaseVerdict::none, LeaseVerdict::hold, LeaseVerdict::forget_taken, LeaseVerdict::release_off, LeaseVerdict::release_unrealized,
                                    LeaseVerdict::release_vehicle, LeaseVerdict::seated, LeaseVerdict::release_range};
    for (LeaseVerdict v : usual_v) {
        CorpseIn o = c;
        o.lease = v;
        CHECK(CorpseLease(o) == CorpseAct::usual);
        o.have_rec = false;
        CHECK(CorpseLease(o) == CorpseAct::usual);
    }
    // the releases the corpse overrides: silence (his frames stop on a corpse), his copy "hidden" (asleep) or "far"
    const LeaseVerdict over_v[] = {LeaseVerdict::keep, LeaseVerdict::release_silence, LeaseVerdict::release_host_unrealized, LeaseVerdict::release_host_hidden,
                                   LeaseVerdict::release_host_far};
    for (LeaseVerdict v : over_v) {
        CorpseIn o = c;
        o.lease = v;
        CHECK(CorpseLease(o) == CorpseAct::keep);
        o.have_pose = false;
        CHECK(CorpseLease(o) == CorpseAct::hide);  // never a standing corpse
        o.have_pose = true, o.state = CorpseState::carried;
        CHECK(CorpseLease(o) == CorpseAct::hide);
        for (CorpseState st : {CorpseState::hidden, CorpseState::unloaded, CorpseState::gone, CorpseState::none}) {
            o.state = st;
            CHECK(CorpseLease(o) == CorpseAct::release);
        }
        // no record: kept only while the usual rules keep it
        o = c, o.lease = v, o.have_rec = false;
        CHECK(CorpseLease(o) == (v == LeaseVerdict::keep ? CorpseAct::keep : CorpseAct::usual));
        o.have_pose = false;
        CHECK(CorpseLease(o) == (v == LeaseVerdict::keep ? CorpseAct::hide : CorpseAct::usual));
    }
    for (unsigned a = 0; a < 4; ++a) CHECK(std::strlen(CorpseActText(static_cast<CorpseAct>(a))) > 0);

    // the guest's re-entry of a lying corpse
    CorpseEntryIn e;
    e.on = true, e.dead = true, e.have_rec = true, e.state = CorpseState::lying;
    CHECK(CorpseEntry(e));
    e.a88 = 3, e.ours = 3;  // hidden and asleep by this game's release
    CHECK(CorpseEntry(e));
    e.ours = 1;             // asleep by the game itself
    CHECK(!CorpseEntry(e));
    e.a88 = 1;
    CHECK(CorpseEntry(e));
    e.ours = 0;             // hidden by the game (a sequence)
    CHECK(!CorpseEntry(e));
    e.a88 = 0;
    CHECK(CorpseEntry(e));
    {
        CorpseEntryIn o = e;
        o.her_dead = true;  // her own kill: never one
        CHECK(!CorpseEntry(o));
        o = e, o.state = CorpseState::carried;
        CHECK(!CorpseEntry(o));
        o = e, o.have_rec = false;
        CHECK(!CorpseEntry(o));
        o = e, o.on = false;
        CHECK(!CorpseEntry(o));
        o = e, o.dead = false;
        CHECK(!CorpseEntry(o));
    }
}

void TestLethalRounds() {
    CHECK(LethalPolicy(false, false, false) == LethalAct::send);
    CHECK(LethalPolicy(false, false, true) == LethalAct::send);
    CHECK(LethalPolicy(true, true, false) == LethalAct::send);
    CHECK(LethalPolicy(true, true, true) == LethalAct::send);
    CHECK(LethalPolicy(true, false, false) == LethalAct::refuse);  // the opt-out enemy_hits_lethal=0
    CHECK(LethalPolicy(true, false, true) == LethalAct::stagger);  // the opt-out with enemy_hits_lethal_stagger=1
    static_assert(kAttackStagger == 0x47);
    CHECK(LethalNoticeDue(false, LethalAct::refuse) && LethalNoticeDue(false, LethalAct::stagger));
    CHECK(!LethalNoticeDue(false, LethalAct::send));
    CHECK(!LethalNoticeDue(true, LethalAct::refuse) && !LethalNoticeDue(true, LethalAct::stagger));  // once
    CHECK(std::strstr(LethalNoticeText(LethalAct::refuse), "Co-op:") == LethalNoticeText(LethalAct::refuse));
    CHECK(std::strstr(LethalNoticeText(LethalAct::stagger), "stagger") != nullptr);
    CHECK(std::strcmp(LethalNoticeText(LethalAct::refuse), LethalNoticeText(LethalAct::stagger)) != 0);
    CHECK(std::strlen(LethalNoticeText(LethalAct::refuse)) < 96);
    // her owned ones
    CHECK(OwnedLethalDrop(true, true, true, true, false));
    CHECK(!OwnedLethalDrop(false, true, true, true, false));
    CHECK(!OwnedLethalDrop(true, false, true, true, false));
    CHECK(!OwnedLethalDrop(true, true, false, true, false));
    CHECK(!OwnedLethalDrop(true, true, true, false, false));
    CHECK(!OwnedLethalDrop(true, true, true, true, true));
    // the carry: a dead verdict is a faint unless lethal rounds are allowed (the lethal-on run: k 3)
    CHECK(CarryOutcome(Defeat::dead, true) == 0);
    CHECK(CarryOutcome(Defeat::dead, true, false) == 0);
    CHECK(CarryOutcome(Defeat::dead, true, true) == 3);
    CHECK(CarryOutcome(Defeat::dead, false, true) == -1);
    CHECK(CarryOutcome(Defeat::faint, true, true) == 0);
    CHECK(CarryOutcome(Defeat::restrained, true, true) == 2);
    // Round 47 (M13 D1, the user's decision 2026-12-06): the defaults (enemy_hits_lethal=1, enemy_hits_lethal_section=1) let her
    // lethal rounds through everywhere, never drop them on her owned ones, and carry her owned kill as dead (k 3)
    for (int sec = 0; sec < 2; ++sec) {
        const bool allowed = LethalAllowed(true, true, sec != 0);
        CHECK(allowed);
        CHECK(LethalPolicy(true, allowed, false) == LethalAct::send && LethalPolicy(true, allowed, true) == LethalAct::send);
        CHECK(!OwnedLethalDrop(true, true, true, true, allowed));
        CHECK(CarryOutcome(Defeat::dead, true, allowed) == 3);
    }
    // the opt-outs keep working with enemy_hits_lethal=0 in the open world: refused (or the stagger), her owned ones dropped by
    // enemy_owned_lethal_guard (0: her world may kill it), her owned kill carried as a faint
    {
        const bool allowed = LethalAllowed(false, true, false);
        CHECK(!allowed);
        CHECK(LethalPolicy(true, allowed, false) == LethalAct::refuse && LethalPolicy(true, allowed, true) == LethalAct::stagger);
        CHECK(OwnedLethalDrop(true, true, true, true, allowed) && !OwnedLethalDrop(false, true, true, true, allowed));
        CHECK(CarryOutcome(Defeat::dead, true, allowed) == 0);
    }
    // her kill kept on the host until the return (HerDeadSticky): dead sets it, an unloaded frame keeps it, only a realized
    // standing frame of hers clears it; a down (faint 1, sleep 2, restrained 3, other 5) never sets it
    CHECK(HerDeadSticky(false, true, kSenDead) && HerDeadSticky(false, false, kSenDead) && HerDeadSticky(true, true, kSenDead));
    CHECK(HerDeadSticky(true, false, 0));    // her copy unloaded there: kept (the bug: the back carried nothing)
    CHECK(!HerDeadSticky(true, true, 0));    // realized and standing there again: the game revived it
    CHECK(HerDeadSticky(true, true, 1) && HerDeadSticky(true, true, 5));  // a down frame never clears a kill
    for (std::uint8_t d = 0; d < 8; ++d)
        if (d != kSenDead) CHECK(!HerDeadSticky(false, true, d) && !HerDeadSticky(false, false, d));
    static_assert(static_cast<std::uint8_t>(Defeat::dead) == kSenDead);
    // her own corpse here: never a mirror of a live host copy; once his is dead too, mirrored as his corpse (and CorpseEntry takes it)
    CHECK(HerCorpseRefused(true, false));
    CHECK(!HerCorpseRefused(true, true) && !HerCorpseRefused(false, false) && !HerCorpseRefused(false, true));
    {
        CorpseEntryIn ce;
        ce.on = ce.dead = ce.have_rec = true, ce.state = CorpseState::lying, ce.a88 = 3, ce.ours = 3;
        ce.her_dead = HerCorpseRefused(true, true);
        CHECK(CorpseEntry(ce));  // her own kill, his corpse lying: frozen again lying on her return
        ce.her_dead = HerCorpseRefused(true, false);
        CHECK(!CorpseEntry(ce));
    }
}

// Round 45 (M11 G91): the bola's fallback and the tie keep; (G100) the carried down MULEs and her pick-up guard.
void TestTieKeep() {
    // the bola: attack 0x102 within 60 m (a test waives the distance); the strand's rule unchanged
    CHECK(BolaFallback(0x102, 0.0, false));
    CHECK(BolaFallback(0x102, 60.0, false));
    CHECK(!BolaFallback(0x102, 60.1, false));
    CHECK(!BolaFallback(0x102, -1.0, false));
    CHECK(!BolaFallback(0x15C, 1.0, false));
    CHECK(BolaFallback(0x102, 500.0, true));
    CHECK(!BolaFallback(0x47, 1.0, true));
    CHECK(!RestrainFallback(0x102, 41, 0.0, false));  // (the strand's own rule never takes the bola)
    // the keep's clamp
    CHECK(ClampTieKeep(-5) == 0 && ClampTieKeep(0) == 0 && ClampTieKeep(60) == 60 && ClampTieKeep(601) == kTieKeepMaxS);
    static_assert(kTieKeepDefaultS == 60, "the roadmap's 60 s");
    // the gauge's sanity
    CHECK(TieGaugeOk(0.0f, 100.0f) && TieGaugeOk(100.0f, 100.0f));
    CHECK(!TieGaugeOk(1.0f, 0.0f) && !TieGaugeOk(-1.0f, 100.0f) && !TieGaugeOk(std::nanf(""), 100.0f) && !TieGaugeOk(1.0f, std::nanf("")) && !TieGaugeOk(1.0f, 2.0e6f));
    TieKeepIn t;
    t.gauge = 40.0f, t.max = 100.0f, t.keep_ms = 60000;
    CHECK(TieKeep(t) == TieDo::fill);  // first: the one fill (written only while lower)
    t.filled = true;
    t.gauge = 100.0f;
    CHECK(TieKeep(t) == TieDo::wait);  // full, a type that never decays: nothing to do
    t.gauge = 99.0f;
    CHECK(TieKeep(t) == TieDo::wait);  // never decays: a lower gauge is the game's own (no top-up)
    t.decays = true;
    CHECK(TieKeep(t) == TieDo::top_up);  // decays: kept full
    t.gauge = 100.0f;
    CHECK(TieKeep(t) == TieDo::wait);
    t.gauge = 50.0f, t.age_ms = 59999;
    CHECK(TieKeep(t) == TieDo::top_up);
    t.age_ms = 60000;
    CHECK(TieKeep(t) == TieDo::over);  // the keep is over: the game's own decay from now
    t.keep_ms = 0, t.age_ms = 500;
    CHECK(TieKeep(t) == TieDo::over);  // enemy_tie_keep=0: the fill only
    TieKeepIn u = t;
    u.filled = false;
    CHECK(TieKeep(u) == TieDo::fill);  // the fill even with the keep 0
    t.keep_ms = 60000, t.age_ms = 1000;
    t.defeat = static_cast<std::uint8_t>(Defeat::none);
    CHECK(TieKeep(t) == TieDo::untied);  // a comrade (or the game) untied it: never tied again
    t.defeat = static_cast<std::uint8_t>(Defeat::faint);
    CHECK(TieKeep(t) == TieDo::untied);
    t.defeat = static_cast<std::uint8_t>(Defeat::restrained);
    t.comp = false;
    CHECK(TieKeep(t) == TieDo::wait);  // unrealized: nothing written
    t.comp = true, t.max = 0.0f;
    CHECK(TieKeep(t) == TieDo::wait);  // an unreadable maximum: nothing written
    t.max = 100.0f, t.same = false;
    CHECK(TieKeep(t) == TieDo::lost);
    t.same = true, t.owned = false;
    CHECK(TieKeep(t) == TieDo::lost);  // the guest took it (or the host took it back): its owner's game decides
    for (unsigned i = 0; i < 6; ++i) CHECK(std::strcmp(TieDoText(static_cast<TieDo>(i)), "") != 0);
}
void TestDownCarry() {
    // the host's state of a down MULE
    DownCarryHostIn h;
    CHECK(HostDownCarryState(h) == CorpseState::none);  // standing: none (alive again)
    h.down = true;
    CHECK(HostDownCarryState(h) == CorpseState::lying);
    h.carried = true;
    CHECK(HostDownCarryState(h) == CorpseState::carried);
    h.realized = false;
    CHECK(HostDownCarryState(h) == CorpseState::unloaded);
    h.listed = false;
    CHECK(HostDownCarryState(h) == CorpseState::gone);
    // a record only once carried, then kept until forgotten
    CHECK(!HostDownTrack(false, true, false));
    CHECK(HostDownTrack(false, true, true));
    CHECK(!HostDownTrack(false, false, true));  // (never: carried is only read for a down one)
    CHECK(HostDownTrack(true, false, false));
    // the guest's mirror
    DownCarryIn g;
    g.on = true, g.down = true, g.have_rec = true, g.state = CorpseState::carried, g.lease = LeaseVerdict::keep;
    CHECK(DownCarryLease(g) == CarryAct::hide);
    g.lease = LeaseVerdict::release_host_hidden;
    CHECK(DownCarryLease(g) == CarryAct::hide);  // (his copy hidden while on his back: still hidden here, kept frozen)
    for (LeaseVerdict v : {LeaseVerdict::none, LeaseVerdict::hold, LeaseVerdict::forget_taken, LeaseVerdict::release_off, LeaseVerdict::release_unrealized,
                           LeaseVerdict::release_vehicle, LeaseVerdict::seated, LeaseVerdict::release_range}) {
        g.lease = v;
        CHECK(DownCarryLease(g) == CarryAct::usual);
    }
    g.lease = LeaseVerdict::keep;
    g.state = CorpseState::lying;
    CHECK(DownCarryLease(g) == CarryAct::usual);  // put down: shown, his frames place it
    g.state = CorpseState::carried;
    g.on = false;
    CHECK(DownCarryLease(g) == CarryAct::usual);
    g.on = true, g.down = false;
    CHECK(DownCarryLease(g) == CarryAct::usual);  // up again on the host
    g.down = true, g.have_rec = false;
    CHECK(DownCarryLease(g) == CarryAct::usual);  // no fresh record
    // her pick-up of a host-owned mirror
    CHECK(HerPickUpGuard(true, true, true));
    CHECK(!HerPickUpGuard(false, true, true) && !HerPickUpGuard(true, false, true) && !HerPickUpGuard(true, true, false));
    CHECK(std::strlen(kHerPickUpText) > 10 && std::strncmp(kHerPickUpText, "Co-op: ", 7) == 0);
}

void TestCampChangeWindow() {
    // round 49 (M15 G08): the camp's own changes within a minute (a test op's forced change does not count)
    CHECK(CampChangeCounts(OwnReason::proximity) && CampChangeCounts(OwnReason::silence) && CampChangeCounts(OwnReason::host_nearer));
    CHECK(!CampChangeCounts(OwnReason::forced));
    CampChangeWindow w;
    CHECK(w.InLast(0) == 0 && w.total == 0 && w.max_min == 0);
    CHECK(w.Add(1000) == 1);
    CHECK(w.Add(16000) == 2);   // a back after the 15 s hold
    CHECK(w.Add(31000) == 3);   // a take again after the hold: 3 within the minute
    CHECK(w.max_min == 3 && w.total == 3);
    CHECK(w.InLast(61000) == 2);   // 1000 has left the window (60 s old)
    CHECK(w.InLast(200000) == 0);
    CHECK(w.Add(200000) == 1 && w.max_min == 3 && w.total == 4);
    // the ring keeps the newest 8: 20 changes 1 s apart, the window sees at most 8
    CampChangeWindow r;
    for (int i = 0; i < 20; ++i) r.Add(1000.0 * i);
    CHECK(r.total == 20 && r.InLast(19000) == kCampChangeRing && r.max_min == kCampChangeRing);
    CHECK(r.InLast(12000 + 60000 + 1) == kCampChangeRing - 1);  // the oldest kept (12 s) has left the window
    // the 15 s hold caps the camp rules at 4 changes a minute; the gate is 2
    static_assert(kCampFlipMaxPerMin == 2 && kCampHoldMs >= 15000.0, "the hold caps the camp rules at 4 changes a minute");
}

// Round 17 (R2, enemy_menu_keep): knocked-down MULEs kept lying on the guest while either player is in a menu
void TestMenuKeep() {
    // the cap: max(enemy_pause_keep_s, 600 s) after the clamp; 0 = off
    CHECK(MenuKeepCapMs(0) == 0 && MenuKeepCapMs(-3) == 0 && MenuKeepCapMs(120) == 600000.0 && MenuKeepCapMs(600) == 600000.0 && MenuKeepCapMs(900) == 600000.0);
    CHECK(MenuKeepCapMs(1) == 600000.0);
    const double cap = MenuKeepCapMs(120);
    // the tail
    CHECK(!InMenuTail(-1) && InMenuTail(0) && InMenuTail(kMenuTailMs - 1) && !InMenuTail(kMenuTailMs) && kMenuTailMs == 6000.0);
    CHECK(MenuKeepNow(cap, true, 0, -1) && MenuKeepNow(cap, true, cap, -1) && !MenuKeepNow(cap, true, cap + 1, -1) && !MenuKeepNow(cap, true, -1, -1));
    CHECK(MenuKeepNow(cap, false, -1, 5999) && !MenuKeepNow(cap, false, -1, 6000) && !MenuKeepNow(cap, false, -1, -1) && !MenuKeepNow(0, true, 10, -1));
    // round 17 review (finding 3): the run's cap by its kind: a terminal / cargo menu / unnamed screen up to 600 s, the pause menu /
    // map enemy_pause_keep_s (default 120 s); 0 turns both off
    CHECK(MenuRunCapMs(120, true) == 600000.0 && MenuRunCapMs(120, false) == 120000.0 && MenuRunCapMs(30, false) == 30000.0);
    CHECK(MenuRunCapMs(900, false) == 600000.0 && MenuRunCapMs(0, true) == 0 && MenuRunCapMs(0, false) == 0 && MenuRunCapMs(-1, false) == 0);
    const double pcap = MenuRunCapMs(120, false);
    CHECK(MenuKeepNow(pcap, true, 119000, -1) && !MenuKeepNow(pcap, true, 121000, -1));  // a 2-minute pause menu: the ordinary rules again
    // round 17 review (finding 1): Sam asleep with no menu state named counts as a screen unless a not-a-screen state is set
    CHECK(ScreenSleep(true, true, 0, 0) && ScreenSleep(true, true, 1ull << 21, 0) && ScreenSleep(true, true, 1ull << 4, 1ull << 7));
    CHECK(!ScreenSleep(false, true, 0, 0) && !ScreenSleep(true, false, 0, 0));
    for (int b : {3, 6, 9, 12, 13, 14, 17, 18, 19, 20, 22, 23, 24, 25, 26, 28, 29, 30, 39}) {
        CHECK(!ScreenSleep(true, true, 1ull << b, 0));
        CHECK(!ScreenSleep(true, true, 0, 1ull << b));
    }
    // round 17 review (finding 2): the host's tail: 6 s, or 20 s while her live pose place is fresh
    CHECK(kMenuTailLiveMs == 20000.0 && InHostMenuTail(5999, false) && !InHostMenuTail(6000, false) && InHostMenuTail(19999, true) &&
          !InHostMenuTail(20000, true) && !InHostMenuTail(-1, true));
    CHECK(MenuSideKeeps(cap, true, 1000, -1, false) && !MenuSideKeeps(cap, true, cap + 1, -1, true) && !MenuSideKeeps(0, true, 10, -1, true));
    CHECK(MenuSideKeeps(cap, false, -1, 9000, true) && !MenuSideKeeps(cap, false, -1, 9000, false) && !MenuSideKeeps(cap, false, -1, -1, true));
    CHECK(MenuSideKeeps(pcap, true, 100000, -1, false) && !MenuSideKeeps(pcap, true, 130000, -1, false));
    // the host's place hold: ours / hers / both / neither; it starts only while her place is still held by the 3 s rule, then
    // goes on (her body gone for the menu's whole length)
    CHECK(MenuHoldsGuestPlace(0, true, false, false));
    CHECK(MenuHoldsGuestPlace(0, false, true, false));
    CHECK(MenuHoldsGuestPlace(0, true, true, false));
    CHECK(!MenuHoldsGuestPlace(0, false, false, true));
    CHECK(MenuHoldsGuestPlace(2900, true, false, false) && !MenuHoldsGuestPlace(3100, true, false, false));
    CHECK(MenuHoldsGuestPlace(400000, true, false, true));
    // the composed host hold: past the cap / the tail -> the ordinary rules
    CHECK(!MenuHoldsGuestPlace(0, MenuSideKeeps(cap, true, cap + 1, -1, false), false, true));
    CHECK(MenuHoldsGuestPlace(50000, MenuSideKeeps(cap, false, -1, 3000, false), false, true));
    CHECK(!MenuHoldsGuestPlace(50000, MenuSideKeeps(cap, false, -1, 6500, false), false, true));
    CHECK(MenuHoldsGuestPlace(50000, MenuSideKeeps(cap, false, -1, 6500, true), false, true));  // her poses still arrive: her body is due
    // the guest's verdict with her Sam not there
    CHECK(GuestMenuKeep(cap, false, false, false, true, true, false, 1000) == MenuKeepAct::keep);
    CHECK(GuestMenuKeep(cap, false, false, false, true, true, true, 1000) == MenuKeepAct::load);
    CHECK(GuestMenuKeep(cap, false, false, true, true, true, false, 1000) == MenuKeepAct::usual);   // a cutscene
    CHECK(GuestMenuKeep(cap, true, false, false, true, true, false, 1000) == MenuKeepAct::usual);   // her sync off
    CHECK(GuestMenuKeep(0, false, false, false, true, true, false, 1000) == MenuKeepAct::usual);     // the key off
    CHECK(GuestMenuKeep(cap, false, false, false, true, true, false, cap + 1) == MenuKeepAct::cap);
    CHECK(GuestMenuKeep(cap, false, true, false, true, true, false, 1000) == MenuKeepAct::usual);   // the host's Sam down: DownKeep first
    CHECK(GuestMenuKeep(cap, false, false, false, false, true, false, 1000) == MenuKeepAct::usual);  // her Sam awake (no Sam: a load or a fault)
    CHECK(GuestMenuKeep(cap, false, false, false, true, false, false, 1000) == MenuKeepAct::usual);  // asleep but not a menu (a load, a cutscene)
    CHECK(MenuOrFirstFrames(true, false, -1) && MenuOrFirstFrames(false, true, 0) && MenuOrFirstFrames(false, true, 999) && !MenuOrFirstFrames(false, true, 1000) &&
          !MenuOrFirstFrames(false, false, 10) && !MenuOrFirstFrames(false, true, -1));
    CHECK(std::strcmp(MenuKeepActText(MenuKeepAct::cap), "the cap") == 0 && std::strcmp(MenuKeepActText(MenuKeepAct::load), "a load") == 0);
    // the silence clock after her keep: down -> keep_end + the tail; others -> keep_end; a fresh SEN1 ends the tail
    CHECK(MenuSilenceFrom(100, 50, 0, true) == 100 && MenuSilenceFrom(40, 50, 0, false) == 50);
    CHECK(MenuSilenceFrom(100, 50, 1000, true) == 1000 + kMenuTailMs);
    CHECK(MenuSilenceFrom(100, 50, 1000, false) == 1000);
    CHECK(MenuSilenceFrom(1200, 50, 1000, true) == 1200);  // a SEN1 entry after the keep ended
    CHECK(MenuSilenceFrom(100, 9000, 1000, true) == 9000);  // frozen again after the tail: its freeze counts
    {
        LeaseIn l;
        l.frozen_by_us = true, l.cls = Class::near10;
        const double keep_end = 10000, now = keep_end + 3500;  // her body back on the host only 3.5 s after her menu
        l.frame_age_ms = now - MenuSilenceFrom(2000, 500, keep_end, true);
        CHECK(l.frame_age_ms < 0 && Lease(l) == LeaseVerdict::keep);
        l.frame_age_ms = now - MenuSilenceFrom(2000, 500, keep_end, false);
        CHECK(Lease(l) == LeaseVerdict::release_silence);  // a standing one: the usual 1.5 s after the keep
        l.frame_age_ms = (keep_end + kMenuTailMs + kSilenceNearMs + 1) - MenuSilenceFrom(2000, 500, keep_end, true);
        CHECK(Lease(l) == LeaseVerdict::release_silence);  // nothing came in the tail either: the old release
    }
    // the backstop: down + silence / hidden + the host's menu or its tail -> keep; not down, dead, another verdict, past the tail,
    // a SEN1 after his menu, past the cap -> the old release
    CHECK(MenuBackstopKeeps(cap, true, false, LeaseVerdict::release_silence, true, 2000, -1, false));
    CHECK(MenuBackstopKeeps(cap, true, false, LeaseVerdict::release_host_hidden, true, 2000, -1, true));  // during his menu a fresh SEN1 changes nothing
    CHECK(MenuBackstopKeeps(cap, true, false, LeaseVerdict::release_silence, false, -1, 2500, false));
    CHECK(!MenuBackstopKeeps(cap, true, false, LeaseVerdict::release_silence, false, -1, 2500, true));
    CHECK(!MenuBackstopKeeps(cap, true, false, LeaseVerdict::release_silence, false, -1, 6000, false));
    CHECK(!MenuBackstopKeeps(cap, false, false, LeaseVerdict::release_silence, true, 2000, -1, false));
    CHECK(!MenuBackstopKeeps(cap, true, true, LeaseVerdict::release_silence, true, 2000, -1, false));
    CHECK(!MenuBackstopKeeps(cap, true, false, LeaseVerdict::release_range, true, 2000, -1, false));
    CHECK(!MenuBackstopKeeps(cap, true, false, LeaseVerdict::release_host_unrealized, true, 2000, -1, false));
    CHECK(!MenuBackstopKeeps(cap, true, false, LeaseVerdict::release_silence, true, cap + 1, -1, false));
    CHECK(!MenuBackstopKeeps(0, true, false, LeaseVerdict::release_silence, true, 2000, -1, false));
    CHECK(DownDefeat(static_cast<std::uint8_t>(Defeat::faint)) && !DownDefeat(0));
}

// More than two players: the host's enemies for several guests.
void TestGuests() {
    using G = FpGate;
    const G none[3] = {G::no_peer, G::no_peer, G::no_peer}, second[3] = {G::no_peer, G::on, G::no_peer}, differ[3] = {G::differ, G::no_peer, G::on},
            later[3] = {G::no_peer, G::differ, G::not_theirs}, all[3] = {G::on, G::on, G::on};
    CHECK(PickGate(none, 3) == 0 && PickGate(second, 3) == 1 && PickGate(differ, 3) == 2 && PickGate(later, 3) == 1 && PickGate(all, 3) == 0);
    CHECK(PickGate(differ, 1) == 0 && PickGate(none, 1) == 0);  // two players: the partner's gate, whatever it says
    // an enemy counts by the guest nearest to it
    GuestPlaces gp;
    const double e[3] = {100, 0, 0}, a[3] = {0, 0, 0}, b[3] = {100, 30, 0}, c[3] = {500, 0, 0};
    CHECK(gp.NearestM(e) == -1);
    gp.Add(a);
    CHECK(gp.n == 1 && gp.NearestM(e) == 100);
    gp.Add(b), gp.Add(c);
    CHECK(gp.NearestM(e) == 30 && gp.NearestM(a) == 0);
    for (int i = 0; i < 20; ++i) gp.Add(e);
    CHECK(gp.n == GuestPlaces::kCap);
    // HITRES: one guest's answers a message, in order; a full window holds up nobody else
    struct Ans {
        int id;
        unsigned slot;
    };
    std::vector<Ans> q = {{1, 1}, {2, 0}, {3, 1}, {4, 2}, {5, 1}};
    unsigned slot = 9, idx[4] = {};
    CHECK(NextAnswers(q, 0u, 4, &slot, idx) == 3 && slot == 1 && idx[0] == 0 && idx[1] == 2 && idx[2] == 4);
    CHECK(NextAnswers(q, 0u, 2, &slot, idx) == 2 && slot == 1 && idx[1] == 2);
    CHECK(NextAnswers(q, 2u, 4, &slot, idx) == 1 && slot == 0 && idx[0] == 1);
    CHECK(NextAnswers(q, 3u, 4, &slot, idx) == 1 && slot == 2 && idx[0] == 3);
    CHECK(NextAnswers(q, 7u, 4, &slot, idx) == 0 && NextAnswers(std::vector<Ans>{}, 0u, 4, &slot, idx) == 0);
    // drained as the host does it, guest 2's window full throughout: hers stay, in order
    unsigned blocked = 0;
    std::vector<int> sent;
    while (const unsigned n = NextAnswers(q, blocked, 4, &slot, idx)) {
        if (slot == 1) {
            blocked |= 1u << slot;
            continue;
        }
        for (unsigned i = 0; i < n; ++i) sent.push_back(q[idx[i]].id);
        for (unsigned i = n; i-- > 0;) q.erase(q.begin() + idx[i]);
    }
    CHECK(sent == (std::vector<int>{2, 4}) && q.size() == 3 && q[0].id == 1 && q[1].id == 3 && q[2].id == 5);
    // each guest her own rate: one who fires fast costs the others nothing
    RateLimit r[2];
    for (int i = 0; i < 20; ++i) CHECK(r[0].Allow(7, 1000 + i, 20, 60));
    CHECK(!r[0].Allow(7, 1030, 20, 60) && r[1].Allow(7, 1030, 20, 60));
    // the host keeps his enemies with more than two players
    CHECK(st::cfgval::EnemyOwnerAllowed(true, 2) && !st::cfgval::EnemyOwnerAllowed(true, 3) && !st::cfgval::EnemyOwnerAllowed(true, 8));
    CHECK(st::cfgval::EnemyOwnerAllowed(false, 2) && st::cfgval::EnemyOwnerAllowed(false, 3));
}

int main() {
    TestMenuKeep();
    TestVitals();
    TestCampChangeWindow();
    TestTieKeep();
    TestDownCarry();
    TestCorpses();
    TestLethalRounds();
    TestCampGeometry();
    TestCampTake();
    TestCampTakeFirst();
    TestCampBack();
    TestCampSplits();
    TestCampAggregate();
    TestCampOwnProperty();
    TestCarryOutcome();
    TestFollowerGuard();
    TestHostDecideTake();
    TestHostDecideBack();
    TestHostOwnMachine();
    TestGuestOnOwn();
    TestOwnProperty();
    TestPoseAlloc();
    TestClasses();
    TestSchedule();
    TestPoseSlots();
    TestClock();
    TestInterp();
    TestBand();
    TestEligible();
    TestConfigValues();
    TestLease();
    TestKeySet();
    TestShotGate();
    TestDamagePolicy();
    TestFingerprintGate();
    TestPulls();
    TestHitVerdict();
    TestHitDedupe();
    TestFrames();
    TestHostSerial();
    TestRateLimit();
    TestGuests();
    TestApplyGate();
    TestOutcomes();
    TestDeadRelease();
    TestPoseDead();
    TestHitValues();
    TestRestrain();
    TestMirrorsB();
    TestSamDown();
    TestSingleRule();
    TestFingerprintGateUnchanged();
    TestSectionGate();
    TestClassSetPrint();
    TestSectionLethal();
    TestIdMap();
    TestIdtab();
    TestHitSources();
    TestPauseKeep();
    TestCampAlert();
    TestSeparate();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
