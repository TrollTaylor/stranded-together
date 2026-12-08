// GitHub issue #2 r5 stage 1, the pure part of the Scene condition resolver and of route R2's gate (docs/dev-tools.md
// "Scene conditions: story_cut 6 / 7, story_fact"; docs/coop-session.md "Cutscenes together"). No game: the Scene fields as
// one guarded read gives them, the game's own activation predicate (UpdateActivation 0x14241C790 and its relation
// 0x14240F870, as decompiled), the condition walk over a memory reader (the game side passes mem::Read; the tests a map), and
// SceneForceGate, the refusal table of the Scene condition-cache override (story_cut 7 now, route R2 in stage 5).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace st::cutmirror {

// ---------------------------------------------------------------- the Scene fields (one guarded read of [+0x20, +0x3A0))
constexpr std::uintptr_t kScFrom = 0x20, kScTo = 0x3A0;
constexpr std::size_t kScBytes = kScTo - kScFrom;
constexpr std::uintptr_t kScPos = 0x20, kScGuid = 0x98, kScResCond = 0x118, kScParent = 0x1E0, kScChildN = 0x1E8, kScChildren = 0x1F0,
                         kScAutoStart = 0x208, kScStream = 0x220, kScRadius = 0x22C, kScOwned = 0x240, kScRel = 0x250, kScStreamCond = 0x258,
                         kScStreamCache = 0x260, kScInstCond = 0x268, kScInstCache = 0x270, kScResCache = 0x271, kScEnabled = 0x298,
                         kScStarted = 0x29A, kScShort = 0x29B, kScActivated = 0x29C, kScContent = 0x2E8, kScStartReq = 0x2EA, kScStopReq = 0x2EB,
                         kScForced = 0x330, kScRes = 0x331, kScUnloadFact = 0x370, kScDeactFact = 0x378, kScUnload = 0x39C, kScDeact = 0x39D;
struct SceneFields {
    std::uintptr_t scene = 0;
    std::uint8_t guid[16] = {};
    double pos[3] = {};
    std::uintptr_t res_cond = 0, stream_cond = 0, inst_cond = 0;  // +0x118 / +0x258 / +0x268 (tested for zero only)
    std::uintptr_t parent = 0, children = 0;                       // +0x1E0, +0x1F0
    std::int32_t child_n = 0;                                       // +0x1E8
    std::uint32_t owned = 0;                                        // +0x240 (2: OwnedByParent)
    std::int8_t rel = 0;                                            // +0x250: 0 And, 1 Or, 2 Override
    std::uint8_t c260 = 0, c270 = 0, c271 = 0;                      // the condition caches of +0x258 / +0x268 / +0x118
    std::uint8_t enabled = 0, started = 0, shortc = 0, activated = 0;  // +0x298, +0x29A, +0x29B (short-circuits the relation), +0x29C
    std::uint8_t autostart = 0, stream = 0, content = 0, start_req = 0, stop_req = 0, forced = 0, res = 0, unload = 0, deact = 0;
    float radius = 0;
    std::uintptr_t unload_fact = 0, deact_fact = 0;  // +0x370 / +0x378: the ForceUnload / ForceDeactivate facts (compared, never followed)
};
template <class T>
inline T ScAt(const std::uint8_t* raw, std::uintptr_t off) noexcept {
    T v{};
    std::memcpy(&v, raw + (off - kScFrom), sizeof(T));
    return v;
}
// `raw` is kScBytes bytes read from scene + kScFrom.
inline SceneFields ParseScene(std::uintptr_t scene, const std::uint8_t* raw) noexcept {
    SceneFields s;
    s.scene = scene;
    std::memcpy(s.guid, raw + (kScGuid - kScFrom), 16);
    std::memcpy(s.pos, raw + (kScPos - kScFrom), sizeof(s.pos));
    s.res_cond = ScAt<std::uint64_t>(raw, kScResCond);
    s.stream_cond = ScAt<std::uint64_t>(raw, kScStreamCond);
    s.inst_cond = ScAt<std::uint64_t>(raw, kScInstCond);
    s.parent = ScAt<std::uint64_t>(raw, kScParent);
    s.children = ScAt<std::uint64_t>(raw, kScChildren);
    s.child_n = ScAt<std::int32_t>(raw, kScChildN);
    s.owned = ScAt<std::uint32_t>(raw, kScOwned);
    s.rel = ScAt<std::int8_t>(raw, kScRel);
    s.c260 = raw[kScStreamCache - kScFrom];
    s.c270 = raw[kScInstCache - kScFrom];
    s.c271 = raw[kScResCache - kScFrom];
    s.enabled = raw[kScEnabled - kScFrom];
    s.started = raw[kScStarted - kScFrom];
    s.shortc = raw[kScShort - kScFrom];
    s.activated = raw[kScActivated - kScFrom];
    s.autostart = raw[kScAutoStart - kScFrom];
    s.stream = raw[kScStream - kScFrom];
    s.content = raw[kScContent - kScFrom];
    s.start_req = raw[kScStartReq - kScFrom];
    s.stop_req = raw[kScStopReq - kScFrom];
    s.forced = raw[kScForced - kScFrom];
    s.res = raw[kScRes - kScFrom];
    s.unload = raw[kScUnload - kScFrom];
    s.deact = raw[kScDeact - kScFrom];
    s.radius = ScAt<float>(raw, kScRadius);
    s.unload_fact = ScAt<std::uint64_t>(raw, kScUnloadFact);
    s.deact_fact = ScAt<std::uint64_t>(raw, kScDeactFact);
    return s;
}

