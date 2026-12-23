// Round 42 (M8 G63): the resource ledger, the pure part (native/mod/ledger_rules.hpp): the gate, the LDG1 codec, each spend
// id once, the clamp at zero, the piece match (never over-debit), the resend rule, the text. No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "ledger_rules.hpp"

using namespace st::ledgerrules;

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

constexpr std::uint32_t kMetals = 1111u, kMetalsBig = 2222u, kResins = 3333u;

void TestMode() {
    CHECK(ModeOf(0) == Mode::off && ModeOf(1) == Mode::host_pays && ModeOf(5) == Mode::host_pays);
    int v = -1;
    CHECK(ParseMode("0", &v) && v == 0);
    CHECK(ParseMode("1", &v) && v == 1);
    CHECK(!ParseMode("2", &v) && v == 1);
    CHECK(!ParseMode("", &v) && !ParseMode("1 ", &v) && !ParseMode("on", &v));
    CHECK(std::strcmp(ModeName(Mode::host_pays), "the host pays") == 0);
}

void TestGate() {
    CHECK(Gate(2, true, true, Mode::host_pays) == nullptr);
    CHECK(Gate(1, true, false, Mode::host_pays) == nullptr);  // the host: his real save (the sanctioned debit)
    CHECK(Gate(2, true, false, Mode::host_pays) != nullptr);  // never her real save
    CHECK(Gate(2, false, true, Mode::host_pays) != nullptr);
    CHECK(Gate(1, false, false, Mode::host_pays) != nullptr);
    CHECK(Gate(0, true, true, Mode::host_pays) != nullptr);
    CHECK(Gate(2, true, true, Mode::off) != nullptr && Gate(1, true, true, Mode::off) != nullptr);
}

Spend Sample() {
    Spend s;
    s.nonce = 0xA1B2C3D4u, s.seq = 7, s.kind = Kind::contribution, s.flags = kFlagDev;
    s.a[0] = 32, s.a[2] = 300;
    s.n = 2;
    s.p[0] = {4100, kMetals, 2, 100.f};
    s.p[1] = {4101, kMetalsBig, 2, 200.f};
    return s;
}

