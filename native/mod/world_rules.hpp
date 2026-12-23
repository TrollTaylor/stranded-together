// Shared structures (world sync, docs/world-sync.md): the decision rules, pure. The construction point type table
// (EDSConstructionPointType, read from ds.exe's RTTI enum; cross-checked against the game's own TypeToCategory /
// TypeToNetType at start-up), which structures are synced, the join binding, the guest build check, the removal
// classification, the online gate's verdict and the message dedup window. No game memory, no Windows: unit-tested in
// tests/world_rules_tests.cpp.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace st::wrules {

// ---------------------------------------------------------------- types
// Category (cp+0x35) and net type (cp+0xB2: 0 Stage, 1 Player, 2 Net) of each EDSConstructionPointType 0..45.
struct TypeRow {
    std::uint8_t category;
    std::uint8_t net;
    const char* name;
};
inline constexpr TypeRow kTypes[46] = {
    {0, 0, "delivery base"},      {2, 0, "prepper shelter"},    {1, 0, "safe house"},        {1, 1, "safe house"},
    {1, 2, "safe house"},         {3, 0, "postbox"},            {3, 1, "postbox"},           {3, 2, "postbox"},
    {4, 0, "watchtower"},         {4, 1, "watchtower"},         {4, 2, "watchtower"},        {5, 0, "catapult"},
    {5, 1, "catapult"},           {5, 2, "catapult"},           {6, 0, "generator"},         {6, 1, "generator"},
    {6, 2, "generator"},          {7, 0, "timefall shelter"},   {7, 1, "timefall shelter"},  {7, 2, "timefall shelter"},
    {8, 0, "MULE post"},          {9, 0, "zipline"},            {9, 1, "zipline"},           {9, 2, "zipline"},
    {10, 0, "ladder"},            {10, 1, "ladder"},            {10, 2, "ladder"},           {11, 0, "climbing rope"},
    {11, 1, "climbing rope"},     {11, 2, "climbing rope"},     {13, 0, "bridge 30 m"},      {13, 1, "bridge 30 m"},
    {13, 2, "bridge 30 m"},       {12, 0, "bridge 45 m"},       {12, 1, "bridge 45 m"},      {12, 2, "bridge 45 m"},
    {14, 0, "auto-paver"},        {15, 1, "cargo pod"},         {15, 0, "cargo pod"},        {15, 2, "cargo pod"},
    {16, 0, "chiral bridge"},     {16, 1, "chiral bridge"},     {16, 2, "chiral bridge"},    {17, 0, "jump ramp"},
    {17, 1, "jump ramp"},         {17, 2, "jump ramp"},
};
inline constexpr std::uint8_t kTypeCount = 46;
inline constexpr std::uint8_t kInvalidType = 46;  // the PCC preview's "cannot build here"
inline bool TypeKnown(int t) noexcept { return t >= 0 && t < kTypeCount; }
inline int CategoryOf(int t) noexcept { return TypeKnown(t) ? kTypes[t].category : -1; }
inline int NetOf(int t) noexcept { return TypeKnown(t) ? kTypes[t].net : -1; }
inline const char* TypeName(int t) noexcept { return TypeKnown(t) ? kTypes[t].name : "?"; }

// The W1 synced categories: the PCC structures (safe house, postbox, watchtower, catapult, generator, timefall shelter,
// bridges 45 m / 30 m, chiral bridge, jump ramp). W3: ladders / ropes (10 / 11). W4: ziplines (9). Round 44 (M10 G77): the
// landed cargo pods (15, DSCatapultShellConstructionPoint) when that part is shared (`pods`): the host's are mirrored to the
// guest (never her own: section "Cargo pods" below). Not: the auto-paver (14: the highway system), delivery bases,
// shelters, MULE posts.
inline bool SyncedCategory(int cat, bool ladders, bool ziplines = false, bool pods = false) noexcept {
    switch (cat) {
        case 1: case 3: case 4: case 5: case 6: case 7: case 12: case 13: case 16: case 17: return true;
        case 10: case 11: return ladders;
        case 9: return ziplines;
        case 15: return pods;
        default: return false;
    }
}
// A Player-type structure of a synced category: the ones the mod creates, removes and binds.
inline bool IsSynced(int type, bool ladders = false, bool ziplines = false, bool pods = false) noexcept {
    return NetOf(type) == 1 && SyncedCategory(CategoryOf(type), ladders, ziplines, pods);
}
// G77: a cargo pod (category 15: the catapult's shell, types 37 Player / 38 Stage / 39 Net).
inline bool Pod(int type) noexcept { return CategoryOf(type) == 15; }
// W4: a zipline (category 9: DSZiplineConstructionPoint, types 21 / 22 / 23). Its record carries one subclass byte (+0x578
// <- cp+0x520); its connections are NOT in the record: the zipline's activation (vt+0x10 0x142CE5520) links it both ways to
// every zipline of its area within the config's range (+0x4AC, 0x142CAA000), so the same set of ziplines links the same in
// both worlds. A PCC structure: the printer, levels to contribute to.
inline bool Zipline(int type) noexcept { return CategoryOf(type) == 9; }
// Ladders and ropes get no printer (the game's own commit skips SetLastBuilt for them).
inline bool HasPrinter(int type) noexcept {
    const int c = CategoryOf(type);
    return c != 10 && c != 11;
}
// W3: a ladder (category 10: DSLadder, types 24 / 25 / 26) or a climbing anchor with its rope (category 11:
// DSFieldRopeConstructionPoint, types 27 / 28 / 29). Placed from the player's equipment (the same commit 0x1428D8070 and
// EnqueueInfo as the PCC), no printer, no online registration by the game, no levels to contribute to; picked up again by
// the player (the item comes back), never dismantled through the structure menu.
inline bool LadderOrRope(int type) noexcept {
    const int c = CategoryOf(type);
    return c == 10 || c == 11;
}

