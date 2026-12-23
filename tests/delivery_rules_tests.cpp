// Her delivery of the host's order cargo, the pure part (native/mod/delivery_rules.hpp; round 43 M9 G67 + G74). No game.
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "delivery_route_rules.hpp"
#include "delivery_rules.hpp"

using namespace st::dlvrules;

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
    CHECK(GateOf(0, true, true, true) == Gate::off_solo);
    CHECK(GateOf(1, true, false, true) == Gate::off_switch);
    CHECK(GateOf(2, false, true, true) == Gate::off_host_save);
    CHECK(GateOf(2, true, true, false) == Gate::off_handover);
    CHECK(GateOf(1, true, true, true) == Gate::on && GateOf(2, true, true, true) == Gate::on);
    CHECK(std::strcmp(GateText(Gate::on), "on") == 0);
}

void TestWire() {
    Req r;
    r.dlv = 0x12345678u, r.sid = 7, r.her_slot = 4242, r.code = 709475486u, r.order = 20, r.point = 0x1234, r.life = 200, r.coat = 100, r.attempt = 3;
    r.flags = kReqDev;
    std::uint8_t b[64];
    const std::size_t n = EncodeReq(r, b, sizeof(b));
    CHECK(n == kReqSize);
    CHECK(st::wcargorules::TypeOf(b, n) == kTypeReq);
    Req q;
    CHECK(DecodeReq(b, n, q));
    CHECK(q.dlv == r.dlv && q.sid == 7 && q.her_slot == 4242 && q.code == r.code && q.order == 20 && q.point == 0x1234 && q.life == 200 && q.coat == 100 &&
          q.attempt == 3 && q.flags == kReqDev);
    CHECK(!DecodeReq(b, n - 1, q));                        // the size is exact
    CHECK(EncodeReq(r, b, kReqSize - 1) == 0);             // the buffer is too small
    Req z = r;
    z.dlv = 0;
    CHECK(EncodeReq(z, b, sizeof(b)) == 0);                // an id is never 0
    z = r, z.sid = 0;
    CHECK(EncodeReq(z, b, sizeof(b)) == 0);
    z = r, z.flags = 2;
    CHECK(EncodeReq(z, b, sizeof(b)) == 0);                // unknown flags
    EncodeReq(r, b, sizeof(b));
    b[6] = 0x80;                                           // unknown flags on the wire
    CHECK(!DecodeReq(b, kReqSize, q));

    Ans a;
    a.verdict = Verdict::completed, a.why = Why::ok, a.dlv = 99, a.sid = 7, a.code = 709475486u, a.order = 20, a.ostate = 4;
    const std::size_t m = EncodeAns(a, b, sizeof(b));
    CHECK(m == kAnsSize);
    CHECK(st::wcargorules::TypeOf(b, m) == kTypeAns);
    Ans c;
    CHECK(DecodeAns(b, m, c));
    CHECK(c.verdict == Verdict::completed && c.why == Why::ok && c.dlv == 99 && c.sid == 7 && c.code == a.code && c.order == 20 && c.ostate == 4);
    CHECK(!DecodeReq(b, m, q));                            // an answer is not a request
    b[6] = 9;                                              // an unknown verdict
    CHECK(!DecodeAns(b, m, c));
    Ans d = a;
    d.dlv = 0;
    CHECK(EncodeAns(d, b, sizeof(b)) == 0);
    // another BAG1 version is not read
    EncodeAns(a, b, sizeof(b));
    b[4] = static_cast<std::uint8_t>(st::wcargorules::kVersion + 1);
    CHECK(!DecodeAns(b, m, c));
    // the last why on the wire
    Ans e = a;
    e.verdict = Verdict::failed, e.why = Why::wants_more;
    CHECK(EncodeAns(e, b, sizeof(b)) == kAnsSize && DecodeAns(b, kAnsSize, c) && c.why == Why::wants_more && !Retry(Why::wants_more));
    e.why = Why::cargo_elsewhere;
    CHECK(EncodeAns(e, b, sizeof(b)) == kAnsSize && DecodeAns(b, kAnsSize, c) && c.why == Why::cargo_elsewhere && !Retry(Why::cargo_elsewhere));
    CHECK(std::strstr(WhyText(Why::cargo_elsewhere), "elsewhere") != nullptr);
    // round 43 review fixes: the three new final whys go on the wire; past the last one is not decoded
    for (Why w : {Why::dev_on_real_save, Why::wrong_point, Why::wrong_order}) {
        e.verdict = Verdict::refused, e.why = w;
        CHECK(EncodeAns(e, b, sizeof(b)) == kAnsSize && DecodeAns(b, kAnsSize, c) && c.why == w && !Retry(w) && Final(c.verdict) && !Consumed(c.verdict));
        CHECK(OnAnswer(nullptr, c) == AnsAct::stale);
    }
    static_assert(kWhyLast == Why::wrong_order, "the last why");
    e.why = Why::wrong_order;
    EncodeAns(e, b, sizeof(b));
    b[7] = static_cast<std::uint8_t>(static_cast<unsigned>(kWhyLast) + 1);  // past the last why: not decoded
    CHECK(!DecodeAns(b, kAnsSize, c));
    e.why = static_cast<Why>(static_cast<unsigned>(kWhyLast) + 1);
    CHECK(EncodeAns(e, b, sizeof(b)) == 0);
}

