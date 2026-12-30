// Round 42 (M8 G62): the guest's own kit across loads of the host's save, the pure part (native/mod/kit_rules.hpp): the
// gate, what counts, the snapshot guard, the difference (added, removed, kept), the log text. No game.
#include <cstdio>
#include <cstring>
#include <string>

#include "kit_rules.hpp"

using namespace st::kitrules;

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

constexpr std::uint32_t kSticky = 446870126u, kHematic1 = 1354087217u, kBlood = 336212924u, kPcc1 = 386219546u,
                        kHandgun2 = 1297289994u, kBoots3 = 554257443u, kSkeleton3 = 593138578u, kMorphine = 709475486u;

Kit Make(std::initializer_list<std::pair<std::uint32_t, int>> l) {
    Kit k;
    k.read = true;
    for (const auto& p : l)
        for (int i = 0; i < p.second; ++i) Add(k, p.first);
    return k;
}

void TestMode() {
    CHECK(ModeOf(0) == Mode::off && ModeOf(1) == Mode::restore && ModeOf(2) == Mode::log && ModeOf(7) == Mode::restore);
    int v = -1;
    CHECK(ParseMode("0", &v) && v == 0);
    CHECK(ParseMode("2", &v) && v == 2);
    CHECK(!ParseMode("3", &v) && v == 2);
    CHECK(!ParseMode("", &v) && !ParseMode("1 ", &v) && !ParseMode("on", &v));
    CHECK(std::strcmp(ModeName(Mode::restore), "restore") == 0);
}

void TestGate() {
    // only the host_save=1 guest on her redirected sandbox
    CHECK(Gate(2, true, true, Mode::restore) == nullptr);
    CHECK(Gate(2, true, true, Mode::log) == nullptr);
    CHECK(Gate(2, true, true, Mode::off) != nullptr);
    CHECK(Gate(1, true, true, Mode::restore) != nullptr);   // never the host
    CHECK(Gate(0, true, true, Mode::restore) != nullptr);   // solo
    CHECK(Gate(2, false, true, Mode::restore) != nullptr);  // host_save=0: her own real save
    CHECK(Gate(2, true, false, Mode::restore) != nullptr);  // never a real save
}

void TestWhatCounts() {
    // every consumable is on the allow list, none twice
    const std::size_t n = sizeof(kConsumable) / sizeof(kConsumable[0]);
    for (std::size_t i = 0; i < n; ++i) {
        CHECK(st::giverules::Find(kConsumable[i]) != nullptr);
        for (std::size_t j = i + 1; j < n; ++j) CHECK(kConsumable[i] != kConsumable[j]);
    }
    CHECK(Consumable(kHematic1) && Consumable(kBlood) && Consumable(kPcc1));
    CHECK(!Consumable(kSticky) && !Consumable(kHandgun2) && !Consumable(kBoots3) && !Consumable(kSkeleton3));
    // in her kit: allow-listed, list item read, not the host's
    CHECK(InKit(true, kSticky, 1, 2, 0, 0));
    CHECK(InKit(true, kHematic1, 1, 0, 0, 0));
    CHECK(!InKit(false, kSticky, 1, 2, 0, 0));      // list item not read
    CHECK(!InKit(true, kMorphine, 0, 0, 20, 0));    // order cargo, not on the list anyway
    CHECK(!InKit(true, kBlood, 0, 0, 20, 0));       // an allow-listed code with an order link is the host's
    CHECK(!InKit(true, kBlood, 0, 6, 0, 0));        // a body bag case without an order: the host's (hazard)
    CHECK(InKit(true, kBlood, 0, 0, 0, 0));         // no order link: hers
    CHECK(!InKit(true, 12345u, 1, 0, 0, 0));        // not on the list
}

void TestKit() {
    Kit k = Make({{kSticky, 1}, {kHematic1, 2}});
    CHECK(k.codes == 2 && k.pieces == 3 && CountOf(k, kHematic1) == 2 && CountOf(k, kBlood) == 0);
    Kit k2 = Make({{kHematic1, 2}, {kSticky, 1}});
    CHECK(Same(k, k2));
    Add(k2, kSticky);
    CHECK(!Same(k, k2));
    // the snapshot guard
    Kit empty;
    empty.read = true;
    Kit unread;
    CHECK(SnapshotPlausible(k, true, k2));
    CHECK(!SnapshotPlausible(k, true, unread));
    CHECK(!SnapshotPlausible(k, true, empty));   // 3 pieces, then none: kept
    CHECK(SnapshotPlausible(k, false, empty));   // no snapshot yet: an empty Sam is hers
    Kit two = Make({{kSticky, 2}});
    CHECK(SnapshotPlausible(two, true, empty));  // under the guard
}

