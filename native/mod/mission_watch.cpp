// The mission steps and the guest's hold. See mission_watch.hpp.
#include "mission_watch.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "coop_session.hpp"
#include "log.hpp"
#include "mission_rules.hpp"
#include "order_relay.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "story_state.hpp"

namespace st::missionwatch {
namespace {
namespace mem = partner::mem;
namespace mr = missionrules;
namespace sr = scenerules;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

constexpr std::uintptr_t kRun = 0x1433A5B50;       // u64 (HandlerEntry*, args, ret): one mission graph handler run
constexpr std::uintptr_t kMsGlobal = 0x147C0AFF8;  // DSMissionSystem*
constexpr std::uintptr_t kMsGlobal2 = 0x147C0AFF0; // the broadcasts' owner (0x14268B820, 0x142CBA8E0: [it]+0x38 too)
constexpr std::uintptr_t kSvcLoad = 0x1433C4E26;   // mov rcx,[kMsGlobal] ... mov rcx,[rcx+0x38]: the graph service
constexpr std::uintptr_t kSvcLoad2 = 0x14268B85C;  // mov rcx,[kMsGlobal2] ... mov rcx,[rcx+0x38]: the player's broadcast
constexpr std::uintptr_t kMsGraphService = 0x38;   // DSMissionSystem +0x38: DSMissionGraphService*
constexpr std::uintptr_t kSvcMap = 0x08;           // the service's map: entries {u32 used, pad, u64 mission id, graph*} (0x18)
constexpr std::uintptr_t kSvcMapBound = 0x14;      // its slot count (the broadcast's loop bound)
constexpr std::uintptr_t kGraphCount = 0x20, kGraphHandlers = 0x28;  // the graph's handler array (0x28-byte entries)
constexpr std::uintptr_t kEntrySize = 0x28, kMapEntrySize = 0x18;
constexpr std::uintptr_t kHandlerHash = 0x20;      // the handler resource's message hash

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kRun, "40 53 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 30 48 8B 41 10 48 8B D9 48 89 54 24 20 4C 89 44 24 28 48 85 C0 75 26 E8 ?? ?? ?? ??",
     "the handler run 0x1433A5B50"},
    {0x1433A5C3C, "48 63 46 14 33 DB 85 C0 7E 1D 48 8B D0 33 C9 48 8B 46 08 90 83 38 00 75 0E FF C3 48 FF C1 48 83 C0 18 48 3B CA 7C ED 3B 5E 14",
     "the service's map walk 0x1433A5C3C"},
    {0x1433A5C80, "48 63 C3 45 33 C0 33 D2 48 8D 0C 40 48 8B 46 08 4C 8B 4C C8 10 4C 8B 5C C8 08 49 63 41 20 85 C0 7E 78 4D 8B 51 28 4C 8B C8 49 8B CA 0F 1F 40 00 48 8B 01 48 85 C0 75 07 B8 FF FF FF FF EB 03 8B 40 20",
     "the graph's handler walk 0x1433A5C80"},
    {kSvcLoad, "48 8B 0D ?? ?? ?? ?? 4C 8D 44 24 20 45 33 C9 8B D6 48 8B 49 38 E8", "the graph service load 0x1433C4E26"},
    {kSvcLoad2, "48 8B 0D ?? ?? ?? ?? 4C 8D 44 24 20 89 7C 24 28 45 33 C9 8B D3 48 8B 49 38 E8", "the broadcast's service load 0x14268B85C"},
};
// clang-format on

using FnRun = std::uint64_t (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t);
FnRun o_run = nullptr;
std::atomic<bool> g_on{false};
std::atomic<bool> g_hold{false};       // mission_hold (the guest; Command 1 toggles it in hidden runs)
std::atomic<unsigned> g_calls{0}, g_refused{0}, g_ahead{0}, g_unresolved{0};
std::atomic<ULONGLONG> g_note_until{0};
std::atomic<int> g_note_order{0};
int g_role = 0;  // 1 host, 2 guest
bool g_dev = false;