void TestCodec() {
    std::uint8_t b[kMaxSize + 8];
    const Spend s = Sample();
    const std::size_t n = EncodeSpend(s, b, sizeof(b));
    CHECK(n == kSpendHead + 2 * kPieceSize && n <= kMaxSize);
    CHECK(TypeOf(b, n) == 1);
    Spend d;
    CHECK(DecodeSpend(b, n, &d));
    CHECK(d.nonce == s.nonce && d.seq == 7 && d.kind == Kind::contribution && d.flags == kFlagDev && d.n == 2);
    CHECK(d.a[0] == 32 && d.a[2] == 300 && d.a[6] == 0);
    CHECK(d.p[1].idx == 4101 && d.p[1].code == kMetalsBig && d.p[1].res == 2 && d.p[1].amount == 200.f);
    CHECK(!DecodeSpend(b, n - 1, &d) && !DecodeSpend(b, n + 1, &d));
    std::uint8_t c[kMaxSize];
    std::memcpy(c, b, n);
    c[5] = 9;
    CHECK(!DecodeSpend(c, n, &d));
    std::memcpy(c, b, n), c[0] = 'X';
    CHECK(!DecodeSpend(c, n, &d) && TypeOf(c, n) == 0);
    std::memcpy(c, b, n), c[12] = c[13] = c[14] = c[15] = 0;  // seq 0
    CHECK(!DecodeSpend(c, n, &d));
    std::memcpy(c, b, n), c[16 + 3] = 0x80;  // a negative crystal count
    CHECK(!DecodeSpend(c, n, &d));
    std::memcpy(c, b, n), c[kSpendHead + 8] = 9;  // resource out of range
    CHECK(!DecodeSpend(c, n, &d));
    CHECK(EncodeSpend(s, b, n - 1) == 0);
    Spend bad = s;
    bad.a[1] = -1;
    CHECK(EncodeSpend(bad, b, sizeof(b)) == 0);
    bad = s, bad.n = kMaxPieces + 1;
    CHECK(EncodeSpend(bad, b, sizeof(b)) == 0);
    bad = s, bad.flags = 0x80;
    CHECK(EncodeSpend(bad, b, sizeof(b)) == 0);
    // the biggest spend fits kMaxSize (round 45: a road spend with 8 pieces is the biggest, 192 = link.hpp kLedgerMax)
    Spend big = s;
    big.n = kMaxPieces;
    for (int i = 0; i < kMaxPieces; ++i) big.p[i] = {static_cast<std::uint32_t>(i), kResins, 1, 50.f};
    CHECK(EncodeSpend(big, b, sizeof(b)) == kSpendHead + kMaxPieces * kPieceSize);
    big.kind = Kind::road;
    CHECK(EncodeSpend(big, b, sizeof(b)) == kMaxSize && kMaxSize == 192);

    Ack a;
    a.nonce = 5, a.seq = 9, a.result = Result::seen, a.flags = kFlagRetry, a.paid[0] = 32, a.short_[3] = 40, a.crystals_after = 1200;
    std::uint8_t ab[kAckSize];
    CHECK(EncodeAck(a, ab, sizeof(ab)) == kAckSize && TypeOf(ab, kAckSize) == 2);
    Ack ad;
    CHECK(DecodeAck(ab, kAckSize, &ad));
    CHECK(ad.nonce == 5 && ad.seq == 9 && ad.result == Result::seen && ad.flags == kFlagRetry && ad.paid[0] == 32 && ad.short_[3] == 40 &&
          ad.crystals_after == 1200);
    CHECK(!DecodeAck(ab, kAckSize - 1, &ad) && !DecodeSpend(ab, kAckSize, &d));
    a.crystals_after = -1;
    CHECK(EncodeAck(a, ab, sizeof(ab)) == kAckSize && DecodeAck(ab, kAckSize, &ad) && ad.crystals_after == -1);
    a.crystals_after = -2;
    CHECK(EncodeAck(a, ab, sizeof(ab)) == 0);
    a.crystals_after = 0, a.result = static_cast<Result>(7);
    CHECK(EncodeAck(a, ab, sizeof(ab)) == 0);
}

