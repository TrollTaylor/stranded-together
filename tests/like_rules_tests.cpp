// The guest's likes shown on the host, the pure part (native/mod/like_rules.hpp; round 48 M14 G123). No game.
#include <cstdio>
#include <cstring>

#include "like_rules.hpp"

using namespace st::likerules;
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

LikeMsg Msg(std::uint32_t id, std::uint16_t likes, std::uint8_t flags = kLikeFlagGame) {
    LikeMsg m;
    m.id = id;
    m.likes = likes;
    m.flags = flags;
    m.sender_ms = 0xA0B0C0D0u;
    return m;
}

void TestGate() {
    CHECK(GateOf(0, true) == Gate::off_solo && GateOf(3, true) == Gate::off_solo);
    CHECK(GateOf(1, false) == Gate::off_config && GateOf(2, false) == Gate::off_config);
    CHECK(GateOf(1, true) == Gate::receiver && GateOf(2, true) == Gate::sender);
    for (int g = 0; g < 4; ++g) CHECK(std::strlen(GateText(static_cast<Gate>(g))) > 3);
}

void TestWire() {
    std::uint8_t b[S::kScnMax] = {};
    const LikeMsg m = Msg(0x12345678u, 7, kLikeFlagGame | kLikeFlagTest);
    const std::size_t n = S::EncodeLike(9, m, b, sizeof(b));
    static_assert(S::kScnLikeSize == 20 && S::kScnLike == 12, "LIKE: SCN1 type 12, 20 B");
    CHECK(n == S::kScnLikeSize && S::ScnSizeOf(S::kScnLike) == 20);
    CHECK(b[0] == 'S' && b[3] == '1' && b[5] == S::kScnLike);
    S::ScnHeader h;
    CHECK(S::DecodeScnHeader(b, n, h) && h.type == S::kScnLike && h.seq == 9);
    LikeMsg r;
    CHECK(S::DecodeLike(b, n, r) && r.id == m.id && r.likes == 7 && r.flags == (kLikeFlagGame | kLikeFlagTest) && r.sender_ms == 0xA0B0C0D0u);
    // refused: a size off by one, the reserved byte, 0 likes, too many, no flag, an unknown flag, id 0, another type
    CHECK(!S::DecodeLike(b, n - 1, r));
    std::uint8_t c[S::kScnMax];
    std::memcpy(c, b, n);
    c[15] = 1;
    CHECK(!S::DecodeLike(c, n, r));
    std::memcpy(c, b, n);
    c[12] = 0, c[13] = 0;
    CHECK(!S::DecodeLike(c, n, r));
    std::memcpy(c, b, n);
    c[12] = static_cast<std::uint8_t>(kLikeMax + 1), c[13] = 0;
    CHECK(!S::DecodeLike(c, n, r));
    std::memcpy(c, b, n);
    c[14] = 0;
    CHECK(!S::DecodeLike(c, n, r));
    c[14] = 8;  // round 50: 4 is kLikeFlagDelivery now
    CHECK(!S::DecodeLike(c, n, r));
    c[14] = S::kLikeFlagGame | S::kLikeFlagDelivery;
    CHECK(S::DecodeLike(c, n, r) && r.flags == 5);
    std::memcpy(c, b, n);
    c[8] = c[9] = c[10] = c[11] = 0;
    CHECK(!S::DecodeLike(c, n, r));
    std::memcpy(c, b, n);
    c[5] = S::kScnCaps;
    CHECK(!S::DecodeLike(c, n, r));
    // the encoder refuses what the decoder would
    CHECK(S::EncodeLike(1, Msg(0, 1), b, sizeof(b)) == 0);
    CHECK(S::EncodeLike(1, Msg(1, 0), b, sizeof(b)) == 0);
    CHECK(S::EncodeLike(1, Msg(1, kLikeMax + 1), b, sizeof(b)) == 0);
    CHECK(S::EncodeLike(1, Msg(1, 1, 0), b, sizeof(b)) == 0);
    CHECK(S::EncodeLike(1, Msg(1, 1, 8), b, sizeof(b)) == 0);
    CHECK(S::EncodeLike(1, Msg(1, 1), b, S::kScnLikeSize - 1) == 0);
    CHECK(S::EncodeLike(1, Msg(1, kLikeMax), b, sizeof(b)) == S::kScnLikeSize);
    // the caps bit: its own, known, and every known bit below it
    static_assert(S::kCap2Like == 0x8000000u, "round 48 (M14 G123): the like relay's caps2 bit");
    static_assert((S::kCap2Known & S::kCap2Like) != 0 && (S::kCap2Time & S::kCap2Like) == 0, "kCap2Like is known and its own");
}

