// The Fun modes' shared rules (native/mod/fun_rules.hpp): the host's rule and FUN's codec (SCN1 type 23), the state frame STF1 with its
// events, who takes an event once, the send rates, the gate, shared pain. No game.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "fun_rules.hpp"
#include "pose_wire.hpp"

using namespace st::fun;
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

void TestKeys() {
    // the rule's own defaults are the table's, and every option of the table has its place in the rule
    std::size_t n = 0;
    const Mode* const m = Modes(&n);
    for (std::size_t i = 0; i < n; ++i) {
        Rule r;
        CHECK(!r.On(m[i].bit) && GetKey(r, m[i].key) == 0);
        CHECK(SetKey(r, m[i].key, 1) && r.modes == Mask(m[i].bit) && r.On(m[i].bit) && GetKey(r, m[i].key) == 1);
        CHECK(SetKey(r, m[i].key, 0) && r.modes == 0);
        for (unsigned k = 0; k < m[i].option_count; ++k) {
            const Option& o = m[i].options[k];
            CHECK(GetKey(r, o.key) == o.def);
            CHECK(SetKey(r, o.key, o.max + 1000) && GetKey(r, o.key) == o.max);
            CHECK(!SameSettings(r, Rule{}) || o.max == o.def);
            CHECK(SetKey(r, o.key, o.min - 1000) && GetKey(r, o.key) == o.min);
            CHECK(SetKey(r, o.key, o.def) && SameSettings(r, Rule{}));
        }
    }
    Rule r;
    CHECK(!SetKey(r, "fun_hey", 1) && !SetKey(r, "", 1) && !SetKey(r, "fun_tether_width", 1) && r.modes == 0 && GetKey(r, "fun_hey") == 0);
}

void TestModesFor() {
    CHECK(ModesFor(kAllModes, 1) == kAllModes && ModesFor(kAllModes, 2) == kAllModes);  // a host still alone keeps his choice
    CHECK(ModesFor(kAllModes, 3) == kAllModes);  // the rope is for up to three: what a run has shown
    CHECK(ModesFor(kAllModes, 4) == (kAllModes & ~Mask(kBitTether)));
    CHECK(ModesFor(kAllModes, 8) == (kAllModes & ~Mask(kBitTether)) && ModesFor(kAllModes, 9) == 0 && ModesFor(0, 2) == 0);
    CHECK(ModesFor(0xFFFFFFFFu, 2) == kAllModes);
}

