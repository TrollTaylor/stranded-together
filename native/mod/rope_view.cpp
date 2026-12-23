// The drawn rope (rope_view.hpp). The curve and the joints are rope_rules.hpp's; here the game's side of it: the prop, the players'
// waists, the ground under the rope, when it is there.
//
// No ds.exe site of its own. The prop loads through the spawner (realbody::BeginByPath, holo::SpawnPoll / SpawnAlive /
// SpawnTeardown), is checked and made a loose prop (gear::AdoptLooseProp: hidden, awake, no collision), its pose is replaced in its
// own model updates (realbody::SetRope), the ground comes from the game's ray (ecombat::RawRay): each byte-checked in its own module.
//
// Two threads: the tick simulates and publishes a Shape; Fill (the model's update, any thread) moves the ends of the newest one to
// where the two bodies are by then, so the knots stay on the belts at any frame rate.
#include "rope_view.hpp"

#define NOMINMAX
#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "config.hpp"
#include "enemy_combat.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "link.hpp"
#include "log.hpp"
#include "nametags.hpp"
#include "overlay/overlay_tags.hpp"
#include "partner_gear.hpp"
#include "partner_holo.hpp"
#include "partner_source.hpp"
#include "player_roster.hpp"
#include "real_body.hpp"
#include "rope_rules.hpp"
#include "suit_colour.hpp"
#include "tether.hpp"
#include "tether_rules.hpp"
#include "vehicle_sync.hpp"

