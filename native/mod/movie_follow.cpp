// GitHub issue #2 extra D3: the host's private-room flashback movies in the guest's own private room. See movie_follow.hpp and
// movie_follow_rules.hpp; the RE: scratchpad r7 d3-movie.txt (docs/coop-session.md "Flashback movies together (D3)").
#include "movie_follow.hpp"

#include <windows.h>

#include <cstdio>
#include <cstring>

#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "story_jump.hpp"

namespace st::moviefollow {
namespace {
namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- game addresses (ds.exe DC; r7 d3-movie.txt sections 1.5, 2.3, 3)
// FactDatabase [0x145794720]: the EnumFact set 0x141AFD3C0(db, ctx GUID*, EnumFact*, entry GUID*, notify) (the SetEnumFact
// export 0x141B0A400 calls it with the entry object's +8 and notify 1) and get 0x141AFC8F0(db, out GUID*, ctx GUID*, EnumFact*)
// (GetEnumFactWithUUID 0x141B09DE0 calls it, then walks the EnumFact's definition: +0x38 the definition, +0x20 its count, +0x28
// its entry pointers, entry +8 the GUID). The bool get / set are the cut tools' (storyjump::BoolFactGet / BoolFactSet).
constexpr std::uintptr_t kFactDbGlobal = 0x145794720, kEnumSet = 0x141AFD3C0, kEnumGet = 0x141AFC8F0, kGlobalCtx = 0x1448887B0;
constexpr std::uintptr_t kEnumDef = 0x38, kDefCount = 0x20, kDefEntries = 0x28, kObjGuid = 0x8;
// GameMovie = [session 0x147BE6318] +0x880: +0x10 the MovieResource (0 stopped), +0x18 the start frame; the movie player
// [0x147C26E18] (+0x1C started, +0x20 id, +0x24 stop, +0x25 done). Read only: their writers (GameMovie Play 0x14362ED50, the
// movie event's start job 0x1432DE1C0, GameMovie Stop 0x143632540) are byte-checked to prove the fields, never called.
constexpr std::uintptr_t kSessionGlobal = 0x147BE6318, kGameMovie = 0x880, kGmRes = 0x10, kGmFrame = 0x18, kPlayerGlobal = 0x147C26E18;
constexpr std::uintptr_t kGmPlay = 0x14362ED50, kMovieJob = 0x1432DE1C0, kGmStop = 0x143632540;
// The StreamingRef {ldf_privateroom, the EnumFact's GUID} (story_jump's MovieRef pattern: a temporary proxy, priority 7)
constexpr std::uintptr_t kRefCopy = 0x141DDB460, kRefRelease = 0x141DE4320, kRefRegister = 0x141DE3F30, kMgrVtable = 0x143C1DEC8;
constexpr std::uintptr_t kStrCtor = 0x14190AA00, kStrDtor = 0x14190AD20, kEntResRef = 0x58;

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kEnumSet, "40 53 55 56 41 56 41 57 48 83 EC 50 48 8D 59 18 C6 44 24 30 00 48 8B E9 4D 8B F9", "FactDatabase enum set 0x141AFD3C0"},
    {kEnumGet, "40 53 55 56 57 41 56 48 83 EC 20 48 8D 59 18 48 8B F9 48 8B CB 49 8B E9 4D 8B F0", "FactDatabase enum get 0x141AFC8F0"},
    {0x141B0A452, "4D 8D 48 08 4C 8B C2 C7 44 24 20 01 00 00 00", "SetEnumFact passes the entry's +8 GUID, notify 1 (0x141B0A452)"},
    {0x141B09E4D, "48 8B 4B 38 48 8B 41 28 48 63 49 20", "GetEnumFactWithUUID's entry walk (+0x38, +0x28, +0x20; 0x141B09E4D)"},
    {kGmPlay, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 40 48 83 3D ?? ?? ?? ?? 00 41 8B D8 89 59 18 41 0F B6 F1 48 89 51 10",
     "GameMovie Play 0x14362ED50 (+0x18 the frame, +0x10 the resource; never called)"},
    {kMovieJob, "40 55 56 57 48 83 EC 30 48 83 3D ?? ?? ?? ?? 00 41 8B E8 48 8B F2 48 8B F9", "the movie event's start job 0x1432DE1C0 (never called)"},
    {0x1432DE1E0, "BA 00 00 04 00", "the start job's game state request Movie 0x40000"},
    {0x1432DE20B, "48 81 C1 80 08 00 00", "the start job's GameMovie (session +0x880)"},
    {kGmStop, "40 53 48 83 EC 20 80 79 62 00 48 8B D9 48 C7 41 10 00 00 00 00", "GameMovie Stop 0x143632540 (+0x10 cleared; never called)"},
    {kRefCopy, "48 89 5C 24 10 48 89 7C 24 18 41 56 48 83 EC 20", "StreamingRef copy 0x141DDB460"},
    {kRefRelease, "40 57 48 83 EC 20 48 8B 01 48 8B F9 48 83 38 00 74 ?? 48 8B 40 08 48 B9 FF FF FF FF FF FF 0F 00", "StreamingRef release 0x141DE4320"},
    {kRefRegister, "48 89 5C 24 20 55 56 57 41 54 41 55 41 56 41 57", "streaming register 0x141DE3F30"},
    {kStrCtor, "40 53 48 83 EC 20 48 8B D9 48 C7 01 00 00 00 00", "String ctor 0x14190AA00"},
    {kStrDtor, "40 53 48 83 EC 20 48 8B 19 48 8D 05 70 7F C5 02", "String dtor 0x14190AD20"},
};
// clang-format on
struct Rip {
    std::uintptr_t insn;
    unsigned rel_off, len;
    std::uintptr_t want;
    const char* name;
};
constexpr Rip kRips[] = {
    {0x141B0A44B, 3, 7, kFactDbGlobal, "SetEnumFact names the FactDatabase global"},
    {0x141B0A466, 1, 5, kEnumSet, "SetEnumFact calls the enum set"},
    {0x141B09E3E, 3, 7, kFactDbGlobal, "GetEnumFactWithUUID names the FactDatabase global"},
    {0x141B09E48, 1, 5, kEnumGet, "GetEnumFactWithUUID calls the enum get"},
    {0x14362ED5F, 3, 8, kPlayerGlobal, "GameMovie Play names the movie player global"},
    {0x1432DE1FC, 3, 7, kSessionGlobal, "the start job names the session global"},
};
constexpr std::uint8_t kGlobalGuid[16] = {0x62, 0xC1, 0x81, 0x14, 0xD2, 0xDD, 0x4C, 0x5F, 0xB3, 0x67, 0xC2, 0x0D, 0x1F, 0x63, 0xD2, 0x3F};

