// World cargo, the pure part (native/mod/world_cargo_rules.hpp; round 43 M9 G68). No game.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "world_cargo_rules.hpp"

using namespace st::wcargorules;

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

Piece P(std::uint16_t idx, std::uint32_t code, float x, float y, float z, std::uint8_t flags = 0) {
    Piece p;
    p.idx = idx, p.code = code, p.pos[0] = x, p.pos[1] = y, p.pos[2] = z, p.flags = flags, p.model = 3;
    return p;
}
const float kSam[3] = {0, 0, 0};

void TestGate() {
    CHECK(GateOf(0, true, 1) == Gate::off_solo);
    CHECK(GateOf(3, true, 1) == Gate::off_solo);
    CHECK(GateOf(1, true, 0) == Gate::off_switch);
    CHECK(GateOf(2, false, 1) == Gate::off_host_save);
    CHECK(GateOf(1, true, 1) == Gate::on && GateOf(2, true, 1) == Gate::on);
    CHECK(std::strcmp(GateText(Gate::on), "on") == 0);
}

void TestQuat() {
    // identity
    float r[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, q[4], b[3][3];
    CHECK(QuatFromRows(r, q) && std::fabs(q[3] - 1) < 1e-6);
    // a yaw of 70 degrees about z, then a tilt: round trip through the i16 wire
    const double a = 70 * 3.14159265358979 / 180, t = 0.3;
    const double ca = std::cos(a), sa = std::sin(a), ct = std::cos(t), st = std::sin(t);
    // Rz(a) * Rx(t)
    const double m[3][3] = {{ca, -sa * ct, sa * st}, {sa, ca * ct, -ca * st}, {0, st, ct}};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r[i][j] = static_cast<float>(m[i][j]);
    CHECK(QuatFromRows(r, q));
    Census c;
    c.n = 1;
    c.p[0] = P(5, 77, 1, 2, 3);
    std::memcpy(c.p[0].q, q, sizeof(q));
    std::uint8_t buf[kMaxSize];
    const std::size_t n = EncodeCensus(c, buf, sizeof(buf));
    Census d;
    CHECK(n == kHeaderSize + kPieceSize && DecodeCensus(buf, n, d));
    RowsFromQuat(d.p[0].q, b);
    double worst = 0;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) worst = std::fmax(worst, std::fabs(b[i][j] - r[i][j]));
    CHECK(worst < 2e-4);
    // the other branches (trace <= 0): a half turn about x, y, z
    const float hx[3][3] = {{1, 0, 0}, {0, -1, 0}, {0, 0, -1}}, hy[3][3] = {{-1, 0, 0}, {0, 1, 0}, {0, 0, -1}}, hz[3][3] = {{-1, 0, 0}, {0, -1, 0}, {0, 0, 1}};
    using M3 = const float[3][3];
    M3* const halves[3] = {&hx, &hy, &hz};
    for (M3* h : halves) {
        CHECK(QuatFromRows(*h, q));
        RowsFromQuat(q, b);
        double w = 0;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) w = std::fmax(w, std::fabs(b[i][j] - (*h)[i][j]));
        CHECK(w < 1e-5);
    }
    // not a rotation: identity, false
    const float bad[3][3] = {{0, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    CHECK(!QuatFromRows(bad, q) && q[3] == 1 && q[0] == 0);
}

void TestWire() {
    Census c;
    c.flags = kFromHost | kComplete;
    c.seq = 0x01020304u, c.sender_ms = 0xA0B0C0D0u, c.world = 7;
    c.sam[0] = -1153.4f, c.sam[1] = 338.0f, c.sam[2] = 12.5f;
    c.radius = 120;
    c.n = kMaxPieces;
    for (unsigned i = 0; i < c.n; ++i) {
        c.p[i] = P(static_cast<std::uint16_t>(100 + i), 0x10000u + i, static_cast<float>(i), 2, 3, kOrder);
        c.p[i].sid = static_cast<std::uint16_t>(i + 1), c.p[i].life = 200, c.p[i].kase = 1, c.p[i].use = 2, c.p[i].vol = 1, c.p[i].order = 0x1234;
    }
    std::uint8_t buf[kMaxSize + 8];
    const std::size_t n = EncodeCensus(c, buf, sizeof(buf));
    CHECK(n == kMaxSize && n == 900 && n <= 1024);
    CHECK(std::memcmp(buf, "BAG1", 4) == 0 && buf[4] == kVersion && TypeOf(buf, n) == 1);
    Census d;
    CHECK(DecodeCensus(buf, n, d));
    CHECK(d.flags == c.flags && d.seq == c.seq && d.sender_ms == c.sender_ms && d.world == 7 && d.n == kMaxPieces && d.radius == 120);
    CHECK(d.sam[0] == c.sam[0] && d.sam[2] == c.sam[2]);
    CHECK(d.p[23].idx == 123 && d.p[23].code == 0x10017u && d.p[23].sid == 24 && d.p[23].pos[0] == 23 && d.p[23].model == 3);
    CHECK(d.p[5].life == 200 && d.p[5].kase == 1 && d.p[5].use == 2 && d.p[5].vol == 1 && d.p[5].order == 0x1234 && d.p[5].flags == kOrder);
    // little-endian seq at 8
    CHECK(buf[8] == 4 && buf[9] == 3 && buf[10] == 2 && buf[11] == 1);
    // short / long / wrong tag / bad version / bad counts
    CHECK(!DecodeCensus(buf, n - 1, d));
    CHECK(!DecodeCensus(buf, 7, d));
    std::uint8_t bad[kMaxSize];
    std::memcpy(bad, buf, n);
    bad[3] = '2';
    CHECK(TypeOf(bad, n) == 0 && !DecodeCensus(bad, n, d));
    std::memcpy(bad, buf, n);
    bad[4] = 2;
    CHECK(!DecodeCensus(bad, n, d));
    std::memcpy(bad, buf, n);
    bad[7] = 25;
    CHECK(!DecodeCensus(bad, n, d));
    std::memcpy(bad, buf, n);
    bad[6] = 0x80;  // unknown census flag
    CHECK(!DecodeCensus(bad, n, d));
    std::memcpy(bad, buf, n);
    bad[kHeaderSize + 8] = 40;  // a model beyond the drawable ones
    CHECK(!DecodeCensus(bad, n, d));
    // NaN position refused both ways
    Census e = c;
    e.n = 1;
    e.p[0].pos[1] = std::nanf("");
    CHECK(EncodeCensus(e, buf, sizeof(buf)) == 0);
    e = c;
    e.n = 25;
    CHECK(EncodeCensus(e, buf, sizeof(buf)) == 0);
    CHECK(EncodeCensus(c, buf, 100) == 0);
    // an empty census is valid (the sender's world has nothing near: the receiver drops its props)
    Census z;
    z.flags = kComplete;
    z.radius = 120;
    CHECK(EncodeCensus(z, buf, sizeof(buf)) == kHeaderSize && DecodeCensus(buf, kHeaderSize, d) && d.n == 0);

    Request r;
    r.kind = ReqKind::pickup, r.id = 0xDEADBEEFu, r.sid = 9, r.host_idx = 4321, r.code = 0x0A0B0C0Du, r.pos[0] = 1, r.pos[1] = -2, r.pos[2] = 3;
    std::uint8_t rb[kRequestSize];
    CHECK(EncodeRequest(r, rb, sizeof(rb)) == kRequestSize && TypeOf(rb, kRequestSize) == 2);
    Request r2;
    CHECK(DecodeRequest(rb, kRequestSize, r2) && r2.id == r.id && r2.sid == 9 && r2.host_idx == 4321 && r2.code == r.code && r2.pos[1] == -2 && r2.kind == ReqKind::pickup);
    CHECK(!DecodeRequest(rb, kRequestSize - 1, r2));
    rb[6] = 3;
    CHECK(!DecodeRequest(rb, kRequestSize, r2));
    Request r0 = r;
    r0.id = 0;
    CHECK(EncodeRequest(r0, rb, sizeof(rb)) == 0);

    Answer a;
    a.verdict = Verdict::not_possible, a.owner = Owner::none, a.req = 77, a.sid = 3, a.code = 0x55;
    std::uint8_t ab[kAnswerSize];
    CHECK(EncodeAnswer(a, ab, sizeof(ab)) == kAnswerSize && TypeOf(ab, kAnswerSize) == 3);
    Answer a2;
    CHECK(DecodeAnswer(ab, kAnswerSize, a2) && a2.verdict == Verdict::not_possible && a2.req == 77 && a2.sid == 3 && a2.code == 0x55);
    ab[6] = 9;
    CHECK(!DecodeAnswer(ab, kAnswerSize, a2));
    ab[6] = 1, ab[7] = 3;
    CHECK(!DecodeAnswer(ab, kAnswerSize, a2));
    CHECK(TypeOf(ab, kAnswerSize) == 3 && !DecodeCensus(ab, kAnswerSize, d) && !DecodeRequest(ab, kAnswerSize, r2));
}

void TestPick() {
    Memo memo;
    Seen s[30];
    for (unsigned i = 0; i < 30; ++i) {
        s[i].idx = static_cast<std::uint16_t>(i), s[i].code = 100 + i, s[i].ground = true, s[i].dist = 200.0 - i * 5;  // 200 .. 55
    }
    unsigned pick[kMaxPieces];
    std::uint8_t fl[kMaxPieces];
    double rad = 0;
    bool complete = false;
    // within 120 m: dist <= 120 -> i >= 16: 14 pieces
    unsigned k = PickCensus(s, 30, memo, pick, fl, &rad, &complete);
    CHECK(k == 14 && complete && rad == kCensusRadiusM);
    CHECK(pick[0] == 29 && fl[0] == 0);  // nearest first
    // 30 near pieces: only 24, the census covers the farthest's distance
    for (unsigned i = 0; i < 30; ++i) s[i].dist = 10.0 + i;
    memo.Clear();
    k = PickCensus(s, 30, memo, pick, fl, &rad, &complete);
    CHECK(k == kMaxPieces && !complete && rad == 33.0);
    // a ground piece then on Sam: kHeld (and replaces the farthest ground piece)
    s[2].ground = false, s[2].on_sam = true;
    k = PickCensus(s, 30, memo, pick, fl, &rad, &complete);
    CHECK(k == kMaxPieces && pick[k - 1] == 2 && fl[k - 1] == kHeld && !complete);
    // put down again: kFromSam
    s[2].ground = true, s[2].on_sam = false;
    k = PickCensus(s, 30, memo, pick, fl, &rad, &complete);
    bool from_sam = false;
    for (unsigned j = 0; j < k; ++j)
        if (pick[j] == 2) from_sam = fl[j] == kFromSam;
    CHECK(from_sam);
    // a piece on Sam that never lay on the ground: not in the census
    Memo m2;
    Seen t[1];
    t[0].idx = 7, t[0].code = 9, t[0].on_sam = true, t[0].dist = 0.3;
    CHECK(PickCensus(t, 1, m2, pick, fl, &rad, &complete) == 0 && complete);
    // slot reused by another NameCode: another piece (no kFromSam)
    t[0].on_sam = false, t[0].ground = true, t[0].code = 10;
    CHECK(PickCensus(t, 1, m2, pick, fl, &rad, &complete) == 1 && fl[0] == 0);
}

// v1.5.3: the host with more than kMaxHeld picked-up pieces (one read and one sent census per call, as CensusTick).
unsigned HeldRound(HeldOrder& o, Memo& memo, const Seen* s, unsigned n, std::uint16_t* out, bool sent = true) {
    Seen t[16];
    unsigned ord[16];
    o.Learn(s, n, memo);
    for (unsigned i = 0; i < n; ++i) ord[i] = i;
    std::stable_sort(ord, ord + n, [&](unsigned a, unsigned b) { return o.Before(s[a], s[b]); });
    for (unsigned i = 0; i < n; ++i) t[i] = s[ord[i]];
    unsigned pick[kMaxPieces];
    std::uint8_t fl[kMaxPieces];
    const unsigned k = PickCensus(t, n, memo, pick, fl, nullptr, nullptr);
    Census c;
    c.n = static_cast<std::uint8_t>(k);
    unsigned held = 0;
    for (unsigned i = 0; i < k; ++i) {
        c.p[i].idx = t[pick[i]].idx, c.p[i].code = t[pick[i]].code, c.p[i].flags = fl[i];
        if (fl[i] & kHeld) out[held++] = t[pick[i]].idx;
    }
    if (sent) o.Sent(c);
    return held;
}
void TestHeldOrder() {
    auto has = [](const std::uint16_t* p, unsigned n, std::uint16_t v) { return std::find(p, p + n, v) != p + n; };
    HeldOrder o;
    Memo memo;
    Seen s[10];
    for (unsigned i = 0; i < 10; ++i) s[i].idx = static_cast<std::uint16_t>(36 + i), s[i].code = 100 + i, s[i].ground = true, s[i].dist = 5.0 + i;
    std::uint16_t h[kMaxHeld] = {};
    CHECK(HeldRound(o, memo, s, 10, h) == 0);
    auto take = [&](unsigned i) { s[i].ground = false, s[i].on_sam = true, s[i].dist = 0.3; };
    for (unsigned i = 0; i < 4; ++i) take(i);
    for (unsigned r = 0; r < kHeldTold; ++r) CHECK(HeldRound(o, memo, s, 10, h) == 4);
    // the report: four on his back, a fifth picked up: told at once, and kept as the newest
    take(8);
    for (unsigned r = 0; r < 10; ++r) CHECK(HeldRound(o, memo, s, 10, h) == kMaxHeld && has(h, kMaxHeld, 44));
    // a census the link refused tells nobody
    take(9);
    CHECK(HeldRound(o, memo, s, 10, h, false) == kMaxHeld && has(h, kMaxHeld, 45) && o.At(45, 109)->told == 0);
    // all others at once: every one is told
    for (unsigned i = 4; i < 8; ++i) take(i);
    for (unsigned r = 0; r < 4 * kHeldTold; ++r) HeldRound(o, memo, s, 10, h);
    for (unsigned i = 0; i < 10; ++i) CHECK(o.At(s[i].idx, s[i].code) && o.At(s[i].idx, s[i].code)->told >= kHeldTold);
    // her world loaded again: all told anew
    o.Retell();
    for (unsigned r = 0; r < 4 * kHeldTold; ++r) HeldRound(o, memo, s, 10, h);
    for (unsigned i = 0; i < 10; ++i) CHECK(o.At(s[i].idx, s[i].code)->told >= kHeldTold);
    // put down: forgotten; picked up again: a new pick-up
    s[0].on_sam = false, s[0].ground = true;
    HeldRound(o, memo, s, 10, h);
    CHECK(!o.At(36, 100));
    take(0);
    CHECK(HeldRound(o, memo, s, 10, h) == kMaxHeld && has(h, kMaxHeld, 36));
}

void TestSendDue() {
    Census a, b;
    a.n = b.n = 1;
    a.p[0] = b.p[0] = P(1, 2, 0, 0, 0);
    CHECK(!CensusMoved(a, b));
    b.p[0].pos[0] = 0.1f;
    CHECK(!CensusMoved(a, b));
    b.p[0].pos[0] = 0.3f;
    CHECK(CensusMoved(a, b));
    b = a;
    b.p[0].flags = kHeld;
    CHECK(CensusMoved(a, b));
    b = a;
    b.n = 0;
    CHECK(CensusMoved(a, b));
    CHECK(!SendDue(true, 1000, 1500) && SendDue(true, 1000, 2000) && !SendDue(false, 1000, 5000) && SendDue(false, 1000, 6000));
}

void TestProps() {
    Piece p = P(1, 50, 10, 0, 0);
    Piece local[2] = {P(9, 50, 11, 0, 0), P(3, 51, 10, 0, 0)};
    CHECK(LocalTwin(p, local, 2));
    local[0].pos[0] = 12;
    CHECK(!LocalTwin(p, local, 2));
    local[0].pos[0] = 10.5f, local[0].flags = kHeld;  // a held one is not lying there
    CHECK(!LocalTwin(p, local, 2));
    CHECK(PropFor(p, 10, false) == PropWhy::draw);
    CHECK(PropFor(p, 10, true) == PropWhy::twin);
    CHECK(PropFor(p, 151, false) == PropWhy::too_far);
    Piece h = p;
    h.flags = kHeld;
    CHECK(PropFor(h, 1, false) == PropWhy::held);
    Piece nm = p;
    nm.model = kModelNone;
    CHECK(PropFor(nm, 1, false) == PropWhy::no_model);
    char buf[128];
    RefusalNotice("Taylor", Verdict::not_possible, buf, sizeof(buf));
    CHECK(std::strcmp(buf, "Taylor's cargo cannot be handed over yet") == 0);
    RefusalNotice(nullptr, Verdict::taken_host, buf, sizeof(buf));
    CHECK(std::strcmp(buf, "The host is carrying that cargo") == 0);
    RefusalNotice("X", Verdict::granted, buf, sizeof(buf));
    CHECK(buf[0] == 0);
}

// r22: +0x21: 9 is a piece his game gave up (deleted a moment later): not in his world any more.
void TestLiveState() {
    CHECK(!LiveState(0) && !LiveState(9) && !LiveState(10));
    for (int s = 1; s <= 8; ++s) CHECK(LiveState(static_cast<std::uint8_t>(s)));
    CHECK(LiveState(11) && LiveState(255));
    WhereIn w;
    w.read = w.has_entity = true, w.valid_state = LiveState(9);
    CHECK(WhereOf(w) == Where::unknown);
}
// r22: her copy rolled 5 m away from his, and his cargo menu empties his census: her slot still names the piece's session id, and his
// piece gets that entry back after the menu (else a second entry: no twin by place).
void TestRolledUnderMenu() {
    static Table t;
    t = Table{};
    Piece h = P(500, 0xAAAA, 5, 0, 0), g = P(77, 0xAAAA, 5, 0, 0);
    t.Merge(kHostW, &h, 1, 1, kSam, 120, nullptr);
    t.Merge(kGuestW, &g, 1, 9, kSam, 120, nullptr);
    g.pos[0] = 10;
    t.Merge(kGuestW, &g, 1, 9, kSam, 120, nullptr);
    t.Merge(kHostW, nullptr, 0, 1, kSam, 120, nullptr);  // the menu
    t.Merge(kGuestW, &g, 1, 9, kSam, 120, nullptr);
    CHECK(t.Count() == 1 && t.Find(1)->idx[kHostW] == -1 && t.SidOfHers(77, 0xAAAA) == 1);
    CHECK(!t.ByHerLast(77, 0xAAAA) && !t.SidOfHers(78, 0xAAAA) && !t.SidOfHers(77, 0xBBBB));
    {  // the menu closes, nobody picked anything up
        static Table a, b;
        a = b = t;
        a.Merge(kHostW, &h, 1, 1, kSam, 120, nullptr);
        CHECK(a.Count() == 2);  // the fault without the rebind
        CHECK(b.Rebind(500, 0xAAAA, 1));
        b.Merge(kHostW, &h, 1, 1, kSam, 120, nullptr);
        CHECK(b.Count() == 1 && b.Find(1)->idx[kHostW] == 500 && b.Find(1)->idx[kGuestW] == 77);
    }
    t.Merge(kGuestW, nullptr, 0, 9, kSam, 120, nullptr);  // she picks it up under it: the entry goes, its session id is still known
    CHECK(t.Count() == 0 && t.SidOfHers(77, 0xAAAA) == 1);
    static Table u;
    u = t;
    for (unsigned i = 0; i < kHerLastN; ++i) t.Merge(kGuestW, nullptr, 0, 9, kSam, 120, nullptr);
    CHECK(!t.SidOfHers(77, 0xAAAA));  // too long ago
    u.Merge(kGuestW, nullptr, 0, 10, kSam, 120, nullptr);  // her world was loaded again
    CHECK(!u.SidOfHers(77, 0xAAAA));
}
// r22: a hold's TAKE her game refused waits for her DROP; any other answer or TAKE ends the give as before.
void TestTakeWaits() {
    Give g;
    g.used = true, g.st = GiveSt::taken, g.take_id = kHoldTakeId | 7;
    CHECK(TakeWaitsForDrop(g, true) && !TakeWaitsForDrop(g, false));
    g.take_id = 0x40000007u;
    CHECK(!TakeWaitsForDrop(g, true));
    g.take_id = kHoldTakeId | 7, g.made = true;
    CHECK(!TakeWaitsForDrop(g, true));
    static_assert(kTakeRefusedKeepMs > 3000 + 2 * 2000);  // her put-down settles (3 s) and one lost send (2 s)
}
// r22: her slot is remembered for a few of her censuses after one dropped it; a held piece's entry survives his menu's empty census.
void TestHerLastRebind() {
    static Table t;
    t = Table{};
    Piece h = P(500, 0xAAAA, 5, 0, 0), g = P(77, 0xAAAA, 5.2f, 0, 0);
    t.Merge(kHostW, &h, 1, 1, kSam, 120, nullptr);
    t.Merge(kGuestW, &g, 1, 9, kSam, 120, nullptr);
    CHECK(t.Count() == 1 && t.Find(1)->idx[kGuestW] == 77 && !t.ByHerLast(77, 0xAAAA));
    t.Merge(kGuestW, nullptr, 0, 9, kSam, 120, nullptr);  // she picked it up: her census has it no more, her PICK comes next
    CHECK(t.ByHerLast(77, 0xAAAA) == t.Find(1) && !t.ByHerLast(78, 0xAAAA) && !t.ByHerLast(77, 0xBBBB));
    for (unsigned i = 1; i < kHerLastN; ++i) {
        t.Merge(kGuestW, nullptr, 0, 9, kSam, 120, nullptr);
        CHECK(t.ByHerLast(77, 0xAAAA));
    }
    t.Merge(kGuestW, nullptr, 0, 9, kSam, 120, nullptr);
    CHECK(!t.ByHerLast(77, 0xAAAA));  // too long ago
    t.Merge(kGuestW, &g, 1, 9, kSam, 120, nullptr);
    t.Merge(kGuestW, nullptr, 0, 9, kSam, 120, nullptr);
    t.Merge(kGuestW, nullptr, 0, 10, kSam, 120, nullptr);  // her world was loaded again: her slots start over
    CHECK(!t.ByHerLast(77, 0xAAAA));
    // his menu's empty census takes his slot; the held piece gets its entry back before the next one
    t = Table{};
    t.Merge(kHostW, &h, 1, 1, kSam, 120, nullptr);
    t.Merge(kGuestW, &g, 1, 9, kSam, 120, nullptr);
    t.Merge(kHostW, nullptr, 0, 1, kSam, 120, nullptr);
    CHECK(t.Find(1) && t.Find(1)->idx[kHostW] == -1);
    CHECK(!t.Rebind(500, 0xBBBB, 1) && !t.Rebind(500, 0xAAAA, 2) && t.Rebind(500, 0xAAAA, 1));
    CHECK(!t.Rebind(501, 0xAAAA, 1));  // bound already
    h.pos[0] = 9;
    t.Merge(kHostW, &h, 1, 1, kSam, 120, nullptr);
    CHECK(t.Count() == 1 && t.Find(1)->idx[kHostW] == 500);
}
void TestMerge() {
    static Table t;
    t = Table{};
    Events ev;
    // the host drops a piece; the guest's world has nothing
    Piece h1 = P(500, 0xAAAA, 5, 0, 0);
    t.Merge(kHostW, &h1, 1, 1, kSam, 120, &ev);
    CHECK(t.Count() == 1 && ev.n == 1 && ev.e[0].kind == Event::added && ev.e[0].sid == 1);
    Entry* x = t.Find(1);
    CHECK(x && x->idx[kHostW] == 500 && x->idx[kGuestW] == -1 && x->home == kHostW && x->owner == Owner::none);
    // the guest drops one of hers
    ev.n = 0;
    Piece g1 = P(77, 0xBBBB, 20, 0, 0);
    t.Merge(kGuestW, &g1, 1, 9, kSam, 120, &ev);
    CHECK(t.Count() == 2 && t.Find(2) && t.Find(2)->home == kGuestW && t.Find(2)->idx[kGuestW] == 77);
    // the same host piece seen again: no new entry
    t.Merge(kHostW, &h1, 1, 1, kSam, 120, &ev);
    CHECK(t.Count() == 2);
    // a twin: the same NameCode lies within 1.5 m in her world (a piece both saves have): one entry, both slots
    ev.n = 0;
    Piece g2[2] = {g1, P(1234, 0xAAAA, 5.8f, 0.5f, 0)};
    t.Merge(kGuestW, g2, 2, 9, kSam, 120, &ev);
    CHECK(t.Count() == 2 && x->idx[kGuestW] == 1234 && ev.n == 1 && ev.e[0].kind == Event::twin);
    CHECK(x->pos[0] == 5);  // the host's place wins
    // too far for a twin: another entry
    Piece g3[3] = {g1, g2[1], P(1300, 0xAAAA, 9, 0, 0)};
    t.Merge(kGuestW, g3, 3, 9, kSam, 120, &ev);
    CHECK(t.Count() == 3);
    // gone from her world (inside the radius): the third goes, the twin keeps its host slot
    t.Merge(kGuestW, g2, 2, 9, kSam, 120, &ev);
    CHECK(t.Count() == 2);
    t.Merge(kGuestW, &g1, 1, 9, kSam, 120, &ev);
    CHECK(t.Count() == 2 && x->idx[kGuestW] == -1 && x->idx[kHostW] == 500);
    // beyond the covered radius: kept
    Piece far = P(600, 0xCCCC, 118, 0, 0);
    Piece two[2] = {h1, far};
    t.Merge(kHostW, two, 2, 1, kSam, 120, &ev);
    CHECK(t.Count() == 3);
    t.Merge(kHostW, &h1, 1, 1, kSam, 120, &ev);  // 118 m > 115: not known to be gone
    CHECK(t.Count() == 3);
    t.Merge(kHostW, &h1, 1, 1, kSam, 50, &ev);  // an incomplete census to 50 m: still kept
    CHECK(t.Count() == 3);
    const float near_far[3] = {100, 0, 0};
    t.Merge(kHostW, &h1, 1, 1, near_far, 120, &ev);  // his Sam moved next to it: gone
    CHECK(t.Count() == 2);
    // a world serial change resets that world's slots
    ev.n = 0;
    t.Merge(kGuestW, nullptr, 0, 10, kSam, 120, &ev);
    CHECK(t.Count() == 1 && !t.Find(2) && ev.n >= 1 && ev.e[0].kind == Event::world_reset);
}

void TestRace() {
    static Table t;
    // host first: his pick-up, then her request: taken_host
    t = Table{};
    Events ev;
    Piece h = P(500, 0xAAAA, 5, 0, 0);
    t.Merge(kHostW, &h, 1, 1, kSam, 120, &ev);
    Piece hh = h;
    hh.flags = kHeld;
    hh.pos[0] = 0.2f;
    t.Merge(kHostW, &hh, 1, 1, kSam, 120, &ev);
    Entry* x = t.Find(1);
    CHECK(x && x->owner == Owner::host && x->held[kHostW] && x->pos[0] == 5);
    Request r;
    r.id = 1, r.sid = 1, r.code = 0xAAAA, r.pos[0] = 5;
    Answer a = t.Claim(r, -1, true, &ev);
    CHECK(a.verdict == Verdict::taken_host && a.owner == Owner::host);
    // he puts it down: nobody owns it
    t.Merge(kHostW, &h, 1, 1, kSam, 120, &ev);
    CHECK(x->owner == Owner::none && !x->held[kHostW]);

    // default (no grant possible): refused, nothing changes; a resend gets the same answer
    r.id = 2;
    a = t.Claim(r, 0, false, &ev);
    CHECK(a.verdict == Verdict::not_possible && x->owner == Owner::none);
    a = t.Claim(r, 0, true, &ev);
    CHECK(a.verdict == Verdict::not_possible && x->owner == Owner::none);

    // her request first (the test grant), then his pick-up in the same instant: the live read says he holds it -> his
    r.id = 3;
    a = t.Claim(r, 1, true, &ev);
    CHECK(a.verdict == Verdict::taken_host && x->owner == Owner::host);
    t.Merge(kHostW, &h, 1, 1, kSam, 120, &ev);  // down again
    CHECK(x->owner == Owner::none);

    // her request granted; a second request (another id) is refused; a resend of the first gets the same grant
    r.id = 4;
    a = t.Claim(r, 0, true, &ev);
    CHECK(a.verdict == Verdict::granted && a.owner == Owner::guest && x->owner == Owner::guest && x->owner_req == 4);
    r.id = 5;
    a = t.Claim(r, 0, true, &ev);
    CHECK(a.verdict == Verdict::taken_guest);
    r.id = 4;
    a = t.Claim(r, 0, true, &ev);
    CHECK(a.verdict == Verdict::granted);
    unsigned ho = 9, go = 9, gr = 9;
    t.Owners(&ho, &go, &gr);
    CHECK(ho == 0 && go == 1 && gr == 0);
    // then his pick-up (a conflict): exactly one owner, his; her grant revoked
    ev.n = 0;
    t.Merge(kHostW, &hh, 1, 1, kSam, 120, &ev);
    CHECK(x->owner == Owner::host);
    bool revoked = false;
    for (unsigned i = 0; i < ev.n; ++i) revoked = revoked || ev.e[i].kind == Event::revoke;
    CHECK(revoked);
    t.Owners(&ho, &go, &gr);
    CHECK(ho == 1 && go == 0);

    // by NameCode and place when the sid is stale
    t.Merge(kHostW, &h, 1, 1, kSam, 120, &ev);
    Request q;
    q.id = 6, q.sid = 999, q.code = 0xAAAA, q.pos[0] = 5.5f;
    a = t.Claim(q, 0, false, &ev);
    CHECK(a.verdict == Verdict::not_possible && a.sid == 1);
    q.id = 7, q.code = 0xFFFF;
    a = t.Claim(q, 0, true, &ev);
    CHECK(a.verdict == Verdict::unknown && a.owner == Owner::none);

    // her own piece (only in her world): not_host; a host piece gone from his world: gone
    Piece g = P(77, 0xBBBB, 20, 0, 0);
    t.Merge(kGuestW, &g, 1, 9, kSam, 120, &ev);
    Entry* y = t.BySlot(kGuestW, 77, 0xBBBB);
    CHECK(y);
    q.id = 8, q.sid = y->sid, q.code = 0xBBBB;
    CHECK(t.Claim(q, -1, true, &ev).verdict == Verdict::not_host);

    // link loss: her grants revoked, her slots gone
    t = Table{};
    t.Merge(kHostW, &h, 1, 1, kSam, 120, &ev);
    t.Merge(kGuestW, &g, 1, 9, kSam, 120, &ev);
    r.id = 10, r.sid = 1;
    CHECK(t.Claim(r, 0, true, &ev).verdict == Verdict::granted);
    ev.n = 0;
    t.LinkLost(&ev);
    CHECK(t.Count() == 1 && t.Find(1)->owner == Owner::none && t.Find(1)->idx[kGuestW] == -1);
    revoked = false;
    for (unsigned i = 0; i < ev.n; ++i) revoked = revoked || ev.e[i].kind == Event::revoke;
    CHECK(revoked);

    // answers memory wraps: request ids beyond the kept ones get a fresh answer (never a second grant: one owner field)
    for (std::uint32_t id = 100; id < 100 + kAnswersKept + 2; ++id) {
        Request z;
        z.id = id, z.sid = 1, z.code = 0xAAAA;
        t.Claim(z, 0, true, &ev);
    }
    t.Owners(&ho, &go, &gr);
    CHECK(go == 1 && ho == 0);

    // a full table counts what it could not add
    t = Table{};
    Piece many[kMaxPieces];
    for (unsigned round = 0; round < 5; ++round) {
        for (unsigned i = 0; i < kMaxPieces; ++i) many[i] = P(static_cast<std::uint16_t>(round * 100 + i), 1000 + round * 100 + i, static_cast<float>(i), static_cast<float>(round * 3), 0);
        t.Merge(kHostW, many, kMaxPieces, 1, kSam, 0, &ev);  // radius 0: nothing earlier is known gone
    }
    CHECK(t.Count() == kTableMax && t.full == 5 * kMaxPieces - kTableMax);
}

void TestHeldNotTracked() {
    static Table t;
    t = Table{};
    Events ev;
    Piece hh = P(5, 1, 0, 0, 0, kHeld);
    t.Merge(kHostW, &hh, 1, 1, kSam, 120, &ev);
    CHECK(t.Count() == 0);
    // her copy picked up in her world (a twin of a host piece): an event, nobody owns it in the table
    Piece h = P(500, 0xAAAA, 5, 0, 0);
    t.Merge(kHostW, &h, 1, 1, kSam, 120, &ev);
    Piece g = P(9, 0xAAAA, 5.2f, 0, 0);
    t.Merge(kGuestW, &g, 1, 4, kSam, 120, &ev);
    ev.n = 0;
    g.flags = kHeld;
    t.Merge(kGuestW, &g, 1, 4, kSam, 120, &ev);
    CHECK(ev.n == 1 && ev.e[0].kind == Event::her_copy_taken && t.Find(1)->owner == Owner::none && t.Find(1)->held[kGuestW]);
}

// Round 43 (G69): her proxy of a piece granted to her names its session id; the table binds it, no claim of hers; his piece's
// prop is not drawn for her while she carries its proxy.
void TestProxyBinding() {
    static Table t;
    t = Table{};
    Events ev;
    Piece h = P(500, 0xAAAA, 5, 0, 0);
    t.Merge(kHostW, &h, 1, 1, kSam, 120, &ev);
    Request r;
    r.id = 3, r.sid = 1, r.code = 0xAAAA, r.pos[0] = 5;
    CHECK(t.Claim(r, 0, true, &ev).verdict == Verdict::granted && t.Find(1)->owner == Owner::guest);
    // her proxy, dropped far from his piece in her world: bound to his entry by sid (no new entry, no twin by place)
    ev.n = 0;
    Piece g = P(4000, 0xAAAA, 60, 0, 0);
    g.sid = 1;
    t.Merge(kGuestW, &g, 1, 4, kSam, 120, &ev);
    CHECK(t.Count() == 1 && t.Find(1)->idx[kGuestW] == 4000 && ev.n == 0);
    CHECK(t.Find(1)->pos[0] == 5);  // his place stays
    // she picks it up again: no her-copy claim (it is hers by the grant)
    g.flags = kHeld;
    t.Merge(kGuestW, &g, 1, 4, kSam, 120, &ev);
    CHECK(ev.n == 0 && t.Find(1)->held[kGuestW] && t.Find(1)->owner == Owner::guest);
    // a sid that is not granted to her: not bound (a new entry from her world)
    t.Find(1)->owner = Owner::none;  // the grant ended (wcargo::ReleaseGrant)
    Piece g2 = P(4100, 0xAAAA, 80, 0, 0);
    g2.sid = 1;
    ev.n = 0;
    t.Merge(kGuestW, &g2, 1, 4, kSam, 120, &ev);
    CHECK(t.Count() == 2 && ev.n >= 1 && ev.e[0].kind == Event::added);
    // a sid with another NameCode: not bound
    static Table u;
    u = Table{};
    u.Merge(kHostW, &h, 1, 1, kSam, 120, &ev);
    u.Claim(r, 0, true, &ev);
    Piece g3 = P(4200, 0xBBBB, 60, 0, 0);
    g3.sid = 1;
    u.Merge(kGuestW, &g3, 1, 4, kSam, 120, &ev);
    CHECK(u.Count() == 2 && u.Find(1)->idx[kGuestW] == -1);
    // the props: granted to her and she carries its proxy: not drawn for her; granted but no proxy here (the table-only test): drawn
    Piece p = P(1, 0xAAAA, 10, 0, 0, kOwnGuest);
    CHECK(PropFor(p, 10, false, true) == PropWhy::carried);
    CHECK(PropFor(p, 10, false, false) == PropWhy::draw);
    p.flags = 0;
    CHECK(PropFor(p, 10, false, true) == PropWhy::draw);
    CHECK(std::strstr(PropWhyText(PropWhy::carried), "proxy") != nullptr);
    CHECK(std::strstr(VerdictText(Verdict::not_possible), "refused: a grant is not possible") == VerdictText(Verdict::not_possible));
}
}  // namespace

