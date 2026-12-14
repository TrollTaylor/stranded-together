// Round 50 (r14): the guest's saved state on the host's machine, the pure part (native/mod/guest_state_rules.hpp): the file
// text, the save's play time, which part applies after a load, unlock filtering, the vitals' targets, the position rule, the
// GST1 wire and its assembler, the holds-aware pack. No game.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "guest_state_rules.hpp"

using namespace st::gstaterules;
namespace K = st::kitrules;
namespace C = st::cosmetics;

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

constexpr std::uint32_t kBola2 = 641945777u;     // late
constexpr std::uint32_t kBola1 = 2018536597u;    // not late
constexpr std::uint32_t kSticky = 446870126u;    // late
constexpr std::uint32_t kHematic = 1354087217u;  // not late
constexpr std::uint32_t kMaterial = 0x12345678u; // a pack piece (not on the allow list)

State Sample() {
    State s;
    s.valid = true;
    s.rev = 7;
    s.host_pt = 169 * 3600 + 34 * 60 + 18;
    s.story = Story{15, 70, 300};
    s.world = true;
    s.look.b[0] = 5, s.look.b[1] = 4, s.look.b[2] = 3, s.look.b[3] = 23, s.look.b[4] = 9, s.look.b[5] = 2;
    s.look.have = 0x7, s.look.worn = 0x5, s.look.valid = true;
    s.look_time = 133500000000000000ull;
    K::Add(s.kit, kBola2), K::Add(s.kit, kHematic), K::Add(s.kit, kHematic);
    s.kit.read = true;
    K::Add(s.pack, kMaterial);
    s.pack.read = true;
    s.vit.battery = 0.3f, s.vit.health = 0.8f, s.vit.stamina = 0.5f, s.vit.bb = 40, s.vit.boots_type = 2, s.vit.boots = 0.5f;
    s.pos.valid = true, s.pos.x = -1100.25, s.pos.y = 273.5, s.pos.z = 352.75, s.pos.area = 3;
    return s;
}

void TestRoundTrip() {
    const State s = Sample();
    const std::string t = Encode(s);
    CHECK(t.rfind("stguest v1\r\n", 0) == 0);
    CHECK(t.size() > 10 && t.substr(t.size() - 5) == "end\r\n");
    State d;
    CHECK(Decode(t.data(), t.size(), &d) == DecodeError::ok);
    CHECK(d.valid && d.rev == 7 && d.host_pt == s.host_pt && d.world);
    CHECK(StorySame(d.story, s.story));
    CHECK(d.look.valid && d.look.b[0] == 5 && d.look.b[4] == 9 && d.look.have == 0x7 && d.look.worn == 0x5 && d.look_time == s.look_time);
    CHECK(K::Same(d.kit, s.kit) && K::Same(d.pack, s.pack) && d.kit.pieces == 3);
    CHECK(d.vit.bb == 40 && d.vit.boots_type == 2 && std::fabs(d.vit.battery - 0.3f) < 0.001f && std::fabs(d.vit.boots - 0.5f) < 0.001f);
    CHECK(d.pos.valid && std::fabs(d.pos.x - s.pos.x) < 0.01 && d.pos.area == 3);
    // a look-only state (an earlier save's): no world lines
    State lo = s;
    lo.world = false;
    const std::string lt = Encode(lo);
    CHECK(lt.find("kit ") == std::string::npos && lt.find("pos ") == std::string::npos);
    State ld;
    CHECK(Decode(lt.data(), lt.size(), &ld) == DecodeError::ok && !ld.world && ld.kit.pieces == 0 && ld.look.valid);
}

