// The guest's storage refusals, the pure part (native/mod/store_guard_rules.hpp; round 43 M9 G70 + G72 phase 1). No game.
#include <cstdio>
#include <cstring>

#include "store_guard_rules.hpp"

using namespace st::sgrules;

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

Loc L(std::uint8_t c, std::uint8_t s) { return Loc{c, s}; }

void TestGate() {
    CHECK(GateOf(0, true, true) == Gate::off_solo);
    CHECK(GateOf(1, true, true) == Gate::off_host);  // the host is never touched
    CHECK(GateOf(2, true, false) == Gate::off_switch);
    CHECK(GateOf(2, false, true) == Gate::off_host_save);
    CHECK(GateOf(2, true, true) == Gate::on);
    CHECK(std::strcmp(GateText(Gate::on), "on") == 0);
    CHECK(std::strstr(GateText(Gate::off_host), "host") != nullptr);
}

void TestBoxes() {
    CHECK(BoxOf(L(kCarTerminal, kSlotPrivate)) == Box::locker);
    CHECK(BoxOf(L(kCarPrivateRoom, 0)) == Box::locker);
    CHECK(BoxOf(L(kCarTerminal, kSlotPublic)) == Box::shared);
    CHECK(BoxOf(L(kCarTerminal, kSlotPublicReceived)) == Box::shared);
    CHECK(BoxOf(L(kCarPost, kSlotPrivate)) == Box::post);  // a postbox's own slots are the post's, not the locker's
    CHECK(BoxOf(L(kCarPost, kSlotPublic)) == Box::post);
    CHECK(BoxOf(L(kCarMulePost, kSlotPrivate)) == Box::mule);
    CHECK(BoxOf(L(kCarMule, 0x18)) == Box::mule);
    CHECK(BoxOf(L(kCarTerminal, kSlotShelfDonation)) == Box::recycle);
    CHECK(BoxOf(L(kCarTerminal, kSlotShelfBridgesDonation)) == Box::donation);
    // not boxes: her Sam, the ground, vehicles, the order / delivery shelves
    CHECK(BoxOf(L(kCarSam, kSlotBackPack)) == Box::none);
    CHECK(BoxOf(L(kCarGround, 0)) == Box::none);
    CHECK(BoxOf(L(3, 0x0B)) == Box::none);
    CHECK(BoxOf(L(kCarTerminal, kSlotShelfOrder)) == Box::none);
    CHECK(BoxOf(L(kCarTerminal, kSlotShelfCommit)) == Box::none);
    CHECK(BoxOf(L(kCarTerminal, 0x46)) == Box::none);
    CHECK(std::strcmp(BoxName(Box::mule), "MULE post") == 0);
}

void TestClassify() {
    const Loc sam = L(kCarSam, kSlotBackPack), locker = L(kCarTerminal, kSlotPrivate), shared = L(kCarTerminal, kSlotPublic),
              post = L(kCarPost, kSlotPrivate), mule = L(kCarMulePost, kSlotPrivate), shelf = L(kCarTerminal, kSlotShelfDonation),
              order = L(kCarTerminal, kSlotShelfOrder), commit = L(kCarTerminal, kSlotShelfCommit), truck = L(3, 0x0B);
    // takes
    Verdict v = Classify(&locker, 1, sam);
    CHECK(v.kind == Kind::take && v.box == Box::locker && v.Refused());
    v = Classify(&post, 1, sam);
    CHECK(v.kind == Kind::take && v.box == Box::post);
    v = Classify(&mule, 1, truck);
    CHECK(v.kind == Kind::take && v.box == Box::mule);
    v = Classify(&shared, 1, sam);
    CHECK(v.kind == Kind::take && v.box == Box::shared);
    // stores
    v = Classify(&sam, 1, locker);
    CHECK(v.kind == Kind::store && v.box == Box::locker);
    v = Classify(&sam, 1, post);
    CHECK(v.kind == Kind::store && v.box == Box::post);
    v = Classify(&locker, 1, shared);  // her locker into the shared one: a store into the shared locker
    CHECK(v.kind == Kind::store && v.box == Box::shared);
    // recycling
    v = Classify(&sam, 1, shelf);
    CHECK(v.kind == Kind::recycle && v.box == Box::recycle);
    v = Classify(&locker, 1, shelf);
    CHECK(v.kind == Kind::recycle && v.box == Box::recycle);
    v = Classify(&sam, 1, L(kCarTerminal, kSlotShelfBridgesDonation));
    CHECK(v.kind == Kind::recycle && v.box == Box::donation);
    // allowed: her own carriers, the order shelves, the delivery commit shelf, a piece back off the recycle shelf
    CHECK(!Classify(&sam, 1, truck).Refused());
    CHECK(!Classify(&truck, 1, sam).Refused());
    CHECK(!Classify(&order, 1, sam).Refused());
    CHECK(!Classify(&sam, 1, commit).Refused());
    CHECK(!Classify(&shelf, 1, sam).Refused());
    CHECK(!Classify(nullptr, 0, sam).Refused());
    // a list: one box piece among hers refuses the move
    const Loc mixed[3] = {sam, truck, locker};
    v = Classify(mixed, 3, sam);
    CHECK(v.kind == Kind::take && v.box == Box::locker);
    const Loc mine[2] = {sam, truck};
    CHECK(!Classify(mine, 2, L(kCarSam, 2)).Refused());
}

