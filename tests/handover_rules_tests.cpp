// The hand-over, the pure part (native/mod/handover_rules.hpp; round 43 M9 G69). No game.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "handover_rules.hpp"

using namespace st::handrules;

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
    CHECK(GateOf(1, true, true, false) == Gate::off_world_cargo);
    CHECK(GateOf(1, true, true, true) == Gate::on && GateOf(2, true, true, true) == Gate::on);
    CHECK(std::strcmp(GateText(Gate::on), "on") == 0);
}

// The rule table: what a proxy is made for.
void TestKind() {
    PieceInfo p;
    CHECK(KindOf(p) == Kind::unread);
    p.item_ok = true;
    // order cargo: attribute 0, an ordinary case, an order link (story 11's morphine: order 20)
    p.attr = 0, p.kase = 0, p.contents = 0, p.order = 20, p.code = 709475486u;
    CHECK(KindOf(p) == Kind::order && Proxyable(Kind::order));
    // an order piece with an amount stays order cargo
    p.amount = 3;
    CHECK(KindOf(p) == Kind::order);
    // materials: no order, an amount
    p.order = 0;
    CHECK(KindOf(p) == Kind::material && !Proxyable(Kind::material));
    p.amount = 0;
    CHECK(KindOf(p) == Kind::no_order && !Proxyable(Kind::no_order));
    // a non-finite amount is not an amount
    p.amount = NAN;
    CHECK(KindOf(p) == Kind::no_order);
    p.amount = 0;
    // gear cases and personal pieces: kit when the give list knows the code, else other; neither proxied
    p.kase = 2;
    CHECK(KindOf(p) == Kind::other && !Proxyable(Kind::other));
    p.kase = 0, p.attr = 1;
    CHECK(KindOf(p) == Kind::other);
    p.code = st::giverules::kAllowed[0].code;  // the handgun
    CHECK(KindOf(p) == Kind::kit && !Proxyable(Kind::kit));
    // story cargo (cargo_rules StoryOf) with / without an order: story / hazard
    for (std::uint8_t k = 0; k < 40; ++k)
        for (std::uint8_t c = 0; c < 8; ++c)
            if (st::cargorules::StoryOf(k, c) != st::cargorules::Story::none && !st::cargorules::GearCase(k)) {
                PieceInfo s;
                s.item_ok = true, s.kase = k, s.contents = c, s.order = 5;
                CHECK(KindOf(s) == Kind::story);
                s.order = 0;
                CHECK(KindOf(s) == Kind::hazard);
                CHECK(!Proxyable(Kind::story) && !Proxyable(Kind::hazard));
                k = 40;
                break;
            }
    for (int k = 1; k <= 8; ++k) CHECK(KindText(static_cast<Kind>(k))[0] != '?');
}

void TestDecide() {
    GrantIn in;
    in.peer_takes = true, in.kind = Kind::order, in.piece_read = true, in.piece_on_ground = true;
    CHECK(DecideGrant(in) == GrantWhy::ok);
    GrantIn a = in;
    a.peer_takes = false;
    CHECK(DecideGrant(a) == GrantWhy::peer_old);
    a = in, a.already_held = true;
    CHECK(DecideGrant(a) == GrantWhy::already);
    a = in, a.piece_read = false;
    CHECK(DecideGrant(a) == GrantWhy::piece_unread);
    a = in, a.piece_on_ground = false;
    CHECK(DecideGrant(a) == GrantWhy::piece_held);
    a = in, a.kind = Kind::kit;
    CHECK(DecideGrant(a) == GrantWhy::kind);
    a = in, a.kind = Kind::material;
    CHECK(DecideGrant(a) == GrantWhy::kind);
    a = in, a.holds_active = kMaxHolds;
    CHECK(DecideGrant(a) == GrantWhy::holds_full);
    static_assert(kMaxHolds == 32 && kMaxProxies == 32, "r15 B3: a whole order's cargo (up to 32 pieces) can be handed over");
    CHECK(std::strstr(GrantWhyText(GrantWhy::holds_full), "32") != nullptr);
    a = in, a.holds_active = kMaxHolds - 1;
    CHECK(DecideGrant(a) == GrantWhy::ok);
    for (int w = 0; w <= 6; ++w) CHECK(GrantWhyText(static_cast<GrantWhy>(w))[0] != '?');
}

