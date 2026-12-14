// Cargo in shared vehicles, the pure part (native/mod/vehicle_cargo_rules.hpp; round 43 M9 G71). No game.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "vehicle_cargo_rules.hpp"

using namespace st::vcargorules;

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

bool Near(double a, double b, double eps) { return std::fabs(a - b) <= eps; }

void TestGate() {
    CHECK(GateOf(0, true, true, true) == Gate::off_solo);
    CHECK(GateOf(1, true, false, true) == Gate::off_switch);
    CHECK(GateOf(2, false, true, true) == Gate::off_host_save);
    CHECK(GateOf(2, true, true, false) == Gate::off_world_cargo);
    CHECK(GateOf(1, true, true, true) == Gate::on && GateOf(2, true, true, true) == Gate::on);
    CHECK(std::strcmp(GateText(Gate::on), "on") == 0 && std::strstr(GateText(Gate::off_switch), "vehicle_cargo=0"));
}

Vcar Sample() {
    Vcar m;
    m.seq = 7, m.world = 3, m.nv = 2, m.np = 3;
    m.v[0].host_id = 0x101, m.v[0].kind = 2, m.v[0].n = 2;
    m.v[1].host_id = 0x202, m.v[1].kind = 1, m.v[1].n = 1, m.v[1].dropped = 4;
    for (unsigned i = 0; i < 3; ++i) {
        Piece& p = m.p[i];
        p.sid = static_cast<std::uint16_t>(i + 1), p.idx = static_cast<std::uint16_t>(100 + i), p.code = 0xA0000000u + i;
        p.model = static_cast<std::uint8_t>(i), p.kase = 1, p.slot = static_cast<std::uint8_t>(i == 2 ? 69 : 0), p.flags = static_cast<std::uint8_t>(i == 1 ? kPfGranted | kPfOrder : 0);
        p.t[0] = -1.25f + i, p.t[1] = 0.5f, p.t[2] = -31.9f;
        p.q[0] = 0, p.q[1] = 0.70710678f, p.q[2] = 0, p.q[3] = 0.70710678f;
        p.order = static_cast<std::uint16_t>(20 + i);
    }
    return m;
}

void TestWire() {
    const Vcar m = Sample();
    std::uint8_t b[kMaxSize];
    const std::size_t n = EncodeVcar(m, b, sizeof(b));
    CHECK(n == kHeadSize + 2 * kVehSize + 3 * kPieceSize);
    CHECK(st::wcargorules::TypeOf(b, n) == kTypeVcar);
    Vcar d;
    CHECK(DecodeVcar(b, n, d));
    CHECK(d.seq == 7 && d.world == 3 && d.nv == 2 && d.np == 3 && d.v[1].host_id == 0x202 && d.v[1].dropped == 4 && d.v[0].kind == 2);
    for (unsigned i = 0; i < 3; ++i) {
        CHECK(d.p[i].sid == m.p[i].sid && d.p[i].idx == m.p[i].idx && d.p[i].code == m.p[i].code && d.p[i].flags == m.p[i].flags);
        CHECK(d.p[i].slot == m.p[i].slot && d.p[i].order == m.p[i].order && d.p[i].model == m.p[i].model);
        for (int a = 0; a < 3; ++a) CHECK(Near(d.p[i].t[a], m.p[i].t[a], 0.0006));
        for (int a = 0; a < 4; ++a) CHECK(Near(d.p[i].q[a], m.p[i].q[a], 0.0001));
    }
    CHECK(d.First(1) == 2 && d.VehicleOf(0) == 0 && d.VehicleOf(2) == 1 && d.VehicleOf(3) == -1);
    // refused: a wrong size, a truncated buffer, a count mismatch, a place beyond 32 m, an unknown flag, a vehicle id 0
    CHECK(!DecodeVcar(b, n - 1, d) && !DecodeVcar(b, 8, d) && !DecodeVcar(nullptr, n, d));
    CHECK(EncodeVcar(m, b, n - 1) == 0);
    Vcar bad = m;
    bad.v[0].n = 1;
    CHECK(EncodeVcar(bad, b, sizeof(b)) == 0);
    bad = m;
    bad.p[0].t[2] = 32.5f;
    CHECK(EncodeVcar(bad, b, sizeof(b)) == 0 && !Fits(bad.p[0].t));
    bad = m;
    bad.p[0].t[0] = NAN;
    CHECK(EncodeVcar(bad, b, sizeof(b)) == 0);
    bad = m;
    bad.p[0].flags = 0x80;
    CHECK(EncodeVcar(bad, b, sizeof(b)) == 0);
    std::uint8_t c[kMaxSize];
    std::memcpy(c, b, n);
    c[16] = c[17] = c[18] = c[19] = 0;  // vehicle 0's id
    CHECK(!DecodeVcar(c, n, d));
    std::memcpy(c, b, n);
    c[5] = 7;  // another BAG1 type
    CHECK(!DecodeVcar(c, n, d));
    // the largest message fits the link's 1024 B
    Vcar big;
    big.nv = kMaxVehicles, big.np = kMaxPieces;
    for (unsigned i = 0; i < kMaxVehicles; ++i) big.v[i].host_id = i + 1, big.v[i].n = kMaxPieces / kMaxVehicles;
    std::uint8_t bb[1024];
    CHECK(EncodeVcar(big, bb, sizeof(bb)) == kMaxSize && kMaxSize == 944);
    Vcar none;
    CHECK(EncodeVcar(none, bb, sizeof(bb)) == kHeadSize && DecodeVcar(bb, kHeadSize, d) && d.np == 0);
}