// W2: the structures whose level, materials and durability are shared. The synced Player structures, and the Stage
// (story) structures of the same categories: both worlds hold those from the same save with the same ids, so only their
// numbers are synced (never created or removed by the mod). Not: roads (the auto-paver, category 14: the highway system
// and its own uploads, W4), Net structures (each world keeps its own online ones), ladders / ropes (no levels).
// W4: ziplines too when that part is shared (`ziplines`).
inline bool Contributable(int type, bool ziplines = false) noexcept {
    if (IsSynced(type, false, ziplines)) return true;
    return NetOf(type) == 0 && SyncedCategory(CategoryOf(type), false, ziplines);
}
// W4: the structures whose durability the host's DUR carries: the contributable ones, and (W3 gap closed) the shared ladders
// and ropes, which decay in timefall like the rest (each world used to decay its own copy).
inline bool DurShared(int type, bool ladders, bool ziplines) noexcept {
    return Contributable(type, ziplines) || (ladders && NetOf(type) == 1 && LadderOrRope(type));
}

// ---------------------------------------------------------------- identity
inline constexpr std::uint32_t kPlayerIdBase = 10000;
inline constexpr std::uint32_t kNetIdBase = 100000;
inline bool PlayerId(std::uint32_t id) noexcept { return id >= kPlayerIdBase + 1 && id < kNetIdBase; }
// The guard: same type, positions within `tol` m (0.5 m; ladders / ropes 0.3 m: the game re-attaches a ladder to the ground
// when it realizes in each world (0x142D2E5B0, a ray cast), which moved one by 1 cm between the two worlds in run
// 20261121-175940; 0.3 m still tells two ladders apart, they are never placed that close).
inline double GuardTol(int type) noexcept {
    const int c = CategoryOf(type);
    return (c == 10 || c == 11) ? 0.3 : 0.5;
}
inline double Dist(const double (&a)[3], const double (&b)[3]) noexcept {
    const double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
inline bool GuardOk(int type_a, const double (&pos_a)[3], int type_b, const double (&pos_b)[3]) noexcept {
    return type_a == type_b && Dist(pos_a, pos_b) <= GuardTol(type_a);
}
// The guest's Player id counter after mirroring host id `hid` exactly (NewId 0x142C5BD80: ++counter + 10000).
inline std::int32_t RaisedCounter(std::int32_t cur, std::uint32_t hid) noexcept {
    const std::int64_t need = static_cast<std::int64_t>(hid) - kPlayerIdBase;
    return need > cur ? static_cast<std::int32_t>(need) : cur;
}

// The join binding of one host entry against the guest's world (same id first).
enum class Bind : std::uint8_t {
    bound,         // the guest has it: same id, type, place
    replace,       // the guest's CP with that id is something else: remove it, then mirror the host's
    mirror,        // the guest lacks it: NEED
};
inline Bind BindEntry(bool guest_has_id, int guest_type, const double (&guest_pos)[3], int host_type, const double (&host_pos)[3]) noexcept {
    if (!guest_has_id) return Bind::mirror;
    return GuardOk(guest_type, guest_pos, host_type, host_pos) ? Bind::bound : Bind::replace;
}

// ---------------------------------------------------------------- the guest's build, at the host
enum class GuestBuild : std::uint8_t { ok, invalid, type, disabled, too_far, not_ready, host_real, full };
struct GuestBuildIn {
    bool record_valid = false;
    bool host_ready = false;
    int type = -1;
    bool ladders = false;           // the W3 part is on
    bool ziplines = false;          // the W4 part is on
    bool has_pcc = false;
    double place[3] = {};           // the structure's position
    double pcc[3] = {};             // the printer (PCC) place, when has_pcc
    double body[3] = {};            // where the host sees the guest's body (its STD1 / pose), or the guest's own report
    bool dev = false;               // a dev build
    bool host_allows_dev = false;   // the host's own dev rules (its saves sandboxed)
    bool nearly_full = false;       // a further guest's build, and the category is nearly full (NearlyFull below)
};
inline constexpr double kGuestBuildMaxM = 60.0;
// The game allows so many player structures of a category (ladders and ropes: 128 each) and takes the oldest one away for one more.
// With three to eight players building, that would be one of the host's own: a further guest's build is refused (her tool comes
// back) while fewer than kLimitSpare places are left. The host and the first guest build as in a two-player game.
inline constexpr std::uint32_t kLimitSpare = 8;
inline bool NearlyFull(std::uint32_t have, std::uint32_t limit) noexcept {
    if (!limit) return false;  // not read
    const std::uint32_t spare = limit / 8 < kLimitSpare ? limit / 8 : kLimitSpare;  // a small limit keeps most of its places
    return have + spare >= limit;
}
inline GuestBuild ValidateGuestBuild(const GuestBuildIn& in) noexcept {
    if (!in.record_valid) return GuestBuild::invalid;
    if (!in.host_ready) return GuestBuild::not_ready;
    if (NetOf(in.type) != 1) return GuestBuild::type;
    if (Pod(in.type)) return GuestBuild::type;  // G77: her pods are never created in the host's world (their cargo is hers)
    if (!IsSynced(in.type, in.ladders, in.ziplines)) return GuestBuild::disabled;
    if (in.dev && !in.host_allows_dev) return GuestBuild::host_real;
    // a dev build is placed by the action, not by her body; a real one is within reach of her body
    if (!in.dev && Dist(in.place, in.body) > kGuestBuildMaxM) return GuestBuild::too_far;
    if (!in.dev && in.has_pcc && Dist(in.pcc, in.body) > kGuestBuildMaxM) return GuestBuild::too_far;
    if (in.nearly_full) return GuestBuild::full;
    return GuestBuild::ok;
}

// ---------------------------------------------------------------- more than two players: who gets what (the host)
// What the host knows of one guest: her HELLO, and whether she is in his world now (her SNAP_REQ named it).
struct GuestLine {
    bool up = false;        // linked
    bool hello = false;     // her HELLO is here
    bool on = false;        // ... and says world sync is on
    bool in_world = false;
    std::uint8_t parts = 0; // her HELLO's parts: bit0 build, bit1 contributions, bit2 ladders and ropes, bit3 ziplines
    bool pods = false;      // her scene CAPS take his cargo pods
};
// The parts this game has (its config and byte checks).
struct HostParts {
    bool contrib = false, ladders = false, ziplines = false, pods = false;
};
inline bool Listens(const GuestLine& g) noexcept { return g.up && g.hello && g.on; }
inline bool SharesType(const GuestLine& g, int type, const HostParts& h) noexcept {
    return IsSynced(type, h.ladders && (g.parts & 4u), h.ziplines && (g.parts & 8u), h.pods && g.pods);
}
// The guests (a bit each) whose game shares structures of this type; those of them who are in his world get its ADD and REM.
inline unsigned ShareMask(const GuestLine* g, unsigned n, int type, const HostParts& h) noexcept {
    unsigned m = 0;
    for (unsigned k = 0; k < n; ++k)
        if (Listens(g[k]) && SharesType(g[k], type, h)) m |= 1u << k;
    return m;
}
inline unsigned InWorldMask(const GuestLine* g, unsigned n) noexcept {
    unsigned m = 0;
    for (unsigned k = 0; k < n; ++k)
        if (Listens(g[k]) && g[k].in_world) m |= 1u << k;
    return m;
}
// ... and those who get levels, materials and durabilities (STATE, DUR).
inline unsigned ContribMask(const GuestLine* g, unsigned n, const HostParts& h) noexcept {
    unsigned m = 0;
    for (unsigned k = 0; h.contrib && k < n; ++k)
        if (Listens(g[k]) && g[k].in_world && (g[k].parts & 2u)) m |= 1u << k;
    return m;
}
// A ladder or rope a guest picked up is gone from her world already: its REM goes to everybody else. `remover` < 0: nobody's pick-up.
inline unsigned RemMask(unsigned dest, int remover) noexcept { return remover < 0 ? dest : dest & ~(1u << remover); }
// Who picked it up first: `pending` is noted until the others were told, `kept` stays known after it (a third guest who picked it up in
// the same moment asks when the second one has used `pending` up). < 0: no guest, so the host himself.
inline int FirstPicker(int pending, int kept) noexcept { return pending >= 0 ? pending : kept; }

// ---------------------------------------------------------------- removals (the host's census)
enum class Removal : std::uint8_t { manual = 1, evicted = 2, decay = 3, area = 4, pickup = 5 };
// `manual_bit` cp+0xAD & 0x80 (RemoveManually), `noted_manual` our RemoveManually detour saw it, `durability` cp+0xD8,
// `same_category_added` a CP of that category appeared in the same census tick (the game's per-category limit evicted it).
// W3: a ladder or rope that goes with durability left and no other cause was picked up by its player (the game's pick-up
// takes it back into the inventory; it is neither RemoveManually nor a decay).
inline Removal ClassifyRemoval(bool manual_bit, bool noted_manual, float durability, bool same_category_added, bool ladder_or_rope = false) noexcept {
    if (manual_bit || noted_manual) return Removal::manual;
    if (same_category_added) return Removal::evicted;
    if (durability <= 0.0f) return Removal::decay;
    if (ladder_or_rope) return Removal::pickup;
    return Removal::area;
}
// W3, the guest: a bound structure vanished from her world without the host's REM. A ladder or rope with durability left
// was picked up by her (the game gave her the item back): the host removes its copy (REMREQ pickup). Anything else (a PCC
// structure, or a ladder / rope that decayed in her world first) is the host's to keep: LOST (the host sends ADD again).
enum class Vanished : std::uint8_t { lost, pickup };
inline Vanished GuestVanished(int type, float last_durability) noexcept {
    return LadderOrRope(type) && last_durability > 0.0f ? Vanished::pickup : Vanished::lost;
}
// round 5: a vanish is only taken as her pick-up (which removes the host's REAL ladder / rope) when everything around it
// looks like one: the census saw a world (not an empty or emptied live list), at most kPickupsPerTick bound ladders / ropes
// went in that census tick (a pick-up is one structure with its own animation; a mass vanish is the game's), and her body
// was within kPickupReachM of it (a pick-up needs her next to it; an area clear elsewhere does not). Anything else is LOST:
// the host keeps its structure and sends it again.
inline constexpr unsigned kPickupsPerTick = 2;
inline constexpr double kPickupReachM = 20.0;
struct PickupIn {
    bool census_has_world = false;  // the census read a non-empty live list
    unsigned vanished_lr = 0;       // bound ladders / ropes that vanished in this census tick (candidates)
    bool have_body = false;         // her body's position is known
    double dist_m = 1e9;            // her body to the structure's last position
};
inline bool PickupPlausible(const PickupIn& in) noexcept {
    return in.census_has_world && in.vanished_lr >= 1 && in.vanished_lr <= kPickupsPerTick && in.have_body && in.dist_m <= kPickupReachM;
}
// round 5: a mirror her world keeps removing (its ground re-check, an area not realized): LOST at most kLostMax times per
// structure and world, then she gives it up (one log line); the join check's heal backs off while a heal changes nothing.
inline constexpr unsigned kLostMax = 3;
inline bool LostGiveUp(unsigned lost_sent) noexcept { return lost_sent >= kLostMax; }
inline double HealGapMs(double base_ms, unsigned idle_heals) noexcept {
    const unsigned k = idle_heals > 5 ? 5 : idle_heals;
    return base_ms * static_cast<double>(1u << k);
}

// ---------------------------------------------------------------- contributions (W2)
// The game's own building blocks (ds.exe, decompiled):
//   AddOwn 0x142C41540(cp, m[6])      cp+0x210 += m; NEVER writes the level (+0x84); telemetry, stats, likes (non-own only)
//   AddOthers 0x142C321A0(cp, stamp, m[6], force, road)  cp+0x248 += m while level < max; nothing online
//   Invested 0x142C58A50              own (+0x210) + the contributor list (+0x228) + others (+0x248)
//   NeedToLevel 0x142C5D9D0(cp, L)    the materials levels 1..L need in all (cumulative)
//   Status 0x142C59770                0 enough for the next level, 1 missing, 2 max level, 3 no level-up, 4 a level-up runs
//   QueueLevelUp 0x142C69170          the id into mgr+0x56A2A8; the manager update calls vt+0xC0 StartLevelUp(cp, the level
//                                     the materials reach): the build-up / printer (level 0) and the level-up animation
// Materials are cumulative and never consumed: two worlds with the same totals reach the same level.
struct Clamp {
    std::int32_t applied[6] = {};
    std::int32_t excess[6] = {};
    bool any_applied = false, any_excess = false;
};
// The guest's contribution against what the structure still needs for its LAST level (cumulative need - invested): what
// is not needed (it was at its last level, or the host's own contribution came first) is the excess.
inline Clamp ClampContribution(const std::int32_t (&m)[6], const std::int32_t (&need_total)[6], const std::int32_t (&invested)[6]) noexcept {
    Clamp c;
    for (int i = 0; i < 6; ++i) {
        std::int64_t room = static_cast<std::int64_t>(need_total[i]) - invested[i];
        if (room < 0) room = 0;
        const std::int32_t v = m[i] < 0 ? 0 : m[i];
        c.applied[i] = static_cast<std::int32_t>(v < room ? v : room);
        c.excess[i] = v - c.applied[i];
        if (c.applied[i] > 0) c.any_applied = true;
        if (c.excess[i] > 0) c.any_excess = true;
    }
    return c;
}
// The host queues a level-up after applying the guest's contribution (and re-checks after a level-up ends, so materials
// beyond the next level count toward the one after, as the game's own terminal would): the game's Status says enough,
// none runs (Status 4 covers a running one), none waits in the queue.
inline bool HostShouldQueueLevelUp(int status, bool running, bool queued) noexcept { return status == 0 && !running && !queued; }
// The guest follows the host's level-up: the host is ahead (or has one queued / running), hers neither runs nor waits, and
// her materials (written from the host's) reach a higher level than she has.
inline bool GuestShouldQueueLevelUp(int host_level, int host_levelup, int guest_level, bool guest_running, bool guest_queued, int guest_reached) noexcept {
    if (guest_running || guest_queued) return false;
    if (!(host_level > guest_level || host_levelup != 0)) return false;
    return guest_reached > guest_level;
}
// The guest's others' sum (+0x248) so that her Invested equals the host's: invested - own - her contributor list (the list
// came from the same save; a difference there lands in "others").
inline void OthersFor(const std::int32_t (&invested)[6], const std::int32_t (&own)[6], const std::int32_t (&list)[6], std::int32_t (&out)[6]) noexcept {
    for (int i = 0; i < 6; ++i) {
        const std::int64_t v = static_cast<std::int64_t>(invested[i]) - own[i] - list[i];
        out[i] = v < 0 ? 0 : static_cast<std::int32_t>(v);
    }
}
// Durability changes worth a DUR (the game decays it continuously in timefall): 2 % of the last sent, below 10 % of the
// level's maximum, or a crossing of zero.
inline bool DurWorthSending(float last_sent, float now, float max) noexcept {
    if ((last_sent > 0) != (now > 0)) return true;
    const float d = now > last_sent ? now - last_sent : last_sent - now;
    const float base = last_sent > 0 ? last_sent : 1.0f;
    if (d > 0.02f * base) return true;
    return max > 0 && now < 0.1f * max && d > 0.5f;
}

// A small set of applied request ids (the guest's MATS, across link sessions).
class ReqLog {
public:
    void Reset() noexcept { n_ = 0, next_ = 0; }
    bool Seen(std::uint32_t nonce, std::uint16_t k) const noexcept {
        for (unsigned i = 0; i < n_; ++i)
            if (ids_[i].nonce == nonce && ids_[i].n == k) return true;
        return false;
    }
    void Add(std::uint32_t nonce, std::uint16_t k) noexcept {
        ids_[next_] = {nonce, k};
        next_ = (next_ + 1) % kCap;
        if (n_ < kCap) ++n_;
    }

private:
    struct Id {
        std::uint32_t nonce;
        std::uint16_t n;
    };
    static constexpr unsigned kCap = 512;
    Id ids_[kCap] = {};
    unsigned n_ = 0, next_ = 0;
};

// ---------------------------------------------------------------- the online gate
// Whether an online call (RegisterNew, the removal drain, telemetry, the materials upload) is dropped.
// GitHub #32: which of the structure service's calls is asked about (the host's vanilla rule below covers reg and drain).
enum class GateCall : std::uint8_t { other = 0, reg, drain, telemetry, upload };
struct GateIn {
    int role = 0;              // 0 solo, 1 host, 2 guest
    bool sync_on = false;      // world sync on in this game
    bool automation = false;   // a hidden run: drop everything, both games
    bool cp_known = false;     // the call names a construction point of the manager's pool
    bool cp_offline = false;   // its cp+0xAB bit 7
    bool cp_mod = false;       // the mod created it, or a removal the mod applied
    bool mirroring = false;    // inside the mod's own game call (thread-local)
    bool guest_locked = false; // the gate went in for a world-sync guest: her world is a copy of the host's save for the
                               // whole session, even after world sync stopped (a fault, the co-op session ending)
    GateCall call = GateCall::other;
    bool host_vanilla = false; // GitHub #32 (gate_host_vanilla=1): the host's vanilla structures' own calls always pass
};
// GitHub #32: on the host, a known structure of his own world that is neither the mod's (NoteModCp) nor offline (the mod's
// creations all carry the offline bit, and both createObject builders refuse it) registers and drains as in vanilla, even
// inside the mod's own call (a leaked or too-wide ScopeMirroring can then never keep the host's own builds and removals
// off the server). Telemetry and the materials upload inside the mod's call stay dropped (the guest's materials never
// reach the server under the host's account).
inline bool HostVanillaPasses(const GateIn& g) noexcept {
    return g.host_vanilla && g.role == 1 && (g.call == GateCall::reg || g.call == GateCall::drain) && g.cp_known && !g.cp_mod && !g.cp_offline;
}
inline bool GateDrops(const GateIn& g) noexcept {
    if (g.automation) return true;
    if (g.role == 2 && g.guest_locked) return true;  // never reopened by a stop: her copies carry the host's server ids
    if (!g.sync_on) return false;
    if (g.role == 2) return true;  // the guest's world is a copy of the host's save: it never talks to the server
    if (HostVanillaPasses(g)) return false;
    if (g.mirroring) return true;
    if (g.cp_known && (g.cp_offline || g.cp_mod)) return true;
    return false;
}
// M1 (round 36): the real-use rule for a whole structure call (RegisterNew, drain, telemetry, upload) outside a hidden
// run: GateDrops with automation off. A hidden run drops everything anyway; it logs "would send" where this says pass,
// so the host's real-use rules run in every hidden run (G05).
inline bool GateDropsRealUse(GateIn g) noexcept {
    g.automation = false;
    return GateDrops(g);
}

// GitHub #32: the game's own "connecting" HUD icon (EDSUISaveLoadIconType NETWORK_CONNECTING = bit 2 of the SaveLoadIconHUD
// state's mask +0x20, drawn by DSUISaveLoadIconHUDLogic 0x1430AC4D0). Its writer, the HUD manager's per-frame 0x1430AC3E0:
//   on = (DSNetLoginManager +0x309 "a login attempt is running" && not on the HUD page 0x15)
//        || (the online-inventory counter **([0x147C0AFF8]+0x58) > 0 && the construction manager has a facility slot set
//            (+0x56A6A0, 11 weak slots of 0x18; set when Sam uses a facility's terminal / a shelter, cleared on leaving))
// The probe (online_gate.cpp, net_probe=1) samples those inputs read-only; NetCause names which side holds the icon on.
struct NetSample {
    bool icon = false;      // the mask's bit 2 as the game wrote it this frame
    int login = -1;         // DSNetLoginManager +0x38 (7 = logged in), -1 unreadable
    int login_busy = -1;    // +0x309 (1 = a login attempt is running), -1 unreadable
    int pending = -1;       // the online-inventory counter, -1 unreadable
    int slot = -1;          // the first facility slot set (0..10), -1 none / unreadable
    int login_task = -1;    // round 12: the login manager's task state +8 (2 = running: only then its update steps the
                            // login; 3 = done), -1 unreadable
};
// Round 12 (GitHub #32, the cause): the Steam login manager (vtable 0x143EDE370) registers a GetAuthSessionTicketResponse_t
// callback (0xA3) whose handler 0x1434714A0 sets the login state to 3 ("ticket ready") on ANY successful answer: it checks
// neither the ticket handle (its own is at +0x764) nor that it is waiting for one (state 2). Steam hands that answer to every
// game process signed in to the same account, so with two games on one account (the Local test, every hidden run) the other
// game's login turns this game's login state 7 (online) into 3 while its login task is already done (+8 == 3). The next
// login attempt (after a load: a teleport, leaving a shelter) sets +0x309 but the task never runs again, so the attempt never
// ends and the HUD's 'connecting' icon stays on. login_ticket_guard=1 lets the handler run only for this game's own answer
// while it waits for it (TicketCheck); any other answer is ignored, exactly as a game alone on its account would see it.
struct TicketIn {
    bool guard = false;        // login_ticket_guard=1 and its byte checks passed
    int login = -1;            // the login state +0x38 when the answer arrives, -1 unreadable
    std::uint32_t handle = 0;  // the answer's m_hAuthTicket
    std::uint32_t own = 0;     // the handle the manager's own request got (+0x764)
};
enum class TicketVerdict : std::uint8_t { pass, not_waiting, foreign };
inline TicketVerdict TicketCheck(const TicketIn& t) noexcept {
    if (!t.guard || t.login < 0) return TicketVerdict::pass;  // off, or the manager unreadable: the game's own handler
    if (t.login != 2) return TicketVerdict::not_waiting;       // not asking for a ticket now (7 online, 8 failed, ...)
    if (t.handle != t.own) return TicketVerdict::foreign;      // waiting, but for another ticket
    return TicketVerdict::pass;
}
inline const char* TicketVerdictName(TicketVerdict v) noexcept {
    switch (v) {
        case TicketVerdict::not_waiting: return "this game is not waiting for a ticket";
        case TicketVerdict::foreign: return "not this game's ticket";
        default: return "this game's own ticket";
    }
}
enum class NetCause : std::uint8_t { none, login, facility, other };
inline NetCause NetCauseOf(const NetSample& s) noexcept {
    if (!s.icon) return NetCause::none;
    if (s.login_busy == 1) return NetCause::login;
    if (s.pending > 0 && s.slot >= 0) return NetCause::facility;
    return NetCause::other;
}
inline const char* NetCauseName(NetCause c) noexcept {
    switch (c) {
        case NetCause::none: return "off";
        case NetCause::login: return "a login attempt is running (DSNetLoginManager +0x309)";
        case NetCause::facility: return "online inventory operations pending at a facility slot";
        default: return "neither input read set (the game's rule changed?)";
    }
}
// The icon's ON / OFF transitions and a "still on" warning every kStillMs while it stays on (the stuck case of #32).
struct NetIconWatch {
    static constexpr double kStillMs = 60000;
    enum class Ev : std::uint8_t { none, on, off, still };
    bool on = false;
    double since = 0, next_still = 0;
    std::uint32_t ons = 0, stills = 0;
    double total_ms = 0, longest_ms = 0, last_ms = 0;  // last_ms: the ON period that just ended
    Ev Step(bool icon, double now) noexcept {
        if (icon && !on) {
            on = true, since = now, next_still = now + kStillMs;
            ++ons;
            return Ev::on;
        }
        if (!icon && on) {
            on = false;
            const double d = now - since;
            total_ms += d, last_ms = d;
            if (d > longest_ms) longest_ms = d;
            return Ev::off;
        }
        if (on && now >= next_still) {
            next_still = now + kStillMs;
            ++stills;
            return Ev::still;
        }
        return Ev::none;
    }
    double OnFor(double now) const noexcept { return on ? now - since : 0; }
};

// M1 (round 36): whether an OTGC WRITE request (OtgcWriteName) is stopped at the game's request send (0x1432B3CC0).
// Real use: a host_save guest's game never writes (her world is a copy of the host's save and her account must not carry
// the host's progress, rankings, wasted cargo, highway devotes, ...): guest_locked is set at install for every
// host_save=1 guest, with or without world sync. The host and a solo game stay vanilla (the game's own writes for its own
// save). A hidden run drops every write (its games are signed in with the player's real account).
struct OtgcIn {
    int role = 0;              // 0 solo, 1 host, 2 guest
    bool automation = false;   // a hidden run
    bool guest_locked = false; // a host_save guest (or a world-sync guest): locked for the whole process
};
inline bool OtgcWriteDropsRealUse(const OtgcIn& g) noexcept { return g.role == 2 && g.guest_locked; }
inline bool OtgcWriteDrops(const OtgcIn& g) noexcept { return g.automation || OtgcWriteDropsRealUse(g); }
// Whether the gate must be installed: every hidden run, a world-sync game, and every host_save guest (G02: before round 36
// a guest with world_sync=0 got no gate at all).
inline bool GateNeeded(bool automation, bool sync_wanted, int role, bool host_save) noexcept {
    return automation || sync_wanted || (role == 2 && host_save);
}
// The guest lock (GateIn::guest_locked, OtgcIn::guest_locked): a guest whose world is a copy of the host's save.
inline bool GuestLocked(int role, bool sync_wanted, bool host_save) noexcept { return role == 2 && (sync_wanted || host_save); }

// The OTGC request names that write to the game server. The game names its requests "urn:otgc_<verb>_<object>" (run
// 20261121-150217-world-census: urn:otgc_find_qpid_objects, urn:otgc_lookup, urn:otgc_get_highway_resources, ...); the
// endpoint strings are "otgc://gateway/createObject". A name counts as a write when its verb (after the last ':' or '/',
// without "otgc_") starts with a writing verb: create, re_create (urn:otgc_re_create_object, the builder 0x142CADA10),
// update, delete, set, send, devote, add, remove, post, put, upload, register, like (both spellings), or ends in "_upload". Everything else (get, find, lookup, reverse_lookup, refresh, ...) is a read.
inline bool OtgcWriteName(const char* n) noexcept {
    if (!n || !n[0]) return false;
    const char* last = n;
    for (const char* p = n; *p; ++p)
        if (*p == '/' || *p == ':') last = p + 1;
    if (last[0] == 'o' && last[1] == 't' && last[2] == 'g' && last[3] == 'c' && last[4] == '_') last += 5;
    static constexpr const char* kVerbs[] = {"create", "re_create", "update", "delete", "set", "send", "devote", "add", "remove", "post", "put", "upload", "register", "like"};
    for (const char* v : kVerbs) {
        std::size_t i = 0;
        while (v[i] && last[i] == v[i]) ++i;
        if (v[i]) continue;
        // the verb must end there: "_" (snake case), an upper-case letter (camel case) or the end
        const char c = last[i];
        if (c == 0 || c == '_' || (c >= 'A' && c <= 'Z')) return true;
    }
    // round 36: a noun-first upload ("urn:otgc_road_upload", the road manager's state 2) ends in "_upload"
    std::size_t len = 0;
    while (last[len]) ++len;
    static constexpr char kUpload[] = "_upload";
    constexpr std::size_t kU = sizeof(kUpload) - 1;
    if (len > kU) {
        bool same = true;
        for (std::size_t i = 0; i < kU && same; ++i) same = last[len - kU + i] == kUpload[i];
        if (same) return true;
    }
    return false;
}

// ---------------------------------------------------------------- dedup of re-sent messages across link sessions
class SeqWindow {
public:
    void Reset() noexcept {
        for (auto& s : seen_) s = 0;
        next_ = 0;
    }
    // true the first time `seq` is seen (among the last 256)
    bool Fresh(std::uint32_t seq) noexcept {
        if (!seq) return false;
        for (std::uint32_t s : seen_)
            if (s == seq) return false;
        seen_[next_] = seq;
        next_ = (next_ + 1) & 255u;
        return true;
    }

private:
    std::uint32_t seen_[256] = {};
    unsigned next_ = 0;
};
// round 5: the window belongs to one sender process. Every game numbers its messages from 1, so a partner that restarted
// (or a new host) would have its first 256 messages taken for repeats of the old process's: its HELLO carries a random
// per-process nonce, and a different one starts a fresh window. The same process keeps its window across link sessions.
class SenderWindow {
public:
    // true when `nonce` is a different sender than the one before (the window starts again); 0 = unknown, ignored
    bool Sender(std::uint32_t nonce) noexcept {
        if (!nonce || nonce == sender_) return false;
        sender_ = nonce;
        win_.Reset();
        return true;
    }
    bool Fresh(std::uint32_t seq) noexcept { return win_.Fresh(seq); }
    std::uint32_t sender() const noexcept { return sender_; }

private:
    SeqWindow win_;
    std::uint32_t sender_ = 0;
};

// A position key for an idempotent guest build: type + position rounded to 0.25 m.
struct PosKey {
    std::uint8_t type = 0;
    std::int32_t x = 0, y = 0, z = 0;
    bool operator==(const PosKey& o) const noexcept { return type == o.type && x == o.x && y == o.y && z == o.z; }
};
inline PosKey MakePosKey(int type, const double (&p)[3]) noexcept {
    PosKey k;
    k.type = static_cast<std::uint8_t>(type);
    k.x = static_cast<std::int32_t>(std::llround(p[0] * 4.0));
    k.y = static_cast<std::int32_t>(std::llround(p[1] * 4.0));
    k.z = static_cast<std::int32_t>(std::llround(p[2] * 4.0));
    return k;
}

// ---------------------------------------------------------------- G49: how a structure is created (build orders)
// ProcessCreationQueue 0x142C85CE0 (decompiled, ds.exe DC) for a Player structure: the record byte +0x644 ("loaded", as a
// structure read from a save) skips the game message 'structure created' 0x62136E62 (0x142C86909: the +0x644 test, the
// message's id at 0x142C86945, posted at 0x142C86958 to 0x1433BACF0): the event a "build X" order waits for. +0x645 ("new
// local build") gives the build-up (InitFromInfo), the online RegisterNew and the build stats (0x142F22AC0, its trophy
// counters). +0x644 changes nothing else for a structure without a server id (the mod's never carry one).
// The host keeps world_anim (645: its own builds and the guest's GBUILDs complete ITS orders, as wanted). A guest mirror
// (every structure the guest creates for the host: his builds, his world's NEED / LOST, her own builds coming back) is
// 'loaded' with world_mirror_loaded=1 (the default): her copy of the order never sees the message, her stats never count.
// world_mirror_loaded=0: the guest's mirrors follow world_anim as before (W1: the build-up and printer on her screen too).
enum : int { kAnim645 = 0, kAnimBits = 1, kAnimLoaded = 2, kAnimOff = 3 };
struct CreateMode {
    bool loaded = false;    // record +0x644
    bool build_up = false;  // record +0x645 (the build-up, RegisterNew, the build stats)
    bool printer = false;   // SetLastBuilt at the given place
};
inline CreateMode CreateModeFor(int anim_mode, bool guest_mirror, bool mirror_loaded, bool want_anim, bool printer_place) noexcept {
    CreateMode m;
    if (guest_mirror && mirror_loaded) {
        m.loaded = true;
        return m;
    }
    m.loaded = anim_mode == kAnimLoaded;
    m.build_up = want_anim && anim_mode != kAnimLoaded && anim_mode != kAnimOff;
    m.printer = m.build_up && printer_place;
    return m;
}
// The game posts 'structure created' for this creation (a Player structure, +0x644 clear).
inline bool CreatedMessage(const CreateMode& m, bool player) noexcept { return player && !m.loaded; }
inline const char* CreateModeName(const CreateMode& m) noexcept { return m.loaded ? "loaded" : m.build_up ? "645" : "off"; }

// The construction messages (class vtable 0x143ECDBE8, ctor 0x143396940: +0x18 the message id, +0x1C cp+0xC0, +0x20 the
// structure's id, +0x24 its type, +0x28 an argument) posted to the game's message bus (0x1433BACF0, [0x147C0AFD8]). The ids
// appear in ds.exe's code only where they are posted (no compare): who listens (the mission graphs' build orders, the UI) is
// data-driven, so which one a "build X" order waits for is not known from the code alone.
inline constexpr std::uint32_t kMsgCreated = 0x62136E62u;     // ProcessCreationQueue: a Player structure without +0x644
inline constexpr std::uint32_t kMsgLevelStart = 0x0EF9630Cu;  // StartLevelUp (cp vt+0xC0 0x142CB5350), +0x28 = the level (a build's 0 -> 1 too)
inline constexpr std::uint32_t kMsgLevel = 0x61A2D4C3u;       // the CP update 0x142CB8790: a level-up's (or the build-up's) end
inline constexpr std::uint32_t kMsgState = 0x02A2C700u;       // the CP update: +0x28 = 0 / 1 / 2 (a removal / collapse kind)
inline const char* BuildMsgName(std::uint32_t id) noexcept {
    return id == kMsgCreated ? "structure created" : id == kMsgLevelStart ? "level-up started" : id == kMsgLevel ? "level reached" : id == kMsgState ? "state" : "other";
}
// The guest drops these messages for her mirrors (world_mirror_loaded=1): a 'loaded' mirror of a structure still building on
// the host carries his record's +0x623 (under construction), so her CP update runs the build timer and StartLevelUp too;
// without the drop her copy of a build order would see 'level-up started' / 'level reached' (run 20261204-121905). The
// structure itself is updated before the post (the CP update writes the level, calls the entity), so the drop only keeps
// the bus's listeners (her mission graphs, her build notifications) from hearing about the host's structure. Removals
// ('state') pass. The host never drops anything.
inline bool GuestDropsBuildMsg(int role, bool mirror_loaded, std::uint32_t id) noexcept {
    return role == 2 && mirror_loaded && (id == kMsgCreated || id == kMsgLevelStart || id == kMsgLevel);
}
// Which structures the message watch logs: the ones this game created in the session (a bit per Player id).
inline constexpr std::uint32_t kWatchIds = 65536;
inline int WatchSlot(std::uint32_t id) noexcept {
    return id > kPlayerIdBase && id - kPlayerIdBase - 1 < kWatchIds ? static_cast<int>(id - kPlayerIdBase - 1) : -1;
}

// ---------------------------------------------------------------- M10 leftovers (round 44: G77 pods, G79 refund / pick-up)
// The build tools a structure consumes from her equipment (the PCC commit 0x1428D8070 takes the held item after
// EnqueueInfo): a PCC for the printer structures, a ladder for category 10, a climbing anchor for category 11.
enum class Tool : std::uint8_t { none = 0, pcc = 1, ladder = 2, anchor = 3 };
inline constexpr std::uint32_t kToolPcc1 = 386219546u, kToolPcc2 = 1701756185u;
inline constexpr std::uint32_t kToolLadder = 1458972140u, kToolLadderChiral = 1575196008u;
inline constexpr std::uint32_t kToolAnchor1 = 614311663u, kToolAnchor2 = 2056166091u, kToolAnchorChiral = 1006809425u;
inline Tool ToolOf(std::uint32_t code) noexcept {
    switch (code) {
        case kToolPcc1: case kToolPcc2: return Tool::pcc;
        case kToolLadder: case kToolLadderChiral: return Tool::ladder;
        case kToolAnchor1: case kToolAnchor2: case kToolAnchorChiral: return Tool::anchor;
        default: return Tool::none;
    }
}
inline bool BuildTool(std::uint32_t code) noexcept { return ToolOf(code) != Tool::none; }
// The tool a structure of `type` takes (none for a pod or an unknown type: never built from a held tool by the mod's paths).
inline Tool ToolFor(int type) noexcept {
    if (!TypeKnown(type) || Pod(type)) return Tool::none;
    const int c = CategoryOf(type);
    return c == 10 ? Tool::ladder : c == 11 ? Tool::anchor : Tool::pcc;
}
inline bool ToolFits(int type, std::uint32_t code) noexcept {
    const Tool t = ToolFor(type);
    return t != Tool::none && ToolOf(code) == t;
}
inline const char* ToolName(Tool t) noexcept {
    return t == Tool::pcc ? "PCC" : t == Tool::ladder ? "ladder" : t == Tool::anchor ? "climbing anchor" : "none";
}
// One build-tool piece of her equipment (cargostrip::ReadSamPieces: idx is the slot index, code the NameCode).
struct Piece {
    int idx = -1;
    std::uint32_t code = 0;
};
// How many pieces of `code` a snapshot holds.
inline int CountCode(const Piece* p, std::size_t n, std::uint32_t code) noexcept {
    int c = 0;
    for (std::size_t i = 0; i < n; ++i) c += p[i].code == code ? 1 : 0;
    return c;
}
// G79 refund: the tool her build consumed. The code that fits `type` and of which `now` holds fewer pieces than `before`
// (the snapshot taken before her build). 0 when none (nothing consumed, the tool was not tracked, or two different codes
// fit and both went: ambiguous, no refund rather than the wrong one).
inline std::uint32_t FindGone(int type, const Piece* before, std::size_t nb, const Piece* now, std::size_t nn) noexcept {
    std::uint32_t found = 0;
    for (std::size_t i = 0; i < nb; ++i) {
        const std::uint32_t c = before[i].code;
        if (!ToolFits(type, c) || c == found) continue;
        if (CountCode(now, nn, c) < CountCode(before, nb, c)) {
            if (found != 0) return 0;
            found = c;
        }
    }
    return found;
}
// G79 pick-up: the piece her pick-up gained. A piece of a code fitting `type` that `now` holds more of than `before`; the
// returned piece is the last such slot of `now` (the newest: CreateAndAddBaggageToPlayer appends). idx -1 when none.
inline Piece FindNew(int type, const Piece* before, std::size_t nb, const Piece* now, std::size_t nn) noexcept {
    Piece out;
    for (std::size_t i = 0; i < nn; ++i) {
        const std::uint32_t c = now[i].code;
        if (!ToolFits(type, c)) continue;
        if (CountCode(now, nn, c) > CountCode(before, nb, c)) out = now[i];
    }
    return out;
}
// A refused build gets its tool back in her sandbox when: refunds are on, it was her real build (not a dev build: those
// consume nothing), the consumed tool is known, and this request id was not refunded before (once per request id).
inline bool RefundFor(bool enabled, bool dev, std::uint32_t code, bool already) noexcept {
    return enabled && !dev && code != 0 && BuildTool(code) && !already;
}
// G79 arbitration: both players picked up the same ladder / rope at once. The host's REM 'pickup' for a structure she had
// already asked to remove (REMREQ pickup sent, her copy gone). The host kept his item (his game gave it); she gives back the
// one her game gave, so the pick-up yields one item in total. Only with her gained piece known.
inline bool BothPickedUp(bool host_reason_pickup, bool her_remreq_sent, bool her_copy_gone) noexcept {
    return host_reason_pickup && her_remreq_sent && her_copy_gone;
}
// G77: whose is a Player pod in her census. Round 45 (review fix): hers only with POSITIVE evidence of her own launch, never
// by elimination: her binding set is not complete (a digest binds only the buckets that differed, so the host's pods in
// equal buckets of her copied world stay unbound), and a pod taken as hers by mistake is kept out of her buckets for good
// (endless re-requests, a false info-log line). Evidence of hers: her enqueue's pod branch saw the id (her launch), or the
// id was first seen in a census after this world's first snapshot and was absent from the world-load census (the copied
// save). Never hers: a pod of the world-load census, a pod bound / a mirror waiting to bind / known as the host's earlier in
// this world, or a pod whose host id is in his last digest (or ADD / REM) or whose bucket equals his last SUM's.
struct PodIn {
    int type = -1;
    bool snap_ok = false;         // a snapshot completed in this world and a census ran after its binding
    bool bound = false;           // its host id is bound in this world
    bool mirror_pending = false;  // a mirror of the host's waiting to bind
    bool host_listed = false;     // its host id is in the host's last digest / an ADD or REM of his, or its bucket equals his last SUM's
    bool his_before = false;      // judged the host's earlier in this world (stays his)
    bool launched = false;        // her enqueue's pod branch saw this id (her launch)
    bool at_load = false;         // in a census before this world's first snapshot (the copied save)
};
enum class PodWho : std::uint8_t { unknown = 0, hers = 1, his = 2 };
inline PodWho GuestPodWho(const PodIn& in) noexcept {
    if (NetOf(in.type) != 1 || !Pod(in.type)) return PodWho::unknown;  // not a Player pod: not a launch of hers
    if (in.launched) return PodWho::hers;  // her own enqueue (a host mirror never passes it): even when its id is a host id bound under a mapped id
    if (!in.snap_ok) return PodWho::unknown;
    if (in.bound || in.mirror_pending || in.host_listed || in.his_before || in.at_load) return PodWho::his;
    return PodWho::hers;  // first seen after the first snapshot, absent at load, unknown to the host
}
inline bool GuestPodIsHers(const PodIn& in) noexcept { return GuestPodWho(in) == PodWho::hers; }
inline const char* PodWhoName(PodWho w) noexcept { return w == PodWho::hers ? "hers" : w == PodWho::his ? "the host's" : "unknown"; }
// G79 printer: the host creates her structure through SetLastBuilt (the printer slot: "another structure is already being
// built" for him while it runs) when world_partner_printer=1 (the default: the queue drives the build-up); 0 (opt-in) creates
// it without the queue, and its build-up then stays at level 0 (run 20261205-081623).
inline bool PartnerPrinter(int cfg_partner_printer) noexcept { return cfg_partner_printer != 0; }

}  // namespace st::wrules
