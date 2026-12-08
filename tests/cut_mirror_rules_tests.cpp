// GitHub issue #2 r5 stage 1: the pure part of the Scene condition resolver and of route R2's gate (native/mod/cut_mirror_rules.hpp).
// The relation and activation predicate against the decompiles of 0x14240F870 / 0x14241C790, the condition walk over a fake
// memory map (bounds, unknown vtables, the graph's +0x38 / +0x30 fallback), SceneForceGate's refusal table, the write and restore
// plans, the scene array hash and the Scene field parse. No game.
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <map>

#include "cut_mirror_rules.hpp"

using namespace st::cutmirror;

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

// ---------------------------------------------------------------- relation and activation
void TestRelation() {
    // +0x29B short-circuits every relation to true
    for (int rel = -1; rel <= 3; ++rel)
        for (int a = 0; a < 2; ++a)
            for (int b = 0; b < 2; ++b) CHECK(Relation(1, static_cast<std::int8_t>(rel), static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b)));
    // And
    CHECK(!Relation(0, 0, 0, 0));
    CHECK(!Relation(0, 0, 1, 0));
    CHECK(!Relation(0, 0, 0, 1));
    CHECK(Relation(0, 0, 1, 1));
    // Or
    CHECK(!Relation(0, 1, 0, 0));
    CHECK(Relation(0, 1, 1, 0));
    CHECK(Relation(0, 1, 0, 1));
    CHECK(Relation(0, 1, 1, 1));
    // Override: +0x270 alone
    CHECK(!Relation(0, 2, 0, 1));
    CHECK(Relation(0, 2, 1, 0));
    // any other value: true
    CHECK(Relation(0, 3, 0, 0));
    CHECK(Relation(0, -1, 0, 0));
}

SceneFields Active() {
    SceneFields s;
    s.scene = 0x1000;
    s.started = 1;
    s.enabled = 1;
    s.forced = 0;
    s.rel = 0;
    s.c270 = 1;
    s.c271 = 1;
    s.activated = 1;
    return s;
}

void TestPredict() {
    SceneFields s = Active();
    CHECK(PredictActive(s, true));
    CHECK(!PredictActive(s, false));  // the parent's +0x29C
    CHECK(std::strcmp(InactiveWhy(s, false), "its parent is not activated") == 0);
    CHECK(InactiveWhy(s, true)[0] == 0);
    SceneFields t = s;
    t.started = 0;
    CHECK(!PredictActive(t, true));
    t = s;
    t.enabled = 0;
    CHECK(!PredictActive(t, true));
    t = s;
    t.forced = 2;
    CHECK(!PredictActive(t, true));
    t = s;
    t.forced = 1;  // forced 1 is the stream gate's business, not UpdateActivation's
    CHECK(PredictActive(t, true));
    t = s;
    t.stream_cond = 0x55;
    t.c260 = 0;
    CHECK(!PredictActive(t, true));
    t.c260 = 1;
    CHECK(PredictActive(t, true));
    t = s;
    t.stream_cond = 0;
    t.c260 = 0;  // no streaming condition: its cache is not read
    CHECK(PredictActive(t, true));
    t = s;
    t.c271 = 0;
    CHECK(!PredictActive(t, true));
    t.shortc = 1;
    CHECK(PredictActive(t, true));
    // WouldFlip: only an inactive Scene whose own terms hold once its parent is active
    t = s;
    t.activated = 0;
    CHECK(WouldFlip(t));
    t.c270 = 0;
    CHECK(!WouldFlip(t));
    CHECK(!WouldFlip(s));
}

// ---------------------------------------------------------------- the walk over a fake memory map
struct FakeMem {
    std::map<std::uintptr_t, std::uint64_t> q;
    std::map<std::uintptr_t, std::int32_t> d;
    std::map<std::uintptr_t, int> g;  // GUID seed at an address
    bool Q(std::uintptr_t a, std::uint64_t& v) const {
        auto it = q.find(a);
        if (it == q.end()) return false;
        v = it->second;
        return true;
    }
    bool D(std::uintptr_t a, std::int32_t& v) const {
        auto it = d.find(a);
        if (it == d.end()) return false;
        v = it->second;
        return true;
    }
    bool G(std::uintptr_t a, std::uint8_t (&out)[16]) const {
        auto it = g.find(a);
        if (it == g.end()) return false;
        for (int i = 0; i < 16; ++i) out[i] = static_cast<std::uint8_t>(it->second + i);
        return true;
    }
};
WalkVt Vt() {
    WalkVt v;
    v.graph = 0xA0;
    v.bcond = 0xA1;
    v.icond = 0xA2;
    v.econd = 0xA3;
    v.andc = 0xA4;
    v.orc = 0xA5;
    v.bfact = 0xB0;
    v.ifact = 0xB1;
    return v;
}
void Fact(FakeMem& m, std::uintptr_t f, std::uint64_t vt, int seed) {
    m.q[f] = vt;
    m.g[f + 8] = seed;
}
void Leaf(FakeMem& m, std::uintptr_t c, std::uint64_t vt, std::uintptr_t fact) {
    m.q[c] = vt;
    m.q[c + 0x30] = fact;
}
void List(FakeMem& m, std::uintptr_t c, std::uint64_t vt, std::uintptr_t arr, std::initializer_list<std::uintptr_t> subs) {
    m.q[c] = vt;
    m.d[c + 0x30] = static_cast<std::int32_t>(subs.size());
    m.q[c + 0x38] = arr;
    int i = 0;
    for (std::uintptr_t s : subs) m.q[arr + 8ull * static_cast<std::uintptr_t>(i++)] = s;
}

