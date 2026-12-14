// Floating carriers, the pure part (native/mod/carrier_rules.hpp; round 44 M10 G76). No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

#include "carrier_rules.hpp"

using namespace st::carrules;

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

void TestGate() {
    CHECK(GateOf(0, true, true) == Gate::off_solo);
    CHECK(GateOf(1, true, false) == Gate::off_switch);
    CHECK(GateOf(2, false, true) == Gate::off_host_save);
    CHECK(GateOf(1, true, true) == Gate::on && GateOf(2, true, true) == Gate::on);
    CHECK(std::strstr(GateText(Gate::off_switch), "carrier_sync=0") != nullptr);
    for (int g = 0; g <= 3; ++g) CHECK(std::strcmp(GateText(static_cast<Gate>(g)), "?") != 0);
}

void TestIds() {
    CHECK(IsCartId(0x012000) && IsCartId(0x012011) && IsCartId(0x013FFF));
    CHECK(!IsCartId(0x010000) && !IsCartId(0x014000) && !IsCartId(kNoId) && !IsCartId(0x020123));
    // the root walk: cart 0x012001 behind cart 0x012000, which Sam (0x000005) pulls
    std::map<std::uint32_t, std::uint32_t> pullers = {{0x012000, 0x000005}, {0x012001, 0x012000}};
    auto next = [&](std::uint32_t id) {
        const auto it = pullers.find(id);
        return it == pullers.end() ? kNoId : it->second;
    };
    CHECK(RootOf(0x012000, next) == 0x000005);  // the second cart's puller is the first cart
    CHECK(RootOf(0x000005, next) == 0x000005);  // pulled directly
    CHECK(RootOf(kNoId, next) == kNoId);
    // a chain whose front cart has no puller: nobody pulls it
    std::map<std::uint32_t, std::uint32_t> loose = {{0x012003, kNoId}};
    auto next2 = [&](std::uint32_t id) {
        const auto it = loose.find(id);
        return it == loose.end() ? kNoId : it->second;
    };
    CHECK(RootOf(0x012003, next2) == kNoId);
    // a loop (corrupt chain) ends without a root
    auto loop = [](std::uint32_t id) { return id == 0x012000 ? 0x012001u : 0x012000u; };
    CHECK(RootOf(0x012000, loop) == kNoId);
}

void TestHold() {
    HoldIn in;
    CHECK(Classify(in).hold == Hold::none && !Classify(in).ours);
    in.sam_id = 0x5, in.root = 0x5;
    CHECK(Classify(in).hold == Hold::sam && Classify(in).ours);
    in.root = 0x20040, in.vehicle_host_id = 0x20040, in.vehicle_ours = false;
    HoldOut o = Classify(in);
    CHECK(o.hold == Hold::vehicle && !o.ours && o.tow_host_id == 0x20040);
    in.vehicle_ours = true;
    CHECK(Classify(in).ours);
    in.sam_rides = true;
    CHECK(Classify(in).hold == Hold::ride && Classify(in).ours);
    HoldIn other;
    other.root = 0x777, other.sam_id = 0x5;
    CHECK(Classify(other).hold == Hold::other && !Classify(other).ours);
    HoldIn dev;
    dev.dev_tow = true;
    CHECK(Classify(dev).hold == Hold::dev && Classify(dev).ours);
    for (int h = 0; h <= 5; ++h) CHECK(std::strcmp(HoldText(static_cast<Hold>(h)), "?") != 0);
}

void TestMatch() {
    const double home[3] = {1226.28, 1318.63, 183.88}, far[3] = {1300, 1318, 184}, zero[3] = {0, 0, 0};
    const double near[3] = {1226.9, 1318.0, 184.0};
    CHECK(Match(0x012003, home, far, 0x012003, home) == MatchHow::home);
    CHECK(Match(0x012003, home, far, 0x012003, near) == MatchHow::home);   // within 2 m
    CHECK(Match(0x012003, home, far, 0x012004, home) == MatchHow::none);   // another id (three carts share one spot)
    CHECK(Match(0x012003, far, home, 0x012003, home) == MatchHow::place);  // our home differs, our copy sits at its home
    CHECK(Match(0x012003, far, far, 0x012003, home) == MatchHow::none);
    CHECK(Match(0x012003, home, home, 0x012003, zero) == MatchHow::none);  // an origin home (G28's stray cart at 0,0,0)
    CHECK(Match(0x010003, home, home, 0x010003, home) == MatchHow::none);  // not a cart id
    CHECK(std::strcmp(MatchText(MatchHow::home), "id + home") == 0);
}

