// Round 47 (M13 G106 / G107): the one-sided catcher puppet (bt_catpuppet.hpp). The pure part is bt_catlink_rules.hpp (PickPuppets,
// FaceRows, TypeOf). No ds.exe site of its own: the body loads through the spawner (realbody::BeginByPath, holo::SpawnPoll /
// SpawnAlive / SpawnTeardown), is checked and made a loose prop (gear::AdoptLooseProp: no Humanoid / player / AI / controller /
// capsule / physics component; hidden, awake, collision off), kept collision-off (vsync::CopyCollisionKeepOff each second), placed
// (game::TrySetTransform) and shown (partner::SetVisible): every one byte-checked in its own module. SpawnAlive is checked before
// every SetVisible / SetTransform (review M12: a world load can free it under us).
#include "bt_catpuppet.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "config.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "log.hpp"
#include "partner_gear.hpp"
#include "partner_holo.hpp"
#include "partner_source.hpp"
#include "real_body.hpp"
#include "vehicle_sync.hpp"

namespace st::bt::catpuppet {
namespace {

namespace L = st::btrules::catlink;
using u32 = std::uint32_t;

bool g_on = false;
std::uint32_t g_mask = 0;
std::atomic<bool> g_dead{false};

struct Body {
    bool used = false, loading = false, live = false, visible = false;
    u32 host_key = 0;
    std::uint8_t class1 = 0;
    holo::Spawn sp;
    double seen_ms = 0, coll_next_ms = 0;
    unsigned coll_again = 0, places = 0;
    bool shown_logged = false;
};
Body g_b[L::kPuppetMax];
Body g_orphan[L::kPuppetMax];
struct Cand {
    u32 key = 0;
    double since = 0, seen = 0;
};
Cand g_cand[8];
int g_area = -1;
unsigned g_area_loads = 0, g_fails[9] = {}, g_loads = 0, g_load_fails = 0, g_shown = 0, g_removed = 0, g_placed = 0, g_orphans = 0;
bool g_type_off[9] = {};
bool g_session_off = false;
char g_off_why[96] = "";

const char* TypeName(std::uint8_t class1) {
    const L::TypeInfo* t = L::TypeOf(class1);
    return t ? t->name : "?";
}
const char* BodyName(std::uint8_t class1) {
    const L::TypeInfo* t = L::TypeOf(class1);
    if (!t || !t->body_path) return "?";
    const char* s = std::strrchr(t->body_path, '/');
    return s ? s + 1 : t->body_path;
}

void Remove(Body& b, const char* why) {
    if (!b.used) return;
    char step[96] = {};
    if (b.live && b.sp.e && b.visible && holo::SpawnAlive(b.sp)) partner::SetVisible(b.sp.e, false);
    if (b.sp.e || b.sp.sp) holo::SpawnTeardown(b.sp, why, step, sizeof(step));
    ++g_removed;
    Log("[bt] catpuppet: guest: puppet %s for the host's %05X removed: %s (placed %u time(s))", TypeName(b.class1), b.host_key, why, b.places);
    b = Body{};
}
void SessionOff(const char* why) {
    g_session_off = true;
    std::snprintf(g_off_why, sizeof(g_off_why), "%s", why);
    Log("[bt] catpuppet: guest: puppets off for this game run: %s", why);
    for (Body& b : g_b) Remove(b, "puppets off");
}

void Poll(double now) {
    for (Body& b : g_b) {
        if (!b.used) continue;
        if (b.loading) {
            char why[200] = {};
            switch (holo::SpawnPoll(b.sp, why, sizeof(why))) {
                case holo::SpawnState::loading: break;
                case holo::SpawnState::cancelled:
                case holo::SpawnState::failed: {
                    ++g_load_fails;
                    if (b.class1 < 9 && ++g_fails[b.class1] >= L::kPuppetFailsPerType) g_type_off[b.class1] = true;
                    Log("[bt] catpuppet: guest: body %s did not load: %s%s", BodyName(b.class1), why,
                        b.class1 < 9 && g_type_off[b.class1] ? " (that body is not tried again this game run)" : "");
                    Remove(b, "load failed");
                    break;
                }
                case holo::SpawnState::realized: {
                    b.loading = false;
                    char bad[160] = "no entity";
                    if (!b.sp.e || !gear::AdoptLooseProp(b.sp.e, "catcher puppet", bad, sizeof(bad))) {
                        if (b.class1 < 9) g_type_off[b.class1] = true;
                        Log("[bt] catpuppet: guest: body %s refused for this game run: %s", BodyName(b.class1), bad);
                        Remove(b, "refused");
                        break;
                    }
                    partner::ReadVtable(b.sp.e, &b.sp.vt);
                    partner::ReadGuid(b.sp.e, &b.sp.guid);
                    b.live = true, b.coll_next_ms = now + 1000.0;
                    Log("[bt] catpuppet: guest: body %s ready for the host's %s %05X (hidden, collision off, no AI)", BodyName(b.class1), TypeName(b.class1),
                        b.host_key);
                    break;
                }
            }
            continue;
        }
        if (!b.live) continue;
        if (!holo::SpawnAlive(b.sp)) {
            b.sp = holo::Spawn{};  // the game removed it: nothing of ours to tear down
            b.live = false, b.visible = false;
            Remove(b, "destroyed by the game");
            continue;
        }
        if (now >= b.coll_next_ms) {
            b.coll_next_ms = now + 1000.0;
            const int k = vsync::CopyCollisionKeepOff(b.sp.e, "catcher puppet");
            if (k == 0) ++b.coll_again;
            if (k < 0 || b.coll_again > 3) {
                Remove(b, k < 0 ? "its collision could not be kept off" : "its collision kept coming back");
                SessionOff("a body's collision would not stay off");
                return;
            }
        }
    }
}

void TearOrphans() {
    for (Body& o : g_orphan) {
        if (!o.used) continue;
        char step[96] = {};
        const bool alive = o.live && holo::SpawnAlive(o.sp);
        if (alive && o.visible) partner::SetVisible(o.sp.e, false);
        if (alive || (!o.live && o.sp.sp)) holo::SpawnTeardown(o.sp, "an orphan after a load", step, sizeof(step));
        Log("[bt] catpuppet: guest: orphan puppet %s (the host's %05X) after the load: %s", TypeName(o.class1), o.host_key,
            alive ? "still there: hidden and torn down" : o.live ? "freed by the load" : "its load cancelled");
        o = Body{};
    }
}

Cand* CandOf(u32 key, double now) {
    for (Cand& c : g_cand)
        if (c.key == key) return &c;
    for (Cand& c : g_cand)
        if (!c.key || now - c.seen > 3000.0) return c = Cand{key, now, now}, &c;
    return nullptr;
}

}  // namespace

void Install(const Config& config, bool link_on) noexcept {
    g_mask = L::PuppetMask(config.catcher_link_types, config.catcher_puppet);
    g_on = link_on && config.role == Role::guest && config.host_save && config.catcher_puppet >= 1;
    char ty[64];
    L::TypesText(g_mask & L::kTypesPuppet, ty, sizeof(ty));
    if (g_on)
        Log("[bt] catpuppet: guest: on (catcher_puppet=1; bodies for %s): the host's catcher her world lacks drawn as its cutscene body (collision off, "
            "no AI), placed at his catcher, facing her Sam",
            ty);
    else if (link_on && config.role == Role::guest)
        Log("[bt] catpuppet: guest: off (%s)", !config.host_save ? "a real-save guest" : "catcher_puppet=0");
}

bool On() noexcept { return g_on && !g_dead.load() && !g_session_off; }

void Pass(double now, const L::Cat* host, int nh, const L::Cat* her, int ng, const L::Pair* p, int np, const double* me, bool me_ok,
          L::AreaMatch same) noexcept {
    if (!g_on || g_dead.load()) return;
    TearOrphans();
    if (g_session_off) return;
    std::uint16_t area = 0;
    if (game::ReadArea(&area) && static_cast<int>(area) != g_area) g_area = area, g_area_loads = 0;
    Poll(now);
    if (g_session_off) return;
    // round 47 F0 (review lesson 10): his catcher places are his area's coordinates: another or an unknown area, no body (the ones up go)
    if (!L::PlacesComparable(same)) {
        for (Body& b : g_b) Remove(b, L::AreaMatchText(same));
        for (Cand& c : g_cand) c = Cand{};
        return;
    }
    // the pick (the bodies up first: sticky)
    u32 prev[L::kPuppetMax];
    int nprev = 0;
    for (const Body& b : g_b)
        if (b.used) prev[nprev++] = b.host_key;
    int pick[L::kPuppetMax];
    const int npick = L::PickPuppetsIn(same, host, nh, her, ng, p, np, prev, nprev, me, me_ok, g_mask, pick, L::kPuppetMax);
    // bodies whose catcher left the pick: removed after 1.5 s
    for (Body& b : g_b) {
        if (!b.used) continue;
        int at = -1;
        for (int k = 0; k < npick; ++k)
            if (host[pick[k]].key == b.host_key) at = pick[k];
        if (at >= 0) {
            b.seen_ms = now;
            continue;
        }
        if (now - b.seen_ms < L::kPuppetLostMs) continue;
        const char* why = "her Sam is beyond 350 m";
        int hi = -1;
        for (int i = 0; i < nh; ++i)
            if (host[i].key == b.host_key) hi = i;
        if (hi < 0 || !L::Pairable(host[hi])) why = "the host's catcher is gone";
        else if (p && L::FindHost(p, np, b.host_key) >= 0) why = "paired with hers now (the link)";
        else if (her && L::HersNear(host[hi], her, ng)) why = "one of hers of its class is near (her own fight)";
        Remove(b, why);
    }
    // new bodies: a candidate held 2 s, a free slot, the area's loads left, its body not refused
    for (int k = 0; k < npick; ++k) {
        const L::Cat& c = host[pick[k]];
        bool have = false;
        for (const Body& b : g_b)
            if (b.used && b.host_key == c.key) have = true;
        if (have) continue;
        Cand* cd = CandOf(c.key, now);
        if (!cd) continue;
        cd->seen = now;
        if (now - cd->since < L::kPuppetStableMs) continue;
        if (c.class1 >= 9 || g_type_off[c.class1] || g_area_loads >= L::kPuppetLoadsPerArea) continue;
        Body* slot = nullptr;
        for (Body& b : g_b)
            if (!b.used) slot = slot ? slot : &b;
        if (!slot) continue;
        const L::TypeInfo* t = L::TypeOf(c.class1);
        if (!t || !t->body_path) continue;
        game::WorldTransform at{};
        at.pos.x = c.pos[0], at.pos.y = c.pos[1], at.pos.z = c.pos[2] - 30.0;
        at.rot.m[0][0] = at.rot.m[1][1] = at.rot.m[2][2] = 1.0f;
        char why[200] = {};
        Body& b = *slot;
        b = Body{};
        if (!realbody::BeginByPath(t->body_path, t->body_guid, at, 0x7E7C0000u + c.class1, &b.sp, why, sizeof(why))) {
            b = Body{};
            ++g_load_fails;
            if (++g_fails[c.class1] >= L::kPuppetFailsPerType) g_type_off[c.class1] = true;
            Log("[bt] catpuppet: guest: body %s NOT started for the host's %s %05X: %s%s", BodyName(c.class1), TypeName(c.class1), c.key, why,
                g_type_off[c.class1] ? " (that body is not tried again this game run)" : "");
            continue;
        }
        b.used = true, b.loading = true, b.host_key = c.key, b.class1 = c.class1, b.seen_ms = now;
        ++g_loads, ++g_area_loads;
        const double d = me_ok ? L::Dist(c.pos, me) : -1.0;
        Log("[bt] catpuppet: guest: puppet #%u: the host's %s %05X has none in her world (%.0f m from her Sam): body %s loading", g_loads, TypeName(c.class1),
            c.key, d, BodyName(c.class1));
    }
    // place and show the live ones
    for (Body& b : g_b) {
        if (!b.used || !b.live) continue;
        int hi = -1;
        for (int i = 0; i < nh; ++i)
            if (host[i].key == b.host_key) hi = i;
        if (hi < 0 || !host[hi].pos_ok) continue;
        if (!holo::SpawnAlive(b.sp)) continue;  // Poll drops it next pass; never a transform on a freed entity
        game::WorldTransform t{};
        t.pos.x = host[hi].pos[0], t.pos.y = host[hi].pos[1], t.pos.z = host[hi].pos[2];
        float rows[3][3];
        L::FaceRows(host[hi].pos, me_ok ? me : host[hi].pos, rows);
        for (int r = 0; r < 3; ++r)
            for (int q = 0; q < 3; ++q) t.rot.m[r][q] = rows[r][q];
        if (!game::TrySetTransform(b.sp.e, t)) {
            Remove(b, "set transform fault");
            SessionOff("a transform could not be set");
            return;
        }
        ++b.places, ++g_placed;
        if (!b.visible) partner::SetVisible(b.sp.e, true), b.visible = true;
        if (!b.shown_logged) {
            b.shown_logged = true;
            ++g_shown;
            Log("[bt] catpuppet: guest: puppet %s shown for the host's %05X at (%.1f %.1f %.1f), %.0f m from her Sam (body %s, its neutral pose; "
                "her hits on it are not measured)",
                TypeName(b.class1), b.host_key, host[hi].pos[0], host[hi].pos[1], host[hi].pos[2], me_ok ? L::Dist(host[hi].pos, me) : -1.0,
                BodyName(b.class1));
        }
    }
}

void Clear(const char* why) noexcept {
    if (!g_on || g_dead.load()) return;
    for (Body& b : g_b) Remove(b, why);
    for (Cand& c : g_cand) c = Cand{};
}

void OnLoadStart() noexcept {
    if (!g_on || g_dead.load()) return;
    for (int i = 0; i < L::kPuppetMax; ++i) {
        if (!g_b[i].used) continue;
        if (g_orphan[i].used) continue;  // an older orphan still waiting: keep it (rare: two loads before a pass)
        g_orphan[i] = g_b[i];
        g_b[i] = Body{};
        ++g_orphans;
        Log("[bt] catpuppet: guest: puppet %s (the host's %05X) forgotten for the load (no game call; torn down after it)", TypeName(g_orphan[i].class1),
            g_orphan[i].host_key);
    }
    for (Cand& c : g_cand) c = Cand{};
}

void EmergencyStop() noexcept { g_dead.store(true); }

bool Shows(std::uint32_t host_key) noexcept {
    for (const Body& b : g_b)
        if (b.used && b.live && b.visible && b.host_key == host_key) return true;
    return false;
}

void Status(char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    if (!g_on) return void(std::snprintf(out, cap, "catpuppet: off"));
    int up = 0, shown = 0;
    for (const Body& b : g_b) up += b.used ? 1 : 0, shown += b.used && b.visible ? 1 : 0;
    std::snprintf(out, cap, "catpuppet: %s; bodies %d (shown %d); loads %u (failed %u), shown %u, removed %u, placed %u, orphans %u%s%s",
                  g_dead.load() ? "stopped" : g_session_off ? "off" : "on", up, shown, g_loads, g_load_fails, g_shown, g_removed, g_placed, g_orphans,
                  g_session_off ? ": " : "", g_session_off ? g_off_why : "");
}

}  // namespace st::bt::catpuppet