// Round 45 (M10 G80 phase B): the road spend (its paver tail) and the road answer (the why byte, his paver after).
void TestRoadCodec() {
    std::uint8_t b[kMaxSize + 8];
    Spend s = Sample();
    s.kind = Kind::road;
    s.road.paver = 2051, s.road.road = 165989191, s.road.pos[0] = -1234.5f, s.road.pos[1] = 2345.25f, s.road.pos[2] = 310.f;
    const std::size_t n = EncodeSpend(s, b, sizeof(b));
    CHECK(n == kSpendHead + 2 * kPieceSize + kRoadTail && TypeOf(b, n) == 1);
    Spend d;
    CHECK(DecodeSpend(b, n, &d));
    CHECK(d.kind == Kind::road && d.n == 2 && d.road.paver == 2051 && d.road.road == 165989191 && d.road.pos[0] == -1234.5f && d.road.pos[1] == 2345.25f &&
          d.road.pos[2] == 310.f && d.p[1].code == kMetalsBig && d.a[2] == 300);
    CHECK(!DecodeSpend(b, n - kRoadTail, &d) && !DecodeSpend(b, n - 1, &d));
    CHECK(std::strcmp(KindName(Kind::road), "a road contribution") == 0 && KindOk(5) && !KindOk(6));
    // a contribution must not carry the tail; a road spend must
    std::uint8_t c[kMaxSize + 8];
    std::memcpy(c, b, n), c[5] = static_cast<std::uint8_t>(Kind::contribution);
    CHECK(!DecodeSpend(c, n, &d) && DecodeSpend(c, n - kRoadTail, &d) && d.kind == Kind::contribution);
    // a non-finite place is refused both ways
    Spend bad = s;
    bad.road.pos[1] = std::nanf("");
    CHECK(EncodeSpend(bad, b, sizeof(b)) == 0);
    std::memcpy(c, b, 0);
    EncodeSpend(s, c, sizeof(c));
    c[kSpendHead + 2 * kPieceSize + 8 + 3] = 0x7F, c[kSpendHead + 2 * kPieceSize + 8 + 2] = 0xC0;  // x = NaN
    CHECK(!DecodeSpend(c, n, &d));
    // the answer
    Ack a;
    a.nonce = 5, a.seq = 9, a.result = Result::applied, a.flags = kAckRoad, a.paid[2] = 300, a.crystals_after = 77, a.paver = 2051, a.level_after = 1;
    a.inv_after[0] = 594, a.inv_after[2] = 1460;
    std::uint8_t ab[kAckRoadSize + 4];
    CHECK(EncodeAck(a, ab, sizeof(ab)) == kAckRoadSize && TypeOf(ab, kAckRoadSize) == 2);
    Ack ad;
    CHECK(DecodeAck(ab, kAckRoadSize, &ad) && ad.flags == kAckRoad && ad.paver == 2051 && ad.level_after == 1 && ad.inv_after[0] == 594 && ad.inv_after[2] == 1460 &&
          ad.paid[2] == 300 && ad.why == 0);
    CHECK(!DecodeAck(ab, kAckSize, &ad) && !DecodeAck(ab, kAckRoadSize - 1, &ad));
    CHECK(EncodeAck(a, ab, kAckRoadSize - 1) == 0);
    // a refused road answer carries its reason; a reason without the road flag is malformed
    a.result = Result::refused, a.why = 4, a.paid[2] = 0;
    CHECK(EncodeAck(a, ab, sizeof(ab)) == kAckRoadSize && DecodeAck(ab, kAckRoadSize, &ad) && ad.result == Result::refused && ad.why == 4);
    a.why = kMaxWhy + 1;
    CHECK(EncodeAck(a, ab, sizeof(ab)) == 0);
    a.why = 4, a.flags = 0;
    CHECK(EncodeAck(a, ab, sizeof(ab)) == 0);
    a.why = 0;
    CHECK(EncodeAck(a, ab, sizeof(ab)) == kAckSize && DecodeAck(ab, kAckSize, &ad) && ad.why == 0 && ad.paver == 0);
    ab[7] = 4;  // an old-format answer with a reason byte: refused
    CHECK(!DecodeAck(ab, kAckSize, &ad));
    // a resend's answer keeps the road flag with the retry bit
    a.flags = kAckRoad | kFlagRetry, a.result = Result::seen;
    CHECK(EncodeAck(a, ab, sizeof(ab)) == kAckRoadSize && DecodeAck(ab, kAckRoadSize, &ad) && ad.flags == (kAckRoad | kFlagRetry));
    a.inv_after[3] = -5;
    CHECK(EncodeAck(a, ab, sizeof(ab)) == 0);
}