void TestWire() {
    Hand h;
    h.kind = Kind::order, h.flags = kHandHerCopy, h.req = 0x80000001u, h.sid = 7, h.host_slot = 4321, h.code = 709475486u, h.order = 20, h.life = 180, h.coat = 0xFF;
    std::uint8_t b[64];
    const std::size_t n = EncodeHand(h, b, sizeof(b));
    CHECK(n == kHandSize && std::memcmp(b, "BAG1", 4) == 0 && b[4] == 1 && b[5] == kTypeHand);
    CHECK(st::wcargorules::TypeOf(b, n) == kTypeHand);
    Hand d;
    CHECK(DecodeHand(b, n, d) && d.kind == Kind::order && d.flags == kHandHerCopy && d.req == 0x80000001u && d.sid == 7 && d.host_slot == 4321 && d.code == 709475486u &&
          d.order == 20 && d.life == 180 && d.coat == 0xFF);
    CHECK(!DecodeHand(b, n - 1, d));
    CHECK(EncodeHand(h, b, kHandSize - 1) == 0);
    Hand z = h;
    z.sid = 0;
    CHECK(EncodeHand(z, b, sizeof(b)) == 0);
    z = h, z.flags = 2;
    CHECK(EncodeHand(z, b, sizeof(b)) == 0);
    EncodeHand(h, b, sizeof(b));
    b[6] = 9;  // an unknown kind
    CHECK(!DecodeHand(b, kHandSize, d));
    EncodeHand(h, b, sizeof(b));
    b[7] = 4;  // an unknown flag
    CHECK(!DecodeHand(b, kHandSize, d));
    // round 43 (G67 review fix): his piece's cargo slot rides in the old pad byte; 0 (an older host) is "unknown"
    CHECK(d.cargo == 0);
    Hand c = h;
    c.cargo = 3;
    CHECK(EncodeHand(c, b, sizeof(b)) == kHandSize && b[26] == 3 && b[27] == 0 && DecodeHand(b, kHandSize, d) && d.cargo == 3 && d.order == 20);
    c.cargo = 65;  // out of range: sent as unknown
    CHECK(EncodeHand(c, b, sizeof(b)) == kHandSize && b[26] == 0 && DecodeHand(b, kHandSize, d) && d.cargo == 0);
    EncodeHand(h, b, sizeof(b));
    b[26] = 200;  // a bad slot on the wire: read as unknown, the hand-over itself still decodes
    CHECK(DecodeHand(b, kHandSize, d) && d.cargo == 0 && d.sid == 7);
    // the cargo id: order id with the slot in bits 48..53 (the terminal's request builder 0x1433BD3B0)
    CHECK(CargoSlotOf(60ull | (2ull << 48), 60) == 3);
    CHECK(CargoSlotOf(60ull, 60) == 1);
    CHECK(CargoSlotOf(60ull | (63ull << 48), 60) == 64);
    CHECK(CargoSlotOf(61ull | (2ull << 48), 60) == 0);                  // another order
    CHECK(CargoSlotOf(60ull | (2ull << 48) | (1ull << 60), 60) == 0);   // other high bits: not an order's cargo id
    CHECK(CargoSlotOf(60ull, 0) == 0);
    CHECK(CargoIdOf(60, 3) == (60ull | (2ull << 48)) && CargoIdOf(60, 1) == 60ull && CargoIdOf(60, 64) == (60ull | (63ull << 48)));
    CHECK(CargoIdOf(60, 0) == 0 && CargoIdOf(0, 3) == 0 && CargoIdOf(60, 65) == 0);
    CHECK(CargoSlotOf(CargoIdOf(1366, 17), 1366) == 17);
    // the census / request / answer decoders refuse type 4 (an older build counts it as bad, nothing else)
    st::wcargorules::Answer a;
    EncodeHand(h, b, sizeof(b));
    CHECK(!st::wcargorules::DecodeAnswer(b, kHandSize, a));

    ProxyMsg m;
    m.state = PState::dropped, m.req = 3, m.sid = 7, m.slot = 77, m.code = 709475486u, m.pos[0] = -1153.5f, m.pos[1] = 338.25f, m.pos[2] = 12;
    const std::size_t k = EncodeProxy(m, b, sizeof(b));
    CHECK(k == kProxySize && b[5] == kTypeProxy && b[6] == static_cast<std::uint8_t>(PState::dropped));
    ProxyMsg e;
    CHECK(DecodeProxy(b, k, e) && e.state == PState::dropped && e.req == 3 && e.sid == 7 && e.slot == 77 && e.code == 709475486u && e.pos[0] == -1153.5f &&
          e.pos[1] == 338.25f && e.pos[2] == 12);
    CHECK(!DecodeHand(b, k, h));
    CHECK(!DecodeProxy(b, k + 1, e));
    ProxyMsg bad = m;
    bad.pos[1] = NAN;
    CHECK(EncodeProxy(bad, b, sizeof(b)) == 0);
    bad = m, bad.sid = 0;
    CHECK(EncodeProxy(bad, b, sizeof(b)) == 0);
    EncodeProxy(m, b, sizeof(b));
    b[6] = 8;
    CHECK(!DecodeProxy(b, kProxySize, e));
    for (int s = 1; s <= 7; ++s) CHECK(PStateText(static_cast<PState>(s))[0] != '?');
}