Rule Sample() {
    Rule r;
    r.modes = Mask(kBitTether) | Mask(kBitMoon);
    r.epoch = 0x89ABCDEFu;
    r.seed = 0x01020304u;
    r.rope_m = 9, r.strength = 2, r.stumble = false, r.pace_pct = 60, r.pain_pct = 100, r.moon_pct = 80;
    return r;
}
void TestRuleCodec() {
    static_assert(kScnFun == 23 && kScnFunSize == 32, "FUN");
    std::uint8_t b[40] = {};
    const Rule a = Sample();
    CHECK(EncodeRule(7, a, b, 31) == 0 && EncodeRule(7, a, nullptr, 40) == 0);
    CHECK(EncodeRule(0x1234, a, b, sizeof(b)) == 32);
    CHECK(!std::memcmp(b, "SCN1", 4) && b[4] == 1 && b[5] == 23 && b[6] == 0x34 && b[7] == 0x12);
    CHECK(b[8] == (Mask(kBitTether) | Mask(kBitMoon)) && b[12] == 0xEF && b[15] == 0x89 && b[20] == 9 && b[21] == 2 && b[22] == 0 && b[23] == 0 && b[24] == 60 &&
          b[25] == 100 && b[26] == 0 && b[27] == 80 && b[28] == 0 && b[31] == 0);
    Rule r;
    CHECK(DecodeRule(b, 32, r) && SameSettings(r, a) && r.epoch == a.epoch && r.seed == a.seed);
    // refused: another size, an unknown mode, flag or byte, no epoch; and the out value is left alone
    const auto refuse = [&](int at, std::uint8_t v) {
        std::uint8_t c[32];
        std::memcpy(c, b, 32);
        c[at] = v;
        Rule o;
        o.rope_m = 77;
        return !DecodeRule(c, 32, o) && o.rope_m == 77;
    };
    CHECK(!DecodeRule(b, 31, r) && !DecodeRule(b, 33, r) && !DecodeRule(nullptr, 32, r));
    CHECK(refuse(5, 22) && refuse(5, 24) && refuse(4, 2) && refuse(0, 'X'));
    CHECK(refuse(8, 0x40) && refuse(8, 0x02) && refuse(9, 1) && refuse(11, 0x80) && refuse(22, 2) && refuse(23, 1) && refuse(26, 1) && refuse(28, 1) && refuse(29, 1) && refuse(30, 1) && refuse(31, 1));
    Rule bad = a;
    bad.modes = 0x40;
    CHECK(EncodeRule(1, bad, b, sizeof(b)) == 0);
    bad = a, bad.epoch = 0;
    CHECK(EncodeRule(1, bad, b, sizeof(b)) == 0);
    // values outside the table's ranges are brought into them
    CHECK(EncodeRule(1, a, b, sizeof(b)) == 32);
    b[20] = 200, b[21] = 9, b[24] = 0, b[25] = 255, b[27] = 1;
    CHECK(DecodeRule(b, 32, r) && r.rope_m == 15 && r.strength == 2 && r.pace_pct == 60 && r.pain_pct == 100 && r.moon_pct == 10);
    // all off is a rule too (the host turned the last mode off)
    Rule off;
    off.epoch = 5;
    CHECK(EncodeRule(1, off, b, sizeof(b)) == 32 && DecodeRule(b, 32, r) && r.modes == 0 && r.epoch == 5);
}