// ---------------------------------------------------------------- the game's activation predicate
// 0x14240F870 (decompiled): +0x29B short-circuits to true; relation 0 And: +0x270 && +0x271; 1 Or: +0x270 || +0x271; 2
// Override: +0x270; any other value: true.
inline bool Relation(std::uint8_t shortc, std::int8_t rel, std::uint8_t c270, std::uint8_t c271) noexcept {
    if (shortc) return true;
    if (rel == 0) return c270 && c271;
    if (rel == 1) return c270 || c271;
    if (rel == 2) return c270 != 0;
    return true;
}
inline bool Relation(const SceneFields& s) noexcept { return Relation(s.shortc, s.rel, s.c270, s.c271); }
// UpdateActivation 0x14241C790 (decompiled): started (+0x29A), enabled (+0x298), forced != 2 (+0x330), the streaming condition
// (+0x258 null or its cache +0x260), the relation, and the parent activated (+0x1E0 null or its +0x29C). `parent_active` is the
// last one as the caller knows it (true when there is no parent).
inline bool PredictActive(const SceneFields& s, bool parent_active) noexcept {
    if (!s.started || !s.enabled || s.forced == 2) return false;
    if (s.stream_cond && !s.c260) return false;
    return Relation(s) && parent_active;
}
// Which of the Scene's own terms hold it inactive now (for the logs): "condition" / "not started" / ... "" when none.
inline const char* InactiveWhy(const SceneFields& s, bool parent_active) noexcept {
    if (!s.started) return "not started";
    if (!s.enabled) return "not enabled (+0x298 0)";
    if (s.forced == 2) return "forced inactive (+0x330 2)";
    if (s.stream_cond && !s.c260) return "its streaming condition is false (+0x260 0)";
    if (!Relation(s)) return "its activate condition is false (+0x270 / +0x271)";
    if (!parent_active) return "its parent is not activated";
    return "";
}