void TestOwnership() {
    Own s;
    OwnStep st = HostOnClaim(s, true, true, false);
    CHECK(st.grant && st.next.owner == kOwnerGuest && st.next.epoch == 1);
    st = HostOnClaim(s, true, true, true);  // his Sam holds it: the host wins
    CHECK(!st.grant && st.deny == Deny::host_holds && st.next.owner == kOwnerHost);
    st = HostOnClaim(s, false, true, false);
    CHECK(!st.grant && st.deny == Deny::unknown);
    st = HostOnClaim(s, true, false, false);
    CHECK(!st.grant && st.deny == Deny::world);
    Own g;
    g.owner = kOwnerGuest, g.epoch = 3;
    st = HostOnClaim(g, true, true, true);  // a repeat after the grant: the same grant again
    CHECK(st.grant && st.next.epoch == 3);
    CHECK(HostOnRelease(g) && g.owner == kOwnerHost && g.epoch == 4);
    CHECK(!HostOnRelease(g) && g.epoch == 4);
    Own v;
    CHECK(GuestOnAnnounce(v, kOwnerGuest, 1) && v.owner == kOwnerGuest && v.epoch == 1);
    CHECK(!GuestOnAnnounce(v, kOwnerHost, 0) && v.owner == kOwnerGuest);  // older
    CHECK(GuestOnAnnounce(v, kOwnerHost, 2) && v.owner == kOwnerHost);
    CHECK(!GuestOnAnnounce(v, 7, 5));
    for (int d = 0; d <= 4; ++d) CHECK(std::strcmp(DenyText(static_cast<Deny>(d)), "?") != 0);
}