// The host's hold: offered -> handed -> carried -> returned, the return exactly once.
void TestHold() {
    Holds hs;
    Hold* h = hs.Offer(7, 0xAAAA, 500, Kind::order, 20, 200, 190, 1000);
    CHECK(h && h->st == HoldState::offered && hs.Active() == 1 && hs.offers == 1 && hs.Find(7) == h);
    // not granted yet: nothing
    HoldStep s = StepHold(*h, Seen::owner_none, true, 1100);
    CHECK(s.act == HoldAct::none && h->st == HoldState::offered);
    // the table granted it: HAND
    s = StepHold(*h, Seen::owner_guest, true, 1200);
    CHECK(s.act == HoldAct::send_hand && h->st == HoldState::handed && h->hand_sent == 1);
    // no "made" yet: HAND again every 3 s, at most 3 times
    CHECK(StepHold(*h, Seen::owner_guest, true, 2000).act == HoldAct::none);
    CHECK(StepHold(*h, Seen::owner_guest, true, 4200).act == HoldAct::send_hand && h->hand_sent == 2);
    CHECK(StepHold(*h, Seen::owner_guest, true, 7200).act == HoldAct::send_hand && h->hand_sent == 3);
    CHECK(StepHold(*h, Seen::owner_guest, true, 10200).act == HoldAct::none);
    // made: carried
    s = OnProxyMsg(*h, PState::made, 10500);
    CHECK(s.act == HoldAct::none && h->st == HoldState::carried);
    // dropped / picked: still hers
    CHECK(OnProxyMsg(*h, PState::dropped, 11000).act == HoldAct::none && h->st == HoldState::carried);
    CHECK(StepHold(*h, Seen::owner_guest, true, 60000).act == HoldAct::none);  // no time limit while carried
    // the link goes: back to the host, exactly once
    s = StepHold(*h, Seen::owner_none, false, 61000);
    CHECK(s.act == HoldAct::give_back && s.why == Back::link_lost);
    CHECK(GiveBack(*h, s.why) && h->st == HoldState::returned && h->back == Back::link_lost);
    CHECK(!GiveBack(*h, Back::removed));  // a second return: never
    CHECK(StepHold(*h, Seen::owner_none, false, 62000).act == HoldAct::none);
    CHECK(OnProxyMsg(*h, PState::removed, 62000).act == HoldAct::none);
    CHECK(hs.Find(7) == nullptr && hs.Active() == 0);
    // a returned slot is reused
    Hold* h2 = hs.Offer(8, 0xBBBB, 600, Kind::order, 21, 0xFF, 0xFF, 70000);
    CHECK(h2 == h && h2->sid == 8 && h2->st == HoldState::offered && h2->back == Back::none);
}

