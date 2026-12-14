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
    const std::string newer = "stguest v1\r\nrev 4\r\nzfuture 00ff\r\nend\r\n";  // r15: "bpack" is a key now (B4)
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

// ---------------------------------------------------------------- r15 (B4): the pack's customization
namespace bpt = st::gstaterules::bp;
// A live block: `n` options of 1 cell each (patches from type 13), plus a 2x1 grenade pouch at cells 0 and 1.
std::vector<std::uint8_t> Block(int patches) {
    std::vector<std::uint8_t> b(bpt::kSize, 0);
    for (int i = 0; i < bpt::kCells; ++i) {
        std::uint8_t* c = b.data() + bpt::kCell * i;
        bpt::Put32(c + 8, static_cast<std::uint32_t>(i % 5)), bpt::Put32(c + 12, static_cast<std::uint32_t>(i / 5));  // fixed x / y
        std::memset(c + 0x10, 0xAB, 8);  // the image pointer: never stored or written
        c[bpt::kB1e] = 0xFF;
        c[0xB0] = 0x5A;  // untouched tail
    }
    auto put = [&](int i, std::uint8_t type, std::uint32_t id, bool anchor, std::uint16_t rot, std::uint8_t pay) {
        std::uint8_t* c = b.data() + bpt::kCell * i;
        c[bpt::kType] = type, bpt::Put32(c + bpt::kId, id), c[bpt::kAnchor] = anchor ? 1 : 0, bpt::Put16(c + bpt::kRot, rot);
        bpt::Put16(c + bpt::kFlags, 0), c[bpt::kB1e] = 0xFF, c[bpt::kPayloadAt] = pay, c[bpt::kPayloadAt + 8] = 7;
    };
    put(0, bpt::kGrenadePouch, 40, true, 1, 3), put(1, bpt::kGrenadePouch, 40, false, 1, 3);
    for (int k = 0; k < patches && 2 + k < bpt::kCells; ++k) put(2 + k, static_cast<std::uint8_t>(13 + k), 50u + k, true, 0, 0);
    b[bpt::kFigure] = 2;
    bpt::PutF(b.data() + bpt::kColour, 4.0f);
    b[bpt::kCoverWorn] = 1;
    std::int32_t lvl = 1;
    std::memcpy(b.data() + bpt::kCoverLevel, &lvl, 4);
    bpt::PutF(b.data() + bpt::kCoverDur, 0.75f);
    return b;
}