// r25: an empty Sam is hers after a cargo screen, 2 s of play since, not in a private room.
void TestEmptied() {
    EmptyWatch w;
    EmptyStep(w, 1000, true, 0);
    CHECK(!EmptiedByHer(w, 9000));                      // no screen: a fall, a load, a cutscene took them
    EmptyStep(w, 10000, true, 1ull << 4);               // the cargo menu
    CHECK(w.screen && !EmptiedByHer(w, 99000));         // still up
    EmptyStep(w, 12000, true, 0);
    CHECK(!EmptiedByHer(w, 13999) && EmptiedByHer(w, 14000));
    EmptyStep(w, 14000, true, 1ull << 6);               // a cutscene: the time starts again
    CHECK(!EmptiedByHer(w, 20000));
    EmptyStep(w, 20000, true, 0);
    CHECK(!EmptiedByHer(w, 21000) && EmptiedByHer(w, 22000));
    for (const std::uint64_t room : {1ull << 3, 1ull << 30, 1ull << 39}) {  // his room takes everything off Sam by itself
        EmptyWatch r = w;
        EmptyStep(r, 23000, true, room | 1ull);
        EmptyStep(r, 24000, true, 0);
        CHECK(!r.screen && !EmptiedByHer(r, 99000));
    }
    EmptyWatch u = w;
    EmptyStep(u, 23000, false, 0);                      // the game state not read
    CHECK(!EmptiedByHer(u, 99000));
    for (const std::uint64_t t : {1ull << 0, 1ull << 1, 1ull << 21}) {
        EmptyWatch s;
        EmptyStep(s, 1, true, t);
        CHECK(s.screen);
    }
}

// Review fix (round 12, issue #36 cargo_give): a piece given to the host comes out of a snapshot the drop guard kept.
void TestForgetGiven() {
    Kit k = Make({{kSticky, 1}, {kHematic1, 2}});
    CHECK(Remove(k, kHematic1) && CountOf(k, kHematic1) == 1 && k.pieces == 2 && k.codes == 2);
    CHECK(Remove(k, kSticky) && CountOf(k, kSticky) == 0 && k.codes == 1 && k.pieces == 1 && CountOf(k, kHematic1) == 1);
    CHECK(!Remove(k, kBlood) && k.pieces == 1);
    // the drop guard kept 3 pieces, her Sam holds none: one out per given piece
    Kit snap = Make({{kSticky, 3}});
    Kit none;
    none.read = true;
    CHECK(ForgetGiven(snap, none, kSticky) && CountOf(snap, kSticky) == 2);
    // a snapshot that already follows her drop (she holds as many as it counts): left as it is
    Kit have = Make({{kSticky, 2}});
    CHECK(!ForgetGiven(snap, have, kSticky) && CountOf(snap, kSticky) == 2);
    CHECK(!ForgetGiven(snap, none, kBlood));
}

void TestDiff() {
    // the G62 proof: she had a sticky gun and 2 hematic grenades, the host's copy has none of them but 2 more blood bags
    const Kit want = Make({{kHandgun2, 1}, {kSticky, 1}, {kHematic1, 2}, {kBlood, 1}});
    const Kit have = Make({{kHandgun2, 1}, {kBlood, 3}});
    Diff d = Compute(want, have, true);
    CHECK(d.n_add == 2 && d.add_pieces == 3 && d.add_cut == 0);
    CHECK(d.add[0].code == kSticky && d.add[0].n == 1 && d.add[1].code == kHematic1 && d.add[1].n == 2);
    CHECK(d.add_kg > 8.0 && d.add_kg < 8.2);  // 3.1 + 2 x 2.5
    CHECK(d.n_remove == 1 && d.remove[0].code == kBlood && d.remove[0].n == 2 && d.remove_pieces == 2);
    CHECK(d.n_extra == 0 && d.extra_pieces == 0);
    CHECK(!Restored(want, have));
    CHECK(Restored(want, want));
    // removing off (the delete path not verified): the surplus is kept and logged
    d = Compute(want, have, false);
    CHECK(d.add_pieces == 3 && d.remove_pieces == 0 && d.n_extra == 1 && d.extra[0].code == kBlood && d.extra_pieces == 2);
    // a non-consumable surplus (a skeleton the host has, she had none) stays; Restored ignores it
    const Kit have2 = Make({{kHandgun2, 1}, {kSticky, 1}, {kHematic1, 2}, {kBlood, 1}, {kSkeleton3, 1}});
    d = Compute(want, have2, true);
    CHECK(d.add_pieces == 0 && d.remove_pieces == 0 && d.n_extra == 1 && d.extra[0].code == kSkeleton3);
    CHECK(Restored(want, have2));
    // the caps
    Kit lots = Make({{kHematic1, 20}, {kBlood, 10}});
    d = Compute(lots, Kit{}, true);
    CHECK(d.add_pieces == kMaxAdd && d.add_cut == 30 - kMaxAdd);
    d = Compute(Kit{}, lots, true, kMaxAdd, 5);
    CHECK(d.remove_pieces == 5 && d.remove_cut == 25);
    // nothing to do
    d = Compute(want, want, true);
    CHECK(d.n_add == 0 && d.n_remove == 0 && d.n_extra == 0);
    // an empty snapshot (she threw everything) takes the consumables off, keeps the gun
    d = Compute(Kit{}, Make({{kHematic1, 2}, {kSticky, 1}}), true);
    CHECK(d.remove_pieces == 2 && d.extra_pieces == 1);
}