// Round 45: a road devote is paid for what his paver took, never for the excess, never by splitting a piece.
void TestTrim() {
    Spend s;
    s.kind = Kind::road;
    s.a[0] = 100, s.a[2] = 600;
    s.p[0] = {10, kMetalsBig, 2, 400.f};
    s.p[1] = {11, kMetals, 2, 200.f};
    s.n = 2;
    std::int32_t all[kMats] = {100, 0, 600, 0, 0, 0};
    Spend t = s;
    CHECK(TrimToApplied(t, all) == 0 && t.n == 2 && t.a[0] == 100 && t.a[2] == 600);
    // his paver needed 450 metals: the 400 piece is paid, the 200 piece is not; 450 to pay, 50 the shortfall the match logs
    std::int32_t part[kMats] = {60, 0, 450, 0, 0, 0};
    t = s;
    CHECK(TrimToApplied(t, part) == 1 && t.n == 1 && t.p[0].idx == 10 && t.a[0] == 60 && t.a[2] == 450);
    HostPiece his[2] = {{10, kMetalsBig, 400.f}, {11, kMetals, 200.f}};
    const Plan pl = MatchPieces(t.p, t.n, his, 2);
    CHECK(pl.n == 1 && pl.paid[2] == 400 && pl.short_[2] == 0);  // Apply logs short = a - paid = 50
    // 150 needed: no whole piece fits; nothing deleted, 150 short
    std::int32_t small[kMats] = {0, 0, 150, 0, 0, 0};
    t = s;
    CHECK(TrimToApplied(t, small) == 2 && t.n == 0 && t.a[0] == 0 && t.a[2] == 150);
    // other materials untouched
    s.a[3] = 80, s.p[2] = {12, kResins, 3, 80.f}, s.n = 3;
    std::int32_t mix[kMats] = {100, 0, 200, 80, 0, 0};
    t = s;
    CHECK(TrimToApplied(t, mix) == 1 && t.n == 2 && t.p[0].idx == 11 && t.p[1].idx == 12 && t.a[2] == 200 && t.a[3] == 80);
}

void TestApplied() {
    Applied ids;
    Ack a;
    a.nonce = 1, a.seq = 1, a.paid[0] = 32;
    CHECK(ids.Find(1, 1) == nullptr);
    ids.Add(a);
    CHECK(ids.Find(1, 1) != nullptr && ids.Find(1, 1)->paid[0] == 32);
    CHECK(ids.Find(2, 1) == nullptr && ids.Find(1, 2) == nullptr);
    for (unsigned i = 0; i < Applied::kCap; ++i) {
        Ack b;
        b.nonce = 9, b.seq = i + 1;
        ids.Add(b);
    }
    CHECK(ids.Size() == Applied::kCap && ids.Find(1, 1) == nullptr && ids.Find(9, Applied::kCap) != nullptr);
}

// The host's queue and his log together, as res_ledger.cpp uses them: whatever comes again, over whichever link, is paid once.
void TestQueue() {
    using Put = SpendQueue::Put;
    SpendQueue q;
    Applied paid;
    unsigned debits = 0;
    int answered = -1;
    const auto spend = [](std::uint32_t nonce, std::uint32_t seq) {
        Spend s;
        s.nonce = nonce, s.seq = seq, s.a[0] = 5;
        return s;
    };
    const auto pay = [&] {
        SpendQueue::Item it;
        if (!q.Take(&it)) return false;
        answered = static_cast<int>(it.slot);
        if (paid.Find(it.s.nonce, it.s.seq)) return true;  // answered "seen before"
        ++debits;
        Ack a;
        a.nonce = it.s.nonce, a.seq = it.s.seq;
        paid.Add(a);
        return true;
    };
    CHECK(!pay() && q.Add(spend(7, 1), 1, SpendQueue::kPerGuest) == Put::queued);
    CHECK(q.Add(spend(7, 1), 1, SpendQueue::kPerGuest) == Put::waiting);        // her resend while it waits
    CHECK(q.Add(spend(7, 1), 3, SpendQueue::kPerGuest) == Put::waiting && q.Size() == 1);  // she came back in another slot
    CHECK(pay() && debits == 1 && answered == 3 && !pay());
    CHECK(q.Add(spend(7, 1), 2, SpendQueue::kPerGuest) == Put::queued && pay() && debits == 1 && answered == 2);  // again after it was paid
    // two guests' first spends have the same number: both are paid
    CHECK(q.Add(spend(8, 1), 0, SpendQueue::kPerGuest) == Put::queued && q.Add(spend(9, 1), 1, SpendQueue::kPerGuest) == Put::queued);
    CHECK(pay() && answered == 0 && pay() && answered == 1 && debits == 3);
    // one guest's many spends leave room for the others'; in order
    for (unsigned i = 1; i <= SpendQueue::kPerGuest; ++i) CHECK(q.Add(spend(20, i), 1, SpendQueue::kPerGuest) == Put::queued);
    CHECK(q.Add(spend(20, 99), 1, SpendQueue::kPerGuest) == Put::full && q.Add(spend(21, 1), 2, SpendQueue::kPerGuest) == Put::queued);
    SpendQueue::Item it;
    CHECK(q.Take(&it) && it.s.nonce == 20 && it.s.seq == 1 && q.Add(spend(20, 99), 1, SpendQueue::kPerGuest) == Put::queued);
    while (q.Take(&it)) {}
    CHECK(it.s.nonce == 20 && it.s.seq == 99 && q.Size() == 0);
    // two players: the one guest may have 16 waiting, as before
    for (unsigned i = 1; i <= 16; ++i) CHECK(q.Add(spend(30, i), 0, SpendQueue::kAlone) == Put::queued);
    CHECK(q.Add(spend(30, 17), 0, SpendQueue::kAlone) == Put::full);
    while (q.Take(&it)) {}
    // never more than it holds, whoever sends
    for (unsigned i = 0; i < SpendQueue::kCap; ++i) CHECK(q.Add(spend(40, i + 1), i % 7, SpendQueue::kPerGuest) == Put::queued);
    CHECK(q.Add(spend(40, 99), 6, SpendQueue::kPerGuest) == Put::full);
    // the log holds every guest's unanswered ones many times over
    static_assert(Applied::kCap >= 4u * 7u * static_cast<unsigned>(kMaxPending));
}