// ---------------------------------------------------------------- the condition walk
// The condition objects by exact vtable (ds.exe VAs relocated by the caller); a fact is accepted only with the BooleanFact /
// IntegerFact vtable. Graph: program [c+0x30]; nc [program+0x98]; count [nc+0x40] (i32, <= 64); indices [nc+0x48] (i32 each);
// parameter [nc+0x28] + idx * 0x68; fact [p+0x38], else [p+0x30]. Bool / Int: fact [c+0x30]. And / Or: count [c+0x30] (i32,
// <= 16), array [c+0x38] (pointers), depth <= 4. Enum (its collector is the Bool / Int one, 0x141AF7590): skipped.
struct WalkVt {
    std::uintptr_t graph = 0, bcond = 0, icond = 0, econd = 0, andc = 0, orc = 0, bfact = 0, ifact = 0;
};
constexpr int kWalkGraphMax = 64, kWalkListMax = 16, kWalkDepthMax = 4, kWalkFactsMax = 48;
enum FactKind : std::uint8_t { kFactBool = 0, kFactInt = 1 };
enum FactVia : std::uint8_t { kViaBool = 0, kViaInt = 1, kViaGraph = 2 };
struct CondFact {
    std::uintptr_t fact = 0;
    std::uint8_t guid[16] = {};
    std::uint8_t kind = kFactBool;  // FactKind
    std::uint8_t via = kViaBool;    // FactVia
};
struct CondWalk {
    CondFact f[kWalkFactsMax];
    int n = 0;
    int graphs = 0, lists = 0, enums = 0, unknown = 0, capped = 0, other_facts = 0, unread = 0, dropped = 0;
    // every leaf a Bool / Int condition (no graph program, enum, unknown node or cap): stage 4 may evaluate it from the facts
    bool Evaluable() const noexcept { return graphs == 0 && enums == 0 && unknown == 0 && capped == 0 && unread == 0; }
};
// Reader: bool Q(std::uintptr_t addr, std::uint64_t& out) and bool D(std::uintptr_t addr, std::int32_t& out) and
// bool G(std::uintptr_t addr, std::uint8_t (&out)[16]); none may fault (the game side: ReadProcessMemory).
template <class R>
inline void WalkFact(R& rd, std::uintptr_t fact, std::uint8_t via, const WalkVt& vt, CondWalk& out) noexcept {
    std::uint64_t fvt = 0;
    if (!fact || !rd.Q(fact, fvt)) return void(++out.unread);
    std::uint8_t kind;
    if (fvt == vt.bfact) kind = kFactBool;
    else if (fvt == vt.ifact) kind = kFactInt;
    else return void(++out.other_facts);
    for (int i = 0; i < out.n; ++i)
        if (out.f[i].fact == fact) return;  // one entry per fact
    if (out.n >= kWalkFactsMax) return void(++out.dropped);
    CondFact& c = out.f[out.n];
    c = CondFact{};
    if (!rd.G(fact + 8, c.guid)) return void(++out.unread);
    c.fact = fact;
    c.kind = kind;
    c.via = via;
    ++out.n;
}
template <class R>
inline void WalkCondition(R& rd, std::uintptr_t c, const WalkVt& vt, CondWalk& out, int depth = 0) noexcept {
    if (!c) return;
    std::uint64_t cvt = 0;
    if (!rd.Q(c, cvt)) return void(++out.unread);
    if (cvt == vt.graph) {
        ++out.graphs;
        std::uint64_t program = 0, nc = 0, idx = 0, params = 0;
        std::int32_t count = 0;
        if (!rd.Q(c + 0x30, program) || !program) return;  // the collector returns nothing for a null program
        if (!rd.Q(program + 0x98, nc) || !nc || !rd.D(nc + 0x40, count) || !rd.Q(nc + 0x48, idx) || !rd.Q(nc + 0x28, params)) return void(++out.unread);
        if (count <= 0) return;
        if (count > kWalkGraphMax || !idx || !params) return void(++out.capped);
        for (std::int32_t i = 0; i < count; ++i) {
            std::int32_t k = 0;
            if (!rd.D(idx + 4ull * static_cast<std::uint64_t>(i), k) || k < 0 || k > 4096) {
                ++out.unread;
                continue;
            }
            const std::uintptr_t p = params + static_cast<std::uintptr_t>(k) * 0x68;
            std::uint64_t f = 0;
            if (!rd.Q(p + 0x38, f)) {
                ++out.unread;
                continue;
            }
            if (!f && !rd.Q(p + 0x30, f)) {
                ++out.unread;
                continue;
            }
            WalkFact(rd, f, kViaGraph, vt, out);
        }
        return;
    }
    if (cvt == vt.bcond || cvt == vt.icond) {
        std::uint64_t f = 0;
        if (!rd.Q(c + 0x30, f)) return void(++out.unread);
        WalkFact(rd, f, cvt == vt.bcond ? kViaBool : kViaInt, vt, out);
        return;
    }
    if (cvt == vt.andc || cvt == vt.orc) {
        ++out.lists;
        if (depth >= kWalkDepthMax) return void(++out.capped);
        std::int32_t count = 0;
        std::uint64_t arr = 0;
        if (!rd.D(c + 0x30, count) || !rd.Q(c + 0x38, arr)) return void(++out.unread);
        if (count <= 0) return;
        if (count > kWalkListMax || !arr) return void(++out.capped);
        for (std::int32_t i = 0; i < count; ++i) {
            std::uint64_t sub = 0;
            if (!rd.Q(arr + 8ull * static_cast<std::uint64_t>(i), sub)) {
                ++out.unread;
                continue;
            }
            WalkCondition(rd, sub, vt, out, depth + 1);
        }
        return;
    }
    if (cvt == vt.econd) return void(++out.enums);
    ++out.unknown;
}

// ---------------------------------------------------------------- the scene array's identity
// FNV-1a over the array's +8 state, its count and its Scene** contents: Scenes stream out and in at an equal count, so a count
// alone does not say the resolved pointers are still this array's (critic C2).
inline std::uint64_t SceneArrayHash(std::int32_t state, const std::uintptr_t* ptrs, int n) noexcept {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&h](std::uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            h ^= (v >> (8 * i)) & 0xFF;
            h *= 1099511628211ull;
        }
    };
    mix(static_cast<std::uint32_t>(state));
    mix(static_cast<std::uint64_t>(n));
    for (int i = 0; i < n; ++i) mix(ptrs[i]);
    return h;
}