void TestSummary() {
    char buf[200];
    const Kit k = Make({{kSticky, 1}, {kHematic1, 2}});
    Summary(k, buf, sizeof(buf));
    CHECK(std::strcmp(buf, "Sticky Gun x1, Hematic Grenade (Lv. 1) x2") == 0);
    Summary(Kit{}, buf, sizeof(buf));
    CHECK(std::strcmp(buf, "-") == 0);
    char small[40];
    Summary(k, small, sizeof(small));
    CHECK(std::strstr(small, "...") != nullptr && std::strlen(small) < sizeof(small));
    CHECK(std::strcmp(NameOf(kBlood), "Blood Bag") == 0 && std::strcmp(NameOf(1u), "?") == 0);
}
// GitHub issue #37 (follow_keep_pack): her pack across loads.
void TestPack() {
    // her own non-order cargo / materials: not on the allow list, attribute 0, no order, not a gear case
    CHECK(InPack(true, 0x11112222u, 0, 0, 0, 0));
    CHECK(!InPack(false, 0x11112222u, 0, 0, 0, 0));
    CHECK(!InPack(true, 1458972140u, 0, 12, 0, 0));  // a ladder: her kit
    CHECK(!InPack(true, 0x11112222u, 0, 0, 20, 0));  // order cargo: the host's
    CHECK(!InPack(true, 0x11112222u, 1, 0, 0, 0));   // personal gear: left alone
    CHECK(!InPack(true, 0x11112222u, 0, 4, 0, 0));   // a gear case
    CHECK(!InPack(true, 0x11112222u, 0, 6, 0, 0));   // a body bag without an order: the host's
    Kit want, have;
    want.read = have.read = true;
    Add(want, 0xAAAA0001u), Add(want, 0xAAAA0001u), Add(want, 0xBBBB0002u);
    Add(have, 0xAAAA0001u), Add(have, 0xCCCC0003u), Add(have, 0xCCCC0003u);
    const Diff d = ComputePack(want, have);
    CHECK(d.add_pieces == 2 && d.n_add == 2 && d.add[0].code == 0xAAAA0001u && d.add[0].n == 1 && d.add[1].code == 0xBBBB0002u);
    CHECK(d.remove_pieces == 2 && d.n_remove == 1 && d.remove[0].code == 0xCCCC0003u && d.remove[0].n == 2);  // every surplus, not only consumables
    CHECK(!PackRestored(want, have) && PackRestored(want, want));
    const Diff cut = ComputePack(want, have, 1, 1);
    CHECK(cut.add_pieces == 1 && cut.add_cut == 1 && cut.remove_pieces == 1 && cut.remove_cut == 1);
    char s[64];
    PackSummary(want, s, sizeof(s));
    CHECK(std::strcmp(s, "0xAAAA0001 x2, 0xBBBB0002 x1") == 0);
    PackSummary(nullptr, 0, s, sizeof(s));
    CHECK(std::strcmp(s, "-") == 0);
    char tiny[24];
    PackSummary(want, tiny, sizeof(tiny));
    CHECK(std::strstr(tiny, "...") != nullptr);
}

void TestHeldSlot() {
    // r16 (B1, C12): a held-for-her slot (her slot and NameCode) is never a surplus remove
    const std::uint32_t idx[2] = {512, 900}, codes[2] = {0x1929C0AEu, kMorphine};
    CHECK(HeldSlot(512, 0x1929C0AEu, idx, codes, 2));
    CHECK(HeldSlot(900, kMorphine, idx, codes, 2));
    CHECK(!HeldSlot(512, kMorphine, idx, codes, 2));  // same slot, another NameCode: a reused slot
    CHECK(!HeldSlot(901, kMorphine, idx, codes, 2));
    CHECK(!HeldSlot(900, kMorphine, idx, codes, 1));  // only the first nh entries
    CHECK(!HeldSlot(512, 0x1929C0AEu, nullptr, codes, 2) && !HeldSlot(512, 0x1929C0AEu, idx, codes, 0));
}
}  // namespace

int main() {
    TestMode();
    TestGate();
    TestWhatCounts();
    TestKit();
    TestEmptied();
    TestForgetGiven();
    TestDiff();
    TestSummary();
    TestPack();
    TestHeldSlot();
    std::printf("kit_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
