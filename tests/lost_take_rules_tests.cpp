// lost_take, the pure part (native/mod/lost_take_rules.hpp; round 50, r14). No game.
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "lost_take_rules.hpp"

using namespace st::lostrules;
namespace W = st::wcargorules;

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

In Ok() {
    In in;
    in.on = true, in.peer = true, in.found = true, in.his = W::Where::ground;
    return in;
}

void TestDecide() {
    CHECK(Decide(Ok()) == Why::ok);
    In in = Ok();
    in.on = false;
    CHECK(Decide(in) == Why::off);
    in = Ok(), in.peer = false;
    CHECK(Decide(in) == Why::no_peer);
    in = Ok(), in.order = true;  // his order cargo: the hand-over's (G69)
    CHECK(Decide(in) == Why::order);
    // r15 (the case fix): every list item case 0..18 is held, but story cargo: case 6 a body bag, case 16 living cargo, and the
    // contents byte 3 (a bomb) whatever the case. Materials (9), liquids (1), weapon cases (2), equipment (4), ladders (12),
    // delicate cargo (13 / 17) and toxic gas (18) are held (before: every case but 0 was refused as a "hazard").
    for (int k = 0; k <= 18; ++k)
        for (int c : {0, 1, 2, 3, 6}) {
            in = Ok(), in.kase = static_cast<std::uint8_t>(k), in.contents = static_cast<std::uint8_t>(c);
            const bool story = k == 6 || k == 16 || c == 3;
            CHECK(Decide(in) == (story ? Why::hazard : Why::ok));
            CHECK(Holdable(in.kase, in.contents) == !story);
        }
    for (int k : {0, 1, 2, 4, 9, 12, 13, 17, 18}) {
        in = Ok(), in.kase = static_cast<std::uint8_t>(k);
        CHECK(Decide(in) == Why::ok);
    }
    in = Ok(), in.kase = 6, in.found = false;  // story cargo is refused before the search result
    CHECK(Decide(in) == Why::hazard);
    in = Ok(), in.kase = 9, in.order = true;  // a material of his order: still the hand-over's
    CHECK(Decide(in) == Why::order);
    in = Ok(), in.found = false;  // a piece of her world only (online lost cargo of her account, her own drop)
    CHECK(Decide(in) == Why::not_found);
    in = Ok(), in.his = W::Where::on_sam;
    CHECK(Decide(in) == Why::his_held);
    in = Ok(), in.his = W::Where::shared_vehicle;
    CHECK(Decide(in) == Why::his_held);
    in = Ok(), in.his = W::Where::unknown;
    CHECK(Decide(in) == Why::his_held);
    in = Ok(), in.host_owns = true;
    CHECK(Decide(in) == Why::owned);
    in = Ok(), in.already = true;
    CHECK(Decide(in) == Why::already);
    in = Ok(), in.holds = kHoldMax - 1;
    CHECK(Decide(in) == Why::ok);
    in.holds = kHoldMax;
    CHECK(Decide(in) == Why::full);
    for (int w = 0; w <= static_cast<int>(Why::already); ++w) CHECK(std::strcmp(WhyText(static_cast<Why>(w)), "?") != 0);
    static_assert(kHoldMax == 32, "r15: 32 holds");
}

void TestHolds() {
    Holds hs;
    CHECK(hs.Count() == 0);
    for (unsigned i = 0; i < kHoldMax; ++i) {
        Hold* x = hs.New();
        CHECK(x != nullptr);
        if (!x) return;
        x->used = true, x->sid = static_cast<std::uint16_t>(10 + i), x->host_idx = static_cast<int>(100 + i);
    }
    CHECK(hs.New() == nullptr);  // full
    CHECK(hs.Count() == kHoldMax);
    CHECK(hs.Find(12) && hs.Find(12)->host_idx == 102);
    CHECK(hs.BySlot(105) && hs.BySlot(105)->sid == 15);
    CHECK(hs.Find(99) == nullptr && hs.BySlot(99) == nullptr);
    *hs.Find(12) = Hold{};
    CHECK(hs.Find(12) == nullptr && hs.Count() == kHoldMax - 1 && hs.New() != nullptr);
    hs.Clear();
    CHECK(hs.Count() == 0);
}