// ---- the entry -> (mission, message) cache (any thread, under its lock)
struct Ident {
    std::uint64_t mission = 0;  // 0: a global handler or not resolved
    std::uint32_t msg = 0;
};
struct Slot {
    std::uintptr_t entry = 0;
    unsigned gen = 0;
    Ident id;
};
constexpr unsigned kSlots = 1024;
SRWLOCK g_cache_lock = SRWLOCK_INIT;
Slot g_cache[kSlots];
std::atomic<unsigned> g_cache_gen{1};

std::uint32_t MsgOf(std::uintptr_t entry) noexcept {
    const std::uintptr_t res = mem::Q(entry);
    std::uint32_t h = 0xFFFFFFFFu;
    if (res) mem::Rd(res + kHandlerHash, h);
    return h;
}

// The mission whose graph holds this handler entry in the graph service `svc`: one walk of its map (one read per used slot).
std::uint64_t MissionIn(std::uintptr_t svc, std::uintptr_t entry) noexcept {
    const std::uintptr_t map = svc ? mem::Q(svc + kSvcMap) : 0;
    std::int32_t bound = 0;
    if (!map || !mem::Rd(svc + kSvcMapBound, bound) || bound <= 0 || bound > 16384) return 0;
    constexpr int kChunk = 128;
    std::uint8_t buf[kChunk * kMapEntrySize];
    for (int base = 0; base < bound; base += kChunk) {
        const int n = bound - base < kChunk ? bound - base : kChunk;
        if (!mem::Read(map + static_cast<std::uintptr_t>(base) * kMapEntrySize, buf, static_cast<std::size_t>(n) * kMapEntrySize)) return 0;
        for (int i = 0; i < n; ++i) {
            const std::uint8_t* e = buf + static_cast<std::size_t>(i) * kMapEntrySize;
            std::uint32_t used = 0;
            std::uint64_t id = 0;
            std::uintptr_t graph = 0;
            std::memcpy(&used, e, 4);
            std::memcpy(&id, e + 8, 8);
            std::memcpy(&graph, e + 0x10, 8);
            if (!used || !graph) continue;
            std::uint8_t g[16];
            if (!mem::Read(graph + kGraphCount, g, sizeof(g))) continue;
            std::int32_t cnt = 0;
            std::uintptr_t arr = 0;
            std::memcpy(&cnt, g, 4);
            std::memcpy(&arr, g + 8, 8);
            if (cnt <= 0 || cnt > 4096 || !arr || entry < arr) continue;
            const std::uintptr_t off = entry - arr;
            if (off < static_cast<std::uintptr_t>(cnt) * kEntrySize && off % kEntrySize == 0) return id;
        }
    }
    return 0;
}
// The two owners' +0x38 (the same service, or two: both walked).
void Services(std::uintptr_t* a, std::uintptr_t* b) noexcept {
    const std::uintptr_t m1 = mem::Q(A(kMsGlobal)), m2 = mem::Q(A(kMsGlobal2));
    *a = m1 ? mem::Q(m1 + kMsGraphService) : 0;
    *b = m2 ? mem::Q(m2 + kMsGraphService) : 0;
    if (*b == *a) *b = 0;
}
std::uint64_t MissionOf(std::uintptr_t entry) noexcept {
    std::uintptr_t s1 = 0, s2 = 0;
    Services(&s1, &s2);
    const std::uint64_t id = MissionIn(s1, entry);
    return id ? id : MissionIn(s2, entry);
}

Ident Resolve(std::uintptr_t entry) noexcept {
    const unsigned gen = g_cache_gen.load();
    const unsigned h = static_cast<unsigned>((entry >> 3) * 2654435761u) % kSlots;
    AcquireSRWLockShared(&g_cache_lock);
    for (unsigned k = 0; k < 8; ++k) {
        const Slot& s = g_cache[(h + k) % kSlots];
        if (s.entry == entry && s.gen == gen) {
            const Ident id = s.id;
            ReleaseSRWLockShared(&g_cache_lock);
            return id;
        }
    }
    ReleaseSRWLockShared(&g_cache_lock);
    Ident id;
    id.msg = MsgOf(entry);
    id.mission = MissionOf(entry);
    if (!id.mission) g_unresolved.fetch_add(1);
    AcquireSRWLockExclusive(&g_cache_lock);
    unsigned put = h;
    for (unsigned k = 0; k < 8; ++k) {
        const Slot& s = g_cache[(h + k) % kSlots];
        if (s.gen != gen || s.entry == entry) {
            put = (h + k) % kSlots;
            break;
        }
    }
    g_cache[put] = Slot{entry, gen, id};
    ReleaseSRWLockExclusive(&g_cache_lock);
    return id;
}