// Round 43 (G71): a piece in a shared vehicle's carrier in the host's world.
void TestVehicle() {
    static Table t;
    t = Table{};
    Events ev;
    const float at[3] = {3, 0, 0};
    Entry* x = t.PlaceVehicle(700, 0xDDDD, at, 4, 1, 0x55, &ev);
    CHECK(x && x->sid == 1 && x->vehicle == 0x55 && x->idx[kHostW] == 700 && ev.n == 1 && ev.e[0].kind == Event::added);
    CHECK(!t.PlaceVehicle(-1, 0xDDDD, at, 4, 1, 0x55, &ev) && !t.PlaceVehicle(701, 0xDDDD, at, 4, 1, 0, &ev));
    // placed again: the same entry
    CHECK(t.PlaceVehicle(700, 0xDDDD, at, 4, 1, 0x55, &ev) == x && t.Count() == 1);
    // a ground census without it, his Sam right there: not gone (the vehicle's census keeps it)
    t.Merge(kHostW, nullptr, 0, 1, kSam, 120, &ev);
    CHECK(t.Count() == 1 && x->idx[kHostW] == 700);
    // her request: granted (nobody owns it); the table holds exactly one owner
    Request r;
    r.id = 5, r.sid = 1, r.code = 0xDDDD;
    Answer a = t.Claim(r, 0, true, &ev);
    CHECK(a.verdict == Verdict::granted && x->owner == Owner::guest);
    // he unloads it onto his Sam: his ground census has it held: his claim, her grant revoked, out of the vehicle
    ev.n = 0;
    Piece held = P(700, 0xDDDD, 0, 0, 0, kHeld);
    t.Merge(kHostW, &held, 1, 1, kSam, 120, &ev);
    CHECK(x->owner == Owner::host && x->vehicle == 0);
    bool revoked = false;
    for (unsigned i = 0; i < ev.n; ++i) revoked = revoked || ev.e[i].kind == Event::revoke;
    CHECK(revoked);
    // into the vehicle again: nobody's
    t.PlaceVehicle(700, 0xDDDD, at, 4, 1, 0x55, &ev);
    CHECK(x->owner == Owner::none && x->vehicle == 0x55);
    // gone from the carrier (delivered, another carrier): the entry goes
    ev.n = 0;
    CHECK(t.LeftVehicle(700, 0xDDDD, &ev) && t.Count() == 0 && !t.Find(1));
    CHECK(!t.LeftVehicle(700, 0xDDDD, &ev));
    // a ground piece is never "left" a vehicle
    Piece g = P(800, 0xEEEE, 5, 0, 0);
    t.Merge(kHostW, &g, 1, 1, kSam, 120, &ev);
    CHECK(!t.LeftVehicle(800, 0xEEEE, &ev) && t.Count() == 1);
    // his world reloaded: the vehicle's piece leaves with his slots
    t.PlaceVehicle(900, 0xFFFF, at, 4, 1, 0x56, &ev);
    CHECK(t.Count() == 2);
    t.Merge(kHostW, nullptr, 0, 2, kSam, 120, &ev);
    CHECK(t.Count() == 0);
}

