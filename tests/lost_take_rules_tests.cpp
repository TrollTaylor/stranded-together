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

// r16 (B2, cargo_menu_ground): H5, his open cargo menu adopts his held piece: it reads ground (WhereOf), so the hold never ends
// with a 'show' while she still carries hers; her DROP's move that waits for the menu pins the hold (no show, no move).
void TestMenuGroundHold() {
    W::WhereIn m;
    m.read = true, m.valid_state = true, m.held = 0xC, m.has_holder = true, m.holder_read = true, m.carrier_type = 0xC, m.has_entity = true;
    Hold x;
    x.used = true, x.hide_ms = 1e18;
    CHECK(StepOf(x, Her::held, W::WhereOf(m), 1000) == Step::show);  // cargo_menu_ground=0: the v1.0.11 H5 (two pieces)
    m.menu_ground = true;
    CHECK(StepOf(x, Her::held, W::WhereOf(m), 1000) == Step::none);
    CHECK(StepOf(x, Her::dropped, W::WhereOf(m), 1000) == Step::move);  // a loose drop moves it as before
    // the pin: her DROP's move waits; missing past the grace, dropped, even unreadable: hidden only
    x.menu_wait_ms = 50000, x.hide_ms = 30000;
    CHECK(StepOf(x, Her::missing, W::Where::ground, 1000) == Step::none);
    CHECK(StepOf(x, Her::missing, W::Where::ground, 1000 + kDropGraceMs + 1, kDropGraceMs) == Step::none);
    CHECK(StepOf(x, Her::dropped, W::Where::ground, 2000) == Step::none);
    CHECK(StepOf(x, Her::held, W::Where::other, 3000) == Step::none);
    CHECK(StepOf(x, Her::missing, W::Where::ground, 30000, kDropGraceMs) == Step::hide);
    CHECK(StepOf(x, Her::held, W::Where::on_sam, 3000) == Step::took);  // he picked it up anyway: the hold ends (TAKE)
    // the pin ran out (no resend of her DROP): the steps as before
    CHECK(StepOf(x, Her::missing, W::Where::ground, 50000, kDropGraceMs) == Step::hide);  // the grace starts now
    CHECK(StepOf(x, Her::missing, W::Where::ground, 50000 + kDropGraceMs, kDropGraceMs) == Step::show);
}