void TestHoldEnds() {
    // the offer the table never granted: cancelled after kOfferMs (no return: it was never hers)
    Hold h;
    h.st = HoldState::offered, h.t_offer = 0;
    CHECK(StepHold(h, Seen::owner_none, true, kOfferMs - 1).act == HoldAct::none);
    HoldStep s = StepHold(h, Seen::owner_none, true, kOfferMs);
    CHECK(s.act == HoldAct::cancel && s.why == Back::not_granted);
    CHECK(!GiveBack(h, Back::not_granted) && h.st == HoldState::returned);  // an offer's end is not a return
    // handed, no proxy within kMadeMs
    Hold a;
    a.st = HoldState::handed, a.t_hand = 0, a.t_sent = 0, a.hand_sent = kHandTries;
    s = StepHold(a, Seen::owner_guest, true, kMadeMs);
    CHECK(s.act == HoldAct::give_back && s.why == Back::no_proxy);
    // carried: his pick-up / a revoke / the entry gone
    Hold c;
    c.st = HoldState::carried;
    CHECK(StepHold(c, Seen::owner_host, true, 1).why == Back::host_took);
    CHECK(StepHold(c, Seen::owner_none, true, 1).why == Back::revoked);
    CHECK(StepHold(c, Seen::missing, true, 1).why == Back::entry_gone);
    CHECK(StepHold(c, Seen::owner_guest, false, 1).why == Back::link_lost);
    // her reports
    Hold d;
    d.st = HoldState::carried;
    CHECK(OnProxyMsg(d, PState::gone, 1).why == Back::proxy_gone);
    CHECK(OnProxyMsg(d, PState::left, 1).why == Back::her_world);
    CHECK(OnProxyMsg(d, PState::removed, 1).why == Back::removed);
    Hold e;
    e.st = HoldState::handed;
    CHECK(OnProxyMsg(e, PState::failed, 1).why == Back::proxy_failed);
    // a lost "made": her later report says the proxy exists
    CHECK(OnProxyMsg(e, PState::picked, 5).act == HoldAct::none && e.st == HoldState::carried && e.t_made == 5);
    // an offer or a free hold takes no report
    Hold f;
    f.st = HoldState::offered;
    CHECK(OnProxyMsg(f, PState::made, 1).act == HoldAct::none && f.st == HoldState::offered);
    for (int b = 0; b <= static_cast<int>(Back::stolen); ++b) CHECK(BackText(static_cast<Back>(b))[0] != '?');
    // round 43 (G73): her dropped / picked reports say where her proxy is (a MULE's grab steals only one on her)
    Hold g;
    g.st = HoldState::carried;
    CHECK(OnProxyMsg(g, PState::dropped, 1).act == HoldAct::none && g.dropped && g.st == HoldState::carried);
    CHECK(OnProxyMsg(g, PState::picked, 2).act == HoldAct::none && !g.dropped);
    CHECK(GiveBack(g, Back::stolen) && g.back == Back::stolen && g.st == HoldState::returned);
    CHECK(!GiveBack(g, Back::stolen));  // exactly once
    // the holds are bounded
    Holds hs;
    for (unsigned i = 0; i < kMaxHolds; ++i) CHECK(hs.Offer(static_cast<std::uint16_t>(i + 1), 1, 1, Kind::order, 1, 0, 0, 0) != nullptr);
    CHECK(hs.Offer(99, 1, 1, Kind::order, 1, 0, 0, 0) == nullptr && hs.Active() == kMaxHolds);
}