HostIn Good() {
    HostIn in;
    in.on = true, in.world_ready = true, in.hold_found = true, in.hold_carried = true, in.hold_code = 709475486u, in.req_code = 709475486u, in.hold_order = 20;
    in.piece_read = true, in.info_read = true, in.ostate = 1, in.running = true, in.terminal = true;
    in.req_order = 20, in.req_point = 105, in.order_point = 105;
    return in;
}
void TestDecide() {
    CHECK(DecideDelivery(Good()) == Why::ok);
    HostIn in = Good();
    in.on = false;
    CHECK(DecideDelivery(in) == Why::gate_off);
    in = Good(), in.world_ready = false;
    CHECK(DecideDelivery(in) == Why::not_ready && Retry(Why::not_ready));
    in = Good(), in.busy = true;
    CHECK(DecideDelivery(in) == Why::busy && Retry(Why::busy));
    in = Good(), in.hold_found = false;
    CHECK(DecideDelivery(in) == Why::no_hold && !Retry(Why::no_hold));
    in = Good(), in.hold_carried = false;
    CHECK(DecideDelivery(in) == Why::not_carried);
    in = Good(), in.req_code = 1;
    CHECK(DecideDelivery(in) == Why::wrong_code);
    in = Good(), in.hold_order = 0;
    CHECK(DecideDelivery(in) == Why::not_order);
    in = Good(), in.piece_read = false;
    CHECK(DecideDelivery(in) == Why::piece_gone);
    in = Good(), in.ostate = kOrderCompleted;
    CHECK(DecideDelivery(in) == Why::order_done);
    in = Good(), in.running = false;
    CHECK(DecideDelivery(in) == Why::order_not_running);
    in = Good(), in.info_read = false;
    CHECK(DecideDelivery(in) == Why::order_not_running);
    // a story order whose cargo a scene of its own takes (resource kind 4: Order 2's morphine) is not a terminal delivery
    in = Good(), in.terminal = false;
    CHECK(DecideDelivery(in) == Why::not_terminal && !Retry(Why::not_terminal));

    // round 43 review fix (1): a dev request (no terminal of hers) runs only on a host whose dev tools are on and whose game
    // runs on a sandboxed save; on his real save it is refused first, finally (never retried), whatever else holds
    in = Good(), in.dev = true, in.dev_allowed = true;
    CHECK(DecideDelivery(in) == Why::ok);
    in.dev_allowed = false;
    CHECK(DecideDelivery(in) == Why::dev_on_real_save && !Retry(Why::dev_on_real_save));
    in.world_ready = false, in.busy = true, in.hold_found = false;  // before the retried whys: she does not ask again
    CHECK(DecideDelivery(in) == Why::dev_on_real_save);
    in = Good(), in.dev = false, in.dev_allowed = false;  // a real request needs no dev tools on his side
    CHECK(DecideDelivery(in) == Why::ok);
    in = Good(), in.dev = true, in.dev_allowed = false, in.on = false;  // his gate first
    CHECK(DecideDelivery(in) == Why::gate_off);

    // round 43 review fix (2): her terminal's point must be his order's delivery point (a real request); a dev request names the
    // order's own point (she reads it) and is not checked
    in = Good(), in.req_point = 106;
    CHECK(DecideDelivery(in) == Why::wrong_point && !Retry(Why::wrong_point));
    in.req_point = 0xFFFFFFFFu;
    CHECK(DecideDelivery(in) == Why::wrong_point);
    in = Good(), in.req_point = 106, in.dev = true, in.dev_allowed = true;
    CHECK(DecideDelivery(in) == Why::ok);
    in = Good(), in.req_point = 106, in.terminal = false;  // no delivery point of his order: not a terminal delivery at all
    CHECK(DecideDelivery(in) == Why::not_terminal);
    in = Good(), in.req_point = 106, in.ostate = kOrderCompleted;
    CHECK(DecideDelivery(in) == Why::order_done);
    // ... and her terminal's entry must be the order his piece belongs to (dev or not)
    in = Good(), in.req_order = 21;
    CHECK(DecideDelivery(in) == Why::wrong_order && !Retry(Why::wrong_order));
    in.dev = true, in.dev_allowed = true;
    CHECK(DecideDelivery(in) == Why::wrong_order);
    in = Good(), in.req_order = 0;
    CHECK(DecideDelivery(in) == Why::wrong_order);
    in = Good(), in.req_order = 21, in.hold_order = 0;  // no order on his piece: that first
    CHECK(DecideDelivery(in) == Why::not_order);
    for (Why w : {Why::dev_on_real_save, Why::wrong_point, Why::wrong_order}) CHECK(std::strcmp(WhyText(w), "?") != 0);
}

// Her detour takes an entry out only for its own order's proxy; another order's entry keeps its delivery (the proxy deselected).
void TestEntryAct() {
    CHECK(EntryActFor(60, 60) == EntryAct::take_out);
    CHECK(EntryActFor(61, 60) == EntryAct::deselect);
    CHECK(EntryActFor(60ull | (1ull << 40), 60) == EntryAct::deselect);
    CHECK(EntryActFor(0, 0) == EntryAct::deselect);  // a proxy without an order is never taken out with an entry
    CHECK(EntryActFor(60, 0) == EntryAct::deselect);
}

// Exactly once per delivery id: a resend is answered from the record, never run again.
void TestLedger() {
    Ledger l;
    Record* r = nullptr;
    CHECK(l.Check(100, 7, 709475486u, 20, 0, &r) == LedgerAct::run && r && r->dlv == 100 && r->verdict == Verdict::accepted);
    r->verdict = Verdict::completed;
    Record* again = nullptr;
    CHECK(l.Check(100, 7, 709475486u, 20, 10, &again) == LedgerAct::answer_again && again == r && again->verdict == Verdict::completed);
    CHECK(l.Check(100, 7, 709475486u, 20, 20, &again) == LedgerAct::answer_again);
    CHECK(l.runs == 1 && l.again == 2);
    // a running record answers "accepted" again (the job is not run twice)
    Record* r2 = nullptr;
    CHECK(l.Check(101, 8, 1, 20, 30, &r2) == LedgerAct::run && r2 != r);
    CHECK(l.Check(101, 8, 1, 20, 31, &again) == LedgerAct::answer_again && again == r2 && again->verdict == Verdict::accepted);
    r2->verdict = Verdict::refused;
    // the ring: 40 more ids; the running one is never overwritten
    Record* run = nullptr;
    l.Check(200, 9, 1, 20, 40, &run);
    for (std::uint32_t i = 0; i < 40; ++i) {
        Record* x = nullptr;
        CHECK(l.Check(300 + i, 9, 1, 20, 50 + i, &x) == LedgerAct::run);
        x->verdict = Verdict::refused;
    }
    CHECK(l.Find(200) == run && run->verdict == Verdict::accepted);
    CHECK(l.Find(339) != nullptr);
    CHECK(l.Find(0) == nullptr);
    CHECK(l.Count(Verdict::accepted) == 1);
}

void TestWatch() {
    Why w = Why::ok;
    CHECK(WatchStep(1000, 0, true, 1, &w) == Verdict::accepted);
    CHECK(WatchStep(1000, 0, true, kOrderCompleted, &w) == Verdict::completed && w == Why::ok);
    CHECK(WatchStep(kWatchMs, 0, true, 1, &w) == Verdict::delivered && w == Why::watch_timeout);
    CHECK(WatchStep(kWatchMs - 1, 0, false, 0, &w) == Verdict::accepted);
    CHECK(Final(Verdict::completed) && Final(Verdict::refused) && !Final(Verdict::accepted));
    CHECK(Consumed(Verdict::completed) && Consumed(Verdict::delivered) && !Consumed(Verdict::failed) && !Consumed(Verdict::refused));
}

