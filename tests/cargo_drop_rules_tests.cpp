// cargo_drop, the pure part (native/mod/cargo_drop_rules.hpp; r15 B2). No game.
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "cargo_drop_rules.hpp"

using namespace st::droprules;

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

void TestTypes() {
    // the BAG1 types do not collide: 1-3 census / request / answer, 4-9 hand / proxy / dlv / vcar / theft, 10-12 give, 14 PICKED,
    // 16 CRD1, 17 CARRY; B2 takes 13, 18, 19, 20 (15 HOLDS stays allocated)
    static_assert(kTypePick == 13 && kTypeDrop == 18 && kTypeDropped == 19 && kTypeGone == 20, "B2's BAG1 types");
    static_assert(kTypePick != L::kTypePicked && kTypeDrop != L::kTypeCarry && kTypePick > W::kTypeGiveHello, "no collision");
    static_assert(kDropSize <= 1024 && kPickSize == 36 && kDroppedSize == 24 && kGoneSize == 20, "the sizes (design 2.2)");
}

void TestPickWire() {
    std::uint8_t b[64];
    Pick m;
    m.id = 0x11223344, m.her_idx = 4012, m.sid = 77, m.code = 0x0E3E8A4D, m.pos[0] = -1259.25f, m.pos[1] = 353.36f, m.pos[2] = 353.27f, m.kase = 9, m.contents = 2,
    m.seq = 65535;
    const std::size_t n = EncodePick(m, b, sizeof(b));
    CHECK(n == kPickSize && W::TypeOf(b, n) == kTypePick && b[6] == 1);
    Pick r;
    CHECK(DecodePick(b, n, r));
    CHECK(r.id == m.id && r.her_idx == 4012 && r.sid == 77 && r.code == m.code && r.pos[0] == m.pos[0] && r.kase == 9 && r.contents == 2 && r.seq == 65535);
    CHECK(!DecodePick(b, n - 1, r));
    CHECK(EncodePick(m, b, kPickSize - 1) == 0);
    m.id = 0;
    CHECK(EncodePick(m, b, sizeof(b)) == 0);  // an id is required (the outbox answers by it)
}

Drop SomeDrop() {
    Drop m;
    m.how = How::thrown, m.flags = kDropBound, m.id = 0x80000001u, m.sid = 9, m.her_idx = 7000, m.code = 0x1929C0AE;
    m.pos[0] = 1.5f, m.pos[1] = -2.25f, m.pos[2] = 300.0f;
    m.q[0] = 0, m.q[1] = 0.7071f, m.q[2] = 0, m.q[3] = 0.7071f;
    m.kase = 0, m.contents = 1, m.life = 150, m.coat = 200, m.amount = 123.5f, m.order = 0x2000000012345678ull, m.cargo_slot = 3, m.vol = 2, m.seq = 4;
    m.life_dur = 100, m.coat_dur = 70000 > 0xFFFF ? 0xFFFF : 70000;
    return m;
}

void TestDropWire() {
    std::uint8_t b[128];
    Drop m = SomeDrop();
    const std::size_t n = EncodeDrop(m, b, sizeof(b));
    CHECK(n == kDropSize && W::TypeOf(b, n) == kTypeDrop && b[6] == 2 && b[7] == kDropBound);
    Drop r;
    CHECK(DecodeDrop(b, n, r));
    CHECK(r.how == How::thrown && r.flags == kDropBound && r.id == m.id && r.sid == 9 && r.her_idx == 7000 && r.code == m.code);
    CHECK(r.pos[2] == 300.0f && std::fabs(r.q[1] - 0.7071f) < 1e-3f && r.life == 150 && r.coat == 200 && r.amount == 123.5f);
    CHECK(r.order == 0x2000000012345678ull && r.cargo_slot == 3 && r.vol == 2 && r.seq == 4 && r.life_dur == 100 && r.coat_dur == 0xFFFF);
    CHECK(Clip16(70000) == 0xFFFF && Clip16(12) == 12);
    // every kind of drop round-trips (put down, thrown, unloaded, off a carrier, re-settled)
    for (int h = 1; h <= 5; ++h) {
        m.how = static_cast<How>(h);
        CHECK(EncodeDrop(m, b, sizeof(b)) == kDropSize && DecodeDrop(b, kDropSize, r) && r.how == m.how);
        CHECK(std::strcmp(HowText(m.how), "?") != 0);
    }
    m.how = static_cast<How>(6);
    CHECK(EncodeDrop(m, b, sizeof(b)) == 0);
    m = SomeDrop();
    m.amount = -1;
    CHECK(EncodeDrop(m, b, sizeof(b)) == 0);  // never a negative amount
    m = SomeDrop();
    EncodeDrop(m, b, sizeof(b));
    b[7] = 2;  // an unknown flag
    CHECK(!DecodeDrop(b, kDropSize, r));
    m.flags = kDropBound, m.sid = 0;  // bound needs a sid
    EncodeDrop(m, b, sizeof(b));
    CHECK(!DecodeDrop(b, kDropSize, r));
    CHECK(!DecodeDrop(b, kDropSize - 1, r));
}