void TestWalk() {
    const WalkVt vt = Vt();
    {  // Bool and Int leaves
        FakeMem m;
        Fact(m, 0x5000, vt.bfact, 1);
        Fact(m, 0x5100, vt.ifact, 2);
        Leaf(m, 0x100, vt.bcond, 0x5000);
        Leaf(m, 0x200, vt.icond, 0x5100);
        CondWalk w;
        WalkCondition(m, 0x100, vt, w);
        WalkCondition(m, 0x200, vt, w);
        CHECK(w.n == 2);
        CHECK(w.f[0].fact == 0x5000 && w.f[0].kind == kFactBool && w.f[0].via == kViaBool && w.f[0].guid[0] == 1);
        CHECK(w.f[1].fact == 0x5100 && w.f[1].kind == kFactInt && w.f[1].via == kViaInt && w.f[1].guid[0] == 2);
        CHECK(w.Evaluable());
        WalkCondition(m, 0x100, vt, w);  // the same fact again: one entry
        CHECK(w.n == 2);
        WalkCondition(m, 0, vt, w);  // a null condition: nothing
        CHECK(w.n == 2 && w.unread == 0);
    }
    {  // a graph: indices, parameters 0x68 apart, the fact at +0x38 else +0x30
        FakeMem m;
        Fact(m, 0x5000, vt.bfact, 1);
        Fact(m, 0x5100, vt.bfact, 2);
        m.q[0x100] = vt.graph;
        m.q[0x130] = 0x700;  // program
        m.q[0x798] = 0x800;  // nc
        m.d[0x840] = 2;      // count
        m.q[0x848] = 0x900;  // indices
        m.q[0x828] = 0xA000; // parameters
        m.d[0x900] = 3;
        m.d[0x904] = 0;
        m.q[0xA000 + 3 * 0x68 + 0x38] = 0x5000;
        m.q[0xA000 + 0 * 0x68 + 0x38] = 0;
        m.q[0xA000 + 0 * 0x68 + 0x30] = 0x5100;
        CondWalk w;
        WalkCondition(m, 0x100, vt, w);
        CHECK(w.n == 2 && w.graphs == 1);
        CHECK(w.f[0].fact == 0x5000 && w.f[0].via == kViaGraph);
        CHECK(w.f[1].fact == 0x5100);
        CHECK(!w.Evaluable());  // a graph program is not evaluable from its facts
        // over the cap: nothing walked, capped
        m.d[0x840] = kWalkGraphMax + 1;
        CondWalk w2;
        WalkCondition(m, 0x100, vt, w2);
        CHECK(w2.n == 0 && w2.capped == 1);
        // a null program: nothing (the collector's own early return)
        m.q[0x130] = 0;
        CondWalk w3;
        WalkCondition(m, 0x100, vt, w3);
        CHECK(w3.n == 0 && w3.unread == 0 && w3.capped == 0);
    }
    {  // And / Or nesting, depth cap, count cap, unknown and enum nodes, foreign fact classes
        FakeMem m;
        Fact(m, 0x5000, vt.bfact, 1);
        Fact(m, 0x5100, vt.bfact, 2);
        Fact(m, 0x5200, 0xEE, 3);  // not a Boolean / Integer fact
        Leaf(m, 0x10000, vt.bcond, 0x5000);
        Leaf(m, 0x11000, vt.bcond, 0x5100);
        Leaf(m, 0x12000, vt.bcond, 0x5200);
        m.q[0x13000] = vt.econd;
        m.q[0x14000] = 0xDEAD;  // an unknown vtable
        List(m, 0x30000, vt.orc, 0x73000, {0x10000, 0x11000});
        List(m, 0x40000, vt.andc, 0x74000, {0x30000, 0x12000, 0x13000, 0x14000});
        CondWalk w;
        WalkCondition(m, 0x40000, vt, w);
        CHECK(w.n == 2 && w.lists == 2 && w.other_facts == 1 && w.enums == 1 && w.unknown == 1);
        CHECK(!w.Evaluable());
        // depth: And(And(And(And(And(leaf))))) - the fifth list level is capped
        List(m, 0x51000, vt.andc, 0x65510, {0x10000});
        List(m, 0x52000, vt.andc, 0x65520, {0x51000});
        List(m, 0x53000, vt.andc, 0x65530, {0x52000});
        List(m, 0x54000, vt.andc, 0x65540, {0x53000});
        List(m, 0x55000, vt.andc, 0x65550, {0x54000});
        CondWalk d4;
        WalkCondition(m, 0x54000, vt, d4);  // four list levels: the leaf is reached
        CHECK(d4.n == 1 && d4.capped == 0);
        CondWalk d5;
        WalkCondition(m, 0x55000, vt, d5);  // five: capped, no fact
        CHECK(d5.n == 0 && d5.capped == 1);
        // count cap
        m.d[0x30000 + 0x30] = kWalkListMax + 1;
        CondWalk c;
        WalkCondition(m, 0x30000, vt, c);
        CHECK(c.n == 0 && c.capped == 1);
        // an unreadable condition pointer
        CondWalk u;
        WalkCondition(m, 0x9999, vt, u);
        CHECK(u.n == 0 && u.unread == 1);
    }
    {  // the fact table's cap
        FakeMem m;
        CondWalk w;
        for (int i = 0; i < kWalkFactsMax + 3; ++i) {
            const std::uintptr_t f = 0x10000 + 0x100ull * static_cast<std::uintptr_t>(i);
            Fact(m, f, vt.bfact, i);
            Leaf(m, 0x200000 + 0x100ull * static_cast<std::uintptr_t>(i), vt.bcond, f);
            WalkCondition(m, 0x200000 + 0x100ull * static_cast<std::uintptr_t>(i), vt, w);
        }
        CHECK(w.n == kWalkFactsMax && w.dropped == 3);
    }
}