// ---------------------------------------------------------------- route R2: SceneForceGate
// The override writes 1 into the condition caches (+0x260 / +0x270 / +0x271) whose condition pointer is non-null, of the row's
// Scene and of each inactive ancestor that is the row's allowed parent, then calls SetForcedActivation. The gate refuses
// everything the override must not touch; the caller fills ForceIn from one guarded read per Scene.
constexpr int kForceChainMax = 8, kForceFlipsMax = 16;
struct ForceAncestor {
    SceneFields f;
    bool in_array = false;  // a member of the scene array (else never read further, never written)
    bool allowed = false;   // the row's allowed_parent
    bool room = false;      // the private room's instances Scene (scn_private_room_instances)
};
struct ForceFlip {  // a sibling of an overridden ancestor or a descendant of the Scene that the override would activate too
    std::uint8_t guid[16] = {};
    int row = -1;            // its catalogued demo row (-1 none)
    bool self_net = false;   // it holds a self-started / walk-in catalogued network
};
struct ForceIn {
    bool manager_shutdown = false;  // [[0x147BC9218]+8] == 3
    bool in_array = false;          // the Scene itself is a member of the scene array
    int copies = 1;                 // Scenes with the row's GUID in the array
    int copies_ok = 1;              // of them, how many qualify (complete chain, not refused): two or more -> refused (C3)
    SceneFields scene;
    int chain_n = 0;                // ancestors, nearest first
    ForceAncestor chain[kForceChainMax];
    bool chain_complete = true;     // every +0x1E0 was followed to a null parent within kForceChainMax
    bool room_parent = false;       // the row's room_parent column
    bool boss = false;              // the row is a boss fight's
    bool force_safe = true;         // the row's force_safe column (dev ops may pass true for a reviewed test)
    int already = -1;               // the row's AlreadyPlaying here: -1 none / unknown, 0, 1
    bool even_if_already = false;   // story_cut 7 <row> 1
    bool host_cut_live = false;     // the host's copy of this row plays now (a plan for a row he just started)
    int flips_n = 0;
    ForceFlip flips[kForceFlipsMax];
};
struct ForceVerdict {
    bool ok = false;
    bool nothing = false;   // already activated: nothing to write
    int top = -1;           // the topmost chain index whose caches are written (-1: only the Scene)
    char why[200] = {};
};
// The chain's activation (ancestors evaluated from the top down with the game's predicate): act[i] for chain[i], scene last.
inline void ChainActive(const ForceIn& in, bool (&act)[kForceChainMax], bool* scene_active) noexcept {
    bool parent = true;
    for (int i = in.chain_n - 1; i >= 0; --i) {
        act[i] = in.chain[i].f.activated != 0 && parent;  // the game's own +0x29C (it already folds its parent)
        parent = act[i];
    }
    if (scene_active) *scene_active = in.scene.activated != 0;
}
inline ForceVerdict SceneForceGate(const ForceIn& in) noexcept {
    ForceVerdict v;
    auto no = [&v](const char* fmt, auto... a) {
        std::snprintf(v.why, sizeof(v.why), fmt, a...);
        return v;
    };
    if (in.manager_shutdown) return no("the scene manager is shutting down (+8 == 3)");
    if (!in.in_array) return no("its Scene is not in the scene array");
    if (in.boss) return no("a boss fight's row (boss_share / the puppet own it)");
    if (in.room_parent) return no("parent private room (the room's instances Scene is per player)");
    if (!in.force_safe) return no("not force_safe (a result screen, a fact pause, a death or another self-started cut in its Scene)");
    if (!in.chain_complete) return no("an ancestor is not in the scene array (or the chain is deeper than %d)", kForceChainMax);
    for (int i = 0; i < in.chain_n; ++i) {
        if (!in.chain[i].in_array) return no("ancestor %d is not in the scene array", i + 1);
        if (in.chain[i].room) return no("parent private room (the room's instances Scene is per player)");
    }
    const SceneFields& s = in.scene;
    if (!s.started) return no("not started (a demo Scene is AutoStart; one not started is not ours to start)");
    if (!s.enabled) return no("not enabled (+0x298 0)");
    if (s.forced == 2) return no("forced inactive (+0x330 2)");
    if (s.unload) return no("ForceUnload set (+0x39C 1: never cleared in memory)");
    if (s.deact) return no("ForceDeactivate set (+0x39D 1: never cleared in memory)");
    if (in.already == 1 && !in.host_cut_live && !in.even_if_already) return no("AlreadyPlaying is set here (it has played: a replay)");
    if (in.copies_ok > 1) return no("%d copies of its Scene qualify (which one is live is not known)", in.copies_ok);
    bool act[kForceChainMax] = {};
    bool scene_active = false;
    ChainActive(in, act, &scene_active);
    int top = -1;
    for (int i = 0; i < in.chain_n; ++i) {
        if (act[i]) break;  // the first active ancestor: the ones above it are active too
        const ForceAncestor& a = in.chain[i];
        // an inactive ancestor: overridable only as the row's allowed parent and only for its condition terms
        if (!a.allowed) return no("ancestor %d is inactive (%s) and not the row's allowed parent", i + 1, InactiveWhy(a.f, true)[0] ? InactiveWhy(a.f, true) : "its parent");
        if (!a.f.started || !a.f.enabled || a.f.forced == 2) return no("its allowed parent is %s", InactiveWhy(a.f, true));
        if (a.f.unload || a.f.deact) return no("its allowed parent has ForceUnload / ForceDeactivate set");
        top = i;
    }
    for (int i = 0; i < in.flips_n; ++i)
        if (in.flips[i].row >= 0 || in.flips[i].self_net)
            return no("the override would activate another catalogued Scene too (row %d%s)", in.flips[i].row, in.flips[i].self_net ? ", a self-started network" : "");
    v.ok = true;
    v.top = top;
    if (scene_active && top < 0) {
        v.nothing = true;
        std::snprintf(v.why, sizeof(v.why), "already activated: nothing to write");
    } else {
        std::snprintf(v.why, sizeof(v.why), "ok: the Scene%s", top >= 0 ? " and its allowed parent" : "");
    }
    return v;
}
// The bytes the override writes into one Scene: the caches whose condition pointer is non-null and that read 0 now.
struct CacheWrites {
    bool c260 = false, c270 = false, c271 = false;
    int Count() const noexcept { return (c260 ? 1 : 0) + (c270 ? 1 : 0) + (c271 ? 1 : 0); }
};
inline CacheWrites PlanWrites(const SceneFields& s) noexcept {
    CacheWrites w;
    w.c260 = s.stream_cond != 0 && s.c260 == 0;
    w.c270 = s.inst_cond != 0 && s.c270 == 0;
    w.c271 = s.res_cond != 0 && s.c271 == 0;
    return w;
}
// After the override (the caches as PlanWrites would leave them) the Scene's own terms: would it activate (parent given)?
inline bool PredictAfterWrites(SceneFields s, bool parent_active) noexcept {
    const CacheWrites w = PlanWrites(s);
    if (w.c260) s.c260 = 1;
    if (w.c270) s.c270 = 1;
    if (w.c271) s.c271 = 1;
    return PredictActive(s, parent_active);
}
// A sibling / descendant that the override activates with it: inactive now, and active by the game's predicate once its parent
// (the overridden Scene) is activated. UpdateActivation recurses into +0x1F0 children (0x14241C885): critic C19.
inline bool WouldFlip(const SceneFields& c) noexcept { return !c.activated && PredictActive(c, true); }
// The restore at the end: a cache we wrote that still reads 1 goes back to its value before (0); one the game set to 0 itself
// stays (a later condition notify owns it). +0x330 always goes back to its saved value through SetForcedActivation.
inline bool RestoreByte(std::uint8_t now, std::uint8_t saved, bool written) noexcept { return written && now == 1 && saved != 1; }
// Review fix (r5 finding 2): the override's saved Scene pointers are written again (re-assert, restore, +0x330 back) only while
// they are still that world's Scenes. LocalWorldSerial moves only on the mod's own loads; an area change, a death retry or a
// Knot Space return rebuild the world without it, and a pooled Scene can come back at the same address. forget: the world is
// another (the serial, the local player entity or the current area moved): nothing written again, nothing restored. skip: not
// now (loading, the area manager mid-change, no player, the scene manager shutting down). Each entry is also checked by its
// GUID at +0x98 right before each write (ForceEntryLive).
enum class ForceLive : std::uint8_t { ok, skip, forget };
struct ForceLiveIn {
    bool same_serial = true;          // coop::LocalWorldSerial as at the override
    std::uintptr_t player_was = 0, player_now = 0;  // the local player entity then / now (0: none now)
    int area_was = -1, area_now = -1; // the current area then / now (-1 unread)
    bool loading = false;             // the game's load gates
    bool area_pending = false;        // the area manager mid-change
    bool shutdown = false;            // the scene manager's +8 == 3
};
inline ForceLive ForceLiveDecide(const ForceLiveIn& in) noexcept {
    if (!in.same_serial) return ForceLive::forget;
    if (in.player_was && in.player_now && in.player_now != in.player_was) return ForceLive::forget;
    if (in.area_was >= 0 && in.area_now >= 0 && in.area_now != in.area_was) return ForceLive::forget;
    if (in.loading || in.area_pending || in.shutdown || !in.player_now) return ForceLive::skip;
    return ForceLive::ok;
}
inline bool ForceEntryLive(bool in_array, bool guid_read, const std::uint8_t (&saved)[16], const std::uint8_t (&now)[16]) noexcept {
    return in_array && guid_read && std::memcmp(saved, now, 16) == 0;
}

