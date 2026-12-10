// GitHub issue #29: the guest's own cosmetics across loads of the host's save, the pure part (native/mod/cosmetics_rules.hpp):
// the gate, the plan, the snapshot refresh with held fields, the watch, the file, the log text. No game.
#include <cstdio>
#include <cstring>

#include "cosmetics_rules.hpp"

using namespace st::cosmetics;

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

constexpr int kGlassesA = 0, kGlassesB = 1, kCap = 2, kSanta = 3, kHeadcrab = 4, kHair = 5, kCyphead = 6;
constexpr int F(int type_index) { return kBytes + type_index; }
constexpr std::uint16_t Bit(int t) { return static_cast<std::uint16_t>(1u << t); }

Look Make(std::uint8_t a_lens, std::uint8_t b_lens, std::uint8_t a_frame, std::uint8_t b_frame, std::uint8_t cap, std::uint8_t suit, std::uint16_t have,
          std::uint16_t worn) {
    Look l;
    l.b[0] = a_lens, l.b[1] = b_lens, l.b[2] = a_frame, l.b[3] = b_frame, l.b[4] = cap, l.b[5] = suit;
    l.have = have;
    l.worn = worn;
    l.valid = true;
    return l;
}

const std::uint16_t kAll = static_cast<std::uint16_t>((1u << kTypeCount) - 1u);

void TestTypes() {
    static_assert(kTypeCount == 7 && kFields == 13, "the cosmetic fields");
    CHECK(TypeIndex(0x0D) == kGlassesA && TypeIndex(0x0E) == kGlassesB && TypeIndex(0x0F) == kCap && TypeIndex(0x24) == kSanta);
    CHECK(TypeIndex(0x31) == kHeadcrab && TypeIndex(0x32) == kHair && TypeIndex(0x35) == kCyphead);
    // equipment and the unnamed types are never cosmetics
    CHECK(TypeIndex(0x03) < 0 && TypeIndex(0x0C) < 0 && TypeIndex(0x09) < 0 && TypeIndex(0x06) < 0 && TypeIndex(0x33) < 0 && TypeIndex(0x34) < 0 &&
          TypeIndex(0x00) < 0 && TypeIndex(0x2C) < 0);
    CHECK(std::strcmp(FieldName(4), "cap colour") == 0 && std::strcmp(FieldName(F(kCap)), "Bridges cap") == 0 && std::strcmp(FieldName(99), "?") == 0);
    CHECK(ByteOk(0, 63) && !ByteOk(0, 64) && ByteOk(4, 24) && !ByteOk(4, 25) && ByteOk(5, 16) && !ByteOk(5, 17) && !ByteOk(6, 0));
    const Look l = Make(1, 2, 3, 4, 5, 6, Bit(kCap) | Bit(kGlassesA), Bit(kCap));
    CHECK(Field(l, 4) == 5 && Field(l, F(kCap)) == 1 && Field(l, F(kGlassesA)) == 0 && Field(l, F(kSanta)) == 0xFF);
}

void TestGate() {
    CHECK(ModeOf(0) == Mode::off && ModeOf(1) == Mode::restore && ModeOf(2) == Mode::log_only && ModeOf(9) == Mode::off);
    CHECK(Gate(2, true, true, Mode::restore) == nullptr);
    CHECK(Gate(2, true, true, Mode::log_only) == nullptr);
    CHECK(Gate(2, true, true, Mode::off) != nullptr);
    CHECK(Gate(1, true, true, Mode::restore) != nullptr);   // the host: never
    CHECK(Gate(0, true, true, Mode::restore) != nullptr);
    CHECK(Gate(2, false, true, Mode::restore) != nullptr);  // host_save=0: her own save
    CHECK(Gate(2, true, false, Mode::restore) != nullptr);  // never on a real save
}