// ---- the guest's hold state (Tick writes it, the detour reads it)
struct Snap {
    bool on = false, settled = false, feed = false;
    int n_led = 0;
    std::uint64_t led[storyrules::Summary::kMaxProgress] = {};
    std::uint16_t led_order[storyrules::Summary::kMaxProgress] = {};
    int n_here = 0;
    std::uint64_t here[storyrules::Summary::kMaxProgress] = {};
};
SRWLOCK g_snap_lock = SRWLOCK_INIT;
Snap g_snap;
mr::NodeSet g_host;  // the host's nodes of his announced world (the guest; under g_snap_lock)

// ---- the runs for Tick
struct Event {
    std::uint64_t mission = 0;
    std::uint32_t msg = 0;
    mr::Hold hold = mr::Hold::run_off;
    bool ahead = false, has_ret = false, led = false;
    std::uint16_t led_order = 0;
};
SRWLOCK g_q_lock = SRWLOCK_INIT;
constexpr unsigned kQueue = 128;
Event g_q[kQueue];
unsigned g_q_n = 0, g_q_lost = 0;

void Push(const Event& e) noexcept {
    AcquireSRWLockExclusive(&g_q_lock);
    if (g_q_n < kQueue) g_q[g_q_n++] = e;
    else ++g_q_lost;
    ReleaseSRWLockExclusive(&g_q_lock);
}

std::uint64_t H_Run(std::uintptr_t entry, std::uintptr_t args, std::uintptr_t ret) {
    if (!g_on.load(std::memory_order_relaxed) || !entry) return o_run(entry, args, ret);
    g_calls.fetch_add(1, std::memory_order_relaxed);
    const Ident id = Resolve(entry);
    Event e;
    e.mission = id.mission;
    e.msg = id.msg;
    e.has_ret = ret != 0;
    if (g_role == 2 && id.mission) {
        mr::HoldIn in;
        in.mission = true;
        in.has_ret = e.has_ret;
        AcquireSRWLockShared(&g_snap_lock);
        in.on = g_snap.on && g_hold.load();
        in.settled = g_snap.settled;
        in.feed = g_snap.feed;
        for (int i = 0; i < g_snap.n_led; ++i)
            if (g_snap.led[i] == id.mission) in.led = true, e.led_order = g_snap.led_order[i];
        for (int i = 0; i < g_snap.n_here; ++i)
            if (g_snap.here[i] == id.mission) in.here = true;
        in.host_has = id.mission <= 0xFFFFFFFFull && g_host.Has(static_cast<std::uint32_t>(id.mission), id.msg);
        ReleaseSRWLockShared(&g_snap_lock);
        e.led = in.led;
        e.hold = mr::HoldDecide(in);
        e.ahead = mr::Ahead(in);
    } else if (g_role == 2) {
        e.hold = mr::Hold::run_global;
    }
    if (e.ahead) g_ahead.fetch_add(1, std::memory_order_relaxed);
    Push(e);
    if (e.hold == mr::Hold::refuse) {
        g_refused.fetch_add(1);
        g_note_order.store(e.led_order);
        g_note_until.store(GetTickCount64() + static_cast<ULONGLONG>(mr::kNoteMs));
        return 0;  // the game's own "not run" (the program not instantiated): the caller takes it as not handled
    }
    return o_run(entry, args, ret);
}