void TestDroppedGoneWire() {
    std::uint8_t b[64];
    DroppedMsg m;
    m.verdict = Dropped::made, m.id = 5, m.sid = 0, m.host_idx = 6100, m.code = 0x0E3E8A4D, m.why = DropWhy::none;
    std::size_t n = EncodeDropped(m, b, sizeof(b));
    CHECK(n == kDroppedSize && W::TypeOf(b, n) == kTypeDropped);
    DroppedMsg r;
    CHECK(DecodeDropped(b, n, r) && r.verdict == Dropped::made && r.id == 5 && r.host_idx == 6100 && r.code == m.code);
    for (int v = 1; v <= 5; ++v) CHECK(std::strcmp(DroppedText(static_cast<Dropped>(v)), "?") != 0);
    b[6] = 6;
    CHECK(!DecodeDropped(b, n, r));
    b[6] = 3, b[20] = 99;  // an unknown why
    CHECK(!DecodeDropped(b, n, r));
    for (int w = 0; w <= static_cast<int>(DropWhy::gone_kept); ++w) CHECK(std::strcmp(DropWhyText(static_cast<DropWhy>(w)), "?") != 0);
    GoneMsg g;
    g.reason = Gone::destroyed, g.her_idx = 1, g.sid = 2, g.code = 3, g.id = 4;
    n = EncodeGone(g, b, sizeof(b));
    CHECK(n == kGoneSize && W::TypeOf(b, n) == kTypeGone);
    GoneMsg gr;
    CHECK(DecodeGone(b, n, gr) && gr.reason == Gone::destroyed && gr.her_idx == 1 && gr.sid == 2 && gr.code == 3 && gr.id == 4);
    for (int x = 1; x <= 7; ++x) {  // GONE per reason
        g.reason = static_cast<Gone>(x);
        CHECK(EncodeGone(g, b, sizeof(b)) == kGoneSize && DecodeGone(b, kGoneSize, gr) && gr.reason == g.reason);
        CHECK(std::strcmp(GoneText(g.reason), "?") != 0);
    }
    b[6] = 8;
    CHECK(!DecodeGone(b, kGoneSize, gr));
}

void TestOutbox() {
    Outbox ob;
    std::uint8_t b[kDropSize] = {1, 2, 3};
    Out* a = ob.Put(kTypeDrop, 100, 7, 0x10, b, kDropSize, 0);
    CHECK(a && ob.Count() == 1);
    Out* d = ob.Due(0);
    CHECK(d == a);
    d->sent_ms = 0, ++d->tries;
    CHECK(ob.Due(1000) == nullptr);           // resent every 2 s
    CHECK(ob.Due(2000) == a);                 // still unanswered: again (across an outage / her epoch too: nothing clears it)
    ob.Put(kTypePick, 101, 8, 0x11, b, kPickSize, 10);
    Out* first = ob.Due(2000);
    CHECK(first && first->id == 100);         // the oldest first (applied in order on the host)
    CHECK(ob.Answer(100) && !ob.Answer(100)); // a second answer: not in it
    CHECK(ob.Count() == 1);
    CHECK(ob.Due(kOutMaxAgeMs + 11) == nullptr && ob.dropped == 1 && ob.Count() == 0);  // too old: dropped (counted)
    for (unsigned i = 0; i < kOutMax + 3; ++i) ob.Put(kTypeGone, 200 + i, 1, 1, b, kGoneSize, static_cast<double>(i));
    CHECK(ob.Count() == kOutMax && ob.overflow == 3);
    CHECK(!ob.Answer(200) && ob.Answer(203));  // the oldest went first
    CHECK(ob.Put(kTypeDrop, 1, 1, 1, b, kDropSize + 1, 0) == nullptr);
    // PICKED names no id: the oldest PICK for that slot and NameCode is answered
    Outbox p;
    p.Put(kTypePick, 7, 40, 0xAB, b, kPickSize, 5);
    p.Put(kTypePick, 8, 40, 0xAB, b, kPickSize, 6);
    p.Put(kTypeDrop, 9, 40, 0xAB, b, kDropSize, 1);
    CHECK(p.Waiting(kTypePick, 40, 0xAB) && !p.Waiting(kTypePick, 41, 0xAB));
    CHECK(p.AnswerBy(kTypePick, 40, 0xAB) == 7 && p.AnswerBy(kTypePick, 40, 0xAB) == 8 && p.AnswerBy(kTypePick, 40, 0xAB) == 0);
    CHECK(p.Count() == 1 && p.Waiting(kTypeDrop, 40, 0xAB));
}

