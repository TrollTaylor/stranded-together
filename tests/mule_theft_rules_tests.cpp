// MULE cargo theft, the pure part (native/mod/mule_theft_rules.hpp; round 43 M9 G73). No game.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "mule_theft_rules.hpp"

using namespace st::mtrules;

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
    CHECK(GateOf(2, true, false, true) == Gate::off_switch);
    CHECK(GateOf(1, false, true, true) == Gate::off_host_save);
    CHECK(GateOf(2, false, true, true) == Gate::off_host_save);  // a host_save=0 guest plays her own world: her MULEs are hers
    CHECK(GateOf(1, true, true, false) == Gate::off_handover);   // the host steals only her proxies (the hand-over's)
    CHECK(GateOf(2, true, true, false) == Gate::on);             // her suppression needs only her sandbox
    CHECK(GateOf(1, true, true, true) == Gate::on);
    CHECK(std::strcmp(GateText(Gate::on), "on") == 0);
    CHECK(std::strstr(GateText(Gate::off_switch), "mule_theft=0") != nullptr);
    CHECK(std::strstr(GateText(Gate::off_switch), "opt-in") != nullptr);
    CHECK(std::strstr(WhyText(Why::off), "mule_theft=1") != nullptr);
    // round 43 review fix: the guest's guard is its own switch (mule_guard), independent of the opt-in theft
    CHECK(GuardGateOf(0, true, true) == Gate::off_solo);
    CHECK(GuardGateOf(1, true, true) == Gate::off_not_guest);   // the host's MULEs are his own world's: never suppressed
    CHECK(GuardGateOf(2, true, false) == Gate::off_guard_switch);
    CHECK(GuardGateOf(2, false, true) == Gate::off_host_save);  // her own world: her MULEs are hers
    CHECK(GuardGateOf(2, true, true) == Gate::on);              // the theft off (mule_theft=0) does not matter here
    CHECK(GateOf(2, true, false, true) == Gate::off_switch && GuardGateOf(2, true, true) == Gate::on);
    CHECK(std::strstr(GateText(Gate::off_guard_switch), "mule_guard=0") != nullptr);
    for (int g = 0; g <= static_cast<int>(Gate::off_not_guest); ++g) CHECK(std::strcmp(GateText(static_cast<Gate>(g)), "?") != 0);
}

void TestPickHold() {
    HoldIn h[3];
    CHECK(PickHold(nullptr, 0) == -1);
    CHECK(PickHold(h, 3) == -1);  // nothing open: her own pack only
    h[0].sid = 5, h[0].carried = false;  // handed, no proxy yet
    h[1].sid = 6, h[1].carried = true, h[1].dropped = true;  // her proxy lies on the ground in her world: not on her
    CHECK(PickHold(h, 3) == -1);
    h[2].sid = 7, h[2].carried = true;
    CHECK(PickHold(h, 3) == 2);
    h[1].dropped = false;  // picked up again
    CHECK(PickHold(h, 3) == 1);
    h[1].sid = 0;
    CHECK(PickHold(h, 3) == 2);
}

void TestPickPost() {
    PostIn p[4];
    CHECK(PickPost(p, 4) == -1);
    p[0].mule_post = true, p[0].slot_ok = false, p[0].d = 10;  // a MULE post whose slot did not check
    p[1].mule_post = false, p[1].slot_ok = true, p[1].d = 5;   // not a MULE post
    p[2].mule_post = true, p[2].slot_ok = true, p[2].d = 900;
    p[3].mule_post = true, p[3].slot_ok = true, p[3].d = 300;
    CHECK(PickPost(p, 4) == 3);
    p[3].d = -1;  // a bad distance
    CHECK(PickPost(p, 4) == 2);
    p[2].d = std::nan("");  // NaN
    CHECK(PickPost(p, 4) == -1);
}

TheftIn Ready(Trigger t) {
    TheftIn in;
    in.trig = t, in.on = true, in.sites_ok = true, in.in_world = true, in.peer_takes = true, in.have_hold = true, in.piece_read = true, in.piece_ground = true,
    in.have_post = true, in.post_m = 120;
    return in;
}

void TestDecide() {
    CHECK(Decide(Ready(Trigger::grab)) == Why::ok);
    TheftIn in = Ready(Trigger::grab);
    in.on = false;
    CHECK(Decide(in) == Why::off);
    in = Ready(Trigger::grab), in.sites_ok = false;
    CHECK(Decide(in) == Why::sites);
    in = Ready(Trigger::grab), in.in_world = false;
    CHECK(Decide(in) == Why::busy);
    // her own pack: never stolen into his world (before the peer and the cooldown)
    in = Ready(Trigger::grab), in.have_hold = false, in.peer_takes = false, in.cooling = true;
    CHECK(Decide(in) == Why::her_own_pack);
    // an old guest build: nothing is sent, nothing is stolen
    in = Ready(Trigger::grab), in.peer_takes = false;
    CHECK(Decide(in) == Why::peer);
    in = Ready(Trigger::grab), in.cooling = true;
    CHECK(Decide(in) == Why::cooldown);
    in = Ready(Trigger::grab), in.piece_read = false;
    CHECK(Decide(in) == Why::piece_unread);
    in = Ready(Trigger::grab), in.piece_ground = false;  // he picked it up, or it is already in a post
    CHECK(Decide(in) == Why::piece_moved);
    in = Ready(Trigger::grab), in.have_post = false;
    CHECK(Decide(in) == Why::no_post);
    // the reach: a real grab needs his camp's post near her; the dev op takes any live post
    in = Ready(Trigger::grab), in.post_m = kGrabPostM + 1;
    CHECK(Decide(in) == Why::post_far);
    in.post_m = kGrabPostM;
    CHECK(Decide(in) == Why::ok);
    in = Ready(Trigger::dev), in.post_m = 5000;
    CHECK(Decide(in) == Why::ok);
    in.post_m = kDevPostM + 1;
    CHECK(Decide(in) == Why::post_far);
    in.post_m = std::nan("");  // NaN: never ok
    CHECK(Decide(in) == Why::post_far);
    for (int w = 0; w <= static_cast<int>(Why::post_far); ++w) CHECK(std::strcmp(WhyText(static_cast<Why>(w)), "?") != 0);
    CHECK(std::strstr(WhyText(Why::her_own_pack), "her own pack") != nullptr);
}

