// Round 44 (M10 G75): buddy bots and delivery bots in a host_save=1 session (bot_share.hpp; the pure part in bot_rules.hpp;
// docs/coop-session.md "Bots").
#include "bot_share.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

#include "actor_index.hpp"
#include "automation.hpp"
#include "bot_rules.hpp"
#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "enemy_census.hpp"
#include "game_api.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"

namespace st::botshare {
namespace {
namespace R = botrules;
namespace mem = partner::mem;
using game::WorldTransform;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the game's sites (RE'd, round 44)
// DSDeliveryBotGameActor (the registry's actor; the class check as actor_census.cpp's): vtable 0x143DC2790, its GetRTTI getter
// 0x142B6ABE0 -> 0x144C1ACC0. vt+0x10 0x142B6C8E0 sets the transform (+0x28) and the bot's copy (+0x220); vt+0x18 the
// GameActor transform getter (+0x28); vt+0x48 0x142B6C970 the bot's SetHidden (calls the common one, a null entity handled);
// vt+0x50 0x1422F7FE0 the actors' SetSleeping (+0x88 bit 1).
constexpr std::uintptr_t kBotVt = 0x143DC2790, kBotGetter = 0x142B6ABE0, kBotRtti = 0x144C1ACC0;
constexpr std::uintptr_t kVtSet = 0x142B6C8E0, kVtXf = 0x141A87230, kVtHidden = 0x142B6C970, kVtSleep = 0x1422F7FE0;
// The actor teleport 0x1422F8D90 (actor, xf): vt+0x10, then the entity's teleport when the actor is realized (state 2); enemy_sync's.
constexpr std::uintptr_t kTeleport = 0x1422F8D90;
// The bot's AI-mode setter 0x142B94320 (actor, u8 mode): +0x29A = the old mode, +0x299 = the new one (when it changes). The cargo
// menu's bot toggle (0x1431BCCA0) and the autobot code (0x142D32E10) call it.
constexpr std::uintptr_t kSetAiMode = 0x142B94320;
// The bot's launch 0x142B93E80 (actor, u8 realize): out of its hangar (dock Hangar or Invalid -> Undocked; a Return bot -> Follow),
// active (+0x118 bit 0), and with realize = 1 the actor's realize 0x1422F6E90 (state 2: its entity exists). The autobot code
// (0x142D32FBF: places the bot first, then this with 1) and the bot's message handler (0x142B88D93) call it.
constexpr std::uintptr_t kLaunch = 0x142B93E80;
// The fields, from the script exports that read them (registration 0x142B6DF90): CheckDeliveryBotAIMode 0x142B9E170 (+0x299),
// CheckDeliveryBotDockingLocation 0x142B9E1B0 (+0x154), CheckDeliveryBotRidingAIMode 0x142B9E1F0 (+0x29B), IsPlayerRiding
// 0x142B9E290 (+0x152).
constexpr std::uintptr_t kReadAi = 0x142B9E192, kReadDock = 0x142B9E1D2, kReadRiding = 0x142B9E212, kReadPlayerRiding = 0x142B9E290;
// The actor registry (enemy::CensusRegistry, its byte checks): +0x440 group count, +0x448 groups; a group +0x40 count, +0x48 actors.
constexpr std::uintptr_t kRegGroupCount = 0x440, kRegGroups = 0x448, kGrpCount = 0x40, kGrpActors = 0x48;
// An actor: +0x08 id, +0x18 its locator (a GameActorLocator; the GUID at +8), +0x20 in use, +0x24 state, +0x28 the transform,
// +0x88 flags; the bot: +0x152 the player riding, +0x154 the dock, +0x299 the AI mode, +0x29A the previous one, +0x29B the riding AI.
constexpr std::uintptr_t kActId = 0x08, kActLocator = 0x18, kActInUse = 0x20, kActState = 0x24, kActXf = 0x28, kActFlags = 0x88;
constexpr std::uintptr_t kBotPlayerRiding = 0x152, kBotDock = 0x154, kBotAi = 0x299, kBotPrevAi = 0x29A, kBotRidingAi = 0x29B;
constexpr std::size_t kHead = 0x2A0;

enum Group : unsigned {
    kRead = 1u,  // the class and the fields: both roles
    kHold = 2u,  // hide / sleep: the guest's hold
    kPose = 4u,  // the teleport: the guest's mirrors
    kCall = 8u,  // the AI-mode setter: the host's dev op
    kLaunch_ = 16u,  // the launch: the host's dev op, the guest's mirror of a bot still in her hangar
};
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
    unsigned group;
};
// clang-format off
constexpr Site kSites[] = {
    {kReadAi,           "38 98 99 02 00 00 0F 94 C0", "CheckDeliveryBotAIMode (+0x299)", kRead},
    {kReadDock,         "38 98 54 01 00 00 0F 94 C0", "CheckDeliveryBotDockingLocation (+0x154)", kRead},
    {kReadRiding,       "38 98 9B 02 00 00 0F 94 C0", "CheckDeliveryBotRidingAIMode (+0x29B)", kRead},
    {kReadPlayerRiding, "48 83 EC 28 81 E1 FF FF 1F 00 8B D1 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 74 0C 0F B6 80 52 01 00 00", "IsPlayerRiding (+0x152)", kRead},
    {kVtXf,             "48 8D 41 28 C3", "GameActor transform getter (+0x28)", kRead},
    {kVtHidden,         "40 53 55 56 48 83 EC 20 0F B6 F2 48 8B D9 E8 ?? ?? ?? ?? 48 8B 4B 68 33 ED", "the bot's SetHidden (vt+0x48)", kHold},
    {kVtSleep,          "44 8B 81 88 00 00 00 41 8B C0 D1 E8 24 01 3A C2 74 45", "the actors' SetSleeping (vt+0x50)", kHold},
    {kVtSet,            "C5 F8 10 02 C5 F8 11 41 28 C5 FB 10 4A 10 4C 8D 42 18 4C 8D 49 40 C5 FB 11 49 38", "the bot's transform setter (vt+0x10)", kPose},
    {kTeleport,         "40 53 48 83 EC 20 48 8B 01 48 8B D9 FF 50 10 83 7B 24 02 75 3A 48 8B 43 68", "the actor teleport", kPose},
    {kSetAiMode,        "0F B6 81 99 02 00 00 3A C2 74 0C 88 81 9A 02 00 00 88 91 99 02 00 00 C3", "the bot's AI-mode setter", kCall},
    {kLaunch,           "48 89 5C 24 08 57 48 83 EC 20 0F B6 81 54 01 00 00 0F B6 FA 48 8B D9 84 C0 74 04 3C 03 75 63 80 B9 99 02 00 00 01 C6 81 54 01 00 00 02",
                        "the bot's launch (out of its hangar)", kLaunch_},
};
// the bot class's vtable entries the module calls through
struct VtEntry {
    unsigned off;
    std::uintptr_t fn;
    unsigned group;
};
constexpr VtEntry kVtEntries[] = {{0x10, kVtSet, kPose}, {0x18, kVtXf, kRead}, {0x48, kVtHidden, kHold}, {0x50, kVtSleep, kHold}};
// clang-format on