void TestSeq() {
    CHECK(SeqOf(false, 0, 9) == SeqIs::fresh);
    CHECK(SeqOf(true, 5, 6) == SeqIs::fresh);
    CHECK(SeqOf(true, 5, 5) == SeqIs::duplicate);
    CHECK(SeqOf(true, 5, 4) == SeqIs::stale);          // out of order: an older message after a newer one
    CHECK(SeqOf(true, 65535, 0) == SeqIs::fresh);      // wraps
    CHECK(SeqOf(true, 0, 65535) == SeqIs::stale);
}

// r15 review fix: the per-slot sequence's lifetime. Her game numbers PICK / DROP from one counter per process (never per track),
// and the host compares a sequence only with a message of the same process (the id's nonce).
void TestResend() {
    const std::uint8_t kPicked = L::kTypePicked, kHeld = static_cast<std::uint8_t>(L::Picked::held);
    Entry e;
    e.seq_known = true, e.seq = 1, e.nonce = 0x12340000u, e.ans_type = kPicked, e.ans_verdict = kHeld, e.ans_id = 0x12340005u;
    // the same PICK again while the hold exists: answered from the record
    CHECK(PickResend(&e, 0x12340005u, 1, true, kPicked, kHeld) == Resend::again);
    // PICK held, then her world changed and the hold ended outside a message (a re-check): the same seq is decided again
    CHECK(PickResend(&e, 0x12340005u, 1, false, kPicked, kHeld) == Resend::no);
    // her next PICK of that slot after her world changed: a higher seq from her process counter: decided again
    CHECK(PickResend(&e, 0x12340009u, 2, true, kPicked, kHeld) == Resend::no);
    // an older PICK after a newer message: stale
    e.seq = 5;
    CHECK(PickResend(&e, 0x12340002u, 3, true, kPicked, kHeld) == Resend::stale);
    // a new game process of hers (another nonce) starts at seq 1: never stale or a resend
    CHECK(PickResend(&e, 0x55550001u, 1, true, kPicked, kHeld) == Resend::no);
    CHECK(!DropStale(&e, 0x55550001u, 1) && DropStale(&e, 0x12340001u, 1) && !DropStale(&e, 0x12340001u, 6) && !DropStale(nullptr, 1, 1));
    // the record's last answer was a DROPPED: a PICK is never a resend of it
    e.ans_type = kTypeDropped;
    CHECK(PickResend(&e, 0x12340005u, 5, true, kPicked, kHeld) == Resend::no);
    CHECK(!SameSender(Entry{}, 0x12340000u));
}

void TestSettle() {
    Settle s;
    const float a[3] = {0, 0, 0}, b[3] = {0.5f, 0, 0}, c[3] = {0.52f, 0, 0};
    CHECK(!SettleStep(s, a, 0));     // first read
    CHECK(!SettleStep(s, b, 250));   // still moving (a throw)
    CHECK(SettleStep(s, c, 500));    // 0.02 m: settled
    Settle t;
    float p[3] = {0, 0, 0};
    CHECK(!SettleStep(t, p, 0));
    bool settled = false;
    for (int i = 1; i <= 12 && !settled; ++i) {
        p[0] += 1.0f;  // rolls on
        settled = SettleStep(t, p, i * 250.0);
        if (i < 12) CHECK(!settled);
    }
    CHECK(settled);  // 3 s at most
    CHECK(HowOf(L::CarryWhere::hands, 6.0) == How::thrown);
    CHECK(HowOf(L::CarryWhere::hands, 0.4) == How::put_down);
    CHECK(HowOf(L::CarryWhere::back, 0.2) == How::put_down);
    CHECK(HowOf(L::CarryWhere::vehicle, 0.2) == How::unloaded);
    CHECK(HowOf(L::CarryWhere::carrier, 0.2) == How::off_carrier);
}

void TestGoneOf() {
    GoneIn in;
    CHECK(GoneOf(in) == Gone::unknown);
    in.slot_gone = true, in.consumable = true;
    CHECK(GoneOf(in) == Gone::used);
    in.last_life = 2;
    CHECK(GoneOf(in) == Gone::destroyed);
    {  // r15 review fix: worn to 1 % but still in use (her locker / post box): never 'destroyed' (the host would delete his piece)
        GoneIn w;
        w.last_life = 1, w.slot_gone = false;
        CHECK(GoneOf(w) == Gone::unknown);
        w.slot_gone = true;
        CHECK(GoneOf(w) == Gone::destroyed);
    }
    in.delivered = true;
    CHECK(GoneOf(in) == Gone::delivered_her);
    in.pack_window = true;
    CHECK(GoneOf(in) == Gone::deleted_mod);  // the mod's own pack restore (gstate::PackApplyWindow): GONE 6
    GoneIn k;
    k.consumable = true;  // still in use somewhere (a locker): not used up
    CHECK(GoneOf(k) == Gone::unknown);
}