// Round 45 (review fix): the host takes a carrier back on a link drop / forgets it on his world reload; her stale view recovers.
void TestStaleOwnership() {
    // a link drop: hers at epoch 3 in both views; he takes it back (epoch 4) while she cannot hear it
    Own host, guest;
    host.owner = guest.owner = kOwnerGuest, host.epoch = guest.epoch = 3;
    CHECK(HostOnRelease(host) && host.owner == kOwnerHost && host.epoch == 4);
    // her frames at epoch 3: he answers BACK (his epoch), she takes it
    CHECK(HostOnGuestFrame(host, 3) == Answer::back_again);
    CHECK(GuestOnHost(guest, Kind::back, host.epoch) && guest.owner == kOwnerHost && guest.epoch == 4);
    // she holds it still: CLAIM, GRANT at 5
    OwnStep st = HostOnClaim(host, true, true, false);
    CHECK(st.grant && st.next.epoch == 5);
    host = st.next;
    CHECK(GuestOnHost(guest, Kind::grant, 5) && guest.owner == kOwnerGuest && guest.epoch == 5);
    CHECK(HostOnGuestFrame(host, 5) == Answer::take);
    CHECK(HostOnGuestFrame(host, 4) == Answer::drop);  // a frame from before the newer grant
    // her RELEASE of a carrier he owns already: BACK again (his epoch), no new epoch
    Own h2;
    h2.owner = kOwnerHost, h2.epoch = 7;
    CHECK(HostOnReleaseMsg(h2) == Answer::back_again && h2.epoch == 7 && h2.owner == kOwnerHost);
    // her RELEASE of one she owns (any epoch: she let go of it): his at a new epoch
    Own h3;
    h3.owner = kOwnerGuest, h3.epoch = 2;
    CHECK(HostOnReleaseMsg(h3) == Answer::back_new && h3.owner == kOwnerHost && h3.epoch == 3);
    // his world reload: his records start over (host, epoch 0); hers at epoch 5
    Own reload;
    CHECK(HostOnGuestFrame(reload, 5) == Answer::back_again);
    Own g2;
    g2.owner = kOwnerGuest, g2.epoch = 5;
    CHECK(GuestOnHost(g2, Kind::back, 0) && g2.owner == kOwnerHost && g2.epoch == 0);  // a lower epoch: taken (the old rule refused it)
    Own g3;
    g3.owner = kOwnerGuest, g3.epoch = 5;
    CHECK(!GuestOnAnnounce(g3, kOwnerHost, 0));  // the old rule, for the record
    CHECK(GuestOnHost(g3, Kind::frame, 0) && g3.owner == kOwnerHost && g3.epoch == 0);  // his frame after his reload: taken
    // after his reload a grant may carry a lower epoch than her stale view: taken
    Own g4;
    g4.owner = kOwnerHost, g4.epoch = 9;
    CHECK(GuestOnHost(g4, Kind::grant, 1) && g4.owner == kOwnerGuest && g4.epoch == 1);
    // a host frame at her own epoch while she owns it: not taken (his BACK answer to her frames settles it)
    Own g5;
    g5.owner = kOwnerGuest, g5.epoch = 2;
    CHECK(!GuestOnHost(g5, Kind::frame, 2) && g5.owner == kOwnerGuest);
    CHECK(GuestOnHost(g5, Kind::frame, 3) && g5.owner == kOwnerHost && g5.epoch == 3);
    // a host frame while he owns it in her view: taken at his epoch
    CHECK(GuestOnHost(g5, Kind::frame, 3) && g5.owner == kOwnerHost);
    CHECK(!GuestOnHost(g5, Kind::claim, 4) && !GuestOnHost(g5, Kind::deny, 4) && g5.epoch == 3);
    // her RELEASE retries are capped (an older host ignores them): she takes it as his at the next epoch
    Own g6;
    g6.owner = kOwnerGuest, g6.epoch = 3;
    CHECK(!GuestReleaseGiveUp(g6, kMaxReleases - 1) && g6.owner == kOwnerGuest);
    CHECK(GuestReleaseGiveUp(g6, kMaxReleases) && g6.owner == kOwnerHost && g6.epoch == 4);  // as an older host's take-back did
    CHECK(!GuestReleaseGiveUp(g6, kMaxReleases + 3));  // his already
    for (int a = 0; a <= 3; ++a) CHECK(std::strcmp(AnswerText(static_cast<Answer>(a)), "?") != 0);
}