StfFrame Frame(unsigned events) {
    StfFrame f;
    f.seq = 0xFFFE, f.epoch = 0x89ABCDEFu, f.state = kStfGrounded | kStfBraced | kStfSwim, f.mass = 1234;
    f.prev = {1, 2, 600, 3, 255};
    f.next = {65535, 4, 5, 6, 7};
    f.wrap[0] = -300, f.wrap[1] = 32767, f.wrap[2] = -32768, f.wrap_side = 2;
    f.event_count = static_cast<std::uint8_t>(events);
    for (unsigned i = 0; i < events && i < kStfEvents; ++i) {
        StfEvent& e = f.events[i];
        e.id = static_cast<std::uint16_t>(65533 + i);
        e.kind = i & 1 ? EvKind::pain : EvKind::bonk;
        e.target = i & 1 ? kEveryone : static_cast<std::uint8_t>(7);
        e.a[0] = -100, e.a[3] = 100, e.arg = i & 1 ? 10000 : 0xFFFFFFFFu;
    }
    return f;
}
bool Same(const StfFrame& a, const StfFrame& b) {
    const auto side = [](const StfSide& x, const StfSide& y) { return x.exert == y.exert && x.resist == y.resist && x.len_cm == y.len_cm && x.link == y.link && x.e == y.e; };
    if (a.seq != b.seq || a.epoch != b.epoch || a.state != b.state || a.mass != b.mass || !side(a.prev, b.prev) || !side(a.next, b.next) || std::memcmp(a.wrap, b.wrap, 6) ||
        a.wrap_side != b.wrap_side || a.event_count != b.event_count)
        return false;
    for (unsigned i = 0; i < a.event_count; ++i) {
        const StfEvent &x = a.events[i], &y = b.events[i];
        if (x.id != y.id || x.kind != y.kind || x.target != y.target || std::memcmp(x.a, y.a, 8) || x.arg != y.arg) return false;
    }
    return true;
}
void TestStfCodec() {
    static_assert(kStfMax == 112, "link.cpp kFunMax");
    std::uint8_t b[128];
    for (unsigned n = 0; n <= 3; ++n) {  // (ids 65533, 65534, 65535: the fourth would be 0)
        const StfFrame a = Frame(n);
        StfFrame r;
        const std::size_t size = 48 + 16 * n;
        CHECK(EncodeStf(a, b, size - 1) == 0 && EncodeStf(a, b, sizeof(b)) == size);
        CHECK(!std::memcmp(b, "STF1", 4) && b[4] == 1 && b[5] == n);
        CHECK(DecodeStf(b, size, r) && Same(a, r));
        CHECK(!DecodeStf(b, size - 1, r) && !DecodeStf(b, size + 16, r) && !DecodeStf(b, 47, r));
        CHECK(st::wire::IsPresenceFrame(b, size));  // more than two players: the host relays it
    }
    StfFrame a = Frame(4);
    CHECK(EncodeStf(a, b, sizeof(b)) == 0);  // its fourth event has id 0
    a.events[3].id = 1;
    CHECK(EncodeStf(a, b, sizeof(b)) == 112);
    StfFrame r;
    CHECK(DecodeStf(b, 112, r) && Same(a, r));
    const auto refuse = [&](int at, std::uint8_t v) {
        std::uint8_t c[112];
        std::memcpy(c, b, 112);
        c[at] = v;
        return !DecodeStf(c, 112, r);
    };
    CHECK(!DecodeStf(nullptr, 112, r) && refuse(3, '2') && refuse(4, 2) && refuse(4, 0) && refuse(5, 3) && refuse(5, 5));
    CHECK(refuse(13, 0x08) && refuse(13, 0x20) && refuse(13, 0x80));  // state bits 0x800, 0x2000, 0x8000
    CHECK(refuse(38, 3));                                                  // the wrap side
    for (int at = 39; at < 48; ++at) CHECK(refuse(at, 1));                 // reserved
    CHECK(refuse(48 + 2, 0) && refuse(48 + 2, 3) && refuse(48 + 3, 8) && refuse(48 + 3, 0xFE));  // the kind, the target
    CHECK(refuse(64 + 14, 1));                                             // more pain than a whole bar
    std::uint8_t z[112];
    std::memcpy(z, b, 112);
    std::memset(z + 8, 0, 4);
    CHECK(!DecodeStf(z, 112, r));  // no epoch
    std::memcpy(z, b, 112);
    z[48] = z[49] = 0;
    CHECK(!DecodeStf(z, 112, r));  // an event without an id
    a.state = 0x800;
    CHECK(EncodeStf(a, b, sizeof(b)) == 0);
    a = Frame(0), a.epoch = 0;
    CHECK(EncodeStf(a, b, sizeof(b)) == 0);
    a = Frame(5);
    CHECK(EncodeStf(a, b, sizeof(b)) == 0);
}

void TestRates() {
    CHECK(std::fabs(SendPeriodMs(true, false) - 33.333) < 0.01 && SendPeriodMs(true, true) == SendPeriodMs(true, false));
    CHECK(SendPeriodMs(false, false) == 500.0 && SendPeriodMs(false, true) == 100.0);
    CHECK(FreshMs(true) == 500.0 && FreshMs(false) >= 2 * SendPeriodMs(false, false));  // one lost slow frame is not a lost partner
}