// ---------------------------------------------------------------- story_cut 6's verdicts
// "mirror would": the facts the row's chain reads, how many of them the allow-list has.
struct MirrorIn {
    bool room_parent = false;
    bool active = false;        // the Scene is activated now
    int conds = 0;              // non-null condition pointers in the chain
    int facts = 0;              // facts found by the walk
    int listed = 0;             // of them, on the allow-list
    bool evaluable = true;      // every condition a Bool / Int / And / Or
};
inline void MirrorVerdict(const MirrorIn& m, char* out, std::size_t cap) noexcept {
    if (m.room_parent) std::snprintf(out, cap, "never (parent private room: per player)");
    else if (m.active) std::snprintf(out, cap, "nothing (its Scene is activated here)");
    else if (m.conds == 0) std::snprintf(out, cap, "nothing to set (no condition: inactive for another reason)");
    else if (m.facts == 0) std::snprintf(out, cap, "cannot tell (no fact found in its conditions)");
    else if (m.listed == m.facts) std::snprintf(out, cap, "reach it (%d of %d facts on the allow-list%s)", m.listed, m.facts, m.evaluable ? "" : "; a graph / enum term: not evaluable here");
    else if (m.listed > 0) std::snprintf(out, cap, "partly (%d of %d facts on the allow-list; the rest per player / play / not listed: R2)", m.listed, m.facts);
    else std::snprintf(out, cap, "not reach it (none of its %d facts is on the allow-list: R2)", m.facts);
}