using FnBool = void (*)(std::uintptr_t actor, std::uint8_t on);
using FnXf = void (*)(std::uintptr_t actor, const WorldTransform* xf);
using FnMode = void (*)(std::uintptr_t actor, std::uint8_t mode);

// ---------------------------------------------------------------- state
int g_role = 0;  // 1 host, 2 guest
R::Gate g_gate = R::Gate::off_solo;
bool g_on = false;
unsigned g_groups = 0, g_checks_ok = 0, g_checks_n = 0;
std::uint32_t g_load = 0xFFFFFFFFu;
double g_now = 0, g_last_full = -1e18, g_last_scan = -1e18, g_last_send = -1e18, g_last_status = -1e18, g_last_empty = -1e18;
std::vector<std::uintptr_t> g_bot_groups;
unsigned g_faults = 0;
// host
struct Prev {
    double pos[3];
    double ms;
};
std::map<std::uint32_t, Prev> g_prev;
std::uint16_t g_seq = 0;
unsigned g_tx = 0, g_tx_fail = 0, g_last_n = 0, g_calls = 0;
bool g_peer_logged = false;
std::uint64_t g_sent_sig = 0;
// guest
struct Rec {
    std::uintptr_t actor = 0;
    std::uint32_t id = 0;
    bool known = false, was_out = false, dispatched = false, mirrored = false, put_ok = false, held_pos_ok = false, launched = false;
    std::uint32_t ours = 0;  // the +0x88 bits we set
    double put[3] = {}, held_pos[3] = {};
    std::uint32_t host_id = 0;  // the host bot it mirrors (sticky)
    int frame_idx = -1;         // its entry in g_frame
};
std::map<std::uint32_t, Rec> g_recs;  // by her actor id
unsigned g_scans = 0;                 // scans since this world load
R::Frame g_frame;
bool g_have_frame = false;
double g_frame_rx = -1e18;
std::uint64_t g_frames = 0, g_frames_bad = 0;
std::vector<int> g_match;  // g_frame entry -> index into g_live (or -1)
R::ErrStats g_err;
unsigned g_dispatch = 0, g_lines = 0, g_self_moved = 0, g_wrong_found = 0, g_wrong_after = 0, g_wrong_after_max = 0, g_unmatched_logged = 0;
unsigned g_set_fail = 0, g_pose_fail = 0, g_poses = 0, g_holds = 0, g_releases = 0, g_launched = 0;
std::map<std::uint32_t, bool> g_unmatched_seen;  // host ids logged as without a copy (this world load)
bool g_linked = false, g_line_posted = false;

struct Live {
    std::uintptr_t actor = 0;
    R::Bot b;
};
std::vector<Live> g_live;

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    if (!msg || !cap) return;
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
}
void GuidHex(const std::uint8_t* g, char* out) {
    static const char* h = "0123456789ABCDEF";
    for (int i = 0; i < 16; ++i) out[2 * i] = h[g[i] >> 4], out[2 * i + 1] = h[g[i] & 15];
    out[32] = 0;
}