void TestLedger() {
    Ledger lg;
    Entry* a = lg.Get(10, 0xAA, 0);
    CHECK(a && a->st == St::ended && lg.Find(10, 0xAA) == a && lg.Get(10, 0xAA, 1) == a);
    a->st = St::held, a->host_idx = 500;
    CHECK(lg.ByHost(500, 0xAA) == a && !lg.ByHost(500, 0xAB) && !lg.ByHost(-1, 0xAA));
    a->ans_id = 77;
    CHECK(lg.ById(77) == a && !lg.ById(0));
    // fill: held entries and a make not answered yet are never evicted; an unpinned one is (the oldest), then a full ledger refuses
    for (unsigned i = 1; i < kLedgerMax; ++i) {
        Entry* x = lg.New(static_cast<std::uint16_t>(100 + i), 0xBB, static_cast<double>(i));
        CHECK(x != nullptr);
        if (x) x->st = (i == 5) ? St::h_ground : St::held;
    }
    CHECK(lg.Used() == kLedgerMax && lg.Count(St::held) == kLedgerMax - 1);
    Entry* e = lg.New(999, 0xCC, 1000);
    CHECK(e && e->her_idx == 999 && lg.evicted == 1 && !lg.Find(105, 0xBB));  // the unpinned h_ground entry went
    e->st = St::made, e->ans_type = kTypeDropped, e->ans_verdict = 0;          // a make not answered yet: pinned
    CHECK(PinnedEntry(*e));
    CHECK(lg.New(1000, 0xCC, 1001) == nullptr && lg.full == 1);  // every entry pinned: full
    lg.Find(101, 0xBB)->st = St::ended;
    CHECK(lg.New(1000, 0xCC, 1002) != nullptr);  // an ended one is reused first
    for (int s = 0; s <= static_cast<int>(St::ended); ++s) CHECK(std::strcmp(StText(static_cast<St>(s)), "?") != 0);
    CHECK(Pinned(St::held) && !Pinned(St::hers) && !Pinned(St::made) && !Pinned(St::h_ground) && !Pinned(St::h_carried) && !Pinned(St::ended));
    lg.Clear();
    // r15 review fix: 192 handovers (her drop made, he picked it up: the made entries answered) never fill the ledger
    for (unsigned i = 0; i < kLedgerMax; ++i) {
        Entry* x = lg.New(static_cast<std::uint16_t>(i), 0xDD, static_cast<double>(i));
        CHECK(x != nullptr);
        if (x) x->st = St::made, x->ans_type = kTypeDropped, x->ans_verdict = static_cast<std::uint8_t>(Dropped::made);
    }
    const unsigned ev0 = lg.evicted, full0 = lg.full;
    Entry* hers = lg.New(4000, 0xEE, 900);
    CHECK(hers != nullptr && lg.full == full0 && lg.evicted == ev0 + 1 && !lg.Find(0, 0xDD));  // the oldest answered make went
    if (hers) hers->st = St::hers;
    {
        PickIn p;  // a full ledger and no piece of his: hers only (never her copy deleted)
        p.full = true;
        CHECK(PickDecide(p) == PickDo::not_his);
    }
    lg.Clear();
    CHECK(lg.Used() == 0);
}

void TestPickDecide() {
    PickIn in;
    in.found = true, in.his = W::Where::ground;
    CHECK(PickDecide(in) == PickDo::hold);
    PickIn x = in;
    x.his = W::Where::on_sam;  // the race: his pick-up came first
    CHECK(PickDecide(x) == PickDo::his_first);
    x = in, x.his = W::Where::shared_vehicle;
    CHECK(PickDecide(x) == PickDo::his_first);
    x = in, x.held_other = true;  // held already for another copy of hers
    CHECK(PickDecide(x) == PickDo::his_first);
    x = in, x.held_same = true, x.his = W::Where::ground;  // a resend after the answer was lost
    CHECK(PickDecide(x) == PickDo::hold);
    x = in, x.found = false;
    CHECK(PickDecide(x) == PickDo::not_his);
    x.full = true;
    CHECK(PickDecide(x) == PickDo::not_his);  // r15 review fix: no piece of his: never her copy deleted, also when full
    x = in, x.his = W::Where::unknown;
    CHECK(PickDecide(x) == PickDo::not_his);
    x.full = true;
    CHECK(PickDecide(x) == PickDo::not_his);
    x = in, x.full = true;
    CHECK(PickDecide(x) == PickDo::his_first);
    x = in, x.made_untouched = true;
    CHECK(PickDecide(x) == PickDo::unmake);
    x = in, x.order = true;
    CHECK(PickDecide(x) == PickDo::claim);
    x = in, x.story = true;
    CHECK(PickDecide(x) == PickDo::refuse);
    x = in, x.duplicate = true;
    CHECK(PickDecide(x) == PickDo::again);
    // r22 (B): his cargo menu is up and the piece lay loose before it: held, wherever the menu's preview has it now
    for (const W::Where w : {W::Where::ground, W::Where::away, W::Where::on_sam, W::Where::shared_vehicle, W::Where::other, W::Where::unknown}) {
        x = in, x.his = w, x.menu_lay = true;
        CHECK(PickDecide(x) == PickDo::hold);
        x.held_other = true;
        CHECK(PickDecide(x) == PickDo::his_first);
        x.held_other = false, x.order = true;
        PickIn y = x;  // order cargo: as before the menu rule, wherever it is
        y.menu_lay = false;
        CHECK(PickDecide(x) == PickDecide(y));
        CHECK(PickDecide(x) == (w == W::Where::ground || w == W::Where::away ? PickDo::claim : w == W::Where::unknown ? PickDo::not_his : PickDo::his_first));
        x.story = true;
        CHECK(PickDecide(x) == PickDo::refuse);
    }
    for (int d = 0; d <= static_cast<int>(PickDo::again); ++d) CHECK(std::strcmp(PickDoText(static_cast<PickDo>(d)), "?") != 0);
}