// ---------------------------------------------------------------- SceneForceGate
ForceIn Base() {
    ForceIn in;
    in.in_array = true;
    in.scene = Active();
    in.scene.activated = 0;
    in.scene.inst_cond = 0x77;
    in.scene.c270 = 0;
    in.chain_n = 1;
    in.chain[0].in_array = true;
    in.chain[0].f = Active();  // an activated parent
    in.chain[0].f.scene = 0x2000;
    return in;
}
void TestForceGate() {
    ForceIn in = Base();
    ForceVerdict v = SceneForceGate(in);
    CHECK(v.ok && !v.nothing && v.top == -1);
    auto refused = [](const ForceIn& x, const char* word) {
        const ForceVerdict r = SceneForceGate(x);
        if (r.ok || !std::strstr(r.why, word)) std::printf("  why: %s (want '%s')\n", r.why, word);
        return !r.ok && std::strstr(r.why, word) != nullptr;
    };
    ForceIn t = Base();
    t.manager_shutdown = true;
    CHECK(refused(t, "shutting down"));
    t = Base();
    t.in_array = false;
    CHECK(refused(t, "not in the scene array"));
    t = Base();
    t.boss = true;
    CHECK(refused(t, "boss"));
    t = Base();
    t.room_parent = true;
    CHECK(refused(t, "parent private room"));
    t = Base();
    t.force_safe = false;
    CHECK(refused(t, "not force_safe"));
    t = Base();
    t.chain_complete = false;
    CHECK(refused(t, "ancestor is not in the scene array"));
    t = Base();
    t.chain[0].in_array = false;
    CHECK(refused(t, "ancestor 1 is not in the scene array"));
    t = Base();
    t.chain[0].room = true;
    CHECK(refused(t, "parent private room"));
    t = Base();
    t.scene.started = 0;
    CHECK(refused(t, "not started"));
    t = Base();
    t.scene.enabled = 0;
    CHECK(refused(t, "not enabled"));
    t = Base();
    t.scene.forced = 2;
    CHECK(refused(t, "forced inactive"));
    t = Base();
    t.scene.unload = 1;
    CHECK(refused(t, "ForceUnload"));
    t = Base();
    t.scene.deact = 1;
    CHECK(refused(t, "ForceDeactivate"));
    // AlreadyPlaying: refused unless the host's copy plays now, or story_cut 7 <row> 1
    t = Base();
    t.already = 1;
    CHECK(refused(t, "AlreadyPlaying"));
    t.host_cut_live = true;
    CHECK(SceneForceGate(t).ok);
    t.host_cut_live = false;
    t.even_if_already = true;
    CHECK(SceneForceGate(t).ok);
    t = Base();
    t.already = 0;
    CHECK(SceneForceGate(t).ok);
    // two qualifying copies
    t = Base();
    t.copies = 3;
    t.copies_ok = 2;
    CHECK(refused(t, "copies"));
    // an inactive ancestor: refused unless it is the row's allowed parent
    t = Base();
    t.chain[0].f.activated = 0;
    t.chain[0].f.c270 = 0;
    t.chain[0].f.inst_cond = 0x88;
    CHECK(refused(t, "not the row's allowed parent"));
    t.chain[0].allowed = true;
    v = SceneForceGate(t);
    CHECK(v.ok && v.top == 0);
    t.chain[0].f.started = 0;
    CHECK(refused(t, "allowed parent is not started"));
    t.chain[0].f.started = 1;
    t.chain[0].f.unload = 1;
    CHECK(refused(t, "allowed parent has ForceUnload"));
    // an inactive grandparent above an active parent cannot happen in the game (the parent's +0x29C folds its own parent); a
    // parent active stops the chain walk
    t = Base();
    t.chain_n = 2;
    t.chain[1].in_array = true;
    t.chain[1].f = Active();
    CHECK(SceneForceGate(t).ok && SceneForceGate(t).top == -1);
    // sibling / descendant flips: a catalogued one refuses
    t = Base();
    t.flips_n = 1;
    t.flips[0].row = -1;
    CHECK(SceneForceGate(t).ok);  // an uncatalogued Scene with no network known: logged, allowed
    t.flips[0].row = 105;
    CHECK(refused(t, "another catalogued Scene"));
    t.flips[0].row = -1;
    t.flips[0].self_net = true;
    CHECK(refused(t, "self-started"));
    // already activated: nothing to write
    t = Base();
    t.scene.activated = 1;
    v = SceneForceGate(t);
    CHECK(v.ok && v.nothing);
}