void TestWire() {
    Msg m;
    m.kind = Kind::frame, m.from = 1, m.world = 7, m.sender_ms = 123456, m.seq = 9, m.n = 2;
    for (unsigned i = 0; i < 2; ++i) {
        Entry& e = m.e[i];
        e.id = 0x012000 + i, e.hold = Hold::sam, e.flags = kFlagMoving, e.tow_host_id = 0x20040, e.epoch = 3;
        e.home[0] = 1226.28f, e.home[1] = 1318.63f, e.home[2] = 183.88f;
        e.pos[0] = 1250.125 + i, e.pos[1] = 1320.5, e.pos[2] = 184.25;
        e.rot[0] = e.rot[4] = e.rot[8] = 1;
        e.vel[0] = 2.5f;
    }
    std::uint8_t buf[kMaxSize];
    const std::size_t n = Encode(m, buf, sizeof(buf));
    CHECK(n == kSvmHeaderSize + kHead + 2 * kEntrySize);
    CHECK(std::memcmp(buf, "SVM1", 4) == 0 && buf[4] == kSvmType && buf[5] == 1 && buf[6] == 0 && buf[7] == 0);
    Msg d;
    CHECK(Decode(buf, n, d));
    CHECK(d.kind == Kind::frame && d.from == 1 && d.world == 7 && d.sender_ms == 123456 && d.seq == 9 && d.n == 2);
    CHECK(d.e[1].id == 0x012001 && d.e[1].hold == Hold::sam && d.e[1].flags == kFlagMoving && d.e[1].tow_host_id == 0x20040 && d.e[1].epoch == 3);
    CHECK(d.e[1].pos[0] == 1251.125 && d.e[1].home[1] == 1318.63f && d.e[1].vel[0] == 2.5f && d.e[1].rot[8] == 1);
    CHECK(!Decode(buf, n - 1, d));
    buf[kSvmHeaderSize] = 'X';
    CHECK(!Decode(buf, n, d));
    // a claim carries exactly one entry
    Msg c;
    c.kind = Kind::claim, c.n = 2;
    c.e[0].id = c.e[1].id = 0x012000;
    CHECK(Encode(c, buf, sizeof(buf)) == 0);
    c.n = 1;
    CHECK(Encode(c, buf, sizeof(buf)) == kSvmHeaderSize + kHead + kEntrySize);
    CHECK(Decode(buf, kSvmHeaderSize + kHead + kEntrySize, d) && d.kind == Kind::claim);
    // a non-cart id / a NaN are refused
    Msg bad = m;
    bad.e[0].id = 0x020000;
    CHECK(Encode(bad, buf, sizeof(buf)) == 0);
    bad = m;
    bad.e[0].pos[2] = std::nan("");
    CHECK(Encode(bad, buf, sizeof(buf)) == 0);
    static_assert(kMaxSize <= 1024, "the link's cap");
    for (int k = 1; k <= 6; ++k) CHECK(std::strcmp(KindText(static_cast<Kind>(k)), "?") != 0);
}