// r22 (A + B together): his lost package with his game's own order is held; other order cargo is claimed; story refused.
void TestPickLostKey() {
    PickIn in;
    in.found = true, in.his = W::Where::ground;
    const std::uint64_t lost = 0x200000000098EDA8ull;
    in.order = L::OrderBlocksHold(lost, lost);
    CHECK(PickDecide(in) == PickDo::hold);
    in.order = L::OrderBlocksHold(0x64, lost);
    CHECK(PickDecide(in) == PickDo::claim);
    in.order = L::OrderBlocksHold(lost, lost), in.story = true;
    CHECK(PickDecide(in) == PickDo::refuse);
}
// r22 (B): his loose pieces remembered from before his cargo menu.
void TestMenuMemory() {
    static MenuMemory m;
    m.Clear();
    auto lay = [](int idx, std::uint32_t code, std::uint64_t cid, float x) {
        MenuLay y;
        y.idx = idx, y.code = code, y.cid = cid, y.at[0] = x, y.sid = static_cast<std::uint16_t>(idx);
        return y;
    };
    CHECK(m.Put(lay(10, 0xAA, 100, 0)) && m.Put(lay(11, 0xAA, 101, 1.0f)) && m.Put(lay(12, 0xBB, 102, 0)));
    CHECK(!m.Put(lay(-1, 0xAA, 1, 0)) && !m.Put(lay(5, 0, 1, 0)) && m.n == 3);
    CHECK(m.At(10, 0xAA, 100) && m.At(10, 0xAA, 100)->sid == 10);
    CHECK(!m.At(10, 0xAA, 999) && !m.At(10, 0xBB, 100) && !m.At(11, 0xAA, 100));  // the slot holds another piece now
    const auto any = [](const MenuLay&) { return true; };
    const float p[3] = {0.8f, 0, 0};
    CHECK(m.Near(0xAA, p, any) && m.Near(0xAA, p, any)->idx == 11);  // the nearest
    CHECK(m.Near(0xAA, p, [](const MenuLay& y) { return y.idx != 11; })->idx == 10);  // 11 is held already: the next
    CHECK(m.Near(0xBB, p, any)->idx == 12);
    CHECK(!m.Near(0xCC, p, any));
    const float far_at[3] = {3.0f, 0, 0};
    CHECK(!m.Near(0xAA, far_at, any));  // 2 m from the nearest: not that piece
    CHECK(m.BySid(10, 0xAA, any) && m.BySid(10, 0xAA, any)->idx == 10);  // by her entry's session id: the place does not matter
    CHECK(!m.BySid(10, 0xBB, any) && !m.BySid(0, 0xAA, any) && !m.BySid(99, 0xAA, any));
    CHECK(!m.BySid(10, 0xAA, [](const MenuLay&) { return false; }));  // held already, or the slot holds another piece
    m.Clear();
    CHECK(!m.Near(0xAA, p, any) && !m.BySid(10, 0xAA, any));
    for (unsigned i = 0; i < kMenuLayMax; ++i) CHECK(m.Put(lay(static_cast<int>(i), 1, i, 0)));
    CHECK(!m.Put(lay(1, 1, 1, 0)));
}
// r22 (G): no copy is made for his piece where her own unanswered PICK of that NameCode is.
void TestPickNear() {
    Outbox ob;
    std::uint8_t b[64];
    Pick p;
    p.id = 5, p.her_idx = 9, p.code = 0xAA, p.pos[0] = 10;
    const std::size_t n = EncodePick(p, b, sizeof(b));
    ob.Put(kTypePick, 5, 9, 0xAA, b, static_cast<std::uint16_t>(n), 0);
    const float here[3] = {10.5f, 0, 0}, there[3] = {13, 0, 0};
    CHECK(ob.PickNear(0xAA, here) && !ob.PickNear(0xAA, there) && !ob.PickNear(0xBB, here));
    CHECK(ob.Answer(5) && !ob.PickNear(0xAA, here));
}