void TestPending() {
    Pendings ps;
    Pending* p = ps.New();
    CHECK(p != nullptr);
    p->st = PendState::asking, p->req.dlv = 5, p->req.sid = 7, p->req.code = 709475486u;
    CHECK(ps.Find(5) == p && ps.BySid(7) == p && ps.Active() == 1);
    CHECK(StepPending(*p, true, 1000) == PendAct::send && p->sent == 1 && p->req.attempt == 1);
    CHECK(StepPending(*p, true, 1500) == PendAct::none);
    CHECK(StepPending(*p, true, 1000 + kResendMs) == PendAct::send && p->sent == 2);
    // the link is down: nothing sent, the wait does not count
    const double waited = p->waited;
    CHECK(StepPending(*p, false, 60000) == PendAct::none && p->waited == waited);
    CHECK(StepPending(*p, false, 200000) == PendAct::none);
    // back: sent again at once (the last send is long ago), and the down time did not count toward giving up
    CHECK(StepPending(*p, true, 200001) == PendAct::send);
    CHECK(p->waited < kGiveUpMs);
    // accepted: asked again every kAskMs
    Ans a;
    a.verdict = Verdict::accepted, a.dlv = 5, a.sid = 7;
    CHECK(OnAnswer(p, a) == AnsAct::wait && p->st == PendState::accepted);
    CHECK(StepPending(*p, true, 200001 + kResendMs) == PendAct::none);
    CHECK(StepPending(*p, true, 200001 + kAskMs) == PendAct::send);
    // final answers
    a.verdict = Verdict::completed;
    CHECK(OnAnswer(p, a) == AnsAct::remove_proxy);
    a.verdict = Verdict::delivered;
    CHECK(OnAnswer(p, a) == AnsAct::remove_proxy);
    a.verdict = Verdict::failed;
    CHECK(OnAnswer(p, a) == AnsAct::keep_proxy);
    a.verdict = Verdict::refused, a.why = Why::no_hold;
    CHECK(OnAnswer(p, a) == AnsAct::keep_proxy);
    a.why = Why::busy;
    CHECK(OnAnswer(p, a) == AnsAct::retry);
    a.sid = 8;  // not this delivery's piece
    CHECK(OnAnswer(p, a) == AnsAct::stale);
    CHECK(OnAnswer(nullptr, a) == AnsAct::stale);
    // give up after kGiveUpMs of link time
    Pending q;
    q.st = PendState::asking, q.req.dlv = 6, q.req.sid = 9;
    double t = 0;
    PendAct last = PendAct::none;
    for (int i = 0; i < 200 && last != PendAct::give_up; ++i) last = StepPending(q, true, t += 1000);
    CHECK(last == PendAct::give_up && q.waited >= kGiveUpMs);
    // r15 B3 (F11): an accepted delivery is the host's to end: never given up
    Pending acc;
    acc.st = PendState::accepted, acc.req.dlv = 7, acc.req.sid = 10;
    t = 0, last = PendAct::none;
    for (int i = 0; i < 400; ++i)
        if (StepPending(acc, true, t += 1000) == PendAct::give_up) last = PendAct::give_up;
    CHECK(last != PendAct::give_up && acc.waited >= 2 * kGiveUpMs);
    // ... and a consuming answer with no delivery waiting still removes her proxy of that sid (remove_stale)
    Ans late;
    late.verdict = Verdict::completed, late.dlv = 6, late.sid = 9;
    CHECK(OnAnswer(nullptr, late) == AnsAct::remove_stale);
    late.verdict = Verdict::delivered;
    CHECK(OnAnswer(nullptr, late) == AnsAct::remove_stale);
    late.verdict = Verdict::failed;
    CHECK(OnAnswer(nullptr, late) == AnsAct::stale);
    late.verdict = Verdict::completed, late.sid = 0;
    CHECK(OnAnswer(nullptr, late) == AnsAct::stale);
    // at most kMaxPending at once (New hands out a free one; the caller marks it)
    Pendings full;
    unsigned made = 0;
    for (Pending* x = full.New(); x; x = full.New()) x->st = PendState::asking, ++made;
    CHECK(made == kMaxPending && full.Active() == kMaxPending && full.New() == nullptr);
}

void TestIds() {
    std::uint32_t c = 0;
    const std::uint32_t a = NextId(1234, c), b = NextId(1234, c);
    CHECK(a != 0 && b != 0 && a != b && c == 2);
    std::uint32_t c2 = 0xFFFFFFFFu;  // wraps past 0: never 0
    const std::uint32_t z = NextId(0x5A17D000u, c2);
    CHECK(z != 0);
}

void TestLines() {
    char b[160];
    DeliveredLine("Fragile", "Sam", b, sizeof(b));
    CHECK(std::strcmp(b, "Fragile delivered the cargo for Sam's order") == 0);
    DeliveredLine("", nullptr, b, sizeof(b));
    CHECK(std::strcmp(b, "The guest delivered the cargo for the host's order") == 0);
    SentLine("Sam", b, sizeof(b));
    CHECK(std::strcmp(b, "Sam's game delivers this cargo") == 0);
    DeliveredLine("Fragile", "Sam", b, sizeof(b), 12);  // round 50: the count his game's completion counted
    CHECK(std::strcmp(b, "Fragile delivered the cargo for Sam's order: 12 Likes") == 0);
    DeliveredLine("Fragile", "Sam", b, sizeof(b), 1);
    CHECK(std::strcmp(b, "Fragile delivered the cargo for Sam's order: 1 Like") == 0);
    DeliveredLine("Fragile", "Sam", b, sizeof(b), 0);
    CHECK(std::strcmp(b, "Fragile delivered the cargo for Sam's order") == 0);
    RefusedLine(nullptr, b, sizeof(b));
    CHECK(std::strcmp(b, "The host's game did not take the delivery: you keep the cargo") == 0);
    CHECK(std::strcmp(WhyText(Why::not_terminal), "?") != 0 && std::strcmp(WhyText(Why::watch_timeout), "?") != 0 && std::strcmp(VerdictText(Verdict::failed), "?") != 0);
}
}  // namespace