void TestRefusals() {
    State d;
    CHECK(Decode("", 0, &d) == DecodeError::empty);
    const std::string v2 = "stguest v2\r\nrev 1\r\nend\r\n";
    CHECK(Decode(v2.data(), v2.size(), &d) == DecodeError::version);
    const std::string other = "cosmetics v1 1 2 3 4 5 6 0 0\r\n";
    CHECK(Decode(other.data(), other.size(), &d) == DecodeError::not_a_state);
    const std::string cut = "stguest v1\r\nrev 1\r\nkit 641945777 1\r\n";
    CHECK(Decode(cut.data(), cut.size(), &d) == DecodeError::cut);
    const std::string bad = "stguest v1\r\nkit 0 1\r\nend\r\n";
    CHECK(Decode(bad.data(), bad.size(), &d) == DecodeError::bad_line);
    const std::string dup = "stguest v1\r\nkit 5 1\r\nkit 5 2\r\nend\r\n";
    CHECK(Decode(dup.data(), dup.size(), &d) == DecodeError::bad_line);
    const std::string far = "stguest v1\r\npos 99999 0 0 1\r\nend\r\n";
    CHECK(Decode(far.data(), far.size(), &d) == DecodeError::bad_line);
    const std::string frac = "stguest v1\r\nvit 1.5 0.5 0.5 10\r\nend\r\n";
    CHECK(Decode(frac.data(), frac.size(), &d) == DecodeError::bad_line);
    const std::string after = "stguest v1\r\nend\r\nrev 3\r\n";
    CHECK(Decode(after.data(), after.size(), &d) == DecodeError::bad_line);
    // unknown keys are skipped (a newer build's)
    const std::string newer = "stguest v1\r\nrev 4\r\nbpack 00ff\r\nend\r\n";
    CHECK(Decode(newer.data(), newer.size(), &d) == DecodeError::ok && d.rev == 4);
    std::string big(kMaxText + 1, 'x');
    CHECK(Decode(big.data(), big.size(), &d) == DecodeError::too_large);
}

void TestPlaytime() {
    std::uint32_t s = 0;
    CHECK(PlaytimeFromTitle("Order In Progress: No. 1 %22Smart Drug Delivery%22 - 00:21:07", &s) && s == 21 * 60 + 7);
    CHECK(PlaytimeFromTitle("Pedido conclu%C3%ADdo: n%C2%BA 84 %22Resgate%22 - 169:34:18", &s) && s == 169u * 3600u + 34u * 60u + 18u);
    CHECK(PlaytimeFromTitle("x - 2:04:30 ", &s) && s == 2 * 3600 + 4 * 60 + 30);
    CHECK(!PlaytimeFromTitle("no time here", &s));
    CHECK(!PlaytimeFromTitle("x 00:21:07", &s));   // no " - "
    CHECK(!PlaytimeFromTitle("x - 00:61:07", &s)); // minutes > 59
    CHECK(!PlaytimeFromTitle("x - :21:07", &s));
    CHECK(!PlaytimeFromTitle(nullptr, &s));
}

void TestVerdict() {
    const State s = Sample();
    const Story same = s.story;
    CHECK(WorldVerdict(s, s.host_pt, same) == World::apply);
    CHECK(WorldVerdict(s, s.host_pt + 3600, Story{15, 71, 301}) == World::apply);              // a later save
    CHECK(WorldVerdict(s, 21 * 60 + 7, Story{0, 1, 0}) == World::earlier_playtime);            // story point 10 of story-pack
    CHECK(WorldVerdict(s, s.host_pt + 10, Story{15, 69, 300}) == World::earlier_story);        // more play, fewer orders
    CHECK(WorldVerdict(s, 0, same) == World::unknown);
    CHECK(WorldVerdict(s, s.host_pt, Story{}) == World::unknown);
    State lo = s;
    lo.world = false;
    CHECK(WorldVerdict(lo, s.host_pt, same) == World::none);
    State none;
    CHECK(WorldVerdict(none, s.host_pt, same) == World::none);
    State np = s;
    np.host_pt = 0;
    CHECK(WorldVerdict(np, s.host_pt, same) == World::unknown);
}