void TestCrystals() {
    Debit d = CrystalDebit(32, 1200);
    CHECK(d.take == 32 && d.short_ == 0);
    d = CrystalDebit(32, 10);
    CHECK(d.take == 10 && d.short_ == 22);
    d = CrystalDebit(32, 0);
    CHECK(d.take == 0 && d.short_ == 32);
    d = CrystalDebit(32, -5);
    CHECK(d.take == 0 && d.short_ == 32);
    d = CrystalDebit(0, 100);
    CHECK(d.take == 0 && d.short_ == 0);
}

void TestMatch() {
    const Piece spent[2] = {{4100, kMetals, 2, 100.f}, {4101, kMetalsBig, 2, 200.f}};
    // (1) the very pieces
    {
        const HostPiece his[3] = {{10, kResins, 50.f}, {4100, kMetals, 100.f}, {4101, kMetalsBig, 200.f}};
        const Plan pl = MatchPieces(spent, 2, his, 3);
        CHECK(pl.n == 2 && pl.exact == 2 && pl.take[0] == 1 && pl.take[1] == 2);
        CHECK(pl.paid[2] == 300 && pl.short_[2] == 0);
    }
    // (2) same NameCode and amount, other index: the highest index
    {
        const HostPiece his[3] = {{5, kMetals, 100.f}, {8, kMetals, 100.f}, {9, kMetalsBig, 200.f}};
        const Plan pl = MatchPieces(spent, 2, his, 3);
        CHECK(pl.n == 2 && pl.same_code == 2 && pl.take[0] == 1 && pl.take[1] == 2 && pl.paid[2] == 300);
    }
    // (3) smaller pieces fill it; a bigger piece is never taken (no over-debit); the rest is short
    {
        const Piece one[1] = {{4101, kMetalsBig, 2, 200.f}};
        const HostPiece his[3] = {{1, kMetalsBig, 120.f}, {2, kMetalsBig, 60.f}, {3, kMetalsBig, 500.f}};
        const Plan pl = MatchPieces(one, 1, his, 3);
        CHECK(pl.n == 2 && pl.partial == 2 && pl.paid[2] == 180 && pl.short_[2] == 20);
        for (int i = 0; i < pl.n; ++i) CHECK(pl.take[i] != 2);
    }
    // nothing of it: all short
    {
        const HostPiece his[1] = {{1, kResins, 100.f}};
        const Plan pl = MatchPieces(spent, 2, his, 1);
        CHECK(pl.n == 0 && pl.paid[2] == 0 && pl.short_[2] == 300);
    }
    // a piece is never taken twice
    {
        const Piece two[2] = {{7, kMetals, 2, 100.f}, {7, kMetals, 2, 100.f}};
        const HostPiece his[1] = {{7, kMetals, 100.f}};
        const Plan pl = MatchPieces(two, 2, his, 1);
        CHECK(pl.n == 1 && pl.paid[2] == 100 && pl.short_[2] == 100);
    }
    // PCC: counted in pieces
    {
        const Piece pcc[1] = {{30, kPcc1, kPcc, 1.f}};
        const HostPiece his[2] = {{31, kPcc1, 1.f}, {32, kPcc2, 1.f}};
        const Plan pl = MatchPieces(pcc, 1, his, 2);
        CHECK(pl.n == 1 && pl.take[0] == 0 && pl.paid[kPcc] == 1 && pl.short_[kPcc] == 0);
    }
}