void TestFrame() {
    // a vehicle turned 90 degrees about z (its x axis is world y), at (10, 20, 5)
    Xf v;
    v.p[0] = 10, v.p[1] = 20, v.p[2] = 5;
    const float r90[3][3] = {{0, 1, 0}, {-1, 0, 0}, {0, 0, 1}};
    std::memcpy(v.r, r90, sizeof(r90));
    Xf piece;
    piece.p[0] = 10, piece.p[1] = 22, piece.p[2] = 6;
    std::memcpy(piece.r, r90, sizeof(r90));
    float p[3], r[3][3];
    LocalOf(v, piece, p, r);
    CHECK(Near(p[0], 2, 1e-5) && Near(p[1], 0, 1e-5) && Near(p[2], 1, 1e-5));
    CHECK(Near(r[0][0], 1, 1e-6) && Near(r[1][1], 1, 1e-6) && Near(r[0][1], 0, 1e-6));
    Xf back;
    Compose(v, p, r, back);
    for (int a = 0; a < 3; ++a) CHECK(Near(back.p[a], piece.p[a], 1e-5));
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) CHECK(Near(back.r[i][j], piece.r[i][j], 1e-6));
    // the vehicle moved: the piece goes with it
    Xf v2 = v;
    v2.p[0] = 100;
    Compose(v2, p, r, back);
    CHECK(Near(back.p[0], 100, 1e-5) && Near(back.p[1], 22, 1e-5));
}

void TestMemo() {
    static Memo m;
    m.Clear();
    CHECK(!m.Seen(5) && m.MarkSeen(5) && m.Seen(5) && m.MarkSeen(5) && m.n_seen == 1);
    MemoEntry* a = m.Add(5, 300, 0xAB);
    CHECK(a && a->host_id == 5 && !a->cleared && m.Add(5, 300, 0xAB) == a && m.Find(300, 0xAB) == a && !m.Find(300, 0xAC));
    a->cleared = true;
    CHECK(m.Count(true) == 1 && m.Count(false) == 0);
    for (unsigned i = 0; i < Memo::kMax; ++i) m.Add(6, static_cast<std::uint16_t>(1000 + i), 1);
    CHECK(m.full == 1);
    for (unsigned i = 0; i < Memo::kVehicles + 2; ++i) m.MarkSeen(100 + i);
    CHECK(m.n_seen == Memo::kVehicles && !m.MarkSeen(999));
    m.Clear();
    CHECK(!m.Seen(5) && !m.Find(300, 0xAB));
}

void TestClear() {
    ClearIn in;
    in.in_memo = in.state_ok = in.holder_flag = in.in_this_carrier = true;
    CHECK(DecideClear(in) == ClearWhy::clear);
    ClearIn x = in;
    x.proxy = true;
    CHECK(DecideClear(x) == ClearWhy::proxy);
    x = in, x.in_memo = false;
    CHECK(DecideClear(x) == ClearWhy::hers);
    x = in, x.in_this_carrier = false;
    CHECK(DecideClear(x) == ClearWhy::moved);
    x = in, x.state_ok = false;
    CHECK(DecideClear(x) == ClearWhy::state);
    x = in, x.holder_flag = false;  // the delete would leave the carrier's slot pointing at a deleted piece
    CHECK(DecideClear(x) == ClearWhy::not_held);
    x = in, x.tries = kClearTries;
    CHECK(DecideClear(x) == ClearWhy::gave_up);
    CHECK(std::strstr(ClearWhyText(ClearWhy::not_held), "NOT cleared") && std::strcmp(ClearWhyText(ClearWhy::clear), "cleared") == 0);
}

void TestProps() {
    PropIn in;
    CHECK(PropFor(in) == PropWhy::no_vehicle);
    in.vehicle_here = true;
    CHECK(PropFor(in) == PropWhy::no_model);
    in.model_ok = true;
    CHECK(PropFor(in) == PropWhy::draw);
    in.granted = true;  // granted, her proxy not made yet: still drawn
    CHECK(PropFor(in) == PropWhy::draw);
    in.proxy_here = true;  // she carries it: no prop in the vehicle
    CHECK(PropFor(in) == PropWhy::proxy);
    in.granted = in.proxy_here = false, in.her_copy = true;  // her own copy still there: her game draws it
    CHECK(PropFor(in) == PropWhy::her_copy);
}

