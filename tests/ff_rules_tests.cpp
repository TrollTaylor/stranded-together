// Friendly fire (native/mod/ff_rules.hpp): the host's rule over CAPS3 (the bits each side sends, the effective rule on each side,
// the dev override), FHIT's codec (SCN1 type 22) and its refusals, the attack kinds, the attacker's send limiter and the victim's
// gate. No game.
#include <cstdio>
#include <cstring>
#include <limits>

#include "ff_rules.hpp"

using namespace st::ffrules;
namespace S = st::scenerules;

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

void TestBits() {
    static_assert(S::kCap3FriendlyFireRule == 0x10 && S::kCap3FriendlyFireOn == 0x20, "the bits");
    static_assert((S::kCap3Known & S::kCap3FriendlyFireRule) && (S::kCap3Known & S::kCap3FriendlyFireOn), "known");
    // the bits do not collide with the earlier CAPS3 bits
    static_assert(((S::kCap3FactMirror | S::kCap3Resync | S::kCap3Force | S::kCap3MovieFollow) & (S::kCap3FriendlyFireRule | S::kCap3FriendlyFireOn)) == 0,
                  "no collision");
    CHECK(Caps3Bits(Side::none, true) == 0);
    CHECK(Caps3Bits(Side::host, false) == S::kCap3FriendlyFireRule);
    CHECK(Caps3Bits(Side::host, true) == (S::kCap3FriendlyFireRule | S::kCap3FriendlyFireOn));
    // the guest never says On, whatever her own key
    CHECK(Caps3Bits(Side::guest, true) == S::kCap3FriendlyFireRule);
    CHECK(Caps3Bits(Side::guest, false) == S::kCap3FriendlyFireRule);
}

void TestEffective() {
    const std::uint32_t rule = S::kCap3FriendlyFireRule, on = S::kCap3FriendlyFireOn;
    // no partner, no CAPS3 yet, an older partner (no Rule bit): off everywhere
    CHECK(!Effective(Side::none, true, true, rule | on));
    CHECK(!Effective(Side::host, true, false, 0));
    CHECK(!Effective(Side::guest, false, false, rule | on));
    CHECK(!Effective(Side::host, true, true, 0));
    CHECK(!Effective(Side::guest, false, true, on));  // On without Rule: not this rule
    // the host: its own key once the guest knows the rule
    CHECK(Effective(Side::host, true, true, rule));
    CHECK(!Effective(Side::host, false, true, rule));
    CHECK(!Effective(Side::host, false, true, rule | on));  // a guest's On bit never counts on the host
    // the guest: the host's On bit; her own key does not count
    CHECK(Effective(Side::guest, false, true, rule | on));
    CHECK(Effective(Side::guest, true, true, rule | on));
    CHECK(!Effective(Side::guest, true, true, rule));
    // unknown bits of a newer partner are ignored
    CHECK(Effective(Side::guest, false, true, rule | on | 0x80000000u));
    // both sides agree: the host's bits as the guest sees them, the guest's as the host sees them
    for (int key = 0; key < 2; ++key) {
        const bool host_on = Effective(Side::host, key != 0, true, Caps3Bits(Side::guest, false));
        const bool guest_on = Effective(Side::guest, false, true, Caps3Bits(Side::host, key != 0));
        CHECK(host_on == (key != 0) && guest_on == host_on);
    }
}

void TestDevOverride() {
    CHECK(!ShotsDevOverride(false, true, true));
    CHECK(!ShotsDevOverride(true, false, false));
    CHECK(ShotsDevOverride(true, true, false));
    CHECK(ShotsDevOverride(true, false, true));
}

void TestKinds() {
    CHECK(KindOfAttack(0x10B, false) == FhitKind::tackle);
    static const std::uint16_t kMelee[] = {0x117, 0x118, 0x119, 0x11D, 0x11E, 0x11F, 0x124, 0x129};
    static const std::uint16_t kCargo[] = {0x104, 0x105, 0x106};
    static const std::uint16_t kNone[] = {0x15E, 0x180, 0x157, 0x158, 0x47, 0x11A, 0x123, 0x12A, 0x103, 0x107};
    for (std::uint16_t a : kMelee) CHECK(KindOfAttack(a, false) == FhitKind::melee);
    for (std::uint16_t a : kCargo) CHECK(KindOfAttack(a, false) == FhitKind::cargo);
    // body contact, aim notices, bullets and vehicles never
    for (std::uint16_t a : kNone) CHECK(KindOfAttack(a, false) == FhitKind::none);
    // a blast (OursFor named a grenade of ours) whatever the id
    CHECK(KindOfAttack(0x0D, true) == FhitKind::blast);
    CHECK(std::strcmp(KindName(FhitKind::tackle), "tackle") == 0 && std::strcmp(KindName(FhitKind::none), "none") == 0);
}