const std::int16_t kA[4] = {100, 0, 0, 0};
void TestEventOut() {
    EventOut q;
    StfFrame f;
    q.Fill(f, 0);
    CHECK(f.event_count == 0 && !q.Pending(0));
    CHECK(!q.Post(EvKind::none, 0, kA, 0, 0) && !q.Post(EvKind::bonk, 8, kA, 0, 0) && !q.Post(EvKind::pain, kEveryone, kA, 0, 0));
    CHECK(q.Post(EvKind::bonk, 1, kA, 0, 0) && q.Post(EvKind::pain, kEveryone, kA, 500, 1000));
    q.Fill(f, 1000);
    CHECK(f.event_count == 2 && f.events[0].id == 1 && f.events[0].kind == EvKind::bonk && f.events[0].a[0] == 100 && f.events[1].id == 2 && f.events[1].arg == 500);
    q.Fill(f, 1999);
    CHECK(f.event_count == 2);
    q.Fill(f, 2000);  // the first one's 2 s are over
    CHECK(f.event_count == 1 && f.events[0].id == 2 && q.Pending(2999) && !q.Pending(3000));
    // more than a frame holds: each goes out in turn, a ninth is refused
    for (int i = 0; i < 8; ++i) CHECK(q.Post(EvKind::bonk, 0, kA, 0, 5000));
    CHECK(!q.Post(EvKind::bonk, 0, kA, 0, 5000));
    unsigned seen = 0;
    for (int i = 0; i < 2; ++i) {
        q.Fill(f, 5000);
        CHECK(f.event_count == 4);
        for (unsigned k = 0; k < 4; ++k) seen |= 1u << (f.events[k].id - 3);
    }
    CHECK(seen == 0xFF);
    q.Clear();
    CHECK(!q.Pending(5000));
    // the ids wrap past 0
    EventOut w;
    for (unsigned i = 1; i <= 65536; ++i) {
        const double now = i * 3000.0;
        CHECK(w.Post(EvKind::bonk, 0, kA, 0, now));
        if (i >= 65535) {
            w.Fill(f, now);
            CHECK(f.event_count == 1 && f.events[0].id == (i == 65535 ? 65535 : 1));
        }
    }
}
void TestEventIn() {
    EventIn in;
    CHECK(in.Take(1, 5) && !in.Take(1, 5) && in.Take(1, 6) && !in.Take(1, 5));
    CHECK(in.Take(2, 5) && !in.Take(2, 5));  // a new link generation: the sender's ids may start over
    EventIn w;                                // across the ids' wrap, 32 back are known
    for (unsigned i = 0; i < 100; ++i) CHECK(w.Take(1, static_cast<std::uint16_t>(65500 + i)));
    for (unsigned i = 68; i < 100; ++i) CHECK(!w.Take(1, static_cast<std::uint16_t>(65500 + i)));
    CHECK(w.Take(1, static_cast<std::uint16_t>(65500 + 67)));
    CHECK(NewerFrame(false, 0, 0, 0, 0) && NewerFrame(true, 1, 5, 1, 6) && !NewerFrame(true, 1, 5, 1, 5) && !NewerFrame(true, 1, 5, 1, 4));
    CHECK(NewerFrame(true, 1, 65535, 1, 0) && !NewerFrame(true, 1, 0, 1, 65535) && NewerFrame(true, 1, 500, 2, 1));
}

void TestGate() {
    GateIn open;
    open.partner = open.sam = true;
    for (unsigned b = 0; b < kBitCount; ++b) CHECK(!GateBlock(b, open));
    CHECK(GateBlock(kBitMoon, GateIn{}));
    bool GateIn::* const shut[] = {&GateIn::visit, &GateIn::load, &GateIn::cutscene, &GateIn::room, &GateIn::menu, &GateIn::photo, &GateIn::down, &GateIn::boss};
    for (bool GateIn::* const w : shut) {
        GateIn g = open;
        g.*w = true;
        for (unsigned b = 0; b < kBitCount; ++b) CHECK(GateBlock(b, g));
    }
    for (bool GateIn::* const w : {&GateIn::partner, &GateIn::sam}) {
        GateIn g = open;
        g.*w = false;
        for (unsigned b = 0; b < kBitCount; ++b) CHECK(GateBlock(b, g));
    }
    GateIn v = open;
    v.vehicle = true;
    CHECK(GateBlock(kBitTether, v) && GateBlock(kBitBonk, v) && GateBlock(kBitMoon, v));
    CHECK(!GateBlock(kBitSpeed, v) && !GateBlock(kBitPain, v));
}