void TestBpRead() {
    std::vector<std::uint8_t> b = Block(3);
    bpt::Layout l;
    CHECK(bpt::FromBlock(b.data(), b.size(), &l) == bpt::ReadWhy::ok);
    CHECK(l.valid && l.n == 4 && l.figure == 2 && std::fabs(l.colour - 4.0f) < 1e-6f && l.cover_worn == 1 && l.cover_level == 1);
    CHECK(l.opt[0].type == bpt::kGrenadePouch && l.opt[0].anchor == 0 && l.opt[0].cells == 3u && l.opt[0].rot == 1 && l.opt[0].payload[0] == 3);
    CHECK(l.opt[1].type == 13 && l.opt[1].cells == (1u << 2) && l.opt[3].type == 15);
    CHECK(bpt::FromBlock(b.data(), b.size() - 1, &l) == bpt::ReadWhy::size);
    // a lifted option (the menu editing it), a mixed option, no anchor, two anchors, an orphan
    std::vector<std::uint8_t> h = b;
    bpt::Put16(h.data() + bpt::kCell * 2 + bpt::kFlags, 1);
    CHECK(bpt::FromBlock(h.data(), h.size(), &l) == bpt::ReadWhy::held);
    std::vector<std::uint8_t> m = b;
    bpt::Put16(m.data() + bpt::kCell * 1 + bpt::kRot, 2);
    CHECK(bpt::FromBlock(m.data(), m.size(), &l) == bpt::ReadWhy::mixed);
    // the anchor cell's payload and the other cells' one are kept apart (20261214-123506: the game writes the anchor's own)
    std::vector<std::uint8_t> ap = b;
    ap[bpt::kCell * 1 + bpt::kPayloadAt] = 9;
    CHECK(bpt::FromBlock(ap.data(), ap.size(), &l) == bpt::ReadWhy::ok && l.opt[0].payload[0] == 3 && l.opt[0].rest[0] == 9 && l.opt[1].rest[0] == 0);
    // three cells: the non-anchor cells differ in a pad byte (alike) or in an entry (mixed)
    std::vector<std::uint8_t> p3 = b;
    {
        std::uint8_t* c = p3.data() + bpt::kCell * 5;
        c[bpt::kType] = bpt::kGrenadePouch, bpt::Put32(c + bpt::kId, 40), bpt::Put16(c + bpt::kRot, 1), c[bpt::kPayloadAt] = 3, c[bpt::kPayloadAt + 8] = 7;
        c[bpt::kPayloadAt + 13] = 0x7F;  // a pad byte (the game's stack bytes)
    }
    CHECK(bpt::FromBlock(p3.data(), p3.size(), &l) == bpt::ReadWhy::ok && l.opt[0].cells == ((1u << 0) | (1u << 1) | (1u << 5)));
    p3[bpt::kCell * 5 + bpt::kPayloadAt + 8] = 8;  // an entry's u32
    CHECK(bpt::FromBlock(p3.data(), p3.size(), &l) == bpt::ReadWhy::mixed);
    std::vector<std::uint8_t> na = b;
    na[bpt::kAnchor] = 0;
    CHECK(bpt::FromBlock(na.data(), na.size(), &l) == bpt::ReadWhy::no_anchor);
    std::vector<std::uint8_t> ta = b;
    ta[bpt::kCell + bpt::kAnchor] = 1;
    CHECK(bpt::FromBlock(ta.data(), ta.size(), &l) == bpt::ReadWhy::two_anchors);
    std::vector<std::uint8_t> o = b;
    bpt::Put32(o.data() + bpt::kCell * 29 + bpt::kId, 77);
    CHECK(bpt::FromBlock(o.data(), o.size(), &l) == bpt::ReadWhy::orphan);
    // an empty pack reads as a valid layout of 0 options
    std::vector<std::uint8_t> e = Block(0);
    std::memset(e.data(), 0, 2 * bpt::kCell);
    CHECK(bpt::FromBlock(e.data(), e.size(), &l) == bpt::ReadWhy::ok && l.n == 0 && l.valid);
}