void TestEntry() {
    // the sender sends given - in flight - sent, only when given - sent > 0
    CHECK(EntryLikes(5, 0, 0) == 5);
    CHECK(EntryLikes(5, 3, 0) == 2);
    CHECK(EntryLikes(5, 3, 1) == 1);
    CHECK(EntryLikes(5, 3, 2) == 0);   // all in flight
    CHECK(EntryLikes(5, 5, 0) == 0);   // all sent
    CHECK(EntryLikes(5, 6, -4) == 0);  // given - sent <= 0: the sender sends nothing
    CHECK(EntryLikes(0, 0, 0) == 0);
    CHECK(EntryLikes(1000, 0, 0) == kLikeMax);
    CHECK(EntryLikes(-5, 0, 0) == 0);
    CHECK(EntryLikes(0x7FFFFFFF, -0x7FFFFFFF - 1, 0) == kLikeMax);  // no overflow
    static_assert(kEntryStride == 0x70 && kEntryGiven == 0x10 && kEntrySent == 0x14 && kEntryFlight == 0x18, "0x142E0BEB0's entry");
}

void TestReported() {
    // M14 review: the gate drops sendLike, so the entry stays cumulative; the same key pushed again reports only the growth
    Reported r;
    CHECK(NewLikes(r, 0x1234, 5, 0, 0) == 5);  // her manual 5 likes
    CHECK(NewLikes(r, 0x1234, 6, 0, 1) == 0);  // an automatic like on it later (+1 given, +1 in flight): nothing new to the sender
    CHECK(NewLikes(r, 0x1234, 6, 0, 1) == 0);  // the same push read again
    CHECK(NewLikes(r, 0x1234, 7, 0, 0) == 2);  // the open count grew by 2
    CHECK(NewLikes(r, 0x5678, 1, 0, 0) == 1);  // another key: its own count
    CHECK(NewLikes(r, 0x5678, 2, 0, 0) == 1);
    CHECK(NewLikes(r, 0x1234, 3, 0, 0) == 0);  // went down (a rebuilt entry): stored
    CHECK(NewLikes(r, 0x1234, 4, 0, 0) == 1);  // later growth counts
    CHECK(NewLikes(r, 0x9999, 1000, 0, 0) == kLikeMax);  // capped per report
    CHECK(NewLikes(r, 0x9999, 1001, 0, 0) == 1);  // the uncapped count is kept
    // the table: kReportedSlots keys, the least recently used one replaced
    Reported t;
    for (unsigned k = 1; k <= kReportedSlots; ++k) CHECK(NewLikes(t, k, 1, 0, 0) == 1);
    CHECK(NewLikes(t, 1, 1, 0, 0) == 0);  // key 1 used again: key 2 is now the oldest
    CHECK(NewLikes(t, 1000, 1, 0, 0) == 1);  // replaces key 2
    CHECK(NewLikes(t, 1, 1, 0, 0) == 0);  // kept
    CHECK(NewLikes(t, 2, 1, 0, 0) == 1);  // forgotten: reported again (the table is small; 64 structures liked twice)
    CHECK(EntryOpen(5, 3, 1) == 1 && EntryOpen(5, 6, -4) == 0 && EntryOpen(0x7FFFFFFF, 0, 0) == 0x7FFFFFFF);
}