void TestProxies() {
    Proxies ps;
    Proxy* p = ps.New(7);
    CHECK(p && p->sid == 7 && p->st == ProxyState::free);
    p->st = ProxyState::making, p->code = 0xAAAA;
    CHECK(ps.Find(7) == p && ps.Active() == 1 && ps.BySlot(-1, 0xAAAA) == nullptr);
    p->st = ProxyState::on_sam, p->slot = 4000;
    CHECK(ps.BySlot(4000, 0xAAAA) == p && ps.BySlot(4000, 0xBBBB) == nullptr && ps.BySlot(4001, 0xAAAA) == nullptr);
    for (unsigned i = 1; i < kMaxProxies; ++i) {
        Proxy* q = ps.New(static_cast<std::uint16_t>(10 + i));
        CHECK(q != nullptr);
        q->st = ProxyState::on_sam;
    }
    CHECK(ps.New(50) == nullptr);
    // the new slot after the create: one not held before, the highest
    const std::uint32_t before[2] = {100, 300};
    const std::uint32_t now1[2] = {100, 300};
    CHECK(NewSlot(before, 2, now1, 2) == -1);
    const std::uint32_t now2[3] = {100, 300, 4000};
    CHECK(NewSlot(before, 2, now2, 3) == 4000);
    const std::uint32_t now3[3] = {4000, 100, 4100};
    CHECK(NewSlot(before, 2, now3, 3) == 4100);
    CHECK(NewSlot(nullptr, 0, now3, 3) == 4100);
}

void TestWhere() {
    SlotRead r;
    CHECK(WhereOf(r) == Where::gone);
    r.read = true, r.use = 1, r.same_code = true, r.held = 1, r.dist = 0.5;
    CHECK(WhereOf(r) == Where::on_sam);
    r.dist = 10;  // held but far from her Sam: elsewhere (a vehicle's carrier)
    CHECK(WhereOf(r) == Where::elsewhere);
    r.held = 0, r.holder = false, r.entity = true;
    CHECK(WhereOf(r) == Where::on_ground);
    r.holder = true;
    CHECK(WhereOf(r) == Where::elsewhere);
    r.same_code = false;  // the slot holds another piece now
    CHECK(WhereOf(r) == Where::gone);
    r.same_code = true, r.use = 0;
    CHECK(WhereOf(r) == Where::gone);
}

void TestCensusRevokes() {
    CHECK(!CensusRevokes(1, 99999, 1000));  // still granted
    CHECK(!CensusRevokes(-1, 99999, 1000)); // not in his census (he walked away): no verdict
    CHECK(!CensusRevokes(0, 1000 + kCensusTrustMs - 1, 1000));  // a census from before the grant may still be in flight
    CHECK(CensusRevokes(0, 1000 + kCensusTrustMs, 1000));
    CHECK(!CensusRevokes(0, 99999, 0));  // not made yet
}

void TestValue() {
    CHECK(ValueOf(st::cargorules::kCondUnknown, 1000) < 0);
    CHECK(ValueOf(100, 0) < 0);
    CHECK(std::fabs(ValueOf(200, 1000) - 1000) < 1e-9);
    CHECK(std::fabs(ValueOf(100, 1000) - 500) < 1e-9);
    // the round trip through the census' condition byte
    for (std::uint8_t c = 0; c <= 200; c = static_cast<std::uint8_t>(c + 7))
        CHECK(st::cargorules::CondByte(static_cast<float>(ValueOf(c, 3600)), 3600) == c);
}

void TestLines() {
    char b[160];
    LineText(Line::her_received, "Taylor", b, sizeof(b));
    CHECK(std::strcmp(b, "Taylor handed you the cargo") == 0);
    LineText(Line::her_back, nullptr, b, sizeof(b));
    CHECK(std::strcmp(b, "The cargo went back to the host") == 0);
    LineText(Line::host_given, "Ana", b, sizeof(b));
    CHECK(std::strcmp(b, "Ana carries your cargo") == 0);
    LineText(Line::host_back, "", b, sizeof(b));
    CHECK(std::strcmp(b, "The guest no longer carries your cargo") == 0);
    LineText(Line::host_back, "A", b, 4);  // truncated, terminated
    CHECK(std::strlen(b) == 3);
}
}  // namespace

int main() {
    TestGate();
    TestKind();
    TestDecide();
    TestWire();
    TestHold();
    TestHoldEnds();
    TestProxies();
    TestWhere();
    TestCensusRevokes();
    TestValue();
    TestLines();
    std::printf("handover_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