void TestBpBuild() {
    std::vector<std::uint8_t> world = Block(1), mine = Block(5);
    bpt::Layout her;
    CHECK(bpt::FromBlock(mine.data(), mine.size(), &her) == bpt::ReadWhy::ok && her.n == 6);
    her.colour = 7.0f, her.figure = 5;
    std::vector<std::uint8_t> want = world;
    CHECK(bpt::Build(want.data(), want.size(), her, 1000));
    // fresh ids 1000.., the anchor only on the anchor cell, the cell's own x / y, pointer and tail kept
    CHECK(bpt::U32(want.data() + bpt::kId) == 1000 && bpt::U32(want.data() + bpt::kCell + bpt::kId) == 1000);
    CHECK(want[bpt::kAnchor] == 1 && want[bpt::kCell + bpt::kAnchor] == 0 && bpt::U16(want.data() + bpt::kCell + bpt::kRot) == 1);
    CHECK(bpt::U32(want.data() + bpt::kCell * 6 + bpt::kId) == 1005 && want[bpt::kCell * 6] == 17);
    CHECK(bpt::U32(want.data() + bpt::kCell * 6 + 8) == 1 && bpt::U32(want.data() + bpt::kCell * 6 + 12) == 1 && want[bpt::kCell * 6 + 0x10] == 0xAB &&
          want[bpt::kCell * 6 + 0xB0] == 0x5A);
    CHECK(want[bpt::kCell * 9] == 0 && bpt::U32(want.data() + bpt::kCell * 9 + bpt::kId) == 0 && want[bpt::kCell * 9 + bpt::kB1e] == 0xFF);
    CHECK(want[bpt::kFigure] == 5 && std::fabs(bpt::F32(want.data() + bpt::kColour) - 7.0f) < 1e-6f);
    // read back: the same layout (ids aside)
    bpt::Layout back;
    CHECK(bpt::FromBlock(want.data(), want.size(), &back) == bpt::ReadWhy::ok && bpt::Same(back, her) && back.opt[0].old_id == 1000);
    CHECK(!bpt::Same(back, bpt::Layout{}));
    // Applied: the commit's fields; a difference in one cell's id or the colour is not applied
    CHECK(bpt::Applied(want.data(), want.data()));
    std::vector<std::uint8_t> cur = want;
    bpt::Put32(cur.data() + bpt::kCell * 3 + bpt::kId, 1);
    CHECK(!bpt::Applied(cur.data(), want.data()));
    cur = want;
    bpt::PutF(cur.data() + bpt::kColour, 13.0f);
    CHECK(!bpt::Applied(cur.data(), want.data()));
    cur = want;
    cur[bpt::kCell * 3 + bpt::kPayloadAt + 1] = 0x33;  // the payload is not compared by the commit
    CHECK(bpt::Applied(cur.data(), want.data()));
    // overlapping options, an anchor outside its cells, id 0: refused
    bpt::Layout bad = her;
    bad.opt[1].cells |= 1u;
    CHECK(!bpt::Build(want.data(), want.size(), bad, 1000));
    bad = her;
    bad.opt[1].anchor = 20;
    CHECK(!bpt::Build(want.data(), want.size(), bad, 1000));
    CHECK(!bpt::Build(want.data(), want.size(), her, 0));
    // the id counter
    CHECK(bpt::FirstId(0) == 1 && bpt::FirstId(57) == 57 && bpt::NextCounter(57, 6) == 63 && bpt::NextCounter(0, 2) == 3);
    // the durability (rain decay) is the same layout; the cover's level, the anchor's payload and a moved patch are not
    bpt::Layout d = her;
    d.cover_dur += 40.0f;
    CHECK(bpt::Same(d, her));
    d.cover_level = 2;
    CHECK(!bpt::Same(d, her));
    d = her;
    d.opt[0].payload[0] = 0x48;
    CHECK(!bpt::Same(d, her));
    // Build writes the anchor's payload on the anchor cell, the rest on the others
    bpt::Layout two = her;
    two.opt[0].rest[0] = 0x11;
    CHECK(bpt::Build(want.data(), want.size(), two, 1000) && want[bpt::kPayloadAt] == 3 && want[bpt::kCell + bpt::kPayloadAt] == 0x11);
    // the cover is not compared by Applied (bit 8 stays set at rest)
    cur = want;
    bpt::PutF(cur.data() + bpt::kCoverDur, 1.0f), cur[bpt::kCoverWorn] = 0;
    CHECK(bpt::Applied(cur.data(), want.data()));
    bpt::Layout mv = her;
    int from = -2;
    CHECK(bpt::MovePatch(mv, -1, 13, &from) && from == 2 && mv.opt[1].anchor == 29 && mv.opt[1].cells == (1u << 29) && !bpt::Same(mv, her));
    // a full pack: the patch trades places with another one-cell option of another type
    {
        bpt::Layout full = bpt::Layout{};
        full.valid = true;
        for (int i = 0; i < bpt::kCells; ++i) CHECK(bpt::AddOne(full, static_cast<std::uint8_t>(i < 2 ? 13 + i : 1)));
        int f = -2, ix = -2;
        CHECK(bpt::MovePatch(full, -1, 13, &f, &ix) && f == 29 && ix == 0 && full.opt[0].anchor == 28 && full.opt[1].anchor == 29);
        bpt::Layout one = bpt::Layout{};
        one.valid = true;
        for (int i = 0; i < bpt::kCells; ++i) CHECK(bpt::AddOne(one, 13));
        CHECK(!bpt::MovePatch(one, -1, 13, &f));  // all the same patch: nothing to trade with
    }
    bpt::Layout np = bpt::Layout{};
    np.valid = true;
    CHECK(bpt::MovePatch(np, 4, 20, &from) && from == -1 && np.n == 1 && np.opt[0].type == 20 && np.opt[0].anchor == 4);
    CHECK(!bpt::MovePatch(np, 4, 20, &from));  // taken
    bpt::Layout rm = her;
    CHECK(bpt::RemoveType(rm, bpt::kGrenadePouch4, bpt::kGrenadePouch) == bpt::kGrenadePouch && rm.n == 5 && !(bpt::UsedCells(rm) & 3u));
    CHECK(bpt::RemoveType(rm, bpt::kGrenadePouch4, bpt::kGrenadePouch) == 0);
}