void TestUnlock() {
    K::Kit want;
    K::Add(want, kBola2), K::Add(want, kSticky), K::Add(want, kHematic), K::Add(want, kHematic), K::Add(want, kBola1), K::Add(want, kMaterial);
    K::Kit world;  // her copy of the host's Sam in the earlier save holds a sticky gun
    K::Add(world, kSticky);
    const KitFilter f = FilterKit(want, world);
    CHECK(K::CountOf(f.keep, kHematic) == 2 && K::CountOf(f.keep, kBola1) == 1);  // not late
    CHECK(K::CountOf(f.keep, kSticky) == 1);                                      // late, but this world has one
    CHECK(K::CountOf(f.keep, kBola2) == 0 && K::CountOf(f.keep, kMaterial) == 0); // late without evidence; not on the list
    CHECK(f.n_skipped == 2 && f.skipped_pieces == 2);
    // the look: silver suit (15) kept only where this world wears it; accessories without an entry reported
    C::Look want_l, world_l;
    want_l.valid = world_l.valid = true;
    want_l.b[C::kSuitByte] = 15, world_l.b[C::kSuitByte] = 0;
    want_l.have = 0x5, want_l.worn = 0x5;  // glasses A and the cap worn
    world_l.have = 0x1;                    // this world lists glasses A only
    std::uint32_t sk = 0;
    const C::Look out = FilterLook(want_l, world_l, false, &sk);
    CHECK(out.b[C::kSuitByte] == 0 && (sk & (1u << C::kSuitByte)) != 0);
    CHECK((sk & (1u << (C::kBytes + 2))) != 0 && (sk & (1u << C::kBytes)) == 0);
    const C::Look same = FilterLook(want_l, world_l, true, &sk);
    CHECK(same.b[C::kSuitByte] == 15 && (sk & (1u << C::kSuitByte)) == 0);
    world_l.b[C::kSuitByte] = 15;
    CHECK(FilterLook(want_l, world_l, false, &sk).b[C::kSuitByte] == 15);
    // the look merge: the newer change wins; a tie keeps hers
    CHECK(TakeStoredLook(want_l, 200, false, 0));
    CHECK(TakeStoredLook(want_l, 200, true, 100));
    CHECK(!TakeStoredLook(want_l, 100, true, 100));
    CHECK(!TakeStoredLook(want_l, 0, true, 100));
    C::Look inval;
    CHECK(!TakeStoredLook(inval, 500, false, 0));
}

void TestVitals() {
    CHECK(std::fabs(BatteryTarget(0.3f, 1700.0f) - 510.0f) < 0.01f);
    CHECK(std::fabs(BatteryTarget(1.5f, 1000.0f) - 1000.0f) < 0.01f);
    CHECK(BatteryTarget(0.5f, 0) < 0);
    CHECK(std::fabs(HealthTarget(0.1f, 1000.0f) - 250.0f) < 0.01f);  // the floor
    CHECK(std::fabs(HealthTarget(0.8f, 1000.0f) - 800.0f) < 0.01f);
    CHECK(HealthTarget(-1, 1000.0f) < 0);
    CHECK(std::fabs(StaminaTarget(0.5f, 200.0f) - 100.0f) < 0.01f);
    CHECK(std::fabs(BbRate(40, true) - 0.4f) < 0.001f);
    CHECK(BbRate(40, false) < 0 && BbRate(-1, true) < 0);
    CHECK(std::fabs(BootsRate(2, 0.5f, 2) - 0.5f) < 0.001f);
    CHECK(BootsRate(2, 0.5f, 3) < 0 && BootsRate(-1, 0.5f, 2) < 0 && BootsRate(2, -1, 2) < 0);
}

void TestPosition() {
    PosIn in;
    in.on = true;
    in.saved.valid = true, in.saved.x = 100, in.saved.y = 0, in.saved.z = 0, in.saved.area = 3;
    in.saved_story = in.now_story = Story{15, 70, 300};
    in.area_now = 3;
    in.host_known = true, in.host[0] = 0, in.host[1] = 0, in.host[2] = 0;
    CHECK(PosWhy(in) == nullptr);
    PosIn t = in;
    t.on = false;
    CHECK(PosWhy(t) != nullptr);
    t = in, t.now_story.sub_done = 301;
    CHECK(PosWhy(t) != nullptr);
    t = in, t.area_now = 4;
    CHECK(PosWhy(t) != nullptr);
    t = in, t.host_known = false;
    CHECK(PosWhy(t) != nullptr);
    t = in, t.host[0] = 5000;
    CHECK(PosWhy(t) != nullptr);
    t = in, t.block = "a cutscene plays";
    CHECK(PosWhy(t) && std::strcmp(PosWhy(t), "a cutscene plays") == 0);
    t = in, t.saved.valid = false;
    CHECK(PosWhy(t) != nullptr);
}

