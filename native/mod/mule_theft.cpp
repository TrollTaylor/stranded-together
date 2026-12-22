// Round 43 (M9 G73): a host MULE's grab at the guest steals one of her proxies into his MULE post; a MULE of hers that is his
// frozen mirror is told no when it asks to take a piece (mule_theft.hpp; the pure part in mule_theft_rules.hpp;
// docs/coop-session.md "MULE cargo theft").
#include "mule_theft.hpp"

#include <windows.h>

#include <intrin.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "enemy_sync.hpp"
#include "game_api.hpp"
#include "handover.hpp"
#include "link.hpp"
#include "log.hpp"
#include "mule_theft_rules.hpp"
#include "native_ui.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "world_cargo.hpp"

namespace st::mtheft {
namespace {
namespace R = mtrules;
namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the game's sites (RE'd, round 43)
// The guest's guard (r21): 0x142AA48E0 (MULE actor*, piece*) is the game's question "may this MULE take this piece": it asks the
// can-move check below for the MULE's slots 0x18, 2 and 3 (carrier actor +0xE58) and answers 0 when all three are refused. Nothing
// has moved when it is asked, except by 0x142ACC050 (call at 0x142ACC071): the camp-wide resolve 0x142B57F90 took the piece out of
// its post first. The can-move check itself is no place for a guard: the game's real add 0x142C7E280 and the slot rebuild
// 0x142CA6D40 ask it too, with the pieces already out of their slots (docs/coop-session.md "The guard's place (r21)").
// The baggage check: 0x142CD2390 (list*, dst slot*, extra*) is the game's can-move check of a list of pieces into a slot (returns
// 1 ok, 0 refused; the reason in [0x147BF4950], 3 its plain refusal, stored first at 0x142CD23E7); 0x142CD22C0 (piece, slot) the
// single-piece check through it; 0x142CD21D0 the same under the baggage lock [0x147BF49E8]. It moves nothing (run
// 20261205-032306: it returned 1 and the piece stayed): the cargo menu (0x142D1A590) and the MULE pack code (0x142AA48E0 /
// 0x142AA4980) ask it before they move. The moves themselves are requests (0x90 bytes) queued with 0x142C2A9C0 on
// [0x147BF4968] +0x46D9F0 and carried out by the manager's update 0x142C95530 on the game thread. The mover used here: the
// script export AddBaggageToDeliveryPoint(u32 piece id, u8 slot, GGUUID*) (thunk 0x142CD1350 -> 0x142CD6270): a type 1 request
// (+4 -1, +8 the piece id (its low 13 bits the index), +0xC 0x1FFFFF, +0x10 the slot, +0x11 the 16-byte GGUUID). The update finds
// the live construction point whose [cp +0x300] +8 / +0x10 is that GGUUID, takes the piece off any holder, and adds it to that
// point's carrier slot (0x142C7DBD0) when the piece's state is 1, 2 or 8. A MULE post: the construction point's carrier
// 0x142C5E250(cp) (cp +0xC8), its slot 0x13 from the carrier's slot lookup 0x142C52010 (the MULE post code 0x142CE6E40 does both).
// The live construction points: [0x147BF4960] +0x56A258 i32 count, +0x56A260 data (read at 0x142CD8A5C); cp +0x30 id, +0x34
// type (20 a MULE post), +0x300 its GGUUID holder, +0x468 the transform (position: 3 doubles).
constexpr std::uintptr_t kToPointThunk = 0x142CD1350, kToPointBody = 0x142CD6270, kCpGuid = 0x300, kCpCarrier = 0x142C5E250, kSlotLookup = 0x142C52010, kCpLiveRead = 0x142CD8A5C;
constexpr std::uintptr_t kCoreMove = 0x142CD2390, kReasonStore = 0x142CD23E7, kReason = 0x147BF4950;
constexpr std::uintptr_t kMayTake = 0x142AA48E0, kAirCall = 0x142ACC071, kAirRet = 0x142ACC076, kActEntRef = 0x68;
constexpr std::uintptr_t kCpMgrGlobal = 0x147BF4960, kCpLiveCount = 0x56A258, kCpLiveData = 0x56A260, kCpId = 0x30, kCpType = 0x34, kCpXf = 0x468;
// DSBaggage2 (handover.cpp's verified fields): [0x147BF4968] + 0x20 + i * 0x240; +0x21 the state, +0x28 the list item (+0x34
// NameCode), +0x80 held (1 on Sam), +0x90 the slot it lies in (0 on the ground), +0xD8 the entity index.
constexpr std::uintptr_t kMgrGlobal = 0x147BF4968, kArray = 0x20, kStride = 0x240, kUse = 0x21, kItem = 0x28, kHeld = 0x80, kHolder = 0x90, kEntity = 0xD8,
                         kLiCode = 0x34;
constexpr unsigned kBagMax = 7832, kCpMax = 8192;

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
    int role;  // 1 the host's, 2 the guest's
};
// clang-format off
constexpr const char* kMayTakeSig = "48 89 5C 24 08 57 48 83 EC 20 0F B6 42 21 48 8B DA 48 8B F9 84 C0 74 6A 2C 09 3C 01 76 64 48 8B 89 58 0E 00 00 B2 18 E8";
// the story lock's (ShareCanMove)
constexpr const char* kCoreMoveSig = "48 89 5C 24 20 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 70 0B FF FF B8 90 F5 00 00 E8";
constexpr const char* kReasonStoreSig = "44 89 3D 62 25 F2 04";
constexpr Site kSites[] = {
    {kToPointThunk, "E9 1B 4F 00 00", "the AddBaggageToDeliveryPoint export thunk 0x142CD1350 (-> 0x142CD6270)", 1},
    {kToPointBody, "4C 8B DC 48 81 EC E8 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 D0 00 00 00 8B 05 ?? ?? ?? ?? C5 F9 57 C0 C5 F8 11 44 24 68 "
                   "C5 FC 10 05 ?? ?? ?? ?? C7 44 24 44 FF FF FF FF C7 44 24 4C",
     "AddBaggageToDeliveryPoint body 0x142CD6270 (a type 1 request: +4 -1, +0xC 0x1FFFFF)", 1},
    {kCpCarrier, "40 53 48 83 EC 20 81 79 30 FC 00 00 00 48 8B D9 74 0D 48 8B 81 C8 00 00 00 48 83 C4 20 5B C3", "the construction point's carrier 0x142C5E250", 1},
    {kSlotLookup, "48 8B 41 18 48 63 49 10 4C 8D 04 C8 49 3B C0 74 11 48 8B 08 38 51 01", "the carrier's slot lookup 0x142C52010", 1},
    {kCpLiveRead, "48 8B B0 60 A2 56 00 48 63 80 58 A2 56 00", "the construction point live list (+0x56A260 / +0x56A258)", 1},
    {kMayTake, kMayTakeSig, "the MULE's may-take question 0x142AA48E0", 2},
    {kAirCall, "E8 6A 88 FD FF 84 C0 0F 84", "the call of it in 0x142ACC050 (asked with the piece out of its post)", 2},
};
// clang-format on