void TestBpFilter() {
    std::vector<std::uint8_t> mine = Block(4), world = Block(0);
    bpt::Layout her, w;
    CHECK(bpt::FromBlock(mine.data(), mine.size(), &her) == bpt::ReadWhy::ok && bpt::FromBlock(world.data(), world.size(), &w) == bpt::ReadWhy::ok);
    her.figure = 7, her.colour = 20.0f, her.cover_level = 1;
    w.colour = 13.0f, w.cover_worn = 0, w.cover_level = 0, w.cover_dur = 0;
    bpt::Unlocks u;
    for (int t = 1; t <= 14; ++t) u.type[t] = true;  // the pouch and patches 13 / 14 here; 15 / 16 not
    u.figure[1] = true;
    u.cover[0] = true;
    u.colour = false;
    bpt::Filtered f = bpt::Filter(her, w, u);
    CHECK(f.out.n == 3 && f.n_dropped == 2 && f.dropped[0] == 15 && f.dropped[1] == 16 && f.Any());
    CHECK(f.figure && f.out.figure == 0);
    CHECK(f.cover && f.out.cover_worn == 0 && f.out.cover_level == 0);
    CHECK(f.colour && std::fabs(f.out.colour - 13.0f) < 1e-6f);
    // dropping options keeps the grid consistent: it builds
    std::vector<std::uint8_t> want = world;
    CHECK(bpt::Build(want.data(), want.size(), f.out, 9));
    // everything unlocked: nothing dropped
    bpt::Unlocks all;
    for (bool& t : all.type) t = true;
    for (bool& g : all.figure) g = true;
    for (bool& c : all.cover) c = true;
    all.colour = true;
    const bpt::Filtered g = bpt::Filter(her, w, all);
    CHECK(!g.Any() && bpt::Same(g.out, her));
    // her colour the same as the world's needs no unlock; a figure out of range goes
    bpt::Layout same = her;
    same.colour = 13.0f, same.figure = 9;
    const bpt::Filtered h = bpt::Filter(same, w, all);
    CHECK(!h.colour && h.figure && h.out.figure == 0);
}

void TestBpLines() {
    State s = Sample();
    std::vector<std::uint8_t> mine = Block(6);
    CHECK(bpt::FromBlock(mine.data(), mine.size(), &s.bpack) == bpt::ReadWhy::ok);
    s.bpack.opt[2].payload[0x8F] = 0xEE;  // a payload to its last byte
    s.bpack.opt[2].rest[0x8C] = 0x11;
    const std::string t = Encode(s);
    CHECK(t.find("bpack 4.000 2 1 1 0.7500\r\n") != std::string::npos && t.find("bopt 0 5 40 1 0 255 00000003 030000000000000007 030000000000000007\r\n") != std::string::npos);
    State d;
    CHECK(Decode(t.data(), t.size(), &d) == DecodeError::ok && bpt::Same(d.bpack, s.bpack) && d.bpack.opt[2].payload[0x8F] == 0xEE &&
          d.bpack.opt[2].rest[0x8C] == 0x11);
    // no pack lines: no layout
    State none = Sample();
    const std::string tn = Encode(none);
    CHECK(tn.find("bpack") == std::string::npos && tn.find("bopt") == std::string::npos);
    CHECK(Decode(tn.data(), tn.size(), &d) == DecodeError::ok && !d.bpack.valid);
    // an older build's decoder skips both keys (unknown keys); this one refuses a broken line
    auto with = [&](const char* line) {
        std::string x = tn;
        x.insert(x.size() - 5, line);
        State r;
        return Decode(x.data(), x.size(), &r);
    };
    CHECK(with("bpack 13.000 0 0 0 0.0000\r\n") == DecodeError::ok);
    CHECK(with("bpack 13.000 0 0 0 0.0000\r\nbopt 0 5 1 0 0 255 00000001 - -\r\n") == DecodeError::ok);
    CHECK(with("bopt 0 5 1 0 0 255 00000001 - -\r\n") == DecodeError::bad_line);                                      // no bpack line
    CHECK(with("bpack 13.000 0 0 0 0.0000\r\nbopt 0 5 1 0 0 255 00000001 -\r\n") == DecodeError::bad_line);           // no rest payload
    CHECK(with("bpack 13.000 0 0 0 0.0000\r\nbopt 0 5 1 0 0 255 00000002 - -\r\n") == DecodeError::bad_line);         // anchor outside
    CHECK(with("bpack 13.000 0 0 0 0.0000\r\nbopt 1 5 1 0 0 255 00000003 - -\r\nbopt 0 6 2 0 0 255 00000001 - -\r\n") == DecodeError::bad_line);  // overlap
    CHECK(with("bpack 13.000 0 0 0 0.0000\r\nbopt 0 5 1 0 0 255 00000001 abc -\r\n") == DecodeError::bad_line);       // odd hex
    CHECK(with("bpack 13.000 0 0 0 0.0000\r\nbopt 0 5 1 0 0 255 00000001 - abc\r\n") == DecodeError::bad_line);       // odd hex (rest)
    CHECK(with("bpack 13.000 0 0 3 0.0000\r\n") == DecodeError::bad_line);                                            // cover level 3
    CHECK(with("bpack 13.000 0 0 0 0.0000\r\nbpack 13.000 0 0 0 0.0000\r\n") == DecodeError::bad_line);               // twice
    CHECK(with("bpack 13.000 0 0 0 0.0000\r\nbopt 0 255 1 0 0 255 00000001 - -\r\n") == DecodeError::bad_line);         // type 255
}