// r20 (B1, cargo_hold_menu): no hold ends under his cargo menu; `away` (no entity) keeps it; another carrier's slot is his only
// when this menu put it there.
// r22 (A): which order key keeps his piece from being held for her.
void TestOrderBlocksHold() {
    const std::uint64_t id = 0x200000000098EDA8ull;
    CHECK(!OrderBlocksHold(0, 0) && !OrderBlocksHold(0, id));
    CHECK(!OrderBlocksHold(id, id));                         // his game's own order of a lost package: its key is its cargo id
    CHECK(OrderBlocksHold(id, 0x200000000098EDA9ull));       // the lost order of another piece
    CHECK(OrderBlocksHold(id, 0));                           // its cargo id not read: as before
    CHECK(OrderBlocksHold(0x64, 0x64) && OrderBlocksHold(0x64, id));  // a small order id
    CHECK(OrderBlocksHold(0x4000000000000123ull, 0x4000000000000123ull));  // bit 62
    CHECK(OrderBlocksHold(0x6000000000000123ull, 0x6000000000000123ull));  // bits 61 and 62
}
// r22 (B): a hold that began in his cargo menu, after that menu.
void TestMenuNewSteps() {
    using P = W::Where;
    CHECK(MenuUsedUp(true, true, P::unknown) && MenuUsedUp(true, false, P::other) && MenuUsedUp(true, true, P::other));
    CHECK(!MenuUsedUp(true, false, P::unknown));  // gone without having left the ground in the menu: not taken by him
    CHECK(!MenuUsedUp(true, true, P::ground) && !MenuUsedUp(true, true, P::away));
    for (const P w : {P::unknown, P::ground, P::on_sam, P::shared_vehicle, P::other, P::away}) CHECK(!MenuUsedUp(false, true, w));
    for (const P w : {P::unknown, P::other, P::on_sam, P::ground}) {
        Hold x;
        x.used = x.menu_new = x.menu_his = true, x.hide_ms = 5000;
        MenuNow m;
        m.on = true, m.used_up = MenuUsedUp(x.menu_new, x.menu_his, w);
        CHECK(StepOf(x, Her::held, w, 1000, kGoneGraceMs, m) == (w == P::ground ? Step::none : Step::took));
        m.up = true;
        CHECK(StepOf(x, Her::held, w, 1000, kGoneGraceMs, m) == Step::none);  // never while it is up
    }
}
void TestHoldMenuSteps() {
    using P = W::Where;
    const P all[] = {P::unknown, P::ground, P::on_sam, P::shared_vehicle, P::other, P::away};
    const Her hers[] = {Her::held, Her::dropped, Her::missing, Her::unknown};
    MenuNow up;
    up.on = true, up.up = true;
    for (const P w : all)
        for (const Her h : hers) {
            Hold x;
            x.used = true, x.hide_ms = 5000, x.missing_ms = 1;
            CHECK(StepOf(x, h, w, 1000, kGoneGraceMs, up) == Step::none);
            CHECK(x.missing_ms < 0);  // her missing time does not count under a menu
            CHECK(StepOf(x, h, w, 5000 + 10 * kDropGraceMs, kGoneGraceMs, up) == Step::hide);
        }
    // r20 review fix: a hold something else ended under the menu: never shown while it is up; then shown where it lies (also with no
    // entity yet, and with the link down whatever his piece is), but a piece the menu took is the hold's own step's (`took`)
    for (const P w : all)
        for (const bool peer : {false, true}) {
            CHECK(ReleaseStep(up, peer, w) == ReleaseDo::wait);
            MenuNow closed;
            closed.on = true;
            const bool lies = w == P::ground || w == P::away;
            CHECK(ReleaseStep(closed, peer, w) == (peer && !lies ? ReleaseDo::step : ReleaseDo::show));
        }
    // away: with or without a menu seen, whatever hers says: hidden on, never shown, moved or taken
    MenuNow down;
    down.on = true;
    for (const Her h : hers) {
        Hold x;
        x.used = true, x.hide_ms = 5000;
        CHECK(StepOf(x, h, P::away, 1000, kGoneGraceMs, down) == Step::none);
        CHECK(StepOf(x, h, P::away, 1e9, kGoneGraceMs, down) == Step::hide);
    }
    // the close, settled: on the ground the hold goes on; on his Sam or in his vehicle: took
    Hold x;
    x.used = true, x.hide_ms = 1e18;
    CHECK(StepOf(x, Her::held, P::ground, 1000, kGoneGraceMs, down) == Step::none);
    CHECK(StepOf(x, Her::held, P::on_sam, 1000, kGoneGraceMs, down) == Step::took);
    CHECK(StepOf(x, Her::held, P::shared_vehicle, 1000, kGoneGraceMs, down) == Step::took);
    CHECK(StepOf(x, Her::held, P::unknown, 1000, kGoneGraceMs, down) == Step::show);
    CHECK(StepOf(x, Her::dropped, P::ground, 1000, kGoneGraceMs, down) == Step::move);
    // another carrier's slot: only the one this menu put it in, and only when TAKE can go
    CHECK(MenuTookSlot(true, 0x10, 0x10, true));
    CHECK(!MenuTookSlot(false, 0x10, 0x10, true));  // it did not lie there when the menu opened
    CHECK(!MenuTookSlot(true, 0, 0x10, true));      // reached after the close: a MULE, a delivery
    CHECK(!MenuTookSlot(true, 0x10, 0x20, true));   // moved on since
    CHECK(!MenuTookSlot(true, 0x10, 0x10, false));  // cargo_give off: no TAKE
    CHECK(StepOf(x, Her::held, P::other, 1000, kGoneGraceMs, down) == Step::show);  // a MULE's or a delivery's slot: as before
    MenuNow slot = down;
    slot.took_slot = true;
    CHECK(StepOf(x, Her::held, P::other, 1000, kGoneGraceMs, slot) == Step::took);
    CHECK(StepOf(x, Her::held, P::ground, 1000, kGoneGraceMs, slot) == Step::none);
    x.job = true;  // the job pin comes first
    CHECK(StepOf(x, Her::held, P::other, 1000, kGoneGraceMs, slot) == Step::none);
    x.job = false;
    slot.on = false;  // the key off: v1.0.15
    CHECK(StepOf(x, Her::held, P::other, 1000, kGoneGraceMs, slot) == Step::show);
    // her pick-up of a piece with no entity: held (never "his first")
    In in = Ok();
    in.his = P::away;
    CHECK(Decide(in) == Why::ok);
    in.his = P::other;
    CHECK(Decide(in) == Why::his_held);
}