void TestSteps() {
    CHECK(HerOf(false, true, true) == Her::unknown);  // her census stale: nothing decided
    CHECK(HerOf(true, false, false) == Her::missing);
    CHECK(HerOf(true, true, true) == Her::held);
    CHECK(HerOf(true, true, false) == Her::dropped);
    Hold x;
    x.used = true, x.hide_ms = 2000;
    // still held, before the re-hide time: nothing; after: hide again
    CHECK(StepOf(x, Her::held, W::Where::ground, 1000) == Step::none);
    CHECK(StepOf(x, Her::held, W::Where::ground, 2000) == Step::hide);
    CHECK(StepOf(x, Her::unknown, W::Where::ground, 2500) == Step::hide);  // a stale census never ends a hold
    // she put hers down: moved there
    CHECK(StepOf(x, Her::dropped, W::Where::ground, 1000) == Step::move);
    // he picked his up (the refusal did not apply): took
    CHECK(StepOf(x, Her::held, W::Where::on_sam, 1000) == Step::took);
    CHECK(StepOf(x, Her::held, W::Where::shared_vehicle, 1000) == Step::took);
    // his piece cannot be read any more: shown (nothing more to hold)
    CHECK(StepOf(x, Her::held, W::Where::unknown, 1000) == Step::show);
    // her piece missing: only after the grace (her census holds at most kMaxHeld pieces on her Sam)
    x.hide_ms = 1e18;
    CHECK(StepOf(x, Her::missing, W::Where::ground, 10000) == Step::none);
    CHECK(x.missing_ms == 10000);
    CHECK(StepOf(x, Her::missing, W::Where::ground, 10000 + kGoneGraceMs - 1) == Step::none);
    CHECK(StepOf(x, Her::held, W::Where::ground, 11000) == Step::none);  // seen again: the grace starts over
    CHECK(x.missing_ms < 0);
    CHECK(StepOf(x, Her::missing, W::Where::ground, 20000) == Step::none);
    CHECK(StepOf(x, Her::missing, W::Where::ground, 20000 + kGoneGraceMs) == Step::show);
    for (int s = 0; s <= static_cast<int>(Step::hide); ++s) CHECK(std::strcmp(StepText(static_cast<Step>(s)), "?") != 0);
}

void TestListHasHeld() {
    const std::uintptr_t held[3] = {0, 0x5000, 0};
    const std::uintptr_t a[2] = {0x4000, 0x5000};
    const std::uintptr_t b[2] = {0x4000, 0x6000};
    const std::uintptr_t z[1] = {0};
    CHECK(ListHasHeld(a, 2, held, 3));
    CHECK(!ListHasHeld(b, 2, held, 3));
    CHECK(!ListHasHeld(z, 1, held, 3));  // an empty list entry never matches an empty hold slot
    CHECK(!ListHasHeld(a, 0, held, 3));
}

void TestPickedWire() {
    std::uint8_t b[64];
    PickedMsg m;
    m.verdict = Picked::held, m.her_idx = 1512, m.sid = 7, m.code = 0x07F1BC97;
    const std::size_t n = EncodePicked(m, b, sizeof(b));
    CHECK(n == kPickedSize);
    CHECK(W::TypeOf(b, n) == kTypePicked);
    PickedMsg r;
    CHECK(DecodePicked(b, n, r));
    CHECK(r.verdict == Picked::held && r.her_idx == 1512 && r.sid == 7 && r.code == 0x07F1BC97);
    CHECK(!DecodePicked(b, n - 1, r));  // wrong size
    b[6] = 0;
    CHECK(!DecodePicked(b, n, r));  // no verdict
    b[6] = 6;
    CHECK(!DecodePicked(b, n, r));
    // r15 (B2): verdict 5 his_first, with its why byte (header b)
    m.verdict = Picked::his_first, m.why = kPickedWhyFull;
    CHECK(EncodePicked(m, b, sizeof(b)) == kPickedSize && b[6] == 5 && b[7] == kPickedWhyFull);
    CHECK(DecodePicked(b, kPickedSize, r) && r.verdict == Picked::his_first && r.why == kPickedWhyFull);
    m.verdict = Picked::held, m.why = 0;
    CHECK(EncodePicked(m, b, kPickedSize - 1) == 0);  // no room
    m.verdict = static_cast<Picked>(0);
    CHECK(EncodePicked(m, b, sizeof(b)) == 0);
    // the types do not collide with world cargo's (1-3), the hand-over's / delivery's / vehicles' / theft's (4-9), the give's (10-12)
    static_assert(kTypePicked > W::kTypeGiveHello, "a new BAG1 type");
    for (int v = 1; v <= 5; ++v) CHECK(std::strcmp(PickedText(static_cast<Picked>(v)), "?") != 0);
}