// ---------------------------------------------------------------- state (game thread but Takes)
bool g_key = false, g_host = false, g_guest = false;
volatile bool g_checks_failed = false;  // read by Takes (the CAPS3 sender)
bool g_checked = false, g_calls_ok = false;
char g_off[200] = {};  // why the follow went off this session ("" on)
double g_now = 0;

void Off(const char* fmt, const char* what) noexcept {
    if (!g_off[0]) std::snprintf(g_off, sizeof(g_off), fmt, what);
}

bool CheckOnce() noexcept {
    if (g_checked) return g_calls_ok;
    g_checked = true;
    int ok = 0, total = 0;
    for (const Site& s : kSites) {
        ++total;
        if (mem::CodeMatches(A(s.va), s.sig)) {
            ++ok;
            continue;
        }
        Log("[cut] flashback follow: byte check FAILED: %s", s.name);
        Off("a byte check failed (%s)", s.name);
    }
    for (const Rip& r : kRips) {
        ++total;
        if (mem::RipTarget(A(r.insn), r.rel_off, r.len) == A(r.want)) {
            ++ok;
            continue;
        }
        Log("[cut] flashback follow: byte check FAILED: %s (0x%llX)", r.name, static_cast<unsigned long long>(r.insn));
        Off("a byte check failed (%s)", r.name);
    }
    ++total;
    std::uint8_t got[16] = {};
    if (mem::Read(A(kGlobalCtx), got, sizeof(got)) && std::memcmp(got, kGlobalGuid, 16) == 0) ++ok;
    else {
        Log("[cut] flashback follow: byte check FAILED: the Global fact context GUID 0x1448887B0");
        Off("a byte check failed (%s)", "the Global fact context");
    }
    ++total;
    if (mem::Q(A(kMgrVtable) + 0x10) == A(kRefRegister)) ++ok;
    else {
        Log("[cut] flashback follow: byte check FAILED: the streaming manager's vtable +0x10 is not its register 0x141DE3F30");
        Off("a byte check failed (%s)", "the streaming manager's vtable");
    }
    g_calls_ok = ok == total;
    g_checks_failed = !g_calls_ok;
    Log("[cut] flashback follow: %d/%d byte checks ok: the flashback fact sets (enum set, the room's fact core) %s", ok, total, g_calls_ok ? "on" : "OFF");
    return g_calls_ok;
}