void TestPlan() {
    // her look: glasses A colours, cap colour 9, suit 4, the Bridges cap on; the host's world: defaults, glasses A on
    const Look hers = Make(5, 0, 3, 0, 9, 4, kAll, Bit(kCap));
    const Look host = Make(0, 0, 0, 0, 0, 16, kAll, Bit(kGlassesA));
    Plan p = MakePlan(hers, host, 0);
    CHECK(p.n == 6 && p.missing == 0);
    CHECK(p.w[0].field == 0 && p.w[0].value == 5);
    CHECK(p.w[1].field == 2 && p.w[1].value == 3);
    CHECK(p.w[2].field == 4 && p.w[2].value == 9);
    CHECK(p.w[3].field == 5 && p.w[3].value == 4);
    // the take-off before the put-on
    CHECK(p.w[4].field == F(kGlassesA) && p.w[4].value == 0);
    CHECK(p.w[5].field == F(kCap) && p.w[5].value == 1);
    char d[300];
    CHECK(std::strcmp(DescribePlan(p, d, sizeof(d)), "glasses A lens 5, glasses A frame 3, cap colour 9, suit colour 4, glasses A off, Bridges cap on") == 0);
    // Fragile's suit colour pick keeps the suit byte
    p = MakePlan(hers, host, kSuitMask);
    CHECK(p.n == 5);
    for (int i = 0; i < p.n; ++i) CHECK(p.w[i].field != kSuitByte);
    // equal: nothing
    CHECK(MakePlan(hers, hers, 0).n == 0);
    // an invalid side: nothing
    CHECK(MakePlan(Look{}, host, 0).n == 0 && MakePlan(hers, Look{}, 0).n == 0);
    // a byte out of range on either side is never written
    Look odd = hers;
    odd.b[4] = 200;
    CHECK(MakePlan(odd, host, 0).n == 5);
    Look odd_cur = host;
    odd_cur.b[5] = 0xFF;
    CHECK(MakePlan(hers, odd_cur, 0).n == 5);
    // she wears the Santa hat, this world has no entry of it: missing, the host's glasses still come off
    const Look santa = Make(0, 0, 0, 0, 0, 16, kAll, Bit(kSanta));
    const Look no_santa = Make(0, 0, 0, 0, 0, 16, static_cast<std::uint16_t>(kAll & ~Bit(kSanta)), Bit(kGlassesA));
    p = MakePlan(santa, no_santa, 0);
    CHECK(p.n == 1 && p.w[0].field == F(kGlassesA) && p.w[0].value == 0);
    CHECK(p.missing == (1u << F(kSanta)));
    DescribeMask(p.missing, d, sizeof(d));
    CHECK(std::strcmp(d, "Santa hat") == 0);
    // the host wears a headcrab she has no entry of: taken off (it is his)
    const Look mine = Make(0, 0, 0, 0, 0, 16, Bit(kCap), 0);
    const Look his = Make(0, 0, 0, 0, 0, 16, Bit(kCap) | Bit(kHeadcrab), Bit(kHeadcrab));
    p = MakePlan(mine, his, 0);
    CHECK(p.n == 1 && p.w[0].field == F(kHeadcrab) && p.w[0].value == 0 && p.missing == 0);
    // a skipped accessory is left alone
    CHECK(MakePlan(mine, his, 1u << F(kHeadcrab)).n == 0);
}

void TestRefresh() {
    Look snap;
    std::uint32_t hold = 0;
    const Look none;
    // the first refresh takes everything valid
    const Look a = Make(5, 1, 3, 2, 9, 4, static_cast<std::uint16_t>(kAll & ~Bit(kSanta)), Bit(kCap));
    std::uint32_t ch = Refresh(snap, a, hold, none);
    CHECK(snap.valid && Equal(snap, a) && ch == (1u << kFields) - 1u);
    // unchanged: 0
    CHECK(Refresh(snap, a, hold, none) == 0);
    // she changes the cap colour and takes the cap off
    Look b = a;
    b.b[4] = 11;
    b.worn = 0;
    ch = Refresh(snap, b, hold, none);
    CHECK(ch == ((1u << 4) | (1u << F(kCap))) && snap.b[4] == 11 && !(snap.worn & Bit(kCap)));
    // a world without the cap entry: hers stays (she still has it)
    Look c = b;
    c.have = static_cast<std::uint16_t>(c.have & ~Bit(kCap));
    snap.worn |= Bit(kCap);  // say she wore it
    ch = Refresh(snap, c, hold, none);
    CHECK(ch == 0 && (snap.have & Bit(kCap)) && (snap.worn & Bit(kCap)));
    // a byte out of range is not taken
    Look d = b;
    d.b[5] = 77;
    d.worn = snap.worn;
    ch = Refresh(snap, d, hold, none);
    CHECK(snap.b[5] == 4);
    // invalid input: nothing
    CHECK(Refresh(snap, Look{}, hold, none) == 0);
}

