// The further players' gear (extra_gear.hpp).
#include "extra_gear.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "config.hpp"
#include "extra_bodies.hpp"
#include "extra_gear_rules.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_gear.hpp"
#include "partner_holo.hpp"
#include "partner_source.hpp"
#include "perf_cost.hpp"
#include "players_rules.hpp"
#include "real_body.hpp"
#include "vehicle_sync.hpp"

namespace st::extragear {
namespace {

constexpr unsigned kItems = wire::kMaxGearItems;
constexpr unsigned kMaxLoading = 4;       // props loading at once, of everybody's
constexpr double kStatusMs = 10000;

struct Prop {
    int key = -1;  // gear::StillDraw::key (-1: none)
    holo::Spawn sp;
    bool loading = false, live = false, shown = false;
    std::uintptr_t vt = 0;
    game::Guid guid;
    unsigned fails = 0;    // in a row; not before retry_ms again
    double retry_ms = 0;
    double live_ms = 0, coll_ms = 0;
    unsigned coll_again = 0;
    bool mesh_checked = false;
    unsigned reshows = 0;  // as partner_gear.cpp SetShown: found hidden by its own components
    double reshow_ms = 0;
    bool game_owned = false;
    std::uint32_t look = 0;  // the look it got (Player::Look::hash; 0: none), looked at again at look_ms
    double look_ms = 0;
    bool Any() const { return loading || live || sp.sp || sp.direct; }
};

struct Player {
    // what she sent
    std::uint32_t gen = 0;
    bool have = false;
    wire::GearFrame want;
    double frame_ms = 0;
    wire::GearRes res[wire::kMaxGearRes];
    bool refused[gear::kStillKeys] = {};
    wire::GearPose pose;    // her backpack's joints (n 0: none yet)
    bool pose_new = false;
    struct Look {
        std::uint32_t hash = 0;  // 0: none yet
        wire::GearLook l;
    } look[kItems];         // by the frame's item
    // what is drawn
    game::Entity* body = nullptr;
    xgear::Tier tier = xgear::Tier::none;
    xgear::Plan plan;
    Prop props[kItems];     // by the frame's item
    bool dirty = false;     // the plan is made again
    double plan_ms = 0;
    bool published = false, changed = false;
    double placed_ms = 0;
    int target = -1;        // her backpack's pose target (0 or 1 of the detour's two; -1: none)
    std::uintptr_t target_e = 0;
    // the log
    unsigned frames = 0, made = 0, failed = 0, removed = 0, faults = 0;
    unsigned pose_refused = 0;
    unsigned looks = 0, looks_partly = 0, looks_again = 0;
    double status_ms = 0;
};

bool g_on = false;
bool g_stopped = false;
Player g_p[players::kMaxPlayers];
xgear::Tiers g_tiers;
xgear::Budget g_budget;
bool g_loads = false;  // this tick started, took or removed a prop: its time says nothing about the others

realbody::GearSlot SlotOf(unsigned p) { return realbody::GearSlotOf(p); }

void Unpublish(unsigned p) {
    if (!g_p[p].published) return;
    realbody::PublishGear(SlotOf(p), nullptr, 0);  // waits until the detour uses none of them
    g_p[p].published = false;
}

void ClearPose(Player& x) {
    if (x.target < 0) return;
    realbody::ClearGearPose(realbody::kExtraPoseTarget + static_cast<unsigned>(x.target));  // waits until the detour is out of it
    x.target = -1;
    x.target_e = 0;
}

// (Unpublish first)
void RemoveProp(Player& x, unsigned i, const char* why) {
    Prop& r = x.props[i];
    if (r.Any()) {
        if (x.target_e && x.target_e == reinterpret_cast<std::uintptr_t>(r.sp.e)) ClearPose(x);
        char step[160] = {};
        holo::SpawnTeardown(r.sp, why, step, sizeof(step));
        ++x.removed;
        g_loads = true;
    }
    r = Prop{};
}

void RemoveAll(unsigned p, const char* why) {
    Player& x = g_p[p];
    Unpublish(p);
    unsigned n = 0;
    for (unsigned i = 0; i < kItems; ++i) {
        n += x.props[i].Any();
        RemoveProp(x, i, why);
    }
    if (n) Log("[xgear] player %u: %u prop(s) removed (%s)", p, n, why);
    x.plan = xgear::Plan{};
    x.dirty = x.changed = false;
}

void BodyGoing(unsigned p, game::Entity*) {
    if (p >= players::kMaxPlayers) return;
    RemoveAll(p, "her body goes");
    g_p[p].body = nullptr;
}

// A failed start, load or prop: again later, never at once.
void Failed(Player& x, unsigned p, unsigned i, int key, unsigned fails_before, const char* label, const char* what, const char* why, double now) {
    Prop& r = x.props[i];
    r.key = key;
    r.fails = fails_before + 1;
    r.retry_ms = now + wire::GearRetryDelayMs(r.fails);
    if (++x.failed <= 30) Log("[xgear] player %u: '%s' %s (try %u, again in %.0f s): %s", p, label, what, r.fails, (r.retry_ms - now) / 1000, why);
}

void Refuse(unsigned p, unsigned i, int key, const char* label, const char* why) {
    Player& x = g_p[p];
    Unpublish(p);
    RemoveProp(x, i, "refused");
    x.refused[key] = true;
    x.dirty = x.changed = true;
    ++x.failed;
    Log("[xgear] player %u: '%s' refused for this session: %s", p, label, why);
}

// ---------------------------------------------------------------- what she sends
void TakeRes(unsigned p, const wire::GearRes& r) {
    Player& x = g_p[p];
    if (r.id >= wire::kMaxGearRes) return;
    wire::GearRes& have = x.res[r.id];
    if (have.path[0] && std::memcmp(have.guid, r.guid, sizeof(r.guid)) == 0 && std::strcmp(have.path, r.path) == 0) return;
    const char* no = nullptr;
    const bool ok = gear::ResAllowed(r.path, r.guid, &no);
    if (!ok && !have.path[0]) return;  // never loaded; sent again and again, so not worth a line each (the first partner's rule logs its own)
    const int key = gear::StillEntityKey(r.id);
    if (have.path[0]) {  // an honest game never changes an id: nothing may keep showing the old thing
        Unpublish(p);
        for (unsigned i = 0; i < kItems; ++i)
            if (x.props[i].key == key) RemoveProp(x, i, "its resource changed");
        x.changed = true;
    }
    have = ok ? r : wire::GearRes{};
    if (key >= 0) x.refused[key] = false;
    x.dirty = true;
}

void Take(unsigned p, double now) {
    Player& x = g_p[p];
    std::uint8_t buf[1200];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    while (link::PopExtraRaw(p, buf, sizeof(buf), n, gen)) {
        if (gen != x.gen) {  // another session of hers, or another player: her table and her gear start over
            RemoveAll(p, "a new source");
            x.gen = gen;
            x.have = false;
            for (wire::GearRes& r : x.res) r = wire::GearRes{};
            std::memset(x.refused, 0, sizeof(x.refused));
            x.pose.n = 0;
            x.pose_new = false;
            for (Player::Look& l : x.look) l.hash = 0;
            x.pose_refused = x.looks = x.looks_partly = x.looks_again = 0;
            x.frames = x.made = x.failed = x.removed = x.faults = 0;
        }
        static wire::GearFrame f;  // (large)
        static wire::GearPose k;
        static wire::GearLook l;
        wire::GearRes r;
        if (wire::DecodeGear(buf, n, f)) {
            if (!(f.flags & wire::kGearValid) || players::TakeSeq(x.have, x.want.seq, f.seq, now - x.frame_ms) == players::SeqTake::drop) continue;
            if (!x.have || wire::GearLayoutHash(f) != wire::GearLayoutHash(x.want)) {
                x.dirty = x.changed = true;
            } else {
                float dm = 0, dd = 0;
                if (!wire::GearPoseDelta(x.want, f, &dm, &dd) || dm > 0.0005f || dd > 0.05f) x.changed = true;
            }
            x.want = f;
            x.have = true;
            x.frame_ms = now;
            ++x.frames;
        } else if (wire::DecodeGearRes(buf, n, r)) {
            TakeRes(p, r);
        } else if (wire::IsBackpackPose(buf, n) && wire::DecodeGearPose(buf, n, k)) {
            x.pose = k;
            x.pose_new = true;
        } else if (wire::DecodeGearLook(buf, n, l) && l.item < kItems) {
            const std::uint32_t h = wire::GearLookHash(l);
            x.look[l.item].l = l;
            x.look[l.item].hash = h ? h : 1;
        }
    }
}

// ---------------------------------------------------------------- the props
// The plan again: a new layout, distance or resource, a refusal. The props that show what is still wanted go to the item that wants it.
void Replan(unsigned p, double now) {
    Player& x = g_p[p];
    x.dirty = false;
    x.plan_ms = now;
    bool can[kItems] = {};
    int key[kItems], want[kItems], had[kItems], map[kItems];
    for (unsigned i = 0; i < kItems; ++i) {
        gear::StillDraw d;
        key[i] = i < x.want.count && gear::StillOf(x.want.items[i], x.res, x.refused, &d) && d.path ? d.key : -1;
        can[i] = key[i] >= 0;
        want[i] = -1;
        had[i] = x.props[i].key;
    }
    const xgear::Plan was = x.plan;
    x.plan = xgear::MakePlan(x.want, x.tier, can);
    static_assert(sizeof(was) == 3 * sizeof(unsigned) + 3 * kItems);  // (no gaps in it)
    if (std::memcmp(&was, &x.plan, sizeof(was)) != 0) x.changed = true;
    for (unsigned k = 0; k < x.plan.n; ++k)
        if (x.plan.draw[k]) want[x.plan.item[k]] = key[x.plan.item[k]];
    if (std::memcmp(want, had, sizeof(want)) != 0) {
        wire::GearAssignProps(had, kItems, want, kItems, map);
        Unpublish(p);
        static Prop next[kItems];
        bool used[kItems] = {};
        for (unsigned i = 0; i < kItems; ++i) {
            next[i] = Prop{};
            if (want[i] < 0) continue;
            next[i].key = want[i];
            if (map[i] < 0) continue;
            next[i] = x.props[map[i]];
            used[map[i]] = true;
        }
        for (unsigned i = 0; i < kItems; ++i)
            if (!used[i]) RemoveProp(x, i, "not drawn any more");
        for (unsigned i = 0; i < kItems; ++i) x.props[i] = next[i];
        x.changed = true;
    }
}

void Show(unsigned p, Prop& r, bool on, double now) {
    std::uint64_t fl = 0;
    const bool is_on = partner::ReadFlags(r.sp.e, &fl) && (fl & 0x2) != 0;
    if (r.shown == on && is_on == on) return;
    if (r.shown == on && on) {  // its own components hid it: undone, unless they do it again and again
        if (r.game_owned) return;
        if (now - r.reshow_ms > 3000) r.reshow_ms = now, r.reshows = 0;
        if (++r.reshows > 5) {
            r.game_owned = true;
            Log("[xgear] player %u: a prop (key %d) is hidden by its own components again and again: left to them", p, r.key);
            return;
        }
    }
    if (partner::SetVisible(r.sp.e, on)) r.shown = on;
}

// One prop's life: started, loaded, checked, kept. `loading` counts everybody's.
void DriveProp(unsigned p, unsigned i, const game::WorldTransform& at, bool may_begin, unsigned& loading, bool& begun, double now) {
    Player& x = g_p[p];
    Prop& r = x.props[i];
    if (r.key < 0) return;
    const int key = r.key;
    gear::StillDraw d;
    if (!r.loading && !r.live) {
        if (!may_begin || begun || loading >= kMaxLoading || now < r.retry_ms) return;
        if (!gear::StillOf(x.want.items[i], x.res, x.refused, &d) || d.key != key || !d.path) {
            x.dirty = true;
            return;
        }
        begun = g_loads = true;
        char why[200] = {};
        if (!gear::StillBegin(d, at, 0x6E800000u + p * 0x100u + i, &r.sp, why, sizeof(why))) {
            const unsigned fails = r.fails;
            RemoveProp(x, i, "not started");
            return Failed(x, p, i, key, fails, d.label, "not started", why, now);
        }
        r.loading = true;
    }
    // (the name for the log; the item still wants this key, or Replan had taken the prop away)
    const char* label = gear::StillOf(x.want.items[i], x.res, x.refused, &d) && d.key == key ? d.label : "prop";
    if (r.loading) {
        ++loading;
        char why[200] = {};
        switch (r.sp.direct ? holo::SpawnState::realized : holo::SpawnPoll(r.sp, why, sizeof(why))) {
            case holo::SpawnState::loading: return;
            case holo::SpawnState::cancelled:
            case holo::SpawnState::failed: {
                const unsigned fails = r.fails;
                RemoveProp(x, i, "load failed");
                return Failed(x, p, i, key, fails, label, "did not load", why, now);
            }
            case holo::SpawnState::realized: break;
        }
        g_loads = true;
        r.loading = false;
        if (!gear::StillAdopt(key, r.sp.e, label, why, sizeof(why))) return Refuse(p, i, key, label, why);
        partner::ReadVtable(r.sp.e, &r.vt);
        partner::ReadGuid(r.sp.e, &r.guid);
        r.live = true;
        r.fails = 0;
        r.live_ms = now;
        r.coll_ms = now + 1000;
        x.changed = true;
        ++x.made;
        return;
    }
    if (!holo::SpawnAlive(r.sp)) {
        const unsigned fails = r.fails;
        Unpublish(p);
        x.changed = true;
        RemoveProp(x, i, "destroyed by the game");
        return Failed(x, p, i, key, fails, label, "was destroyed by the game", "gone", now);
    }
    if (now >= r.coll_ms) {  // its collision stays off, as on the first partner's props
        r.coll_ms = now + 1000;
        const int k = vsync::CopyCollisionKeepOff(r.sp.e, label);
        if (k == 0) ++r.coll_again;
        if (k < 0 || r.coll_again > 3) return Refuse(p, i, key, label, k < 0 ? "its collision could not be kept off" : "its collision kept coming back");
    }
    if (!r.mesh_checked && now - r.live_ms >= 1500) {
        r.mesh_checked = true;
        if (gear::StillUndrawn(key, r.sp.e)) return Refuse(p, i, key, label, "its model has no mesh");
    }
}

// The colours and parts of her items on their props, half a second after each came and when she changes them; looked at again every
// 2 s, as an entity's own components may change something back. One prop a frame, of everybody's: the game's calls for one are not free.
void DriveLooks(unsigned p, bool& done, double now) {
    Player& x = g_p[p];
    const std::uint16_t layout = wire::GearLayoutHash(x.want);
    for (unsigned i = 0; i < x.want.count && !done; ++i) {
        Prop& r = x.props[i];
        const Player::Look& l = x.look[i];
        const wire::GearItem& it = x.want.items[i];
        if (!r.live || now - r.live_ms < 500 || !l.hash || l.l.layout != layout || l.l.kind != it.kind ||
            (it.kind == wire::GearKind::entity && l.l.res != it.res))
            continue;
        const bool check = r.look == l.hash;
        if (check && now < r.look_ms) continue;
        done = true;
        char why[160] = {};
        const gear::StillLook s = gear::StillApplyLook(r.sp.e, l.l, check, why, sizeof(why));
        r.look = l.hash;
        r.look_ms = now + 2000;
        if (s == gear::StillLook::shown || s == gear::StillLook::off) return;
        g_loads = true;
        if (s != gear::StillLook::applied && ++x.looks_partly <= 10)
            Log("[xgear] player %u: the look of item %u is there %s: %s", p, i, s == gear::StillLook::partly ? "partly" : "not at all", why);
        ++(check ? x.looks_again : x.looks);
    }
}

// Her backpack's joints onto its prop, as the first partner's (partner_gear.cpp ApplyPoses): in its resting pose the bag is an
// empty frame, her cargo's height is in these joints. Two targets, for the two players who are drawn with gear.
void DrivePose(unsigned p, double now) {
    Player& x = g_p[p];
    const unsigned i = x.pose.item;
    const Prop* r = x.pose.n && i < x.want.count && x.want.items[i].kind == wire::GearKind::backpack && x.pose.layout == wire::GearLayoutHash(x.want) &&
                            x.props[i].live && now - x.props[i].live_ms >= 500
                        ? &x.props[i] : nullptr;
    // (a layout and its pose come in two frames: the last pose stays until the new one is there, RemoveProp clears it with the prop)
    if (!r) return;
    const auto e = reinterpret_cast<std::uintptr_t>(r->sp.e);
    if (x.target_e == e && !x.pose_new) return;
    if (x.target < 0) {
        bool used[realbody::kExtraPoseTargets] = {};
        for (const Player& o : g_p)
            if (o.target >= 0) used[o.target] = true;
        for (unsigned k = 0; k < realbody::kExtraPoseTargets && x.target < 0; ++k)
            if (!used[k]) x.target = static_cast<int>(k);
        if (x.target < 0) return;  // (both still taken: the player who lost her place gives hers back this tick or the next)
    }
    if (!realbody::SetGearPose(realbody::kExtraPoseTarget + static_cast<unsigned>(x.target), &r->sp, &x.pose)) {
        if (++x.pose_refused == 1)
            Log("[xgear] player %u: her backpack keeps its resting pose: the pose (%u joints, skeleton %08X) is not this model's", p, x.pose.n, x.pose.skeleton);
        x.pose_new = false;  // with her next pose again
        ClearPose(x);
        return;
    }
    if (x.target_e != e) Log("[xgear] player %u: her backpack's pose: %u joints (skeleton %08X)", p, x.pose.n, x.pose.skeleton);
    x.target_e = e;
    x.pose_new = false;
}

void Publish(unsigned p) {
    Player& x = g_p[p];
    x.changed = false;
    static realbody::GearProp list[realbody::kMaxGearProps];
    unsigned live = 0;
    for (unsigned k = 0; k < x.plan.n; ++k) {
        const unsigned i = x.plan.item[k];
        const wire::GearItem& it = x.want.items[i];
        const Prop& r = x.props[i];
        realbody::GearProp& g = list[k];
        g = realbody::GearProp{};
        if (r.live) {
            g.e = reinterpret_cast<std::uintptr_t>(r.sp.e);
            g.e_vt = r.vt;
            g.guid = r.guid;
            ++live;
        }
        g.joint = it.joint;
        g.parent = x.plan.parent[k];
        for (int c = 0; c < 3; ++c) g.p[c] = it.p[c];
        wire::MatrixFromQuat(it.q, g.r);
    }
    if (!live) return Unpublish(p);
    realbody::PublishGear(SlotOf(p), list, x.plan.n);
    x.published = true;
}

void Status(unsigned p, double dist, double now) {
    Player& x = g_p[p];
    if (now < x.status_ms) return;
    x.status_ms = now + kStatusMs;
    unsigned live = 0, shown = 0, loading = 0, failing = 0, unnamed = 0, refused = 0;
    for (const Prop& r : x.props) live += r.live, shown += r.shown, loading += r.loading, failing += r.key >= 0 && !r.Any() && r.fails > 0;
    for (unsigned i = 0; i < x.want.count; ++i) {
        gear::StillDraw d;
        unnamed += gear::StillOf(x.want.items[i], x.res, x.refused, &d) && !d.path;
    }
    for (const bool r : x.refused) refused += r;
    std::uint32_t placed = 0, aba = 0, bad = 0;
    realbody::GearCounters(SlotOf(p), &placed, &aba, &bad);
    Log("[xgear] player %u 10s: %.1f m away, %s; %u items sent, %u drawn: %u live, %u shown, %u loading, %u failing (%u not named yet, %u over the cap, %u "
        "refused); frames %u made %u failed %u removed %u; placements %u (aba %u, bad matrix %u); backpack pose %s, %u writes; looks %u (%u partly, %u again)",
        p, dist, xgear::TierText(x.tier), x.want.count, x.plan.props, live, shown, loading, failing, unnamed, x.plan.left_out, refused, x.frames, x.made,
        x.failed, x.removed, placed, aba, bad, x.target_e ? "on" : "off",
        x.target < 0 ? 0u : realbody::GearPoseApplies(realbody::kExtraPoseTarget + static_cast<unsigned>(x.target)), x.looks, x.looks_partly, x.looks_again);
}

void DrivePlayer(unsigned p, const TickIn& in, double dist, unsigned& loading, bool& begun, bool& looked) {
    Player& x = g_p[p];
    const double now = in.now_ms;
    if (x.tier == xgear::Tier::none && !x.plan.n) return;
    // (once a second as well: whether the game's own cargo models can be made is not known at once)
    if (x.dirty || now - x.plan_ms >= 1000) {
        const unsigned before = x.plan.props;
        Replan(p, now);
        if (before != x.plan.props) Log("[xgear] player %u: %u of %u items drawn (%s, %.0f m away)", p, x.plan.props, x.want.count, xgear::TierText(x.tier), dist);
    }
    game::WorldTransform at{};
    const bool have_at = game::TryGetTransform(x.body, &at);
    at.pos.z -= 20.0;  // out of sight until the first placement
    for (unsigned k = 0; k < x.plan.n; ++k)
        if (x.plan.draw[k]) DriveProp(p, x.plan.item[k], at, have_at && in.local_active && !in.hold, loading, begun, now);
    if (x.published && realbody::GearPublished(SlotOf(p)) == 0) {  // a placement fault switched the detour's list off
        x.published = false;
        if (++x.faults <= 3) x.changed = true;
        Log("[xgear] player %u: the detour's prop list was switched off (a placement fault): %s", p, x.faults <= 3 ? "published again" : "left off");
    }
    if (x.changed && x.faults <= 3) Publish(p);
    if (x.published && realbody::PlaceGearNow(SlotOf(p)) > 0) x.placed_ms = now;
    // shown with her body; one missed placement (a torn read) does not hide them, 300 ms do
    std::uint64_t fl = 0;
    const bool on = in.local_active && x.published && x.placed_ms > 0 && now - x.placed_ms < 300 && partner::ReadFlags(x.body, &fl) && (fl & 0x2) != 0;
    game::Entity* pack = nullptr;
    for (unsigned i = 0; i < x.want.count; ++i) {
        Prop& r = x.props[i];
        if (!r.live) continue;
        Show(p, r, on, now);
        if (x.want.items[i].kind == wire::GearKind::backpack) pack = r.sp.e;
    }
    DrivePose(p, now);
    if (in.local_active) DriveLooks(p, looked, now);
    if (pack && in.local_active) gear::StillPackParts(p, in.local, pack, x.want, now);
    Status(p, dist, now);
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_on = cfg.extra_gear && cfg.partner_gear;
    if (g_on) extras::OnBodyGoing(&BodyGoing);
}

void Tick(const TickIn& in) noexcept {
    if (!g_on || g_stopped || !realbody::HookInstalled()) return;
    const double t0 = perfcost::NowUs();
    g_loads = false;
    xgear::Near near_by[players::kMaxPlayers];
    for (unsigned p = 1; p < players::kMaxPlayers; ++p) {
        Take(p, in.now_ms);
        Player& x = g_p[p];
        game::Entity* body = realbody::ExtraEntity(p);
        if (body != x.body) {  // (BodyGoing says it first; this is for a body that went without a word)
            if (x.body) RemoveAll(p, "her body changed");
            x.body = body;
        }
        game::WorldTransform at{};
        if (!x.have || !body || !game::TryGetTransform(body, &at)) continue;
        near_by[p].body = true;
        near_by[p].dist_m = std::hypot(at.pos.x - in.sam[0], at.pos.y - in.sam[1], at.pos.z - in.sam[2]);
    }
    if (in.local_active) g_tiers.Step(near_by, g_budget.level(), in.now_ms);
    unsigned loading = 0;
    bool begun = false, looked = false;
    for (unsigned p = 1; p < players::kMaxPlayers; ++p) {
        Player& x = g_p[p];
        const xgear::Tier t = x.body ? g_tiers.Of(p) : xgear::Tier::none;
        if (t != x.tier) {
            Log("[xgear] player %u: %s drawn (%.0f m away, budget level %d)", p, xgear::TierText(t), near_by[p].dist_m, g_budget.level());
            x.tier = t;
            x.dirty = true;
        }
        if (x.body && x.have) DrivePlayer(p, in, near_by[p].dist_m, loading, begun, looked);
    }
    if (!g_loads && g_tiers.Drawn()) g_budget.Add(perfcost::NowUs() - t0);
    if (g_budget.Step(in.now_ms))
        Log("[xgear] budget level %d of %d now (%.0f us a frame in the last 2 s; over %.0f is too much)", g_budget.level(), xgear::kTopLevel, g_budget.mean_us(),
            xgear::Budget::kOverUs);
    static double next_cost_ms = 0;
    if (g_tiers.Drawn() && in.now_ms >= next_cost_ms) {
        next_cost_ms = in.now_ms + kStatusMs;
        Log("[xgear] 10s: %u player(s) with gear, %.0f us a frame (longest %.0f), budget level %d", g_tiers.Drawn(), g_budget.mean_us(), g_budget.TakeMaxUs(),
            g_budget.level());
    }
}

void EmergencyStop() noexcept {
    g_stopped = true;
    for (unsigned p = 1; p < players::kMaxPlayers; ++p) realbody::PublishGear(SlotOf(p), nullptr, 0);
}

}  // namespace st::extragear