// ---- Tick's state (game thread)
struct World {
    bool ready = false;
    std::uint32_t counter = 0, serial = 0;
    double since = 0;  // this world's start (0 none)
    std::uint16_t no = 0;  // the host's world number (NODE)
};
World g_w;
mr::NodeSet g_mine;    // this game's nodes this world
mr::NodeSet g_global;  // the global handlers' runs (no mission) this world
unsigned g_world_runs = 0, g_world_ahead = 0, g_world_refused = 0;
// the host's relay
bool g_peer = false;
double g_next_resend = 0;
unsigned g_sends = 0, g_send_fails = 0, g_resends = 0;
bool g_need_reset = true;
// the guest's view of the host's feed
std::uint16_t g_host_world = 0;
bool g_host_have = false;
double g_host_world_ms = 0;
unsigned g_host_rx = 0, g_host_total = 0;
bool g_feed_logged = false;
bool g_svc_logged = false;
// the cutscene starts
std::uint32_t g_last_cut = 0;
double g_next_status = 0;
unsigned g_status_key = 0;

void OrderOf(const storyrules::Summary& s, std::uint64_t id, int* order, bool* main) noexcept {
    *order = 0, *main = false;
    for (int i = 0; i < s.progress_count && i < storyrules::Summary::kMaxProgress; ++i)
        if (s.progress_id[i] == id) *order = s.progress_order[i], *main = s.progress_main[i];
}

void InProgressText(const storyrules::Summary& s, char* out, std::size_t cap) noexcept {
    out[0] = 0;
    std::size_t at = 0;
    for (int i = 0; i < s.progress_count && i < storyrules::Summary::kMaxProgress; ++i) {
        char one[64];
        mr::MissionText(s.progress_id[i], s.progress_order[i], s.progress_main[i], one, sizeof(one));
        const int w = std::snprintf(out + at, cap - at, "%s%s", at ? ", " : "", one);
        if (w < 0 || static_cast<std::size_t>(w) >= cap - at) break;
        at += static_cast<std::size_t>(w);
    }
    if (!at) std::snprintf(out, cap, "%s", s.valid ? "none" : "story unread");
}

void NewWorld(double now) noexcept {
    g_w.since = now;
    ++g_w.no;
    if (!g_w.no) g_w.no = 1;
    g_mine.Clear();
    g_global.Clear();
    g_world_runs = g_world_ahead = g_world_refused = 0;
    g_cache_gen.fetch_add(1);  // the entries of the old world's graphs may be reused
    g_need_reset = true;
    Log("[mission] world #%u: the node table starts again (%s)", static_cast<unsigned>(g_w.no), g_role == 1 ? "the host: NODE resent from here" : "the guest");
}

void WorldTick(double now) noexcept {
    std::uint32_t counter = 0;
    const bool ready = coop::WorldReady(&counter);
    const std::uint32_t serial = coop::LocalWorldSerial();
    if (ready && (!g_w.ready || counter != g_w.counter || serial != g_w.serial)) NewWorld(now);
    if (!ready && g_w.ready) g_w.since = 0;
    g_w.ready = ready;
    g_w.counter = counter;
    g_w.serial = serial;
}

void LogEvent(const Event& e, std::uint32_t count, const storyrules::Summary& s) noexcept {
    int order = 0;
    bool main = false;
    OrderOf(s, e.mission, &order, &main);
    char mt[64];
    mr::MissionText(e.mission, order, main, mt, sizeof(mt));
    char tail[96] = "";
    if (g_role == 2 && e.mission) {
        if (!g_host_have) std::snprintf(tail, sizeof(tail), "; no host feed");
        else if (e.mission <= 0xFFFFFFFFull && g_host.Has(static_cast<std::uint32_t>(e.mission), e.msg))
            std::snprintf(tail, sizeof(tail), "; the host ran it");
        else if (e.ahead) std::snprintf(tail, sizeof(tail), "; AHEAD of the host (%s)", e.led ? "he leads this order" : "?");
        else std::snprintf(tail, sizeof(tail), "; not in the host's table%s", e.led ? "" : " (he does not lead it)");
    } else if (g_role == 1 && e.mission && count == 1) {
        std::snprintf(tail, sizeof(tail), "; %s", g_peer ? "relayed" : "kept for the guest");
    }
    Log("[mission] node: %s msg 0x%08X run #%u: %s%s (story crc 0x%08X done 0x%08X)%s", mt, e.msg, count, mr::HoldName(e.hold),
        e.has_ret ? " [ret]" : "", s.crc, s.done_crc, tail);
}