void TestCodec() {
    FhitMsg m;
    m.attack = 0x117;
    m.kind = FhitKind::melee;
    m.flags = kFhitLethal;
    m.serial = 0x12345678u;
    m.amount = 42.5f;
    m.pos[0] = -1153.4f, m.pos[1] = 338.0f, m.pos[2] = 341.25f;
    std::uint8_t b[64];
    const std::size_t n = EncodeFhit(7, m, b, sizeof(b));
    CHECK(n == kScnFhitSize && n == S::kScnFhitSize && S::ScnSizeOf(S::kScnFhit) == kScnFhitSize);
    S::ScnHeader h;
    CHECK(S::DecodeScnHeader(b, n, h) && h.type == S::kScnFhit && h.seq == 7);
    FhitMsg r;
    CHECK(DecodeFhit(b, n, r));
    CHECK(r.attack == 0x117 && r.kind == FhitKind::melee && r.flags == kFhitLethal && r.serial == 0x12345678u && r.amount == 42.5f);
    CHECK(r.pos[0] == -1153.4f && r.pos[1] == 338.0f && r.pos[2] == 341.25f);
    // refusals: the encoder
    FhitMsg bad = m;
    bad.kind = FhitKind::none;
    CHECK(EncodeFhit(1, bad, b, sizeof(b)) == 0);
    bad = m, bad.flags = 2;
    CHECK(EncodeFhit(1, bad, b, sizeof(b)) == 0);
    CHECK(EncodeFhit(1, m, b, kScnFhitSize - 1) == 0);
    CHECK(EncodeFhit(1, m, nullptr, sizeof(b)) == 0);
    // refusals: the decoder (size, kind, flags, non-finite numbers, another type)
    std::uint8_t c[64];
    std::memcpy(c, b, n);
    CHECK(EncodeFhit(1, m, c, sizeof(c)) == n);
    CHECK(!DecodeFhit(c, n - 1, r));
    std::uint8_t d[64];
    std::memcpy(d, c, n), d[10] = 0;
    CHECK(!DecodeFhit(d, n, r));  // kind 0
    std::memcpy(d, c, n), d[10] = kFhitKindMax + 1;
    CHECK(!DecodeFhit(d, n, r));
    std::memcpy(d, c, n), d[11] = 4;
    CHECK(!DecodeFhit(d, n, r));  // an unknown flag
    std::memcpy(d, c, n), d[16] = 0, d[17] = 0, d[18] = 0xC0, d[19] = 0x7F;  // amount NaN
    CHECK(!DecodeFhit(d, n, r));
    std::memcpy(d, c, n), d[5] = S::kScnMovie;
    CHECK(!DecodeFhit(d, n, r));
    // every kind round-trips
    for (std::uint8_t k = 1; k <= kFhitKindMax; ++k) {
        FhitMsg x = m;
        x.kind = static_cast<FhitKind>(k);
        x.flags = 0;
        CHECK(EncodeFhit(2, x, b, sizeof(b)) == kScnFhitSize && DecodeFhit(b, kScnFhitSize, r) && r.kind == x.kind && r.flags == 0);
    }
}

void TestLimiter() {
    SendLimiter l;
    CHECK(LimiterAllows(l, 0x117, 1000));
    CHECK(!LimiterAllows(l, 0x117, 1100));  // the same strike's frames within 300 ms
    CHECK(LimiterAllows(l, 0x118, 1150));   // the combo's next strike
    CHECK(LimiterAllows(l, 0x117, 1400));   // 300 ms later: a new strike
    CHECK(!LimiterAllows(l, 0x119, 1500));  // a 4th within 1 s: capped
    CHECK(LimiterAllows(l, 0x119, 2001));   // the first left the window
    // the same attack held back keeps its first time (the window does not slide on refusals)
    SendLimiter k;
    CHECK(LimiterAllows(k, 0x10B, 0));
    CHECK(!LimiterAllows(k, 0x10B, 299));
    CHECK(LimiterAllows(k, 0x10B, 300));
}

void TestGate() {
    FhitGateIn g;
    CHECK(GateFhit(g) == FhitGate::rule_off);
    g.rule_on = true;
    CHECK(GateFhit(g) == FhitGate::no_sam);
    g.have_sam = true;
    g.dist_m = 1.2;
    CHECK(GateFhit(g) == FhitGate::apply);
    g.dist_m = kDodgeM;
    CHECK(GateFhit(g) == FhitGate::apply);
    g.dist_m = kDodgeM + 0.01;
    CHECK(GateFhit(g) == FhitGate::dodged);
    g.dist_m = 1.0;
    // the order: repeat, busy, passenger (the ride's guard), vehicle, down, then the dodge
    FhitGateIn a = g;
    a.down = true;
    CHECK(GateFhit(a) == FhitGate::down);
    a.vehicle = true;
    CHECK(GateFhit(a) == FhitGate::vehicle);
    a.passenger = true;
    CHECK(GateFhit(a) == FhitGate::passenger);
    a.busy = true;
    CHECK(GateFhit(a) == FhitGate::busy);
    a.repeat = true;
    CHECK(GateFhit(a) == FhitGate::repeat);
    FhitGateIn nan = g;
    nan.dist_m = std::numeric_limits<double>::quiet_NaN();  // a distance that is not a number counts as dodged
    CHECK(GateFhit(nan) == FhitGate::dodged);
    for (int v = 0; v <= static_cast<int>(FhitGate::no_sam); ++v) CHECK(std::strcmp(GateText(static_cast<FhitGate>(v)), "?") != 0);
}

}  // namespace

// Review fix: a new link session clears the repeat window (a restarted partner's serials start at 1 again).
void TestRecent() {
    RecentSerials r;
    CHECK(!r.Repeat(1) && !r.Repeat(2) && r.Repeat(1) && r.Repeat(2));
    CHECK(!r.Repeat(0) && !r.Repeat(0));  // 0 is never a repeat
    for (std::uint32_t i = 3; i < 3 + kRecent; ++i) r.Repeat(i);
    CHECK(!r.Repeat(1));  // out of the window
    r.Clear();
    CHECK(!r.Repeat(5) && !r.Repeat(6));  // the restarted partner's first strikes pass
    CHECK(r.Repeat(5));
}

int main() {
    TestRecent();
    TestBits();
    TestEffective();
    TestDevOverride();
    TestKinds();
    TestCodec();
    TestLimiter();
    TestGate();
    std::printf("ff_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