void TestDropDecide() {
    DropWhy w = DropWhy::none;
    DropIn in;
    CHECK(DropDecide(in, &w) == DropDo::make && w == DropWhy::none);  // hers: made (any distance; no gear-only rule)
    DropIn x = in;
    x.held = true;
    CHECK(DropDecide(x, &w) == DropDo::move_held);
    x = in, x.bound = true, x.his = W::Where::ground;
    CHECK(DropDecide(x, &w) == DropDo::move_his);
    x.his = W::Where::on_sam;
    CHECK(DropDecide(x, &w) == DropDo::refuse && w == DropWhy::his_has_it);
    x = in, x.lying_for_slot = true;
    CHECK(DropDecide(x, &w) == DropDo::again);
    x = in, x.taken = true;  // r22: he has his piece and a TAKE for hers is on its way: never a second one made
    CHECK(DropDecide(x, &w) == DropDo::refuse && w == DropWhy::his_has_it);
    x.held = true;  // she holds it again by a newer hold: that one decides
    CHECK(DropDecide(x, &w) == DropDo::move_held);
    x = in, x.story = true, x.held = true;
    CHECK(DropDecide(x, &w) == DropDo::refuse && w == DropWhy::story);
    x = in, x.her_order = true;
    CHECK(DropDecide(x, &w) == DropDo::refuse && w == DropWhy::her_order);
    x = in, x.full = true;
    CHECK(DropDecide(x, &w) == DropDo::refuse && w == DropWhy::full);
    x = in, x.full = true, x.held = true;  // a held piece needs no new entry: moved
    CHECK(DropDecide(x, &w) == DropDo::move_held);
    x = in, x.on = false;
    CHECK(DropDecide(x, &w) == DropDo::refuse && w == DropWhy::off);
    x = in, x.can_make = false;
    CHECK(DropDecide(x, &w) == DropDo::refuse && w == DropWhy::failed);
    x = in, x.duplicate = true;
    CHECK(DropDecide(x, &w) == DropDo::duplicate);
    // the amount: only lowered on his moved piece, hers on a made one
    CHECK(AmountFor(true, 200, 150) == 150);
    CHECK(AmountFor(true, 200, 1e9) == 200);  // r15 review fix: never more than his fresh piece holds
    CHECK(AmountFor(true, 0, 200) == -1);     // his fresh piece's amount not read: left
    CHECK(AmountFor(false, 400, 200) == 200);
    CHECK(AmountFor(false, 200, 400) == -1);
    CHECK(AmountFor(false, 200, 200) == -1);
    CHECK(AmountFor(false, 0, 200) == -1);  // his piece is no material
    CHECK(AmountFor(true, 0, 0) == -1);
}

// r16 (B2, cargo_menu_ground): his piece adopted by his open cargo menu (its ground carrier) reads ground: her PICK is held
// (never his_first, H3) and her DROP bound to it moves it (never his_has_it); her menu put-down (0.4 m in front of her Sam)
// is a put-down DROP.
void TestMenuGround() {
    W::WhereIn m;
    m.read = true, m.valid_state = true, m.held = 0xC, m.has_holder = true, m.holder_read = true, m.carrier_type = 0xC, m.menu_ground = true;
    PickIn in;
    in.found = true, in.his = W::WhereOf(m);
    CHECK(PickDecide(in) == PickDo::hold);
    DropIn d;
    d.bound = true, d.his = W::WhereOf(m);
    DropWhy w = DropWhy::none;
    CHECK(DropDecide(d, &w) == DropDo::move_his && w == DropWhy::none);
    m.menu_ground = false;  // cargo_menu_ground=0: the v1.0.11 answers
    in.his = W::WhereOf(m), d.his = W::WhereOf(m);
    CHECK(PickDecide(in) == PickDo::his_first);
    CHECK(DropDecide(d, &w) == DropDo::refuse && w == DropWhy::his_has_it);
    CHECK(HowOf(L::CarryWhere::back, 0.4) == How::put_down);
    CHECK(HowOf(L::CarryWhere::hands, 0.4) == How::put_down);
    CHECK(HowOf(L::CarryWhere::hips, 0.4) == How::put_down);
}

