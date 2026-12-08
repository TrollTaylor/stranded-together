// GitHub issue #2 r5 stage 1, the Scene condition resolver, game side. See cut_mirror.hpp; the byte checks behind every address
// here are story_jump.cpp's kFCond list (the collectors 0x141AF87E0 / 0x141AF7590 / 0x141AF6800 and the vtable slots that name
// them, the Scene's condition fields as the game copies and reads them 0x142404F09..0x142405045, the listener notify
// 0x1424062E0, the relation 0x14240F870 and the spawn predicate 0x14240F7E0). Read only: ReadProcessMemory, no game call.
#include "cut_mirror.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "config.hpp"
#include "coop_session.hpp"
#include "cut_follow.hpp"
#include "room_together.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "scene_rules.hpp"
#include "scene_sync.hpp"
#include "story_catalogue.hpp"
#include "story_jump.hpp"
#include "story_state.hpp"

namespace st::cutmirror {
namespace {
namespace mem = partner::mem;
namespace cat = storycat;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

constexpr std::uintptr_t kSceneArrayGlobal = 0x147BC9218;
// The condition classes (vtables; [vt+0x68] is the fact collector the byte checks tie them to) and the two fact classes
// ([vt+0x98] the listener notify).
constexpr std::uintptr_t kVtGraph = 0x143BBAB20, kVtBoolCond = 0x143BBA630, kVtIntCond = 0x143BBA958, kVtEnumCond = 0x143BBA718,
                         kVtAnd = 0x143BBA360, kVtOr = 0x143BBA538, kVtBoolFact = 0x143BBAF58, kVtIntFact = 0x143BB97E0;
// scn_private_room_instances (822c90bd-3048-b843-9196-d5807b6c5ca8), gated by the per-player ldf_scene_active_privateroom
constexpr std::uint8_t kRoomScene[16] = {0xBD, 0x90, 0x2C, 0x82, 0x48, 0x30, 0x43, 0xB8, 0x91, 0x96, 0xD5, 0x80, 0x7B, 0x6C, 0x5C, 0xA8};

struct MemReader {
    bool Q(std::uintptr_t a, std::uint64_t& v) const noexcept { return a > 0x10000 && mem::Rd(a, v); }
    bool D(std::uintptr_t a, std::int32_t& v) const noexcept { return a > 0x10000 && mem::Rd(a, v); }
    bool G(std::uintptr_t a, std::uint8_t (&g)[16]) const noexcept { return a > 0x10000 && mem::Read(a, g, 16); }
};

// the allow-list table (game thread)
struct ListEntry {
    std::uintptr_t fact = 0;
    int readers = 0;
};
ListEntry g_list[cat::kMFactCount];
ListStats g_stats;
bool g_built = false;
std::uintptr_t g_ptrs[4096];

// issue #2 r5 stage 4: the demo rows' Scenes of the last ResolveList, each with the allow-list facts its own and its ancestors'
// conditions read (a bit per index) and its ForceUnload / ForceDeactivate fact pointers (+0x370 / +0x378; compared, never followed)
constexpr int kBitWords = (cat::kMFactCount + 63) / 64;
struct DemoScene {
    std::uintptr_t scene = 0;
    int row = -1;
    std::uint64_t bits[kBitWords] = {};
    std::uintptr_t unload_fact = 0, deact_fact = 0;
};
constexpr int kDemoScenesMax = 512;
DemoScene g_ds[kDemoScenesMax];
int g_ds_n = 0;
bool BitHas(const std::uint64_t (&b)[kBitWords], int i) noexcept { return i >= 0 && i < cat::kMFactCount && (b[i >> 6] >> (i & 63)) & 1u; }
void BitSet(std::uint64_t (&b)[kBitWords], int i) noexcept {
    if (i >= 0 && i < cat::kMFactCount) b[i >> 6] |= 1ull << (i & 63);
}

// The Scene RTTI test of a pointer, by its vtable (critic: the RTTI walk of ~877 Scenes at 4 Hz is too dear; a vtable's answer
// never changes)
bool IsSceneObj(std::uintptr_t p) noexcept {
    static std::uintptr_t yes[32], no[64];
    static int ny = 0, nn = 0;
    std::uint64_t vt = 0;
    if (!mem::Rd(p, vt) || !vt) return false;
    for (int i = 0; i < ny; ++i)
        if (yes[i] == vt) return true;
    for (int i = 0; i < nn; ++i)
        if (no[i] == vt) return false;
    const bool is = mem::DerivesFrom(mem::RttiOf(p), "Scene");
    if (is && ny < 32) yes[ny++] = vt;
    else if (!is && nn < 64) no[nn++] = vt;
    return is;
}

std::uint64_t ArrayHash(int* n_out) {
    std::int32_t state = 0;
    const int n = ReadArray(g_ptrs, 4096, &state);
    if (n_out) *n_out = n;
    return n < 0 ? 0 : SceneArrayHash(state, g_ptrs, n);
}
}  // namespace

WalkVt Vtables() noexcept {
    WalkVt v;
    v.graph = A(kVtGraph);
    v.bcond = A(kVtBoolCond);
    v.icond = A(kVtIntCond);
    v.econd = A(kVtEnumCond);
    v.andc = A(kVtAnd);
    v.orc = A(kVtOr);
    v.bfact = A(kVtBoolFact);
    v.ifact = A(kVtIntFact);
    return v;
}

int ReadArray(std::uintptr_t* out, int cap, std::int32_t* state) noexcept {
    const std::uintptr_t holder = mem::Q(A(kSceneArrayGlobal));
    std::int32_t n = 0, st = 0;
    const std::uintptr_t data = holder ? mem::Q(holder + 0x28) : 0;
    if (!holder || !mem::Rd(holder + 0x20, n) || n < 0 || n > 4096 || (n && !data)) return -1;
    mem::Rd(holder + 8, st);
    if (state) *state = st;
    static std::uintptr_t raw[4096], last_raw[4096], last_out[4096];
    static int last_n = -1, last_k = 0;
    static std::uint32_t last_world = 0;
    if (n && !mem::Read(data, raw, 8ull * static_cast<std::size_t>(n))) return -1;
    // issue #2 r5 stage 4: the same raw pointers in the same world are the same Scenes (the mirror reads the array at 4 Hz)
    const std::uint32_t world = coop::LocalWorldSerial();
    if (n != last_n || world != last_world || (n && std::memcmp(raw, last_raw, 8ull * static_cast<std::size_t>(n)) != 0)) {
        last_k = 0;
        for (int i = 0; i < n; ++i)
            if (raw[i] && IsSceneObj(raw[i])) last_out[last_k++] = raw[i];
        if (n) std::memcpy(last_raw, raw, 8ull * static_cast<std::size_t>(n));
        last_n = n;
        last_world = world;
    }
    const int k = last_k < cap ? last_k : cap;
    if (k > 0) std::memcpy(out, last_out, 8ull * static_cast<std::size_t>(k));
    return k;
}

bool ReadFields(std::uintptr_t scene, SceneFields* out) noexcept {
    static std::uint8_t raw[kScBytes];
    if (!scene || !mem::Read(scene + kScFrom, raw, sizeof(raw))) return false;
    *out = ParseScene(scene, raw);
    return true;
}

void WalkScene(const SceneFields& s, CondWalk (&out)[3]) noexcept {
    const WalkVt vt = Vtables();
    MemReader rd;
    for (CondWalk& w : out) w = CondWalk{};
    WalkCondition(rd, s.stream_cond, vt, out[0]);
    WalkCondition(rd, s.inst_cond, vt, out[1]);
    WalkCondition(rd, s.res_cond, vt, out[2]);
}

bool FactLive(std::uintptr_t fact, const std::uint8_t (&guid)[16], int kind) noexcept {
    if (!fact) return false;
    std::uint64_t vt = 0;
    std::uint8_t g[16] = {};
    if (!mem::Rd(fact, vt) || vt != A(kind == kFactInt ? kVtIntFact : kVtBoolFact)) return false;
    return mem::Read(fact + 8, g, 16) && std::memcmp(g, guid, 16) == 0;
}

bool ResolveList(ListStats* st, bool force) noexcept {
    int n = 0;
    const std::uint64_t hash = ArrayHash(&n);
    if (n < 0) {
        g_built = false;
        for (ListEntry& e : g_list) e = ListEntry{};
        g_ds_n = 0;
        if (st) *st = ListStats{};
        return false;
    }
    const std::uint32_t world = coop::LocalWorldSerial();
    if (!force && g_built && g_stats.world == world && g_stats.hash == hash) {
        g_stats.fresh = false;
        if (st) *st = g_stats;
        return true;
    }
    for (ListEntry& e : g_list) e = ListEntry{};
    // issue #2 r5 stage 4: per Scene of the array, the listed facts its own conditions read, its parent and its force facts
    struct SceneBits {
        std::uintptr_t scene = 0, parent = 0, unload_fact = 0, deact_fact = 0;
        int row = -1;
        std::uint64_t bits[kBitWords] = {};
    };
    static SceneBits sb[4096];
    static std::uintptr_t order[4096];  // the array's Scenes sorted (the ancestor lookup bisects)
    static int order_i[4096];
    g_ds_n = 0;
    ListStats s;
    s.world = world;
    s.hash = hash;
    s.fresh = true;
    // the distinct facts seen (a fact read by many Scenes counts once in s.facts)
    static std::uintptr_t seen[8192];
    int nseen = 0;
    for (int i = 0; i < n; ++i) {
        sb[i] = SceneBits{};
        sb[i].scene = g_ptrs[i];
        SceneFields f;
        if (!ReadFields(g_ptrs[i], &f)) continue;
        sb[i].parent = f.parent;
        sb[i].unload_fact = f.unload_fact;
        sb[i].deact_fact = f.deact_fact;
        sb[i].row = cat::FindDemo(f.guid);
        ++s.scenes;
        CondWalk w[3];
        WalkScene(f, w);
        s.conds += (f.stream_cond ? 1 : 0) + (f.inst_cond ? 1 : 0) + (f.res_cond ? 1 : 0);
        int listed_here[64];
        int nl = 0;
        for (const CondWalk& c : w) {
            s.graphs += c.graphs;
            s.unknown += c.unknown;
            s.capped += c.capped;
            s.unread += c.unread;
            for (int k = 0; k < c.n; ++k) {
                const CondFact& cf = c.f[k];
                bool dup = false;
                for (int j = 0; j < nseen && !dup; ++j) dup = seen[j] == cf.fact;
                if (!dup && nseen < 8192) {
                    seen[nseen++] = cf.fact;
                    ++s.facts;
                }
                const int idx = cat::FindMFact(cf.guid);
                if (idx < 0 || cat::kMirrorFacts[idx].kind != cf.kind) continue;
                if (!dup) ++s.listed;
                if (!g_list[idx].fact) g_list[idx].fact = cf.fact;
                BitSet(sb[i].bits, idx);
                bool counted = false;  // one reader count per Scene
                for (int j = 0; j < nl && !counted; ++j) counted = listed_here[j] == idx;
                if (!counted && nl < 64) {
                    listed_here[nl++] = idx;
                    ++g_list[idx].readers;
                }
            }
        }
    }
    for (const ListEntry& e : g_list) s.resolved += e.fact ? 1 : 0;
    // the demo rows' Scenes: their own bits and every ancestor's (an ancestor's fact deactivates the row's Scene too)
    for (int i = 0; i < n; ++i) order_i[i] = i;
    std::sort(order_i, order_i + n, [](int a, int b) { return g_ptrs[a] < g_ptrs[b]; });
    for (int i = 0; i < n; ++i) order[i] = g_ptrs[order_i[i]];
    auto find = [n](std::uintptr_t p) -> int {
        const std::uintptr_t* e = std::lower_bound(order, order + n, p);
        return e != order + n && *e == p ? order_i[e - order] : -1;
    };
    for (int i = 0; i < n && g_ds_n < kDemoScenesMax; ++i) {
        if (sb[i].row < 0) continue;
        DemoScene& d = g_ds[g_ds_n++];
        d = DemoScene{};
        d.scene = sb[i].scene;
        d.row = sb[i].row;
        d.unload_fact = sb[i].unload_fact;
        d.deact_fact = sb[i].deact_fact;
        int at = i;
        for (int depth = 0; at >= 0 && depth <= kForceChainMax; ++depth) {
            for (int w = 0; w < kBitWords; ++w) d.bits[w] |= sb[at].bits[w];
            at = sb[at].parent ? find(sb[at].parent) : -1;
        }
    }
    g_stats = s;
    g_built = true;
    if (st) *st = s;
    return true;
}

std::uintptr_t ListedFact(int idx) noexcept {
    const cat::MFactRow* m = cat::MFact(idx);
    if (!m || !g_built) return 0;
    const std::uintptr_t f = g_list[idx].fact;
    return f && FactLive(f, m->guid, m->kind) ? f : 0;
}
int ListedReaders(int idx) noexcept { return idx >= 0 && idx < cat::kMFactCount && g_built ? g_list[idx].readers : 0; }

int ScenesOfGuid(const std::uint8_t (&guid)[16], std::uintptr_t* out, int cap) noexcept {
    int n = 0;
    ArrayHash(&n);
    int k = 0;
    for (int i = 0; i < n && k < cap; ++i) {
        std::uint8_t g[16] = {};
        if (mem::Read(g_ptrs[i] + kScGuid, g, 16) && std::memcmp(g, guid, 16) == 0) out[k++] = g_ptrs[i];
    }
    return k;
}

bool InArray(std::uintptr_t scene) noexcept {
    if (!scene) return false;
    int n = 0;
    ArrayHash(&n);
    for (int i = 0; i < n; ++i)
        if (g_ptrs[i] == scene) return true;
    return false;
}

bool IsRoomScene(const std::uint8_t (&guid)[16]) noexcept { return std::memcmp(guid, kRoomScene, 16) == 0; }

int ReadChain(const SceneFields& s, ForceAncestor* out, int cap, bool* complete) noexcept {
    int n = 0;
    ArrayHash(&n);
    auto member = [n](std::uintptr_t p) {
        for (int i = 0; i < n; ++i)
            if (g_ptrs[i] == p) return true;
        return false;
    };
    int k = 0;
    std::uintptr_t p = s.parent;
    bool done = p == 0;
    while (p && k < cap) {
        ForceAncestor& a = out[k];
        a = ForceAncestor{};
        a.in_array = member(p);
        if (!a.in_array || !ReadFields(p, &a.f)) {
            a.in_array = false;
            a.f.scene = p;
            ++k;
            break;  // never read further than a pointer that is not the array's
        }
        a.room = IsRoomScene(a.f.guid);
        ++k;
        p = a.f.parent;
        done = p == 0;
    }
    if (complete) *complete = done;
    return k;
}

namespace {
bool Member(std::uintptr_t p, int n) {
    for (int i = 0; i < n; ++i)
        if (g_ptrs[i] == p) return true;
    return false;
}
int FlipsIn(const SceneFields& parent, std::uintptr_t skip, ForceFlip* out, int cap, int depth, int n) {
    if (depth <= 0 || parent.child_n <= 0 || parent.child_n > 256 || !parent.children) return 0;
    static std::uintptr_t kids[8][256];
    std::uintptr_t* list = kids[depth & 7];
    if (!mem::Read(parent.children, list, 8ull * static_cast<std::size_t>(parent.child_n))) return 0;
    const int nk = parent.child_n;
    int k = 0;
    for (int i = 0; i < nk && k < cap; ++i) {
        const std::uintptr_t c = list[i];
        if (!c || c == skip || !Member(c, n)) continue;  // never read a child that is not the array's
        SceneFields f;
        if (!ReadFields(c, &f) || !WouldFlip(f)) continue;
        ForceFlip& x = out[k++];
        x = ForceFlip{};
        std::memcpy(x.guid, f.guid, 16);
        x.row = cat::FindDemo(f.guid);
        // review fix (r5 finding 3): an uncatalogued Scene that starts its own content on activation (+0x208 AutoStart) may hold a
        // network that starts itself: unreviewed, so the override refuses it (SceneForceGate)
        x.self_net = x.row < 0 && f.autostart != 0;
        if (k < cap) k += FlipsIn(f, 0, out + k, cap - k, depth - 1, n);
    }
    return k;
}
}  // namespace

int PredictFlips(const SceneFields& parent, std::uintptr_t skip, ForceFlip* out, int cap, int depth) noexcept {
    int n = 0;
    ArrayHash(&n);
    if (depth > 4) depth = 4;
    return n > 0 ? FlipsIn(parent, skip, out, cap, depth, n) : 0;
}


// ================================================================ issue #2 r5 stage 4: the fact mirror (game thread)
namespace {
namespace R = scenerules;
static_assert(cat::kMFactCount <= R::kFactsPageBools, "the allow-list fits one FACTS page");

struct MCfg {
    bool on = false;    // cut_mirror 1 / 2, host_save=1, cutscene_sync=1, a host or a guest
    int role = 0;       // 1 host, 2 guest
    int mode = kMirrorOff;
    int hz = kMirrorHzDefault;
    bool flags = true, ints = true, success = false;
    bool dead = false;  // a get / set faulted: off for the session
    bool grow_req = false;  // issue #2 r5 stage 6 (cut_follow_area_s > 0): FACTREQ again whenever her scene array grows
} g_mc;

struct Val {
    bool known = false;
    std::int32_t v = 0;
};

// the host (read only)
struct HostSide {
    Val cur[cat::kMFactCount];
    bool polled = false, dirty = false, req = false, peer_was = false;
    double next_poll = 0, next_send = 0, next_resolve = 0;
    std::uint32_t sends = 0;
    char gate[200] = {};
} g_h;

// the guest
struct HisCut {  // his cut of a demo row (his CUTPLAN, or his CUT's root): running, or its end (local clock)
    std::uint32_t cut_no = 0;
    bool live = false;
    bool rooted = false;  // his CUT's root named this row (a cut runs on into the next demo: cs00_s00200 -> cs00_s00220 in one cut)
    double seen_ms = 0, end_ms = 0;
};
struct GuestSide {
    Val his[cat::kMFactCount];
    bool have_bools = false, crc_bad = false, told_first = false;
    double his_rx_ms = 0;
    bool eval_now = false;
    bool stale = false;  // review fix (r5 finding 6): the gate was shut for a passing reason: out[] is not this world's yet
    double next_eval = 0, next_resolve = 0;
    std::uint32_t resolve_world = 0;
    int resolved = -1;
    MirrorFactOut out[cat::kMFactCount];
    bool defer_follow[cat::kMFactCount] = {};  // deferred because its own row is followed here (it waits on that row, not for it)
    // the once-per-change logs
    MirrorAct log_act[cat::kMFactCount] = {};
    const char* log_why[cat::kMFactCount] = {};
    std::int32_t log_his[cat::kMFactCount] = {}, log_her[cat::kMFactCount] = {};
    double applied_ms[cat::kMFactCount] = {};
    std::int32_t applied_to[cat::kMFactCount] = {};
    int retries[cat::kMFactCount] = {};  // sets that did not read back (the game put it back): 3 at most per value
    double last_apply_ms = -1, hard_ms = -1;
    // FACTREQ
    bool req_done = false;
    std::uint32_t req_world = 0;
    std::uint16_t req_area = 0xFFFF;
    double req_next = 0;
    int scenes = 0, req_scenes = 0;  // issue #2 r5 stage 6: her scene array's Scenes at the last resolve / at the last FACTREQ
    // the gate's last reason
    char gate[200] = {};
    double gate_ms = 0;
    HisCut cuts[cat::kDemoCount];
    double busy_ms[cat::kDemoCount] = {};  // a row's Scene / network / follow last seen busy here
    // LogSceneFields 0.5 s after a set
    int after_rows[4] = {};
    int after_n = 0;
    double after_ms = 0;
} g_g;

// one tick's network states (storyjump::RowNetState reads the registry: once per row per tick)
std::uint32_t g_tick = 0;
std::int8_t g_net[cat::kDemoCount] = {};
std::uint32_t g_net_tick[cat::kDemoCount] = {};
int NetState(int row) noexcept {
    if (row < 0 || row >= cat::kDemoCount) return 0;
    if (g_net_tick[row] != g_tick) {
        g_net[row] = static_cast<std::int8_t>(storyjump::RowNetState(row));
        g_net_tick[row] = g_tick;
    }
    return g_net[row];
}

void ResetGuestFacts() noexcept {
    for (int i = 0; i < cat::kMFactCount; ++i) {
        g_g.his[i] = Val{};
        g_g.out[i] = MirrorFactOut{};
        g_g.defer_follow[i] = false;
        g_g.log_act[i] = MirrorAct::none;
        g_g.log_why[i] = nullptr;
        g_g.applied_ms[i] = -1;
        g_g.retries[i] = 0;
    }
    g_g.have_bools = false;
    g_g.stale = false;
    g_g.crc_bad = false;
    g_g.told_first = false;
    g_g.req_done = false;
    g_g.req_next = 0;
}

const char* RowNameOf(int row) noexcept {
    const cat::DemoRow* d = cat::Demo(row);
    return d ? d->name : "?";
}

// "read by row 18 cs02_s01300, row 40 cs50_s01010; owner rows 17 ..., 58 ..." (the catalogue's tables)
void RowsText(int idx, char* out, std::size_t cap, double now, bool owner_end) noexcept {
    std::size_t at = 0;
    auto put = [&](const char* fmt, auto... a) {
        if (at < cap) {
            const int w = std::snprintf(out + at, cap - at, fmt, a...);
            if (w > 0) at += static_cast<std::size_t>(w) < cap - at ? static_cast<std::size_t>(w) : cap - at - 1;
        }
    };
    out[0] = 0;
    int nr = 0;
    for (int i = 0; i < cat::kMFactReaderCount; ++i) {
        if (cat::kMFactReaders[i].fact != idx) continue;
        if (nr < 6) put("%s row %d %s", nr ? "," : "read by", cat::kMFactReaders[i].row, RowNameOf(cat::kMFactReaders[i].row));
        ++nr;
    }
    if (nr > 6) put(" and %d more", nr - 6);
    if (!nr) put("read by no catalogued row");
    int no = 0;
    for (int i = 0; i < cat::kMFactOwnerCount; ++i) {
        if (cat::kMFactOwners[i].fact != idx) continue;
        const int r = cat::kMFactOwners[i].row;
        put("%s row %d %s", no ? "," : "; owner", r, RowNameOf(r));
        if (owner_end && r >= 0 && r < cat::kDemoCount) {
            const HisCut& c = g_g.cuts[r];
            if (c.end_ms > 0) put(" (the host's cut ended %.1f s ago)", (now - c.end_ms) / 1000.0);
            else if (!c.live) put(" (not played by the host this session)");
        }
        ++no;
    }
}

int MissionHere(int m) noexcept {
    if (m <= 0) return -1;
    const storyrules::Summary s = story::GetSummary();
    return R::MissionInProgress(m, s.valid, s.progress_id, s.progress_count, storyrules::Summary::kMaxProgress);
}

// a demo row's Scene (or its network, or its follow) is busy here; "ends + 5 s" (critic C14)
bool SceneBusy(const DemoScene& d, double now) noexcept {
    bool b = cutfollow::RowFollowBusy(d.row, now) || NetState(d.row) == 2;
    if (!b) {
        std::uint8_t g[16] = {}, c = 0;
        const cat::DemoRow* r = cat::Demo(d.row);
        b = r && mem::Read(d.scene + kScGuid, g, 16) && std::memcmp(g, r->guid, 16) == 0 && mem::Rd(d.scene + kScContent, c) && c == 1;
    }
    if (d.row < 0 || d.row >= cat::kDemoCount) return b;
    if (b) g_g.busy_ms[d.row] = now;
    return b || (g_g.busy_ms[d.row] > 0 && now - g_g.busy_ms[d.row] < kMirrorFollowTailMs);
}
bool ReaderBusy(int idx, double now) noexcept {
    for (int i = 0; i < cat::kMFactReaderCount; ++i)
        if (cat::kMFactReaders[i].fact == idx && cutfollow::RowFollowBusy(cat::kMFactReaders[i].row, now)) return true;
    for (int i = 0; i < g_ds_n; ++i)
        if (BitHas(g_ds[i].bits, idx) && SceneBusy(g_ds[i], now)) return true;
    return false;
}
bool ForceBusy(int idx, double now) noexcept {
    const std::uintptr_t f = g_built ? g_list[idx].fact : 0;
    if (!f) return false;
    for (int i = 0; i < g_ds_n; ++i)
        if ((g_ds[i].unload_fact == f || g_ds[i].deact_fact == f) && SceneBusy(g_ds[i], now)) return true;
    return false;
}

// ---------------------------------------------------------------- the host
const char* HostGate() noexcept {
    if (g_mc.dead) return "a fact get faulted this session";
    if (!storyjump::MirrorCallsOk(false)) return "the fact get is off (a byte check)";
    if (!coop::WorldReady(nullptr)) return "not in the world";
    if (const char* w = storyjump::MirrorWorldGate()) return w;
    return nullptr;
}
bool HostPoll(double now) noexcept {
    const char* why = HostGate();
    if (why) {
        if (std::strncmp(g_h.gate, why, 60) != 0) {
            std::snprintf(g_h.gate, sizeof(g_h.gate), "%s", why);
            Log("[scene] cut mirror: your facts are not read now (%s)", why);
        }
        return false;
    }
    if (g_h.gate[0]) {
        g_h.gate[0] = 0;
        Log("[scene] cut mirror: your facts are read again");
    }
    if (now >= g_h.next_resolve) {
        ResolveList(nullptr);
        g_h.next_resolve = now + 1000;
    }
    int changed = 0, logged = 0;
    for (int i = 0; i < cat::kMFactCount; ++i) {
        std::int32_t v = 0;
        const int r = storyjump::MirrorGet(i, &v);
        if (r == -1) {
            g_mc.dead = true;
            Log("[scene] cut mirror: a fact get FAULTED (%s): the mirror is off for this session", cat::kMirrorFacts[i].name);
            return false;
        }
        Val n;
        n.known = r == 1;
        n.v = n.known ? v : 0;
        Val& c = g_h.cur[i];
        if (n.known == c.known && n.v == c.v) continue;
        if (g_h.polled && n.known && c.known && logged < 12) {
            ++logged;
            Log("[scene] cut mirror: your %s %d -> %d", cat::kMirrorFacts[i].name, c.v, n.v);
        }
        c = n;
        ++changed;
    }
    if (changed) g_h.dirty = true;
    g_h.polled = true;
    return true;
}
void HostSend(double now, const char* why) noexcept {
    R::FactsMsg b, in;
    b.crc = in.crc = cat::kMirrorListCrc;
    b.kind = 0;
    in.kind = 1;
    int known = 0;
    for (int i = 0; i < cat::kMFactCount; ++i) {
        const Val& c = g_h.cur[i];
        known += c.known ? 1 : 0;
        if (cat::kMirrorFacts[i].kind == cat::kMFactBool) R::FactsSetBool(b, i, c.known ? (c.v ? R::kFactTrue : R::kFactFalse) : R::kFactUnknown);
        else if (c.known && in.n < R::kFactsIntsMax) {
            in.idx[in.n] = static_cast<std::uint16_t>(i);
            in.val[in.n] = c.v;
            ++in.n;
        }
    }
    const char* w = nullptr;
    bool ok = scene::SendFacts(b, &w);
    if (ok && in.n) ok = scene::SendFacts(in, &w);
    g_h.next_send = now + kMirrorResendMs;
    if (!ok) {
        Log("[scene] cut mirror: FACTS not sent (%s): %s", why, w ? w : "?");
        return;
    }
    ++g_h.sends;
    g_h.dirty = g_h.req = false;
    const bool quiet = std::strcmp(why, "a change") == 0 || std::strcmp(why, "every 2 s") == 0;
    if (g_h.sends == 1 || !quiet) Log("[scene] cut mirror: FACTS sent (%s; %d of %d facts known in your world)", why, known, cat::kMFactCount);
}
void HostTick(double now) noexcept {
    const bool peer = scene::PeerTakesFacts();
    const bool rise = peer && !g_h.peer_was;
    g_h.peer_was = peer;
    // review fix (r5 finding 9): no partner that takes FACTS: none of his facts is read (MirrorFlush checks the same first)
    if (!peer) return;
    if (now < g_h.next_poll && !g_h.req && !rise) return;
    g_h.next_poll = now + 1000.0 / g_mc.hz;
    if (!HostPoll(now)) return;
    const char* why = rise ? "the guest takes FACTS" : g_h.req ? "the guest's FACTREQ" : g_h.dirty ? "a change" : now >= g_h.next_send ? "every 2 s" : nullptr;
    if (why) HostSend(now, why);
}

// ---------------------------------------------------------------- the guest
void HisCutTick(const scene::CutSync& cs, double now) noexcept {
    int cur = -1;  // the row his CUT's root names now
    if (cs.partner_cut) {
        const cat::RootRow* r = cat::Root(cat::FindRoot(cs.partner_guid));
        if (r && r->row >= 0 && r->row < cat::kDemoCount) {
            cur = r->row;
            HisCut& c = g_g.cuts[cur];
            c.cut_no = cs.partner_cut_no;
            c.live = true;
            c.rooted = true;
            c.seen_ms = now;
            c.end_ms = 0;
        }
    }
    for (int i = 0; i < cat::kDemoCount; ++i) {
        HisCut& c = g_g.cuts[i];
        if (!c.live || i == cur) continue;
        if (cs.partner_cut && cs.partner_cut_no == c.cut_no && !(c.rooted && cur >= 0)) {
            c.seen_ms = now;  // his cut goes on (a planned row whose root has not come yet)
            continue;
        }
        if (c.rooted && cur >= 0 && cs.partner_cut_no == c.cut_no) {  // the same cut ran on into another row's demo: this row's is over
            c.live = false;
            c.end_ms = now;
            continue;
        }
        if (now - c.seen_ms < 1500) continue;  // his CUT's latency (a plan arrives before his cut's CUT)
        c.live = false;
        c.end_ms = now;
    }
}
void GuestReq(const scene::CutSync& cs, double now) noexcept {
    if (!scene::PeerTakesFacts() || !coop::WorldReady(nullptr) || now < g_g.req_next) return;
    const std::uint32_t world = coop::LocalWorldSerial();
    const char* why = !g_g.req_done ? "the host takes FACTREQ" : world != g_g.req_world ? "a new world here" : cs.area != g_g.req_area ? "an area change" : nullptr;
    // issue #2 r5 stage 6 (cut_follow_area_s): her scene array grew (an arrival streams Scenes in): his snapshot again, evaluated at once
    char grew[80] = {};
    if (!why && g_mc.grow_req && g_g.req_scenes > 0 && g_g.scenes > g_g.req_scenes) {
        std::snprintf(grew, sizeof(grew), "her scene array grew: %d -> %d Scenes", g_g.req_scenes, g_g.scenes);
        why = grew;
        g_g.eval_now = true;
    }
    if (!why) return;
    const char* w = nullptr;
    g_g.req_next = now + 1000;
    if (!scene::SendFactReq(cat::kMirrorListCrc, &w)) {
        Log("[scene] cut mirror: FACTREQ not sent (%s): %s", why, w ? w : "?");
        return;
    }
    g_g.req_done = true;
    g_g.req_world = world;
    g_g.req_area = cs.area;
    g_g.req_scenes = grew[0] ? g_g.scenes : 0;  // else the next resolve here sets it
    Log("[scene] cut mirror: FACTREQ sent (%s)", why);
}
void GateLog(const char* why, double now) noexcept {
    if (!why) {
        if (g_g.gate[0]) {
            g_g.gate[0] = 0;
            Log("[scene] cut mirror: applying the host's facts (%s)", g_mc.mode == kMirrorApply ? "cut_mirror=2" : "cut_mirror=1: log only");
        }
        return;
    }
    if (std::strncmp(g_g.gate, why, 40) == 0 || (g_g.gate[0] && now - g_g.gate_ms < 5000)) return;
    std::snprintf(g_g.gate, sizeof(g_g.gate), "%s", why);
    g_g.gate_ms = now;
    Log("[scene] cut mirror: not applying now (%s)", why);
}
void Note(int i, MirrorAct act, const char* why, std::int32_t his, std::int32_t her, double now) noexcept {
    if (act == g_g.log_act[i] && why == g_g.log_why[i] && his == g_g.log_his[i] && her == g_g.log_her[i]) return;
    g_g.log_act[i] = act, g_g.log_why[i] = why, g_g.log_his[i] = his, g_g.log_her[i] = her;
    if (act == MirrorAct::none) return;
    char rows[420];
    RowsText(i, rows, sizeof(rows), now, cat::kMirrorFacts[i].cls == kMClsF);
    const char* name = cat::kMirrorFacts[i].name;
    if (act == MirrorAct::set) {
        if (g_mc.mode != kMirrorApply) Log("[scene] cut mirror: would set %s %d -> %d (%s; cut_mirror=1: log only)", name, her, his, rows);
        return;
    }
    Log("[scene] cut mirror: %s %s (hers %d, the host's %d): %s (%s)", act == MirrorAct::defer ? "deferred" : "not set", name, her, his, why, rows);
}
void AfterLogs(double now) noexcept {
    if (!g_g.after_n || now < g_g.after_ms) return;
    for (int k = 0; k < g_g.after_n; ++k) storyjump::LogSceneFields(g_g.after_rows[k], "cut mirror after");
    g_g.after_n = 0;
}
void GuestEval(double now) noexcept {
    // the cheap gate first (no game call)
    MirrorGateIn gin;
    gin.mode = g_mc.mode;
    gin.guest = coop::Active() && coop::SessionRole() == 2;
    gin.calls_ok = !g_mc.dead && storyjump::MirrorCallsOk(false);
    gin.have_his = g_g.have_bools;
    gin.crc_ok = !g_g.crc_bad;
    gin.in_world = coop::WorldReady(nullptr);
    gin.world = gin.in_world ? storyjump::MirrorWorldGate() : nullptr;
    gin.area_change = storyjump::FollowBusy();
    gin.host_save_coming = coop::HostSaveIncoming() != nullptr;
    const char* gw = MirrorGate(gin);
    GateLog(gw, now);
    if (gw) {
        for (MirrorFactOut& o : g_g.out) o = MirrorFactOut{};
        // review fix (r5 finding 6): shut for a passing reason: a row's "nothing pending" is not known until it opens, the
        // allow-list is resolved again then and the gate is looked at again soon
        g_g.stale = MirrorGateStale(gin);
        if (g_g.stale) g_g.next_resolve = 0;
        return;
    }
    const std::uint32_t world = coop::LocalWorldSerial();
    if (now >= g_g.next_resolve || world != g_g.resolve_world) {
        ListStats st;
        if (!ResolveList(&st)) return;
        g_g.next_resolve = now + 1000;
        g_g.resolve_world = world;
        // issue #2 r5 stage 6: the count FACTREQ compares (a new world or area starts it over from its first resolve)
        if (g_g.req_world != world || g_g.req_area != scene::GetCutSync().area) g_g.req_scenes = 0;
        else if (g_g.req_scenes == 0) g_g.req_scenes = st.scenes;
        g_g.scenes = st.scenes;
        if (st.resolved != g_g.resolved) {
            g_g.resolved = st.resolved;
            Log("[scene] cut mirror: %d of %d allow-listed facts resolved in this world (%d Scenes, %d demo row Scenes)", st.resolved, cat::kMFactCount, st.scenes, g_ds_n);
        }
    }
    const bool ints_ok = storyjump::MirrorCallsOk(true);
    for (int i = 0; i < cat::kMFactCount; ++i) {
        const cat::MFactRow& f = cat::kMirrorFacts[i];
        MirrorFactIn in;
        in.cls = f.cls;
        in.rising_only = f.rising != 0;
        in.his_known = g_g.his[i].known;
        in.his = g_g.his[i].v;
        std::int32_t her = 0;
        const int r = in.his_known && (f.kind == cat::kMFactBool || ints_ok) ? storyjump::MirrorGet(i, &her) : 0;
        if (r == -1) {
            g_mc.dead = true;
            Log("[scene] cut mirror: a fact get FAULTED (%s): the mirror is off for this session", f.name);
            return;
        }
        in.her_known = r == 1;
        in.her = her;
        g_g.defer_follow[i] = false;
        if (in.his_known && in.her_known && in.his != in.her) {
            in.flags_on = g_mc.flags;
            in.ints_on = g_mc.ints;
            in.success = f.cls != kMClsC && MirrorSuccessFact(f.name);
            in.success_mission = in.success ? MissionHere(MirrorFactMission(f.name)) : -1;
            in.allow_success = g_mc.success;
            const bool rising = in.his > in.her;
            for (int k = 0; k < cat::kMFactOwnerCount; ++k) {
                if (cat::kMFactOwners[k].fact != i) continue;
                const int row = cat::kMFactOwners[k].row;
                in.owner_followed = in.owner_followed || cutfollow::RowFollowBusy(row, now);
                in.owner_room = in.owner_room || roomtogether::OwnerHeld(row, now);  // GitHub issue #2 extra D1
                if (f.cls != kMClsF || !rising || row < 0 || row >= cat::kDemoCount) continue;
                in.owner_net_running = in.owner_net_running || NetState(row) == 2;
                const HisCut& c = g_g.cuts[row];
                in.owner_cut_live = in.owner_cut_live || c.live;
                if (c.end_ms > 0) {
                    const double ago = now - c.end_ms;
                    if (in.owner_cut_end_ago_ms < 0 || ago < in.owner_cut_end_ago_ms) in.owner_cut_end_ago_ms = ago;
                }
            }
            // review fix (r5 finding 4): the registry walks only when the decision can reach them (MirrorBusyNeeded)
            const int busy = MirrorBusyNeeded(in);
            if (busy == 1) in.reader_busy = ReaderBusy(i, now);
            else if (busy == 2) in.force_busy = ForceBusy(i, now);
        }
        MirrorFactOut o = MirrorFactDecide(in);
        if (o.act == MirrorAct::set && g_g.applied_ms[i] >= 0 && g_g.applied_to[i] == in.his) {
            // set already: it did not read back yet (3 s), or the game keeps putting it back (3 tries)
            if (now - g_g.applied_ms[i] < 3000) o = MirrorFactOut{MirrorAct::none, "set: it reads back soon", false};
            else if (g_g.retries[i] >= 3) o = MirrorFactOut{MirrorAct::refuse, "set 3 times: the game puts it back here", false};
            else ++g_g.retries[i];
        } else if (o.act == MirrorAct::none) {
            g_g.retries[i] = 0;
        }
        g_g.out[i] = o;
        g_g.defer_follow[i] = o.act == MirrorAct::defer && in.owner_followed;
        if (o.act == MirrorAct::defer && o.hard) g_g.hard_ms = now;
        Note(i, o.act, o.why, in.his, in.her, now);
    }
    g_g.stale = false;  // review fix (r5 finding 6): every decision is this world's again
    if (g_mc.mode != kMirrorApply) return;
    int pick[kMirrorSetsPerTick];
    const int np = MirrorPick(g_g.out, cat::kMFactCount, pick);
    if (!np) return;
    // the reader rows' Scene fields before the sets, and 0.5 s after
    int rows[4], nrows = 0;
    for (int k = 0; k < np && nrows < 4; ++k)
        for (int j = 0; j < cat::kMFactReaderCount && nrows < 4; ++j) {
            if (cat::kMFactReaders[j].fact != pick[k]) continue;
            bool dup = false;
            for (int q = 0; q < nrows && !dup; ++q) dup = rows[q] == cat::kMFactReaders[j].row;
            if (!dup) rows[nrows++] = cat::kMFactReaders[j].row;
        }
    for (int q = 0; q < nrows; ++q) storyjump::LogSceneFields(rows[q], "cut mirror before");
    for (int k = 0; k < np; ++k) {
        const int i = pick[k];
        const cat::MFactRow& f = cat::kMirrorFacts[i];
        const std::int32_t from = g_g.log_her[i], to = g_g.his[i].v;
        const int r = storyjump::MirrorSet(i, to);
        char rt[420];
        RowsText(i, rt, sizeof(rt), now, f.cls == kMClsF);
        if (r == -1) {
            g_mc.dead = true;
            Log("[scene] cut mirror: the set of %s FAULTED: the mirror is off for this session (the FactDatabase may be locked: restart the game)", f.name);
            return;
        }
        if (r != 1) {
            Log("[scene] cut mirror: %s not set (%s)", f.name, r == 0 ? "its fact is not resolved here any more" : "the fact set is off");
            continue;
        }
        g_g.applied_ms[i] = now;
        g_g.applied_to[i] = to;
        g_g.last_apply_ms = now;
        if (g_g.out[i].hard) g_g.hard_ms = now;
        g_g.out[i] = MirrorFactOut{};  // set: nothing pending for it until the next evaluation reads it again
        Log("[scene] cut mirror: applied %s %d -> %d [%s] (%s)%s%s", f.name, from, to, cat::MFactClassName(f.cls), rt, g_g.log_why[i] && *g_g.log_why[i] ? ": " : "",
            g_g.log_why[i] ? g_g.log_why[i] : "");
    }
    for (int q = 0; q < nrows; ++q) g_g.after_rows[q] = rows[q];
    g_g.after_n = nrows;
    g_g.after_ms = now + 500;
}
void GuestTick(double now) noexcept {
    const scene::CutSync cs = scene::GetCutSync();
    HisCutTick(cs, now);
    GuestReq(cs, now);
    AfterLogs(now);
    if (now < g_g.next_eval && !g_g.eval_now) return;
    g_g.next_eval = now + 1000.0 / g_mc.hz;
    g_g.eval_now = false;
    GuestEval(now);
    if (g_g.stale) g_g.next_eval = now + kMirrorStaleRetryMs;  // review fix (r5 finding 6): the shut gate looked at again soon
}
}  // namespace

void MirrorInstall(const Config& cfg) noexcept {
    g_mc = MCfg{};
    g_mc.role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_mc.mode = cfg.cut_mirror;
    g_mc.hz = cfg.cut_mirror_hz < kMirrorHzMin ? kMirrorHzMin : cfg.cut_mirror_hz > kMirrorHzMax ? kMirrorHzMax : cfg.cut_mirror_hz;
    g_mc.flags = cfg.cut_mirror_flags;
    g_mc.ints = cfg.cut_mirror_int;
    g_mc.success = cfg.cut_mirror_success;
    g_mc.grow_req = cfg.cut_follow_area_s > 0;  // issue #2 r5 stage 6
    // review fix (r5 finding 8): the guest's mirror needs the cut follow (its hold of nested play-fact sets, its resync)
    g_mc.on = (g_mc.role == 1 || (g_mc.role == 2 && cfg.cut_follow)) && cfg.host_save && cfg.cutscene_sync && g_mc.mode != kMirrorOff;
    ResetGuestFacts();
    if (g_mc.role != 1 && g_mc.role != 2) return;
    if (!g_mc.on) {
        Log("[scene] cut mirror off (%s)", g_mc.mode == kMirrorOff ? "cut_mirror=0" : !cfg.host_save ? "host_save=0" : !cfg.cutscene_sync ? "cutscene_sync=0"
                                            : "cut_follow=0: the guest's mirror needs the cut follow's hold and resync");
        return;
    }
    if (g_mc.role == 1)
        Log("[scene] cut mirror on (host: your allow-listed story facts are read, never written, and sent to the guest at %d Hz on a change, every 2 s, "
            "on her ask and before each CUTPLAN)",
            g_mc.hz);
    else
        Log("[scene] cut mirror %s (guest, cut_mirror=%d: the host's story facts %s in this world at %d Hz; earlier demos' flags %s, the story int %s, "
            "success facts %s)",
            g_mc.mode == kMirrorApply ? "on" : "log only", g_mc.mode, g_mc.mode == kMirrorApply ? "are set" : "are compared (\"would set\")", g_mc.hz,
            g_mc.flags ? "on" : "off (cut_mirror_flags=0)", g_mc.ints ? "on" : "off (cut_mirror_int=0)",
            g_mc.success ? "on (cut_mirror_success=1)" : "not while their mission may be in progress here (cut_mirror_success=0)");
}
bool MirrorTakes() noexcept { return g_mc.on; }
void MirrorTick(double now_ms) noexcept {
    if (!g_mc.on || g_mc.dead) return;
    ++g_tick;
    if (g_mc.role == 1) HostTick(now_ms);
    else GuestTick(now_ms);
}
void OnFacts(const scenerules::FactsMsg& m, double now_ms) noexcept {
    if (!g_mc.on || g_mc.role != 2) return;
    if (m.crc != cat::kMirrorListCrc) {
        if (!g_g.crc_bad) Log("[scene] cut mirror: the host's allow-list differs (crc 0x%08X, here 0x%08X: another build): his facts are ignored", m.crc, cat::kMirrorListCrc);
        g_g.crc_bad = true;
        return;
    }
    g_g.crc_bad = false;
    if (m.page != 0) return;
    int known = 0;
    if (m.kind == 0) {
        for (int i = 0; i < cat::kMFactCount; ++i) {
            if (cat::kMirrorFacts[i].kind != cat::kMFactBool) continue;
            const std::uint8_t v = scenerules::FactsBool(m, i);
            g_g.his[i].known = v == scenerules::kFactFalse || v == scenerules::kFactTrue;  // 0 and 3: unknown
            g_g.his[i].v = v == scenerules::kFactTrue ? 1 : 0;
            known += g_g.his[i].known ? 1 : 0;
        }
        if (!g_g.have_bools) g_g.stale = true;  // review fix (r5 finding 6): nothing evaluated with them yet
        g_g.have_bools = true;
    } else {
        for (int k = 0; k < m.n; ++k) {
            const int i = m.idx[k];
            if (i < 0 || i >= cat::kMFactCount || cat::kMirrorFacts[i].kind != cat::kMFactInt) continue;
            g_g.his[i].known = true;
            g_g.his[i].v = m.val[k];
        }
    }
    g_g.his_rx_ms = now_ms;
    g_g.eval_now = true;
    if (m.kind == 0 && !g_g.told_first) {
        g_g.told_first = true;
        Log("[scene] cut mirror: the host's facts came (%d of %d bool facts known in his world)", known, cat::kMFactCount);
    }
}
void OnFactReq(std::uint32_t crc, double now_ms) noexcept {
    (void)now_ms;
    if (!g_mc.on || g_mc.role != 1) return;
    if (crc != cat::kMirrorListCrc) Log("[scene] cut mirror: the guest's allow-list differs (crc 0x%08X, here 0x%08X): she ignores your facts", crc, cat::kMirrorListCrc);
    g_h.req = true;
}
void MirrorFlush(double now_ms, const char* why) noexcept {
    if (!g_mc.on || g_mc.dead || g_mc.role != 1 || !scene::PeerTakesFacts()) return;
    ++g_tick;
    if (HostPoll(now_ms)) HostSend(now_ms, why ? why : "a flush");
}
void NotePlan(int row, std::uint32_t cut_no, double now_ms) noexcept {
    if (!g_mc.on || g_mc.role != 2 || row < 0 || row >= cat::kDemoCount) return;
    HisCut& c = g_g.cuts[row];
    if (c.live && c.cut_no == cut_no) return;  // a repeat, or its root came first
    c.cut_no = cut_no;
    c.live = true;
    c.rooted = false;
    c.seen_ms = now_ms;
    c.end_ms = 0;
}
double RowPendingMs(int row, double now_ms) noexcept {
    if (!g_mc.on || g_mc.dead || g_mc.role != 2 || g_mc.mode != kMirrorApply || row < 0 || row >= cat::kDemoCount) return 0;
    std::uint64_t bits[kBitWords] = {};
    for (int i = 0; i < g_ds_n; ++i)
        if (g_ds[i].row == row)
            for (int w = 0; w < kBitWords; ++w) bits[w] |= g_ds[i].bits[w];
    for (int i = 0; i < cat::kMFactReaderCount; ++i)
        if (cat::kMFactReaders[i].row == row) BitSet(bits, cat::kMFactReaders[i].fact);
    MirrorRowIn in;
    in.stale = g_g.stale;  // review fix (r5 finding 6)
    for (int i = 0; i < cat::kMFactCount; ++i) {
        if (!BitHas(bits, i)) continue;
        const MirrorFactOut& o = g_g.out[i];
        if (o.act == MirrorAct::set) ++in.sets;
        else if (o.act == MirrorAct::defer && !o.hard && !g_g.defer_follow[i]) ++in.deferred;
        if (g_g.applied_ms[i] >= 0) {
            const double ago = now_ms - g_g.applied_ms[i];
            if (in.applied_ago_ms < 0 || ago < in.applied_ago_ms) in.applied_ago_ms = ago;
        }
    }
    return MirrorRowWaitMs(in);
}
bool HostRowFlag(int row) noexcept {
    if (!g_mc.on || g_mc.role != 2 || !g_g.have_bools) return false;
    for (int k = 0; k < cat::kMFactOwnerCount; ++k)
        if (cat::kMFactOwners[k].row == row && g_g.his[cat::kMFactOwners[k].fact].known && g_g.his[cat::kMFactOwners[k].fact].v != 0) return true;
    return false;
}
double LastApplyMs() noexcept { return g_g.last_apply_ms; }
bool HardSince(double t) noexcept { return g_g.hard_ms >= 0 && g_g.hard_ms >= t; }
void OnNewLink() noexcept {
    ResetGuestFacts();
    for (HisCut& c : g_g.cuts) c = HisCut{};
    g_h.peer_was = false;
    g_h.req = false;
}

}  // namespace st::cutmirror
