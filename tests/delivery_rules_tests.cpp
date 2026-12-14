// Her delivery of the host's order cargo, the pure part (native/mod/delivery_rules.hpp; round 43 M9 G67 + G74). No game.
#include <cstdio>
#include <cstring>
#include <initializer_list>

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

int main() {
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
    std::printf("delivery_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