using FnToPoint = void (*)(std::uint32_t, std::uint8_t, const std::uint64_t*);
using FnCar = std::uintptr_t (*)(std::uintptr_t);
using FnSlot = std::uintptr_t (*)(std::uintptr_t, std::uint8_t);
using FnCore = std::uint64_t (*)(void*, void*, void*);
using FnMayTake = std::uint64_t (*)(void*, void*);
FnCore o_core = nullptr;
FnMayTake o_may_take = nullptr;

// ---------------------------------------------------------------- state
int g_role = 0;  // 1 host, 2 guest
// g_gate / g_on: the theft (opt-in, mule_theft=1: the host steals; the guest takes THEFT). g_guard_gate / g_guard_on: the guest's
// guard detour (mule_guard=1, the default; her sandbox only, independent of the theft). Round 43 review fix.
R::Gate g_gate = R::Gate::off_solo, g_guard_gate = R::Gate::off_solo;
bool g_on = false, g_sites_ok = false;
std::atomic<bool> g_guard_on{false};  // read by the detour on any thread
unsigned g_checks_ok = 0, g_checks_n = 0;
// host
unsigned g_grabs = 0, g_pending = 0, g_thefts = 0, g_refused = 0, g_own_pack = 0, g_move_failed = 0, g_tx_fail = 0, g_dev = 0;
double g_last_theft = -1e18, g_now = 0;
// The move in flight (the game carries out the request on its next baggage update): the theft ends only once his piece is seen in
// the post's slot; until then nothing else changes.
constexpr double kMoveWaitMs = 5000;
struct Flight {
    bool on = false;
    std::uint16_t sid = 0;
    std::uint32_t code = 0;
    int idx = -1;
    std::uintptr_t slot = 0;
    std::int32_t post_id = -1;
    double pos[3] = {}, d = 0, t0 = 0;
    unsigned before_all = 0, before_same = 0;
} g_fl;
R::Why g_last_why = R::Why::ok;
// guest
std::atomic<unsigned> g_ask_mirror{0}, g_ask_own{0}, g_ask_air{0}, g_suppressed{0}, g_take_faults{0};
std::atomic<std::uintptr_t> g_last_piece{0}, g_last_entity{0};
unsigned g_logged_supp = 0, g_rx = 0, g_rx_bad = 0, g_stolen = 0, g_no_proxy = 0;

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
}
bool ValidState(std::uint8_t t) { return t && (static_cast<std::uint8_t>(t - 1) < 8 || t > 10); }  // handover.cpp's
std::uintptr_t Mgr() { return mem::Q(A(kMgrGlobal)); }
std::uintptr_t PieceAt(int idx) {
    const std::uintptr_t mgr = Mgr();
    return mgr && idx >= 0 && static_cast<unsigned>(idx) < kBagMax ? mgr + kArray + kStride * static_cast<unsigned>(idx) : 0;
}
std::uint32_t CodeOf(std::uintptr_t bag) {
    const std::uintptr_t li = bag ? mem::Q(bag + kItem) : 0;
    std::uint32_t c = 0;
    if (li) mem::Rd(li + kLiCode, c);
    return c;
}

void PostLine(R::Line l) {
    char name[64] = {};
    link::PeerName(name, sizeof(name), nullptr, nullptr);
    char line[160];
    R::LineText(l, name, line, sizeof(line));
    const bool q = nativeui::Post(line);
    Log("[mtheft] %s: native info log: \"%s\"%s", RoleName(), line, q ? " (queued)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)");
}

