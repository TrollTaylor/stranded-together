// Round 48 (M14 G129): see npc_double.hpp.
#include "npc_double.hpp"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "automation.hpp"
#include "dev_tools.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "players_rules.hpp"
#include "presence_rules.hpp"
#include "real_body.hpp"

namespace st::npcdouble {
namespace {

namespace mem = partner::mem;
using mem::Q;
using mem::Rd;

// The World (holo_catalog.cpp's census: World::AddEntity 0x14357DFB0 keeps the ControlledEntities at +0x438)
constexpr std::uintptr_t kWorldGlobal = 0x7BC4E70;
constexpr std::uintptr_t kWorldVtable = 0x3D5D140;
constexpr std::uintptr_t kWorldAddLock = 0x357E024;   // lea rbx,[rsi+0x430]
constexpr std::uintptr_t kWorldAddArray = 0x357E041;  // lea rcx,[rsi+0x438]
constexpr std::uintptr_t kWorldEntities = 0x438;      // i32 count, data +0x440
constexpr std::uintptr_t kEntResourceRef = 0x58;      // StreamingRef<EntityResource>
constexpr std::uintptr_t kEntPos = 0xC8;              // 3 doubles
constexpr std::uintptr_t kResLocation = 0x30;         // String (StreamingRefTarget.Location)
constexpr std::int32_t kMaxEntities = 60000;
// A mod prop on the partner body (its gear, a hood) stands on it: never a story NPC of its own
constexpr double kIgnoreNearM = 1.0;

bool g_on = false;
int g_world_ok = -1;
presence::DoubleGuard g_guard;
char g_code[8] = {};          // the guarded character (the chosen body's story code)
double g_next_scan = 0;
double g_test_m = -1;          // action npc_double 1 <m>: a test double that far from the partner body
double g_no_body_since = 0;
unsigned g_scans = 0, g_faults = 0;
// The mod's own entities seen this world (NoteOurs), a ring: a hologram stand-in (a Fragile hologram for a Fragile partner)
// or its parts (an entity whose parent it is) are never a double.
constexpr unsigned kOursMax = 16;
constexpr std::uintptr_t kEntParent = 0x70;  // Entity: parent entity (player_sync.cpp kEntityParent)
std::uintptr_t g_ours[kOursMax] = {};
unsigned g_ours_n = 0;
bool IsOurs(std::uintptr_t e) {
    for (const std::uintptr_t o : g_ours)
        if (o && o == e) return true;
    return false;
}
bool Ours(std::uintptr_t e) {
    if (IsOurs(e)) return true;
    const std::uintptr_t parent = Q(e + kEntParent);
    return parent && IsOurs(parent);
}
// The further players' bodies (more than two players), and for ten seconds the one each had before: the game's list can hold a body a
// little longer than we do.
struct PlayerBodies {
    std::uintptr_t now = 0, before = 0;
    std::uint64_t until = 0;
} g_bodies[players::kMaxPlayers];
void NoteBodies() {
    const std::uint64_t t = GetTickCount64();
    for (unsigned p = 1; p < players::kMaxPlayers; ++p) {
        PlayerBodies& b = g_bodies[p];
        const std::uintptr_t e = reinterpret_cast<std::uintptr_t>(realbody::ExtraEntity(p));
        if (e != b.now) {
            if (b.now) b.before = b.now, b.until = t + 10000;
            b.now = e;
        }
        if (t >= b.until) b.before = 0;
    }
}
// ... or a part of one (its hood, its gear)
bool PlayerBody(std::uintptr_t e) {
    const std::uintptr_t parent = Q(e + kEntParent);
    for (const PlayerBodies& b : g_bodies)
        for (const std::uintptr_t o : {b.now, b.before})
            if (o && (o == e || o == parent)) return true;
    return false;
}
// Entity flags +0x88, bit 0x2: shown (nametags.cpp: a real body the game keeps hidden has it clear). A terminal keeps a
// stack of character holograms (Mama, Heartman, Die-Hardman, Deadman, Lockne, Fragile, a porter) at one spot and shows one
// at a time (run 20261206-151055: all seven 3.3 m from the partner body at the Mountain Knot terminal): a hidden one is no double.
constexpr std::uintptr_t kEntFlags = 0x88;
bool Shown(std::uintptr_t e) {
    std::uint64_t f = 0;
    return Rd(e + kEntFlags, f) && (f & 0x2) != 0;
}
double g_last_nearest = -1;
char g_last_loc[96] = {};
std::uintptr_t g_best_ent = 0, g_last_ent = 0;  // the nearest double of the newest scan

std::uintptr_t World() {
    if (g_world_ok < 0) {
        const std::uintptr_t b = mem::Base();
        g_world_ok = mem::CodeMatches(b + kWorldAddLock, "48 8D 9E 30 04 00 00 48 8B CB") &&
                     mem::CodeMatches(b + kWorldAddArray, "48 8D 8E 38 04 00 00 48 8B D7 E8");
        if (!g_world_ok) Log("[double] World::AddEntity bytes differ at ds.exe+0x357E024 / +0x357E041: the NPC double guard is off");
        else Log("[double] the world's entity list read from [0x147BC4E70]+0x438 (2 byte checks ok)");
    }
    if (!g_world_ok) return 0;
    const std::uintptr_t w = Q(mem::Base() + kWorldGlobal);
    return w && Q(w) == mem::Base() + kWorldVtable ? w : 0;
}

// StreamingRef field -> the loaded resource (0x141DDE990: loaded when (int8)(flags >> 52) < 0), else 0
std::uintptr_t RefResource(std::uintptr_t field) {
    const std::uintptr_t d = Q(field);
    if (!d) return 0;
    std::uintptr_t blk[2] = {};
    if (!mem::Read(d, blk, sizeof(blk)) || !blk[0]) return 0;
    if (static_cast<std::int8_t>(static_cast<std::uint8_t>(blk[1] >> 52)) >= 0) return 0;
    return Q(blk[0] + 0x20);
}

// A Decima String (char*, i32 length at -8) into out (NUL-terminated, cut at cap - 1); false when unreadable
bool Str(std::uintptr_t p, char* out, std::size_t cap) {
    out[0] = 0;
    if (!p || cap < 2) return false;
    std::int32_t len = -1;
    if (!Rd(p - 8, len) || len < 0 || len > 4096) return false;
    std::size_t n = static_cast<std::size_t>(len) < cap - 1 ? static_cast<std::size_t>(len) : cap - 1;
    if (n && !mem::Read(p, out, n)) return out[0] = 0, false;
    out[n] = 0;
    for (std::size_t i = 0; i < n; ++i)
        if (static_cast<unsigned char>(out[i]) < 0x20) out[i] = ' ';
    return true;
}

bool EntityPos(std::uintptr_t e, double (&pos)[3]) { return e && mem::Read(e + kEntPos, pos, sizeof(pos)); }

// One walk: the nearest entity whose resource names the guarded character, from the partner body (< 0: none within
// kDoubleClearM). dump: every entity within kDoubleClearM to the log (action npc_double 2).
double Scan(std::uintptr_t partner, const double (&ppos)[3], bool dump, char* loc_out, std::size_t loc_cap) {
    loc_out[0] = 0;
    const std::uintptr_t w = World();
    if (!w) return -1;
    std::int32_t n = 0;
    if (!Rd(w + kWorldEntities, n) || n < 0 || n > kMaxEntities) return ++g_faults, -1;
    const std::uintptr_t data = n ? Q(w + kWorldEntities + 8) : 0;
    if (!n || !data) return -1;
    static std::vector<std::uintptr_t> v;
    v.resize(static_cast<std::size_t>(n));
    if (!mem::Read(data, v.data(), v.size() * sizeof(std::uintptr_t))) return ++g_faults, -1;
    const std::uintptr_t self = reinterpret_cast<std::uintptr_t>(realbody::SelfEntity());
    // More than two players: another one may have picked the same character. His body is a player, never a story NPC. Nor is what the
    // game keeps of it for a moment after it was taken down (NoteBodies).
    NoteBodies();
    double best = -1;
    g_best_ent = 0;
    unsigned n_near = 0, dumped = 0;
    for (const std::uintptr_t e : v) {
        if (!e || e == partner || e == self) continue;
        double pos[3] = {};
        if (!EntityPos(e, pos)) continue;
        const double dx = pos[0] - ppos[0], dy = pos[1] - ppos[1], dz = pos[2] - ppos[2];
        const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!(d <= presence::kDoubleClearM) || d < kIgnoreNearM) continue;
        ++n_near;
        const std::uintptr_t res = RefResource(e + kEntResourceRef);
        char loc[128];
        if (!res || !Str(Q(res + kResLocation), loc, sizeof(loc))) continue;
        bool match = presence::LocationMatches(loc, g_code);
        const char* skip = !match ? nullptr : PlayerBody(e) ? "another player's body" : Ours(e) ? "the mod's own hologram" : !Shown(e) ? "hidden" : nullptr;
        if (skip) match = false;
        if (dump && dumped < 40) {
            ++dumped;
            char note[96] = {};
            if (match) std::snprintf(note, sizeof(note), "  <- the partner's character");
            else if (skip) std::snprintf(note, sizeof(note), "  (the partner's character, not a double: %s)", skip);
            Log("[double] scan: %5.1f m %p %s%s", d, reinterpret_cast<void*>(e), loc, note);
        }
        if (match && (best < 0 || d < best)) {
            best = d;
            g_best_ent = e;
            std::snprintf(loc_out, loc_cap, "%s", loc);
        }
    }
    if (dump) Log("[double] scan: %d entities in the world, %u within %.0f m of the partner body, character '%s'", n, n_near,
                  presence::kDoubleClearM, g_code[0] ? g_code : "-");
    return best;
}

bool DevGate() { return automation::Enabled() || (dev::Enabled() && dev::RealSaveRefusal() == nullptr); }

}  // namespace