void TestWire() {
    std::uint8_t b[1024];
    const char* key = "0123456789abcdef";
    std::size_t n = EncodeMsg(Kind::ask, 1, 0, 1, key, 16, b, sizeof(b));
    Msg m;
    CHECK(n == kHead + 16 && DecodeMsg(b, n, &m) && m.kind == Kind::ask && m.len == 16 && std::memcmp(m.data, key, 16) == 0);
    CHECK(!DecodeMsg(b, n - 1, &m));                                     // length mismatch
    CHECK(EncodeMsg(Kind::put, 1, 2, 2, key, 16, b, sizeof(b)) == 0);   // part >= parts
    CHECK(EncodeMsg(Kind::put, 1, 0, 1, b, kChunk + 1, b, sizeof(b)) == 0);
    b[4] = 9;
    CHECK(!DecodeMsg(b, n, &m));
    // a PUT in three parts, out of order, with a repeat
    const State s = Sample();
    const std::string all = std::string(key) + "\n" + Encode(s);
    std::size_t parts = (all.size() + 99) / 100;
    CHECK(parts > 2);
    Assembler a;
    std::string got;
    bool done = false;
    std::vector<std::size_t> order;
    for (std::size_t i = parts; i-- > 0;) order.push_back(i);
    order.insert(order.begin() + 1, order[0]);  // a repeat
    for (std::size_t idx = 0; idx < order.size(); ++idx) {
        const std::size_t i = order[idx];
        const std::size_t off = i * 100, len = std::min<std::size_t>(100, all.size() - off);
        std::uint8_t mb[1024];
        const std::size_t mn = EncodeMsg(Kind::put, 9, static_cast<std::uint16_t>(i), static_cast<std::uint16_t>(parts), all.data() + off, len, mb, sizeof(mb));
        Msg pm;
        CHECK(DecodeMsg(mb, mn, &pm));
        const bool fin = a.Feed(pm, &got);
        CHECK(fin == (idx + 1 == order.size()));
        done = done || fin;
    }
    CHECK(done && got == all);
    std::string k, text;
    CHECK(SplitPut(got, &k, &text) && k == key);
    State d;
    CHECK(Decode(text.data(), text.size(), &d) == DecodeError::ok && d.rev == s.rev);
    CHECK(!SplitPut("0123\nstguest v1", &k, &text));
    CHECK(IsKey(key, 16) && !IsKey("0123456789ABCDEF", 16) && !IsKey(key, 15));
    // a new transfer replaces a half one
    Assembler a2;
    std::uint8_t mb[256];
    Msg pm;
    std::size_t mn = EncodeMsg(Kind::stored, 1, 0, 2, "ab", 2, mb, sizeof(mb));
    CHECK(DecodeMsg(mb, mn, &pm) && !a2.Feed(pm, &got));
    mn = EncodeMsg(Kind::stored, 2, 0, 1, "cd", 2, mb, sizeof(mb));
    CHECK(DecodeMsg(mb, mn, &pm) && a2.Feed(pm, &got) && got == "cd");
}

void TestPack() {
    K::Kit pack, held;
    K::Add(pack, kMaterial), K::Add(pack, kMaterial), K::Add(pack, 24850722u);  // two materials, one special (a carrier-class code)
    pack.read = true;
    K::Add(held, kMaterial);  // one held for her by the host (lost_take)
    const K::Kit out = StorablePack(pack, held, st::giverules::kSpecial, static_cast<int>(sizeof(st::giverules::kSpecial) / sizeof(st::giverules::kSpecial[0])));
    CHECK(K::CountOf(out, kMaterial) == 1 && K::CountOf(out, 24850722u) == 0 && out.pieces == 1);
    const K::Kit none = StorablePack(pack, K::Kit{}, nullptr, 0);
    CHECK(none.pieces == 3);
}