// r15: CARRY on the wire, n = 64 (the most), the where codes 4 / 5
Carry Full() {
    Carry c;
    c.n = kCarryMax, c.complete = true, c.serial = 7, c.epoch = 3, c.seq = 99;
    for (unsigned i = 0; i < kCarryMax; ++i) {
        CarryItem& x = c.it[i];
        x.slot = static_cast<std::uint16_t>(1000 + i), x.sid = static_cast<std::uint16_t>(i), x.code = 0x10000000u + i;
        x.where = static_cast<std::uint8_t>(1 + i % 5), x.life = static_cast<std::uint8_t>(i), x.flags = i % 3 == 0 ? kCarryHeld : i % 3 == 1 ? kCarryProxy : kCarryHers;
    }
    return c;
}
void TestCarryWire() {
    static std::uint8_t b[2048];
    const Carry c = Full();
    const std::size_t n = EncodeCarry(c, b, sizeof(b));
    CHECK(n == kCarryHead + kCarryMax * kCarryItem && n == kCarryMaxSize && n <= 1024);  // channel 6 takes 1024
    CHECK(W::TypeOf(b, n) == kTypeCarry && b[6] == kCarryMax && b[7] == 1);
    static Carry r;
    CHECK(DecodeCarry(b, n, r));
    CHECK(r.n == kCarryMax && r.complete && r.serial == 7 && r.epoch == 3 && r.seq == 99);
    bool same = true;
    for (unsigned i = 0; i < kCarryMax; ++i)
        same = same && r.it[i].slot == c.it[i].slot && r.it[i].sid == c.it[i].sid && r.it[i].code == c.it[i].code && r.it[i].where == c.it[i].where &&
               r.it[i].life == c.it[i].life && r.it[i].flags == c.it[i].flags;
    CHECK(same);
    CHECK(r.it[3].where == static_cast<std::uint8_t>(CarryWhere::vehicle) && r.it[4].where == static_cast<std::uint8_t>(CarryWhere::carrier));
    CHECK(r.Find(1003, 0x10000003u) && r.Find(1003, 0x10000003u)->where == 4 && !r.Find(1003, 0x10000004u));
    CHECK(r.Count(kCarryHeld) == 22 && r.Count(kCarryProxy) == 21 && r.Count(kCarryHers) == 21);
    CHECK(!DecodeCarry(b, n - 1, r) && !DecodeCarry(b, n + 1, r));  // the size must be 20 + 12n
    CHECK(EncodeCarry(c, b, n - 1) == 0);
    Carry e;  // an empty CARRY: her holders carry nothing (complete)
    e.complete = true, e.epoch = 1;
    const std::size_t ne = EncodeCarry(e, b, sizeof(b));
    CHECK(ne == kCarryHead && DecodeCarry(b, ne, r) && r.n == 0 && r.complete && r.epoch == 1);
    Carry bad = Full();
    bad.it[5].where = 0;
    CHECK(EncodeCarry(bad, b, sizeof(b)) == 0);  // a piece not carried is never listed
    bad.it[5].where = 6;
    CHECK(EncodeCarry(bad, b, sizeof(b)) == 0);
    const std::size_t n2 = EncodeCarry(c, b, sizeof(b));
    b[8 + 12 + 8] = 9;  // the first item's where on the wire
    CHECK(!DecodeCarry(b, n2, r));
    b[8 + 12 + 8] = 1;
    b[7] = 2;
    CHECK(!DecodeCarry(b, n2, r));  // b is 0 or 1
    b[7] = 1;
    b[6] = kCarryMax + 1;
    CHECK(!DecodeCarry(b, n2, r));
    static_assert(kTypeCarry == 17 && kTypeCarry != kTypePicked && kTypeCarry > W::kTypeGiveHello, "BAG1 17: CARRY (13 / 15 reserved, 16 CRD1)");
    for (int w = 0; w <= 5; ++w) CHECK(std::strcmp(CarryWhereText(static_cast<CarryWhere>(w)), "?") != 0);
}
// r15: where her piece is from her own read
void TestCarryWhere() {
    HolderIn in;
    CHECK(CarryWhereOf(in) == CarryWhere::none);  // on the ground
    in.held = true;
    CHECK(CarryWhereOf(in) == CarryWhere::hands);
    in.has_holder = true, in.holder_read = true, in.carrier = kCarSam, in.slot = kSlotBackPack;
    CHECK(CarryWhereOf(in) == CarryWhere::back);
    in.slot = 5;
    CHECK(CarryWhereOf(in) == CarryWhere::hips);
    in.held = false, in.carrier = 2;  // a vehicle's carrier
    CHECK(CarryWhereOf(in) == CarryWhere::vehicle);
    in.cart = true;
    CHECK(CarryWhereOf(in) == CarryWhere::carrier);
    in.cart = false;
    for (int store : {6, 7, 8, 9, 0xC, 0xE, 0x11}) {  // a postbox, a terminal, a MULE, a MULE post, the ground, the shelf, the room
        in.carrier = static_cast<std::uint8_t>(store);
        CHECK(CarryWhereOf(in) == CarryWhere::none);
    }
    in.carrier = kCarSam, in.delivered = true;
    CHECK(CarryWhereOf(in) == CarryWhere::none);  // delivered: the game's now
    in.delivered = false, in.holder_read = false, in.held = true;
    CHECK(CarryWhereOf(in) == CarryWhere::hips);  // held, its holder not read: still carried
    in.held = false;
    CHECK(CarryWhereOf(in) == CarryWhere::none);
}
// r15: held / missing from her CARRY, not from her census' kHeld list
void TestHerFrom() {
    CarryView cv;
    cv.fresh = true, cv.complete = true, cv.listed = true, cv.newer_than_census = true;
    CHECK(HerFrom(cv, true, false) == Her::held);
    CHECK(HerFrom(cv, false, false) == Her::held);  // her census stale: her CARRY still says held
    CHECK(HerFrom(cv, true, true) == Her::held);    // her CARRY came after the census that showed it lying: picked up again
    cv.newer_than_census = false;
    CHECK(HerFrom(cv, true, true) == Her::dropped);  // the census after the CARRY shows it lying: put down
    cv.listed = false, cv.newer_than_census = true;
    CHECK(HerFrom(cv, true, true) == Her::dropped);
    CHECK(HerFrom(cv, true, false) == Her::missing);  // a complete CARRY without it, not lying near her: left her holders
    cv.complete = false;
    CHECK(HerFrom(cv, true, false) == Her::unknown);  // more than 64 pieces: never missing
    cv.complete = true, cv.fresh = false;
    CHECK(HerFrom(cv, true, false) == Her::unknown);  // a stale CARRY (> 5 s): unknown, the hold stays
    cv.listed = true;
    CHECK(HerFrom(cv, true, false) == Her::unknown);
    // a held piece with 5+ other carried pieces stays held: her census' kHeld list (at most W::kMaxHeld) plays no part
    Carry c;
    c.complete = true;
    for (unsigned i = 0; i < 9; ++i) {
        c.it[c.n].slot = static_cast<std::uint16_t>(200 + i), c.it[c.n].code = 0x500 + i, c.it[c.n].where = 1, c.it[c.n].flags = kCarryHers;
        ++c.n;
    }
    c.it[c.n].slot = 77, c.it[c.n].code = 0x1929C0AE, c.it[c.n].where = 3, c.it[c.n].flags = kCarryHeld, ++c.n;
    static_assert(W::kMaxHeld < 10, "more carried pieces than her census lists");
    cv = CarryView{};
    cv.fresh = true, cv.complete = c.complete, cv.listed = c.Find(77, 0x1929C0AE) != nullptr, cv.newer_than_census = true;
    CHECK(HerFrom(cv, true, false) == Her::held);
    // the memo overflow no longer matters: her census' memo forgot that the piece lay on the ground (so her census would not list
    // it as kHeld any more: HerOf said missing), her CARRY still lists it
    W::Memo memo;
    W::Memo::Put(memo.ground, memo.n_ground, 77, 0x1929C0AE);
    for (unsigned i = 0; i < W::kMemo; ++i) W::Memo::Put(memo.ground, memo.n_ground, static_cast<std::uint16_t>(3000 + i), 0x600 + i);
    CHECK(!memo.WasGround(77, 0x1929C0AE));
    CHECK(HerOf(true, false, false) == Her::missing);  // the census' answer (r14): a duplicate after the grace
    CHECK(HerFrom(cv, true, false) == Her::held);       // r15
    // her piece in her own vehicle or on her carrier stays listed: the hold does not end (critique 15)
    c.it[c.n - 1].where = static_cast<std::uint8_t>(CarryWhere::vehicle);
    CHECK(c.Find(77, 0x1929C0AE) != nullptr);
    Hold x;
    x.used = true, x.hide_ms = 1e18;
    for (double t = 0; t < 60000; t += 250) CHECK(StepOf(x, HerFrom(cv, true, false), W::Where::ground, t) == Step::none);
    // a stale CARRY for a minute: nothing ends
    cv.fresh = false;
    for (double t = 60000; t < 120000; t += 250) CHECK(StepOf(x, HerFrom(cv, true, false), W::Where::ground, t) == Step::none);
    // her complete CARRY misses it: shown after the grace
    cv.fresh = true, cv.listed = false;
    CHECK(StepOf(x, HerFrom(cv, true, false), W::Where::ground, 200000) == Step::none);
    CHECK(StepOf(x, HerFrom(cv, true, false), W::Where::ground, 200000 + kCarryMissMs) == Step::show);
}
// r15: the world epoch and the re-check after her world changed
void TestEpoch() {
    EpochCounter e;
    CHECK(e.Step(true) && e.epoch == 1);   // her first world
    CHECK(!e.Step(true) && e.epoch == 1);  // steady
    CHECK(!e.Step(false) && e.epoch == 1); // a load, a retry, the room: not ready
    CHECK(e.Step(true) && e.epoch == 2);   // ready again: a rising edge
    HerWorldWatch w;
    CHECK(!w.See(5, 1));                   // the first CARRY: no change
    CHECK(!w.See(5, 1));
    CHECK(w.See(5, 2));                    // an edge without a reload
    CHECK(w.See(6, 3));                    // a reload
    CHECK(!w.See(6, 3));
    // the hold is kept when her first complete CARRY after the change still lists the piece held for her (her same slot)
    Carry c;
    c.complete = true, c.serial = 6, c.epoch = 3;
    c.it[0].slot = 400, c.it[0].code = 0x1929C0AE, c.it[0].where = 3, c.it[0].flags = kCarryHeld;
    c.it[1].slot = 401, c.it[1].code = 0x07F1BC97, c.it[1].where = 1, c.it[1].flags = kCarryHers;  // carried, not held for her
    c.n = 2;
    bool used[kCarryMax] = {};
    CHECK(RecheckMatch(c, 400, 0x1929C0AE, used) == 0 && used[0]);
    // released when it does not: not listed at all, or listed but not held for her (her reloaded save's own piece of that code)
    bool used2[kCarryMax] = {};
    CHECK(RecheckMatch(c, 401, 0x07F1BC97, used2) == -1);
    CHECK(RecheckMatch(c, 500, 0x0BADC0DE, used2) == -1);
    // after a reload her slots start over: any held item of that NameCode keeps it (the hold follows the new slot)
    bool used3[kCarryMax] = {};
    CHECK(RecheckMatch(c, 999, 0x1929C0AE, used3) == 0);
    // two holds of one NameCode never share one item: the second is released
    CHECK(RecheckMatch(c, 998, 0x1929C0AE, used3) == -1);
    // the same slot wins over another held item of that NameCode
    c.it[2] = c.it[0], c.it[2].slot = 402, c.n = 3;
    bool used4[kCarryMax] = {};
    CHECK(RecheckMatch(c, 402, 0x1929C0AE, used4) == 2 && RecheckMatch(c, 400, 0x1929C0AE, used4) == 0);
    // an empty complete CARRY (her reloaded Sam carries nothing): every hold is released
    Carry none;
    none.complete = true;
    CHECK(RecheckMatch(none, 400, 0x1929C0AE, nullptr) == -1);
    Hold h;
    CHECK(!h.recheck);
}

void TestOrderKey() {
    CHECK(std::strstr(OrderKeyText(0, true, 0), "no order key"));
    CHECK(std::strstr(OrderKeyText(0, true, 0x1234), "GAINED"));
    CHECK(std::strstr(OrderKeyText(5, true, 6), "CHANGED"));
    CHECK(std::strstr(OrderKeyText(5, true, 5), "same"));
    CHECK(std::strstr(OrderKeyText(0, false, 0), "not read"));
}
}  // namespace

int main() {
    TestDecide();
    TestHolds();
    TestSteps();
    TestListHasHeld();
    TestPickedWire();
    TestOrderKey();
    TestCarryWire();
    TestCarryWhere();
    TestHerFrom();
    TestEpoch();
    std::printf("lost_take_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