// Round 50 (r14): the Likes his game's completion counted: the record decides, the counter's growth checks.
void TestAwardedLikes() {
    // r16 fixer: a lost job's counter growth past what one lost piece earns shows no count
    CHECK(LostLikesShown(60) == 60 && LostLikesShown(kLostLikesMax) == kLostLikesMax && LostLikesShown(kLostLikesMax + 1) == 0);
    CHECK(LostLikesShown(0) == 0 && LostLikesShown(-5) == 0);
    const std::int32_t ev[12] = {5, 7, 0, 3, 1, 1, 1, 1, 1, 1, 99, 99};
    CHECK(EvalLikes(ev, 4) == 15 && EvalLikes(ev, 12) == 21 && EvalLikes(nullptr, 3) == 0 && EvalLikes(ev, 0) == 0);  // at most kEvalMax entries
    static_assert(kRecEval + kEvalCountAt == 0x1C8 && kEvalStride == 0x20 && kEvalLikesAt == 8, "the result record's evaluation copy");
    LikesSeen s;
    LikesFrom f = LikesFrom::record;
    bool agree = false;
    CHECK(AwardedLikes(s, &f, &agree) == 0 && f == LikesFrom::none && agree);
    s.counter_ok = true, s.before = 1000, s.after = 1042;
    CHECK(AwardedLikes(s, &f, &agree) == 42 && f == LikesFrom::counter && agree);
    s.record_ok = true, s.record = 42;
    CHECK(AwardedLikes(s, &f, &agree) == 42 && f == LikesFrom::record && agree);
    s.after = 1050;  // a like of another source in the same frames: the record decides, the mismatch is reported
    CHECK(AwardedLikes(s, &f, &agree) == 42 && f == LikesFrom::record && !agree);
    s.record = -3;  // never a negative count shown
    CHECK(AwardedLikes(s, &f, nullptr) == 0);
    s.record_ok = false, s.after = 990;
    CHECK(AwardedLikes(s, &f, nullptr) == 0 && f == LikesFrom::counter);
    CHECK(std::strcmp(LikesFromText(LikesFrom::record), LikesFromText(LikesFrom::counter)) != 0);
    // r16 (B3): a record count past kRecordLikesMax (a lost-cargo completion's record of another layout): the counter decides
    LikesSeen b;
    b.counter_ok = true, b.before = 476762, b.after = 476822, b.record_ok = true, b.record = 6124726100831ll;
    CHECK(AwardedLikes(b, &f, &agree) == 60 && f == LikesFrom::counter_bad_record && !agree);
    b.counter_ok = false;  // nothing better read: the record as before
    CHECK(AwardedLikes(b, &f, nullptr) == 6124726100831ll && f == LikesFrom::record);
    b.counter_ok = true, b.record = kRecordLikesMax;
    CHECK(AwardedLikes(b, &f, nullptr) == kRecordLikesMax && f == LikesFrom::record);
    CHECK(std::strlen(LikesFromText(LikesFrom::counter_bad_record)) > 0);
}

// Round 50 (r14): deliverable_notice: one line per arrival and order; hysteresis; the slot table; the line.
void TestNotices() {
    Notices ns;
    NoticeSlot* a = ns.Get(60);
    CHECK(a && a->order == 60 && !a->inside);
    CHECK(ns.Get(60) == a);  // the same order: the same slot
    CHECK(!NoticeStep(*a, -1));            // the point not read: nothing
    CHECK(!NoticeStep(*a, kNoticeInM + 1));  // not there yet
    CHECK(NoticeStep(*a, kNoticeInM));     // arrived: post once
    CHECK(!NoticeStep(*a, 1.0));           // still there: not again
    CHECK(!NoticeStep(*a, kNoticeOutM));   // between in and out: still the same arrival
    CHECK(a->inside);
    CHECK(!NoticeStep(*a, kNoticeOutM + 1));  // left
    CHECK(!a->inside);
    CHECK(NoticeStep(*a, 5.0));            // the next arrival posts again
    // r14 fixer: a line the shared limit refused is tried again on the next tick while still there
    CHECK(NoticeNotPosted(*a));            // the first refusal of this arrival: logged
    CHECK(!a->inside && a->waiting);
    CHECK(NoticeStep(*a, 5.0));            // the next tick: posts again
    CHECK(!NoticeNotPosted(*a));           // refused again: not logged again
    CHECK(NoticeStep(*a, 5.0));
    NoticePosted(*a);                      // queued this time
    CHECK(a->inside && !a->waiting);
    CHECK(!NoticeStep(*a, 5.0));           // posted once for this arrival
    for (std::uint32_t o = 1; o < kNoticeMax; ++o) CHECK(ns.Get(100 + o) != nullptr);
    CHECK(ns.Get(999) == nullptr);  // full
    ns.Clear();
    CHECK(ns.Get(999) != nullptr);
    char line[200];
    NoticeLine(false, "Taylor", "Rare Metal Delivery: Distribution Center West of Capital Knot City", 6, line, sizeof(line));
    CHECK(std::strcmp(line, "Taylor carries cargo for this facility: Rare Metal Delivery: Distribution Center West of Capital Knot City (6)") == 0);
    NoticeLine(true, "Sam", "Order", 1, line, sizeof(line));
    CHECK(std::strcmp(line, "Sam carries your cargo for this facility: Order") == 0);
    NoticeLine(true, "", nullptr, 1, line, sizeof(line));
    CHECK(std::strcmp(line, "The guest carries your cargo for this facility: an order") == 0);
    NoticeLine(false, nullptr, "X", 2, line, sizeof(line));
    CHECK(std::strcmp(line, "The host carries cargo for this facility: X (2)") == 0);
    char tiny[8];
    NoticeLine(false, "Taylor", "X", 1, tiny, sizeof(tiny));
    CHECK(std::strlen(tiny) == 7);  // cut, terminated
}

// r15 B3: her whole entry as one delivery (DLV2 / its answer), the host's join, her detour's entry decision, the lines.
void TestGroups() {
    static_assert(kMaxPending == 8 && kGroupMax == 32 && kTypeDlv2 == 21 && kTypeDlv2Ans == 22 && kTypeOreq == 23 && kTypeOans == 24, "r15 B3 allocations");
    static_assert(kDlv2Max == 28 + 8 * 32 && kDlv2AnsSize == 20 && kWhyLast2 == Why::kind_off, "the DLV2 sizes");
    Dlv2 r;
    r.kind = Kind2::his_order, r.dlv = 0xABCD0001u, r.point = 105, r.key = 0x400000000000003Cull, r.flags = kDlv2Full | (3u << 8) | Dlv2::kDlv2Dev, r.n = 3;
    r.p[0] = GPiece{7, 4242, 1366003053u};
    r.p[1] = GPiece{8, 4243, 1366003053u};
    r.p[2] = GPiece{0, 100, 1366003053u};  // her own copy (F10)
    std::uint8_t b[kDlv2Max + 8];
    const std::size_t n = EncodeDlv2(r, b, sizeof(b));
    CHECK(n == kDlv2Head + 3 * kDlv2Piece && b[5] == kTypeDlv2 && b[6] == 1 && b[7] == 3);
    Dlv2 d;
    CHECK(DecodeDlv2(b, n, d) && d.dlv == r.dlv && d.point == 105 && d.key == r.key && d.n == 3 && d.Attempt() == 3 && d.Dev() && d.Proxies() == 2);
    CHECK(d.p[0].sid == 7 && d.p[1].slot == 4243 && d.p[2].sid == 0 && d.p[2].code == 1366003053u);
    CHECK(!DecodeDlv2(b, n - 1, d) && !DecodeDlv2(b, n + 8, d));  // the size says n pieces
    Dlv2 bad = r;
    bad.n = 0;
    CHECK(EncodeDlv2(bad, b, sizeof(b)) == 0);
    bad = r, bad.key = 0;
    CHECK(EncodeDlv2(bad, b, sizeof(b)) == 0);
    bad = r, bad.flags = 0x20000;
    CHECK(EncodeDlv2(bad, b, sizeof(b)) == 0);
    bad = r, bad.p[1].code = 0;
    CHECK(EncodeDlv2(bad, b, sizeof(b)) == 0);
    bad = r, bad.n = kGroupMax + 1;
    CHECK(EncodeDlv2(bad, b, sizeof(b)) == 0);
    CHECK(EncodeDlv2(r, b, 20) == 0);  // too small
    bad = r, bad.kind = static_cast<Kind2>(4);
    CHECK(EncodeDlv2(bad, b, sizeof(b)) == 0);
    // the answer
    Dlv2Ans a;
    a.verdict = Verdict2::completed, a.why = Why::ok, a.dlv = r.dlv, a.order = 60, a.likes = 312, a.done = 6;
    std::uint8_t ab[kDlv2AnsSize];
    CHECK(EncodeDlv2Ans(a, ab, sizeof(ab)) == kDlv2AnsSize);
    Dlv2Ans c;
    CHECK(DecodeDlv2Ans(ab, kDlv2AnsSize, c) && c.verdict == Verdict2::completed && c.dlv == r.dlv && c.order == 60 && c.likes == 312 && c.done == 6);
    CHECK(!DecodeDlv2Ans(ab, kDlv2AnsSize - 1, c));
    ab[7] = static_cast<std::uint8_t>(kWhyLast2) + 1;
    CHECK(!DecodeDlv2Ans(ab, kDlv2AnsSize, c));
    a.why = Why::carries_rest, a.verdict = Verdict2::refused;
    CHECK(EncodeDlv2Ans(a, ab, sizeof(ab)) == kDlv2AnsSize && DecodeDlv2Ans(ab, kDlv2AnsSize, c) && c.why == Why::carries_rest);
    CHECK(Verdict2Of(Verdict::delivered) == Verdict2::completed && Verdict2Of(Verdict::failed) == Verdict2::refused && Verdict2Of(Verdict::accepted) == Verdict2::accepted);
    // a DLV1 answer never carries the r15 whys (an older guest drops them)
    CHECK(WhyForDlv1(Why::job_timeout) == Why::not_taken && WhyForDlv1(Why::carries_rest) == Why::wants_more && WhyForDlv1(Why::kind_off) == Why::not_order);
    CHECK(WhyForDlv1(Why::busy) == Why::busy && static_cast<unsigned>(WhyForDlv1(Why::job_timeout)) <= static_cast<unsigned>(kWhyLast));
}