// Round 43 review fix (1): a rejoined guest's request ids never get the previous session's answers.
void TestAnswersPerSession() {
    Table t;
    Events ev;
    Piece a = P(500, 0xAAAA, 5, 0, 0), b = P(501, 0xBBBB, 8, 0, 0);
    Piece both[2] = {a, b};
    t.Merge(kHostW, both, 2, 1, kSam, 120, &ev);
    CHECK(t.Find(1) && t.Find(2));
    Request r;
    r.id = 1, r.sid = 2, r.code = 0xBBBB, r.pos[0] = 8;
    Answer x = t.Claim(r, 0, false, &ev, 7);  // session 7: piece B refused (no grant possible)
    CHECK(x.verdict == Verdict::not_possible && x.sid == 2);
    // a resend in the same session: the same answer
    CHECK(t.Claim(r, 0, true, &ev, 7).verdict == Verdict::not_possible);
    // her request #1 again in a NEW link session (a rejoin, ids start over) for piece A: answered for A, not B's old answer
    Request r2;
    r2.id = 1, r2.sid = 1, r2.code = 0xAAAA, r2.pos[0] = 5;
    x = t.Claim(r2, 0, true, &ev, 8);
    CHECK(x.verdict == Verdict::granted && x.sid == 1 && x.code == 0xAAAA && t.Find(1)->owner == Owner::guest);
    // the link goes: her grant revoked, the answers cleared (even an older host keyed on the id alone would not match)
    t.LinkLost(&ev);
    CHECK(t.Find(1)->owner == Owner::none && !t.Answered(1, 8) && !t.Answered(1, 7) && t.ans_next == 0);
    // her world reloaded (another serial): the answers go too
    Request r3;
    r3.id = 9, r3.sid = 2, r3.code = 0xBBBB, r3.pos[0] = 8;
    t.Claim(r3, 0, false, &ev, 8);
    CHECK(t.Answered(9, 8));
    Piece g = P(77, 0xCCCC, 30, 0, 0);
    t.Merge(kGuestW, &g, 1, 100, kSam, 120, &ev);
    CHECK(t.Answered(9, 8));  // her first census: nothing to reset
    t.Merge(kGuestW, &g, 1, 101, kSam, 120, &ev);
    CHECK(!t.Answered(9, 8));
    // the host's own world reloading keeps her answers
    t.Claim(r3, 0, false, &ev, 8);
    t.Merge(kHostW, both, 2, 2, kSam, 120, &ev);
    CHECK(t.Answered(9, 8));
    // ClearAnswers
    t.ClearAnswers();
    CHECK(!t.Answered(9, 8));
}