// r21: a site as the two installers see it: once hooked its first bytes are our jump, never the game's again.
struct SiteModel {
    bool game_bytes = true, ours = false;
    bool Use() {
        const SiteUse u = UseSite(ours, game_bytes);
        if (u == SiteUse::install) ours = true, game_bytes = false;
        return u != SiteUse::off;
    }
};
void TestSite() {
    CHECK(UseSite(false, true) == SiteUse::install);
    CHECK(UseSite(false, false) == SiteUse::off);  // another build, or somebody else's hook: never hooked
    CHECK(UseSite(true, false) == SiteUse::share);  // our own jump: the v1.0.11 bug read this as a failed check
    CHECK(UseSite(true, true) == SiteUse::share);
    // two features on ONE site (v1.0.11 to v1.0.16: the story lock and the guard on the can-move check): the second user finds our
    // jump, not the game's bytes, and must still be on. This tests the rule only: the real installers have a site each since r21.
    SiteModel one;
    CHECK(one.Use());
    CHECK(!one.game_bytes);  // a plain byte check would turn the second one off
    CHECK(one.Use() && one.ours);
    SiteModel other;
    other.game_bytes = false;
    CHECK(!other.Use() && !other.ours);
}

void TestTake() {
    TakeIn in;
    CHECK(!RefuseTake(in));
    in.guard = true, in.actor_read = true, in.frozen_mirror = true;
    CHECK(RefuseTake(in));
    in.piece_in_air = true;  // 0x142ACC050 took the piece out of its post first: never refused
    CHECK(!RefuseTake(in));
    in.piece_in_air = false, in.frozen_mirror = false;  // a MULE her own game runs: her world's own theft
    CHECK(!RefuseTake(in));
    in.frozen_mirror = true, in.actor_read = false;  // unread: the game's own answer
    CHECK(!RefuseTake(in));
    in.actor_read = true, in.guard = false;  // mule_guard=0 or a failed byte check
    CHECK(!RefuseTake(in));
}

void TestWire() {
    Theft m;
    m.sid = 0x1234, m.code = 0x2A49BC9E, m.post_id = 77, m.pos[0] = 1.5f, m.pos[1] = -2.25f, m.pos[2] = 300.0f;
    std::uint8_t b[64];
    CHECK(EncodeTheft(m, b, sizeof(b)) == kTheftSize);
    CHECK(EncodeTheft(m, b, kTheftSize - 1) == 0);
    CHECK(W::TypeOf(b, kTheftSize) == kTypeTheft);
    Theft r;
    CHECK(DecodeTheft(b, kTheftSize, r));
    CHECK(r.sid == m.sid && r.code == m.code && r.post_id == 77 && r.pos[0] == 1.5f && r.pos[1] == -2.25f && r.pos[2] == 300.0f);
    CHECK(!DecodeTheft(b, kTheftSize - 1, r));
    CHECK(!DecodeTheft(b, kTheftSize + 1, r));
    b[5] = 8;  // another type
    CHECK(!DecodeTheft(b, kTheftSize, r));
    b[5] = kTypeTheft;
    b[8] = 0, b[9] = 0;  // sid 0
    CHECK(!DecodeTheft(b, kTheftSize, r));
    Theft z;
    CHECK(EncodeTheft(z, b, sizeof(b)) == 0);  // sid 0 is never sent
    m.post_id = -1;
    CHECK(EncodeTheft(m, b, sizeof(b)) == kTheftSize && DecodeTheft(b, kTheftSize, r) && r.post_id == -1);
}

void TestLines() {
    char out[160];
    LineText(Line::host_stolen, "Ann", out, sizeof(out));
    CHECK(std::strcmp(out, "A MULE stole your cargo from Ann: it is in a MULE post") == 0);
    LineText(Line::her_stolen, "Bob", out, sizeof(out));
    CHECK(std::strcmp(out, "A MULE stole Bob's cargo from you: it is in their MULE post") == 0);
    LineText(Line::her_stolen, "", out, sizeof(out));
    CHECK(std::strstr(out, "the host's cargo") != nullptr);
    LineText(Line::host_stolen, nullptr, out, sizeof(out));
    CHECK(std::strstr(out, "the guest") != nullptr);
    char small[8];
    LineText(Line::host_stolen, "Ann", small, sizeof(small));
    CHECK(std::strlen(small) == 7);
}
}  // namespace

int main() {
    TestGate();
    TestPickHold();
    TestPickPost();
    TestDecide();
    TestSite();
    TestTake();
    TestWire();
    TestLines();
    std::printf("mule_theft_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