// ---------------------------------------------------------------- guarded calls
bool CallEnumSet(std::uintptr_t db, std::uintptr_t fact, std::uintptr_t entry_guid) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, int)>(A(kEnumSet))(db, A(kGlobalCtx), fact, entry_guid, 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallEnumGet(std::uintptr_t db, std::uintptr_t fact, std::uint8_t (&out)[16]) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, void*, std::uintptr_t, std::uintptr_t)>(A(kEnumGet))(db, out, A(kGlobalCtx), fact);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallStr(std::uintptr_t fn, void* str, const char* s) noexcept {  // ctor (s) or dtor (s null)
    __try {
        if (s) reinterpret_cast<void (*)(void*, const char*)>(fn)(str, s);
        else reinterpret_cast<void (*)(void*)>(fn)(str);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallRef(std::uintptr_t fn, void* a, void* b) noexcept {  // copy (a dst, b src) or release (a, b null)
    __try {
        if (b) reinterpret_cast<void (*)(void*, void*)>(fn)(a, b);
        else reinterpret_cast<void (*)(void*)>(fn)(a);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---------------------------------------------------------------- reads
std::uint64_t Gs(bool* ok) noexcept {
    std::uint64_t cur = 0, req = 0;
    *ok = game::ReadGameState(&cur, &req);
    return cur | req;
}
const char* RttiNameOf(std::uintptr_t obj) noexcept {
    const std::uintptr_t r = obj ? mem::RttiOf(obj) : 0;
    const char* n = r ? mem::RttiName(r) : nullptr;
    return n ? n : "?";
}
// This game's GameMovie: its resource (0 none), the start frame, the resource's GUID and table row (-1 another movie or none).
struct GmRead {
    bool ok = false;
    std::uintptr_t res = 0;
    std::uint32_t frame = 0;
    bool is_movie = false;
    std::uint8_t guid[16] = {};
    int index = -1;
};
GmRead ReadGm() noexcept {
    GmRead g;
    const std::uintptr_t session = mem::Q(A(kSessionGlobal));
    if (!session || !mem::Rd(session + kGameMovie + kGmRes, g.res) || !mem::Rd(session + kGameMovie + kGmFrame, g.frame)) return g;
    g.ok = true;
    if (!g.res) return g;
    g.is_movie = std::strcmp(RttiNameOf(g.res), "MovieResource") == 0;
    if (g.is_movie && mem::Read(g.res + kObjGuid, g.guid, 16)) g.index = FindByMovie(g.guid);
    return g;
}
void Text(const std::uint8_t (&g)[16], char (&out)[40]) noexcept { scenerules::GuidText(g, out, sizeof(out)); }
void Text(const Guid& g, char (&out)[40]) noexcept { scenerules::GuidText(g.b, out, sizeof(out)); }
const char* NameOf(int index) noexcept {
    const Flashback* f = FlashbackAt(index);
    return f ? f->name : "?";
}

// The flashback network here: -1 unreadable, else its instance count; *w the first's words.
int Net(storyjump::NetWords* w) noexcept { return storyjump::FindNet(kNetGuid.b, w); }
// The network's two BooleanFacts (play_flashback, is_memory_of_cliff) through its BooleanFact nodes; 0 not found.
std::uintptr_t NetFact(std::uintptr_t inst, const Guid& g) noexcept { return inst ? storyjump::NetBoolFact(inst, g.b) : 0; }

// ---------------------------------------------------------------- the EnumFact through a StreamingRef (her world's resident core)
struct RefPage {
    std::uint64_t field;  // -> box
    std::uint64_t pad;
    std::uint64_t box[2];  // {proxy, mgr | prio << 52}
    std::uint64_t src_field;
    std::uint64_t pad2;
    std::uint64_t src_box[2];
    struct {
        void* str;
        std::int32_t hash;
        std::uint32_t pad;
        std::uint8_t guid[16];
        std::uint64_t obj;
        std::int32_t regs;
        std::int32_t pad2;
    } proxy;
};
static_assert(sizeof(RefPage::proxy) == 0x30, "proxy layout");
RefPage* g_ref = nullptr;  // one page, never freed
bool g_ref_held = false;
double g_ref_ms = 0;

void RefRelease(const char* when) noexcept {
    if (!g_ref_held || !g_ref) return;
    if (!CallRef(A(kRefRelease), &g_ref->field, nullptr)) Off("%s", "the StreamingRef release faulted");
    g_ref->box[0] = g_ref->box[1] = 0;
    g_ref_held = false;
    Log("[cut] flashback follow: the room fact core's reference released (%s)", when);
}
// The EnumFact object, re-validated (RTTI EnumFact, its GUID): 1 and *out, 0 still loading, -1 failed (*why).
int EnumFact(std::uintptr_t* out, const char** why) noexcept {
    *out = 0;
    if (!g_ref) {
        g_ref = static_cast<RefPage*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!g_ref) return *why = "out of memory", -1;
        std::memset(g_ref, 0, sizeof(*g_ref));
    }
    if (!g_ref_held) {
        game::Entity* e = nullptr;
        const std::uintptr_t sam = game::TryGetLocalPlayer(&e) ? reinterpret_cast<std::uintptr_t>(e) : 0;
        const std::uintptr_t sbox = sam ? mem::Q(sam + kEntResRef) : 0;
        std::uint64_t sblk[2] = {};
        if (!sbox || !mem::Read(sbox, sblk, sizeof(sblk))) return *why = "the player's resource reference is unreadable", -1;
        const std::uintptr_t mgr = sblk[1] & 0xFFFFFFFFFFFFFull;
        if (!mgr || mem::Q(mgr) != A(kMgrVtable)) return *why = "the streaming manager is not there", -1;
        std::uint8_t stop = 0;
        if (mem::Rd(mgr + 0x99, stop) && stop) return *why = "the streaming manager refuses loads now", 0;
        std::memset(&g_ref->proxy, 0, sizeof(g_ref->proxy));
        g_ref->proxy.hash = -1;
        std::memcpy(g_ref->proxy.guid, kEnumFactGuid.b, 16);
        if (!CallStr(A(kStrCtor), &g_ref->proxy.str, kFactCore) || !g_ref->proxy.str) {
            Off("%s", "the String ctor faulted");
            return *why = "the String ctor faulted", -1;
        }
        g_ref->src_box[0] = reinterpret_cast<std::uint64_t>(&g_ref->proxy);
        g_ref->src_box[1] = (7ull << 52) | mgr;
        g_ref->src_field = reinterpret_cast<std::uint64_t>(g_ref->src_box);
        g_ref->box[0] = g_ref->box[1] = 0;
        g_ref->field = reinterpret_cast<std::uint64_t>(g_ref->box);
        const bool ok = CallRef(A(kRefCopy), &g_ref->field, &g_ref->src_field);
        CallStr(A(kStrDtor), &g_ref->proxy.str, nullptr);  // the manager copied the String (refcounted)
        std::memset(&g_ref->proxy, 0, sizeof(g_ref->proxy));
        g_ref->src_box[0] = g_ref->src_box[1] = 0;
        if (!ok) {
            Off("%s", "the StreamingRef copy faulted");
            return *why = "the StreamingRef copy faulted", -1;
        }
        if (!g_ref->box[0]) return *why = "the manager did not register the reference", -1;
        g_ref_held = true;
        g_ref_ms = g_now;
    }
    std::uint64_t blk[2] = {};
    mem::Read(reinterpret_cast<std::uintptr_t>(g_ref->box), blk, sizeof(blk));
    const bool loaded = blk[0] && static_cast<std::int8_t>(static_cast<std::uint8_t>(blk[1] >> 52)) < 0;
    const std::uintptr_t obj = loaded ? mem::Q(blk[0] + 0x20) : 0;
    if (!obj) return *why = "the room fact core is not loaded yet", 0;
    std::uint8_t g[16] = {};
    if (std::strcmp(RttiNameOf(obj), "EnumFact") != 0 || !mem::Read(obj + kObjGuid, g, 16) || !Same(g, kEnumFactGuid))
        return *why = "the reference's object is not ldfp_common_play_flashback_enum (RTTI or GUID)", -1;
    *out = obj;
    return 1;
}
// The entry object of table row `index` in the EnumFact's definition (re-validated; 0 none).
std::uintptr_t EnumEntry(std::uintptr_t fact, int index, int* count) noexcept {
    *count = -1;
    const Flashback* f = FlashbackAt(index);
    const std::uintptr_t def = f && fact ? mem::Q(fact + kEnumDef) : 0;
    std::uint8_t dg[16] = {};
    if (!def || !mem::Read(def + kObjGuid, dg, 16) || !Same(dg, kEnumDefGuid)) return 0;
    std::int32_t n = 0;
    const std::uintptr_t arr = mem::Q(def + kDefEntries);
    if (!mem::Rd(def + kDefCount, n) || n <= 0 || n > 64 || !arr) return 0;
    *count = n;
    std::uintptr_t ptrs[64] = {};
    if (!mem::Read(arr, ptrs, 8ull * static_cast<std::size_t>(n))) return 0;
    for (int i = 0; i < n; ++i) {
        std::uint8_t g[16] = {};
        if (ptrs[i] && mem::Read(ptrs[i] + kObjGuid, g, 16) && Same(g, f->entry)) return ptrs[i];
    }
    return 0;
}
// The EnumFact's value here: the table row (-1 another entry), *name its text; false unreadable.
bool EnumNow(std::uintptr_t fact, int* index, char (&guid)[40]) noexcept {
    const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
    std::uint8_t g[16] = {};
    if (!db || !fact || !CallEnumGet(db, fact, g)) return false;
    *index = FindByEntry(g);
    Text(g, guid);
    return true;
}

// ---------------------------------------------------------------- the host (read only)
HostTrack g_ht;
std::uint8_t g_ht_cliff = kCliffUnknown;
const char* g_ht_last_fail = nullptr;
void HostSend(MovieOp op, bool skipped, double elapsed, bool quiet) noexcept {
    const MovieMsg m = MakeMovie(op, g_ht.index, g_ht_cliff, g_ht.serial, static_cast<std::uint32_t>(elapsed < 0 ? 0 : elapsed), skipped);
    const char* why = nullptr;
    const bool sent = scene::SendMovie(m, &why);
    const bool same = why == g_ht_last_fail;
    g_ht_last_fail = sent ? nullptr : why;
    if (quiet && (sent || same)) return;  // a resend: only a new failure is logged
    Log("[cut] flashback follow: host: MOVIE %s #%u (%s): %s%s", op == MovieOp::begin ? "begin" : "end", g_ht.serial, NameOf(g_ht.index), sent ? "sent" : "NOT sent: ",
        sent ? "" : why);
}
void HostTick(double now) noexcept {
    if (!g_key || !g_host) return;
    bool ok = false;
    const std::uint64_t gs = Gs(&ok);
    // the review fix: the host's reads (the session global, GameMovie, the network's facts) rest on the same byte checks, run
    // once his private room is up (the game fully initialised, as the guest's are); a miss turns the follow off here too
    // (Takes false: no MOVIE is sent)
    if (ok && InRoom(gs) && (!CheckOnce() || g_off[0])) return;
    HostIn in;
    in.now = now;
    in.gs_ok = ok;
    in.gs = gs;
    GmRead gm;
    if (ok && InRoom(gs) && MoviePlays(gs)) {
        gm = ReadGm();
        in.index = gm.index;
        static std::uintptr_t s_told = 0;
        if (gm.ok && gm.res && gm.res != s_told && gm.index < 0) {
            s_told = gm.res;
            char t[40];
            Text(gm.guid, t);
            Log("[cut] flashback follow: host: a movie in his private room that is not a flashback of the table (GameMovie +0x10 %s, GUID %s): not followed",
                RttiNameOf(gm.res), t);
        }
    }
    const HostOut o = HostStep(g_ht, in);
    switch (o.ev) {
        case HostEv::none: break;
        case HostEv::begin: {
            storyjump::NetWords w;
            const std::uintptr_t cliff_f = Net(&w) > 0 ? NetFact(w.inst, kCliffFactGuid) : 0;
            const int c = cliff_f ? storyjump::BoolFactGet(cliff_f) : -1;
            g_ht_cliff = c == 1 ? kCliffTrue : c == 0 ? kCliffFalse : kCliffUnknown;
            const MovieMsg m = MakeMovie(MovieOp::begin, g_ht.index, g_ht_cliff, g_ht.serial, 0, false);
            const char* why = nullptr;
            const bool sent = scene::SendMovie(m, &why);
            g_ht_last_fail = sent ? nullptr : why;
            char t[40];
            Text(gm.guid, t);
            Log("[cut] flashback follow: host: his flashback #%u %s began (movie %s, GameMovie +0x18 frame %u, %d frames, cliff %s): MOVIE %s%s", g_ht.serial,
                NameOf(g_ht.index), t, gm.frame, FlashbackAt(g_ht.index)->frames, c == 1 ? "1" : c == 0 ? "0" : "unknown", sent ? "sent" : "NOT sent: ",
                sent ? "" : why);
            break;
        }
        case HostEv::resend: HostSend(MovieOp::begin, false, o.elapsed_ms, true); break;
        case HostEv::end:
            Log("[cut] flashback follow: host: his flashback #%u %s ended after %.1f s (%s)", g_ht.serial, NameOf(g_ht.index), o.elapsed_ms / 1000.0,
                o.skipped ? "skipped: before the movie's length" : "its whole length");
            HostSend(MovieOp::end, o.skipped, o.elapsed_ms, false);
            break;
    }
}

// ---------------------------------------------------------------- the guest
Rx g_rx;
struct Apply {
    bool on = false;
    bool dev = false;
    int index = -1;
    std::uint8_t cliff = kCliffUnknown;
    std::uint32_t serial = 0;
    double t0 = 0;
} g_ap;
Watch g_w;
bool g_w_dev = false;
std::uint32_t g_w_serial = 0;
std::uintptr_t g_w_play = 0;
std::uint64_t g_w_cur0 = 0;
const char* g_told_why = nullptr;
std::uint32_t g_told_serial = 0;
double g_told_ms = 0;

const char* Tag(bool dev) noexcept { return dev ? "dev_flashback" : "her follow"; }

// The end of this game's last private-room movie (any flashback: hers followed, dev_flashback, her own rest's), for the
// after-flashback window (kAfterFlashbackMs).
double g_room_movie_end = -1;
bool g_room_movie_was = false;
void TrackRoomMovie(double now) noexcept {
    bool ok = false;
    const std::uint64_t gs = Gs(&ok);
    if (!ok) return;
    const bool on = InRoom(gs) && MoviePlays(gs);
    if (g_room_movie_was && !on) g_room_movie_end = now;
    g_room_movie_was = on;
}
double SinceRoomMovieEnd(double now) noexcept { return g_room_movie_end < 0 ? -1 : now - g_room_movie_end; }

// The sets, once the EnumFact resolved. true: the play fact is set and the watch runs.
bool Sets(const Apply& a, std::uintptr_t fact, char* msg, std::size_t cap) noexcept {
    storyjump::NetWords w;
    const int nets = Net(&w);
    if (nets <= 0) return std::snprintf(msg, cap, "the flashback network is not in the registry (%d)", nets), false;
    const std::uintptr_t play = NetFact(w.inst, kPlayFactGuid), cliff = NetFact(w.inst, kCliffFactGuid);
    if (!play || !cliff) return std::snprintf(msg, cap, "the network's fact nodes were not found (play %s, cliff %s)", play ? "ok" : "MISSING", cliff ? "ok" : "MISSING"), false;
    int count = -1;
    const std::uintptr_t entry = EnumEntry(fact, a.index, &count);
    if (!entry) return std::snprintf(msg, cap, "the entry %s is not in the definition (%d entries)", NameOf(a.index), count), false;
    // re-validated right before the calls: her room up, no movie, the network registered, the play fact still 0
    // (the follow: the whole room gate GuestDecide read, as the EnumFact may load up to 3 s after the go; dev_flashback: its own)
    bool ok = false;
    const std::uint64_t gs = Gs(&ok);
    if (!ok || !InRoom(gs) || MoviePlays(gs)) return std::snprintf(msg, cap, "her game state changed (0x%llX)", static_cast<unsigned long long>(gs)), false;
    if (!a.dev) {
        if (const char* b = RoomBlock(gs))
            return std::snprintf(msg, cap, "her game state changed (0x%llX: %s)", static_cast<unsigned long long>(gs), b), false;
        if (!coop::WorldReady(nullptr) || coop::HostSaveIncoming())
            return std::snprintf(msg, cap, "her world is not ready any more (a load, or a host save arriving)"), false;
    }
    const int was = storyjump::BoolFactGet(play);
    if (was != 0) return std::snprintf(msg, cap, "the play fact is %s (her own flashback is under way)", was == 1 ? "already 1" : "unreadable"), false;
    const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
    if (!db) return std::snprintf(msg, cap, "no FactDatabase"), false;
    int before = -1;
    char bt[40] = "?";
    EnumNow(fact, &before, bt);
    if (!CallEnumSet(db, fact, entry + kObjGuid)) {
        Off("%s", "the enum set faulted");
        return std::snprintf(msg, cap, "the enum set FAULTED: the flashback follow is off for this session"), false;
    }
    int after = -1;
    char at[40] = "?";
    EnumNow(fact, &after, at);
    if (after != a.index) return std::snprintf(msg, cap, "the enum reads back %s (%s), not %s", NameOf(after), at, NameOf(a.index)), false;
    const int cliff_was = storyjump::BoolFactGet(cliff);
    if (a.cliff != kCliffUnknown && !storyjump::BoolFactSet(cliff, a.cliff)) return std::snprintf(msg, cap, "the cliff bool set failed"), false;
    g_w_cur0 = w.cur;
    if (!storyjump::BoolFactSet(play, 1)) return std::snprintf(msg, cap, "the play bool set failed"), false;
    const int play_now = storyjump::BoolFactGet(play);
    WatchStart(g_w, a.index, g_now);
    g_w_dev = a.dev;
    g_w_serial = a.serial;
    g_w_play = play;
    Log("[cut] flashback follow: %s: ldfp_common_play_flashback_enum %s -> %s (read back), is_memory_of_cliff %d -> %s, ldfn_common_play_flashback 0 -> 1 "
        "(read back %d) in her world (network instance 0x%llX, %d entries)",
        Tag(a.dev), before >= 0 ? NameOf(before) : bt, NameOf(after), cliff_was, a.cliff == kCliffUnknown ? "kept" : a.cliff ? "1" : "0", play_now,
        static_cast<unsigned long long>(w.inst), count);
    return std::snprintf(msg, cap, "%s set: the flashback network plays it", NameOf(a.index)), true;
}
void ApplyTick(double now) noexcept {
    if (!g_ap.on) return;
    std::uintptr_t fact = 0;
    const char* why = "";
    const int r = EnumFact(&fact, &why);
    if (r == 0 && now - g_ap.t0 < 3000) return;
    g_ap.on = false;
    if (!g_ap.dev) g_rx.handled = g_ap.serial;
    char msg[300] = {};
    if (r <= 0) std::snprintf(msg, sizeof(msg), "the EnumFact: %s", why);
    if (r <= 0 || !Sets(g_ap, fact, msg, sizeof(msg))) {
        Log("[cut] flashback follow: %s: %s NOT played: %s", Tag(g_ap.dev), NameOf(g_ap.index), msg);
        RefRelease("not played");
    }
}
void Begin(int index, std::uint8_t cliff, bool dev, std::uint32_t serial) noexcept {
    g_ap = Apply{};
    g_ap.on = true;
    g_ap.dev = dev;
    g_ap.index = index;
    g_ap.cliff = cliff;
    g_ap.serial = serial;
    g_ap.t0 = g_now;
    ApplyTick(g_now);
}

// Log only: the movie's fields while the watch runs, on a change (at most 10 a second).
void Probe(double now, const GmRead& gm, std::uint64_t gs) noexcept {
    static double s_next = 0, s_logged = 0;
    static char s_last[400] = {};
    if (now < s_next) return;
    s_next = now + 100;
    const std::uintptr_t pl = mem::Q(A(kPlayerGlobal));
    std::uint8_t pb[12] = {};
    const bool pr = pl && mem::Read(pl + 0x1C, pb, sizeof(pb));
    storyjump::NetWords w;
    const int nets = Net(&w);
    const int play = g_w_play ? storyjump::BoolFactGet(g_w_play) : -1;
    char t[40] = "-";
    if (gm.is_movie) Text(gm.guid, t);
    // the player's +0x1C counts frames: a line on any other change, else once a second
    char line[400];
    std::snprintf(line, sizeof(line),
                  "gs 0x%llX; GameMovie +0x10 %s %s (%s) +0x18 %u; player %s id %u stop %u done %u; network %d (idle %d started %d req %u, %s "
                  "its wait node); play %d",
                  static_cast<unsigned long long>(gs), gm.res ? RttiNameOf(gm.res) : "0", t, gm.index >= 0 ? NameOf(gm.index) : "-", gm.frame, pr ? "yes" : "no",
                  static_cast<unsigned>(pb[4]), static_cast<unsigned>(pb[8]), static_cast<unsigned>(pb[9]), nets, w.idle ? 1 : 0, w.started ? 1 : 0,
                  static_cast<unsigned>(w.req), nets > 0 && w.cur == g_w_cur0 ? "at" : "off", play);
    if (std::strcmp(line, s_last) == 0 && now - s_logged < 1000) return;
    std::memcpy(s_last, line, sizeof(s_last));
    s_logged = now;
    Log("[cut] flashback follow: +%.1f s %s; player frame byte %u", (now - g_w.t0) / 1000.0, line, static_cast<unsigned>(pb[0]));
}
void WatchTick(double now) noexcept {
    if (!g_w.on) return;
    bool ok = false;
    const std::uint64_t gs = Gs(&ok);
    const GmRead gm = ReadGm();
    Probe(now, gm, gs);
    WatchIn in;
    in.now = now;
    in.gs_ok = ok;
    in.gs = gs;
    in.her_index = gm.index;
    if (!g_w_dev && g_rx.ended && g_rx.m.serial == g_w_serial) in.host_ended = true, in.host_skipped = g_rx.skipped, in.host_end_ms = g_rx.end_ms;
    const double t = (now - g_w.t0) / 1000.0;
    const WatchEv ev = WatchStep(g_w, in);
    switch (ev) {
        case WatchEv::none: break;
        case WatchEv::started: {
            char t1[40] = "-";
            if (gm.is_movie) Text(gm.guid, t1);
            Log("[cut] flashback follow: %s: +%.1f s her movie began (game state Movie); her GameMovie %s %s: %s the %s", Tag(g_w_dev), t, gm.res ? RttiNameOf(gm.res) : "0", t1,
                gm.index == g_w.index ? "the same movie as" : "NOT", g_w_dev ? "table row's" : "host's");
            break;
        }
        case WatchEv::mismatch: Log("[cut] flashback follow: %s: +%.1f s her GameMovie plays %s, not %s", Tag(g_w_dev), t, NameOf(gm.index), NameOf(g_w.index)); break;
        case WatchEv::ended: {
            storyjump::NetWords w;
            const int nets = Net(&w);
            const int play = g_w_play ? storyjump::BoolFactGet(g_w_play) : -1;
            Log("[cut] flashback follow: %s: +%.1f s her flashback %s ended (%.1f s of movie); the play fact now %d, the network %s", Tag(g_w_dev), t, NameOf(g_w.index),
                (now - g_w.start_ms) / 1000.0, play, nets > 0 ? (w.idle ? "idle" : "busy (its wait loop)") : "gone");
            RefRelease("the flashback ended");
            break;
        }
        case WatchEv::no_start: {
            const int play = g_w_play ? storyjump::BoolFactGet(g_w_play) : -1;
            const bool undone = play == 1 && storyjump::BoolFactSet(g_w_play, 0);
            Log("[cut] flashback follow: %s: NO movie began within %.0f s of the play fact: %s", Tag(g_w_dev), kStartMs / 1000.0,
                undone ? "the play fact set back to 0" : play == 0 ? "the play fact is 0 again" : "the play fact could not be set back");
            RefRelease("no movie");
            break;
        }
        case WatchEv::too_long:
            Log("[cut] flashback follow: %s: the movie still plays after %.0f s: the watch ends (nothing touched)", Tag(g_w_dev), kCapMs / 1000.0);
            RefRelease("the watch's cap");
            break;
        case WatchEv::skip: {
            const char* why = scene::LocalSkip(now);
            Log("[cut] flashback follow: her follow: the host skipped his flashback %.1f s ago and hers still plays: %s%s", (now - g_rx.end_ms) / 1000.0,
                why ? "NOT skipped here: " : "skipped here through the cutscene pause", why ? why : "");
            break;
        }
    }
}

void GuestTick(double now) noexcept {
    if (!g_key || !g_guest || !RxPending(g_rx) || g_ap.on) return;
    GuestIn in;
    in.key = g_key;
    in.guest = coop::SessionRole() == 2;
    in.calls_ok = CheckOnce();
    in.off = g_off[0] ? g_off : nullptr;
    in.have = g_rx.have;
    in.handled = g_rx.handled == g_rx.m.serial;
    in.busy = g_w.on;
    in.since_begin_ms = g_rx.m.elapsed_ms + (now - g_rx.rx_ms);
    in.age_ms = now - g_rx.rx_ms;
    in.world_ready = coop::WorldReady(nullptr);
    in.incoming = coop::HostSaveIncoming() != nullptr;
    in.gs = Gs(&in.gs_ok);
    storyjump::NetWords w;
    in.net = Net(&w) > 0;
    in.since_end_ms = SinceRoomMovieEnd(now);
    const GuestOut o = GuestDecide(in);
    const bool fresh = g_told_serial != g_rx.m.serial || g_told_why != o.why;
    if (o.go == Go::no) {
        if (fresh) Log("[cut] flashback follow: the host's flashback #%u %s: not played here: %s", g_rx.m.serial, NameOf(g_rx.m.index), o.why);
        g_told_serial = g_rx.m.serial, g_told_why = o.why;
        // final when nothing can change it for this serial; a wait may still turn into a go
        g_rx.handled = g_rx.m.serial;
        return;
    }
    if (o.go == Go::wait) {
        if (fresh || now - g_told_ms >= 5000) {
            Log("[cut] flashback follow: the host's flashback #%u %s: hers waits: %s", g_rx.m.serial, NameOf(g_rx.m.index), o.why);
            g_told_serial = g_rx.m.serial, g_told_why = o.why, g_told_ms = now;
        }
        return;
    }
    Log("[cut] flashback follow: the host's flashback #%u %s (%.1f s in): %s: playing it here", g_rx.m.serial, NameOf(g_rx.m.index), in.since_begin_ms / 1000.0, o.why);
    g_told_serial = g_rx.m.serial, g_told_why = o.why;
    Begin(g_rx.m.index, g_rx.m.cliff, false, g_rx.m.serial);
}

bool g_status_pending = false;
double g_status_t0 = 0;
void StatusLine() noexcept {
    CheckOnce();
    bool ok = false;
    const std::uint64_t gs = Gs(&ok);
    storyjump::NetWords w;
    const int nets = Net(&w);
    const std::uintptr_t play = nets > 0 ? NetFact(w.inst, kPlayFactGuid) : 0, cliff = nets > 0 ? NetFact(w.inst, kCliffFactGuid) : 0;
    const GmRead gm = ReadGm();
    std::uintptr_t fact = 0;
    const char* why = "";
    const int r = EnumFact(&fact, &why);
    if (r == 0 && g_now - g_status_t0 < 3000) {
        g_status_pending = true;
        return;
    }
    g_status_pending = false;
    int idx = -1, count = -1;
    char et[40] = "-";
    const bool er = r == 1 && EnumNow(fact, &idx, et);
    if (r == 1) EnumEntry(fact, 0, &count);
    char t[40] = "-";
    if (gm.is_movie) Text(gm.guid, t);
    Log("[cut] flashback follow: status: checks %s%s%s; game state 0x%llX (private room %s, movie %s); network sqn_common_flashback %d instance(s)%s (idle %d started "
        "%d autostart %d req %u); play_flashback %d, is_memory_of_cliff %d; play_flashback_enum %s (%s; %d definition entries)%s%s; GameMovie +0x10 %s %s; "
        "cut_movie_follow=%d",
        g_calls_ok ? "ok" : "OFF", g_off[0] ? "; off: " : "", g_off, static_cast<unsigned long long>(gs), ok && InRoom(gs) ? "yes" : "no",
        ok && MoviePlays(gs) ? "yes" : "no", nets, nets > 0 ? "" : " (not registered here)", w.idle ? 1 : 0, w.started ? 1 : 0, w.autos ? 1 : 0,
        static_cast<unsigned>(w.req), play ? storyjump::BoolFactGet(play) : -1, cliff ? storyjump::BoolFactGet(cliff) : -1,
        er ? (idx >= 0 ? NameOf(idx) : "another entry") : "unread", et, count, r == 1 ? "" : "; the EnumFact: ", r == 1 ? "" : why,
        gm.res ? RttiNameOf(gm.res) : "0", t, g_key ? 1 : 0);
    if (!g_w.on && !g_ap.on) RefRelease("the status");
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_key = cfg.cut_movie_follow;
    g_host = cfg.role == Role::host && cfg.host_save;
    g_guest = cfg.role == Role::guest && cfg.host_save;
    if (cfg.role == Role::host || cfg.role == Role::guest)
        Log("[cut] flashback follow %s (cut_movie_follow=%d%s)", g_key && (g_host || g_guest) ? "on" : "off", g_key ? 1 : 0,
            !g_key                ? ": each player's own private-room flashbacks"
            : !(g_host || g_guest) ? ": host_save=0"
            : g_host              ? ": the host's private-room flashbacks are sent to the guest (MOVIE)"
                                  : ": the host's private-room flashbacks play in her own private room");
}

bool Takes() noexcept { return g_key && (g_host || g_guest) && !g_checks_failed; }

void OnMovie(const MovieMsg& m, double now_ms) noexcept {
    if (!g_key || !g_guest) return;
    if (m.op == MovieOp::begin) {
        if (RxBegin(g_rx, m, now_ms)) {
            char t[40];
            Text(m.movie, t);
            Log("[cut] flashback follow: the host's flashback #%u %s began (movie %s, %.1f s in, cliff %u)", m.serial, NameOf(m.index), t, m.elapsed_ms / 1000.0, m.cliff);
        }
        return;
    }
    if (RxEnd(g_rx, m, now_ms)) {
        Log("[cut] flashback follow: the host's flashback #%u %s ended after %.1f s (%s)", m.serial, NameOf(m.index), m.elapsed_ms / 1000.0,
            g_rx.skipped ? "skipped" : "its whole length");
    }
}

void OnNewLink() noexcept {
    if (!g_guest) return;
    if (g_rx.have) Log("[cut] flashback follow: a new link session: the host's flashback #%u is dropped here (his serials may start again)", g_rx.m.serial);
    RxNewLink(g_rx);
    g_told_serial = 0, g_told_why = nullptr, g_told_ms = 0;
}

void Tick(double now_ms) noexcept {
    g_now = now_ms;
    if (!g_key && !g_w.on && !g_ap.on && !g_status_pending) return;
    TrackRoomMovie(now_ms);
    HostTick(now_ms);
    ApplyTick(now_ms);
    WatchTick(now_ms);
    GuestTick(now_ms);
    if (g_status_pending) StatusLine();
}

bool DevCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op <= 0) {
        g_status_t0 = g_now;
        StatusLine();
        std::snprintf(msg, cap, "dev_flashback: the status %s", g_status_pending ? "follows (the room fact core loads)" : "logged");
        return true;
    }
    const auto refuse = [&](const char* why) {
        Log("[cut] flashback follow: dev_flashback refused: %s", why);
        std::snprintf(msg, cap, "dev_flashback refused: %s", why);
        return false;
    };
    if (!dev::DecideNow(devrules::Tool::world).ok()) return refuse(dev::DecideNow(devrules::Tool::world).why);
    if (const char* why = dev::RealSaveRefusal()) return refuse(why);
    if (op > kFlashbackCount) return refuse("the row is not 1..25");
    if (!CheckOnce()) return refuse(g_off);
    if (g_off[0]) return refuse(g_off);
    if (g_w.on || g_ap.on) return refuse("a flashback follow runs");
    bool ok = false;
    const std::uint64_t gs = Gs(&ok);
    if (!ok || !InRoom(gs)) return refuse("this game is not in its private room");
    if (MoviePlays(gs)) return refuse("a movie plays here");
    const double since = SinceRoomMovieEnd(g_now);
    if (since >= 0 && since < kAfterFlashbackMs) return refuse(kWhyAfterFlashback);
    storyjump::NetWords w;
    if (Net(&w) <= 0) return refuse("the flashback network is not in the registry");
    const int index = op - 1;
    Log("[cut] flashback follow: dev_flashback %d: %s (%d frames), cliff %d, in this game's own private room", op, NameOf(index), FlashbackAt(index)->frames,
        v[1] >= 1 ? 1 : 0);
    Begin(index, v[1] >= 1 ? kCliffTrue : kCliffFalse, true, 0);
    std::snprintf(msg, cap, "dev_flashback %d: %s %s", op, NameOf(index), g_ap.on ? "(the room fact core loads)" : g_w.on ? "set" : "NOT played (see the log)");
    return g_ap.on || g_w.on;
}

}  // namespace st::moviefollow