void TestOutbox() {
    Outbox o;
    o.salt = 0xABC;
    LikeMsg m;
    CHECK(!OutTake(o, 0, &m));  // nothing waits
    OutAdd(o, 0, kLikeFlagGame);
    CHECK(o.pending == 0 && o.flags == 0);
    OutAdd(o, 3, kLikeFlagGame);
    OutAdd(o, 2, kLikeFlagTest);
    CHECK(o.pending == 5 && o.flags == (kLikeFlagGame | kLikeFlagTest));
    CHECK(OutTake(o, 1000, &m) && m.likes == 5 && m.flags == (kLikeFlagGame | kLikeFlagTest) && m.id == IdOf(0xABC, 1));
    CHECK(o.pending == 0 && o.flags == 0);
    OutAdd(o, 1, kLikeFlagTest);
    CHECK(!OutTake(o, 1500, &m));  // within the gap
    CHECK(OutTake(o, 2000, &m) && m.likes == 1 && m.flags == kLikeFlagTest && m.id == IdOf(0xABC, 2) && m.id != IdOf(0xABC, 1));
    // more than kLikeMax: split over messages; more than the outbox holds: dropped, counted
    OutAdd(o, 250, kLikeFlagGame);
    CHECK(OutTake(o, 3000, &m) && m.likes == kLikeMax && o.pending == 250 - kLikeMax);
    CHECK(OutTake(o, 4000, &m) && m.likes == kLikeMax && o.pending == 250 - 2 * kLikeMax);
    CHECK(OutTake(o, 5000, &m) && m.likes == 250 - 2 * kLikeMax && o.pending == 0);
    OutAdd(o, kOutboxMax + 10, kLikeFlagGame);
    CHECK(o.pending == kOutboxMax && o.dropped == 10);
    OutAdd(o, 5, kLikeFlagGame);
    CHECK(o.pending == kOutboxMax && o.dropped == 15);
    CHECK(OutDrop(o) == kOutboxMax && o.pending == 0 && o.dropped == 15 + kOutboxMax && o.flags == 0);
    // the ids: never 0, the salt in the top 12 bits
    CHECK(IdOf(0, 0) == 1 && IdOf(0, 5) == 5 && IdOf(0x1ABC, 1) == ((0xABCu << 20) | 1u) && IdOf(0xABC, 0x100001) == ((0xABCu << 20) | 1u));
    // a message is never encoded with 0 likes or no flag
    std::uint8_t b[S::kScnMax];
    Outbox q;
    OutAdd(q, 1, 0);
    CHECK(OutTake(q, 0, &m) && m.flags == kLikeFlagGame && S::EncodeLike(1, m, b, sizeof(b)) == S::kScnLikeSize);
}

void TestRx() {
    Rx r;
    Pop p = PopStep(r, 0, true);
    CHECK(p.act == PopAct::none);
    CHECK(Accept(r, Msg(10, 1), 1, 100) == Verdict::take && r.pending == 1);
    CHECK(Accept(r, Msg(10, 1), 1, 150) == Verdict::dup && r.pending == 1);  // a resend never counts twice
    // not played: waits
    p = PopStep(r, 200, false);
    CHECK(p.act == PopAct::wait && r.pending == 1);
    // played: shown, with the line and the one-time explanation
    p = PopStep(r, 300, true);
    CHECK(p.act == PopAct::show && p.likes == 1 && p.line && p.explain && p.flags == kLikeFlagGame && r.pending == 0);
    CHECK(PopStep(r, 400, true).act == PopAct::none);
    // the next within 2 s waits, then shows summed; no line within 30 s, no second explanation
    CHECK(Accept(r, Msg(11, 2), 1, 500) == Verdict::take);
    CHECK(Accept(r, Msg(12, 3, kLikeFlagTest), 1, 600) == Verdict::take);
    p = PopStep(r, 1000, true);
    CHECK(p.act == PopAct::wait);
    p = PopStep(r, 2300, true);
    CHECK(p.act == PopAct::show && p.likes == 5 && !p.line && !p.explain && p.flags == (kLikeFlagGame | kLikeFlagTest));
    // 30 s later the line again
    CHECK(Accept(r, Msg(13, 1), 1, 31000) == Verdict::take);
    p = PopStep(r, 31000, true);
    CHECK(p.act == PopAct::show && p.line && !p.explain);
    // not played for more than 60 s: dropped
    CHECK(Accept(r, Msg(14, 4), 1, 40000) == Verdict::take);
    CHECK(PopStep(r, 99000, false).act == PopAct::wait);
    p = PopStep(r, 100001, false);
    CHECK(p.act == PopAct::drop && p.likes == 4 && r.pending == 0);
    // a new link session: the ids seen before no longer count
    CHECK(Accept(r, Msg(14, 1), 1, 100100) == Verdict::dup);
    CHECK(Accept(r, Msg(14, 1), 2, 100200) == Verdict::other_link && r.pending == 1);
    CHECK(Accept(r, Msg(14, 1), 2, 100300) == Verdict::dup);
    CHECK(RxDrop(r) == 1 && r.pending == 0 && PopStep(r, 200000, true).act == PopAct::none);
    // the seen ring: the oldest id falls out after kSeen others
    Rx q;
    for (std::uint32_t i = 1; i <= kSeen; ++i) CHECK(Accept(q, Msg(i, 1), 1, 0) == Verdict::take);
    CHECK(Accept(q, Msg(1, 1), 1, 0) == Verdict::dup);
    CHECK(Accept(q, Msg(1000, 1), 1, 0) == Verdict::take);
    CHECK(Accept(q, Msg(1, 1), 1, 0) == Verdict::take);  // fell out
    // the receiver caps what waits
    Rx c;
    for (std::uint32_t i = 1; i <= 20; ++i) Accept(c, Msg(i, kLikeMax), 1, 0);
    CHECK(c.pending == kRxMax);
    for (int v = 0; v < 3; ++v) CHECK(std::strlen(VerdictText(static_cast<Verdict>(v))) > 3);
}