void TestJoin() {
    JoinIn in;
    CHECK(DecideJoin(in) == Why::no_hold);  // no proxy of his in it
    in.listed = 3, in.listed_ok = 2;
    CHECK(DecideJoin(in) == Why::no_hold);  // one of hers no longer matches his hold
    in.listed_ok = 3;
    CHECK(DecideJoin(in) == Why::ok);  // every piece of the order is hers: delivered
    JoinIn g = in;
    g.ground = 1;
    CHECK(DecideJoin(g) == Why::cargo_elsewhere);  // one left on his ground
    g = in, g.held_unlisted = 1;
    CHECK(DecideJoin(g) == Why::cargo_elsewhere);  // one she left elsewhere in her world
    g = in, g.other = 2;
    CHECK(DecideJoin(g) == Why::cargo_elsewhere);
    g = in, g.on_sam = 3;
    CHECK(DecideJoin(g) == Why::carries_rest);  // he carries the rest away from the point
    g.sam_near = true;
    CHECK(DecideJoin(g) == Why::ok);  // both at the terminal: joined
    g.ground = 1;
    CHECK(DecideJoin(g) == Why::cargo_elsewhere);  // elsewhere wins over the join
    GroupIn gi;
    CHECK(DecideGroup(gi) == Why::gate_off);
    gi.on = true, gi.kind = Kind2::lost;
    CHECK(DecideGroup(gi) == Why::kind_off);
    gi.kind = Kind2::his_order, gi.dev = true;
    CHECK(DecideGroup(gi) == Why::dev_on_real_save);
    gi.dev_allowed = true;
    CHECK(DecideGroup(gi) == Why::not_ready);
    gi.world_ready = true, gi.busy = true;
    CHECK(DecideGroup(gi) == Why::busy && Retry2(Why::busy) && Retry2(Why::not_ready) && !Retry2(Why::carries_rest));
    gi.busy = false;
    CHECK(DecideGroup(gi) == Why::order_not_running);
    gi.info_read = true, gi.ostate = kOrderCompleted;
    CHECK(DecideGroup(gi) == Why::order_done);
    gi.ostate = 0;
    CHECK(DecideGroup(gi) == Why::order_not_running);
    gi.running = true;
    CHECK(DecideGroup(gi) == Why::not_terminal);
    gi.terminal = true, gi.req_point = 104, gi.order_point = 105;
    CHECK(DecideGroup(gi) == Why::ok);  // a dev op's request runs at the order's point
    gi.dev = false;
    CHECK(DecideGroup(gi) == Why::wrong_point);
    gi.req_point = 105;
    CHECK(DecideGroup(gi) == Why::ok);
}

void TestEntryDecide() {
    EntryIn in;
    CHECK(DecideEntry(in) == EntryDo::leave);  // not selected
    in.selected = true;
    CHECK(DecideEntry(in) == EntryDo::leave);  // nothing of his: her own delivery
    in.proxies_own = 2;
    CHECK(DecideEntry(in) == EntryDo::per_proxy);  // an older host: one DLV1 per proxy
    in.group = true;
    CHECK(DecideEntry(in) == EntryDo::group);
    EntryIn l;
    l.selected = true, l.held = 1;
    CHECK(DecideEntry(l) == EntryDo::leave);  // delivery_lost=0: as before
    l.lost_mode = 2;
    CHECK(DecideEntry(l) == EntryDo::sandbox_lost);
    l.online = true;
    CHECK(DecideEntry(l) == EntryDo::refuse_lost);
    EntryIn k;
    k.selected = true, k.locked = true;
    CHECK(DecideEntry(k) == EntryDo::deselect_lock);
    k.proxies_own = 1, k.group = true;
    CHECK(DecideEntry(k) == EntryDo::group);  // his order: his game's lock decides
    CHECK(IsLostKey(0x2000000000123456ull) && !IsLostKey(0x400000000000003Cull) && !IsLostKey(60));
    CHECK(std::strlen(EntryDoText(EntryDo::refuse_lost)) > 0);
}