void TestWritePlan() {
    SceneFields s = Active();
    s.activated = 0;
    s.stream_cond = 0x10;
    s.c260 = 0;
    s.inst_cond = 0;  // null: its cache is the constructor's 1 and is never written
    s.c270 = 1;
    s.res_cond = 0x30;
    s.c271 = 0;
    CacheWrites w = PlanWrites(s);
    CHECK(w.c260 && !w.c270 && w.c271 && w.Count() == 2);
    CHECK(!PredictActive(s, true) && PredictAfterWrites(s, true));
    CHECK(!PredictAfterWrites(s, false));  // the parent still rules
    s.inst_cond = 0x20;
    s.c270 = 0;
    w = PlanWrites(s);
    CHECK(w.c270 && w.Count() == 3);
    s.c260 = s.c270 = s.c271 = 1;  // all already 1: nothing written
    CHECK(PlanWrites(s).Count() == 0);
    s = Active();
    s.inst_cond = s.stream_cond = s.res_cond = 0;
    s.c270 = 0;  // a zero cache without a condition is never written (pointers are tested for zero only)
    CHECK(PlanWrites(s).Count() == 0);
    // restore: a byte we wrote that still reads 1 goes back; one the game cleared stays; one we did not write is never touched
    CHECK(RestoreByte(1, 0, true));
    CHECK(!RestoreByte(0, 0, true));
    CHECK(!RestoreByte(1, 0, false));
    CHECK(!RestoreByte(1, 1, true));
}

void TestChainActive() {
    ForceIn in = Base();
    in.chain_n = 2;
    in.chain[1].in_array = true;
    in.chain[1].f = Active();
    in.chain[1].f.activated = 0;  // the top inactive: everything below it inactive
    in.chain[0].f.activated = 1;
    bool act[kForceChainMax] = {};
    bool sa = true;
    ChainActive(in, act, &sa);
    CHECK(!act[1] && !act[0] && !sa);
}

void TestHashAndParse() {
    std::uintptr_t a[3] = {0x10, 0x20, 0x30}, b[3] = {0x10, 0x20, 0x40};
    CHECK(SceneArrayHash(2, a, 3) == SceneArrayHash(2, a, 3));
    CHECK(SceneArrayHash(2, a, 3) != SceneArrayHash(2, b, 3));  // equal count, a Scene swapped (critic C2)
    CHECK(SceneArrayHash(2, a, 3) != SceneArrayHash(3, a, 3));  // the +8 state
    CHECK(SceneArrayHash(2, a, 2) != SceneArrayHash(2, a, 3));
    static std::uint8_t raw[kScBytes] = {};
    auto put8 = [](std::uintptr_t off, std::uint8_t v) { raw[off - kScFrom] = v; };
    auto put64 = [](std::uintptr_t off, std::uint64_t v) { std::memcpy(raw + (off - kScFrom), &v, 8); };
    put64(kScStreamCond, 0x1111);
    put64(kScInstCond, 0x2222);
    put64(kScResCond, 0x3333);
    put64(kScParent, 0x4444);
    put64(kScChildren, 0x5555);
    const std::int32_t kids = 3;
    std::memcpy(raw + (kScChildN - kScFrom), &kids, 4);
    const std::uint32_t owned = 2;
    std::memcpy(raw + (kScOwned - kScFrom), &owned, 4);
    put8(kScRel, 2);
    put8(kScStreamCache, 1);
    put8(kScInstCache, 0);
    put8(kScResCache, 1);
    put8(kScEnabled, 1);
    put8(kScStarted, 1);
    put8(kScShort, 0);
    put8(kScActivated, 0);
    put8(kScContent, 3);
    put8(kScForced, 1);
    put8(kScRes, 2);
    put8(kScUnload, 1);
    put8(kScDeact, 0);
    put8(kScGuid, 0xAB);
    const float r = 30.0f;
    std::memcpy(raw + (kScRadius - kScFrom), &r, 4);
    const double pos[3] = {1, 2, 3};
    std::memcpy(raw + (kScPos - kScFrom), pos, sizeof(pos));
    const SceneFields f = ParseScene(0x9000, raw);
    CHECK(f.scene == 0x9000 && f.stream_cond == 0x1111 && f.inst_cond == 0x2222 && f.res_cond == 0x3333);
    CHECK(f.parent == 0x4444 && f.children == 0x5555 && f.child_n == 3 && f.owned == 2 && f.rel == 2);
    CHECK(f.c260 == 1 && f.c270 == 0 && f.c271 == 1 && f.enabled == 1 && f.started == 1 && f.activated == 0);
    CHECK(f.content == 3 && f.forced == 1 && f.res == 2 && f.unload == 1 && f.deact == 0 && f.guid[0] == 0xAB);
    CHECK(f.radius == 30.0f && f.pos[2] == 3);
    // the offsets the plan names, inside the one read
    static_assert(kScResCond >= kScFrom && kScDeact < kScTo && kScUnloadFact < kScTo, "the one read covers every field");
}