// ---------------------------------------------------------------- the host: his MULE posts
bool CallCarrier(std::uintptr_t cp, std::uintptr_t* out) noexcept {
    __try {
        *out = reinterpret_cast<FnCar>(A(kCpCarrier))(cp);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallSlot(std::uintptr_t car, std::uint8_t type, std::uintptr_t* out) noexcept {
    __try {
        *out = reinterpret_cast<FnSlot>(A(kSlotLookup))(car, type);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallToPoint(std::uint32_t id, std::uint8_t slot, const std::uint64_t* guid) noexcept {
    __try {
        reinterpret_cast<FnToPoint>(A(kToPointThunk))(id, slot, guid);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct Post {
    std::uintptr_t cp = 0, slot = 0;
    std::uint64_t guid[2] = {};
    std::int32_t id = -1;
    double pos[3] = {};
    R::PostIn in;
};
constexpr unsigned kPostsMax = 64;
// The live MULE posts (type 20), their slot checked; distances from `from`. Returns the count (at most kPostsMax), `all` the
// live construction points read.
unsigned ReadPosts(const double (&from)[3], Post* out, unsigned* all, unsigned* faults) {
    *all = 0, *faults = 0;
    const std::uintptr_t mgr = mem::Q(A(kCpMgrGlobal));
    std::int32_t n = 0;
    std::uintptr_t data = 0;
    if (!mgr || !mem::Rd(mgr + kCpLiveCount, n) || !mem::Rd(mgr + kCpLiveData, data) || n <= 0 || n > static_cast<std::int32_t>(kCpMax) || !data) return 0;
    *all = static_cast<unsigned>(n);
    unsigned k = 0;
    for (std::int32_t i = 0; i < n && k < kPostsMax; ++i) {
        const std::uintptr_t cp = mem::Q(data + 8ull * static_cast<unsigned>(i));
        std::uint8_t type = 0;
        if (!cp || !mem::Rd(cp + kCpType, type) || type != R::kCpMulePost) continue;
        Post& p = out[k];
        p = Post{};
        p.cp = cp;
        p.in.mule_post = true;
        mem::Rd(cp + kCpId, p.id);
        if (!mem::Read(cp + kCpXf, p.pos, sizeof(p.pos))) {
            ++*faults;
            continue;
        }
        const double dx = p.pos[0] - from[0], dy = p.pos[1] - from[1], dz = p.pos[2] - from[2];
        p.in.d = std::sqrt(dx * dx + dy * dy + dz * dz);
        std::uintptr_t car = 0, slot = 0;
        std::uint8_t c = 0, t = 0;
        if (!CallCarrier(cp, &car) || !car || !CallSlot(car, R::kSlotMulePost, &slot) || !slot || !mem::Rd(slot, c) || !mem::Rd(slot + 1, t)) {
            ++*faults;
        } else if (c == R::kCarMulePost && t == R::kSlotMulePost) {
            // its GGUUID (the request names the post by it): unread or zero, the post is not used
            const std::uintptr_t g = mem::Q(cp + kCpGuid);
            if (g && mem::Read(g + 8, p.guid, sizeof(p.guid)) && (p.guid[0] | p.guid[1])) p.slot = slot, p.in.slot_ok = true;
        }
        ++k;
    }
    return k;
}
// The pieces in a slot now (and of NameCode `code`).
void CountIn(std::uintptr_t slot, std::uint32_t code, unsigned* all, unsigned* same) {
    *all = 0, *same = 0;
    const std::uintptr_t mgr = Mgr();
    if (!mgr || !slot) return;
    for (unsigned i = 0; i < kBagMax; ++i) {
        const std::uintptr_t b = mgr + kArray + kStride * i;
        std::uint8_t use = 0;
        if (!mem::Rd(b + kUse, use) || !ValidState(use) || mem::Q(b + kHolder) != slot) continue;
        ++*all;
        if (CodeOf(b) == code) ++*same;
    }
}

struct PieceRead {
    bool read = false, ground = false, movable = false;
    std::uint8_t state = 0;
    std::uint32_t code = 0;
};
PieceRead ReadPiece(std::uintptr_t b) {
    PieceRead r;
    std::uint8_t use = 0, held = 0;
    std::int32_t ent = -1;
    if (!b || !mem::Rd(b + kUse, use) || !ValidState(use) || !mem::Rd(b + kHeld, held) || !mem::Rd(b + kEntity, ent)) return r;
    r.code = CodeOf(b);
    r.read = r.code != 0;
    r.state = use;
    r.movable = use == 1 || use == 2 || use == 8;  // the request's consumer moves only these states
    r.ground = held != 1 && mem::Q(b + kHolder) == 0 && ent >= 0;
    return r;
}

// One theft attempt. True when his piece moved into his MULE post.
bool Theft(R::Trigger trig, char* msg, std::size_t cap) {
    const double now = link::NowMsPrecise();  // round 43 review fix: one clock (the tick's) in every M9 module
    R::TheftIn in;
    in.trig = trig, in.on = g_on, in.sites_ok = g_sites_ok, in.in_world = coop::WorldReady(nullptr);
    in.peer_takes = scene::PeerTakesMuleTheft();
    in.cooling = now - g_last_theft < R::kCooldownMs || g_fl.on;
    handover::CarriedView cv[8];
    const unsigned nc = handover::CarriedNow(cv, 8);
    R::HoldIn hi[8];
    for (unsigned i = 0; i < nc; ++i) hi[i].sid = cv[i].sid, hi[i].carried = true, hi[i].dropped = cv[i].dropped;
    const int k = R::PickHold(hi, nc);
    in.have_hold = k >= 0;
    const handover::CarriedView h = k >= 0 ? cv[k] : handover::CarriedView{};
    const std::uintptr_t piece = k >= 0 ? PieceAt(h.host_slot) : 0;
    const PieceRead pr = ReadPiece(piece);
    in.piece_read = pr.read && pr.code == h.code;
    in.piece_ground = pr.ground && pr.movable;
    // where she is: her partner body in his world (a dev op without one: his Sam)
    double her[3] = {};
    const bool at_her = esync::PartnerPlace(her);
    if (!at_her && trig == R::Trigger::dev) esync::SamPlace(her);
    static Post posts[kPostsMax];
    unsigned all = 0, faults = 0, np = 0;
    if (in.on && in.sites_ok && in.in_world && in.have_hold) np = ReadPosts(her, posts, &all, &faults);
    R::PostIn pin[kPostsMax];
    for (unsigned i = 0; i < np; ++i) pin[i] = posts[i].in;
    const int pi = R::PickPost(pin, np);
    in.have_post = pi >= 0;
    in.post_m = pi >= 0 ? posts[pi].in.d : 0;
    const R::Why w = R::Decide(in);
    g_last_why = w;
    if (w != R::Why::ok) {
        if (w == R::Why::her_own_pack) ++g_own_pack;
        else ++g_refused;
        Log("[mtheft] host: %s: no theft: %s%s (her carried proxies %u; live MULE posts %u of %u construction points%s)", R::TriggerText(trig), R::WhyText(w),
            w == R::Why::her_own_pack ? " (log only)" : "", nc, np, all, faults ? ", some unreadable" : "");
        if (k >= 0 && w == R::Why::post_far)
            Log("[mtheft] host:   her proxy sid %u (NameCode 0x%08X); his nearest MULE post #%d is %.0f m from her (reach %.0f m)", h.sid, h.code, posts[pi].id,
                posts[pi].in.d, R::ReachM(trig));
        Put(msg, cap, "mule_theft: no theft: %s", R::WhyText(w));
        return false;
    }
    const Post& p = posts[pi];
    unsigned before_all = 0, before_same = 0;
    CountIn(p.slot, h.code, &before_all, &before_same);
    Log("[mtheft] host: %s: her proxy sid %u (NameCode 0x%08X) on her; his piece #%d (state %u) lies on the ground in his world; his MULE post #%d at (%.1f, %.1f, "
        "%.1f), %.0f m from her (%u piece(s) in it, %u of that NameCode): asking the game to move his piece into it (AddBaggageToDeliveryPoint, slot 0x13)",
        R::TriggerText(trig), h.sid, h.code, h.host_slot, pr.state, p.id, p.pos[0], p.pos[1], p.pos[2], p.in.d, before_all, before_same);
    if (!CallToPoint(static_cast<std::uint32_t>(h.host_slot), R::kSlotMulePost, p.guid)) {
        ++g_move_failed;
        Log("[mtheft] host: the move request for his piece #%d did NOT go in (FAULT): nothing changed, the hand-over goes on", h.host_slot);
        Put(msg, cap, "mule_theft: the move request did NOT go in");
        return false;
    }
    g_fl = Flight{};
    g_fl.on = true, g_fl.sid = h.sid, g_fl.code = h.code, g_fl.idx = h.host_slot, g_fl.slot = p.slot, g_fl.post_id = p.id, g_fl.d = p.in.d, g_fl.t0 = now;
    for (int a = 0; a < 3; ++a) g_fl.pos[a] = p.pos[a];
    g_fl.before_all = before_all, g_fl.before_same = before_same;
    Put(msg, cap, "mule_theft: his piece sid %u: the move into MULE post #%d (%.0f m) is requested", h.sid, p.id, p.in.d);
    return true;
}

// The host, every tick while a move is in flight: his piece seen in the post's slot ends the hand-over (stolen) and tells her; not
// there within kMoveWaitMs: nothing changed (the hand-over goes on; a late move still leaves the piece once, in his post).
void FlightTick() {
    if (!g_fl.on) return;
    const double now = link::NowMsPrecise();  // round 43 review fix: the tick's clock (as Theft's t0)
    const std::uintptr_t piece = PieceAt(g_fl.idx);
    const PieceRead after = ReadPiece(piece);
    const bool there = piece && mem::Q(piece + kHolder) == g_fl.slot && CodeOf(piece) == g_fl.code;
    if (!there) {
        if (now - g_fl.t0 < kMoveWaitMs) return;
        g_fl.on = false;
        ++g_move_failed;
        Log("[mtheft] host: the move of his piece #%d did NOT go through in %.0f ms (the piece %s): nothing changed, the hand-over goes on", g_fl.idx, kMoveWaitMs,
            after.ground ? "still lies on the ground" : "is not in the post");
        return;
    }
    g_fl.on = false;
    g_last_theft = now;
    ++g_thefts;
    unsigned after_all = 0, after_same = 0;
    CountIn(g_fl.slot, g_fl.code, &after_all, &after_same);
    Log("[mtheft] host: his piece #%d (NameCode 0x%08X) is in his MULE post #%d after %.0f ms: verified (its slot is the post's, carrier 9 slot 0x13); the post holds %u "
        "piece(s) now, %u of that NameCode (was %u / %u); moved, not made: it exists exactly once in his world",
        g_fl.idx, g_fl.code, g_fl.post_id, now - g_fl.t0, after_all, after_same, g_fl.before_all, g_fl.before_same);
    const bool ended = handover::EndForTheft(g_fl.sid);
    R::Theft m;
    m.sid = g_fl.sid, m.code = g_fl.code, m.post_id = g_fl.post_id;
    for (int a = 0; a < 3; ++a) m.pos[a] = static_cast<float>(g_fl.pos[a]);
    std::uint8_t b[R::kTheftSize];
    const std::size_t len = R::EncodeTheft(m, b, sizeof(b));
    const bool sent = ended && len && wcargo::SendBag(b, len, "BAG1 THEFT");
    if (ended && !sent) ++g_tx_fail;
    Log("[mtheft] host: theft #%u: the hand-over of sid %u %s; THEFT %s", g_thefts, g_fl.sid, ended ? "ended (stolen)" : "had already ended",
        sent ? "sent to the guest (her game deletes her proxy)"
             : ended ? "NOT sent (her census check removes her proxy: the grant ended)" : "not sent (her proxy went with the hand-over's end)");
    if (ended) PostLine(R::Line::host_stolen);
}

// ---------------------------------------------------------------- the guest: the story lock's detour on the can-move check
// r15 (B2): one detour on 0x142CD2390 for world_cargo's cargo_story_lock (a pick-up of story cargo onto her Sam), installed by
// ShareCanMove. r21: the MULE guard is no longer here (below). The reads go through mem::Rd (fault-free: ds.exe's own VEH crash
// reporter fires on a first-chance access violation even when SEH catches it), the reason is stored with WriteProcessMemory.
std::atomic<CanMovePre> g_pre{nullptr};
bool g_hooked = false, g_take_hooked = false;
bool WriteReason(std::uint32_t v) noexcept {
    SIZE_T done = 0;
    return WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(A(kReason)), &v, sizeof(v), &done) && done == sizeof(v);
}
std::uint64_t H_Core(void* list, void* dst, void* extra) {
    // r20 (B1, cargo_hold_menu): under the game's force flag, or for a piece an open cargo menu took out of its slot, no refusal of
    // ours: it would leave the menu's row without a slot (the host's crash at ds.exe+0x3124365). Before the story lock: it counts.
    if (list && dst && !wcargo::CanMoveMayRefuse(list, dst)) return o_core(list, dst, extra);
    if (const CanMovePre pre = g_pre.load(std::memory_order_relaxed)) {
        if (list && dst && pre(list, dst)) {
            WriteReason(R::kMoverRefused);
            return 0;
        }
    }
    return o_core(list, dst, extra);
}

// ---------------------------------------------------------------- the guest: the MULE guard (r21)
// Any thread: atomics and mem::Rd only.
std::uint64_t H_MayTake(void* mule, void* piece) {
    R::TakeIn in;
    in.guard = g_guard_on.load(std::memory_order_relaxed);
    in.piece_in_air = reinterpret_cast<std::uintptr_t>(_ReturnAddress()) == A(kAirRet);
    std::uintptr_t ref = 0;
    if (in.guard && mule) {
        in.actor_read = mem::Rd(reinterpret_cast<std::uintptr_t>(mule) + kActEntRef, ref) && ref > 0x20;
        if (!in.actor_read) g_take_faults.fetch_add(1, std::memory_order_relaxed);  // no entity (not realized) or unread: the game's own answer
        in.frozen_mirror = in.actor_read && esync::IsFrozenMirror(ref - 0x20);
        (in.piece_in_air ? g_ask_air : in.frozen_mirror ? g_ask_mirror : g_ask_own).fetch_add(1, std::memory_order_relaxed);
    }
    if (!R::RefuseTake(in)) return o_may_take(mule, piece);
    g_last_piece.store(reinterpret_cast<std::uintptr_t>(piece), std::memory_order_relaxed);
    g_last_entity.store(ref - 0x20, std::memory_order_relaxed);
    g_suppressed.fetch_add(1, std::memory_order_relaxed);
    return 0;
}
// One detour of this module; the caller has the site's bytes checked (R::UseSite).
bool Hook(std::uintptr_t va, void* fn, void** orig, bool* hooked, const char* what) {
    if (*hooked) return true;
    void* target = reinterpret_cast<void*>(A(va));
    MH_STATUS st = MH_CreateHook(target, fn, orig);
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) {
        if (st != MH_ERROR_ALREADY_CREATED) MH_RemoveHook(target);
        Log("[mtheft] guest: the detour on 0x%llX failed (%s): %s OFF", static_cast<unsigned long long>(va), MH_StatusToString(st), what);
        return false;
    }
    *hooked = true;
    return true;
}

void GuestTick() {
    const unsigned s = g_suppressed.load(std::memory_order_relaxed);
    if (s == g_logged_supp || (s > 20 && s / 100 == g_logged_supp / 100)) return;
    std::uint32_t id = 0;
    esync::MirrorIdOf(g_last_entity.load(std::memory_order_relaxed), &id);
    const std::uintptr_t mgr = Mgr(), b = g_last_piece.load(std::memory_order_relaxed);
    const bool in_array = mgr && b >= mgr + kArray && b < mgr + kArray + kStride * kBagMax && (b - mgr - kArray) % kStride == 0;
    Log("[mtheft] guest: told a MULE of hers that is the host's mirror (id %05X) \"no\" %u time(s) when it asked to take a piece (#%d NameCode 0x%08X): nothing moved (%u in all)",
        id, s - g_logged_supp, in_array ? static_cast<int>((b - mgr - kArray) / kStride) : -1, in_array ? CodeOf(b) : 0u, s);
    g_logged_supp = s;
}

void OnTheft(const R::Theft& m) {
    ++g_rx;
    bool removed = false;
    if (!handover::ProxyStolen(m.sid, &removed)) {
        ++g_no_proxy;
        Log("[mtheft] guest: THEFT of the host's piece sid %u (NameCode 0x%08X): she has no proxy of it now: nothing to remove", m.sid, m.code);
        return;
    }
    ++g_stolen;
    Log("[mtheft] guest: THEFT: a MULE of the host's stole her proxy of sid %u (NameCode 0x%08X) into his MULE post #%d at (%.1f, %.1f, %.1f): her proxy %s", m.sid, m.code,
        m.post_id, static_cast<double>(m.pos[0]), static_cast<double>(m.pos[1]), static_cast<double>(m.pos[2]), removed ? "removed" : "could NOT be removed");
    PostLine(R::Line::her_stolen);
}

// The guest's dev checks. 3 [0 a mirror | 1 a MULE she owns]: the game's own question for a real MULE and a real piece of her world,
// once through the detour and once past it (the question moves nothing either way).
bool CallAsk(FnMayTake f, std::uintptr_t mule, std::uintptr_t piece, std::uint64_t* r) noexcept {
    __try {
        *r = f(reinterpret_cast<void*>(mule), reinterpret_cast<void*>(piece)) & 0xFF;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
const char* GuardText() { return g_guard_on.load() ? "on" : g_guard_gate == R::Gate::on ? "OFF (a byte check or the detour failed: see the install line)" : R::GateText(g_guard_gate); }
bool DevAsk(bool owned, char* msg, std::size_t cap) {
    if (g_role != 2) return Put(msg, cap, "mule_theft 3: the guest only"), false;
    if (!g_guard_on.load()) return Put(msg, cap, "mule_theft 3: the MULE guard is %s", GuardText()), false;
    if (!dev::Enabled() || dev::RealSaveRefusal() || !automation::SavesRedirected()) return Put(msg, cap, "mule_theft 3: dev tools and redirected saves only"), false;
    if (!coop::WorldReady(nullptr)) return Put(msg, cap, "mule_theft 3: not in the world"), false;
    std::uint32_t ids[64];
    std::uintptr_t actors[64], ents[64];
    const unsigned nm = owned ? esync::OwnedCopies(ids, actors, 64) : esync::FrozenCopies(ids, actors, ents, 64);
    if (!nm) return Put(msg, cap, "mule_theft 3: no %s here", owned ? "MULE she owns" : "frozen mirror of the host's"), false;
    // a piece the game itself would let one of them take: tried in turn past the detour (at most 64 pieces a MULE)
    ++g_dev;
    const std::uintptr_t mgr = Mgr();
    unsigned tried = 0;
    for (unsigned k = 0; mgr && k < nm; ++k) {
        std::uintptr_t ref = 0;
        if (!mem::Rd(actors[k] + kActEntRef, ref) || ref <= 0x20) continue;
        unsigned per = 0;
        for (unsigned i = 0; i < kBagMax && per < 64; ++i) {
            const std::uintptr_t b = mgr + kArray + kStride * i;
            const PieceRead pr = ReadPiece(b);
            std::uint8_t held = 0;
            if (!pr.read || !mem::Rd(b + kHeld, held) || (!pr.ground && held != 1)) continue;  // on the ground, or on her Sam
            ++per, ++tried;
            std::uint64_t own = 0, ours = 0;
            const std::uintptr_t slot0 = mem::Q(b + kHolder);
            if (!CallAsk(o_may_take, actors[k], b, &own)) return Put(msg, cap, "mule_theft 3: FAULT in the game's question"), false;
            if (!own) continue;
            const bool ok = CallAsk(reinterpret_cast<FnMayTake>(A(kMayTake)), actors[k], b, &ours);
            const bool same = mem::Q(b + kHolder) == slot0;
            const bool right = ok && same && (owned ? ours == 1 : ours == 0);
            Log("[mtheft] guest: dev ask: %s id %05X and her piece #%u NameCode 0x%08X (%s): the game's own answer %llu, with the guard %llu%s: %s; the piece %s",
                owned ? "a MULE she owns" : "the host's mirror", ids[k], i, pr.code, pr.ground ? "on the ground" : "on her Sam", static_cast<unsigned long long>(own),
                static_cast<unsigned long long>(ours), ok ? "" : " (FAULT)", right ? (owned ? "left to the game" : "refused by the guard") : "WRONG", same ? "did not move" : "MOVED");
            Put(msg, cap, "mule_theft 3: %s", right ? (owned ? "left to the game" : "refused by the guard") : "WRONG");
            return right;
        }
    }
    Log("[mtheft] guest: dev ask: the game itself says no for every piece tried (%u MULE(s), %u question(s)): nothing shown", nm, tried);
    Put(msg, cap, "mule_theft 3: the game says no to all %u", tried);
    return false;
}
// Any role, read only: where this world's pieces lie; a piece with no slot and no ground entity is what a wrong refusal leaves.
void PieceCount() {
    const std::uintptr_t mgr = Mgr();
    unsigned n = 0, mule = 0, post = 0, ground = 0, lost = 0;
    for (unsigned i = 0; mgr && i < kBagMax; ++i) {
        const std::uintptr_t b = mgr + kArray + kStride * i;
        std::uint8_t use = 0, held = 0, car = 0;
        std::int32_t ent = -1;
        if (!mem::Rd(b + kUse, use) || !ValidState(use)) continue;
        ++n;
        const std::uintptr_t slot = mem::Q(b + kHolder);
        if (slot) {
            if (mem::Rd(slot, car)) mule += car == R::kCarMule, post += car == R::kCarMulePost;
        } else if (mem::Rd(b + kHeld, held) && held != 1 && mem::Rd(b + kEntity, ent)) {
            ++(ent >= 0 ? ground : lost);
        }
    }
    Log("[mtheft] %s: pieces: %u in use, %u on MULEs, %u in MULE posts, %u on the ground, %u with no slot and no entity", RoleName(), n, mule, post, ground, lost);
}

}  // namespace

bool OnBag(const std::uint8_t* b, std::size_t n, double now_ms) noexcept;

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = R::GateOf(g_role, cfg.host_save, cfg.mule_theft, handover::Takes());
    g_guard_gate = R::GuardGateOf(g_role, cfg.host_save, cfg.mule_guard);
    if (g_role == 0) return;
    // the byte checks: the host's for the theft (opt-in), the guest's for her guard's detour (mule_guard)
    if ((g_role == 1 && g_gate == R::Gate::on) || (g_role == 2 && g_guard_gate == R::Gate::on)) {
        g_sites_ok = true;
        for (const Site& s : kSites) {
            if (s.role != g_role) continue;
            ++g_checks_n;
            // r21: a site this module's own detour sits on was checked before it was hooked
            if (R::UseSite(s.va == kMayTake && g_take_hooked, mem::CodeMatches(A(s.va), s.sig)) != R::SiteUse::off) {
                ++g_checks_ok;
                continue;
            }
            g_sites_ok = false;
            Log("[mtheft] %s: %s (0x%llX) byte check FAILED: MULE %s OFF", RoleName(), s.name, static_cast<unsigned long long>(s.va), g_role == 1 ? "theft" : "guard");
        }
        if (g_role == 1 && g_sites_ok && mem::RipTarget(A(kToPointThunk), 1, 5) != A(kToPointBody)) {
            g_sites_ok = false;
            Log("[mtheft] host: the AddBaggageToDeliveryPoint thunk does not jump to its body: MULE theft OFF");
        }
        if (g_role == 1) g_on = g_sites_ok;
        else g_guard_on.store(g_sites_ok && Hook(kMayTake, reinterpret_cast<void*>(&H_MayTake), reinterpret_cast<void**>(&o_may_take), &g_take_hooked, "the MULE guard"));
    }
    // the guest takes THEFT (and says kCap2MuleTheft) only with the theft on (mule_theft=1) on her side too: no ds.exe site needed
    if (g_role == 2) g_on = g_gate == R::Gate::on;
    if (g_on && g_role == 2) wcargo::SetTheftHandler(&OnBag);
    if (g_role == 1)
        Log("[mtheft] host: MULE theft %s%s", g_on ? "on" : g_gate == R::Gate::on ? "OFF (see above)" : R::GateText(g_gate),
            g_on ? " (5/5 byte checks ok; mule_theft=1, opt-in: his REAL save changes: a MULE's grab at her body steals her carried proxy into his nearest MULE "
                   "post with the game's AddBaggageToDeliveryPoint request; her own pack: log only)"
                 : g_gate == R::Gate::off_switch ? " (a MULE's grab at her body changes nothing in his world: log only)" : "");
    else
        Log("[mtheft] guest: MULE theft %s%s; MULE guard %s%s", g_on ? "on" : R::GateText(g_gate), g_on ? " (THEFT removes her proxy)" : "",
            g_guard_on.load() ? "on" : g_guard_gate == R::Gate::on ? "OFF (see above)" : R::GateText(g_guard_gate),
            g_guard_on.load() ? " (2/2 byte checks ok; the detour on the MULE's may-take question 0x142AA48E0: a MULE of hers that is the host's mirror is told no; "
                                "her own MULEs, spawns, posts and menus are left to the game; her sandbox only)"
                              : "");
}

// r15 (B2): world_cargo's cargo_story_lock's test in this module's detour on the can-move check (the guest; the byte checks of the
// check and its reason store; the detour installed once, before or after Install: r21 the MULE guard has its own site).
bool ShareCanMove(CanMovePre fn, const char** why) noexcept {
    const char* w = nullptr;
    if (!fn) w = "no test";
    else if (R::UseSite(g_hooked, mem::CodeMatches(A(kCoreMove), kCoreMoveSig)) == R::SiteUse::off || !mem::CodeMatches(A(kReasonStore), kReasonStoreSig))
        w = "the can-move check's byte checks FAILED";
    else if (!Hook(kCoreMove, reinterpret_cast<void*>(&H_Core), reinterpret_cast<void**>(&o_core), &g_hooked, "the story lock")) w = "the detour could not be installed";
    if (w) {
        if (why) *why = w;
        return false;
    }
    g_pre.store(fn, std::memory_order_relaxed);
    return true;
}

bool WantsGrab(const Config& cfg) noexcept {
    return cfg.role == Role::host && cfg.mule_theft && cfg.host_save && cfg.handover && cfg.world_cargo;
}

bool Takes() noexcept { return g_on && handover::Takes(); }

void OnGrab(std::uint64_t caller) noexcept {
    if (g_role != 1) return;
    ++g_grabs;
    if (!g_on) return;
    ++g_pending;
    if (g_grabs <= 8) Log("[mtheft] host: a MULE's grab engaged at her body (caller 0x%llX): the theft step follows", static_cast<unsigned long long>(caller));
}

bool OnBag(const std::uint8_t* b, std::size_t n, double now_ms) noexcept {
    if (!g_on || wcargorules::TypeOf(b, n) != R::kTypeTheft) return false;
    g_now = now_ms;
    R::Theft m;
    if (g_role != 2 || !R::DecodeTheft(b, n, m)) return ++g_rx_bad, false;
    OnTheft(m);
    return true;
}

void Tick(double now_ms) noexcept {
    if (g_role == 2) {
        if (!g_guard_on.load(std::memory_order_relaxed)) return;  // her guard (mule_guard) runs with the theft off too
        g_now = now_ms;
        GuestTick();
        return;
    }
    if (!g_on) return;
    g_now = now_ms;
    FlightTick();
    if (g_pending) {
        g_pending = 0;
        char msg[160];
        Theft(R::Trigger::grab, msg, sizeof(msg));
    }
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        Log("[mtheft] status (%s: %s; MULE guard %s; byte checks %u/%u; partner takes THEFT: %s): host grabs %u, thefts %u, refused %u, her own pack %u, moves failed %u, THEFT not sent "
            "%u, dev %u, last %s; guest MULE questions: %u from his mirrors (%u refused), %u from her own MULEs, %u with the piece out of its post (left to the game), %u with no entity; "
            "THEFT rx %u (%u stolen, %u without a proxy, %u bad)",
            RoleName(), g_on ? "on" : R::GateText(g_gate), GuardText(), g_checks_ok, g_checks_n, scene::PeerTakesMuleTheft() ? "yes" : "no", g_grabs, g_thefts, g_refused, g_own_pack,
            g_move_failed, g_tx_fail, g_dev, R::WhyText(g_last_why), g_ask_mirror.load(), g_suppressed.load(), g_ask_own.load(), g_ask_air.load(), g_take_faults.load(), g_rx, g_stolen,
            g_no_proxy, g_rx_bad);
        Put(msg, cap, "MULE theft: %s; MULE guard %s; thefts %u; refused %u", g_on ? "on" : R::GateText(g_gate), GuardText(), g_thefts, g_suppressed.load());
        return true;
    }
    if (op == 1) {
        if (g_role != 1 || !g_on) return Put(msg, cap, "mule_theft 1: the host with the theft on only"), false;
        if (!coop::WorldReady(nullptr)) return Put(msg, cap, "mule_theft 1: not in the world"), false;
        double from[3] = {};
        const bool her = esync::PartnerPlace(from);
        if (!her) esync::SamPlace(from);
        static Post posts[kPostsMax];
        unsigned all = 0, faults = 0;
        const unsigned np = ReadPosts(from, posts, &all, &faults);
        R::PostIn pin[kPostsMax];
        unsigned ok = 0;
        for (unsigned i = 0; i < np; ++i) pin[i] = posts[i].in, ok += posts[i].in.slot_ok ? 1u : 0u;
        const int pi = R::PickPost(pin, np);
        Log("[mtheft] host: MULE posts: %u live of %u construction points (%u slot-checked)%s; the nearest to %s: %s", np, all, ok, faults ? " (some unreadable)" : "",
            her ? "her body" : "his Sam", pi >= 0 ? "" : "none");
        if (pi >= 0) {
            unsigned in_all = 0, same = 0;
            CountIn(posts[pi].slot, 0, &in_all, &same);
            Log("[mtheft] host:   MULE post #%d at (%.1f, %.1f, %.1f), %.0f m: %u piece(s) in it", posts[pi].id, posts[pi].pos[0], posts[pi].pos[1], posts[pi].pos[2],
                posts[pi].in.d, in_all);
        }
        Put(msg, cap, "mule_theft 1: %u MULE posts, nearest %.0f m", np, pi >= 0 ? posts[pi].in.d : -1.0);
        return true;
    }
    if (op == 2) {
        if (g_role != 1) return Put(msg, cap, "mule_theft 2: the host only"), false;
        if (!dev::Enabled() || dev::RealSaveRefusal() || !automation::SavesRedirected()) return Put(msg, cap, "mule_theft 2: dev tools and redirected saves only"), false;
        ++g_dev;
        return Theft(R::Trigger::dev, msg, cap);
    }
    if (op == 3) return DevAsk(v[1] == 1.0, msg, cap);
    if (op == 4) return PieceCount(), Put(msg, cap, "mule_theft 4: see the log"), true;
    Put(msg, cap, "mule_theft <0 status | 1 MULE posts | 2 the host: a simulated grab | 3 [1 a MULE she owns] the guest: the MULE guard's check | 4 where the pieces lie>");
    return false;
}

}  // namespace st::mtheft