void EventsTick(const storyrules::Summary& s) noexcept {
    Event q[kQueue];
    unsigned n = 0, lost = 0;
    AcquireSRWLockExclusive(&g_q_lock);
    for (; n < g_q_n; ++n) q[n] = g_q[n];
    g_q_n = 0;
    lost = g_q_lost;
    g_q_lost = 0;
    ReleaseSRWLockExclusive(&g_q_lock);
    if (lost) Log("[mission] %u run(s) not listed (the queue was full)", lost);
    for (unsigned i = 0; i < n; ++i) {
        const Event& e = q[i];
        ++g_world_runs;
        if (e.ahead) ++g_world_ahead;
        if (e.hold == mr::Hold::refuse) ++g_world_refused;
        std::uint32_t count = 0;
        if (e.mission && e.mission <= 0xFFFFFFFFull) {
            count = g_mine.Add(static_cast<std::uint32_t>(e.mission), e.msg);
            const int k = g_mine.Find(static_cast<std::uint32_t>(e.mission), e.msg);
            if (k >= 0 && count == 1) {
                int order = 0;
                bool main = false;
                OrderOf(s, e.mission, &order, &main);
                g_mine.n[k].order_no = static_cast<std::uint16_t>(order > 0 && order < 0x10000 ? order : 0);
                g_mine.n[k].main = main;
            }
        } else if (!e.mission) {
            count = g_global.Add(0, e.msg);  // the global handlers / unresolved
        }
        bool log = mr::LogRun(count);
        if (e.hold == mr::Hold::refuse && e.mission <= 0xFFFFFFFFull) {
            const int k = g_mine.Find(static_cast<std::uint32_t>(e.mission), e.msg);
            if (k >= 0) log = log || mr::LogRun(++g_mine.n[k].refused);
        }
        if (log) LogEvent(e, count, s);
    }
}

void SendTick(double now) noexcept {
    const bool peer = scene::PeerTakesNodes();
    if (peer && !g_peer) {
        Log("[mission] the guest takes NODE: world #%u's %d node(s) sent", static_cast<unsigned>(g_w.no), g_mine.size);
        g_need_reset = true;
    }
    g_peer = peer;
    if (static std::uint32_t s_epoch = 0; s_epoch != scene::StateEpoch()) {  // more than two players: somebody needs all of them again
        s_epoch = scene::StateEpoch();
        g_need_reset = true;
    }
    if (!peer || !g_w.ready) return;
    if (now >= g_next_resend) {
        g_need_reset = true;
        ++g_resends;
    }
    if (g_need_reset) {
        sr::NodeMsg m;
        m.flags = sr::kNodeReset;
        m.world = g_w.no;
        m.total = mr::WireTotal(g_mine);
        if (!scene::SendNode(m)) {
            ++g_send_fails;
            return;
        }
        ++g_sends;
        g_need_reset = false;
        g_next_resend = now + mr::kResendMs;
        for (int i = 0; i < g_mine.size; ++i) g_mine.n[i].sent = false;
    }
    unsigned sent = 0;
    for (int i = 0; i < g_mine.size && sent < mr::kSendPerTick; ++i) {
        mr::Node& x = g_mine.n[i];
        if (x.sent || !x.mission) continue;
        sr::NodeMsg m;
        m.mission = x.mission, m.msg = x.msg, m.count = x.count, m.world = g_w.no, m.order_no = x.order_no;
        m.flags = x.main ? sr::kNodeMain : 0;
        m.total = mr::WireTotal(g_mine);
        if (!scene::SendNode(m)) {
            ++g_send_fails;
            break;
        }
        x.sent = true;
        ++g_sends;
        ++sent;
    }
}