// r20 (B1, cargo_hold_menu): `away` in her PICK and DROP, and her DROP kept while his cargo menu is up.
void TestHoldMenu() {
    PickIn in;
    in.found = true, in.his = W::Where::away;
    CHECK(PickDecide(in) == PickDo::hold);
    in.his = W::Where::other;
    CHECK(PickDecide(in) == PickDo::his_first);
    in.his = W::Where::unknown;
    CHECK(PickDecide(in) == PickDo::not_his);
    DropIn d;
    DropWhy w = DropWhy::none;
    d.bound = true, d.his = W::Where::away;
    CHECK(DropDecide(d, &w) == DropDo::move_his && w == DropWhy::none);
    d.his = W::Where::other;
    CHECK(DropDecide(d, &w) == DropDo::refuse && w == DropWhy::his_has_it);
    CHECK(DropWaitsForMenu(true, true, false, false) && DropWaitsForMenu(true, false, true, false) && DropWaitsForMenu(true, false, false, true));
    CHECK(!DropWaitsForMenu(true, false, false, false));  // her own cargo: a new piece, no menu row of it
    CHECK(!DropWaitsForMenu(false, true, true, true));
    CHECK(AwayWaits(true, -1, 1000) && AwayWaits(true, 1000, 1000 + kAwayWaitMs - 1) && !AwayWaits(true, 1000, 1000 + kAwayWaitMs));
    CHECK(!AwayWaits(false, -1, 1000));
    // r20 review fix: her GONE of a held piece waits too (whatever it would do); one that does nothing does not
    const GoneDo acts[] = {GoneDo::show, GoneDo::remove, GoneDo::job};
    for (const GoneDo g : acts) CHECK(GoneWaits(g, true, false) && GoneWaits(g, false, true) && !GoneWaits(g, false, false));
    CHECK(!GoneWaits(GoneDo::nothing, true, true));
    // it waited while she picked that slot's next piece up (or put it down): only noted
    Entry e;
    CHECK(!GoneStale(nullptr, 0x00050007u) && !GoneStale(&e, 0x00050007u));  // no message answered yet
    e.ans_id = 0x00050006u;
    CHECK(!GoneStale(&e, 0x00050007u) && !GoneStale(&e, 0x00050006u));
    e.ans_id = 0x00050008u;
    CHECK(GoneStale(&e, 0x00050007u) && !GoneStale(&e, 0x00060007u));  // another process of hers: not compared
    e.ans_id = 0x00050001u;
    CHECK(GoneStale(&e, 0x0005FFFFu));  // the counter went round (it never is 0)
}

// r20 review fix: 32 held pieces put down under one long menu: every one of her DROPs is kept (16 before; the rest showed his
// pieces again beside hers after the menu).
void TestMenuWaitList() {
    static MenuWaitList<Drop> w;
    for (unsigned i = 0; i < L::kHoldMax; ++i) {
        Drop m = SomeDrop();
        m.id = 0x00050001u + i, m.her_idx = static_cast<std::uint16_t>(100 + i);
        CHECK(w.Keep(m, 1000));
        CHECK(w.Keep(m, 3000));  // her resend: the same entry
    }
    CHECK(w.Count() == L::kHoldMax && w.kept == L::kHoldMax && w.full == 0);
    unsigned due = 0;
    for (const auto& x : w.e) due += x.used && x.first_ms == 1000 && x.next_ms == 1000 + kMenuWaitEveryMs ? 1u : 0u;
    CHECK(due == L::kHoldMax);
    for (unsigned i = L::kHoldMax; i < kMenuWaitMax; ++i) {
        Drop m = SomeDrop();
        m.id = 0x00050001u + i;
        CHECK(w.Keep(m, 1000));
    }
    Drop m = SomeDrop();
    m.id = 0x00050001u;
    CHECK(w.Keep(m, 9000));  // kept already: still taken
    m.id = 0x0005FFF0u;
    CHECK(!w.Keep(m, 9000) && w.full == 1 && w.Count() == kMenuWaitMax);
    w.Forget(0x00050002u);  // her resend of it was decided
    CHECK(w.Count() == kMenuWaitMax - 1 && w.Keep(m, 9000) && w.Count() == kMenuWaitMax);
    w.Clear();
    CHECK(w.Count() == 0 && w.Keep(m, 9000) && w.Count() == 1);
    w.Forget(m.id), w.Forget(7);
    CHECK(w.Count() == 0);
}