void TestGroupPending() {
    GPendings gs;
    GPending* p = gs.New();
    CHECK(p != nullptr);
    p->st = PendState::asking, p->req.dlv = 11, p->req.key = 60, p->req.n = 2, p->req.p[0] = GPiece{7, 1, 5}, p->req.p[1] = GPiece{0, 2, 5};
    CHECK(gs.Find(11) == p && gs.Active() == 1);
    CHECK(StepGroup(*p, true, 1000) == PendAct::send && p->sent == 1 && p->req.Attempt() == 1);
    CHECK(StepGroup(*p, true, 1500) == PendAct::none && StepGroup(*p, true, 1000 + kResendMs) == PendAct::send);
    // the same order or the same sid again: not asked twice
    Dlv2 q;
    q.key = 61, q.n = 1, q.p[0] = GPiece{7, 1, 5};
    CHECK(gs.Overlap(q) == p);
    q.key = 60, q.p[0] = GPiece{9, 3, 5};
    CHECK(gs.Overlap(q) == p);
    q.key = 62, q.p[0] = GPiece{0, 2, 5};  // her own copies never overlap by sid
    CHECK(gs.Overlap(q) == nullptr);
    // accepted: never given up (F11), asked every kAskMs
    Dlv2Ans acc;
    acc.verdict = Verdict2::accepted, acc.dlv = 11;
    CHECK(OnGroupAnswer(p, false, acc) == GAnsAct::wait && p->st == PendState::accepted);
    double t = 1000 + kResendMs;
    bool gave = false;
    for (int i = 0; i < 100; ++i) t += 5000, gave = gave || StepGroup(*p, true, t) == PendAct::give_up;
    CHECK(!gave);
    // a busy host: asked again
    GPending* r = gs.New();
    r->st = PendState::asking, r->req.dlv = 12, r->req.key = 70, r->req.n = 1, r->req.p[0] = GPiece{8, 3, 6};
    Dlv2Ans busy;
    busy.verdict = Verdict2::refused, busy.why = Why::busy, busy.dlv = 12;
    CHECK(OnGroupAnswer(r, false, busy) == GAnsAct::retry);
    busy.why = Why::cargo_elsewhere;
    CHECK(OnGroupAnswer(r, false, busy) == GAnsAct::keep);
    // asking: given up after kGiveUpMs of link time; a late "completed" still removes
    double u = 0;
    PendAct last = PendAct::none;
    for (int i = 0; i < 200 && last != PendAct::give_up; ++i) u += 1000, last = StepGroup(*r, true, u);
    CHECK(last == PendAct::give_up);
    gs.GiveUp(*r);
    CHECK(gs.given_up == 1 && gs.Find(12) == nullptr && gs.GaveUp(12) != nullptr && gs.GaveUp(12)->p[0].sid == 8);
    Dlv2Ans done;
    done.verdict = Verdict2::completed, done.dlv = 12;
    CHECK(OnGroupAnswer(nullptr, gs.GaveUp(12) != nullptr, done) == GAnsAct::remove_late);
    gs.ForgetGaveUp(12);
    CHECK(gs.GaveUp(12) == nullptr && OnGroupAnswer(nullptr, false, done) == GAnsAct::stale);
    done.dlv = 11;
    CHECK(OnGroupAnswer(p, false, done) == GAnsAct::remove);
    // the link down: no wait counted
    GPending w;
    w.st = PendState::asking, w.req.dlv = 13, w.req.key = 1, w.req.n = 1, w.req.p[0] = GPiece{1, 1, 1};
    CHECK(StepGroup(w, false, 1000) == PendAct::none && StepGroup(w, false, 500000) == PendAct::none && w.waited == 0);
    // at most kMaxPending
    GPendings full;
    unsigned made = 0;
    while (GPending* x = full.New()) x->st = PendState::asking, ++made;
    CHECK(made == kMaxPending && full.Active() == kMaxPending);
}

void TestGroupLines() {
    char line[200];
    CHECK(ReasonOf(Why::carries_rest) == Reason::carries_rest && ReasonOf(Why::cargo_elsewhere) == Reason::needs_all && ReasonOf(Why::wants_more) == Reason::needs_all);
    CHECK(ReasonOf(Why::not_terminal) == Reason::story_scene && ReasonOf(Why::wrong_point) == Reason::destination && ReasonOf(Why::not_ready) == Reason::not_in_world);
    CHECK(ReasonOf(Why::ok) == Reason::none && ReasonOf(Why::job_timeout) == Reason::refused);
    ReasonLine(Reason::carries_rest, "Taylor", line, sizeof(line));
    CHECK(std::strcmp(line, "Taylor carries the rest of this order: deliver it together at the terminal") == 0);
    ReasonLine(Reason::needs_all, "Taylor", line, sizeof(line));
    CHECK(std::strcmp(line, "Taylor's order needs all its cargo delivered together") == 0);
    ReasonLine(Reason::story_scene, "Taylor", line, sizeof(line));
    CHECK(std::strcmp(line, "This order is delivered in a story scene: Taylor delivers it") == 0);
    ReasonLine(Reason::destination, "Taylor", line, sizeof(line));
    CHECK(std::strcmp(line, "Deliver this at the order's destination") == 0);
    ReasonLine(Reason::not_in_world, "", line, sizeof(line));
    CHECK(std::strcmp(line, "The host isn't in the world right now") == 0);
    ReasonLine(Reason::lost_host, "Taylor", line, sizeof(line));
    CHECK(std::strcmp(line, "Taylor delivers this lost cargo") == 0);
    ReasonLine(Reason::lock, "Taylor", line, sizeof(line));
    CHECK(std::strcmp(line, "Taylor leads the story: Taylor delivers this order") == 0);
    ReasonLine(Reason::none, "Taylor", line, sizeof(line));
    CHECK(line[0] == 0);
    OrderHintLine("Taylor", "Rare Metal Delivery: Distribution Center West of Capital Knot City", line, sizeof(line));
    CHECK(std::strcmp(line, "Taylor's order: deliver it at Distribution Center West of Capital Knot City") == 0);
    OrderHintLine("Taylor", "", line, sizeof(line));
    CHECK(std::strcmp(line, "Taylor's order: deliver it at its destination") == 0);
    OrderHintLine(nullptr, "Somewhere", line, sizeof(line));
    CHECK(std::strcmp(line, "The host's order: deliver it at Somewhere") == 0);
    Hints h;
    CHECK(h.First(60) && !h.First(60) && !h.First(0) && h.Has(60));
    for (unsigned i = 0; i < kHintMax; ++i) h.Add(100 + i);
    CHECK(!h.Has(60) && h.Has(100 + kHintMax - 1));  // a full list forgets the oldest
    // F9: the tag
    CHECK(DecideTag(true, false, -1, false) == TagDo::no_cargo_slot && DecideTag(false, true, -1, false) == TagDo::unread);
    CHECK(DecideTag(true, true, -1, false) == TagDo::tag && DecideTag(true, true, 12, false) == TagDo::clear_other_then_tag &&
          DecideTag(true, true, 12, true) == TagDo::wait_other_on_sam);
}