void SnapTick(double now, const storyrules::Summary& s) noexcept {
    Snap n;
    n.on = coop::Active() && g_w.ready;
    n.settled = mr::Settled(now, g_w.since, g_host_world_ms);
    n.feed = scene::PeerTakesNodes() && g_host_have;
    for (int i = 0; i < s.progress_count && i < storyrules::Summary::kMaxProgress; ++i) {
        n.here[n.n_here++] = s.progress_id[i];
        int order = 0;
        bool main = false;
        if (s.progress_id[i] <= 0xFFFFFFFFull && orders::HostHasOrder(now, static_cast<std::uint32_t>(s.progress_id[i]), &order, &main)) {
            n.led_order[n.n_led] = static_cast<std::uint16_t>(order > 0 && order < 0x10000 ? order : 0);
            n.led[n.n_led++] = s.progress_id[i];
        }
    }
    AcquireSRWLockExclusive(&g_snap_lock);
    const unsigned her_dropped = g_host.dropped;
    const bool complete = mr::FeedComplete(g_host_total, her_dropped);
    if (!complete) n.feed = false;  // a table full on either side: a missing pair proves nothing (no refusal, no 'ahead')
    g_snap = n;
    ReleaseSRWLockExclusive(&g_snap_lock);
    static bool s_incomplete_logged = false;
    if (!complete && !s_incomplete_logged) {
        s_incomplete_logged = true;
        Log("[mission] guest: the host's NODE feed is incomplete (%s full): the hold and the 'ahead' count are off for this world",
            g_host_total == mr::kTotalOverflow ? "his table" : "her copy of his table");
    } else if (complete) {
        s_incomplete_logged = false;
    }
    if (n.feed && !g_feed_logged) {
        g_feed_logged = true;
        Log("[mission] guest: the host's NODE feed is on (his world #%u, %u node(s) so far)", static_cast<unsigned>(g_host_world), g_host_total);
    }
}

void CutTick(const storyrules::Summary& s) noexcept {
    const scene::LocalCutView c = scene::GetLocalCut();
    if (!c.kind || c.cut_no == g_last_cut) return;
    g_last_cut = c.cut_no;
    char guid[40];
    std::snprintf(guid, sizeof(guid), "%02X%02X%02X%02X-%02X%02X", c.guid[0], c.guid[1], c.guid[2], c.guid[3], c.guid[4], c.guid[5]);
    char prog[300];
    InProgressText(s, prog, sizeof(prog));
    Log("[mission] cutscene start: cut #%u kind %d guid %s...: orders in progress %s (story crc 0x%08X done 0x%08X)", c.cut_no, c.kind, guid, prog,
        s.crc, s.done_crc);
}

// Once per session in a world: the graph service(s) the resolution walks (RTTI names, map slots in use).
void ServiceLine() noexcept {
    std::uintptr_t s[2] = {};
    Services(&s[0], &s[1]);
    char part[2][160] = {};
    for (int k = 0; k < 2; ++k) {
        if (!s[k]) {
            std::snprintf(part[k], sizeof(part[k]), "%s", k ? "the same" : "none");
            continue;
        }
        const char* name = mem::RttiName(mem::RttiOf(s[k]));
        const std::uintptr_t map = mem::Q(s[k] + kSvcMap);
        std::int32_t bound = 0;
        mem::Rd(s[k] + kSvcMapBound, bound);
        int used = 0;
        for (std::int32_t i = 0; map && i < bound && i < 16384; ++i) {
            std::uint32_t u = 0;
            if (mem::Rd(map + static_cast<std::uintptr_t>(i) * kMapEntrySize, u) && u) ++used;
        }
        std::snprintf(part[k], sizeof(part[k]), "%p (%s), %d of %d map slot(s) used", reinterpret_cast<void*>(s[k]), name ? name : "no RTTI", used,
                      static_cast<int>(bound));
    }
    Log("[mission] graph service: [0x%llX]+0x38 = %s; [0x%llX]+0x38 = %s", static_cast<unsigned long long>(kMsGlobal), part[0],
        static_cast<unsigned long long>(kMsGlobal2), part[1]);
}