void TestHold() {
    // the restore gave up on the cap colour (the game kept 0): the snapshot keeps her 9 while the world shows the host's 0
    Look snap = Make(5, 0, 3, 0, 9, 4, kAll, Bit(kCap));
    const Look host = Make(5, 0, 3, 0, 0, 4, kAll, Bit(kCap));
    std::uint32_t hold = 1u << 4;
    const Look at_done = host;
    CHECK(Refresh(snap, host, hold, at_done) == 0 && snap.b[4] == 9 && hold == (1u << 4));
    // she changes it herself to 12: taken, released
    Look mine = host;
    mine.b[4] = 12;
    const std::uint32_t ch = Refresh(snap, mine, hold, at_done);
    CHECK(ch == (1u << 4) && snap.b[4] == 12 && hold == 0);
    // an accessory held the same way
    snap = Make(0, 0, 0, 0, 0, 16, kAll, Bit(kHair));
    const Look w = Make(0, 0, 0, 0, 0, 16, kAll, 0);
    hold = 1u << F(kHair);
    CHECK(Refresh(snap, w, hold, w) == 0 && (snap.worn & Bit(kHair)));
}

void TestWatch() {
    Watch w;
    const std::uintptr_t p1 = 0x1000, p2 = 0x2000;
    // not ready: nothing
    CHECK(w.Step(false, 1, p1, false, 0) == Act::none);
    CHECK(w.Step(true, 1, 0, false, 0) == Act::none);  // no player
    // ready: the settle wait, then the restore
    CHECK(w.Step(true, 1, p1, false, 100) == Act::none);
    CHECK(w.Step(true, 1, p1, false, 100 + Watch::kSettleMs - 1) == Act::none);
    CHECK(!w.Steady(1, p1));
    CHECK(w.Step(true, 1, p1, false, 100 + Watch::kSettleMs) == Act::restore && w.round == 1);
    double t = 100 + Watch::kSettleMs;
    CHECK(w.Step(true, 1, p1, false, t + Watch::kVerifyMs - 1) == Act::none);
    CHECK(w.Step(true, 1, p1, false, t + Watch::kVerifyMs) == Act::verify && w.round == 2 && w.MoreRounds());
    t += Watch::kVerifyMs;
    CHECK(w.Step(true, 1, p1, false, t + Watch::kVerifyMs) == Act::verify && w.round == 3 && !w.MoreRounds());
    t += Watch::kVerifyMs;
    w.Done(t);
    CHECK(w.Steady(1, p1) && !w.Steady(2, p1) && !w.Steady(1, p2));
    // snapshots every 2 s
    CHECK(w.Step(true, 1, p1, false, t + 1) == Act::none);
    CHECK(w.Step(true, 1, p1, false, t + Watch::kSnapEveryMs) == Act::snapshot);
    t += Watch::kSnapEveryMs;
    // the wardrobe: nothing while open; its close asks for a snapshot 0.5 s on
    CHECK(w.Step(true, 1, p1, true, t + 5000) == Act::none);
    w.AskSnapshot(t + 5500);
    CHECK(w.Step(true, 1, p1, false, t + 5499) == Act::snapshot);  // the 2 s refresh was due already
    CHECK(w.Step(true, 1, p1, false, t + 5500) == Act::snapshot);  // the close's own
    CHECK(w.Step(true, 1, p1, false, t + 5600) == Act::none);
    t += 5600;
    // a load: not ready (nothing), then a new serial: the settle wait again, no snapshot meanwhile
    CHECK(w.Step(false, 1, p1, false, t + 100) == Act::none);
    CHECK(w.Step(true, 2, p1, false, t + 200) == Act::none && !w.Steady(2, p1));
    CHECK(w.Step(true, 2, p1, false, t + 200 + Watch::kSettleMs) == Act::restore);
    w.Done(t + 300 + Watch::kSettleMs);
    t += 300 + Watch::kSettleMs;
    // a respawn (a new local player, the same serial): a restore again
    CHECK(w.Step(true, 2, p2, false, t + 1) == Act::none && !w.Steady(2, p2));
    CHECK(w.Step(true, 2, p2, false, t + 1 + Watch::kSettleMs) == Act::restore);
    // a moment not ready mid-settle in the same world does not restart the key
    Watch v;
    CHECK(v.Step(true, 5, p1, false, 0) == Act::none);
    CHECK(v.Step(false, 5, p1, false, 1000) == Act::none);
    CHECK(v.Step(true, 5, p1, false, 1500) == Act::none);
    CHECK(v.Step(true, 5, p1, false, 1500 + Watch::kSettleMs) == Act::restore);
    // the wardrobe open at the settle: the restore waits for its close
    Watch u;
    CHECK(u.Step(true, 7, p1, false, 0) == Act::none);
    CHECK(u.Step(true, 7, p1, true, Watch::kSettleMs + 10) == Act::none);
    CHECK(u.Step(true, 7, p1, false, Watch::kSettleMs + 20) == Act::restore);
    // AskSnapshot outside the steady phase is ignored
    Watch x;
    x.AskSnapshot(10);
    CHECK(x.snap_due < 0);
}