// r16 (B3, delivery_lost=3): his game delivers his held piece for her sandbox delivery.
void TestLostMode3() {
    EntryIn l;
    l.selected = true, l.held = 1, l.lost_mode = 3;
    CHECK(DecideEntry(l) == EntryDo::sandbox_lost);  // her side: as mode 2
    l.online = true;
    CHECK(DecideEntry(l) == EntryDo::refuse_lost);
    CHECK(LostModeOk(0) && LostModeOk(2) && LostModeOk(3) && !LostModeOk(1) && !LostModeOk(4) && !LostModeOk(-1));
}
void TestLostPieceCheck() {
    LostPieceIn in;
    CHECK(LostPieceCheck(in) == LostWhy::not_read);
    in.read = true, in.use = true, in.code = 0x1929C0AE, in.want_code = 0x1929C0AE, in.flags = kBagLost | 0x301, in.cid = 0x200000000098EDACull;
    CHECK(LostPieceCheck(in) == LostWhy::ok);
    LostPieceIn x = in;
    x.want_code = 5;
    CHECK(LostPieceCheck(x) == LostWhy::other_code);
    x = in, x.use = false;
    CHECK(LostPieceCheck(x) == LostWhy::other_code);
    x = in, x.flags |= kBagTaken;
    CHECK(LostPieceCheck(x) == LostWhy::delivered);
    x = in, x.flags |= kBagOnline;
    CHECK(LostPieceCheck(x) == LostWhy::online);  // another player's online lost cargo: never run (server writes)
    x = in, x.flags |= kBagOnlineLike;
    CHECK(LostPieceCheck(x) == LostWhy::online_like);
    x = in, x.flags &= ~kBagLost;
    CHECK(LostPieceCheck(x) == LostWhy::not_lost);
    x = in, x.cid = 0xFFFFFE0000000254ull;
    CHECK(LostPieceCheck(x) == LostWhy::not_lost_id);
    x = in, x.type = kBagType600;
    CHECK(LostPieceCheck(x) == LostWhy::type600);
    x = in, x.mission = 0x400000000000003Cull;
    CHECK(LostPieceCheck(x) == LostWhy::other_order);
    x = in, x.mission = in.cid;
    CHECK(LostPieceCheck(x) == LostWhy::ok);  // his order made already: run it
    // C17 (static read of 0x1433AF510): the handler makes the order only when +0xB0 is 0; a second call makes no second order
    CHECK(LostNeedsOrder(0) && !LostNeedsOrder(in.cid));
    CHECK(LostOrderMade(in.cid, in.cid) && !LostOrderMade(0, in.cid) && !LostOrderMade(5, in.cid) && !LostOrderMade(0, 0));
    for (int w = 0; w <= static_cast<int>(LostWhy::off); ++w) CHECK(std::strlen(LostWhyText(static_cast<LostWhy>(w))) > 1);
}
void TestLostSteps() {
    CHECK(LostOrderNext(true, true, true, 0) == LostOrderStep::run);
    CHECK(LostOrderNext(true, false, true, 100) == LostOrderStep::wait);  // made, not running yet (the mission update runs next frame)
    CHECK(LostOrderNext(true, true, false, 100) == LostOrderStep::wait);
    CHECK(LostOrderNext(false, false, false, kLostOrderWaitMs) == LostOrderStep::give_up);
    CHECK(LostEndOf(false) == LostEnd::show && LostEndOf(true) == LostEnd::delivered);  // taken: never shown (C5b)
    CHECK(LostGateOf(true, true, false, false) == LostGate::timeout);
    CHECK(LostGateOf(false, false, false, false) == LostGate::wait_world);
    CHECK(LostGateOf(false, true, true, true) == LostGate::wait_slot);
    CHECK(LostGateOf(false, true, false, true) == LostGate::wait_lists);  // C4: his own terminal open: the job waits (the hold pinned)
    CHECK(LostGateOf(false, true, false, false) == LostGate::run);
    CHECK(LostWatchOf(1000, 0, true, kOrderCompleted) == LostWatch::completed);
    CHECK(LostWatchOf(1000, 0, false, 0) == LostWatch::wait);
    CHECK(LostWatchOf(kLostGoneMs, 0, false, 0) == LostWatch::gone);
    CHECK(LostWatchOf(kWatchMs, 0, true, 2) == LostWatch::timeout);
    CHECK(LostWatchOf(1000, 0, true, 2) == LostWatch::wait);
}
void TestLostQueue() {
    LostQueue q;
    LostJob j;
    j.gone = 0x101, j.sid = 8, j.code = 0x1929C0AE, j.t_gone = 1000;
    CHECK(q.Admit(j, 0) == LostAdmit::queued && q.n == 1);
    CHECK(q.Admit(j, 0) == LostAdmit::duplicate);  // C6: her GONE re-sent until he answers
    LostJob k = j;
    k.gone = 0x102;
    CHECK(q.Admit(k, 0) == LostAdmit::duplicate);  // the same hold (sid) queued already
    LostJob out;
    CHECK(q.Pop(&out) && out.gone == 0x101 && q.n == 0);
    CHECK(q.Admit(j, 0) == LostAdmit::duplicate);  // seen: never a second job, even after its run
    CHECK(q.Admit(k, 8) == LostAdmit::duplicate);  // its sid runs now
    k.sid = 9;
    CHECK(q.Admit(k, 8) == LostAdmit::queued);
    for (unsigned i = 0; i < kLostQueue + 2; ++i) {
        LostJob m;
        m.gone = 0x200 + i, m.sid = static_cast<std::uint16_t>(100 + i);
        q.Admit(m, 0);
    }
    CHECK(q.n == kLostQueue && q.fulls == 3);
    CHECK(!q.Expired(j, 1000 + kJobMs - 1) && q.Expired(j, 1000 + kJobMs));
    CHECK(q.Pop(&out) && out.gone == 0x102);  // FIFO
    LostQueue e;
    CHECK(!e.Pop(&out));
    LostJob z;  // a GONE id 0 is never "seen"
    z.sid = 1;
    CHECK(!e.Seen(0));
}
void TestLostLines() {
    char b[200];
    LostDeliveredLine("Fragile", "Sam", 12, b, sizeof(b));
    CHECK(std::strcmp(b, "Fragile delivered lost cargo for Sam: 12 Likes") == 0);
    LostDeliveredLine("Fragile", "Sam", 1, b, sizeof(b));
    CHECK(std::strcmp(b, "Fragile delivered lost cargo for Sam: 1 Like") == 0);
    LostDeliveredLine("", nullptr, -1, b, sizeof(b));
    CHECK(std::strcmp(b, "The guest delivered lost cargo for the host") == 0);
    LostNotCountedLine("Fragile", b, sizeof(b));
    CHECK(std::strstr(b, "Fragile delivered lost cargo in their game") == b && std::strstr(b, "it lies where it was"));
    LostGivenLine("Sam", b, sizeof(b));
    CHECK(std::strcmp(b, "Put it down for Sam to deliver") == 0);
}