// r16 (B3, delivery_lost=3): the hold of a piece his game's lost job delivers is pinned (C4): her CARRY no longer lists her
// delivered copy, but the hold never shows or moves his piece while the job waits; only his own pick-up ends it.
void TestJobPin() {
    Hold x;
    x.used = true, x.job = true, x.hide_ms = 30000;
    CHECK(StepOf(x, Her::missing, W::Where::ground, 1000) == Step::none);
    CHECK(StepOf(x, Her::missing, W::Where::ground, 1000 + kDropGraceMs + 1, kDropGraceMs) == Step::none);
    CHECK(StepOf(x, Her::dropped, W::Where::ground, 2000) == Step::none);  // never moved
    CHECK(StepOf(x, Her::unknown, W::Where::other, 2000) == Step::none);   // never shown
    CHECK(StepOf(x, Her::missing, W::Where::ground, 30000) == Step::hide);
    CHECK(StepOf(x, Her::held, W::Where::on_sam, 3000) == Step::took);     // he picked it up anyway: the job finds no hold
    x.job = false;
    x.hide_ms = 1e18;
    CHECK(StepOf(x, Her::missing, W::Where::ground, 100000, kDropGraceMs) == Step::none);  // unpinned: the grace starts
    CHECK(StepOf(x, Her::missing, W::Where::ground, 100000 + kDropGraceMs, kDropGraceMs) == Step::show);
    CHECK(std::strlen(StepText(Step::delivered)) > 0);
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

void TestKeepPlan() {
    // r16 (B1): every memo entry goes into the keep on a serial change, HerCarries ignored (C2); released / left (C3) / full skipped
    KeepIn in;
    in.on = true, in.serial_changed = true, in.used = true;
    CHECK(KeepPlan(in) == KeepWhy::keep);
    KeepIn x = in;
    x.used = false;
    CHECK(KeepPlan(x) == KeepWhy::empty);
    x = in, x.on = false;
    CHECK(KeepPlan(x) == KeepWhy::off);
    x = in, x.serial_changed = false;  // an edge without a reload: the v1.0.11 re-check keeps her slots
    CHECK(KeepPlan(x) == KeepWhy::no_serial);
    x = in, x.released = true;
    CHECK(KeepPlan(x) == KeepWhy::released);
    x = in, x.left = true;  // her DROP / GONE went out before the load: never restored (no second copy)
    CHECK(KeepPlan(x) == KeepWhy::left);
    x = in, x.kept = kHoldMax - 1;
    CHECK(KeepPlan(x) == KeepWhy::keep);
    x.kept = kHoldMax;
    CHECK(KeepPlan(x) == KeepWhy::full);
    CHECK(std::strstr(KeepWhyText(KeepWhy::left), "DROP"));
}

void TestKeepMatch() {
    const std::uint64_t lost = 0x2000000000098EDAull, lost2 = 0x2000000000098EDBull;
    CHECK(LostId(lost) && !LostId(0x1234) && !LostId(0x4000000000000000ull) && !LostId(0));
    const float pick[3] = {-1290.43f, 263.81f, 364.25f};
    TwinCand c[5];
    c[0].idx = 10, c[0].code = 0x1929C0AE, c[0].cargo_id = lost2, c[0].pos[0] = -1290.4f, c[0].pos[1] = 263.8f, c[0].pos[2] = 364.2f;  // same place, another lost id
    c[1].idx = 11, c[1].code = 0x1929C0AE, c[1].cargo_id = lost, c[1].pos[0] = 500, c[1].pos[1] = 500, c[1].pos[2] = 0;                // the same lost id, far
    c[2].idx = 12, c[2].code = 0x07F1BC97, c[2].cargo_id = 0, c[2].pos[0] = -1290.4f, c[2].pos[1] = 263.8f, c[2].pos[2] = 364.2f;      // another NameCode
    bool used[5] = {};
    KeepTwin t = KeepMatch(c, 3, 0x1929C0AE, lost, pick, true, used);
    CHECK(t.cand == 1 && t.by_id && !t.waits_menu && used[1]);  // the lost id first, at any distance
    t = KeepMatch(c, 3, 0x1929C0AE, lost, pick, true, used);    // a second entry with that id: the id is used: the place
    CHECK(t.cand == 0 && !t.by_id && t.dist >= 0 && t.dist < 0.2f && used[0]);
    t = KeepMatch(c, 3, 0x1929C0AE, lost, pick, true, used);  // nothing left
    CHECK(t.cand < 0);
    bool u2[5] = {};
    t = KeepMatch(c, 3, 0x1929C0AE, 0x55, pick, true, u2);  // not a lost id: by the place only (never by a plain id)
    CHECK(t.cand == 0 && !t.by_id);
    bool u3[5] = {};
    t = KeepMatch(c, 3, 0x1929C0AE, 0x55, pick, false, u3);  // no pick-up place known and no lost id: no twin (the give)
    CHECK(t.cand < 0);
    // farther than kTwinM from her pick-up place: not a twin
    TwinCand far[1];
    far[0].idx = 20, far[0].code = 0x2A49BC9E, far[0].pos[0] = 3, far[0].pos[1] = 0, far[0].pos[2] = 0;
    const float zero[3] = {0, 0, 0};
    bool u4[1] = {};
    CHECK(KeepMatch(far, 1, 0x2A49BC9E, 0, zero, true, u4).cand < 0);
    far[0].pos[0] = 1.2f;
    t = KeepMatch(far, 1, 0x2A49BC9E, 0, zero, true, u4);
    CHECK(t.cand == 0 && !t.waits_menu);
    // a twin in the cargo menu's ground carrier: found, but it waits (C9)
    bool u5[1] = {};
    far[0].menu_ground = true;
    t = KeepMatch(far, 1, 0x2A49BC9E, 0, zero, true, u5);
    CHECK(t.cand == 0 && t.waits_menu);
    CHECK(KeepMatch(nullptr, 0, 1, 0, zero, true, nullptr).cand < 0);
}

void TestKeepNext() {
    KeepView v;
    v.since = 1000, v.now = 2000, v.st_ms = 1000;
    CHECK(KeepNext(v) == KeepDo::wait);  // her world's passes are not over
    v.ready = true;
    CHECK(KeepNext(v) == KeepDo::give);  // no twin: a fresh copy
    v.twin = true;
    CHECK(KeepNext(v) == KeepDo::take);
    v.twin_menu = true;
    CHECK(KeepNext(v) == KeepDo::wait);  // in the menu's ground carrier: waits
    v.twin_menu = false, v.take_off = true;
    CHECK(KeepNext(v) == KeepDo::give);  // the take path is off
    v.take_off = false;
    v.st = KeepSt::taking, v.st_ms = 2000, v.now = 3000;
    CHECK(KeepNext(v) == KeepDo::wait);
    v.on_sam = true;
    CHECK(KeepNext(v) == KeepDo::taken);
    v.on_sam = false, v.now = 2000 + kKeepConfirmMs;
    CHECK(KeepNext(v) == KeepDo::give);  // not on her Sam within 10 s: the give
    v.st = KeepSt::giving, v.st_ms = v.now;
    CHECK(KeepNext(v) == KeepDo::wait);
    v.on_sam = true;
    CHECK(KeepNext(v) == KeepDo::given);
    v.on_sam = false, v.now = v.st_ms + kKeepGiveMs;
    CHECK(KeepNext(v) == KeepDo::fail);  // the give not seen within 15 s
    // the 45 s cap from the serial change
    KeepView w;
    w.since = 0, w.now = kKeepMaxMs, w.ready = false;
    CHECK(KeepNext(w) == KeepDo::fail);
    w.st = KeepSt::taking, w.on_sam = true;  // landed at the cap: still taken
    CHECK(KeepNext(w) == KeepDo::taken);
    w.st = KeepSt::taken;
    CHECK(KeepNext(w) == KeepDo::wait && KeepDone(w.st) && KeepDone(KeepSt::given) && KeepDone(KeepSt::failed) && !KeepDone(KeepSt::giving));
    // her CARRY (and her steady start) wait while an entry is pending, at most 45 s
    CHECK(KeepHoldsCarry(1, 1000, 0) && !KeepHoldsCarry(0, 1000, 0) && !KeepHoldsCarry(3, kKeepMaxMs, 0) && KeepHoldsCarry(3, kKeepMaxMs - 1, 0));
    CHECK(std::strstr(KeepStText(KeepSt::taken), "re-taken"));
}

// r16 fixer (review): a 'released' after his reload names her slot before her load: the sid names the restored entry
void TestReleasedNames() {
    CHECK(ReleasedNames(40, 7, 0xAA, 12, 7, 0xAA));    // pre-load slot 12, restored at 40: the sid matches
    CHECK(!ReleasedNames(40, 7, 0xAA, 12, 7, 0xBB));   // another NameCode
    CHECK(!ReleasedNames(12, 8, 0xAA, 12, 7, 0xAA));   // the same slot, another piece (sids disagree)
    CHECK(ReleasedNames(12, 0, 0xAA, 12, 7, 0xAA));    // no sid on her side: the slot
    CHECK(ReleasedNames(12, 7, 0xAA, 12, 0, 0xAA));    // no sid in the message: the slot
    CHECK(!ReleasedNames(40, 0, 0xAA, 12, 0, 0xAA));   // neither: the slot must match
}
// r16 fixer (review): a take / give landing after the keep stopped waiting for it
void TestKeepLate() {
    CHECK(KeepLateNext(false, false, false, false) == KeepLateDo::none);
    CHECK(KeepLateNext(false, true, true, true) == KeepLateDo::stop);
    CHECK(KeepLateNext(true, false, false, false) == KeepLateDo::adopt);  // the entry failed: the late piece is the restored one
    CHECK(KeepLateNext(true, true, false, false) == KeepLateDo::del);     // the host ended the hold: never two
    CHECK(KeepLateNext(true, false, true, false) == KeepLateDo::del);     // its copy is on her Sam already (the give after the twin)
    CHECK(KeepLateNext(true, false, false, true) == KeepLateDo::adopt);   // landed counts even at the expiry tick
    // the scan's useful candidates: the same lost id anywhere, or that NameCode within kTwinM of her pick-up place
    KeepWant w[2];
    w[0].code = 0x1929C0AE, w[0].cid = (1ull << 61) | 0x98EDAC;
    w[1].code = 0x1929C0AE, w[1].pick_known = true, w[1].pick[0] = 100, w[1].pick[1] = 200, w[1].pick[2] = 10;
    const float far[3] = {5000, 5000, 0}, near_pick[3] = {100.5f, 200, 10}, off[3] = {103, 200, 10};
    CHECK(KeepCandWanted(0x1929C0AE, (1ull << 61) | 0x98EDAC, far, w, 2));  // by id, far away
    CHECK(!KeepCandWanted(0x1929C0AE, 0x1234, far, w, 2));                  // a far piece of a common NameCode: not kept
    CHECK(KeepCandWanted(0x1929C0AE, 0x1234, near_pick, w, 2));
    CHECK(!KeepCandWanted(0x1929C0AE, 0x1234, off, w, 2));                  // 3 m off
    CHECK(!KeepCandWanted(0x11111111, (1ull << 61) | 0x98EDAC, far, w, 2)); // another NameCode
    CHECK(!KeepCandWanted(0x1929C0AE, 0, near_pick, nullptr, 2));
    // the cutscene's shift of the cap
    CHECK(KeepCutShift(250, 0) == 250 && KeepCutShift(0, 0) == 0 && KeepCutShift(-1, 0) == 0 && KeepCutShift(5000, 0) == 0);
    CHECK(KeepCutShift(250, kKeepCutMaxMs - 100) == 100 && KeepCutShift(250, kKeepCutMaxMs) == 0);
}
void TestKeepReleased() {
    // C11: a 'released' deletes her restored copy only when that slot still holds it, undelivered, on her Sam
    KeepRelIn r;
    r.restored = true, r.same_code = true, r.same_id = true, r.on_sam = true;
    CHECK(KeepReleasedDeletes(r));
    KeepRelIn x = r;
    x.restored = false;
    CHECK(!KeepReleasedDeletes(x));
    x = r, x.same_code = false;  // the slot reused
    CHECK(!KeepReleasedDeletes(x));
    x = r, x.same_id = false;
    CHECK(!KeepReleasedDeletes(x));
    x = r, x.on_sam = false;  // she put it down (her DROP moved his piece): nothing deleted
    CHECK(!KeepReleasedDeletes(x));
    x = r, x.delivered = true;  // her sandbox delivered it
    CHECK(!KeepReleasedDeletes(x));
    x = r, x.his_gone = true;  // r22: his piece is gone from his world: hers is the only one
    CHECK(!KeepReleasedDeletes(x));
    CHECK(KeepNoPick(true) && !KeepNoPick(false));
}
}  // namespace

int main() {
    TestDecide();
    TestHolds();
    TestSteps();
    TestMenuGroundHold();
    TestHoldMenuSteps();
    TestOrderBlocksHold();
    TestMenuNewSteps();
    TestJobPin();
    TestListHasHeld();
    TestPickedWire();
    TestOrderKey();
    TestCarryWire();
    TestCarryWhere();
    TestHerFrom();
    TestEpoch();
    TestKeepPlan();
    TestKeepMatch();
    TestKeepNext();
    TestKeepReleased();
    TestReleasedNames();
    TestKeepLate();
    std::printf("lost_take_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