void TestMirrorVerdict() {
    char t[160];
    MirrorIn m;
    m.room_parent = true;
    MirrorVerdict(m, t, sizeof(t));
    CHECK(std::strstr(t, "never (parent private room"));
    m = MirrorIn{};
    m.active = true;
    MirrorVerdict(m, t, sizeof(t));
    CHECK(std::strstr(t, "activated here"));
    m = MirrorIn{};
    m.conds = 1;
    m.facts = 2;
    m.listed = 2;
    MirrorVerdict(m, t, sizeof(t));
    CHECK(std::strncmp(t, "reach it (2 of 2", 16) == 0);
    m.listed = 1;
    MirrorVerdict(m, t, sizeof(t));
    CHECK(std::strncmp(t, "partly", 6) == 0);
    m.listed = 0;
    MirrorVerdict(m, t, sizeof(t));
    CHECK(std::strstr(t, "none of its 2 facts"));
    m.facts = 0;
    MirrorVerdict(m, t, sizeof(t));
    CHECK(std::strstr(t, "cannot tell"));
}

// ---------------------------------------------------------------- stage 4: the fact mirror's rules
void TestMirrorNames() {
    CHECK(MirrorSuccessFact("ldfp_00130_success") && MirrorSuccessFact("ldfp_00340_cleared") && MirrorSuccessFact("ldf_mission_success") &&
          MirrorSuccessFact("ldfp_00610_porter_rescued"));
    CHECK(!MirrorSuccessFact("ldfp_00060_Cs02S01300_end") && !MirrorSuccessFact("ldf_story_progression_int") && !MirrorSuccessFact(nullptr));
    CHECK(MirrorFactMission("ldfp_00130_success") == 130 && MirrorFactMission("ldf_00010_Cs00S00200_AlreadyPlaying") == 10);
    CHECK(MirrorFactMission("ldf_mission_success") == -1 && MirrorFactMission("ldfp_0013_x") == -1 && MirrorFactMission("x") == -1 &&
          MirrorFactMission(nullptr) == -1);
}
void TestMirrorGate() {
    MirrorGateIn in;
    CHECK(std::strcmp(MirrorGate(in), "cut_mirror=0") == 0);
    in.mode = kMirrorApply;
    CHECK(std::strstr(MirrorGate(in), "not the guest"));
    in.guest = true;
    CHECK(std::strstr(MirrorGate(in), "byte check"));
    in.calls_ok = true;
    CHECK(std::strstr(MirrorGate(in), "no FACTS"));
    in.have_his = true;
    CHECK(std::strstr(MirrorGate(in), "allow-list differs"));  // a crc mismatch: ignored
    in.crc_ok = true;
    CHECK(std::strstr(MirrorGate(in), "not in the world"));
    in.in_world = true;
    in.world = "loading";
    CHECK(std::strcmp(MirrorGate(in), "loading") == 0);
    in.world = nullptr;
    in.area_change = true;
    CHECK(std::strstr(MirrorGate(in), "area change"));
    in.area_change = false;
    in.host_save_coming = true;
    CHECK(std::strstr(MirrorGate(in), "save is coming"));
    in.host_save_coming = false;
    CHECK(MirrorGate(in) == nullptr);
    in.mode = kMirrorLog;  // log only passes the gate: it decides and logs "would set"
    CHECK(MirrorGate(in) == nullptr);
}
MirrorFactIn Fact(int cls, std::int32_t his, std::int32_t her) {
    MirrorFactIn in;
    in.cls = cls;
    in.rising_only = cls != kMClsC;
    in.his_known = in.her_known = true;
    in.his = his;
    in.her = her;
    return in;
}
void TestMirrorDecide() {
    // unknown on either side, or equal: nothing
    MirrorFactIn u = Fact(kMClsC, 1, 0);
    u.his_known = false;
    CHECK(MirrorFactDecide(u).act == MirrorAct::none);
    u = Fact(kMClsC, 1, 0);
    u.her_known = false;
    CHECK(MirrorFactDecide(u).act == MirrorAct::none);
    CHECK(MirrorFactDecide(Fact(kMClsC, 1, 1)).act == MirrorAct::none);
    // C both ways; P / F / G rising only
    CHECK(MirrorFactDecide(Fact(kMClsC, 1, 0)).act == MirrorAct::set && MirrorFactDecide(Fact(kMClsC, 0, 1)).act == MirrorAct::set);
    for (int cls : {kMClsP, kMClsF, kMClsG}) {
        CHECK(MirrorFactDecide(Fact(cls, 1, 0)).act == MirrorAct::set);
        const MirrorFactOut o = MirrorFactDecide(Fact(cls, 0, 1));
        CHECK(o.act == MirrorAct::refuse && std::strstr(o.why, "rising only") && !o.hard);
    }
    CHECK(MirrorFactDecide(Fact(kMClsG, 7, 3)).act == MirrorAct::set && MirrorFactDecide(Fact(kMClsG, 3, 7)).act == MirrorAct::refuse);
    // cut_mirror_flags / cut_mirror_int
    MirrorFactIn f = Fact(kMClsF, 1, 0);
    f.flags_on = false;
    CHECK(MirrorFactDecide(f).act == MirrorAct::refuse);
    MirrorFactIn g = Fact(kMClsG, 2, 1);
    g.ints_on = false;
    CHECK(MirrorFactDecide(g).act == MirrorAct::refuse);
    // C15: a success fact while its mission may be in progress here (1 or unknown) is never set; cut_mirror_success=1 sets it (hard)
    MirrorFactIn s = Fact(kMClsP, 1, 0);
    s.success = true;
    for (int m : {1, -1}) {
        s.success_mission = m;
        CHECK(MirrorFactDecide(s).act == MirrorAct::refuse);
    }
    s.success_mission = 0;
    CHECK(MirrorFactDecide(s).act == MirrorAct::set && MirrorFactDecide(s).hard);
    s.success_mission = 1;
    s.allow_success = true;
    CHECK(MirrorFactDecide(s).act == MirrorAct::set && MirrorFactDecide(s).hard);
    // owner-row suppression: its row followed here (CUTPLAN to her end + 5 s)
    MirrorFactIn o = Fact(kMClsF, 1, 0);
    o.owner_followed = true;
    CHECK(MirrorFactDecide(o).act == MirrorAct::defer && !MirrorFactDecide(o).hard);
    // GitHub issue #2 extra D1: a story room row her own room entry waits for: its own facts wait too (rising F, any class)
    o = Fact(kMClsF, 1, 0);
    o.owner_room = true;
    CHECK(MirrorFactDecide(o).act == MirrorAct::defer && !MirrorFactDecide(o).hard && std::strstr(MirrorFactDecide(o).why, "private room"));
    o = Fact(kMClsC, 0, 1);
    o.owner_room = true;
    CHECK(MirrorFactDecide(o).act == MirrorAct::defer);
    o = Fact(kMClsF, 1, 1);  // equal: nothing to hold
    o.owner_room = true;
    CHECK(MirrorFactDecide(o).act == MirrorAct::none);
    // F: the owner's network runs here, his cut runs, it ended < 2 s ago; >= 2 s or never planned: set
    o = Fact(kMClsF, 1, 0);
    o.owner_net_running = true;
    CHECK(MirrorFactDecide(o).act == MirrorAct::defer);
    o = Fact(kMClsF, 1, 0);
    o.owner_cut_live = true;
    CHECK(MirrorFactDecide(o).act == MirrorAct::defer);
    o = Fact(kMClsF, 1, 0);
    o.owner_cut_end_ago_ms = 1999;
    CHECK(MirrorFactDecide(o).act == MirrorAct::defer);
    o.owner_cut_end_ago_ms = 2000;
    CHECK(MirrorFactDecide(o).act == MirrorAct::set);
    o.owner_cut_end_ago_ms = -1;
    CHECK(MirrorFactDecide(o).act == MirrorAct::set);
    // ... those apply to F only (a P fact of a running row's mission is no flag of a demo)
    MirrorFactIn p = Fact(kMClsP, 1, 0);
    p.owner_net_running = p.owner_cut_live = true;
    CHECK(MirrorFactDecide(p).act == MirrorAct::set);
    // C14: a falling edge read by a busy Scene waits (hard: the resync brings it); a rising one is not held for that
    MirrorFactIn c = Fact(kMClsC, 0, 1);
    c.reader_busy = true;
    CHECK(MirrorFactDecide(c).act == MirrorAct::defer && MirrorFactDecide(c).hard);
    c = Fact(kMClsC, 1, 0);
    c.reader_busy = true;
    CHECK(MirrorFactDecide(c).act == MirrorAct::set && !MirrorFactDecide(c).hard);
    // ... a rising F fact that is a busy Scene's ForceUnload / ForceDeactivate fact waits too (hard)
    MirrorFactIn fu = Fact(kMClsF, 1, 0);
    fu.force_busy = true;
    CHECK(MirrorFactDecide(fu).act == MirrorAct::defer && MirrorFactDecide(fu).hard);
    // the refusals come before the deferrals (a refused fact never waits)
    MirrorFactIn rf = Fact(kMClsP, 0, 1);
    rf.owner_followed = rf.reader_busy = true;
    CHECK(MirrorFactDecide(rf).act == MirrorAct::refuse);
}
void TestMirrorPickAndWait() {
    MirrorFactOut outs[20];
    for (int i = 0; i < 20; ++i) outs[i].act = i % 2 ? MirrorAct::set : MirrorAct::defer;
    int idx[kMirrorSetsPerTick];
    const int n = MirrorPick(outs, 20, idx);
    CHECK(n == kMirrorSetsPerTick && idx[0] == 1 && idx[7] == 15);  // the rate cap: 8 a tick, in list order
    int two[2];
    CHECK(MirrorPick(outs, 20, two, 2) == 2 && two[1] == 3);
    CHECK(MirrorPick(outs, 0, idx) == 0);
    // C17: a row waits only while a fact it reads can still move
    MirrorRowIn r;
    CHECK(MirrorRowWaitMs(r) == 0);
    r.sets = 1;
    CHECK(MirrorRowWaitMs(r) == kMirrorPendingMs);
    r.sets = 0;
    r.deferred = 2;
    CHECK(MirrorRowWaitMs(r) == kMirrorPendingMs);
    r.deferred = 0;
    r.applied_ago_ms = 500;
    CHECK(MirrorRowWaitMs(r) == kMirrorPendingMs - 500);
    r.applied_ago_ms = kMirrorPendingMs;
    CHECK(MirrorRowWaitMs(r) == 0);
    // C16: a hold made inside a mirror set is dropped only when the host's facts say he played the row
    CHECK(MirrorHeldDrop(true, true) && !MirrorHeldDrop(true, false) && !MirrorHeldDrop(false, true));
    // the bool set detour's exemption: only the fact being mirrored passes; a nested set inside a mirror set is held and marked
    CHECK(MirrorSetPasses(0x1000, 0x1000) && !MirrorSetPasses(0x1000, 0x2000) && !MirrorSetPasses(0, 0x1000) && !MirrorSetPasses(0, 0));
    CHECK(MirrorNested(0x1000, 0x2000) && !MirrorNested(0x1000, 0x1000) && !MirrorNested(0, 0x2000));
}
}  // namespace