// r14 fixer: a held piece whose copy is not in her pack (it gained an order key) leaves her own same-code pack piece alone.
void TestHeldInPack() {
    const HeldSlot held[2] = {{100, kMaterial}, {200, kHematic}};
    const SamPiece pcs[3] = {{100, kMaterial, false},  // her copy of the held piece: an order key now, not a pack piece
                             {101, kMaterial, true},   // her own Metals piece
                             {200, kHematic, true}};
    const K::Kit hk = HeldInPack(held, 2, pcs, 3);
    CHECK(K::CountOf(hk, kMaterial) == 0 && K::CountOf(hk, kHematic) == 1);
    K::Kit pack;
    pack.read = true;
    K::Add(pack, kMaterial);  // only her own piece is in the pack
    const K::Kit out = StorablePack(pack, hk, nullptr, 0);
    CHECK(K::CountOf(out, kMaterial) == 1);
    // the held slot in her pack: taken off
    const SamPiece pcs2[1] = {{100, kMaterial, true}};
    CHECK(K::CountOf(HeldInPack(held, 1, pcs2, 1), kMaterial) == 1);
    // the slot now holds another code (reused): not taken off
    const SamPiece pcs3[1] = {{100, kHematic, true}};
    CHECK(HeldInPack(held, 1, pcs3, 1).pieces == 0);
    CHECK(HeldInPack(nullptr, 0, pcs3, 1).pieces == 0);
}

// r14 fixer: a forced PUT (before a load) never stops the periodic ones.
void TestPutPace() {
    PutPace p;
    CHECK(p.Due(0, true, false));
    p.Sent(1000);
    CHECK(!p.Due(5000, true, false));
    CHECK(p.Due(5000, false, true));  // forced
    p.Sent(5000);                     // BeforeLoad with the real clock
    CHECK(!p.Due(14000, true, false) && p.Due(15000, true, false));
    CHECK(!p.Due(60000, false, false));  // nothing changed
    p.Sent(1e18);                        // a bogus stamp is ignored
    CHECK(p.Due(15000, true, false));
    p.Sent(std::nan(""));
    CHECK(p.Due(15000, true, false));
}

// r14 fixer: a temporary failure on the host is a RETRY, never "nothing stored".
void TestAnswers() {
    CHECK(HostAnswer(false, true, true, DecodeError::ok) == Answer::retry);   // the host's account is not known yet
    CHECK(HostAnswer(false, false, false, DecodeError::empty) == Answer::retry);
    CHECK(HostAnswer(true, false, false, DecodeError::empty) == Answer::none);  // really nothing stored
    CHECK(HostAnswer(true, true, false, DecodeError::empty) == Answer::retry);  // locked / I/O error
    CHECK(HostAnswer(true, true, true, DecodeError::ok) == Answer::stored);
    CHECK(HostAnswer(true, true, true, DecodeError::version) == Answer::stored);
    CHECK(HostAnswer(true, true, true, DecodeError::bad_line) == Answer::none);
    CHECK(NoneIsRetry(kRetryPayload) && !NoneIsRetry("") && !NoneIsRetry("retr"));
    CHECK(HostOverwrite(false, false, DecodeError::empty) == Overwrite::write);
    CHECK(HostOverwrite(true, false, DecodeError::empty) == Overwrite::wait);
    CHECK(HostOverwrite(true, true, DecodeError::ok) == Overwrite::write);
    CHECK(HostOverwrite(true, true, DecodeError::version) == Overwrite::refuse);
    CHECK(HostOverwrite(true, true, DecodeError::cut) == Overwrite::keep_bad_then_write);
}

// r14 fixer: a mid-session rollback lowers the stored play time to that world's.
void TestLivePlaytime() {
    CHECK(LivePlaytime(50 * 3600, true, 40 * 3600) == 40u * 3600);
    CHECK(LivePlaytime(40 * 3600, true, 50 * 3600) == 50u * 3600);
    CHECK(LivePlaytime(40 * 3600, false, 0) == 40u * 3600);
    CHECK(LivePlaytime(40 * 3600, true, 0) == 40u * 3600);
    // then a cold rejoin into the rolled-back line, 2 h on: the world part applies
    State s = Sample();
    s.host_pt = LivePlaytime(s.host_pt, true, 100 * 3600);
    CHECK(WorldVerdict(s, 102 * 3600, s.story) == World::apply);
}
}  // namespace

int main() {
    TestRoundTrip();
    TestRefusals();
    TestPlaytime();
    TestVerdict();
    TestUnlock();
    TestVitals();
    TestPosition();
    TestWire();
    TestPack();
    TestHeldInPack();
    TestPutPace();
    TestAnswers();
    TestLivePlaytime();
    std::printf("guest_state_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