void TestRequestIds() {
    const std::uint32_t n1 = RequestNonce(12345), n2 = RequestNonce(12346), n3 = RequestNonce(0);
    CHECK(n1 && (n1 & 0xFFFFu) == 0 && n1 < 0x80000000u && n1 >= 0x10000u);
    CHECK(n2 && n2 < 0x80000000u && n1 != n2);
    CHECK(n3 >= 0x10000u && n3 < 0x80000000u);
    std::uint32_t c = 0;
    const std::uint32_t i1 = NextRequestId(n1, c), i2 = NextRequestId(n1, c);
    CHECK(i1 == (n1 | 1u) && i2 == (n1 | 2u) && i1 != 0);
    // a second process (another nonce) never repeats the first one's ids
    std::uint32_t c2 = 0;
    CHECK(NextRequestId(n2, c2) != i1);
    // the counter wraps to 1, never 0, never above 0x7FFFFFFF
    c = 0xFFFF;
    const std::uint32_t w = NextRequestId(0x7FFF0000u, c);
    CHECK(w == 0x7FFF0001u && c == 1);
    // many seeds: always in range
    bool ok = true;
    for (std::uint64_t s = 0; s < 2000; ++s) {
        const std::uint32_t n = RequestNonce(s * 7919);
        ok = ok && n >= 0x10000u && n <= 0x7FFF0000u && (n & 0xFFFFu) == 0;
    }
    CHECK(ok);
}