void TestRateMirror() {
    CHECK(SendDue(true, 70, 0) && !SendDue(true, 30, 0));
    CHECK(SendDue(false, 1000, 0) && !SendDue(false, 500, 0) && !SendDue(false, 5000, kRestFrames));
    const double a[3] = {0, 0, 0}, b[3] = {3, 0, 0};
    float v[3];
    Velocity(a, 0, b, 1000, v);
    CHECK(std::fabs(v[0] - 3.0f) < 1e-5f && v[1] == 0);
    Velocity(a, 0, b, 3000, v);  // a gap over 2 s
    CHECK(v[0] == 0);
    const double jump[3] = {100, 0, 0};
    Velocity(a, 0, jump, 1000, v);  // 100 m/s: a teleport
    CHECK(v[0] == 0);
    Entry e;
    e.pos[0] = 10, e.vel[0] = 2, e.flags = kFlagMoving;
    double p[3];
    Extrapolate(e, 100, p);
    CHECK(std::fabs(p[0] - 10.2) < 1e-9);
    Extrapolate(e, 5000, p);  // capped at 300 ms
    CHECK(std::fabs(p[0] - 10.6) < 1e-9);
    e.flags = 0;
    Extrapolate(e, 100, p);  // at rest: none
    CHECK(p[0] == 10);
    ErrStats s;
    for (int i = 1; i <= 100; ++i) s.Add(i / 100.0);
    s.Add(std::nan(""));
    CHECK(s.n == 100 && std::fabs(Percentile(s.v, 0.5) - 0.5) < 1e-6 && std::fabs(Percentile(s.v, 0.95) - 0.95) < 1e-6 && std::fabs(s.max - 1.0f) < 1e-6);
    s.Clear();
    CHECK(s.n == 0 && Percentile(s.v, 0.5) == 0);
    const double sam[3] = {100, 200, 50};
    double t[3];
    TowPlace(sam, 0, 2, t);  // facing +y: 2.5 m behind
    CHECK(std::fabs(t[0] - 100) < 1e-9 && std::fabs(t[1] - 197.5) < 1e-9 && std::fabs(t[2] - 50.5) < 1e-9);
    TowPlace(sam, 0, 0, t);  // no facing: +x assumed
    CHECK(std::fabs(t[0] - 97.5) < 1e-9);
}
// Carrier ride: the ranks, the ranked claim, the take-over, her claim gate, SEAT, the seat math, the detach, the spare pick.
void TestRide() {
    CHECK(Rank(Hold::vehicle) == 3 && Rank(Hold::sam) == 2 && Rank(Hold::dev) == 2 && Rank(Hold::ride) == 1);
    CHECK(Rank(Hold::none) == 0 && Rank(Hold::other) == 0);
    // the ranked claim: her pull beats his ride; his pull beats her ride; a tie goes to the host; no hold of his: granted
    const Own s;
    OwnStep st = HostOnClaimRanked(s, true, true, Rank(Hold::ride), Rank(Hold::sam));
    CHECK(st.grant && st.next.owner == kOwnerGuest && st.next.epoch == 1);
    st = HostOnClaimRanked(s, true, true, Rank(Hold::sam), Rank(Hold::ride));
    CHECK(!st.grant && st.deny == Deny::host_holds);
    st = HostOnClaimRanked(s, true, true, Rank(Hold::sam), Rank(Hold::sam));
    CHECK(!st.grant && st.deny == Deny::host_holds);
    st = HostOnClaimRanked(s, true, true, 0, Rank(Hold::ride));
    CHECK(st.grant);
    st = HostOnClaimRanked(s, false, true, 0, Rank(Hold::ride));
    CHECK(!st.grant && st.deny == Deny::unknown);
    // the take-over: his pull while she rides; his ride after she let go; never on a tie or while hers outranks his
    Own g{kOwnerGuest, 4};
    CHECK(!HostTakeOver(g, Rank(Hold::ride), Rank(Hold::sam)) && g.owner == kOwnerGuest && g.epoch == 4);
    CHECK(!HostTakeOver(g, Rank(Hold::sam), Rank(Hold::sam)) && g.owner == kOwnerGuest);
    CHECK(!HostTakeOver(g, 0, 0) && g.owner == kOwnerGuest);
    CHECK(HostTakeOver(g, Rank(Hold::sam), Rank(Hold::ride)) && g.owner == kOwnerHost && g.epoch == 5);
    Own g2{kOwnerGuest, 1};
    CHECK(HostTakeOver(g2, Rank(Hold::ride), 0) && g2.owner == kOwnerHost && g2.epoch == 2);
    CHECK(!HostTakeOver(g2, Rank(Hold::sam), 0));  // his already
    // her claim gate
    CHECK(!GuestMayClaim(Rank(Hold::ride), Rank(Hold::sam), true));   // she rides his pulled carrier: no claim
    CHECK(GuestMayClaim(Rank(Hold::ride), Rank(Hold::sam), false));   // his frames stopped
    CHECK(GuestMayClaim(Rank(Hold::ride), Rank(Hold::none), true));   // he let go: hers (it slides with her)
    CHECK(GuestMayClaim(Rank(Hold::sam), Rank(Hold::ride), true));    // her pull beats his ride
    CHECK(!GuestMayClaim(Rank(Hold::sam), Rank(Hold::sam), true));    // a tie: his
    CHECK(!GuestMayClaim(0, 0, false));
    // SEAT on the wire (kind 7), one entry
    Msg m;
    m.kind = Kind::seat, m.from = 1, m.n = 1;
    m.e[0].id = 0x012011, m.e[0].hold = Hold::ride, m.e[0].flags = kSeatOn;
    m.e[0].pos[0] = 0.1, m.e[0].pos[1] = -0.4, m.e[0].pos[2] = 0.9;
    m.e[0].rot[0] = m.e[0].rot[4] = m.e[0].rot[8] = 1;
    std::uint8_t buf[kMaxSize];
    const std::size_t n = Encode(m, buf, sizeof(buf));
    CHECK(n == kSvmHeaderSize + kHead + kEntrySize);
    Msg d;
    CHECK(Decode(buf, n, d) && d.kind == Kind::seat && d.e[0].flags == kSeatOn && d.e[0].pos[2] == 0.9 && d.e[0].hold == Hold::ride);
    CHECK(std::strcmp(KindText(Kind::seat), "SEAT") == 0);
    buf[kSvmHeaderSize + 4] = 9;  // a kind this build does not know (8 is GONE since round 50)
    CHECK(!Decode(buf, n, d));
    m.n = 2;
    m.e[1] = m.e[0];
    CHECK(Encode(m, buf, sizeof(buf)) == 0);  // SEAT carries exactly one entry
    // the seat math: LocalOf / Compose round trip under a turned carrier (90 degrees about z)
    const double ppos[3] = {100, 200, 10};
    const float prot[9] = {0, 1, 0, -1, 0, 0, 0, 0, 1};
    const double cpos[3] = {100.5, 201, 10.8};
    const float crot[9] = {0, 1, 0, -1, 0, 0, 0, 0, 1};
    double lp[3];
    float lr[9];
    LocalOf(ppos, prot, cpos, crot, lp, lr);
    CHECK(std::fabs(lp[0] - 1.0) < 1e-6 && std::fabs(lp[1] + 0.5) < 1e-6 && std::fabs(lp[2] - 0.8) < 1e-6);
    CHECK(std::fabs(lr[0] - 1) < 1e-6 && std::fabs(lr[4] - 1) < 1e-6 && std::fabs(lr[8] - 1) < 1e-6);
    CHECK(SeatSane(lp, lr) && RotOk(lr));
    double wp[3];
    float wr[9];
    Compose(ppos, prot, lp, lr, wp, wr);
    CHECK(Dist(wp, cpos) < 1e-6);
    for (int i = 0; i < 9; ++i) CHECK(std::fabs(wr[i] - crot[i]) < 1e-6);
    // the same offset on another carrier place: the rider sits on that carrier
    const double p2[3] = {0, 0, 0};
    const float r2[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    Compose(p2, r2, lp, lr, wp, wr);
    CHECK(std::fabs(wp[0] - 1.0) < 1e-6 && std::fabs(wp[1] + 0.5) < 1e-6);
    const double distant[3] = {0, 0, 5};
    CHECK(!SeatSane(distant, lr));
    const float bad[9] = {2, 0, 0, 0, 1, 0, 0, 0, 1};
    CHECK(!RotOk(bad));
    // a change
    double lp2[3] = {lp[0] + 0.02, lp[1], lp[2]};
    CHECK(!SeatChanged(lp, lr, lp2, lr));
    lp2[0] = lp[0] + 0.05;
    CHECK(SeatChanged(lp, lr, lp2, lr));
    const float turned[9] = {0.99862f, 0.05234f, 0, -0.05234f, 0.99862f, 0, 0, 0, 1};  // 3 degrees
    CHECK(SeatChanged(lp, lr, lp, turned));
    CHECK(SeatDue(true, false, 0) && SeatDue(false, true, 250) && !SeatDue(false, true, 100) && SeatDue(false, false, 1000) && !SeatDue(false, false, 900));
    // the detach after getting off
    CHECK(DetachAfterRide(true, true, Rank(Hold::sam), 100));
    CHECK(!DetachAfterRide(false, true, Rank(Hold::sam), 100));   // not the puller: nothing to do
    CHECK(!DetachAfterRide(true, false, Rank(Hold::sam), 100));   // hers: a slope ride she owned keeps the native state
    CHECK(!DetachAfterRide(true, true, Rank(Hold::ride), 100));   // the partner only rides
    CHECK(!DetachAfterRide(true, true, Rank(Hold::sam), 2000));   // later: her own new pull
    // the spare pick: realized far first, then unrealized far, then the farthest near one; never an unusable one or the avoided id
    Spare sp[4];
    sp[0] = {0x012001, true, true, 20};
    sp[1] = {0x012002, true, false, 900};
    sp[2] = {0x012003, true, true, 120};
    sp[3] = {0x012004, false, true, 500};
    CHECK(PickSpare(sp, 4) == 2);
    CHECK(PickSpare(sp, 4, 0x012003) == 1);
    sp[1].usable = false, sp[2].usable = false;
    CHECK(PickSpare(sp, 4) == 0);
    sp[0].usable = false;
    CHECK(PickSpare(sp, 4) == -1);
    sp[0] = {0x020000, true, true, 500};  // not a cart id
    CHECK(PickSpare(sp, 1) == -1);
}

// Round 50 (r14): the guard.
void TestGuard() {
    // the place mode: 2 stored, 1 the world, unknown (a failed byte check): realized alone counts
    CHECK(Stored(kPlaceStored) && !Stored(kPlaceWorld) && !Stored(kPlaceUnknown) && !Stored(0));
    CHECK(Deployed(true, kPlaceWorld) && !Deployed(true, kPlaceStored) && !Deployed(false, kPlaceWorld) && Deployed(true, kPlaceUnknown));
    // GONE's reasons, in order: unseen (after the grace), stored, a jump, not realized (after the grace)
    CHECK(GoneOf(false, 500, true, 0, kPlaceWorld, false) == Gone::none);
    CHECK(GoneOf(false, 1000, true, 0, kPlaceWorld, false) == Gone::unseen);
    CHECK(GoneOf(true, 0, true, 0, kPlaceStored, false) == Gone::stored);
    CHECK(GoneOf(true, 0, false, 5000, kPlaceStored, true) == Gone::stored);
    CHECK(GoneOf(true, 0, true, 0, kPlaceWorld, true) == Gone::jump);
    CHECK(GoneOf(true, 0, false, 900, kPlaceWorld, false) == Gone::none);
    CHECK(GoneOf(true, 0, false, 1000, kPlaceWorld, false) == Gone::unrealized);
    CHECK(GoneOf(true, 0, true, 0, kPlaceUnknown, false) == Gone::none);
    for (int g = 0; g <= 4; ++g) CHECK(std::strcmp(GoneText(static_cast<Gone>(g)), "?") != 0);
    // the jump filter: 900 m in 66 ms; 25 m in 1 s (a towing truck) is no jump; 19 m at once is no jump; a bad place is no jump
    const double a[3] = {-1203.8, 300.6, 361.8}, far[3] = {-1913.7, 871.7, 220.0}, near25[3] = {-1178.8, 300.6, 361.8}, near19[3] = {-1184.8, 300.6, 361.8};
    const double zero[3] = {0, 0, 0};
    CHECK(Jump(a, 1000, far, 1066));
    CHECK(!Jump(a, 1000, far, 30000));  // 920 m in 29 s is 32 m/s: no jump (the mirror has ended long before: kMirrorHoldMs)
    CHECK(!Jump(a, 1000, near25, 2000));
    CHECK(Jump(a, 1000, near25, 1100));
    CHECK(!Jump(a, 1000, near19, 1000));
    CHECK(Jump(a, 1000, near25, 1000));  // no time between: a jump
    CHECK(!Jump(a, 1000, zero, 1066) && !Jump(zero, 1000, far, 1066));
    // the sender's clock wraps
    CHECK(SenderGapMs(0xFFFFFFF0u, 0x10u) == 32.0 && SenderGapMs(100, 66) == -34.0);
    // the guarded claim: stored on his side, her copy elsewhere, then the round 44 rules
    Own s;
    OwnStep st = HostOnClaimGuarded(s, true, true, false, true, false);
    CHECK(!st.grant && st.deny == kDenyStored && st.next.owner == kOwnerHost);
    st = HostOnClaimGuarded(s, true, true, false, false, true);
    CHECK(!st.grant && st.deny == kDenyApart);
    st = HostOnClaimGuarded(s, true, true, true, false, false);
    CHECK(!st.grant && st.deny == Deny::host_holds);
    st = HostOnClaimGuarded(s, false, true, false, true, false);
    CHECK(!st.grant && st.deny == Deny::unknown);
    st = HostOnClaimGuarded(s, true, false, false, false, false);
    CHECK(!st.grant && st.deny == Deny::world);
    st = HostOnClaimGuarded(s, true, true, false, false, false);
    CHECK(st.grant && st.next.owner == kOwnerGuest && st.next.epoch == 1);
    // a repeat of a granted claim is granted again even when her copy drifted apart (she pulls it); a stored copy is refused even then
    st = HostOnClaimGuarded(st.next, true, true, false, false, true);
    CHECK(st.grant && st.deny == Deny::already);
    CHECK(!HostOnClaimGuarded(Own{kOwnerGuest, 1}, true, true, false, true, false).grant);
    CHECK(std::strstr(GuardDenyText(kDenyStored), "stored") != nullptr && std::strstr(GuardDenyText(kDenyApart), "not where") != nullptr);
    CHECK(std::strcmp(GuardDenyText(Deny::host_holds), DenyText(Deny::host_holds)) == 0);
    // the take-back: only while she owns it and his Sam holds his copy; her stale frames, or nobody holds it, at rest, for 2 s
    CHECK(!GuardTakeBack(false, true, false, Hold::none, false, 9000));
    CHECK(!GuardTakeBack(true, false, false, Hold::none, false, 9000));
    CHECK(GuardTakeBack(true, true, false, Hold::sam, true, 0));
    CHECK(!GuardTakeBack(true, true, true, Hold::sam, false, 9000));       // she still pulls it
    CHECK(!GuardTakeBack(true, true, true, Hold::none, true, 9000));       // it coasts after her let-go
    CHECK(!GuardTakeBack(true, true, true, Hold::none, false, 1500));      // the gap between pulls
    CHECK(GuardTakeBack(true, true, true, Hold::none, false, 2000));
    // GONE on the wire (kind 8, one entry), refused by a decoder that stops at 7 (the older builds: never sent to them)
    Msg m;
    m.kind = Kind::gone, m.from = 1, m.n = 1;
    m.e[0].id = 0x012011, m.e[0].flags = static_cast<std::uint8_t>(Gone::stored), m.e[0].epoch = 3;
    m.e[0].pos[0] = -1203.8, m.e[0].pos[1] = 300.6, m.e[0].pos[2] = 361.8;
    m.e[0].rot[0] = m.e[0].rot[4] = m.e[0].rot[8] = 1;
    std::uint8_t buf[kMaxSize];
    const std::size_t n = Encode(m, buf, sizeof(buf));
    CHECK(n == kSvmHeaderSize + kHead + kEntrySize);
    Msg d;
    CHECK(Decode(buf, n, d) && d.kind == Kind::gone && static_cast<Gone>(d.e[0].flags) == Gone::stored && d.e[0].epoch == 3);
    CHECK(std::strcmp(KindText(Kind::gone), "GONE") == 0 && kMaxKind == 8);
    m.n = 2;
    m.e[1] = m.e[0];
    CHECK(Encode(m, buf, sizeof(buf)) == 0);  // GONE carries exactly one entry
}

// r14 fixer: the apart drop only for a frame that would start a mirror, never for the resumption of her ownership after a gap.
void TestApartResume() {
    const Own hers{kOwnerGuest, 4};
    CHECK(!ResumesOwnership(hers, 0));                     // nothing of hers posed yet under any epoch
    CHECK(!ResumesOwnership(hers, 3));                     // posed under an older ownership
    CHECK(ResumesOwnership(hers, 4));
    CHECK(!ResumesOwnership(Own{kOwnerHost, 4}, 4));       // his again (BACK, take-back)
    CHECK(ApartDrop(false, true, true, kApartM + 5, false));   // the first frame of a mirror, far from his copy: dropped
    CHECK(!ApartDrop(false, true, true, kApartM + 5, true));   // her frames resume after a 5 s stall, 25 m on: posed
    CHECK(!ApartDrop(true, true, true, kApartM + 5, false));   // fresh: the jump filter decides
    CHECK(!ApartDrop(false, false, true, kApartM + 5, false)); // the guest's side
    CHECK(!ApartDrop(false, true, false, kApartM + 5, false)); // a position unknown
    CHECK(!ApartDrop(false, true, true, kApartM - 1, false));  // near
}

}  // namespace

int main() {
    TestGate();
    TestIds();
    TestHold();
    TestMatch();
    TestOwnership();
    TestStaleOwnership();
    TestWire();
    TestRateMirror();
    TestRide();
    TestGuard();
    TestApartResume();
    std::printf("carrier_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