// GitHub issue #2 r5 stage 5 (the follow's override, cut_force): the gate's cases the follow relies on
void TestForceFollowGate() {
    // the follow passes host_cut_live for the host's live cut of the row: her AlreadyPlaying then does not refuse; never without it
    ForceIn t = Base();
    t.already = 1;
    CHECK(!SceneForceGate(t).ok && std::strstr(SceneForceGate(t).why, "AlreadyPlaying"));
    t.host_cut_live = true;
    CHECK(SceneForceGate(t).ok);
    // ... but it never lifts any other refusal
    t.room_parent = true;
    CHECK(!SceneForceGate(t).ok);
    t.room_parent = false;
    t.force_safe = false;
    CHECK(!SceneForceGate(t).ok);
    t.force_safe = true;
    t.scene.unload = 1;
    CHECK(!SceneForceGate(t).ok);
    t.scene.unload = 0;
    // an allowed parent that is inactive: written first (top 0), then the Scene; its PlanWrites only for non-null conditions
    t = Base();
    t.chain[0].f.activated = 0;
    t.chain[0].f.inst_cond = 0x88;
    t.chain[0].f.c270 = 0;
    t.chain[0].f.stream_cond = 0;  // null: its cache is never written
    t.chain[0].f.c260 = 0;
    t.chain[0].allowed = true;
    const ForceVerdict v = SceneForceGate(t);
    CHECK(v.ok && v.top == 0 && !v.nothing && std::strstr(v.why, "allowed parent"));
    const CacheWrites pw = PlanWrites(t.chain[0].f);
    CHECK(pw.c270 && !pw.c260 && pw.Count() == 1);
    CHECK(PredictAfterWrites(t.chain[0].f, true));
    // the Scene activated already but its parent not: the parent is still overridden (nothing is not "nothing")
    t.scene.activated = 1;
    CHECK(SceneForceGate(t).ok && !SceneForceGate(t).nothing && SceneForceGate(t).top == 0);
    // critic C19: a descendant the override activates with it (WouldFlip) that is a catalogued row or holds a self network refuses
    SceneFields child = Active();
    child.activated = 0;
    CHECK(WouldFlip(child));
    t = Base();
    t.flips_n = 1;
    std::memset(t.flips[0].guid, 7, 16);
    t.flips[0].row = 44;
    CHECK(!SceneForceGate(t).ok && std::strstr(SceneForceGate(t).why, "row 44"));
    child.c271 = 0;  // its own condition false: it stays inactive (not a flip)
    CHECK(!WouldFlip(child));
}