void TestDuplicateAnswers() {
    AnsweredIds a;
    CHECK(!a.Duplicate(5));  // first answer to #5: shown
    CHECK(a.Duplicate(5));   // the same answer again (a resend crossed it): ignored
    CHECK(!a.Duplicate(0) && !a.Duplicate(0));  // revokes always count
    CHECK(!a.Duplicate(6) && a.Has(5) && a.Has(6));
    a.Clear();
    CHECK(!a.Has(5) && !a.Duplicate(5));
    for (std::uint32_t i = 100; i < 100 + AnsweredIds::kKept; ++i) a.Duplicate(i);
    CHECK(!a.Has(5));  // the oldest went
}

// Round 43 review fix (3): where his piece is, from the live read (Sam's carrier wins over the census).
void TestWhere() {
    WhereIn in;
    CHECK(WhereOf(in) == Where::unknown);
    in.read = true, in.valid_state = true, in.has_entity = true;
    CHECK(WhereOf(in) == Where::ground && HeldNowOf(Where::ground) == 0);
    // in his shared vehicle's carrier
    WhereIn v = in;
    v.has_entity = false, v.held = 1, v.has_holder = true, v.holder_read = true, v.carrier_type = 3, v.carrier_shared = true;
    CHECK(WhereOf(v) == Where::shared_vehicle && HeldNowOf(WhereOf(v)) == 0);
    // round 50 (r14): the vehicle's PassengerSeat slot (69) is his own pack while he drives: on his Sam, never granted
    WhereIn seat = v;
    seat.seat_pack = true;
    CHECK(WhereOf(seat) == Where::on_sam && HeldNowOf(WhereOf(seat)) == 1);
    seat.carrier_shared = false;  // the seat flag alone (not a shared carrier) changes nothing
    CHECK(WhereOf(seat) == Where::other);
    // he unloaded it onto his Sam a moment ago: its holder is on Sam's carrier: his, whatever said "shared"
    WhereIn s = v;
    s.carrier_type = kCarrierSam;
    CHECK(WhereOf(s) == Where::on_sam && HeldNowOf(WhereOf(s)) == 1);
    s.carrier_shared = false;
    CHECK(WhereOf(s) == Where::on_sam);
    // another carrier (a post, an unshared vehicle): elsewhere, never granted
    WhereIn o = v;
    o.carrier_shared = false;
    CHECK(WhereOf(o) == Where::other && HeldNowOf(Where::other) == 0);
    // holder not readable: held -> his; not held -> unknown
    WhereIn u = v;
    u.holder_read = false;
    CHECK(WhereOf(u) == Where::on_sam);
    u.held = 0;
    CHECK(WhereOf(u) == Where::unknown && HeldNowOf(Where::unknown) == -1);
    // held without a holder: his
    WhereIn h = in;
    h.held = 1;
    CHECK(WhereOf(h) == Where::on_sam);
    // not read / a state that is not the game's
    WhereIn n = in;
    n.valid_state = false;
    CHECK(WhereOf(n) == Where::unknown);
    n = in, n.read = false;
    CHECK(WhereOf(n) == Where::unknown);
    // no entity, no holder: elsewhere
    n = in, n.has_entity = false;
    CHECK(WhereOf(n) == Where::other);
    CHECK(std::strcmp(WhereText(Where::shared_vehicle), "in his shared vehicle") == 0);
    // r20 (B1, cargo_hold_menu): loose with no entity: `away`; with the key off `other`; a delivered piece stays `other`
    n.away_on = true;
    CHECK(WhereOf(n) == Where::away && LiesThere(Where::away) && LiesThere(Where::ground));
    CHECK(!LiesThere(Where::other) && !LiesThere(Where::on_sam) && !LiesThere(Where::shared_vehicle) && !LiesThere(Where::unknown));
    CHECK(HeldNowOf(Where::away) == HeldNowOf(Where::other));  // the claim's answer is today's
    CHECK(WhereOut(Where::away) == Where::other && WhereOut(Where::ground) == Where::ground && WhereOut(Where::on_sam) == Where::on_sam);
    n.delivered = true;
    CHECK(WhereOf(n) == Where::other);
    n.delivered = false, n.held = 1;
    CHECK(WhereOf(n) == Where::on_sam);
    n.held = 0, n.has_entity = true;
    CHECK(WhereOf(n) == Where::ground);
    CHECK(std::strcmp(WhereText(Where::away), "?") != 0);
    {   // a far made piece before, during and after a menu: never read as lying, so no TAKE until he really has it
        Give far;
        far.used = true, far.st = GiveSt::lying, far.made = true;
        const HerSide sides[] = {HerSide::lying, HerSide::moved, HerSide::taken, HerSide::gone, HerSide::unknown};
        for (const HerSide hs : sides) CHECK(GiveHostStep(far, Where::away, hs) == GiveStep::none);
        far.seen_ground = true;  // it lay in view before the menu took its entity
        for (const HerSide hs : sides) CHECK(GiveHostStep(far, Where::away, hs) == GiveStep::none);
        CHECK(GiveHostStep(far, Where::other, HerSide::unknown) == GiveStep::take);
        CHECK(GiveHostStep(far, Where::on_sam, HerSide::unknown) == GiveStep::take);
        GiveIn gi;
        gi.peer_takes = true, gi.flags = kFromSam, gi.dist = 1, gi.bound = true, gi.his = Where::away;
        GiveWhy gw = GiveWhy::ok;
        CHECK(GiveDecide(gi, &gw) == GiveDo::none && gw == GiveWhy::his_unknown);  // an older guest's put-down: asked again
        gi.his = Where::other;
        CHECK(GiveDecide(gi, &gw) == GiveDo::none && gw == GiveWhy::his_held);
    }
    // r16 (B2, cargo_menu_ground): a piece in the cargo menu's ground carrier (+0x80 0xC, its slot's +0 0xC) lies on the ground:
    // never "elsewhere" (no TAKE, no his_first, no 'shown again'), with or without an entity
    WhereIn m = in;
    m.held = 0xC, m.has_holder = true, m.holder_read = true, m.carrier_type = 0xC;
    CHECK(WhereOf(m) == Where::other);  // cargo_menu_ground=0: today's read
    m.menu_ground = true;
    CHECK(WhereOf(m) == Where::ground && HeldNowOf(WhereOf(m)) == 0);
    m.has_entity = false;
    CHECK(WhereOf(m) == Where::ground);
    m.read = false;
    CHECK(WhereOf(m) == Where::unknown);  // not read: never ground
    // the give's step for his piece adopted by his open menu: no TAKE (H2), as for a loose piece
    Give g;
    g.used = true, g.st = GiveSt::lying, g.seen_ground = true, g.made = true;
    m.read = true;
    CHECK(GiveHostStep(g, WhereOf(m), HerSide::unknown) == GiveStep::none);
    m.menu_ground = false;
    CHECK(GiveHostStep(g, WhereOf(m), HerSide::unknown) == GiveStep::take);  // the v1.0.11 H2: her lying piece deleted
    // her follow copy adopted by her open menu reads not taken (G1: no release, no spurious PICK)
    Follow f;
    f.used = true, f.st = FollowSt::placed, f.her_idx = 7, f.code = 0x1234;
    HerView her;
    her.known = true, her.taken = false;
    Piece p;
    p.idx = 3, p.code = 0x1234;
    std::memcpy(f.target, p.pos, sizeof(f.target));
    CHECK(FollowStep(f, &p, her) == FollowDo::none);
    her.taken = true;
    CHECK(FollowStep(f, &p, her) == FollowDo::release);
}