void TestGoneDecide() {
    // r15 B3 (delivery_lost=2): her sandbox delivered her copy of a piece he holds for her: his held piece is deleted (one delivery)
    CHECK(GoneDecide(Gone::delivered_her, true, false, false, true) == GoneDo::remove);
    CHECK(GoneDecide(Gone::delivered_her, true, false, true, true) == GoneDo::show);   // online: never deleted
    CHECK(GoneDecide(Gone::delivered_her, false, false, false, true) == GoneDo::nothing);  // not held
    CHECK(GoneDecide(Gone::delivered_him, true, true, false, true) == GoneDo::nothing);
    CHECK(GoneDecide(Gone::unknown, true, false, false, true) == GoneDo::show);
    CHECK(GoneDecide(Gone::used, true, true, false) == GoneDo::remove);
    CHECK(GoneDecide(Gone::destroyed, true, true, false) == GoneDo::remove);
    CHECK(GoneDecide(Gone::used, true, false, false) == GoneDo::show);     // cargo_gone_delete=0: shown again (no silent loss)
    CHECK(GoneDecide(Gone::used, true, true, true) == GoneDo::show);       // an online piece is never deleted
    CHECK(GoneDecide(Gone::unknown, true, true, false) == GoneDo::show);
    CHECK(GoneDecide(Gone::deleted_mod, true, true, false) == GoneDo::show);
    CHECK(GoneDecide(Gone::delivered_her, true, true, false) == GoneDo::show);  // without B3's credit: shown again
    // r16 (B3, delivery_lost=3): his game delivers his held piece instead of the delete (a job); online: shown again, never run
    CHECK(GoneDecide(Gone::delivered_her, true, false, false, true, true) == GoneDo::job);
    CHECK(GoneDecide(Gone::delivered_her, true, false, true, true, true) == GoneDo::show);
    CHECK(GoneDecide(Gone::delivered_her, false, false, false, true, true) == GoneDo::nothing);  // a re-sent GONE after the job: only noted
    CHECK(GoneDecide(Gone::used, true, true, false, true, true) == GoneDo::remove);              // used up: the delete as before
    CHECK(GoneDecide(Gone::unknown, true, false, false, true, true) == GoneDo::show);
    CHECK(GoneDecide(Gone::delivered_him, true, true, false) == GoneDo::nothing);
    CHECK(GoneDecide(Gone::ledger_spent, true, true, false) == GoneDo::nothing);
    CHECK(GoneDecide(Gone::used, false, true, false) == GoneDo::nothing);   // not held: nothing of his to change
}

void TestPackClean() {
    using V = st::cargorules::Verdict;
    CHECK(PackChoice(true, false, V::personal, false) == PackDo::keep_kit);
    CHECK(PackChoice(false, false, V::no_order, false) == PackDo::remove);   // her copy of his pack
    CHECK(PackChoice(false, true, V::no_order, false) == PackDo::keep_held); // a held pick-up / a proxy
    CHECK(PackChoice(false, false, V::order, false) == PackDo::keep_order);  // order cargo: cargo_strip's
    CHECK(PackChoice(false, false, V::no_order, true) == PackDo::keep_story);
    CHECK(PackGateOf(true, true, true, false, true, false) == PackGate::run);
    CHECK(PackGateOf(false, true, true, false, true, false) == PackGate::off);
    CHECK(PackGateOf(true, false, true, false, true, false) == PackGate::not_guest);
    CHECK(PackGateOf(true, true, false, false, true, false) == PackGate::second_guest);  // never on a second guest
    CHECK(PackGateOf(true, true, true, true, true, false) == PackGate::stored_pack);     // her stored pack wins
    CHECK(PackGateOf(true, true, true, false, false, false) == PackGate::no_peer_bit);   // only after the host's CAPS3 kCap3CargoDrop
    CHECK(PackGateOf(true, true, true, false, true, true) == PackGate::done);            // once a session
}

void TestStoryLock() {
    CHECK(StoryLockRefuses(W::kCarrierSam, true));
    CHECK(!StoryLockRefuses(W::kCarrierSam, false));
    CHECK(!StoryLockRefuses(5, true));  // another carrier (a vehicle): not a pick-up onto her Sam
    char b[96];
    LineStory("Ann", b, sizeof(b));
    CHECK(std::strcmp(b, "Only Ann can carry this cargo") == 0);
    LineHisFirst("Ann", b, sizeof(b));
    CHECK(std::strcmp(b, "Ann picked that up first") == 0);
    LineFull("Ann", b, sizeof(b));
    CHECK(std::strcmp(b, "Ann's world is tracking too many shared pieces") == 0);
    LineStore("Ann", b, sizeof(b));
    CHECK(std::strcmp(b, "Cargo you share with Ann can't go in there yet") == 0);
    LineHisFirst(nullptr, b, sizeof(b));
    CHECK(std::strcmp(b, "The host picked that up first") == 0);
}
}  // namespace

int main() {
    TestTypes();
    TestPickWire();
    TestDropWire();
    TestDroppedGoneWire();
    TestOutbox();
    TestSeq();
    TestResend();
    TestSettle();
    TestGoneOf();
    TestLedger();
    TestPickDecide();
    TestPickLostKey();
    TestMenuMemory();
    TestPickNear();
    TestHoldMenu();
    TestMenuWaitList();
    TestDropDecide();
    TestMenuGround();
    TestGoneDecide();
    TestPackClean();
    TestStoryLock();
    std::printf("cargo_drop_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