// ---------------------------------------------------------------- r5 review fixes
// finding 2: the override's saved Scenes are written again only in the world they were saved in, each checked by its GUID
void TestForceLive() {
    ForceLiveIn in;
    in.player_was = in.player_now = 0x1000;
    in.area_was = in.area_now = 100;
    CHECK(ForceLiveDecide(in) == ForceLive::ok);
    in.same_serial = false;  // the mod's own load
    CHECK(ForceLiveDecide(in) == ForceLive::forget);
    in.same_serial = true;
    in.player_now = 0x2000;  // a death retry / Knot Space return: a new player entity
    CHECK(ForceLiveDecide(in) == ForceLive::forget);
    in.player_now = 0x1000;
    in.area_now = 200;  // an area change (the section follow): the serial does not move
    CHECK(ForceLiveDecide(in) == ForceLive::forget);
    in.area_now = -1;   // unread: not a change, but nothing is known: the other tests decide
    CHECK(ForceLiveDecide(in) == ForceLive::ok);
    in.area_now = 100;
    in.loading = true;
    CHECK(ForceLiveDecide(in) == ForceLive::skip);
    in.loading = false;
    in.area_pending = true;
    CHECK(ForceLiveDecide(in) == ForceLive::skip);
    in.area_pending = false;
    in.shutdown = true;
    CHECK(ForceLiveDecide(in) == ForceLive::skip);
    in.shutdown = false;
    in.player_now = 0;  // no player now (a load): not now, not forgotten
    CHECK(ForceLiveDecide(in) == ForceLive::skip);
    // a world change wins over a busy one
    in.same_serial = false;
    in.loading = true;
    CHECK(ForceLiveDecide(in) == ForceLive::forget);
    std::uint8_t a[16], b[16];
    std::memset(a, 3, 16);
    std::memcpy(b, a, 16);
    CHECK(ForceEntryLive(true, true, a, b));
    CHECK(!ForceEntryLive(false, true, a, b));  // out of the array
    CHECK(!ForceEntryLive(true, false, a, b));  // its GUID unreadable
    b[15] = 4;                                  // another Scene at the same address (a pooled allocation reused)
    CHECK(!ForceEntryLive(true, true, a, b));
}
// finding 3: an uncatalogued flip that starts its own content (self_net, from +0x208 AutoStart) refuses; one that does not passes
void TestForceSelfNet() {
    ForceIn t;
    t.in_array = true;
    t.scene.started = t.scene.enabled = 1;
    t.scene.inst_cond = 0x10;
    t.flips_n = 2;
    t.flips[0].row = -1;
    t.flips[1].row = -1;
    CHECK(SceneForceGate(t).ok);
    t.flips[1].self_net = true;
    CHECK(!SceneForceGate(t).ok && std::strstr(SceneForceGate(t).why, "self-started"));
}
// finding 4: the registry walks are asked only when they can change the decision; lazily filled equals fully filled
void TestMirrorBusyLazy() {
    const int classes[4] = {kMClsC, kMClsP, kMClsF, kMClsG};
    int asked = 0, total = 0;
    for (int ci = 0; ci < 4; ++ci)
        for (int rising = 0; rising < 2; ++rising)
            for (int ro = 0; ro < 2; ++ro)
                for (int on = 0; on < 2; ++on)
                    for (int fol = 0; fol < 2; ++fol)
                        for (int netrun = 0; netrun < 2; ++netrun)
                            for (int rb = 0; rb < 2; ++rb)
                                for (int fb = 0; fb < 2; ++fb) {
                                    MirrorFactIn in;
                                    in.cls = classes[ci];
                                    in.his_known = in.her_known = true;
                                    in.his = rising ? 1 : 0;
                                    in.her = rising ? 0 : 1;
                                    in.rising_only = ro != 0;
                                    in.flags_on = in.ints_on = on != 0;
                                    in.owner_followed = fol != 0;
                                    in.owner_net_running = netrun != 0;
                                    in.reader_busy = rb != 0;
                                    in.force_busy = fb != 0;
                                    const MirrorFactOut full = MirrorFactDecide(in);
                                    MirrorFactIn lazy = in;
                                    lazy.reader_busy = lazy.force_busy = false;
                                    const int need = MirrorBusyNeeded(lazy);
                                    if (need == 1) lazy.reader_busy = in.reader_busy;
                                    if (need == 2) lazy.force_busy = in.force_busy;
                                    const MirrorFactOut got = MirrorFactDecide(lazy);
                                    ++total;
                                    asked += need ? 1 : 0;
                                    CHECK(got.act == full.act && got.hard == full.hard && std::strcmp(got.why, full.why) == 0);
                                }
    CHECK(asked > 0 && asked < total);
    // the case of the finding: a rising-only fact she has and he lacks: refused before any walk
    MirrorFactIn f = Fact(kMClsF, 0, 1);
    f.rising_only = true;
    CHECK(MirrorBusyNeeded(f) == 0);
    MirrorFactIn c = Fact(kMClsC, 0, 1);
    CHECK(MirrorBusyNeeded(c) == 1);   // a C falling edge: its readers are looked at
    MirrorFactIn r = Fact(kMClsF, 1, 0);
    r.rising_only = true;
    CHECK(MirrorBusyNeeded(r) == 2);   // an F rising edge: its force facts are looked at
    r.owner_followed = true;           // deferred before: nothing to look at
    CHECK(MirrorBusyNeeded(r) == 0);
}
// finding 6: a gate shut for a passing reason makes every row's "nothing pending" unknown (stale) until it opens again
void TestMirrorStale() {
    MirrorGateIn in;
    in.mode = kMirrorApply;
    in.guest = in.calls_ok = in.have_his = in.crc_ok = in.in_world = true;
    CHECK(MirrorGate(in) == nullptr && !MirrorGateStale(in));
    in.world = "the game is loading";
    CHECK(MirrorGateStale(in));
    in.world = nullptr;
    in.area_change = true;
    CHECK(MirrorGateStale(in));
    in.area_change = false;
    in.host_save_coming = true;
    CHECK(MirrorGateStale(in));
    in.host_save_coming = false;
    in.in_world = false;
    CHECK(MirrorGateStale(in));
    // shut for a lasting reason: the mirror will not move anything (not stale: the follow holds or forces at once)
    in.have_his = false;
    CHECK(!MirrorGateStale(in));
    in.have_his = true;
    in.crc_ok = false;
    CHECK(!MirrorGateStale(in));
    in.crc_ok = true;
    in.calls_ok = false;
    CHECK(!MirrorGateStale(in));
    in.calls_ok = true;
    in.mode = kMirrorLog;  // log only never sets: nothing to wait for
    CHECK(!MirrorGateStale(in));
    MirrorRowIn r;
    CHECK(MirrorRowWaitMs(r) == 0);
    r.stale = true;
    CHECK(MirrorRowWaitMs(r) == kMirrorPendingMs);
}

int main() {
    TestRelation();
    TestPredict();
    TestWalk();
    TestForceGate();
    TestForceFollowGate();
    TestWritePlan();
    TestChainActive();
    TestHashAndParse();
    TestMirrorVerdict();
    TestMirrorNames();
    TestMirrorGate();
    TestMirrorDecide();
    TestMirrorPickAndWait();
    TestForceLive();
    TestForceSelfNet();
    TestMirrorBusyLazy();
    TestMirrorStale();
    std::printf("cut_mirror_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