// ---------------------------------------------------------------- stage 4: route R1, the scoped fact mirror (host -> guest)
// docs/coop-session.md "The fact mirror". The host reads the allow-list's facts in his world (read only) and sends FACTS; the
// guest sets the facts that differ in her world with the game's own setters (the bool set 0x141AFD260, the int set
// 0x141AFCE50), so her ConditionManager re-evaluates her Scenes itself. Her world is a throwaway copy of his save: it only ever
// moves towards his values (or waits for the resync). The class rules (storycat::MFactClass): C scene conditions both ways,
// P order state rising only, F earlier-demo flags rising only and only once that demo is over on both sides, G ints rising only.
enum MirrorMode : int { kMirrorOff = 0, kMirrorLog = 1, kMirrorApply = 2 };
inline constexpr int kMirrorHzMin = 1, kMirrorHzMax = 10, kMirrorHzDefault = 4;
inline constexpr int kMirrorSetsPerTick = 8;           // at most this many sets per tick (the rest the next tick)
inline constexpr double kMirrorResendMs = 2000;        // the host's FACTS every 2 s (and on any change, HELLO, FACTREQ, CUTPLAN)
inline constexpr double kMirrorOwnerSettleMs = 2000;   // F: the owner row's host cut ended at least this long ago
inline constexpr double kMirrorFollowTailMs = 5000;    // a followed row's own facts stay suppressed until her end + 5 s
inline constexpr double kMirrorPendingMs = 2000;       // a row whose facts were just applied still counts as pending this long
inline constexpr double kMirrorStaleRetryMs = 100;    // review fix (r5 finding 6): a gate shut for a passing reason, looked at again
enum MirrorCls : int { kMClsC = 0, kMClsP = 1, kMClsF = 2, kMClsG = 3 };  // storycat::MFactClass

// critic C15: an order's "success"-class P fact (…_success, …_cleared, mission_success, porter_rescued). Her order IS in
// progress after a load of his save (only main starts are refused), so her mission graph's handlers run on it.
inline bool MirrorSuccessFact(const char* name) noexcept {
    if (!name) return false;
    static constexpr const char* kSuccess[] = {"_success", "_cleared", "mission_success", "porter_rescued"};
    for (const char* s : kSuccess)
        if (std::strstr(name, s)) return true;
    return false;
}
// The mission number a fact's name carries (ldfp_00130_success -> 130; ldf_ / ldfn_ / ldfp_ then 5 digits), -1 none.
inline int MirrorFactMission(const char* name) noexcept {
    if (!name) return -1;
    const char* p = std::strchr(name, '_');
    if (!p) return -1;
    int v = 0, k = 0;
    for (++p; k < 5 && *p >= '0' && *p <= '9'; ++p, ++k) v = v * 10 + (*p - '0');
    return k == 5 && *p == '_' ? v : -1;
}