// critique 4: the biggest layout (30 one-cell options, every payload byte set) with the biggest rest of the state still fits a
// state file and a GST1 transfer.
void TestBpSize() {
    State s = Sample();
    s.rev = 0xFFFFFFFFu;
    s.kit = K::Kit{}, s.pack = K::Kit{};
    for (int i = 0; i < K::kMaxCodes; ++i)
        for (int n = 0; n < 999; ++n) K::Add(s.kit, 4000000000u + static_cast<std::uint32_t>(i)), K::Add(s.pack, 4100000000u + static_cast<std::uint32_t>(i));
    s.kit.read = s.pack.read = true;
    s.vit.battery = s.vit.health = s.vit.stamina = 0.123f;
    s.pos.x = -49999.99, s.pos.y = -49999.99, s.pos.z = -9999.99, s.pos.area = 65535;
    s.bpack = bpt::Layout{};
    s.bpack.valid = true, s.bpack.colour = 24.0f, s.bpack.figure = 8, s.bpack.cover_worn = 1, s.bpack.cover_level = 2, s.bpack.cover_dur = 999999.0f;
    for (int i = 0; i < bpt::kCells; ++i) {
        bpt::Option& o = s.bpack.opt[s.bpack.n++];
        o.anchor = i, o.type = 254, o.old_id = 0xFFFFFFFFu, o.rot = 3, o.flags = 0xFFFC, o.b1e = 255, o.cells = 1u << i;
        std::memset(o.payload, 0xFF, sizeof(o.payload));
    }
    const std::string t = Encode(s);
    std::printf("guest_state_rules_tests: the biggest state with a 30-option pack: %zu bytes (kMaxText %zu)\n", t.size(), kMaxText);
    CHECK(t.size() <= kMaxText);
    State d;
    CHECK(Decode(t.data(), t.size(), &d) == DecodeError::ok && d.bpack.n == 30 && d.kit.codes == K::kMaxCodes && bpt::Same(d.bpack, s.bpack));
    // the PUT ("<key>\n" + the text) fits the transfer's parts
    const std::size_t put = 17 + t.size();
    CHECK((put + kChunk - 1) / kChunk <= kMaxParts);
}

// The gate bits and guest_kit's wait.
void TestBpGate() {
    CHECK(bpt::Settled(0) && bpt::Settled(bpt::kBitRecompute) && bpt::Settled(0x10 | 0x20));
    CHECK(!bpt::Settled(bpt::kBitPending) && !bpt::Settled(bpt::kBitMenu));
    CHECK(bpt::Settled(0xD8));  // bit 8 and the visibility bits at rest in a loaded world (20261214-123506)
    CHECK(bpt::MenuClosed(bpt::kBitMenu, 0) && bpt::MenuClosed(bpt::kBitMenu | 1, bpt::kBitRecompute) && !bpt::MenuClosed(0, 0) &&
          !bpt::MenuClosed(bpt::kBitMenu, bpt::kBitMenu));
    CHECK(bpt::KitWaits(true, 0) && bpt::KitWaits(true, 9999) && !bpt::KitWaits(true, bpt::kKitWaitMs) && !bpt::KitWaits(false, 0));
    char d[300];
    std::vector<std::uint8_t> b = Block(2);
    bpt::Layout l;
    bpt::FromBlock(b.data(), b.size(), &l);
    bpt::Describe(l, d, sizeof(d));
    CHECK(std::strstr(d, "colour 4, figure 2, cover 1/1/0.75, 3 option(s): 5@0+ 13@2 14@3") != nullptr);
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
    TestBpRead();
    TestBpBuild();
    TestBpFilter();
    TestBpLines();
    TestBpSize();
    TestBpGate();
    std::printf("guest_state_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