void Init(const Config& config) noexcept {
    g_on = config.npc_double_guard;
    Log("[double] npc_double_guard=%d: %s", g_on ? 1 : 0,
        g_on ? "a story NPC of the partner's character within 30 m of the partner body shows the partner as the porter body meanwhile"
             : "off (the partner keeps the chosen body beside a story NPC of the same character)");
}

bool Active() noexcept { return g_on && g_guard.on; }

void NoteOurs(game::Entity* e) noexcept {
    const std::uintptr_t p = reinterpret_cast<std::uintptr_t>(e);
    if (!p || IsOurs(p)) return;
    g_ours[g_ours_n++ % kOursMax] = p;
    Log("[double] entity %p is the mod's own (a hologram stand-in): never a double, nor its parts", e);
}

void Forget() noexcept {
    for (std::uintptr_t& o : g_ours) o = 0;
    g_ours_n = 0;
    for (PlayerBodies& b : g_bodies) b = PlayerBodies{};
    if (g_guard.on) Log("[double] guard off: a new world (#%u)", g_guard.entries);
    presence::Reset(g_guard);
    g_last_nearest = -1;
}

bool Guards(const bodies::Body* body) noexcept {
    if (!Active() || !body) return false;
    char code[8];
    return presence::StoryCode(body->path, code) && std::strcmp(code, g_code) == 0;
}