// The guest's gate for any set this tick (the first reason that refuses wins; nullptr: apply).
struct MirrorGateIn {
    int mode = kMirrorOff;
    bool guest = false;          // this game is the guest of a host_save=1 session
    bool in_world = false;       // coop::WorldReady
    const char* world = nullptr; // the story jump world gate (cutscene and Sam allowed): loading, busy, the area manager mid-change
    bool area_change = false;    // storyjump::FollowBusy (an area follow under way)
    bool host_save_coming = false;
    bool have_his = false;       // a FACTS of this link session came
    bool crc_ok = false;         // its crc is this build's list's
    bool calls_ok = false;       // the byte checks of the fact get / set (and no fault so far)
};
inline const char* MirrorGate(const MirrorGateIn& in) noexcept {
    if (in.mode == kMirrorOff) return "cut_mirror=0";
    if (!in.guest) return "not the guest of a host-held save";
    if (!in.calls_ok) return "the fact get / set is off (a byte check, or a fault this session)";
    if (!in.have_his) return "no FACTS from the host yet";
    if (!in.crc_ok) return "the host's allow-list differs (another build)";
    if (!in.in_world) return "not in the world";
    if (in.world) return in.world;
    if (in.area_change) return "an area change is under way";
    if (in.host_save_coming) return "the host's save is coming";
    return nullptr;
}
// Review fix (r5 finding 6): the gate is shut for a reason that passes (not in the world, loading / busy / mid-change, an area
// follow, the host's save coming) while the mirror would otherwise act: its decisions were cleared and are not this world's yet,
// so a row's "nothing pending" is not known until one evaluation after it opens (with the allow-list resolved again).
inline bool MirrorGateStale(const MirrorGateIn& in) noexcept {
    if (in.mode != kMirrorApply || !in.guest || !in.calls_ok || !in.have_his || !in.crc_ok) return false;
    return MirrorGate(in) != nullptr;
}

// One fact's decision on the guest.
struct MirrorFactIn {
    int cls = kMClsC;
    bool rising_only = false;   // the list's rising column (P / F / G)
    bool his_known = false, her_known = false;
    std::int32_t his = 0, her = 0;
    bool flags_on = true;       // cut_mirror_flags (F)
    bool ints_on = true;        // cut_mirror_int (G)
    bool success = false;       // MirrorSuccessFact (C15)
    int success_mission = -1;   // its mission in progress here: 1 / 0 / -1 unknown
    bool allow_success = false; // cut_mirror_success=1
    // owner-row suppression: a row whose own fact (AlreadyPlaying / force / finished) it is is followed here now, or ended
    // here less than kMirrorFollowTailMs ago (from its CUTPLAN to her end + 5 s)
    bool owner_followed = false;
    // GitHub issue #2 extra D1 (cut_room_together): an owner row is a story room row her own room entry waits for or runs
    // (roomtogether::OwnerHeld): its own facts wait, else his "played" unloads her Scene before she plays it
    bool owner_room = false;
    // F: an owner row's network runs here (busy, not its wait loop); his cut of an owner row runs; it ended this long ago (-1:
    // he never planned it, or long ago)
    bool owner_net_running = false;
    bool owner_cut_live = false;
    double owner_cut_end_ago_ms = -1;
    // critic C14: a falling edge of a fact a busy Scene here reads (its network registered and busy, its follow pending or
    // running, or its content spawned +0x2E8 == 1); a rising F fact that is a busy Scene's ForceUnload / ForceDeactivate fact
    bool reader_busy = false;
    bool force_busy = false;
};
enum class MirrorAct : std::uint8_t { none, set, refuse, defer };
struct MirrorFactOut {
    MirrorAct act = MirrorAct::none;
    const char* why = "";
    bool hard = false;  // a set her copy cannot undo (a success fact) or a deferred falling edge: the resync's reason 1
};
inline MirrorFactOut MirrorFactDecide(const MirrorFactIn& in) noexcept {
    MirrorFactOut o;
    if (!in.his_known) return o.why = "the host's value is not known", o;
    if (!in.her_known) return o.why = "not resolved here", o;
    if (in.his == in.her) return o.why = "equal", o;
    const bool falling = in.his < in.her;
    o.act = MirrorAct::refuse;
    if (in.cls == kMClsF && !in.flags_on) return o.why = "an earlier demo's flag (cut_mirror_flags=0)", o;
    if (in.cls == kMClsG && !in.ints_on) return o.why = "an int (cut_mirror_int=0)", o;
    if (falling && in.rising_only) return o.why = "rising only: her value stays (the resync brings his)", o;
    if (in.success && !falling && !in.allow_success && in.success_mission != 0)
        return o.why = "a success fact while its mission may be in progress here (cut_mirror_success=0: route R2 / the resync)", o;
    o.act = MirrorAct::defer;
    if (in.owner_followed) return o.why = "its row is followed here (its own facts wait for her end + 5 s)", o;
    if (in.owner_room) return o.why = "its row waits for her own private room (cut_room_together)", o;
    if (in.cls == kMClsF && !falling) {
        if (in.owner_net_running) return o.why = "its row's network runs here", o;
        if (in.owner_cut_live) return o.why = "the host's cut of its row runs", o;
        if (in.owner_cut_end_ago_ms >= 0 && in.owner_cut_end_ago_ms < kMirrorOwnerSettleMs) return o.why = "the host's cut of its row ended less than 2 s ago", o;
        if (in.force_busy) return o.hard = true, o.why = "the ForceUnload / ForceDeactivate fact of a Scene busy here (deferred: the resync brings it)", o;
    }
    if (falling && in.reader_busy) return o.hard = true, o.why = "a falling edge of a fact a Scene busy here reads (deferred: the resync brings it)", o;
    o.act = MirrorAct::set;
    o.hard = in.success;
    o.why = in.success ? "a success fact (her copy cannot undo it: the resync's reason 1)" : "";
    return o;
}
// Review fix (r5 finding 4): reader_busy and force_busy (registry walks on the guest's game thread) are the last tests before a
// set: they matter only when the decision without them is a set (a falling edge: reader_busy; an F rising edge: force_busy).
// 0 neither, 1 reader_busy, 2 force_busy. MirrorFactDecide with the one named filled in equals the decision with both filled.
inline int MirrorBusyNeeded(const MirrorFactIn& in) noexcept {
    MirrorFactIn c = in;
    c.reader_busy = c.force_busy = false;
    if (MirrorFactDecide(c).act != MirrorAct::set) return 0;
    if (in.his < in.her) return 1;
    return in.cls == kMClsF ? 2 : 0;
}