void StatusLine(const char* why) noexcept {
    Log("[mission] status (%s): role %s, hold %s, world #%u%s: %d node(s), %u run(s), %u ahead, %u refused; total %u run(s), %u unresolved, %u "
        "ahead, %u refused; %s",
        why, g_role == 1 ? "host" : "guest", g_role == 2 ? (g_hold.load() ? "on" : "off") : "n/a", static_cast<unsigned>(g_w.no),
        g_w.ready ? "" : " (not in the world)", g_mine.size, g_world_runs, g_world_ahead, g_world_refused, g_calls.load(), g_unresolved.load(),
        g_ahead.load(), g_refused.load(),
        g_role == 1 ? (g_peer ? "NODE to the guest" : "no guest taking NODE") : (g_host_have ? "host feed on" : "no host feed"));
    if (g_role == 1) Log("[mission] host relay: %u sent, %u failed, %u resend(s)", g_sends, g_send_fails, g_resends);
    else {
        AcquireSRWLockShared(&g_snap_lock);
        const Snap sn = g_snap;
        const int hn = g_host.size;
        ReleaseSRWLockShared(&g_snap_lock);
        Log("[mission] guest: the host's world #%u, %d node(s) of his (%u NODE), settled %d, feed %d, %d order(s) he leads of her %d", static_cast<unsigned>(g_host_world),
            hn, g_host_rx, sn.settled ? 1 : 0, sn.feed ? 1 : 0, sn.n_led, sn.n_here);
    }
}

bool Hook(std::uintptr_t va, void* detour, void** orig) {
    void* target = reinterpret_cast<void*>(A(va));
    MH_STATUS st = MH_CreateHook(target, detour, orig);
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) {
        if (st != MH_ERROR_ALREADY_CREATED) MH_RemoveHook(target);
        Log("[mission] watch OFF: the hook on 0x%llX failed (%s)", static_cast<unsigned long long>(va), MH_StatusToString(st));
    }
    return st == MH_OK;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    if (cfg.role != Role::host && cfg.role != Role::guest) return;
    if (!cfg.host_save) return;
    if (!cfg.mission_watch) {
        Log("[mission] watch off (mission_watch=0)");
        return;
    }
    for (const Site& s : kSites) {
        if (mem::CodeMatches(A(s.va), s.sig)) continue;
        Log("[mission] watch OFF: %s (0x%llX) byte check failed", s.name, static_cast<unsigned long long>(s.va));
        return;
    }
    if (mem::RipTarget(A(kSvcLoad), 3, 7) != A(kMsGlobal) || mem::RipTarget(A(kSvcLoad2), 3, 7) != A(kMsGlobal2)) {
        Log("[mission] watch OFF: the graph service loads 0x%llX / 0x%llX do not read 0x%llX / 0x%llX", static_cast<unsigned long long>(kSvcLoad),
            static_cast<unsigned long long>(kSvcLoad2), static_cast<unsigned long long>(kMsGlobal), static_cast<unsigned long long>(kMsGlobal2));
        return;
    }
    g_role = cfg.role == Role::host ? 1 : 2;
    g_dev = cfg.dev_tools;
    g_hold.store(g_role == 2 && cfg.mission_hold);
    if (!Hook(kRun, reinterpret_cast<void*>(&H_Run), reinterpret_cast<void**>(&o_run))) return;
    g_on.store(true);
    Log("[mission] watch on (%s): the handler run 0x%llX logged%s%s", g_role == 1 ? "host" : "guest", static_cast<unsigned long long>(kRun),
        g_role == 1 ? ", the new nodes relayed (NODE)" : ", compared with the host's NODE",
        g_role == 2 ? (cfg.mission_hold ? "; mission_hold=1: a step of an order the host leads that he has not taken is refused here" : "; mission_hold=0: counted only")
                    : "");
}

bool Active() noexcept { return g_on.load(); }
unsigned RefusedCount() noexcept { return g_refused.load(); }

bool CurrentNote(int* order_no) noexcept {
    if (!g_on.load() || g_role != 2 || GetTickCount64() >= g_note_until.load()) return false;
    if (order_no) *order_no = g_note_order.load();
    return true;
}