void TestAmounts() {
    const Piece p[2] = {{1, kMetals, 2, 100.f}, {2, kResins, 1, 40.f}};
    std::int32_t m[kMats] = {32, 40, 100, 0, 0, 0};
    CHECK(PiecesMatchAmounts(p, 2, m));
    m[2] = 90;
    CHECK(!PiecesMatchAmounts(p, 2, m));
    std::int32_t z[kMats] = {};
    CHECK(PiecesMatchAmounts(p, 0, z));
    std::int32_t a[kRes] = {};
    CHECK(!AnySpent(a));
    a[0] = 1;
    CHECK(AnySpent(a));
}

void TestResend() {
    PendingSpend p;
    CHECK(!SendDue(p, 0, 1));
    p.used = true;
    CHECK(SendDue(p, 0, 1));
    p.sent = true, p.sent_at = 1000, p.sent_gen = 1;
    CHECK(!SendDue(p, 2000, 1));
    CHECK(SendDue(p, 4000, 1));
    CHECK(SendDue(p, 1001, 2));
    p.acked = true;
    CHECK(!SendDue(p, 9000, 2));
}

void TestText() {
    std::int32_t a[kRes] = {};
    char t[160];
    AmountsText(a, t, sizeof(t));
    CHECK(std::strcmp(t, "nothing") == 0);
    a[0] = 32, a[2] = 300, a[6] = 1;
    AmountsText(a, t, sizeof(t));
    CHECK(std::strcmp(t, "chiral crystals 32, metals 300, PCC 1 piece(s)") == 0);
    std::int64_t b[kRes] = {};
    b[5] = 7;
    AmountsText(b, t, sizeof(t));
    CHECK(std::strcmp(t, "special alloys 7") == 0);
    char small[12];
    AmountsText(a, small, sizeof(small));
    CHECK(std::strlen(small) < sizeof(small));
    CHECK(std::strncmp(StockVerdict(100, 100), "equal", 5) == 0 && std::strcmp(StockVerdict(99, 100), "DIFFER") == 0 &&
          std::strcmp(StockVerdict(-1, 100), "not read") == 0);
    Totals tot;
    std::int32_t paid[kRes] = {32}, sh[kRes] = {0, 0, 5};
    AddTo(tot, paid, sh);
    AddTo(tot, paid, sh);
    CHECK(tot.spends == 2 && tot.paid[0] == 64 && tot.short_[2] == 10);
    CHECK(std::strcmp(ResName(0), "chiral crystals") == 0 && std::strcmp(ResName(9), "?") == 0);
    CHECK(IsPcc(kPcc1) && IsPcc(kPcc2) && !IsPcc(kMetals));
    CHECK(std::strcmp(KindName(Kind::repair), "a repair") == 0);
}
}  // namespace

int main() {
    TestMode();
    TestGate();
    TestCodec();
    TestRoadCodec();
    TestTrim();
    TestApplied();
    TestQueue();
    TestCrystals();
    TestMatch();
    TestAmounts();
    TestResend();
    TestText();
    std::printf("ledger_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