// The sets of one tick: the first kMirrorSetsPerTick facts whose decision is set (`idx` gets their positions). Returns the count.
inline int MirrorPick(const MirrorFactOut* outs, int n, int* idx, int cap = kMirrorSetsPerTick) noexcept {
    int k = 0;
    for (int i = 0; i < n && k < cap; ++i)
        if (outs[i].act == MirrorAct::set) idx[k++] = i;
    return k;
}

// critic C17 / the CUTPLAN's wait: a row the host plans whose Scene is condition-false here waits for the mirror
// (cut_follow_stream_s, not stage 2's hold) only while some fact the row's Scene chain reads will still move: a set or a
// passing deferral pending, or one applied less than kMirrorPendingMs ago. Facts refused by the class rules (rising only,
// success) never move: then the row holds at once.
struct MirrorRowIn {
    int sets = 0;        // facts the row reads that the mirror will set now
    int deferred = 0;    // ... deferred until something here ends
    double applied_ago_ms = -1;  // the newest set of such a fact (-1 none)
    bool stale = false;  // review fix (r5 finding 6): its decisions are not this world's yet (MirrorGateStale)
};
inline double MirrorRowWaitMs(const MirrorRowIn& in) noexcept {
    if (in.sets > 0 || in.deferred > 0 || in.stale) return kMirrorPendingMs;
    if (in.applied_ago_ms >= 0 && in.applied_ago_ms < kMirrorPendingMs) return kMirrorPendingMs - in.applied_ago_ms;
    return 0;
}

// critic C16: a hold of an armed play fact set inside a mirror set (a listener of the mirrored fact set it): no CUTASK, no
// pull; after the hold's wait it is dropped when the host's world says he has played that row (an owner flag of it is 1 on
// his side), else released as any hold.
inline bool MirrorHeldDrop(bool from_mirror, bool his_row_flag) noexcept { return from_mirror && his_row_flag; }
// The guest's bool set detour (cut_follow.cpp H_boolset): inside a mirror set (`mirroring`, the fact a CallBoolSetMirror /
// CallIntSetMirror sets on this thread, 0 none) only that very fact passes as the mirror's; any other set (a listener's nested
// set of an armed play fact) is held as usual, marked as made inside a mirror set (critic C16).
inline bool MirrorSetPasses(std::uintptr_t mirroring, std::uintptr_t fact) noexcept { return mirroring != 0 && mirroring == fact; }
inline bool MirrorNested(std::uintptr_t mirroring, std::uintptr_t fact) noexcept { return mirroring != 0 && mirroring != fact; }

}  // namespace st::cutmirror