void TestText() {
    CHECK(std::strstr(Text(Verdict{Kind::take, Box::locker}), "private locker") != nullptr);
    CHECK(std::strstr(Text(Verdict{Kind::take, Box::locker}), "Nothing was taken") != nullptr);
    CHECK(std::strstr(Text(Verdict{Kind::store, Box::locker}), "Nothing was stored") != nullptr);
    CHECK(std::strstr(Text(Verdict{Kind::take, Box::post}), "postbox") != nullptr);
    CHECK(std::strstr(Text(Verdict{Kind::take, Box::mule}), "MULE") != nullptr);
    CHECK(std::strstr(Text(Verdict{Kind::recycle, Box::recycle}), "Nothing was recycled") != nullptr);
    CHECK(std::strstr(Text(Verdict{Kind::recycle, Box::donation}), "Nothing was donated") != nullptr);
    CHECK(std::strlen(Text(Verdict{})) == 0);
    for (int k = 1; k <= 3; ++k)
        for (unsigned b = 1; b < kBoxes; ++b) {
            const Verdict v{static_cast<Kind>(k), static_cast<Box>(b)};
            if (v.kind == Kind::recycle && v.box != Box::recycle && v.box != Box::donation) continue;
            if (v.kind != Kind::recycle && (v.box == Box::recycle || v.box == Box::donation)) continue;
            CHECK(std::strncmp(Text(v), "Co-op: ", 7) == 0);
            CHECK(std::strlen(Text(v)) < 96);  // one short info-log line
        }
    CHECK(std::strcmp(KindName(Kind::recycle), "recycle") == 0);
}

void TestThrottle() {
    Throttle t;
    const Verdict take{Kind::take, Box::locker}, store{Kind::store, Box::locker}, rec{Kind::recycle, Box::recycle};
    CHECK(t.Allow(take, 1000));
    CHECK(!t.Allow(take, 1500));  // the menu's second try of the same press
    CHECK(t.Allow(store, 1500));  // another kind: its own line
    CHECK(t.Allow(rec, 1600));
    CHECK(!t.Allow(take, 1000 + kRepeatMs - 1));
    CHECK(t.Allow(take, 1000 + kRepeatMs));
    CHECK(!t.Allow(Verdict{}, 99999));
    Throttle u;
    CHECK(u.Allow(take, 0));  // the first ever line at t = 0
    CHECK(!u.Allow(take, 10));
}

void TestCounts() {
    Counts c;
    c.Add(Kind::take), c.Add(Kind::take), c.Add(Kind::store), c.Add(Kind::recycle), c.Add(Kind::none);
    CHECK(c.take == 2 && c.store == 1 && c.recycle == 1 && c.Total() == 4);
    std::uint32_t a = kFnvSeed, b = kFnvSeed;
    a = Fnv(a, 1), a = Fnv(a, 2);
    b = Fnv(b, 2), b = Fnv(b, 1);
    CHECK(a != b && a != kFnvSeed);
    CHECK(Fnv(kFnvSeed, 7) == Fnv(kFnvSeed, 7));
}
}  // namespace

// round 50 (r14): the carried passenger's menu moves (ride_cargo_guard)
void TestRide() {
    const Loc pack{kCarSam, kSlotBackPack}, pack2{kCarSam, 2}, truck{5, 69}, roadster{3, 0}, ground{kCarGround, 0};
    RideIn on;
    on.guard = true, on.carried = true;
    // off (the key, or not carried): nothing refused, whatever the move
    RideIn off = on;
    off.guard = false;
    CHECK(RideMoveOf(off, &pack, 1, ground) == RideMove::none);
    RideIn walk = on;
    walk.carried = false;
    CHECK(RideMoveOf(walk, &pack, 1, ground) == RideMove::none && RideMoveOf(walk, &pack, 1, truck) == RideMove::none &&
          RideMoveOf(walk, &truck, 1, pack) == RideMove::none);
    // carried: to the ground, onto the vehicle, from the vehicle: refused
    CHECK(RideMoveOf(on, &pack, 1, ground) == RideMove::to_ground);
    CHECK(RideMoveOf(on, &truck, 1, ground) == RideMove::to_ground);
    CHECK(RideMoveOf(on, &pack, 1, truck) == RideMove::to_other && RideMoveOf(on, &pack, 1, roadster) == RideMove::to_other);
    CHECK(RideMoveOf(on, &truck, 1, pack) == RideMove::from_other);
    const Loc mixed[2] = {pack, truck};
    CHECK(RideMoveOf(on, mixed, 2, pack2) == RideMove::from_other);
    // rearranging his own pack: allowed; an empty list judged on the destination only
    CHECK(RideMoveOf(on, &pack, 1, pack2) == RideMove::none);
    CHECK(RideMoveOf(on, nullptr, 0, pack) == RideMove::none && RideMoveOf(on, nullptr, 0, ground) == RideMove::to_ground);
    CHECK(std::strcmp(RideMoveName(RideMove::none), "allowed") == 0 && std::strstr(RideMoveText(), "Nothing was moved"));
}

int main() {
    TestRide();
    TestGate();
    TestBoxes();
    TestClassify();
    TestText();
    TestThrottle();
    TestCounts();
    std::printf("store_guard_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