void TestMove() {
    MoveIn in;
    CHECK(DecideMove(in) == MoveKind::none);
    in.dst_shared = true;  // her own piece into his vehicle: allowed (her sandbox)
    CHECK(DecideMove(in) == MoveKind::none);
    in.any_proxy = true;  // his piece (her proxy) into his vehicle: refused
    CHECK(DecideMove(in) == MoveKind::load_refused);
    in = MoveIn{}, in.any_proxy = true;  // a proxy elsewhere: not this guard's
    CHECK(DecideMove(in) == MoveKind::none);
    in = MoveIn{}, in.src_host_copy = true;  // an uncleared copy of his piece taken out: refused
    CHECK(DecideMove(in) == MoveKind::take_refused);
    CHECK(std::strstr(MoveLine(MoveKind::load_refused), "Nothing was loaded") && std::strstr(MoveLine(MoveKind::take_refused), "Nothing was taken"));
    CHECK(std::strncmp(MoveLine(MoveKind::load_refused), "Co-op: ", 7) == 0 && MoveLine(MoveKind::none)[0] == 0);
    Throttle t;
    CHECK(t.Allow(MoveKind::load_refused, 1000) && !t.Allow(MoveKind::load_refused, 5000) && t.Allow(MoveKind::take_refused, 5000));
    CHECK(t.Allow(MoveKind::load_refused, 11001) && !t.Allow(MoveKind::none, 50000));
}

void TestPick() {
    const Vcar m = Sample();  // sids 1 (v0), 2 (v0, granted), 3 (v1)
    CHECK(PickUnload(m, 1, 0) == 0 && PickUnload(m, 2, 0) == 2 && PickUnload(m, 3, 0) == -1 && PickUnload(m, 0, 0) == -1);
    CHECK(PickUnload(m, 1, 0x202) == 2 && PickUnload(m, 2, 0x202) == -1 && PickUnload(m, 1, 0x999) == -1);
    Vcar z = m;
    z.p[0].sid = 0;  // not in the table (full): not requestable
    CHECK(PickUnload(z, 1, 0x101) == -1);
}

void TestSend() {
    const Vcar a = Sample();
    Vcar b = a;
    CHECK(SameCensus(a, b));
    b.p[0].t[0] += 0.01f;
    CHECK(SameCensus(a, b));
    b.p[0].t[0] += 0.05f;
    CHECK(!SameCensus(a, b));
    b = a, b.p[1].flags = 0;
    CHECK(!SameCensus(a, b));
    b = a, b.world = 4;
    CHECK(!SameCensus(a, b));
    CHECK(SendNow(true, 100, 99) && !SendNow(false, 100, 0) && SendNow(false, 5000, 0));
}
}  // namespace

// round 50 (r14): slot type 69 (PassengerSeat) is the driver's own pack, not vehicle cargo (vehicle_cargo_seat=1)
void TestSeat() {
    static_assert(kSlotPassengerSeat == 69, "the PassengerSeat slot type");
    // the host's census: the key off lists everything (as before); on, slot 69 is left out, every other slot listed
    CHECK(HostLists(69, false) && HostLists(1, false));
    CHECK(!HostLists(69, true) && HostLists(0, true) && HostLists(1, true) && HostLists(68, true) && HostLists(70, true));
    CHECK(SeatSlot(69, true) && !SeatSlot(69, false) && !SeatSlot(5, true));
    // the guest's first sight: the key off memos everything (as before)
    CHECK(FirstSightOf(69, true, false) == FirstSight::memo && FirstSightOf(69, false, false) == FirstSight::memo);
    // on: another slot memo'd whoever drives; slot 69 of the vehicle she drives is her pack (kept)
    CHECK(FirstSightOf(1, true, true) == FirstSight::memo && FirstSightOf(1, false, true) == FirstSight::memo);
    CHECK(FirstSightOf(69, true, true) == FirstSight::her_pack);
    // the critique's side effect: slot 69 non-empty while nobody drives her copy (her copy came from a save written while the
    // host drove): still cleared (a leftover copy of his pack; keeping it would duplicate it), and named for the log
    CHECK(FirstSightOf(69, false, true) == FirstSight::leftover);
    CHECK(std::strstr(FirstSightText(FirstSight::leftover), "cleared") && std::strstr(FirstSightText(FirstSight::her_pack), "kept"));
    // a cleared leftover goes through the usual delete decision (in the memo)
    ClearIn in;
    in.in_memo = true, in.state_ok = true, in.holder_flag = true, in.in_this_carrier = true;
    CHECK(DecideClear(in) == ClearWhy::clear);
    // her pack is not in the memo: kept as hers
    in.in_memo = false;
    CHECK(DecideClear(in) == ClearWhy::hers);
}

int main() {
    TestSeat();
    TestGate();
    TestWire();
    TestFrame();
    TestMemo();
    TestClear();
    TestProps();
    TestMove();
    TestPick();
    TestSend();
    std::printf("vehicle_cargo_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