bool CallBool(std::uintptr_t actor, std::uintptr_t fn, std::uint8_t on) noexcept {
    __try {
        reinterpret_cast<FnBool>(A(fn))(actor, on);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallXf(std::uintptr_t actor, const WorldTransform& xf) noexcept {
    __try {
        reinterpret_cast<FnXf>(A(kTeleport))(actor, &xf);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallLaunch(std::uintptr_t actor) noexcept {
    __try {
        reinterpret_cast<FnMode>(A(kLaunch))(actor, 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallMode(std::uintptr_t actor, std::uint8_t mode) noexcept {
    __try {
        reinterpret_cast<FnMode>(A(kSetAiMode))(actor, mode);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SamPos(double (&p)[3]) {
    game::Entity* e = nullptr;
    WorldTransform wt{};
    if (!game::TryGetLocalPlayer(&e) || !e || !game::TryGetTransform(e, &wt)) return false;
    p[0] = wt.pos.x, p[1] = wt.pos.y, p[2] = wt.pos.z;
    return R::PosOk(p);
}

// ---------------------------------------------------------------- reading the bots
// One bot actor (its vtable the bot class's). False: not a bot, or unreadable.
bool ReadBot(std::uintptr_t o, R::Bot& b, bool guid = true) {
    static std::uint8_t head[kHead];
    if (!o || !mem::Read(o, head, sizeof(head))) return false;
    std::uintptr_t vt = 0;
    std::memcpy(&vt, head, 8);
    if (vt != A(kBotVt)) return false;
    b = R::Bot{};
    std::memcpy(&b.id, head + kActId, 4);
    b.in_use = head[kActInUse] != 0;
    std::memcpy(&b.state, head + kActState, 4);
    std::memcpy(b.pos, head + kActXf, 24);
    std::memcpy(b.rot, head + kActXf + 0x18, 36);
    std::memcpy(&b.a88, head + kActFlags, 4);
    b.player_riding = head[kBotPlayerRiding];
    b.dock = head[kBotDock];
    b.ai = head[kBotAi];
    b.prev_ai = head[kBotPrevAi];
    b.riding_ai = head[kBotRidingAi];
    std::uintptr_t loc = 0;
    std::memcpy(&loc, head + kActLocator, 8);
    if (guid && loc && mem::DerivesFrom(mem::RttiOf(loc), "GameActorLocator") && mem::Read(loc + 8, b.guid, 16) && !R::GuidZero(b.guid)) b.has_guid = true;
    return true;
}
// The bots of this world: a full registry walk (every 10 s, or when no bot group is known; at most every 2 s) finds the groups
// that hold bots; between them only those groups are read.
void Walk(std::vector<Live>& out) {
    out.clear();
    const std::uintptr_t reg = enemy::CensusRegistry();
    std::int32_t ng = 0;
    if (!reg || !mem::Rd(reg + kRegGroupCount, ng) || ng <= 0 || ng > 512) {
        g_bot_groups.clear();
        return;
    }
    const std::uintptr_t garr = mem::Q(reg + kRegGroups);
    if (!garr) return;
    const bool full = g_now - g_last_full >= 10000 || (g_bot_groups.empty() && g_now - g_last_full >= 2000);
    std::vector<std::uintptr_t> groups;
    std::vector<std::uintptr_t> found;
    std::vector<std::uintptr_t> objs;
    const std::uintptr_t bvt = A(kBotVt);
    // Round 17 (R3, actor_index=1): the full walk as a filter over the shared actor index (the bots by their vtable at the pass, each
    // read again now: its vtable here, ReadBot's header); the walk of its own only while the index is not fresh
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> from_index;  // {group, actor}
    const bool use_index = full && actidx::Take(actidx::Use::botshare, actidx::MaxAgeMs(), "[bots]");
    if (use_index) {
        g_last_full = g_now;
        for (const actidx::Entry& e : actidx::Current()) {
            if (e.vt != bvt) continue;
            from_index.emplace_back(e.grp, e.o);
            if (std::find(groups.begin(), groups.end(), e.grp) == groups.end()) groups.push_back(e.grp);
        }
    } else if (full) {
        g_last_full = g_now;
        groups.resize(static_cast<std::size_t>(ng));
        if (!mem::Read(garr, groups.data(), groups.size() * 8)) return;
    } else groups = g_bot_groups;
    for (const std::uintptr_t g : groups) {
        if (use_index) {
            objs.clear();
            for (const auto& ga : from_index)
                if (ga.first == g) objs.push_back(ga.second);
        } else {
            std::int32_t cnt = 0;
            if (!g || !mem::Rd(g + kGrpCount, cnt) || cnt <= 0 || cnt > 8192) continue;
            const std::uintptr_t arr = mem::Q(g + kGrpActors);
            if (!arr) continue;
            objs.resize(static_cast<std::size_t>(cnt));
            if (!mem::Read(arr, objs.data(), objs.size() * 8)) continue;
        }
        bool any = false;
        for (const std::uintptr_t o : objs) {
            if (!o || mem::Q(o) != bvt) continue;
            any = true;
            Live l;
            l.actor = o;
            if (ReadBot(o, l.b) && l.b.in_use) out.push_back(l);
        }
        if (any) found.push_back(g);
    }
    if (full) g_bot_groups = found;
}

// Her record of a live bot (a new actor under the same id: a fresh record, its old bits forgotten).
Rec& RecOf(const Live& l) {
    Rec& r = g_recs[l.b.id];
    if (r.actor != l.actor) {
        if (r.actor && r.ours) Log("[bots] guest: bot id %06X is a new actor now: our bits forgotten", l.b.id);
        r = Rec{};
        r.actor = l.actor, r.id = l.b.id;
    }
    return r;
}

// The bits a copy should have now (bot_rules: shown + asleep for a mirror, hidden + asleep for any other copy out of its hangar,
// none when not linked).
void ApplyBits(Rec& r, const R::Bot& b, std::uint32_t want) {
    r.ours &= b.a88;  // a bit we set that the game cleared again is no longer ours
    const R::BitsStep s = R::StepBits(b.a88, r.ours, want);
    bool ok = true;
    if (s.set & R::kBitHidden) ok = CallBool(r.actor, kVtHidden, 1) && ok, r.ours |= R::kBitHidden;
    if (s.set & R::kBitAsleep) ok = CallBool(r.actor, kVtSleep, 1) && ok, r.ours |= R::kBitAsleep;
    if (s.clear & R::kBitHidden) ok = CallBool(r.actor, kVtHidden, 0) && ok, r.ours &= ~R::kBitHidden;
    if (s.clear & R::kBitAsleep) ok = CallBool(r.actor, kVtSleep, 0) && ok, r.ours &= ~R::kBitAsleep;
    if (!ok && ++g_set_fail <= 4) Log("[bots] guest: bot id %06X: a hide / sleep call FAULTED (left as the game had it)", r.id);
    if (s.set && !s.clear) ++g_holds;
    if (s.clear) ++g_releases;
}
// Release every bit we set (the link gone, a reset): only on the same in-use actor.
void ReleaseAll(const char* why) {
    unsigned n = 0;
    for (auto& kv : g_recs) {
        Rec& r = kv.second;
        if (!r.ours) {
            r.mirrored = false;
            continue;
        }
        R::Bot b;
        if (ReadBot(r.actor, b) && b.in_use && b.id == r.id) {
            const std::uint32_t c = R::ReleaseBits(b.a88, r.ours);
            if (c & R::kBitHidden) CallBool(r.actor, kVtHidden, 0);
            if (c & R::kBitAsleep) CallBool(r.actor, kVtSleep, 0);
            ++n;
        }
        r.ours = 0, r.mirrored = false, r.held_pos_ok = false;
    }
    if (n) Log("[bots] guest: released %u bot(s) of her world (%s): each runs as her own world's again", n, why);
}

void PostDispatchLine() {
    char name[64] = {};
    link::PeerName(name, sizeof(name), nullptr, nullptr);
    char line[160];
    std::snprintf(line, sizeof(line), "Bot dispatch is on hold in co-op: the bots belong to %s's world", name[0] ? name : "the host");
    const bool q = nativeui::Post(line);
    ++g_lines;
    Log("[bots] guest: native info log: \"%s\"%s", line, q ? " (queued)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)");
}

// ---------------------------------------------------------------- the host
void HostTick() {
    if (g_now - g_last_send < R::kSendGapMs) return;
    g_last_send = g_now;
    if (!scene::PeerTakesBots()) {
        if (scene::PeerHelloKnown() && !g_peer_logged) {
            g_peer_logged = true;
            Log("[bots] host: the guest does not take BOT1 (no kCap2Bots in her scene CAPS: an older build, or bot_sync=0 / host_save=0 there): nothing sent");
        }
        return;
    }
    g_peer_logged = false;
    Walk(g_live);
    double sam[3] = {};
    const bool have_sam = SamPos(sam);
    struct Pick {
        int i;
        double d;
    };
    std::vector<Pick> picks;
    for (int i = 0; i < static_cast<int>(g_live.size()); ++i) {
        const R::Bot& b = g_live[static_cast<std::size_t>(i)].b;
        if (!R::Out(b) || !R::PosOk(b.pos)) continue;
        double d = have_sam ? R::Dist(b.pos, sam) : 0;
        if (d > R::kSendM) continue;
        // more than two players: the bots nearest to any of them go first when there are more than one message holds
        for (unsigned k = 0; have_sam && link::Slots() > 1 && k < link::Slots(); ++k)
            if (double at[3]; link::GuestPlace(k, at) && R::Dist(b.pos, at) < d) d = R::Dist(b.pos, at);
        picks.push_back({i, d});
    }
    std::sort(picks.begin(), picks.end(), [](const Pick& a, const Pick& b) { return a.d < b.d; });
    if (picks.size() > R::kMaxBots) picks.resize(R::kMaxBots);
    if (picks.empty() && g_now - g_last_empty < 1000) return;  // nothing out: an empty BOT1 once a second
    if (picks.empty()) g_last_empty = g_now;
    R::Frame f;
    f.seq = ++g_seq;
    f.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(g_now) & 0xFFFFFFFFu);
    f.n = static_cast<std::uint8_t>(picks.size());
    std::uint64_t sig = picks.size();
    for (std::size_t k = 0; k < picks.size(); ++k) {
        const R::Bot& b = g_live[static_cast<std::size_t>(picks[k].i)].b;
        float vel[3] = {};
        const auto pv = g_prev.find(b.id);
        if (pv != g_prev.end()) R::Velocity(pv->second.pos, pv->second.ms, b.pos, g_now, vel);
        Prev np;
        for (int a = 0; a < 3; ++a) np.pos[a] = b.pos[a];
        np.ms = g_now;
        g_prev[b.id] = np;
        f.e[k] = R::EntryOf(b, vel);
        sig = sig * 1000003u + b.id * 31u + b.ai * 7u + b.dock * 3u + b.player_riding;
    }
    std::uint8_t buf[R::kMaxSize];
    const std::size_t n = R::Encode(f, buf, sizeof(buf));
    if (!n || !link::SendCombat(buf, n)) {
        if (++g_tx_fail <= 4) Log("[bots] host: BOT1 not sent (%s)", n ? "the link refused it" : "a field out of range");
        return;
    }
    ++g_tx;
    g_last_n = f.n;
    if (sig != g_sent_sig || g_tx == 1) {
        g_sent_sig = sig;
        Log("[bots] host: BOT1 #%u: %u bot(s) out%s", g_tx, f.n, f.n ? ":" : " (none out of its hangar)");
        for (unsigned k = 0; k < f.n; ++k) {
            const R::Entry& e = f.e[k];
            char gh[33];
            GuidHex(e.guid, gh);
            Log("[bots] host:   bot id %06X g:%s ai %s riding %s dock %s owner %s%s at (%.1f, %.1f, %.1f) %.1f m", e.id, gh, R::AiText(e.ai), R::RidingText(e.riding_ai),
                R::DockText(e.dock), (e.flags & R::kFlagOwnerSender) ? "host (follows his Sam)" : "none", (e.flags & R::kFlagRiding) ? " (he rides it)" : "", e.pos[0], e.pos[1],
                e.pos[2], picks[k].d);
        }
    }
}

// ---------------------------------------------------------------- the guest
void Rematch() {
    g_match.assign(g_have_frame ? g_frame.n : 0, -1);
    for (auto& kv : g_recs) kv.second.frame_idx = -1;
    if (!g_have_frame || !g_frame.n) return;
    std::vector<R::Copy> copies;
    std::vector<std::size_t> live_of;
    for (std::size_t i = 0; i < g_live.size(); ++i) {
        const R::Bot& b = g_live[i].b;
        R::Copy c;
        c.id = b.id, c.has_guid = b.has_guid;
        std::memcpy(c.guid, b.guid, 16);
        for (int a = 0; a < 3; ++a) c.pos[a] = b.pos[a];
        // the nearest-copy rule takes only copies out of their hangars (a GUID match takes any)
        if (!R::Out(b) && !b.has_guid) continue;
        copies.push_back(c);
        live_of.push_back(i);
    }
    std::uint32_t sticky[R::kMaxBots] = {};
    for (unsigned i = 0; i < g_frame.n; ++i)
        for (const auto& kv : g_recs)
            if (kv.second.host_id && kv.second.host_id == g_frame.e[i].id) sticky[i] = kv.first;
    const std::vector<int> m = R::MatchAll(g_frame, copies, sticky);
    for (unsigned i = 0; i < g_frame.n; ++i) {
        int li = m[i] >= 0 ? static_cast<int>(live_of[static_cast<std::size_t>(m[i])]) : -1;
        if (li >= 0) {
            const R::Bot& b = g_live[static_cast<std::size_t>(li)].b;
            const bool by_guid = (g_frame.e[i].flags & R::kFlagGuid) && b.has_guid && R::GuidEq(b.guid, g_frame.e[i].guid);
            if (!by_guid && !R::Out(b)) li = -1;  // in her hangar and no GUID match: not adopted
        }
        g_match[i] = li;
        if (li < 0) {
            if (!g_unmatched_seen[g_frame.e[i].id]) {
                g_unmatched_seen[g_frame.e[i].id] = true;
                ++g_unmatched_logged;
                char gh[33];
                GuidHex(g_frame.e[i].guid, gh);
                Log("[bots] guest: the host's bot id %06X g:%s (ai %s, dock %s) at (%.1f, %.1f, %.1f) has no copy in her world here: not drawn", g_frame.e[i].id, gh,
                    R::AiText(g_frame.e[i].ai), R::DockText(g_frame.e[i].dock), g_frame.e[i].pos[0], g_frame.e[i].pos[1], g_frame.e[i].pos[2]);
            }
            continue;
        }
        const Live& l = g_live[static_cast<std::size_t>(li)];
        Rec& r = RecOf(l);
        if (r.host_id != g_frame.e[i].id) {
            char gh[33];
            GuidHex(l.b.guid, gh);
            Log("[bots] guest: her bot id %06X g:%s (dock %s) mirrors the host's bot id %06X (ai %s, owner %s): shown, asleep, posed at his place", l.b.id, gh,
                R::DockText(l.b.dock), g_frame.e[i].id, R::AiText(g_frame.e[i].ai), (g_frame.e[i].flags & R::kFlagOwnerSender) ? "the host" : "none");
        }
        r.host_id = g_frame.e[i].id;
        r.frame_idx = static_cast<int>(i);
    }
}

void DrainFrames() {
    std::uint8_t buf[link::kBotMax];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    bool got = false;
    while (link::PopBot(buf, sizeof(buf), n, gen)) {
        R::Frame f;
        if (!R::Decode(buf, n, f)) {
            if (++g_frames_bad <= 4) Log("[bots] guest: a BOT1 of %zu bytes did not decode: dropped", n);
            continue;
        }
        ++g_frames;
        // the place error: her mirror's place now against the host's place in this new frame (same bot)
        for (unsigned i = 0; i < f.n; ++i)
            for (auto& kv : g_recs) {
                Rec& r = kv.second;
                if (!r.mirrored || r.host_id != f.e[i].id) continue;
                R::Bot b;
                if (ReadBot(r.actor, b, false) && b.in_use && b.id == r.id && R::PosOk(b.pos)) g_err.Add(R::Dist(b.pos, f.e[i].pos));
            }
        g_frame = f;
        g_have_frame = true;
        g_frame_rx = g_now;
        got = true;
        if (g_frames == 1) Log("[bots] guest: first BOT1 from the host: %u bot(s) out", f.n);
    }
    if (got) {
        Walk(g_live);
        Rematch();
    }
}

void GuestScan(bool linked) {
    double sam[3] = {};
    const bool have_sam = SamPos(sam);
    Walk(g_live);
    if (g_have_frame) Rematch();
    ++g_scans;
    const bool fresh = g_have_frame && g_now - g_frame_rx <= R::kStaleMs;
    unsigned awake_found = 0;
    for (const Live& l : g_live) {
        const R::Bot& b = l.b;
        Rec& r = RecOf(l);
        const bool out = R::Out(b);
        // her dispatch (only while linked): out now, in her hangar before; or first seen out near her after her world settled
        const double dsam = have_sam && R::PosOk(b.pos) ? R::Dist(b.pos, sam) : -1;
        if (linked && !r.dispatched && !r.mirrored && !r.launched && R::IsDispatch(r.known, r.was_out, out, g_scans, dsam)) {
            r.dispatched = true;
            ++g_dispatch;
            Log("[bots] guest: her bot id %06X came out of her hangar (ai %s, dock %s) while linked: her dispatch is REFUSED (held hidden and asleep in her sandbox)",
                b.id, R::AiText(b.ai), R::DockText(b.dock));
            if (!g_line_posted) g_line_posted = true, PostDispatchLine();  // ONE line per link session
        }
        r.known = true, r.was_out = out;
        if (linked && R::WrongSam(b)) ++awake_found;
        const bool mirror = linked && fresh && r.frame_idx >= 0 && g_frame.n > static_cast<unsigned>(r.frame_idx) && (g_groups & kPose);
        if (mirror != r.mirrored) r.put_ok = false, r.held_pos_ok = false;
        r.mirrored = mirror;
        // a mirror whose copy is still in her hangar does not exist to be drawn: posed at his place and brought out with the game's
        // own launch (the autobot's), realized; held asleep from here on (her sandbox only)
        if (mirror && !out && !r.launched && (g_groups & kLaunch_)) {
            const R::Entry& e = g_frame.e[r.frame_idx];
            WorldTransform xf{};
            xf.pos.x = e.pos[0], xf.pos.y = e.pos[1], xf.pos.z = e.pos[2];
            std::memcpy(&xf.rot, e.rot, sizeof(e.rot));
            const bool placed = CallXf(r.actor, xf), ok = placed && CallLaunch(r.actor);
            r.launched = true;
            ++g_launched;
            R::Bot nb;
            const bool rd = ReadBot(r.actor, nb, false);
            Log("[bots] guest: her copy bot id %06X was in her hangar: placed at the host's bot and launched with the game's own launch %s (dock %s, state %d)", b.id,
                ok ? "ok" : "FAULTED", rd ? R::DockText(nb.dock) : "?", rd ? nb.state : -1);
        }
        const std::uint32_t want = !linked ? 0 : mirror ? R::WantBits(true) : out ? R::WantBits(false) : 0;
        ApplyBits(r, b, want);
        // a held copy that moves by itself (it should not: asleep)
        if (linked && !mirror && out && R::PosOk(b.pos)) {
            if (!r.held_pos_ok) {
                for (int a = 0; a < 3; ++a) r.held_pos[a] = b.pos[a];
                r.held_pos_ok = true;
            } else if (R::Dist(r.held_pos, b.pos) > R::kMovedM) {
                if (++g_self_moved <= 4)
                    Log("[bots] guest: held bot id %06X moved by itself %.1f m (a88 0x%X, ai %s)", b.id, R::Dist(r.held_pos, b.pos), b.a88, R::AiText(b.ai));
                for (int a = 0; a < 3; ++a) r.held_pos[a] = b.pos[a];
            }
        }
    }
    g_wrong_found += awake_found;
    // the check after the hold: an out Follow bot of her world still awake follows HER Sam (the wrong Sam)
    unsigned awake_after = 0;
    if (linked)
        for (const Live& l : g_live) {
            R::Bot b;
            if (ReadBot(l.actor, b, false) && R::WrongSam(b)) {
                ++awake_after;
                if (g_wrong_after + awake_after <= 4) Log("[bots] guest: bot id %06X is out in Follow mode and AWAKE after the hold (a88 0x%X)", b.id, b.a88);
            }
        }
    g_wrong_after += awake_after;
    g_wrong_after_max = (std::max)(g_wrong_after_max, awake_after);
}

// Every tick: each mirror posed at the host's place (extrapolated along his velocity).
void PoseMirrors() {
    if (!(g_groups & kPose) || !g_have_frame) return;
    const double age = g_now - g_frame_rx;
    if (age > R::kStaleMs) return;
    for (auto& kv : g_recs) {
        Rec& r = kv.second;
        if (!r.mirrored || r.frame_idx < 0 || static_cast<unsigned>(r.frame_idx) >= g_frame.n) continue;
        const R::Entry& e = g_frame.e[r.frame_idx];
        R::Bot b;
        if (!ReadBot(r.actor, b, false) || !b.in_use || b.id != r.id) {
            r.mirrored = false;
            continue;
        }
        if (r.put_ok && R::PosOk(b.pos) && R::Dist(r.put, b.pos) > R::kMovedM) {
            if (++g_self_moved <= 4) Log("[bots] guest: mirror bot id %06X moved by itself %.1f m between two poses (a88 0x%X)", b.id, R::Dist(r.put, b.pos), b.a88);
        }
        double p[3];
        R::Extrapolate(e, age, p);
        WorldTransform xf{};
        xf.pos.x = p[0], xf.pos.y = p[1], xf.pos.z = p[2];
        std::memcpy(&xf.rot, e.rot, sizeof(e.rot));
        if (!CallXf(r.actor, xf)) {
            r.mirrored = false;
            if (++g_pose_fail <= 4) Log("[bots] guest: the teleport of mirror bot id %06X FAULTED: left where it is", r.id);
            continue;
        }
        ++g_poses;
        for (int a = 0; a < 3; ++a) r.put[a] = p[a];
        r.put_ok = true;
    }
}

void StatusLine(char* msg, std::size_t cap) {
    unsigned out = 0, held = 0, mirrored = 0;
    for (const Live& l : g_live) out += R::Out(l.b) ? 1u : 0u;
    for (const auto& kv : g_recs) held += kv.second.ours && !kv.second.mirrored ? 1u : 0u, mirrored += kv.second.mirrored ? 1u : 0u;
    std::uint64_t rx = 0, drop = 0;
    link::BotCounts(&rx, &drop);
    char line[512];
    if (g_role == 1)
        std::snprintf(line, sizeof(line), "[bots] host: status: %s; bots %zu (out %u); BOT1 sent %u (last %u bot(s); failed %u); the guest takes BOT1 %d; dev calls %u", g_on ? "on" : R::GateText(g_gate),
                      g_live.size(), out, g_tx, g_last_n, g_tx_fail, scene::PeerTakesBots() ? 1 : 0, g_calls);
    else
        std::snprintf(line, sizeof(line),
                      "[bots] guest: status: %s; linked %d; bots %zu (out %u, held %u, mirrored %u); BOT1 %llu (bad %llu, rx %llu, dropped %llu; last %u host bot(s), age %.0f ms); "
                      "place error p50 %.2f p95 %.2f max %.2f m (%llu); wrong_sam found %u, after hold %u (max %u); self-moved %u; dispatch refused %u (lines %u); poses %u (faults %u, %u)",
                      g_on ? "on" : R::GateText(g_gate), g_linked ? 1 : 0, g_live.size(), out, held, mirrored, static_cast<unsigned long long>(g_frames),
                      static_cast<unsigned long long>(g_frames_bad), static_cast<unsigned long long>(rx), static_cast<unsigned long long>(drop), g_have_frame ? g_frame.n : 0,
                      g_have_frame ? g_now - g_frame_rx : -1.0, R::Percentile(g_err.v, 0.5), R::Percentile(g_err.v, 0.95), static_cast<double>(g_err.max),
                      static_cast<unsigned long long>(g_err.n), g_wrong_found, g_wrong_after, g_wrong_after_max, g_self_moved, g_dispatch, g_lines, g_poses, g_pose_fail, g_set_fail);
    Log("%s", line);
    Put(msg, cap, "%s", line + 7);
}

void CensusLines(double (&sam)[3], bool have_sam) {
    Log("[bots] %s: census: %zu bot(s) in use in this world (bot groups %zu)", RoleName(), g_live.size(), g_bot_groups.size());
    for (const Live& l : g_live) {
        const R::Bot& b = l.b;
        char gh[33] = "-";
        if (b.has_guid) GuidHex(b.guid, gh);
        const auto it = g_recs.find(b.id);
        Log("[bots] %s:   bot id %06X g:%s ai %s (prev %s) riding %s dock %s player_riding %u a88 0x%X state %d at (%.2f, %.2f, %.2f) hdg %.0f%s%s", RoleName(), b.id, gh,
            R::AiText(b.ai), R::AiText(b.prev_ai), R::RidingText(b.riding_ai), R::DockText(b.dock), b.player_riding, b.a88, b.state, b.pos[0], b.pos[1], b.pos[2],
            std::atan2(b.rot[3], b.rot[4]) * 57.29577951308232, have_sam ? "" : " (no Sam)",
            it != g_recs.end() && it->second.mirrored ? " MIRROR" : it != g_recs.end() && it->second.ours ? " HELD" : "");
        if (have_sam) Log("[bots] %s:     %.1f m from Sam", RoleName(), R::Dist(b.pos, sam));
    }
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = R::GateOf(g_role, cfg.host_save, cfg.bot_sync);
    if (g_gate != R::Gate::on) {
        if (g_role) Log("[bots] %s: bot sync %s", RoleName(), R::GateText(g_gate));
        return;
    }
    unsigned groups = kRead | kHold | kPose | kCall | kLaunch_;
    // the class
    ++g_checks_n;
    const std::uintptr_t getter = A(kBotGetter);
    const char* nm = mem::RttiName(A(kBotRtti));
    if (mem::Q(A(kBotVt)) == getter && mem::CodeMatches(getter, "48 8D 05 ?? ?? ?? ?? C3") && mem::RipTarget(getter, 3, 7) == A(kBotRtti) && nm &&
        std::strcmp(nm, "DSDeliveryBotGameActor") == 0)
        ++g_checks_ok;
    else {
        groups = 0;
        Log("[bots] %s: the class DSDeliveryBotGameActor (vtable 0x%llX) byte check FAILED: bot sync OFF", RoleName(), static_cast<unsigned long long>(kBotVt));
    }
    for (const Site& s : kSites) {
        ++g_checks_n;
        if (mem::CodeMatches(A(s.va), s.sig)) {
            ++g_checks_ok;
            continue;
        }
        groups &= ~s.group;
        Log("[bots] %s: %s (0x%llX) byte check FAILED", RoleName(), s.name, static_cast<unsigned long long>(s.va));
    }
    for (const VtEntry& v : kVtEntries) {
        ++g_checks_n;
        if (mem::Q(A(kBotVt) + v.off) == A(v.fn)) {
            ++g_checks_ok;
            continue;
        }
        groups &= ~v.group;
        Log("[bots] %s: the bot vtable +0x%X is not 0x%llX: byte check FAILED", RoleName(), v.off, static_cast<unsigned long long>(v.fn));
    }
    if (!(groups & kRead)) groups = 0;
    if (!(groups & kHold)) groups &= ~kPose;  // a mirror is held asleep too
    g_groups = groups;
    g_on = g_role == 1 ? (groups & kRead) != 0 : (groups & kHold) != 0;
    if (g_role == 1)
        Log("[bots] host: bot sync %s (%u/%u byte checks ok): his bots out of their hangars go to the guest as BOT1 (5 a second, nearest 8); his world is not changed; dev "
            "call %s",
            g_on ? "on" : "OFF", g_checks_ok, g_checks_n, (groups & kCall) ? "ok" : "OFF");
    else
        Log("[bots] guest: bot sync %s (%u/%u byte checks ok): while linked her bots out of their hangars are held hidden and asleep in her sandbox, her own dispatch is "
            "refused (one line in her info log); mirrors of the host's bots %s",
            g_on ? "on" : "OFF", g_checks_ok, g_checks_n, (groups & kPose) ? "on" : "OFF");
}

bool Takes() noexcept { return g_on; }

void Tick(double now_ms) noexcept {
    if (!g_on) return;
    g_now = now_ms;
    std::uint32_t lc = 0;
    const bool ready = coop::WorldReady(&lc);
    if (lc != g_load) {
        if (g_load != 0xFFFFFFFFu && (!g_recs.empty() || !g_prev.empty()))
            Log("[bots] %s: a world load: %zu bot record(s) forgotten (no call on the old actors)", RoleName(), g_recs.size());
        g_load = lc;
        g_recs.clear(), g_prev.clear(), g_bot_groups.clear(), g_live.clear(), g_match.clear(), g_unmatched_seen.clear();
        g_scans = 0, g_last_full = -1e18, g_have_frame = false;
    }
    if (!ready) {
        std::uint8_t buf[link::kBotMax];
        std::size_t n = 0;
        std::uint32_t gen = 0;
        while (g_role == 2 && link::PopBot(buf, sizeof(buf), n, gen)) {
        }  // no world: his frames are stale by the time it is there
        return;
    }
    if (g_role == 1) {
        HostTick();
    } else {
        const bool linked = scene::PeerHelloKnown();
        if (linked != g_linked) {
            Log("[bots] guest: %s", linked ? "linked: her bots out of their hangars are held from now on" : "the link is gone: her bots run as her own world's again");
            if (!linked) ReleaseAll("the link is gone"), g_have_frame = false;
            g_line_posted = false;
            g_linked = linked;
        }
        DrainFrames();
        if (g_now - g_last_scan >= R::kScanGapMs) {
            g_last_scan = g_now;
            GuestScan(linked);
        }
        if (linked) PoseMirrors();
    }
    if (g_now - g_last_status >= 5000 && (scene::PeerHelloKnown() || scene::LaterListens() || !g_live.empty())) {
        g_last_status = g_now;
        if (g_role == 1) Walk(g_live);
        StatusLine(nullptr, 0);
    }
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (!g_on) return Put(msg, cap, "bots: %s", g_role ? (g_gate == R::Gate::on ? "OFF (a byte check failed)" : R::GateText(g_gate)) : "solo: off"), false;
    g_now = link::NowMsPrecise();
    if (!coop::WorldReady(nullptr)) return Put(msg, cap, "bots: no world"), false;
    Walk(g_live);
    double sam[3] = {};
    const bool have_sam = SamPos(sam);
    if (op == 0) {
        StatusLine(msg, cap);
        return true;
    }
    if (op == 1) {
        CensusLines(sam, have_sam);
        Put(msg, cap, "bots: %zu bot(s) in this world", g_live.size());
        return true;
    }
    if (op == 2) {
        if (g_role != 1) return Put(msg, cap, "bots 2: the host only"), false;
        if (!(g_groups & kLaunch_)) return Put(msg, cap, "bots 2: the launch's byte check failed"), false;
        if (!dev::Enabled() || dev::RealSaveRefusal() || !automation::SavesRedirected()) return Put(msg, cap, "bots 2: dev tools and redirected saves only"), false;
        if (!(g_groups & kCall)) return Put(msg, cap, "bots 2: the AI-mode setter's byte check failed"), false;
        if (!have_sam) return Put(msg, cap, "bots 2: no Sam"), false;
        const double radius = v[1] > 0 ? v[1] : 60.0;
        int best = -1;
        double bd = radius;
        for (int i = 0; i < static_cast<int>(g_live.size()); ++i) {
            const R::Bot& b = g_live[static_cast<std::size_t>(i)].b;
            if (!R::PosOk(b.pos)) continue;
            const double d = R::Dist(b.pos, sam);
            if (d <= bd) bd = d, best = i;
        }
        if (best < 0) {
            Log("[bots] host: dev call: no bot within %.0f m of his Sam (%zu in this world)", radius, g_live.size());
            return Put(msg, cap, "bots 2: no bot within %.0f m", radius), false;
        }
        const Live& l = g_live[static_cast<std::size_t>(best)];
        bool launched = false, ok = true;
        if (!R::Out(l.b)) {
            // in its hangar: placed 3 m beside his Sam, then the game's own launch (the autobot's order: place, then launch)
            game::Entity* e = nullptr;
            WorldTransform wt{};
            if (game::TryGetLocalPlayer(&e) && e && game::TryGetTransform(e, &wt)) {
                wt.pos.x += 3.0;
                ok = CallXf(l.actor, wt) && CallLaunch(l.actor);
                launched = true;
            }
        }
        ok = CallMode(l.actor, R::kFollow) && ok;
        R::Bot after;
        const bool read = ReadBot(l.actor, after);
        ++g_calls;
        Log("[bots] host: dev call: bot id %06X (%.1f m; dock %s, a88 0x%X, state %d)%s: the game's AI-mode setter %s -> %s (was %s); now dock %s, state %d%s", l.b.id, bd,
            R::DockText(l.b.dock), l.b.a88, l.b.state, launched ? ": placed beside his Sam and launched out of its hangar (the game's own launch)" : "", R::AiText(R::kFollow),
            read ? R::AiText(after.ai) : "?", R::AiText(l.b.ai), read ? R::DockText(after.dock) : "?", read ? after.state : -1, ok ? "" : " (FAULT)");
        Put(msg, cap, "bots 2: bot id %06X %s -> %s", l.b.id, R::AiText(l.b.ai), read ? R::AiText(after.ai) : "?");
        return ok && read && after.ai == R::kFollow && R::Out(after);
    }
    if (op == 3) {
        const double p50 = R::Percentile(g_err.v, 0.5), p95 = R::Percentile(g_err.v, 0.95);
        Log("[bots] %s: place error: p50 %.2f p95 %.2f max %.2f m over %llu sample(s)%s", RoleName(), p50, p95, static_cast<double>(g_err.max),
            static_cast<unsigned long long>(g_err.n), v[1] == 1 ? " (reset)" : "");
        Put(msg, cap, "bots 3: place error p50 %.2f p95 %.2f max %.2f m (%llu)", p50, p95, static_cast<double>(g_err.max), static_cast<unsigned long long>(g_err.n));
        if (v[1] == 1) g_err.Clear();
        return true;
    }
    if (op == 4) {
        // the guest: her own dispatch, simulated (her nearest bot in her hangar placed 3 m beside her Sam and launched with the
        // game's own launch); the next scan sees it come out and refuses it. Her sandbox only.
        if (g_role != 2) return Put(msg, cap, "bots 4: the guest only"), false;
        if (!dev::Enabled() || dev::RealSaveRefusal() || !automation::SavesRedirected()) return Put(msg, cap, "bots 4: dev tools and redirected saves only"), false;
        if (!(g_groups & kLaunch_) || !(g_groups & kPose)) return Put(msg, cap, "bots 4: the launch's byte check failed"), false;
        if (!have_sam) return Put(msg, cap, "bots 4: no Sam"), false;
        const double radius = v[1] > 0 ? v[1] : 60.0;
        int best = -1;
        double bd = radius;
        for (int i = 0; i < static_cast<int>(g_live.size()); ++i) {
            const R::Bot& b = g_live[static_cast<std::size_t>(i)].b;
            if (R::Out(b) || !R::PosOk(b.pos)) continue;
            const double d = R::Dist(b.pos, sam);
            if (d <= bd) bd = d, best = i;
        }
        if (best < 0) return Put(msg, cap, "bots 4: no bot in her hangar within %.0f m", radius), false;
        const Live& l = g_live[static_cast<std::size_t>(best)];
        game::Entity* e = nullptr;
        WorldTransform wt{};
        if (!game::TryGetLocalPlayer(&e) || !e || !game::TryGetTransform(e, &wt)) return Put(msg, cap, "bots 4: no Sam"), false;
        wt.pos.x += 3.0;
        const bool ok = CallXf(l.actor, wt) && CallLaunch(l.actor);
        R::Bot after;
        const bool read = ReadBot(l.actor, after, false);
        Log("[bots] guest: dev dispatch: her bot id %06X (%.1f m; dock %s) placed beside her Sam and launched %s: now dock %s, state %d", l.b.id, bd, R::DockText(l.b.dock),
            ok ? "ok" : "FAULTED", read ? R::DockText(after.dock) : "?", read ? after.state : -1);
        Put(msg, cap, "bots 4: bot id %06X launched %s", l.b.id, ok ? "ok" : "FAULTED");
        return ok && read && R::Out(after);
    }
    return Put(msg, cap, "bots: unknown op %d (0 status, 1 census, 2 call, 3 place error, 4 her dispatch)", op), false;
}

}  // namespace st::botshare