// r23: his results list keeps every record but the lost jobs' own
void TestLostRecord() {
    const unsigned long long lost = 0x20000000009896A8ull;
    LostRecordKeys k;
    CHECK(!k.Any() && !k.Take(true, lost));  // no lost job runs: his own lost-cargo delivery
    CHECK(!k.Take(true, 0) && !k.Has(0));
    k.Arm(lost), k.Arm(lost);
    CHECK(k.Any() && k.Has(lost));
    CHECK(!k.Take(true, lost + 1));  // his own, while hers runs
    CHECK(!k.Take(true, 800));       // a story order
    CHECK(!k.Take(false, lost));     // not read: the game's code decides
    CHECK(k.Take(true, lost));
    CHECK(!k.Take(true, lost) && !k.Any());  // once
    k.Arm(800), k.Arm(0);  // a relayed real order's record stays, whatever is asked for
    CHECK(!k.Any() && !k.Take(true, 800));
    // a completion held back past its job's end: the next job's key does not push the first one out
    k.Arm(lost), k.Arm(lost + 1);
    CHECK(k.Take(true, lost + 1) && k.Take(true, lost) && !k.Any());
    for (unsigned i = 0; i < 9; ++i) k.Arm(lost + i);  // full: the first one makes room
    CHECK(!k.Has(lost) && k.Has(lost + 1) && k.Has(lost + 8));
    k.Clear();
    CHECK(!k.Any());
    // armed in load 3: an area change (not ready, or ready again in the same load) keeps the key, another load forgets it
    CHECK(!LostOtherWorld(3, false, 0) && !LostOtherWorld(3, false, 4) && !LostOtherWorld(3, true, 3) && LostOtherWorld(3, true, 4));
    // the route is erased only in that same world, with nothing loading
    CHECK(LostRouteEraseOk(3, true, 3, false));
    CHECK(!LostRouteEraseOk(3, true, 3, true) && !LostRouteEraseOk(3, false, 3, false) && !LostRouteEraseOk(3, true, 4, false));
}

// r23: the game's route recorder. Compact is the game's 0x143409F20 on the ranges alone (read from its code), with the 4 bytes in
// front of the array (nodes[-1]'s mark) given; false: it reads outside, where the game crashed.
namespace rr = st::routerules;
bool Compact(rr::Entry* e, int n, int& count, int before) {
    int mark[64];
    for (int& m : mark) m = -1;
    for (int i = 0; i < n; ++i)
        for (int k = e[i].begin; k < e[i].end; ++k) {
            if (k < 0 || k >= count) return false;
            mark[k] = k;
        }
    int kept = 0;
    for (int k = 0; k < count; ++k)
        if (mark[k] >= 0) mark[k] = kept++;
    for (int i = 0; i < n; ++i) {
        const int b = e[i].begin, len = e[i].end - b;
        int nb = kept;
        if (b < count) {
            if (b < -1) return false;
            nb = b == -1 ? before : mark[b];
        }
        e[i].begin = nb, e[i].end = nb + len;
    }
    count = kept;
    return true;
}
rr::Entry E(unsigned long long key, int b, int e, bool closed) {
    rr::Entry x;
    x.key = key, x.begin = b, x.end = e, x.closed = closed;
    return x;
}
// The tester's save: an empty closed route of a lost job, then three orders erased one after the other.
bool ThreeErases(bool guard) {
    rr::Entry e[5] = {E(1, 0, 6, false), E(0x20000000009896A8ull, 5, 5, true), E(10, 0, 5, false), E(77, 0, 4, false), E(5, 0, 3, true)};
    int n = 5, count = 6;
    for (const unsigned long long key : {1ull, 10ull, 77ull}) {  // the orders erased, as his results screens do
        int gone = 0;
        while (gone < n && e[gone].key != key) ++gone;
        if (gone == n) return false;
        for (int i = gone; i + 1 < n; ++i) e[i] = e[i + 1];
        --n;
        if (guard) n = rr::HealRanges(e, n, count).kept;
        if (!Compact(e, n, count, static_cast<int>(0x80338E70u))) return false;
    }
    return true;
}
void TestRouteGuard() {
    CHECK(!ThreeErases(false));  // the crash
    CHECK(ThreeErases(true));
    {   // the crash dump's list: a stray number first of four; the three others stay as they are, in order
        rr::Entry e[4] = {E(7, static_cast<int>(0x80338E70u), static_cast<int>(0x80338E70u), true), E(1, 0, 2, true), E(2, 2, 5, false), E(3, 1, 5, false)};
        const rr::Heal h = rr::HealRanges(e, 4, 5);
        CHECK(h.kept == 3 && h.changed && h.dropped == 1 && h.out_of_range == 1);
        CHECK(h.first.key == 7 && h.first.begin == static_cast<int>(0x80338E70u));
        CHECK(e[0].key == 1 && e[1].key == 2 && e[2].key == 3 && e[1].begin == 2 && e[1].end == 5 && !e[1].closed && e[0].closed);
    }
    {   // nothing wrong: nothing changed (a fresh open entry waits at the end)
        rr::Entry e[3] = {E(1, 0, 3, true), E(2, 1, 4, false), E(3, 4, 4, false)};
        const rr::Heal h = rr::HealRanges(e, 3, 4);
        CHECK(!h.changed && h.kept == 3 && h.dropped == 0 && h.out_of_range == 0 && e[2].begin == 4);
    }
    {   // an empty OPEN one is kept (its order runs), at the end; a range with nodes is cut, never left out
        rr::Entry e[4] = {E(1, -1, -1, false), E(2, 1, 1, false), E(3, -5, 2, true), E(4, 2, 900, true)};
        const rr::Heal h = rr::HealRanges(e, 4, 3);
        CHECK(h.kept == 4 && h.dropped == 0 && h.out_of_range == 3);
        CHECK(e[0].begin == 3 && e[0].end == 3 && e[1].begin == 3 && e[1].end == 3);
        CHECK(e[2].begin == 0 && e[2].end == 2 && e[3].begin == 2 && e[3].end == 3);
    }
    {   // no node at all, and only empty closed ones: an empty list
        rr::Entry e[2] = {E(1, 0, 0, true), E(2, 9, 9, true)};
        CHECK(rr::HealRanges(e, 2, 0).kept == 0);
        CHECK(rr::HealRanges(e, 0, 0).kept == 0);
    }
    CHECK(rr::CountsOk(1, 0) && rr::CountsOk(rr::kMaxEntries, rr::kMaxNodes));
    CHECK(!rr::CountsOk(0, 5) && !rr::CountsOk(-1, 5) && !rr::CountsOk(rr::kMaxEntries + 1, 5) && !rr::CountsOk(3, -1) && !rr::CountsOk(3, rr::kMaxNodes + 1));
}

int main() {
    TestLostRecord();
    TestRouteGuard();
    TestLostMode3();
    TestLostPieceCheck();
    TestLostSteps();
    TestLostQueue();
    TestLostLines();
    TestNotices();
    TestAwardedLikes();
    TestGate();
    TestWire();
    TestDecide();
    TestEntryAct();
    TestLedger();
    TestWatch();
    TestPending();
    TestIds();
    TestLines();
    TestGroups();
    TestJoin();
    TestEntryDecide();
    TestGroupPending();
    TestGroupLines();
    std::printf("delivery_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