bool Near(double a, double b) { return std::fabs(a - b) < 1e-9; }
void TestPain() {
    PainWatch w;
    CHECK(w.Step(1.0, 0) == 0);
    CHECK(w.Step(0.9, 100) == 0 && w.Step(0.85, 200) == 0 && w.Step(0.85, 349) == 0);
    CHECK(Near(w.Step(0.85, 350), 0.15));  // everything of 250 ms, once
    CHECK(w.Step(0.85, 1000) == 0);
    CHECK(w.Step(0.845, 1100) == 0 && w.Step(0.845, 1400) == 0);  // a scratch: not worth telling
    CHECK(w.Step(1.0, 1500) == 0 && w.Step(1.0, 2000) == 0);      // healing is not shared
    CHECK(w.Step(-1.0, 2100) == 0 && w.Step(0.2, 2200) == 0 && w.Step(0.2, 2600) == 0);  // unknown (a load): starts over
    // the echo guard: what we took for a partner is not ours to tell, what comes on top is
    PainWatch e;
    e.Step(1.0, 0);
    e.Applied(0.2, 10);
    CHECK(e.Step(0.8, 20) == 0 && e.Step(0.8, 400) == 0);
    e.Applied(0.2, 500);
    CHECK(e.Step(0.5, 510) == 0 && Near(e.Step(0.5, 800), 0.1));
    e.Applied(0.2, 1000);  // the amount never came off within its second: later losses are ours
    CHECK(e.Step(0.5, 1999) == 0 && e.Step(0.3, 2001) == 0 && Near(e.Step(0.3, 2300), 0.2));
    const float nan = std::nanf("");
    CHECK(e.Step(nan, 2400) == 0 && e.Step(0.3, 2500) == 0 && e.Step(0.3, 3000) == 0);
    // the wire's unit, and what the others take: the share, never below a tenth of the bar
    CHECK(PainArg(0.15) == 1500 && PainArg(0.0) == 1 && PainArg(2.0) == 10000);
    CHECK(Near(PainTake(1.0, 2000, 50), 0.1) && Near(PainTake(1.0, 2000, 100), 0.2) && Near(PainTake(1.0, 2000, 25), 0.05));
    CHECK(Near(PainTake(0.15, 10000, 100), 0.05) && PainTake(0.10, 10000, 100) == 0 && PainTake(0.05, 10000, 100) == 0 && PainTake(-1.0, 5000, 100) == 0);
}
void TestBonk() {
    // the puncher: a combo of three punches is one bonk; two players each get their own
    BonkLimit l;
    CHECK(l.Allow(1, 0) && !l.Allow(1, 400) && !l.Allow(1, 999) && l.Allow(2, 400) && l.Allow(1, 1000));
    CHECK(!l.Allow(kMaxPlayers, 5000));
    l.Clear();
    CHECK(l.Allow(1, 1001));
    // the struck one
    BonkIn ok;
    ok.dist_m = 1.5;
    CHECK(!BonkBlock(ok));
    BonkIn b = ok;
    b.since_ms = kBonkRestMs - 1;
    CHECK(BonkBlock(b));  // he is not kept on the ground
    b.since_ms = kBonkRestMs;
    CHECK(!BonkBlock(b));
    b = ok, b.on_rope = true;
    CHECK(BonkBlock(b));
    b = ok, b.carried = true;
    CHECK(BonkBlock(b));
    for (double d : {-1.0, 4.1, 1e18, static_cast<double>(std::nanf(""))}) {
        b = ok, b.dist_m = d;
        CHECK(BonkBlock(b));
    }
    static_assert(kBonkGuardMs < kBonkRestMs, "his health is kept for the throw, not until the next one");
    // the way, as the event carries it
    std::int16_t a[4] = {9, 9, 9, 9};
    CHECK(BonkWay(3.0, -4.0, a) && a[0] == 60 && a[1] == -80 && a[2] == 0 && a[3] == 0);
    CHECK(!BonkWay(0, 0, a) && !BonkWay(std::nan(""), 1, a) && !BonkWay(1e9, 0, a));
}
}  // namespace

int main() {
    TestKeys();
    TestModesFor();
    TestRuleCodec();
    TestStfCodec();
    TestRates();
    TestEventOut();
    TestEventIn();
    TestGate();
    TestPain();
    TestBonk();
    std::printf("fun_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
