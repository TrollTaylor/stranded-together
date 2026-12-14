// lost_take, the pure part (native/mod/lost_take_rules.hpp; round 50, r14). No game.
#include <cstdio>
#include <cstring>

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
    for (std::uint8_t k = 1; k <= 3; ++k) {  // body bag, bomb, living cargo
        in = Ok(), in.kase = k;
        CHECK(Decide(in) == Why::hazard);
    }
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
    b[6] = 5;
    CHECK(!DecodePicked(b, n, r));
    CHECK(EncodePicked(m, b, kPickedSize - 1) == 0);  // no room
    m.verdict = static_cast<Picked>(0);
    CHECK(EncodePicked(m, b, sizeof(b)) == 0);
    // the types do not collide with world cargo's (1-3), the hand-over's / delivery's / vehicles' / theft's (4-9), the give's (10-12)
    static_assert(kTypePicked > W::kTypeGiveHello, "a new BAG1 type");
    for (int v = 1; v <= 4; ++v) CHECK(std::strcmp(PickedText(static_cast<Picked>(v)), "?") != 0);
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
    std::printf("lost_take_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