// GitHub issue #31: her own copy follows the host's piece.
void TestFollow() {
    static Follows fs;
    fs = Follows{};
    // his census: piece #7 (code 90) on the ground at (100, 0, 0) and #8 first seen on his Sam (no origin)
    Piece his[2] = {P(7, 90, 100, 0, 0), P(8, 91, 5, 0, 0, kHeld)};
    his[0].sid = 4;
    CHECK(fs.Learn(his, 2, 1000) == 1);
    Follow* f = fs.Find(7, 90);
    CHECK(f && f->st == FollowSt::watch && f->her_idx < 0 && f->sid == 4 && f->origin[0] == 100);
    CHECK(!fs.Find(8, 91));
    CHECK(fs.Learn(his, 2, 2000) == 0 && f->seen_ms == 2000);  // seen again: nothing new
    HerView none;
    // untouched (the twin rule): nothing
    CHECK(FollowStep(*f, &his[0], none) == FollowDo::none);
    CHECK(FollowStep(*f, nullptr, none) == FollowDo::none);
    // he picks it up: search for her copy first
    Piece held = his[0];
    held.flags = kHeld, held.pos[0] = 101;
    CHECK(FollowStep(*f, &held, none) == FollowDo::search);
    FollowSearched(*f, 33);
    CHECK(f->her_idx == 33 && fs.Bound(33) && !fs.Bound(34));
    HerView her;
    her.known = true, her.pos[0] = 100.3f;
    CHECK(FollowStep(*f, &held, her) == FollowDo::park);
    FollowDone(*f, FollowDo::park, true, &held);
    CHECK(f->st == FollowSt::parked && fs.Parked(33, 90) && !fs.Parked(33, 91) && !fs.Parked(34, 90));
    CHECK(FollowStep(*f, &held, her) == FollowDo::none);   // still carried
    CHECK(FollowStep(*f, nullptr, her) == FollowDo::none);  // out of his census: stays hidden
    // he throws it down 40 m away: hers is put there
    Piece down = his[0];
    down.pos[0] = 140;
    CHECK(FollowStep(*f, &down, her) == FollowDo::place);
    CHECK(!FollowCovers(*f, down));
    FollowDone(*f, FollowDo::place, true, &down);
    CHECK(f->st == FollowSt::placed && f->target[0] == 140 && f->places == 1 && !fs.Parked(33, 90));
    CHECK(FollowCovers(*f, down));  // no prop of his there
    her.pos[0] = 140.1f;
    CHECK(FollowStep(*f, &down, her) == FollowDo::none);
    Piece rolled = down;
    rolled.pos[0] = 140.2f;  // within kFollowMoveM: not again
    CHECK(FollowStep(*f, &rolled, her) == FollowDo::none);
    rolled.pos[0] = 141;  // it rolled on in his world: again
    CHECK(FollowStep(*f, &rolled, her) == FollowDo::place);
    FollowDone(*f, FollowDo::place, true, &rolled);
    CHECK(f->places == 2 && FollowCovers(*f, rolled));
    Piece far = rolled;
    far.pos[0] = 150;
    CHECK(!FollowCovers(*f, far));
    // he picks it up again: hidden again (no search: her copy is known)
    held.pos[0] = 141;
    CHECK(FollowStep(*f, &held, her) == FollowDo::park);
    FollowDone(*f, FollowDo::park, true, &held);
    CHECK(f->st == FollowSt::parked);
    CHECK(!FollowCovers(*f, held));  // held pieces are never props anyway
    // he puts it down again; then she takes hers
    down.pos[0] = 160;
    CHECK(FollowStep(*f, &down, her) == FollowDo::place);
    FollowDone(*f, FollowDo::place, true, &down);
    her.taken = true;
    CHECK(FollowStep(*f, &down, her) == FollowDo::release);
    FollowDone(*f, FollowDo::release, true, &down);
    CHECK(f->st == FollowSt::hers && f->taken[0] == 160 && !fs.Bound(33));
    CHECK(FollowCovers(*f, down));  // his still lies where she took hers: no prop of it for her
    CHECK(FollowStep(*f, &down, her) == FollowDo::none);
    CHECK(FollowStep(*f, &held, her) == FollowDo::none);  // never followed again
    Piece moved = down;
    moved.pos[0] = 170;
    CHECK(!FollowCovers(*f, moved));  // he moved his: a prop again (she has hers)
    // a failed place: lost, his piece a prop as before
    Follow g;
    g.used = true, g.code = 5, g.her_idx = 2, g.st = FollowSt::parked;
    Piece gp = P(1, 5, 0, 0, 0);
    CHECK(FollowStep(g, &gp, her) == FollowDo::release);  // her.taken still set
    her.taken = false;
    CHECK(FollowStep(g, &gp, her) == FollowDo::place);
    FollowDone(g, FollowDo::place, false, &gp);
    CHECK(g.st == FollowSt::lost && FollowStep(g, &gp, her) == FollowDo::none);
    // no copy of hers at the origin: lost
    Follow h;
    h.used = true, h.code = 6;
    Piece hp = P(2, 6, 0, 0, 0, kHeld);
    CHECK(FollowStep(h, &hp, none) == FollowDo::search);
    FollowSearched(h, -1);
    CHECK(h.st == FollowSt::lost && FollowStep(h, &hp, none) == FollowDo::none);
    // her copy went from her world (a slot reused): gone
    Follow q;
    q.used = true, q.code = 7, q.her_idx = 9, q.st = FollowSt::placed;
    CHECK(FollowStep(q, &gp, none) == FollowDo::gone);
    FollowDone(q, FollowDo::gone, true, nullptr);
    CHECK(q.st == FollowSt::lost && q.her_idx == -1);
    // moved without being seen carried (out of his census meanwhile): a search, then placed
    Follow w;
    w.used = true, w.code = 8;
    Piece wp = P(3, 8, 50, 0, 0);
    CHECK(FollowStep(w, &wp, none) == FollowDo::search);  // origin (0,0,0), his piece at 50 m
    // her world loaded again: every follow starts again, his origins kept
    fs.HerWorldReset();
    CHECK(f->st == FollowSt::watch && f->her_idx == -1 && f->origin[0] == 100 && fs.Count(FollowSt::watch) == 1);
    // a full table drops the oldest entry with nothing of hers bound
    fs.Clear();
    Piece many[kFollowMax];
    for (unsigned i = 0; i < kFollowMax; ++i) many[i] = P(static_cast<std::uint16_t>(100 + i), 1000 + i, static_cast<float>(i), 0, 0);
    CHECK(fs.Learn(many, kFollowMax, 1) == kFollowMax);
    fs.f[0].st = FollowSt::parked, fs.f[0].her_idx = 4;  // the oldest has her copy hidden: kept
    fs.f[1].seen_ms = 0;                                  // the oldest without: dropped
    Piece more = P(500, 77, 9, 9, 9);
    CHECK(fs.Learn(&more, 1, 5) == 1 && fs.evicted == 1 && fs.Find(500, 77) && fs.Find(100, 1000) && !fs.Find(101, 1001));
    CHECK(std::strcmp(FollowText(FollowSt::placed), "her copy at his piece's place") == 0 && std::strcmp(FollowDoText(FollowDo::park), "park") == 0);
}

// Review fix (#31): the follow never takes over her own cargo. Both players dump the same material (one NameCode) at one spot.
void TestFollowNotHers() {
    static Follows fs;
    fs = Follows{};
    // his piece he carried in and dropped there: first seen on the ground with kFromSam: no origin, no follow at all
    Piece dropped = P(12, 300, 50, 0, 0, kFromSam);
    CHECK(fs.Learn(&dropped, 1, 1000) == 0 && !fs.Find(12, 300));
    Piece picked = P(12, 300, 50, 0, 0, kHeld);  // he picks it up again: nothing follows
    CHECK(fs.Learn(&picked, 1, 2000) == 0 && !fs.Find(12, 300));
    // a save piece of his (never on his Sam) at (0, 0, 0): a follow; her own piece of that NameCode dropped right on that spot
    Piece save = P(13, 300, 0, 0, 0);
    CHECK(fs.Learn(&save, 1, 3000) == 1);
    const float origin[3] = {0, 0, 0};
    HerCand c[3];
    c[0].idx = 40, c[0].code = 300, c[0].lying = true, c[0].hers = true;  // hers, 0.1 m off: never taken
    c[0].pos[0] = 0.1f;
    CHECK(PickHerCopy(c, 1, 300, origin, fs) == -1);
    c[1].idx = 41, c[1].code = 300, c[1].lying = true;  // the save's copy, 0.8 m off: taken
    c[1].pos[0] = 0.8f;
    CHECK(PickHerCopy(c, 2, 300, origin, fs) == 41);
    c[2] = c[1], c[2].idx = 42, c[2].pos[0] = 0.3f;  // a nearer save copy wins
    CHECK(PickHerCopy(c, 3, 300, origin, fs) == 42);
    c[2].code = 301;  // another NameCode never
    CHECK(PickHerCopy(c, 3, 300, origin, fs) == 41);
    c[1].lying = false;  // held, on a holder: never
    CHECK(PickHerCopy(c, 3, 300, origin, fs) == -1);
    c[1].lying = true, c[1].pos[0] = 2.0f;  // past kTwinM: never
    CHECK(PickHerCopy(c, 3, 300, origin, fs) == -1);
    c[1].pos[0] = 0.8f;
    Follow* f = fs.Find(13, 300);
    CHECK(f != nullptr);
    if (f) f->her_idx = 41, f->st = FollowSt::parked;  // already another follow's: never twice
    CHECK(PickHerCopy(c, 2, 300, origin, fs) == -1);
}