void OnHostNode(const sr::NodeMsg& m, double now_ms) noexcept {
    if (!g_on.load() || g_role != 2) return;
    ++g_host_rx;
    AcquireSRWLockExclusive(&g_snap_lock);
    const bool new_world = !g_host_have || m.world != g_host_world;
    if (new_world) {
        g_host.Clear();
        g_host_world = m.world;
        g_host_have = true;
        g_host_world_ms = now_ms;
    }
    if (!(m.flags & sr::kNodeReset)) g_host.Put(m.mission, m.msg, m.count, m.order_no, (m.flags & sr::kNodeMain) != 0);
    const int size = g_host.size;
    ReleaseSRWLockExclusive(&g_snap_lock);
    g_host_total = m.total;
    if (new_world) Log("[mission] guest: the host's world #%u announced (%u node(s) in his table)", static_cast<unsigned>(m.world), static_cast<unsigned>(m.total));
    if (!(m.flags & sr::kNodeReset) && mr::LogRun(m.count) && m.count == 1) {
        char mt[64];
        mr::MissionText(m.mission, m.order_no, (m.flags & sr::kNodeMain) != 0, mt, sizeof(mt));
        Log("[mission] host node: %s msg 0x%08X (his table %d)", mt, m.msg, size);
    }
}

void Tick(double now_ms) noexcept {
    if (!g_on.load()) return;
    WorldTick(now_ms);
    if (g_w.ready && !g_svc_logged && now_ms - g_w.since > 5000) {
        g_svc_logged = true;
        ServiceLine();
    }
    const storyrules::Summary s = story::GetSummary();
    EventsTick(s);
    if (g_role == 1) SendTick(now_ms);
    else SnapTick(now_ms, s);
    CutTick(s);
    if (now_ms >= g_next_status) {
        g_next_status = now_ms + 60000;
        const unsigned key = g_calls.load() + g_host_rx * 7u + static_cast<unsigned>(g_mine.size) * 13u;
        if (key != g_status_key) {
            g_status_key = key;
            StatusLine("60 s");
        }
    }
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (!g_on.load()) return std::snprintf(msg, cap, "mission: the watch is off (see the [mission] lines at start)"), op == 0;
    switch (op) {
        case 0:
            StatusLine("asked");
            std::snprintf(msg, cap, "mission: %u run(s), %u ahead, %u refused (the [mission] status line)", g_calls.load(), g_ahead.load(), g_refused.load());
            return true;
        case 1: {
            if (!automation::Enabled() && !g_dev) return std::snprintf(msg, cap, "mission 1: hidden runs or dev_tools only"), false;
            if (g_role != 2) return std::snprintf(msg, cap, "mission 1: the guest only"), false;
            const bool on = v[1] != 0;
            g_hold.store(on);
            Log("[mission] guest: the hold %s (mission 1)", on ? "on" : "off");
            std::snprintf(msg, cap, "mission: hold %s", on ? "on" : "off");
            return true;
        }
        case 2: {
            Log("[mission] this game's nodes, world #%u (%d):", static_cast<unsigned>(g_w.no), g_mine.size);
            for (int i = 0; i < g_mine.size; ++i)
                Log("[mission]   id %u msg 0x%08X x%u (Order %u)%s", g_mine.n[i].mission, g_mine.n[i].msg, g_mine.n[i].count,
                    static_cast<unsigned>(g_mine.n[i].order_no), g_mine.n[i].refused ? " refused here" : "");
            Log("[mission] the global handlers, world #%u (%d):", static_cast<unsigned>(g_w.no), g_global.size);
            for (int i = 0; i < g_global.size; ++i) Log("[mission]   msg 0x%08X x%u", g_global.n[i].msg, g_global.n[i].count);
            if (g_role == 2) {
                AcquireSRWLockShared(&g_snap_lock);
                Log("[mission] the host's nodes, his world #%u (%d):", static_cast<unsigned>(g_host_world), g_host.size);
                for (int i = 0; i < g_host.size; ++i)
                    Log("[mission]   id %u msg 0x%08X x%u (Order %u)", g_host.n[i].mission, g_host.n[i].msg, g_host.n[i].count, static_cast<unsigned>(g_host.n[i].order_no));
                ReleaseSRWLockShared(&g_snap_lock);
            }
            std::snprintf(msg, cap, "mission: %d node(s) listed", g_mine.size);
            return true;
        }
        default: break;
    }
    std::snprintf(msg, cap, "mission: 0 status, 1 <1|0> the guest's hold (hidden runs / dev_tools), 2 the node tables");
    return false;
}

}  // namespace st::missionwatch