void Tick(game::Entity* partner, const bodies::Body* chosen, double now) noexcept {
    if (!g_on) return;
    char code[8];
    const bool story = chosen && presence::StoryCode(chosen->path, code);
    if (!story || std::strcmp(code, g_code) != 0) {
        // another character (or none to guard): the guard starts over
        if (g_guard.on) Log("[double] guard off: the partner's character changed (%s -> %s)", g_code, story ? code : "not a story NPC");
        presence::Reset(g_guard);
        std::snprintf(g_code, sizeof(g_code), "%s", story ? code : "");
        g_last_nearest = -1;
        if (!story) return;
    }
    if (!partner) {
        // no partner body shown (a respawn after the swap, a load, the partner away): no scan; a long absence resets the guard
        if (g_no_body_since <= 0) g_no_body_since = now;
        if (g_guard.on && now - g_no_body_since > 10000) {
            Log("[double] guard off: no partner body for 10 s (#%u)", g_guard.entries);
            presence::Reset(g_guard);
        }
        return;
    }
    g_no_body_since = 0;
    if (now < g_next_scan) return;
    g_next_scan = now + presence::kDoubleScanMs;
    double ppos[3] = {};
    if (!EntityPos(reinterpret_cast<std::uintptr_t>(partner), ppos)) return;
    char loc[96];
    double nearest = Scan(reinterpret_cast<std::uintptr_t>(partner), ppos, false, loc, sizeof(loc));
    if (g_test_m >= 0 && (nearest < 0 || g_test_m < nearest)) {
        nearest = g_test_m;
        std::snprintf(loc, sizeof(loc), "%s", "(test double, action npc_double 1)");
    }
    ++g_scans;
    g_last_nearest = nearest;
    if (nearest >= 0) std::snprintf(g_last_loc, sizeof(g_last_loc), "%s", loc), g_last_ent = g_best_ent;
    if (presence::DoubleStep(g_guard, now, nearest)) {
        if (g_guard.on)
            Log("[double] guard on (#%u): a story NPC of the partner's character ('%s') %.1f m from the partner body: %s (entity %p); "
                "the partner shows as the porter body meanwhile",
                g_guard.entries, g_code, nearest, g_last_loc, reinterpret_cast<void*>(g_last_ent));
        else
            Log("[double] guard off after %.1f s: no '%s' within %.0f m for %.0f s; the partner's own body comes back", (now - g_guard.since) / 1000.0,
                g_code, presence::kDoubleClearM, presence::kDoubleClearMs / 1000.0);
    }
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        std::snprintf(msg, cap, "npc_double: %s, character '%s', guard %s (entries %u), scans %u, nearest %.1f m (%s), test %.1f m, faults %u",
                      g_on ? "on" : "off", g_code[0] ? g_code : "-", g_guard.on ? "ON" : "off", g_guard.entries, g_scans, g_last_nearest,
                      g_last_loc[0] ? g_last_loc : "-", g_test_m, g_faults);
        Log("[double] status: %s", msg);
        return true;
    }
    if (op == 1) {
        if (!DevGate()) return std::snprintf(msg, cap, "npc_double 1: hidden runs or dev tools on redirected saves only"), false;
        g_test_m = v[1];
        std::snprintf(msg, cap, "npc_double: test double %s", g_test_m >= 0 ? "on" : "off");
        Log("[double] test double %s (%.1f m from the partner body)", g_test_m >= 0 ? "on" : "off", g_test_m);
        return true;
    }
    if (op == 2) {
        game::Entity* p = realbody::LiveEntity();
        double ppos[3] = {};
        if (!p || !EntityPos(reinterpret_cast<std::uintptr_t>(p), ppos)) return std::snprintf(msg, cap, "npc_double 2: no partner body"), false;
        char loc[96];
        const double d = Scan(reinterpret_cast<std::uintptr_t>(p), ppos, true, loc, sizeof(loc));
        std::snprintf(msg, cap, "npc_double scan: nearest '%s' %.1f m (%s)", g_code[0] ? g_code : "-", d, loc[0] ? loc : "-");
        Log("[double] %s", msg);
        return true;
    }
    std::snprintf(msg, cap, "npc_double: 0 status, 1 <m> test double (-1 off), 2 scan to the log");
    return false;
}

}  // namespace st::npcdouble