void TestFile() {
    const Look l = Make(5, 1, 3, 2, 9, 4, kAll, static_cast<std::uint16_t>(Bit(kCap) | Bit(kGlassesB)));
    char b[96];
    CHECK(Encode(l, b, sizeof(b)) > 0);
    CHECK(std::strcmp(b, "cosmetics v1 5 1 3 2 9 4 127 6\r\n") == 0);
    Look r;
    CHECK(Decode(b, &r) && Equal(r, l) && r.valid);
    CHECK(!Decode("", &r) && !Decode("cosmetics v2 1 2 3 4 5 6 7 0", &r) && !Decode("cosmetics v1 1 2 3", &r));
    CHECK(!Decode("cosmetics v1 1 2 3 4 5 6 128 0", &r));   // an unknown type bit
    CHECK(!Decode("cosmetics v1 1 2 3 4 5 6 1 2", &r));     // worn without an entry
    CHECK(!Decode("cosmetics v1 1 2 3 4 5 300 1 1", &r));   // not a byte
    CHECK(!Decode(nullptr, &r));
}

void TestDescribe() {
    char d[300];
    CHECK(std::strcmp(Describe(Look{}, d, sizeof(d)), "none") == 0);
    const Look l = Make(5, 4, 3, 23, 9, 4, static_cast<std::uint16_t>(Bit(kGlassesA) | Bit(kCap) | Bit(kSanta)), static_cast<std::uint16_t>(Bit(kGlassesA) | Bit(kCap)));
    Describe(l, d, sizeof(d));
    CHECK(std::strcmp(d, "glasses A lens 5 frame 3, B lens 4 frame 23, cap colour 9, suit colour 4; worn: glasses A, Bridges cap (3 of 7 entries)") == 0);
    const Look n = Make(0, 0, 0, 0, 0, 16, 0, 0);
    Describe(n, d, sizeof(d));
    CHECK(std::strstr(d, "worn: none (0 of 7 entries)") != nullptr);
    Plan p;
    CHECK(std::strcmp(DescribePlan(p, d, sizeof(d)), "nothing") == 0);
    CHECK(std::strcmp(DescribeMask(0, d, sizeof(d)), "none") == 0);
    CHECK(std::strcmp(DescribeMask((1u << 4) | (1u << F(kCyphead)), d, sizeof(d)), "cap colour, cyphead") == 0);
    // a small buffer stays terminated
    char small[8];
    DescribePlan(MakePlan(l, n, 0), small, sizeof(small));
    CHECK(std::strlen(small) < sizeof(small));
}
}  // namespace

int main() {
    TestTypes();
    TestGate();
    TestPlan();
    TestRefresh();
    TestHold();
    TestWatch();
    TestFile();
    TestDescribe();
    std::printf("cosmetics_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