// The user's Local test report after v1.0.6 (cargo_spawn): his piece with no copy in her world is made in her world. Session 1's
// path: she took her copy (granted: her proxy), his pick-up revoked it (her proxy deleted), his drop elsewhere: a prop before.
void TestFollowSpawn() {
    static Follows fs;
    fs = Follows{};
    // spawn off: exactly as before (kFromSam: no follow; a lost follow stays lost; her taken copy gone: still hers)
    Piece carried_in = P(20, 400, 10, 0, 0, kFromSam);
    CHECK(fs.Learn(&carried_in, 1, 1000) == 0 && !fs.Find(20, 400));
    Follow off;
    off.used = true, off.code = 400, off.st = FollowSt::lost;
    CHECK(FollowStep(off, &carried_in, HerView{}) == FollowDo::none);
    off.st = FollowSt::hers, off.her_idx = 5;
    CHECK(FollowStep(off, &carried_in, HerView{}) == FollowDo::none);
    // spawn on: his piece carried in and dropped (from his back or inventory) gets a follow with no origin, lost from the start
    CHECK(fs.Learn(&carried_in, 1, 1000, true) == 1);
    Follow* f = fs.Find(20, 400);
    CHECK(f && f->no_origin && f->st == FollowSt::lost && f->her_idx < 0);
    CHECK(fs.Learn(&carried_in, 1, 1100, true) == 0);  // seen again: nothing new
    Piece held = carried_in;
    held.flags = kHeld;
    CHECK(fs.Learn(&held, 1, 1200, true) == 0);  // first seen on his Sam: still no follow
    HerView none;
    CHECK(FollowStep(*f, &carried_in, none, true) == FollowDo::spawn);
    CHECK(FollowStep(*f, &held, none, true) == FollowDo::none);  // carried by him: nothing to make
    CHECK(FollowStep(*f, nullptr, none, true) == FollowDo::none);
    // the spawn's own checks
    CHECK(SpawnWanted(*f, carried_in, 3.0, false));
    CHECK(!SpawnWanted(*f, carried_in, 3.0, true));                // a piece of hers of that NameCode lies there
    CHECK(!SpawnWanted(*f, carried_in, kSpawnM + 1, false));       // too far from her Sam
    CHECK(!SpawnWanted(*f, carried_in, -1, false));                // her Sam not read
    Piece granted = carried_in;
    granted.flags |= kOwnGuest;
    CHECK(!SpawnWanted(*f, granted, 3.0, false));  // granted to her: she carries its proxy
    // asked: making (no prop while it is made), then the new slot
    f->make_ms = 5000;
    FollowDone(*f, FollowDo::spawn, true, &carried_in);
    CHECK(f->st == FollowSt::making && f->target[0] == 10 && FollowCovers(*f, carried_in));
    CHECK(FollowStep(*f, &carried_in, none, true) == FollowDo::none);
    CHECK(!FollowMakeLate(*f, 5000 + kSpawnWaitMs - 1) && FollowMakeLate(*f, 5000 + kSpawnWaitMs + 1));
    FollowMade(*f, 61);
    CHECK(f->st == FollowSt::placed && f->her_idx == 61 && f->made && f->makes == 1 && fs.Bound(61) && FollowCovers(*f, carried_in));
    HerView her;
    her.known = true, her.pos[0] = 10;
    CHECK(FollowStep(*f, &carried_in, her, true) == FollowDo::none);
    // his piece rolls on: hers is moved (as a copy from the save)
    Piece rolled = carried_in;
    rolled.pos[0] = 11;
    CHECK(FollowStep(*f, &rolled, her, true) == FollowDo::place);
    FollowDone(*f, FollowDo::place, true, &rolled);
    CHECK(f->st == FollowSt::placed && f->made);
    // he picks it up: her made copy is deleted (never a hidden piece by her), lost again
    CHECK(FollowStep(*f, &held, her, true) == FollowDo::unmake);
    FollowDone(*f, FollowDo::unmake, true, &held);
    CHECK(f->st == FollowSt::lost && f->her_idx < 0 && !f->made && !fs.Bound(61));
    CHECK(FollowStep(*f, &held, none, true) == FollowDo::none);
    // he drops it again elsewhere: made again
    Piece again = carried_in;
    again.pos[0] = 30;
    CHECK(FollowStep(*f, &again, none, true) == FollowDo::spawn);
    FollowDone(*f, FollowDo::spawn, true, &again);
    FollowMade(*f, 62);
    CHECK(f->st == FollowSt::placed && f->target[0] == 30 && f->makes == 2);
    // she picks it up: hers (the table's her-copy request goes to the host; the hand-over makes it her proxy)
    her.taken = true;
    CHECK(FollowStep(*f, &again, her, true) == FollowDo::release);
    FollowDone(*f, FollowDo::release, true, &again);
    CHECK(f->st == FollowSt::hers && f->taken[0] == 30 && FollowCovers(*f, again));
    CHECK(FollowStep(*f, &again, her, true) == FollowDo::none);  // she still has it
    // his pick-up revokes her grant: her proxy (that piece) is deleted: gone -> lost; his next drop makes a new one
    HerView deleted;
    CHECK(FollowStep(*f, &held, deleted, true) == FollowDo::gone);
    FollowDone(*f, FollowDo::gone, true, &held);
    CHECK(f->st == FollowSt::lost && f->her_idx < 0 && !f->made);
    Piece third = carried_in;
    third.pos[0] = 50;
    CHECK(FollowStep(*f, &third, none, true) == FollowDo::spawn);
    // a made copy whose piece left his world (his complete census no longer has it there): deleted
    FollowDone(*f, FollowDo::spawn, true, &third);
    FollowMade(*f, 63);
    her.taken = false;
    CHECK(FollowStep(*f, nullptr, her, true, false) == FollowDo::none);
    CHECK(FollowStep(*f, nullptr, her, true, true) == FollowDo::unmake);
    // a make that never arrives: lost, counted; kSpawnFailMax of them: his piece stays a prop
    Follow m;
    m.used = true, m.code = 401, m.st = FollowSt::lost;
    Piece mp = P(21, 401, 5, 0, 0);
    for (unsigned i = 0; i < kSpawnFailMax; ++i) {
        CHECK(SpawnWanted(m, mp, 2.0, false));
        FollowDone(m, FollowDo::spawn, true, &mp);
        FollowMakeFailed(m);
        CHECK(m.st == FollowSt::lost);
    }
    CHECK(m.spawn_fails == kSpawnFailMax && !SpawnWanted(m, mp, 2.0, false) && !FollowCovers(m, mp));
    Follow r;
    r.used = true, r.code = 402, r.st = FollowSt::lost;
    FollowDone(r, FollowDo::spawn, false, &mp);  // the call refused or faulted
    CHECK(r.st == FollowSt::lost && r.spawn_fails == 1);
    // a piece of hers already lies at his place (the search's find): adopted, moved and hidden like a save copy, never deleted
    Follow a;
    a.used = true, a.code = 401, a.st = FollowSt::lost;
    FollowAdopt(a, 70, mp);
    CHECK(a.st == FollowSt::placed && a.her_idx == 70 && !a.made);
    HerView ah;
    ah.known = true;
    Piece mh = mp;
    mh.flags = kHeld;
    CHECK(FollowStep(a, &mh, ah, true) == FollowDo::park);
    // a lost follow with an origin (session 1: the search at the origin found nothing) is made too
    Follow s1;
    s1.used = true, s1.code = 403;
    Piece s1held = P(22, 403, 0, 0, 0, kHeld);
    CHECK(FollowStep(s1, &s1held, none, true) == FollowDo::search);
    FollowSearched(s1, -1);
    Piece s1down = P(22, 403, 40, 0, 0);
    CHECK(s1.st == FollowSt::lost && FollowStep(s1, &s1down, none, true) == FollowDo::spawn && FollowStep(s1, &s1down, none) == FollowDo::none);
    // her world loaded again: a no-origin follow starts from lost (a new copy is made), one with an origin from watch
    f->spawn_fails = 2;
    Piece save = P(23, 404, 0, 0, 0);
    CHECK(fs.Learn(&save, 1, 9000, true) == 1);
    fs.HerWorldReset();
    CHECK(f->st == FollowSt::lost && !f->made && f->spawn_fails == 0 && f->her_idx < 0);
    CHECK(fs.Find(23, 404) && fs.Find(23, 404)->st == FollowSt::watch);
    CHECK(std::strcmp(FollowText(FollowSt::making), "her copy being made at his piece's place") == 0 && std::strcmp(FollowDoText(FollowDo::spawn), "spawn") == 0 &&
          std::strcmp(FollowDoText(FollowDo::unmake), "unmake") == 0);
}

// GitHub issue #36 (cargo_give): her drop is a real piece for the host.
void TestGiveDecide() {
    GiveIn in;
    in.peer_takes = true, in.flags = kFromSam, in.dist = 10, in.gear = true;
    GiveWhy w = GiveWhy::ok;
    CHECK(GiveDecide(in, &w) == GiveDo::make && w == GiveWhy::ok);  // her ladder: made in his world
    GiveIn x = in;
    x.peer_takes = false;
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::no_peer);
    x = in, x.flags = kFromSam | kHeld;
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::held);
    x = in, x.flags = 0;  // a piece of the save (both worlds have it): never made
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::not_hers);
    x = in, x.twin = true;
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::twin);
    x = in, x.dist = kGiveM + 1;
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::distant);
    x = in, x.dist = -1;
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::distant);
    x = in, x.fails = kGiveFailMax;
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::failed);
    // order cargo with no piece of his named: never made (it exists once)
    x = in, x.flags = kFromSam | kOrder;
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::order);
    // her proxy / copy of one of his pieces: his piece moved, only while it lies on his ground
    x = in, x.flags = kFromSam | kOrder, x.bound = true, x.his = Where::ground;
    CHECK(GiveDecide(x, &w) == GiveDo::move && w == GiveWhy::ok);
    x.his = Where::on_sam;
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::his_held);
    x.his = Where::shared_vehicle;
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::his_held);
    x.his = Where::unknown;
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::his_unknown);
    CHECK(GiveDecide(in, nullptr) == GiveDo::make);
    // review fixes (round 12): a sid named but not bound (his piece held, delivered, his world reloaded): never made
    x = in, x.names_his = true, x.bound = false;
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::his_named);
    x = in, x.names_his = true, x.bound = true, x.his = Where::ground;  // bound: moved as before
    CHECK(GiveDecide(x, &w) == GiveDo::move);
    // not gear from her kit (materials, cargo she picked up in her copy of the save): stays a prop
    x = in, x.gear = false;
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::not_gear);
    // made once already for this piece of hers (a failed / refused / unanswered TAKE, his piece on a carrier): never twice
    x = in, x.given = true;
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::given);
    x = in, x.given = true, x.names_his = true, x.bound = true, x.his = Where::ground;  // a move is never blocked by it
    CHECK(GiveDecide(x, &w) == GiveDo::move);
    x = in, x.flags = kFromSam | kOrder, x.gear = false;  // order cargo keeps its own reason
    CHECK(GiveDecide(x, &w) == GiveDo::none && w == GiveWhy::order);
    CHECK(std::strcmp(GiveWhyText(GiveWhy::order), "order cargo with no piece of his named: never made in his world (it exists once)") == 0);
}