namespace st::ropeview {
namespace {

namespace R = st::roperules;
namespace T = st::tetherrules;
using R::V;

constexpr char kPath[] = "ds/entities/cinematics/demo_ship_rope_def";
constexpr char kGuid[] = "86b09d53-dcd3-fa48-ac4c-11cd2e9b1ed7";
constexpr unsigned kMaxRopes = realbody::kMaxRopes;
static_assert(R::kJoints == realbody::kRopeJoints && sizeof(R::Local) == sizeof(realbody::RopeLocal));
constexpr unsigned kHips = 1, kSpine = 4, kLegR = 61, kLegL = 66;  // Sam's skeleton
constexpr double kKeepHiddenMs = 15000.0;  // a hidden rope stays loaded this long (a cutscene, a short ride)
constexpr double kOthersM = 80.0;          // a rope between two other players: only this near to us
constexpr unsigned kMaxFails = 3;
constexpr unsigned kRays = 8;              // a tick, for each rope
constexpr std::uint32_t kStampEnd = 0x258;  // Entity: the time stamp its last update ended at (real_body.cpp)

double g_qpc_us = 0;
double NowUs() noexcept {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * g_qpc_us;
}

// ---------------------------------------------------------------- from the tick to the model's update
// The four joints that make a waist, in the body's own skeleton.
struct Joints4 {
    game::Entity* e = nullptr;
    unsigned j[4] = {}, n = 0;  // hips, spine, leg R, leg L; how many joints it has
};
// Where an end will be when the frame is drawn. A partner's body stands already where the tick placed it, in the pose it was last
// drawn in: nothing to add. Our own Sam walks in his own update, somewhere in this frame: when it is over his joints are read again,
// before that he is taken a step as long as the last one further. A copy's joints are never read outside the tick: in its own
// update they are the animation's for a moment, before our pose is in them.
struct End {
    bool own = false;
    Joints4 sam;        // own: our Sam, also under a self view body (which goes with him)
    V sam_c;            // his waist in the tick
    V step;
};
struct Pub {
    R::Shape shape;
    End end[2];
    double rise[2] = {};      // of each end's turns, over the look's own height
    bool sam_is_end[2] = {};  // the end is our Sam's own body, not a self view's
    std::uint64_t tsc = 0;    // the tick
    bool ahead = true;
};
// One writer (the tick), readers that try again.
class Mail {
public:
    void Write(const Pub& v) noexcept {
        const std::uint32_t s = seq_.load(std::memory_order_relaxed);
        seq_.store(s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        std::memcpy(&data_, &v, sizeof(v));
        seq_.store(s + 2, std::memory_order_release);
    }
    bool Read(Pub& out) const noexcept {
        for (int i = 0; i < 3; ++i) {
            const std::uint32_t a = seq_.load(std::memory_order_acquire);
            if (a & 1) continue;
            std::memcpy(&out, &data_, sizeof(out));
            std::atomic_thread_fence(std::memory_order_acquire);
            if (seq_.load(std::memory_order_relaxed) == a) return a != 0;
        }
        return false;
    }

private:
    std::atomic<std::uint32_t> seq_{0};
    Pub data_;
};
static_assert(std::is_trivially_copyable_v<Pub>);
Mail g_mail[kMaxRopes];
std::atomic<std::uint32_t> g_fills{0}, g_fill_us_x10{0}, g_fill_lost{0};  // Fill's runs, their time, a waist it could not read

// Fault-free reads only: any thread.
bool ReadWaist(const Joints4& e, double up, R::Waist* w) noexcept {
    double p[4][3];
    if (!e.e || !e.n) return false;
    for (int k = 0; k < 4; ++k)
        if (!realbody::JointWorldN(e.e, e.j[k], e.n, p[k])) return false;
    const auto v = [&](int k) { return V{p[k][0], p[k][1], p[k][2]}; };
    return R::MakeWaist(v(0), v(1), v(2), v(3), up, w);
}

bool Fill(unsigned k, const double (&p)[3], const float (&r)[3][3], realbody::RopeLocal (&out)[realbody::kRopeJoints]) noexcept {
    const double t0 = NowUs();
    static thread_local Pub u;
    if (k >= kMaxRopes || !g_mail[k].Read(u)) return false;
    // the tick places it without a rotation
    for (int a = 0; a < 3; ++a)
        if (!(std::fabs(r[a][a] - 1.0f) < 1e-3f)) return false;
    R::Waist w[2] = {u.shape.a, u.shape.b};
    for (int k2 = 0; k2 < 2; ++k2) {
        const End& e = u.end[k2];
        if (!e.own || !u.ahead) continue;
        std::uint64_t done = 0;
        R::Waist now;
        if (partner::mem::Read(reinterpret_cast<std::uintptr_t>(e.sam.e) + kStampEnd, &done, sizeof(done)) && done >= u.tsc) {
            if (ReadWaist(e.sam, u.shape.look.up + u.rise[k2], &now) && R::Len(now.c - e.sam_c) < 1.5) {
                if (u.sam_is_end[k2]) w[k2] = now;
                else w[k2].c = w[k2].c + (now.c - e.sam_c);
            } else {
                g_fill_lost.fetch_add(1, std::memory_order_relaxed);
            }
        } else {
            w[k2].c = w[k2].c + e.step;
        }
    }
    R::MoveEnds(u.shape, w[0], w[1]);
    const bool ok = R::Joints(u.shape, V{p[0], p[1], p[2]}, reinterpret_cast<R::Local(&)[R::kJoints]>(out));
    g_fills.fetch_add(1, std::memory_order_relaxed);
    g_fill_us_x10.fetch_add(static_cast<std::uint32_t>((NowUs() - t0) * 10.0), std::memory_order_relaxed);
    return ok;
}

// ---------------------------------------------------------------- the ropes (game thread)
struct Side {
    Joints4 body;
    End end;
    R::Waist w;
    bool have = false;   // w is this frame's
    V last;              // our Sam's waist a frame ago
    bool last_ok = false;
    game::WorldTransform world{}, world_before{};
    bool world_ok = false, before_ok = false;
};
struct Rope {
    bool used = false, loading = false, live = false, posed = false, visible = false;
    unsigned a = 0, b = 0;  // the two players
    holo::Spawn sp;
    std::uint8_t freq = 0xFF;
    double wanted_ms = 0, coll_next_ms = 0, last_ms = 0, last_dt = 0, bad_ms = 0;
    unsigned coll_again = 0;
    V origin;
    Side side[2];
    double angle[2] = {};
    bool angle_ok = false, hair = false;
    R::Rope sim;
    R::Edge edge;
    suitcol::Paint paint;
    std::uint32_t painted = 0;
    unsigned span = 0, ray = 0;
    double len = 0;             // as the pull or the rule has it
    double shown = 0;           // the drawn one: from knot to knot
    double rise[2] = {};        // End.rise
    // an edge we looked for ourselves
    V seen, seen_a, seen_b;
    bool have_seen = false, looked = false;
    unsigned unseen = 0;
    double look_ms = 0;
    bool drawn = false;       // shown now, as the model or as the line
    const char* why = nullptr;  // why it is not, as last logged
};
Rope g_rope[kMaxRopes];
// What is known of a rope besides the rule: from our own pull, or from the frames of the two it ties.
struct Link {
    R::See::Pull pull = R::See::Pull::silent;
    double len = 0;
    float e = 0;         // how taut
    bool bent = false;
    V bend;
};
R::Look g_look;
// The model is a dark steel grey cable, on a road black on black. A climbing rope is made to be seen: Bridges orange.
std::uint32_t g_colour = 0xD8701C;
bool g_paint_logged = false;
bool g_dev = false, g_stopped = false, g_ahead = true, g_line_test = false;
double g_test_len = 0;             // the debug action's own rope
unsigned g_fails = 0;              // loads that failed or props that were refused
char g_model_off[120] = "";        // why the model is not used any more in this game run
bool g_ray_fault = false, g_ray_logged = false, g_line_logged = false, g_any = false, g_line_up = false;
// the evidence of the last seconds
struct Meter {
    double next_ms = 0, gap[2] = {}, gap_sum[2] = {}, us = 0, us_max = 0;
    unsigned ticks = 0, gaps[2] = {}, wide = 0;  // wide: over 3 cm
} g_m;

bool DevAllowed() noexcept { return g_dev || automation::Enabled(); }
bool ModelUsable() noexcept { return !g_model_off[0] && !g_line_test; }

void Hide(Rope& r) noexcept {
    if (r.visible && r.live && holo::SpawnAlive(r.sp)) partner::SetVisible(r.sp.e, false);
    r.visible = false;
}
unsigned Index(const Rope& r) noexcept { return static_cast<unsigned>(&r - g_rope); }
void Drop(Rope& r, const char* why) noexcept {
    if (!r.used) return;
    realbody::ClearRope(Index(r));
    if (r.live && !holo::SpawnAlive(r.sp)) {
        r.sp = holo::Spawn{};  // the game removed it (a load): nothing of ours to take down
    } else {
        Hide(r);
        char step[96] = {};
        if (r.sp.e || r.sp.sp) holo::SpawnTeardown(r.sp, why, step, sizeof(step));
    }
    Log("[rope] p%u-p%u: removed (%s)", r.a, r.b, why);
    r = Rope{};
}
// The prop is gone, and its colour with it. The handles go too: the next prop's drawable may get the same address, and the game's undo
// (0x14237A960) of an override that its mesh does not have works on a pointer it never set.
void Unpainted(Rope& r) noexcept { r.painted = 0, r.paint = suitcol::Paint{}; }
void ModelOff(const char* why) noexcept {
    std::snprintf(g_model_off, sizeof(g_model_off), "%s", why);
    Log("[rope] the rope's model is not used any more in this game run: %s; a plain line instead", why);
}
void PropFailed(Rope& r, const char* what, const char* why) noexcept {
    ++g_fails;
    Log("[rope] p%u-p%u: %s: %s (%u of %u)", r.a, r.b, what, why, g_fails, kMaxFails);
    realbody::ClearRope(Index(r));
    Hide(r);
    char step[96] = {};
    if (r.sp.e || r.sp.sp) holo::SpawnTeardown(r.sp, what, step, sizeof(step));
    r.sp = holo::Spawn{};
    r.loading = r.live = r.posed = false;
    r.freq = 0xFF;
    Unpainted(r);
    if (g_fails >= kMaxFails && !g_model_off[0]) ModelOff(why);
}

// The prop's own life: asked for, loaded, checked, posed, shown. True: it is on the screen with our pose.
bool Prop(Rope& r, double now) noexcept {
    if (!ModelUsable()) {
        if (r.live || r.loading) {
            realbody::ClearRope(Index(r));
            Hide(r);
            char step[96] = {};
            if (r.sp.e || r.sp.sp) holo::SpawnTeardown(r.sp, "the line instead", step, sizeof(step));
            r.sp = holo::Spawn{};
            r.loading = r.live = r.posed = false;
            Unpainted(r);
        }
        return false;
    }
    char why[200] = "no entity";
    if (r.live && !holo::SpawnAlive(r.sp)) {
        realbody::ClearRope(Index(r));
        r.sp = holo::Spawn{};
        r.live = r.posed = r.visible = false;
        r.freq = 0xFF;
        Unpainted(r);
        Log("[rope] p%u-p%u: the game removed the prop; loading it again", r.a, r.b);
    }
    if (!r.live && !r.loading) {
        game::WorldTransform at{};
        at.pos.x = r.origin.x, at.pos.y = r.origin.y, at.pos.z = r.origin.z;
        at.rot.m[0][0] = at.rot.m[1][1] = at.rot.m[2][2] = 1.0f;
        if (!realbody::BeginByPath(kPath, kGuid, at, 0x7E7D0000u + Index(r), &r.sp, why, sizeof(why))) {
            PropFailed(r, "not started", why);
            return false;
        }
        r.loading = true;
        return false;
    }
    if (r.loading) {
        switch (holo::SpawnPoll(r.sp, why, sizeof(why))) {
            case holo::SpawnState::loading: return false;
            case holo::SpawnState::cancelled:
            case holo::SpawnState::failed: PropFailed(r, "did not load", why); return false;
            case holo::SpawnState::realized: break;
        }
        r.loading = false;
        if (!r.sp.e || !gear::AdoptLooseProp(r.sp.e, "rope", why, sizeof(why))) {
            PropFailed(r, "refused", why);
            return false;
        }
        partner::ReadVtable(r.sp.e, &r.sp.vt);
        partner::ReadGuid(r.sp.e, &r.sp.guid);
        r.live = true;
        r.coll_next_ms = now + 1000.0;
        if (!realbody::SetRope(Index(r), &r.sp, &Fill, why, sizeof(why))) {
            PropFailed(r, "cannot be posed", why);
            return false;
        }
        Log("[rope] live: p%u-p%u: joints %u, no collision", r.a, r.b, R::kJoints);
    }
    if (now >= r.coll_next_ms) {
        r.coll_next_ms = now + 1000.0;
        const int k = vsync::CopyCollisionKeepOff(r.sp.e, "rope");
        if (k == 0) ++r.coll_again;
        if (k < 0 || r.coll_again > 3) {
            g_fails = kMaxFails;  // a rope that can be bumped into is worse than a line
            PropFailed(r, "removed", k < 0 ? "its collision could not be kept off" : "its collision kept coming back");
            return false;
        }
    }
    realbody::BoostEntity(r.sp.e, "rope", &r.freq);
    if (r.painted != g_colour + 1) {
        r.painted = g_colour + 1;  // one try for each prop: without it the rope keeps the model's own grey
        const bool ok = suitcol::PaintModel(r.paint, reinterpret_cast<std::uintptr_t>(r.sp.e), "inSampler_TextureSet", g_colour, why, sizeof(why));
        if (!ok || !g_paint_logged || DevAllowed()) Log("[rope] p%u-p%u: colour %06X %s: %s", r.a, r.b, g_colour, ok ? "on" : "NOT on (its own grey)", why);
        g_paint_logged = true;
    }
    if (!r.posed) {
        // 35 m of rope straight up is what the model shows by itself: never drawn before our pose is in it
        r.posed = realbody::RopeApplies(Index(r)) > 0;
        if (!r.posed) {
            if (r.bad_ms == 0) r.bad_ms = now;
            if (now - r.bad_ms > 5000.0) {
                realbody::RopeCounters(Index(r), why, sizeof(why));
                PropFailed(r, "never took our pose", why);
                r.bad_ms = 0;
            }
            return false;
        }
        r.bad_ms = 0;
    }
    return true;
}

// Where the prop stands: in the middle (its pose is relative to it). It is moved every frame, by a hair even when nothing moves: the
// game updates and draws anew only a prop that moved. A pose that only a forced update put in was seen on the screen up to half a
// second late (run 20261222-153749-rope-tmp).
bool PlaceProp(Rope& r, const V& want) noexcept {
    r.hair = !r.hair;
    r.origin = want + V{0, 0, r.hair ? 0.0005 : 0.0};
    if (!r.live || !holo::SpawnAlive(r.sp)) return true;  // a load took it with the old world: Prop sees that next, and nothing here may touch it
    game::WorldTransform t{};
    t.pos.x = r.origin.x, t.pos.y = r.origin.y, t.pos.z = r.origin.z;
    t.rot.m[0][0] = t.rot.m[1][1] = t.rot.m[2][2] = 1.0f;
    return game::TrySetTransform(r.sp.e, t);
}

void Ground(Rope& r) noexcept {
    if (g_ray_fault) return;
    for (unsigned k = 0; k < kRays; ++k) {
        r.ray = (r.ray + 1) % R::kNodes;
        const V& p = r.sim.p[r.ray];
        const double from[3] = {p.x, p.y, p.z + 1.0}, to[3] = {p.x, p.y, p.z - 3.0};
        double hit[3];
        const int h = ecombat::RawRay(from, to, hit, ecombat::kRayLayerStatic, &g_ray_fault);
        if (h > 0 && std::isfinite(hit[2])) r.sim.ground[r.ray] = hit[2];
        else if (h == 0) r.sim.ground[r.ray] = R::kNoGround;
        else {
            if (!g_ray_logged) Log("[rope] the ground cannot be read (%d): the rope lies at the height of the players' feet", h);
            g_ray_logged = true;
            const double u = static_cast<double>(r.ray) / (R::kNodes - 1);
            r.sim.ground[r.ray] = R::Mix(r.side[0].w.c, r.side[1].w.c, u).z - 1.05;
            if (g_ray_fault) return;
        }
    }
}

// Our own look for an edge between the two (when nobody hangs the pull has none): one standing below a wall, a rope down a cliff.
// Waist to waist. nullptr: none, or none that is known.
const V* SeenEdge(Rope& r, const V& a, const V& b, double now) noexcept {
    if (g_ray_fault || std::fabs(a.z - b.z) < T::kBendDropM) return r.have_seen = false, nullptr;
    if (now < r.look_ms || (r.looked && !r.unseen && R::Len(a - r.seen_a) < 0.3 && R::Len(b - r.seen_b) < 0.3)) return r.have_seen ? &r.seen : nullptr;
    r.look_ms = now + 200.0;
    r.looked = true, r.seen_a = a, r.seen_b = b;
    const V &up = a.z > b.z ? a : b, &low = a.z > b.z ? b : a;
    const auto ground = [](double x, double y, double top, double* z) noexcept {
        const double from[3] = {x, y, top + 1.0}, to[3] = {x, y, top - 2.0};
        double hit[3];
        if (ecombat::RawRay(from, to, hit, ecombat::kRayLayerStatic, &g_ray_fault) <= 0 || !std::isfinite(hit[2])) return false;
        *z = hit[2];
        return true;
    };
    const double u[3] = {up.x, up.y, up.z}, l[3] = {low.x, low.y, low.z};
    double floor = 0, at[3] = {};
    const bool found = ground(up.x, up.y, up.z - 1.0, &floor) && T::FindEdge(u, l, floor, [&](double x, double y, double* z) noexcept { return ground(x, y, floor, z); }, at);
    if (found) r.seen = V{at[0], at[1], at[2]}, r.have_seen = true, r.unseen = 0;
    else if (!r.have_seen || ++r.unseen >= 3) r.have_seen = false, r.unseen = 0;  // one look that finds nothing is not a change
    return r.have_seen ? &r.seen : nullptr;
}

// What the pull says of the rope between a and b.
Link Pull(unsigned a, unsigned b) noexcept {
    using P = R::See::Pull;
    Link k;
    const unsigned me = fun::Me();
    if (a == me || b == me) {
        const tether::RopeState s = tether::Rope(a == me ? 1 : 0);
        using Is = tether::RopeState::Is;
        k.pull = s.is == Is::silent ? P::silent : s.is == Is::parted ? P::parted : s.is == Is::tied && s.p == (a == me ? b : a) ? P::tied : P::rests;
        if (k.pull == P::tied) k.len = s.len, k.e = s.e, k.bent = s.bent, k.bend = V{s.bend[0], s.bend[1], s.bend[2]};
        return k;
    }
    fun::Peer q[2];
    bool stands = false;
    for (int i = 0; i < 2; ++i) {
        if (!fun::GetPeer(i ? b : a, &q[i]) || !q[i].fresh) continue;
        const fun::StfSide& s = i ? q[i].f.prev : q[i].f.next;
        const T::Link l = s.link <= T::kLinkMax ? static_cast<T::Link>(s.link) : T::Link::off;
        const P says = T::Tied(l) ? P::tied : l == T::Link::parted ? P::parted : l == T::Link::off ? P::silent : P::rests;
        if (says == P::silent) continue;
        // one of the two may be a moment behind: tied counts most, then parted
        if (k.pull == P::silent || says == P::tied || (says == P::parted && k.pull == P::rests)) k.pull = says;
        if (says != P::tied) continue;
        k.len = std::max(k.len, static_cast<double>(T::CmIn(s.len_cm))), k.e = std::max(k.e, T::FracIn(s.e));
        // The edge is told from his hips as they are now, and we have his place as it was: the one who stands tells it right.
        const bool on_feet = (q[i].f.state & fun::kStfGrounded) != 0;
        if (q[i].f.wrap_side != (i ? 1 : 2) || !q[i].placed || (k.bent && !(on_feet && !stands))) continue;
        k.bent = true, stands = on_feet;
        k.bend = V{q[i].pos[0] + q[i].f.wrap[0] * 0.01, q[i].pos[1] + q[i].f.wrap[1] * 0.01, q[i].pos[2] + T::kHipM + q[i].f.wrap[2] * 0.01};
    }
    if (k.pull == P::tied && !(k.len > 0.2)) k.pull = P::rests;
    return k;
}

struct Who {
    game::Entity* e = nullptr;
    game::Entity* sam = nullptr;  // own: our Sam (`e`: he, or the self view's body in his place)
    bool here = false, riding = false, own = false;
};
Who Player(unsigned p, const fun::TickIn& in, bool test) noexcept {
    Who w;
    const std::uint16_t gone = fun::kStfAway | fun::kStfCutscene;
    const unsigned me = in.net ? fun::Me() : 0u;
    if (p == me) {
        w.own = true;
        game::Entity* const body = realbody::SelfShown() ? realbody::SlotEntity(realbody::GearSlot::self) : nullptr;
        w.e = body ? body : in.sam, w.sam = in.sam;
        const std::uint16_t s = fun::OwnState();
        w.here = in.sam_ok && in.sam && !(s & gone) && !game::LoadOrSetup(nullptr, nullptr);
        w.riding = (s & fun::kStfVehicle) != 0;
        return w;
    }
    fun::Peer q;
    if (in.net && !test) {
        if (!fun::GetPeer(p, &q)) return w;
        w.e = q.entity;
        w.here = q.body && q.entity && q.age_ms <= fun::kPresentMs && !(q.f.state & gone);
        w.riding = (q.f.state & fun::kStfVehicle) != 0;
        return w;
    }
    w.e = in.partner;
    w.here = in.partner != nullptr;
    return w;
}

Joints4 JointsOf(game::Entity* e) noexcept {
    Joints4 j;
    j.e = e;
    const unsigned want[4] = {kHips, kSpine, kLegR, kLegL};
    for (int i = 0; i < 4; ++i) j.j[i] = realbody::BodyJoint(e, want[i], &j.n);
    return j;
}
// This frame's waist of one side.
void ReadSide(Rope& r, int k, const Who& who, double pace) noexcept {
    Side& s = r.side[k];
    if (s.body.e != who.e || !s.body.n) {
        s = Side{};
        s.body = JointsOf(who.e);
        r.angle_ok = false;
    }
    s.world_before = s.world, s.before_ok = s.world_ok;
    s.world_ok = game::TryGetTransform(who.e, &s.world);
    const double up = g_look.up + r.rise[k];
    s.have = ReadWaist(s.body, up, &s.w);
    s.end.own = who.own;
    if (!s.have || !who.own) return;
    V c = s.w.c;
    if (who.sam == who.e) {
        s.end.sam = s.body;
    } else {
        if (s.end.sam.e != who.sam || !s.end.sam.n) s.end.sam = JointsOf(who.sam);
        R::Waist w;
        if (!ReadWaist(s.end.sam, up, &w)) {
            s.end.own = false;
            return;
        }
        c = w.c;
    }
    s.end.step = s.last_ok && R::Len(c - s.last) < 1.0 ? (c - s.last) * pace : V{};
    s.end.sam_c = c;
    s.last = c, s.last_ok = true;
}
// How well the last drawn frame's knot sat on the waist it is tied to.
void MeasureGap(const Rope& r, int k) noexcept {
    const Side& s = r.side[k];
    if (!r.visible || !s.have || !r.angle_ok || !holo::SpawnAlive(r.sp)) return;
    double j[3];
    if (!realbody::JointWorldN(r.sp.e, k ? R::SpanLastJoint(r.span) : R::SpanFirstJoint(), R::kJoints, j)) return;
    V want = R::TiePoint(s.w, g_look, r.angle[k]);
    if (!s.end.own && s.before_ok && s.world_ok) {
        // a partner's body already stands where the next frame has it: back to where it was drawn
        const V d = want - V{s.world.pos.x, s.world.pos.y, s.world.pos.z};
        double l[3];
        for (int a = 0; a < 3; ++a) l[a] = d.x * s.world.rot.m[a][0] + d.y * s.world.rot.m[a][1] + d.z * s.world.rot.m[a][2];
        const auto& m = s.world_before.rot.m;
        want = V{s.world_before.pos.x + l[0] * m[0][0] + l[1] * m[1][0] + l[2] * m[2][0], s.world_before.pos.y + l[0] * m[0][1] + l[1] * m[1][1] + l[2] * m[2][1],
                 s.world_before.pos.z + l[0] * m[0][2] + l[1] * m[1][2] + l[2] * m[2][2]};
    }
    const double gap = R::Len(V{j[0], j[1], j[2]} - want);
    if (gap > 3.0) return;  // a teleport's own frame
    g_m.gap[k] = std::max(g_m.gap[k], gap);
    g_m.wide += gap > 0.03;
    g_m.gap_sum[k] += gap;
    ++g_m.gaps[k];
}

void Why(Rope& r, const char* why) noexcept {
    const bool same = (!why && !r.why && r.drawn) || (why && r.why && std::strcmp(why, r.why) == 0);
    if (!same) {
        if (why) Log("[rope] p%u-p%u: not drawn: %s", r.a, r.b, why);
        else Log("[rope] p%u-p%u: drawn, %.1f m long, %.1f m between them", r.a, r.b, r.len, R::Len(r.side[1].w.c - r.side[0].w.c));
    }
    r.why = why;
    r.drawn = !why;
}

// One rope, one frame. False: not drawn now.
bool Step(Rope& r, const fun::TickIn& in, bool test, double rule_len, overlay::tags::RopeFrame* line) noexcept {
    const Who w[2] = {Player(r.a, in, test), Player(r.b, in, test)};
    const Link link = test ? Link{} : Pull(r.a, r.b);
    const bool tied = link.pull == R::See::Pull::silent || link.pull == R::See::Pull::tied;
    const double len = link.pull == R::See::Pull::tied ? link.len : rule_len;
    const double dt = r.last_ms > 0 ? (in.now_ms - r.last_ms) / 1000.0 : 0.0;
    r.last_ms = in.now_ms;
    // his next step is as long as this frame, not as long as the last one
    const double pace = r.last_dt > 1e-4 ? std::min(2.0, std::max(0.5, dt / r.last_dt)) : 1.0;
    r.last_dt = dt;
    r.len = len;
    R::See see;
    see.rule = true, see.world = in.sam_ok && !game::LoadOrSetup(nullptr, nullptr) && !(fun::OwnState() & (fun::kStfAway | fun::kStfCutscene));
    see.other = w[0].here && w[1].here;
    see.riding = w[0].riding || w[1].riding;
    see.len = len;
    see.pull = link.pull, see.rest_max = T::kLinkMaxM;
    if (see.world && see.other) {
        for (int k = 0; k < 2; ++k) ReadSide(r, k, w[k], pace);
        see.other = r.side[0].have && r.side[1].have;
        if (see.other) {
            see.gap = R::Len(r.side[1].w.c - r.side[0].w.c);
            const V me{in.pos[0], in.pos[1], in.pos[2]};
            if (!w[0].own && !w[1].own && std::min(R::Len(r.side[0].w.c - me), R::Len(r.side[1].w.c - me)) > kOthersM) see.gap = 1e9;
        }
    }
    const char* const why = R::Hidden(see, r.drawn);
    if (why) {
        Why(r, why);
        Hide(r);
        r.sim.live = false;
        r.edge = R::Edge{};
        r.shown = 0;
        r.angle_ok = false;
        for (Side& s : r.side) s.last_ok = false;
        return false;
    }
    for (int k = 0; k < 2; ++k) MeasureGap(r, k);
    for (int k = 0; k < 2; ++k) {
        const double want = R::AimAngle(r.side[k].w, g_look, r.edge.on ? r.edge.at : r.side[1 - k].w.c, r.angle[k]);
        r.angle[k] = r.angle_ok ? R::TurnTo(r.angle[k], want, dt) : want;
    }
    r.angle_ok = true;
    const V a = R::TiePoint(r.side[0].w, g_look, r.angle[0]), b = R::TiePoint(r.side[1].w, g_look, r.angle[1]);
    R::Body body[2];
    for (int k = 0; k < 2; ++k) body[k].on = true, body[k].c = r.side[k].w.c, body[k].top = r.side[k].w.c.z - 0.05, body[k].r = 0.15;
    // Where it lies over an edge: as the pull has it, else as we see it.
    const V &ca = r.side[0].w.c, &cb = r.side[1].w.c;
    V bend = link.bend;
    bool bent = link.bent;
    if (!bent)
        if (const V* const e = SeenEdge(r, ca, cb, in.now_ms)) bend = *e, bent = true;
    if (bent) bend = R::DrawnEdge(bend, ca.z > cb.z ? ca : cb);
    R::StepEdge(r.edge, bent ? &bend : nullptr, r.sim, a, b, r.shown, dt);
    // The pull measures from hip to hip, the rope is seen from knot to knot: it must be straight just when the pull begins.
    const double path = R::Path(r.edge, a, b);
    double want = std::max(0.3, len - (R::Path(r.edge, ca, cb) - path));
    if (link.e > 0) want = std::min(want, path);
    R::StepLen(r.shown, want, path, tied, dt);
    const unsigned resets = r.sim.resets;
    R::Step(r.sim, a, b, r.shown, dt, body[0], body[1], r.edge);
    if (r.sim.resets != resets) {
        // a new start: the whole ground at once, then settled on it
        for (unsigned k = 0; k < R::kNodes; k += kRays) Ground(r);
        for (int k = 0; k < 60; ++k) R::Step(r.sim, a, b, r.shown, 1.0 / 60.0, body[0], body[1], r.edge);
    }
    Ground(r);
    r.span = R::SpanBones(std::max(r.shown, path), g_look, r.span);
    Pub u;
    std::copy(std::begin(r.sim.p), std::end(r.sim.p), std::begin(u.shape.p));
    u.shape.len = std::max(r.shown, path), u.shape.span = r.span, u.shape.edge = r.edge.on ? r.edge.node : -1.0;
    u.shape.a = r.side[0].w, u.shape.b = r.side[1].w, u.shape.angle_a = r.angle[0], u.shape.angle_b = r.angle[1];
    u.shape.look = g_look;
    for (int k = 0; k < 2; ++k) u.rise[k] = r.rise[k], u.end[k] = r.side[k].end, u.sam_is_end[k] = u.end[k].sam.e == r.side[k].body.e;
    u.tsc = __rdtsc(), u.ahead = g_ahead;
    g_mail[Index(r)].Write(u);
    const V mid = R::Mix(r.side[0].w.c, r.side[1].w.c, 0.5);
    if (!PlaceProp(r, mid)) PropFailed(r, "removed", "it could not be placed");
    Why(r, nullptr);
    if (Prop(r, in.now_ms)) {
        if (!r.visible) partner::SetVisible(r.sp.e, true), r.visible = true;
        return true;
    }
    if (ModelUsable() || !line || line->count >= overlay::tags::kMaxRopeLines) return true;  // the model is on its way
    double(&out)[overlay::tags::kRopeLinePoints][3] = line->p[line->count++];
    for (unsigned i = 0; i < overlay::tags::kRopeLinePoints; ++i) {
        const double x = static_cast<double>(i) * (R::kNodes - 1) / (overlay::tags::kRopeLinePoints - 1);
        const int n = std::min(R::kNodes - 2, static_cast<int>(x));
        const V q = R::Mix(r.sim.p[n], r.sim.p[n + 1], x - n);
        out[i][0] = q.x, out[i][1] = q.y, out[i][2] = q.z;
    }
    return true;
}

void Report(double now) noexcept {
    if (now < g_m.next_ms) return;
    if (g_m.next_ms > 0 && g_m.ticks) {
        const std::uint32_t n = g_fills.exchange(0), us = g_fill_us_x10.exchange(0), lost = g_fill_lost.exchange(0);
        for (const Rope& r : g_rope) {
            if (!r.used || !r.drawn) continue;
            char c[200] = "a plain line";
            if (r.visible) realbody::RopeCounters(Index(r), c, sizeof(c));
            Log("[rope] 10s: p%u-p%u: end gap max %.3f m (p%u %.3f, mean %.3f; p%u %.3f, mean %.3f; over 3 cm %u of %u), %.0f us per tick (max %.0f), pose %.0f us x %u (waist lost %u); %.2f m of %.2f m, %u bones, %s", r.a, r.b,
                std::max(g_m.gap[0], g_m.gap[1]), r.a, g_m.gap[0], g_m.gaps[0] ? g_m.gap_sum[0] / g_m.gaps[0] : 0.0, r.b, g_m.gap[1], g_m.gaps[1] ? g_m.gap_sum[1] / g_m.gaps[1] : 0.0, g_m.wide,
                g_m.gaps[0] + g_m.gaps[1], g_m.us / g_m.ticks, g_m.us_max, n ? us / 10.0 / n : 0.0, n, lost, R::Length(r.sim), r.len, r.span, c);
        }
    }
    g_m = Meter{};
    g_m.next_ms = now + 10000.0;
}

Rope* Slot(unsigned a, unsigned b) noexcept {
    for (Rope& r : g_rope)
        if (r.used && r.a == a && r.b == b) return &r;
    for (Rope& r : g_rope)
        if (!r.used) {
            r = Rope{};
            r.used = true, r.a = a, r.b = b;
            return &r;
        }
    return nullptr;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_dev = cfg.dev_tools;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_qpc_us = 1e6 / static_cast<double>(f.QuadPart);
}

void Tick(const fun::TickIn& in) noexcept {
    const bool rule = fun::R().On(fun::kBitTether);
    if (g_stopped || (!rule && g_test_len <= 0 && !g_any)) return;
    const double t0 = NowUs();
    static overlay::tags::RopeFrame line;  // 4 KB: not on the stack of every frame
    line.show = false, line.count = 0;
    bool wanted[kMaxRopes] = {}, drawn = false;
    // `before`, `after`: a wears a rope to the one before him too, b one to the one after him
    const auto one = [&](unsigned a, unsigned b, bool test, double len, bool before = false, bool after = false) {
        Rope* const r = Slot(a, b);
        if (!r) return;
        r->rise[0] = before ? R::kPairRise : 0.0, r->rise[1] = after ? -R::kPairRise : 0.0;
        wanted[Index(*r)] = true;
        if (Step(*r, in, test, len, &line)) {
            r->wanted_ms = in.now_ms;
            drawn = true;
        } else if (in.now_ms - r->wanted_ms > kKeepHiddenMs && (r->live || r->loading)) {
            Drop(*r, "hidden for a while");
        }
    };
    if (g_test_len > 0) {
        one(0, 1, true, g_test_len);
    } else if (rule) {
        const double len = fun::R().rope_m;
        if (!in.net) {
            one(0, 1, true, len);  // a hidden run's own rule in a solo game
        } else {
            const roster::View v = roster::Get();
            for (unsigned i = 0; i + 1 < roster::kMaxPlayers && v.order[i + 1] != roster::kNobody; ++i)
                one(v.order[i], v.order[i + 1], false, len, i > 0, i + 2 < roster::kMaxPlayers && v.order[i + 2] != roster::kNobody);
        }
    }
    g_any = false;
    for (Rope& r : g_rope) {
        if (r.used && !wanted[Index(r)]) Drop(r, rule || g_test_len > 0 ? "the line of players changed" : "the rope is off");
        g_any = g_any || r.used;
    }
    if (drawn && in.sam_ok) realbody::DriveRopes();
    if (line.count) {
        line.view = nametags::CameraViewObject(in.sam);
        line.show = line.view != 0;
        if (!g_line_logged) Log("[rope] drawn as a plain line (%s)", g_line_test ? "the debug action" : g_model_off);
        g_line_logged = true;
    }
    if (line.show || g_line_up) overlay::tags::PublishRope(line);
    g_line_up = line.show;
    if (!drawn) return;
    const double us = NowUs() - t0;
    g_m.us += us, g_m.us_max = std::max(g_m.us_max, us);
    ++g_m.ticks;
    Report(in.now_ms);
}

void EmergencyStop() noexcept {
    // no game call any more: the detour's targets are cleared by realbody's own stop
    g_stopped = true;
    if (g_line_up) overlay::tags::PublishRope(overlay::tags::RopeFrame{});
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op != 0 && !DevAllowed()) return std::snprintf(msg, cap, "rope %d: hidden runs or dev tools only", op), false;
    switch (op) {
        case 0: {
            unsigned used = 0, shown = 0;
            for (const Rope& r : g_rope) {
                if (!r.used) continue;
                ++used, shown += r.visible;
                char c[200];
                realbody::RopeCounters(Index(r), c, sizeof(c));
                Log("[rope] status: p%u-p%u: %s%s; %.2f m of %.2f m, %u bones, reset %u time(s); end gap max %.3f m; %s", r.a, r.b,
                    r.visible ? "the model" : r.drawn ? "drawn" : "not drawn: ", r.visible || r.drawn ? "" : r.why ? r.why : "?", R::Length(r.sim), r.len, r.span,
                    r.sim.resets, std::max(g_m.gap[0], g_m.gap[1]), c);
                if (!r.drawn) continue;
                Log("[rope] status: p%u-p%u: %.2f m from knot to knot for %.2f m of way%s", r.a, r.b, r.shown, R::Path(r.edge, r.sim.p[0], r.sim.p[R::kNodes - 1]), r.edge.on ? ", over an edge" : "");
                // how high it lies over the ground, node by node, in cm: as used now / as a new ray has it (-: nothing under it)
                char h[600];
                std::size_t at = 0;
                for (int i = 0; i < R::kNodes && at < sizeof(h) - 24; ++i) {
                    const V& q = r.sim.p[i];
                    const double from[3] = {q.x, q.y, q.z + 1.0}, to[3] = {q.x, q.y, q.z - 3.0};
                    double hit[3];
                    const bool used_ok = r.sim.ground[i] > R::kNoGround, ray_ok = !g_ray_fault && ecombat::RawRay(from, to, hit, ecombat::kRayLayerStatic, &g_ray_fault) > 0;
                    at += static_cast<std::size_t>(used_ok ? std::snprintf(h + at, sizeof(h) - at, " %.0f", (q.z - r.sim.ground[i]) * 100) : std::snprintf(h + at, sizeof(h) - at, " -"));
                    at += static_cast<std::size_t>(ray_ok ? std::snprintf(h + at, sizeof(h) - at, "/%.0f", (q.z - hit[2]) * 100) : std::snprintf(h + at, sizeof(h) - at, "/-"));
                }
                Log("[rope] status: p%u-p%u: over the ground (cm, used/now):%s", r.a, r.b, h);
            }
            std::snprintf(msg, cap, "rope: %u rope(s), %u shown as the model%s%s", used, shown, g_model_off[0] ? "; model off: " : "", g_model_off);
            return true;
        }
        case 1:
            if (v[1] != 0 && !(v[1] >= 1 && v[1] <= 40)) return std::snprintf(msg, cap, "rope 1 <m>: 1 to 40, or 0 (off)"), false;
            g_test_len = v[1];
            std::snprintf(msg, cap, v[1] > 0 ? "rope: a test rope of %.1f m to the partner's body" : "rope: the test rope is off", v[1]);
            break;
        case 2: {
            double* const f[] = {&g_look.side, &g_look.front, &g_look.up, &g_look.out, &g_look.thick, &g_look.tail};
            const double low[] = {0.05, 0.05, -0.3, -0.1, 0.3, 0}, high[] = {0.5, 0.5, 0.5, 0.3, 3, 0.4};
            const int n = static_cast<int>(v[1]);
            if (n < 0 || n > 5 || !(v[2] >= low[n] && v[2] <= high[n])) return std::snprintf(msg, cap, "rope 2 <0..5> <value>: out of range"), false;
            *f[n] = v[2];
            std::snprintf(msg, cap, "rope: look %d = %.3f", n, v[2]);
            break;
        }
        case 3:
            g_line_test = v[1] != 0;
            std::snprintf(msg, cap, "rope: %s", g_line_test ? "the plain line" : "the model again");
            break;
        case 4:
            g_ahead = v[1] != 0;
            std::snprintf(msg, cap, "rope: the ends moved on: %s", g_ahead ? "on" : "off");
            break;
        case 5:
            if (!(v[1] >= 0 && v[1] <= 0xFFFFFF)) return std::snprintf(msg, cap, "rope 5 <colour>: 0 to 16777215 (red x 65536 + green x 256 + blue)"), false;
            g_colour = static_cast<std::uint32_t>(v[1]);
            std::snprintf(msg, cap, "rope: colour %06X", g_colour);
            break;
        default: return std::snprintf(msg, cap, "rope %d: no such operation (0 status, 1..5)", op), false;
    }
    Log("[rope] %s", msg);
    return true;
}

}  // namespace st::ropeview