// Round 50 (r14): the host's delivery receipt (LIKE kLikeFlagDelivery, host -> guest; CAPS3 kCap3DeliveryLikes) and her line.
void TestDeliveryReceipt() {
    static_assert(S::kLikeFlagDelivery == 4 && S::kLikeFlagMask == 7, "the delivery flag");
    static_assert(S::kCap3DeliveryLikes == 0x1000 && (S::kCap3Known & S::kCap3DeliveryLikes), "the caps3 bit (shared allocation)");
    static_assert(S::kCap3CargoCarry == 0x8000 && S::kCap3Known == 0x395BFFF && (S::kCap3CargoCarry & S::kCap3DeliveryLikes) == 0,
                  "r15 B1's CARRY bit does not collide (0x4000 stays reserved for orders2)");
    static_assert(S::kCap3GuestPack == 0x100000 && ((S::kCap3CargoCarry | S::kCap3DeliveryLikes | S::kCap3GuestState) & S::kCap3GuestPack) == 0,
                  "r15 B4's pack bit does not collide");
    static_assert(S::kCap3CargoDrop == 0x10000 && ((S::kCap3CargoCarry | S::kCap3DeliveryLikes | S::kCap3GuestPack) & S::kCap3CargoDrop) == 0,
                  "r15 B2's cargo_drop bit does not collide");
    std::uint8_t b[S::kScnMax] = {};
    const LikeMsg m = Msg(0xFFD00001u, 12, S::kLikeFlagGame | S::kLikeFlagDelivery);
    LikeMsg r;
    CHECK(S::EncodeLike(2, m, b, sizeof(b)) == S::kScnLikeSize && S::DecodeLike(b, S::kScnLikeSize, r) && (r.flags & S::kLikeFlagDelivery) && r.likes == 12);
    // a receipt carries the whole count (run 20261213-213528: 592 for one order); a plain LIKE stays at kLikeMax
    const LikeMsg big = Msg(0xFFD00002u, 592, S::kLikeFlagGame | S::kLikeFlagDelivery);
    CHECK(S::EncodeLike(3, big, b, sizeof(b)) == S::kScnLikeSize && S::DecodeLike(b, S::kScnLikeSize, r) && r.likes == 592);
    CHECK(S::EncodeLike(3, Msg(5, 592, S::kLikeFlagGame), b, sizeof(b)) == 0);
    Rx d;
    d.max = S::kDeliveryLikeMax;
    Accept(d, big, 1, 0);
    CHECK(d.pending == 592);
    char t[192];
    DeliveryReceiptLine("Sam", 12, t, sizeof(t));
    CHECK(std::strcmp(t, "Sam's game counted 12 Likes for your delivery") == 0);
    DeliveryReceiptLine("", 1, t, sizeof(t));
    CHECK(std::strcmp(t, "The host's game counted 1 Like for your delivery") == 0);
    DeliveryReceiptLine(nullptr, 0, nullptr, 0);  // no buffer: nothing written
}

void TestPopRecord() {
    const PopRecord r = MakePop(1234567, 3, 0x42);
    CHECK(r.before == 1234567 && r.delta == 3 && r.merge == -1 && r.shown == 0x42 && r.item == -1 && r.b1c == 0 && r.member == 0 && r.type6 == 0);
    CHECK(MakePop(-5, 1, 0).before == 0);
    CHECK(CounterOf(10, 32) == 42);
    static_assert(kHudQueueMax == 0x20, "0x143092810's queue");
    std::uint8_t raw[0x20];
    std::memcpy(raw, &r, sizeof(raw));
    CHECK(raw[0x10] == 0xFF && raw[0x13] == 0xFF && raw[0x14] == 0x42 && raw[0x18] == 0xFF && raw[0x08] == 3);
}

}  // namespace

int main() {
    TestGate();
    TestWire();
    TestEntry();
    TestReported();
    TestOutbox();
    TestRx();
    TestPopRecord();
    TestDeliveryReceipt();
    std::printf("like_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