void TestGiveSteps() {
    Give g;
    g.used = true, g.st = GiveSt::lying, g.made = true, g.host_idx = 40, g.her_idx = 7, g.code = 0x56F6B26C;
    g.at[0] = 10, g.at[1] = 0, g.at[2] = 0;
    // his pick-up wins, whatever her side says
    CHECK(GiveHostStep(g, Where::on_sam, HerSide::lying) == GiveStep::take);
    CHECK(GiveHostStep(g, Where::on_sam, HerSide::taken) == GiveStep::take);
    CHECK(GiveHostStep(g, Where::shared_vehicle, HerSide::lying) == GiveStep::take);
    CHECK(GiveHostStep(g, Where::unknown, HerSide::lying) == GiveStep::end);
    // review fix (round 12): his piece seen lying, then on another carrier / no entity: taken (her piece goes); before it was
    // seen lying, it waits (a made piece can be in his array before its entity)
    CHECK(GiveHostStep(g, Where::other, HerSide::lying) == GiveStep::none);
    g.seen_ground = true;
    CHECK(GiveHostStep(g, Where::other, HerSide::lying) == GiveStep::take);
    CHECK(GiveHostStep(g, Where::other, HerSide::taken) == GiveStep::take);
    // she took hers back: a made piece goes, a moved one of his stays
    CHECK(GiveHostStep(g, Where::ground, HerSide::taken) == GiveStep::unmake);
    CHECK(GiveHostStep(g, Where::ground, HerSide::gone) == GiveStep::unmake);
    Give m = g;
    m.made = false, m.sid = 3;
    CHECK(GiveHostStep(m, Where::ground, HerSide::taken) == GiveStep::leave);
    CHECK(GiveHostStep(g, Where::ground, HerSide::moved) == GiveStep::again);
    CHECK(GiveHostStep(g, Where::ground, HerSide::lying) == GiveStep::none);
    CHECK(GiveHostStep(g, Where::ground, HerSide::unknown) == GiveStep::none);
    Give t = g;
    t.st = GiveSt::taken;
    CHECK(GiveHostStep(t, Where::on_sam, HerSide::lying) == GiveStep::none);
    t.st = GiveSt::making;
    CHECK(GiveHostStep(t, Where::on_sam, HerSide::lying) == GiveStep::none);
    // her side from her census
    Piece q = P(7, 0x56F6B26C, 10, 0, 0, kFromSam);
    const float sam[3] = {0, 0, 0};
    CHECK(GiveHerSide(g, &q, true, sam, kCensusRadiusM) == HerSide::lying);
    q.pos[0] = 10.5f;
    CHECK(GiveHerSide(g, &q, true, sam, kCensusRadiusM) == HerSide::moved);
    q.flags = kHeld;
    CHECK(GiveHerSide(g, &q, true, sam, kCensusRadiusM) == HerSide::taken);
    CHECK(GiveHerSide(g, nullptr, true, sam, kCensusRadiusM) == HerSide::gone);
    CHECK(GiveHerSide(g, nullptr, false, sam, kCensusRadiusM) == HerSide::unknown);  // not complete: no news
    const float far_sam[3] = {200, 0, 0};
    CHECK(GiveHerSide(g, nullptr, true, far_sam, kCensusRadiusM) == HerSide::unknown);  // outside her census
    CHECK(std::strcmp(GiveStepText(GiveStep::unmake), "unmake") == 0 && std::strcmp(GiveStText(GiveSt::taken), "taken by him (her piece asked to go)") == 0);
}

// Review fix (round 12): the pieces of hers a piece was made for.
void TestGivenSet() {
    GivenSet gv;
    CHECK(!gv.Has(7, 11));
    gv.Put(7, 11), gv.Put(7, 11), gv.Put(8, 11);
    CHECK(gv.n == 2 && gv.Has(7, 11) && gv.Has(8, 11) && !gv.Has(7, 12));
    gv.Drop(7, 11);
    CHECK(gv.n == 1 && !gv.Has(7, 11) && gv.Has(8, 11));
    gv.Drop(9, 9);  // not in it: nothing
    CHECK(gv.n == 1);
    for (unsigned i = 0; i < kGivenMax + 3; ++i) gv.Put(static_cast<std::uint16_t>(100 + i), 5);
    CHECK(gv.n == kGivenMax && !gv.Has(8, 11) && gv.Has(static_cast<std::uint16_t>(100 + kGivenMax + 2), 5));  // the oldest went
    gv.Clear();
    CHECK(gv.n == 0 && !gv.Has(100 + kGivenMax + 2, 5));
    CHECK(TakeLeftNoPiece(TakeResult::deleted) && TakeLeftNoPiece(TakeResult::not_there) && TakeLeftNoPiece(TakeResult::proxy));
    CHECK(!TakeLeftNoPiece(TakeResult::refused) && !TakeLeftNoPiece(TakeResult::failed));  // her piece may still lie there
}

void TestGives() {
    Gives gs;
    Give* a = gs.New();
    CHECK(a && !a->used);
    a->used = true, a->her_idx = 7, a->code = 11, a->host_idx = 40, a->st = GiveSt::lying;
    CHECK(gs.Find(7, 11) == a && !gs.Find(7, 12) && !gs.Find(8, 11));
    CHECK(gs.ByHost(40, 11) == a && !gs.ByHost(41, 11) && !gs.ByHost(-1, 11));
    CHECK(gs.Count(GiveSt::lying) == 1);
    a->fails = 2, a->st = GiveSt::ended;
    CHECK(!gs.Find(7, 11) && !gs.ByHost(40, 11));  // ended: not found, its fails remembered
    CHECK(gs.FailsOf(7, 11) == 2 && gs.FailsOf(7, 12) == 0);
    a->end_ms = 1000;
    CHECK(gs.Quiet(7, 11, 1000 + kGiveQuietMs - 1) && !gs.Quiet(7, 11, 1000 + kGiveQuietMs) && !gs.Quiet(7, 12, 1001));
    Give e;
    e.used = true, e.st = GiveSt::lying;
    GiveEnd(e, 5);
    CHECK(e.st == GiveSt::ended && e.end_ms == 5);
    for (unsigned i = 1; i < kGiveMax; ++i) {
        Give* x = gs.New();
        CHECK(x != nullptr);
        if (x) x->used = true, x->st = GiveSt::lying, x->her_idx = static_cast<std::uint16_t>(100 + i);
    }
    Give* re = gs.New();  // full: the ended one is reused
    CHECK(re == a && !re->used && re->fails == 0);
    re->used = true, re->st = GiveSt::lying;
    CHECK(gs.New() == nullptr);
    gs.Clear();
    CHECK(gs.Count(GiveSt::lying) == 0 && gs.New() != nullptr);
}

void TestTakeWire() {
    Take t;
    t.id = 0x80010002u, t.her_idx = 1505, t.sid = 4, t.code = 0x56F6B26Cu, t.pos[0] = -1259.25f, t.pos[1] = 353.36f, t.pos[2] = 353.27f;
    std::uint8_t b[64];
    CHECK(EncodeTake(t, b, sizeof(b)) == kTakeSize);
    CHECK(TypeOf(b, kTakeSize) == kTypeTake);
    Take u;
    CHECK(DecodeTake(b, kTakeSize, u) && u.id == t.id && u.her_idx == 1505 && u.sid == 4 && u.code == t.code && u.pos[2] == t.pos[2]);
    CHECK(!DecodeTake(b, kTakeSize - 1, u));
    Take z = t;
    z.id = 0;
    CHECK(EncodeTake(z, b, sizeof(b)) == 0);
    z = t, z.pos[0] = NAN;
    CHECK(EncodeTake(z, b, sizeof(b)) == 0);
    CHECK(EncodeTake(t, b, kTakeSize - 1) == 0);
    Taken k;
    k.id = 0x80010002u, k.result = TakeResult::proxy, k.her_idx = 34, k.code = 0x2A49BC9Eu;
    CHECK(EncodeTaken(k, b, sizeof(b)) == kTakenSize);
    Taken l;
    CHECK(DecodeTaken(b, kTakenSize, l) && l.id == k.id && l.result == TakeResult::proxy && l.her_idx == 34 && l.code == k.code);
    b[6] = 9;  // a result out of range
    CHECK(!DecodeTaken(b, kTakenSize, l));
    k.result = static_cast<TakeResult>(0);
    CHECK(EncodeTaken(k, b, sizeof(b)) == 0);
    CHECK(EncodeGiveHello(77, b, sizeof(b)) == kGiveHelloSize);
    std::uint32_t w = 0;
    CHECK(DecodeGiveHello(b, kGiveHelloSize, &w) && w == 77);
    CHECK(!DecodeGiveHello(b, kGiveHelloSize + 1, &w));
    // the census / request decoders never take these types (an older build counts them as bad, nothing else)
    Census c;
    Request r;
    CHECK(!DecodeCensus(b, kGiveHelloSize, c) && !DecodeRequest(b, kGiveHelloSize, r));
    // her answer
    CHECK(TakeDecide(false, false, false, true, 0) == TakeResult::not_there);
    CHECK(TakeDecide(true, true, true, false, 0) == TakeResult::proxy);
    CHECK(TakeDecide(true, false, true, false, 100) == TakeResult::deleted);  // on her Sam: the host's pick-up won the race
    CHECK(TakeDecide(true, false, false, true, 1.0) == TakeResult::deleted);
    CHECK(TakeDecide(true, false, false, true, kTakeNearM + 1) == TakeResult::refused);
    CHECK(TakeDecide(true, false, false, false, 0) == TakeResult::refused);  // in a vehicle or a locker
    CHECK(std::strcmp(TakeResultText(TakeResult::failed), "her piece could NOT be deleted") == 0);
}

int main() {
    TestGiveDecide();
    TestGiveSteps();
    TestGivenSet();
    TestGives();
    TestTakeWire();
    TestGate();
    TestQuat();
    TestWire();
    TestPick();
    TestHeldOrder();
    TestSendDue();
    TestProps();
    TestMerge();
    TestHerLastRebind();
    TestLiveState();
    TestRolledUnderMenu();
    TestTakeWaits();
    TestRace();
    TestHeldNotTracked();
    TestProxyBinding();
    TestVehicle();
    TestAnswersPerSession();
    TestRequestIds();
    TestDuplicateAnswers();
    TestWhere();
    TestFollow();
    TestFollowNotHers();
    TestFollowSpawn();
    std::printf("world_cargo_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
