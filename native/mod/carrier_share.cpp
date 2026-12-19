// Round 44 (M10 G76): floating carriers as the fourth shared vehicle kind (carrier_share.hpp; the pure part in carrier_rules.hpp;
// docs/coop-session.md "Floating carriers").
#include "carrier_share.hpp"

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
#include "carrier_rules.hpp"
#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "enemy_census.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "perf_cost.hpp"
#include "perf_rules.hpp"
#include "real_body.hpp"
#include "ride_together.hpp"
#include "scene_sync.hpp"
#include "vehicle_drive.hpp"
#include "vehicle_share.hpp"
#include "vehicle_wire.hpp"

namespace st::carshare {
namespace {
namespace R = carrules;
namespace mem = partner::mem;
using game::WorldTransform;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the game's sites (RE'd, round 44)
// DSCartGameActor (the registry's actor of a floating carrier): vtable 0x143D5F5F8, its GetRTTI getter 0x14264F320 -> 0x144BAB890.
// vt+0x10 0x1422F8AA0 the GameActor transform setter (+0x28), vt+0x18 the transform getter, vt+0x50 0x1422F7FE0 the actors'
// SetSleeping (+0x88 bit 1). DSHoveringCartEntity (the cart's entity, [actor +0x68] - 0x20): vtable 0x143D5FED0, its getter
// 0x14264F420 -> 0x144BAC0B0.
constexpr std::uintptr_t kCartVt = 0x143D5F5F8, kCartGetter = 0x14264F320, kCartRtti = 0x144BAB890;
constexpr std::uintptr_t kEntVt = 0x143D5FED0, kEntGetter = 0x14264F420, kEntRtti = 0x144BAC0B0;
constexpr std::uintptr_t kVtSet = 0x1422F8AA0, kVtXf = 0x141A87230, kVtSleep = 0x1422F7FE0;
constexpr std::uintptr_t kTeleport = 0x1422F8D90;  // the actor teleport (actor, xf): vt+0x10, then the entity's when realized
// The root walk 0x14264EAD0 (reads +0x77C; a cart id 0x12000 follows the chain), the puller setter's +0x314 -> +0x77C store
// (0x14265A3C9, inside 0x14265A370), the cart attach 0x14265A260 (cart, puller entity, flag): the puller's id into +0x77C, the
// chain's +0x774 when the puller is a cart; the player code calls it with a null puller to detach (0x1427D63C0).
constexpr std::uintptr_t kRootWalk = 0x14264EAD0, kSetPuller = 0x14265A3C9, kAttach = 0x14265A260;
// The registry (enemy::CensusRegistry): +0x440 group count, +0x448 groups; a group +0x40 count, +0x48 actors.
constexpr std::uintptr_t kRegGroupCount = 0x440, kRegGroups = 0x448, kGrpCount = 0x40, kGrpActors = 0x48;
// An actor: +0x08 id, +0x20 in use, +0x24 state (2 realized), +0x28 the transform, +0x68 the entity (+0x20), +0x88 flags.
// Round 50: the head read reaches the cart actor's +0x108 (the place mode) and +0xF8 (its cargo object).
constexpr std::uintptr_t kActId = 0x08, kActInUse = 0x20, kActState = 0x24, kActXf = 0x28, kActEnt = 0x68, kActFlags = 0x88;
constexpr std::size_t kHead = 0x110;
// The cart entity: +0x77C the puller's id, +0x774 the cart behind it. Every entity: +0x314 its actor id, +0x70 its parent.
constexpr std::uintptr_t kEPuller = 0x77C, kEChild = 0x774, kEId = 0x314, kEParent = 0x70;
// Carrier ride (RE'd this round): the cart entity's rider +0x770 (the actor id of who rides it; its getter 0x14264EC00 and the
// setter's store 0x14265A5F0 are byte-checked) and its mode +0x698 (the mode update 0x14265D4F0: 1 ridden, 2 pulled, 0 free, 3 no
// hover, 4 +0x730). Read only.
constexpr std::uintptr_t kERider = 0x770, kEMode = 0x698;
constexpr std::uintptr_t kRiderGet = 0x14264EC00, kRiderStore = 0x14265A5F0, kModeRead = 0x14265D5B2;
constexpr std::uint32_t kBitAsleep = 2u;
// Carrier ride, dev runs only (read only): the ride action's cart targeting 0x142794870 (its context = action +0x60): +0x2B8 the
// candidates, +0x220 their entities, +0x238 their places (0x40 apart), +0x218 the pick, +0x2BC its index, +0x2D0 the reach bits.
constexpr std::uintptr_t kTgtClear = 0x1427948C3, kTgtCount = 0x142794905;
// Round 50 (r14), the guard: the cart actor's place mode +0x108 (1 in the world, 2 stored as cargo; carrier_rules.hpp "the guard"),
// written only by the mode setter 0x14265A0B0 (actor, mode, xf): its tail (+0xC8 = none when unrealized, then the +0x108 store) is
// byte-checked for the read; its entry for the dev ops' call (the realize / put-away stand-ins: hidden runs only). Its cargo object
// +0xF8 (dereferenced by the setter without a check: the call needs it set and readable) and +0xD0 (read +0x34 when set).
constexpr std::uintptr_t kPlaceStore = 0x14265A21B, kPlaceFn = 0x14265A0B0;
constexpr std::uintptr_t kActPlace = 0x108, kActCargo = 0xF8, kActD0 = 0xD0;

enum Group : unsigned {
    kRead = 1u,    // the classes and the fields: the census, the holds, the owner's frames
    kPose = 2u,    // the teleport and the sleep: the mirrors
    kAttachG = 4u, // the game's cart attach: the dev pull, the detach after a ride
    kRide = 8u,    // the rider / mode fields: carrier ride (carrier_ride=1)
    kTarget = 16u, // the ride action's cart targeting fields: the dev runs' 'cart targeting' line
    kPlace = 32u,  // round 50: the place mode +0x108 read (the guard's "stored")
    kPlaceCall = 64u,  // round 50: the mode setter's call (dev ops 11 / 12 only; her spares with carrier_spares=1)
};
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
    unsigned group;
};
// clang-format off
constexpr Site kSites[] = {
    {kRootWalk,  "40 56 48 83 EC 20 8B 91 7C 07 00 00 48 8B F1 81 FA FF FF 1F 00 75 08", "the cart root walk (+0x77C)", kRead},
    {kSetPuller, "8B AD 14 03 00 00 48 85 F6 74 09 48 8B CE FF 15 ?? ?? ?? ?? 89 AF 7C 07 00 00", "the puller setter (+0x314 -> +0x77C)", kRead},
    {kVtXf,      "48 8D 41 28 C3", "GameActor transform getter (+0x28)", kRead},
    {kVtSet,     "C5 F8 10 02 C5 F8 11 41 28 C5 FB 10 4A 10 C5 FB 11 49 38 48 83 C1 40 48 83 C2 18 48 3B CA 74 0E", "GameActor transform setter (vt+0x10)", kPose},
    {kTeleport,  "40 53 48 83 EC 20 48 8B 01 48 8B D9 FF 50 10 83 7B 24 02 75 3A 48 8B 43 68", "the actor teleport", kPose},
    {kVtSleep,   "44 8B 81 88 00 00 00 41 8B C0 D1 E8 24 01 3A C2 74 45", "the actors' SetSleeping (vt+0x50)", kPose},
    {kAttach,    "40 55 56 57 48 83 EC 20 48 8B FA 48 8B F1 8B 91 7C 07 00 00 41 0F B6 E8 48 8B 0D ?? ?? ?? ?? E8", "the cart attach", kAttachG},
    {kRiderGet,  "48 83 EC 28 8B 91 70 07 00 00 48 8B 0D ?? ?? ?? ?? E8", "the cart rider getter (+0x770)", kRide},
    {kRiderStore, "89 9F 70 07 00 00", "the rider setter's store (+0x770)", kRide},
    {kModeRead,  "8B 8B 98 06 00 00", "the cart mode update's read (+0x698)", kRide},
    {kTgtClear,  "48 89 B9 18 02 00 00 4C 8B FA 48 8B 05 ?? ?? ?? ?? 48 8B D9", "the cart targeting's pick (+0x218)", kTarget},
    {kTgtCount,  "39 B9 B8 02 00 00 0F 86", "the cart targeting's candidates (+0x2B8)", kTarget},
    {kPlaceStore, "C7 83 C8 00 00 00 FF FF 1F 00 48 8D 4C 24 20 89 BB 08 01 00 00", "the cart place mode store (+0x108)", kPlace},
    {kPlaceFn,   "48 89 5C 24 10 55 56 57 48 81 EC 90 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4", "the cart place mode setter", kPlaceCall},
};
struct VtEntry {
    unsigned off;
    std::uintptr_t fn;
    unsigned group;
};
constexpr VtEntry kVtEntries[] = {{0x10, kVtSet, kPose}, {0x18, kVtXf, kRead}, {0x50, kVtSleep, kPose}};
// clang-format on

using FnBool = void (*)(std::uintptr_t actor, std::uint8_t on);
using FnXf = void (*)(std::uintptr_t actor, const WorldTransform* xf);
using FnAttach = void (*)(std::uintptr_t cart, std::uintptr_t puller, std::uint8_t flag);
using FnPlace = void (*)(std::uintptr_t actor, std::int32_t mode, const WorldTransform* xf);

// ---------------------------------------------------------------- state
int g_role = 0;  // 1 host, 2 guest
R::Gate g_gate = R::Gate::off_solo;
bool g_on = false;
unsigned g_groups = 0, g_checks_ok = 0, g_checks_n = 0;
std::uint32_t g_load = 0xFFFFFFFFu;
double g_now = 0, g_last_full = -1e18, g_last_walk = -1e18, g_last_frame = -1e18, g_last_status = -1e18;
std::vector<std::uintptr_t> g_cart_groups;

struct Car {
    std::uintptr_t actor = 0, entity = 0;
    std::uint32_t id = 0, a88 = 0, puller = R::kNoId, child = R::kNoId;
    std::uint32_t rider = R::kNoId;  // carrier ride: entity +0x770 (kRide)
    std::int32_t mode = -1;          // ... +0x698
    int state = 0;
    double pos[3] = {};
    float rot[9] = {};
    bool seen = false, home_ok = false;
    double home[3] = {};
    R::HoldOut hold;
    R::Hold logged_hold = R::Hold::none;
    double held_ms = -1e18;
    R::Own own;
    // owner side
    double prev[3] = {}, prev_ms = -1e18;
    float vel[3] = {};
    bool moving = false;
    double last_send = -1e18;
    int rest_sent = R::kRestFrames;
    double claim_ms = -1e18, release_ms = -1e18, deny_until = -1e18;
    bool host_conflict_logged = false;
    // round 45 (review fix): the host's take-back she did not hear (BACK once the partner is back), his BACK-again rate, her RELEASE
    // count (capped: R::kMaxReleases)
    bool back_due = false;
    double answer_ms = -1e18;
    int releases = 0;
    // mirror
    bool have_frame = false, mirrored = false, unmatched_logged = false;
    R::Entry frame;
    double frame_rx = -1e18;
    R::MatchHow how = R::MatchHow::none;
    std::uint32_t ours = 0;
    unsigned poses = 0;
    double mirror_from[3] = {};  // the first frame's place of this mirror (its move while mirrored)
    double mirror_moved = 0;     // the last mirror's move (m)
    // carrier ride, the rider's side (our Sam rides it)
    std::uint32_t root = R::kNoId;  // RootOf(+0x77C) this walk
    bool riding = false, seat_on_sent = false, detach_pending = false, cur_ok = false, settled = false, noclaim_logged = false;
    double ride_ms = -1e18, off_ms = -1e18, seat_ms = -1e18, ride_log_ms = -1e18;
    double cur_lpos[3] = {}, sent_lpos[3] = {}, mount_lpos[3] = {}, ride_from[3] = {}, seat_drift_max = 0;
    float cur_lrot[9] = {}, sent_lrot[9] = {};
    unsigned seats_tx = 0;
    // carrier ride, the puller's side (the partner's SEAT on our copy)
    bool pseat_on = false, pseat_logged = false, seat_stored_logged = false;
    double pseat_rx = -1e18, pseat_lpos[3] = {};
    float pseat_lrot[9] = {};
    // carrier ride, copies of the host's new carriers: the host marks one new this session (fresh); the guest draws the host's
    // carrier `alias` (his id and home) with this spare carrier of her world
    bool fresh = false;
    std::uint32_t alias = 0;
    float alias_home[3] = {};
    // round 50 (r14), the guard: the place mode (+0x108; R::kPlaceUnknown without its byte check), the cargo object (+0xF8); when
    // last seen / realized; a jump of our own copy this walk; the last place it was deployed; GONE sent for this leave; frames
    // went out since the last GONE; the partner's last good frame's sender clock; her last frame with a hold / a move (the
    // take-back); the partner's frame dropped because our copy is stored here (for the dev realize of her copy)
    std::int32_t place = R::kPlaceUnknown;
    std::uintptr_t cargo = 0;
    double seen_ms = -1e18, realized_ms = -1e18;
    bool jumped = false, gone_sent = false, frames_out = false, stored_logged = false, apart_logged = false;
    std::uint32_t posed_epoch = 0;  // r14 fixer (the host): the guest ownership epoch a frame of hers was posed under
    double good[3] = {};
    bool good_ok = false;
    std::uint32_t frame_sender_ms = 0;
    double active_rx_ms = -1e18;
    double stored_rx = -1e18, stored_pos[3] = {};
};
std::map<std::uint32_t, Car> g_cars;
std::map<std::uint32_t, std::uint32_t> g_alias;  // the guest: the host's carrier id -> our spare drawing it (this world load)
bool g_ride_cfg = false;                          // carrier_ride=1
bool g_census_done = false;                       // the first full census of this world load is in (later ids: new this session)
double g_census_ms = -1e18;                       // ... when (carriers that register in the next 30 s are the save's own)
constexpr double kFreshAfterMs = 30000.0, kFreshNearM = 30.0;  // a deploy: 30 s after the census or later, within 30 m of our Sam
bool g_dev_adopt = false;                         // hidden runs (carriers 8 1): the host's fresh carriers are drawn with a spare here
std::uint32_t g_no_spare_logged = 0;
unsigned g_seats_tx = 0, g_seats_rx = 0, g_takeovers = 0, g_detaches = 0, g_adopts = 0, g_rides = 0;
R::ErrStats g_seat_err;    // the partner body against its seat on our carrier (m)
R::ErrStats g_ride_drift;  // our riding Sam's seat against the seat 1 s after the mount (m): does the parent carry him?
double g_rt_last = -1e18;
std::uint32_t g_sam_id = R::kNoId;
bool g_fast = false;  // the partner rides one of the carriers we own: CAR1 30 a second
bool g_awake_near = false;      // carriers 10 1: a mirror near our Sam (or one he rides) is not held asleep
constexpr double kAwakeM = 5.0;
unsigned g_prompt_logs = 0;
std::map<std::uint32_t, bool> g_unknown_logged;  // partner ids with no carrier here (this world load)
std::uint16_t g_seq = 0;
unsigned g_tx = 0, g_tx_fail = 0, g_rx = 0, g_rx_bad = 0, g_rx_world = 0, g_claims = 0, g_grants = 0, g_denies = 0, g_releases = 0, g_backs = 0;
unsigned g_mirrors = 0, g_poses = 0, g_pose_fail = 0, g_sleep_fail = 0, g_frames_rx = 0, g_frames_dropped = 0;
unsigned g_backs_again = 0, g_release_giveups = 0;  // round 45: the host's BACK to a stale view; her RELEASE retries given up
bool g_peer_logged = false, g_linked = false;
R::ErrStats g_err;
// the dev ops
std::uint32_t g_deploy_id = 0, g_tow_id = 0;
double g_tow_start[3] = {}, g_tow_max = 0, g_tow_game_m = 0, g_tow_last[3] = {};
unsigned g_tow_assists = 0, g_tow_ticks = 0;
bool g_tow_last_ok = false;
// round 50 (r14): the guard (carrier_guard=1), her spares without carrier ride (carrier_spares=1), and their counters; the dev
// realize's wake (carriers 11: the sleep set, then cleared 1 s later), the dev mute (carriers 14)
bool g_guard_cfg = false, g_spares_cfg = false;
unsigned g_gone_tx = 0, g_gone_rx = 0, g_jumps_refused = 0, g_stored_drops = 0, g_apart_drops = 0, g_guard_takebacks = 0, g_stored_denies = 0, g_seat_stored = 0;
std::uint32_t g_wake_id = 0;
std::uintptr_t g_wake_actor = 0;
double g_wake_ms = -1e18, g_mute_until = -1e18;

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
std::uint8_t WeAre() { return g_role == 1 ? R::kOwnerHost : R::kOwnerGuest; }
bool WeOwn(const Car& c) { return c.own.owner == WeAre(); }
const char* OwnerName(std::uint8_t o) { return o == R::kOwnerGuest ? "guest" : "host"; }
const char* PartnerName() { return g_role == 1 ? "guest" : "host"; }
// Carrier ride is on: carrier_ride=1 and its fields' byte checks here, and the partner's CAPS3 say kCap3CarrierRide.
bool RideHere() { return g_on && g_ride_cfg && (g_groups & kRide); }
bool RideOn() { return RideHere() && scene::PeerTakesCarrierRide(); }
// Round 50 (r14): the guard is on here (carrier_guard=1); GONE goes only to a partner whose CAPS3 say kCap3CarrierGuard.
bool GuardHere() { return g_on && g_guard_cfg; }
bool GuardPeer() { return GuardHere() && scene::PeerTakesCarrierGuard(); }
// ... her spares for the host's new carriers (and his fresh flag for them): carrier_spares=1 on this side only (round 50: no longer
// part of carrier ride, so carrier ride can be on while the spares stay off until their own run passes).
bool SparesHere() { return g_on && g_spares_cfg; }
bool Realized(const Car& c) { return c.entity && c.state == 2; }
void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    if (!msg || !cap) return;
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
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
bool CallAttach(std::uintptr_t cart, std::uintptr_t puller) noexcept {
    __try {
        reinterpret_cast<FnAttach>(A(kAttach))(cart, puller, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CallPlaceRaw(std::uintptr_t actor, std::int32_t mode, const WorldTransform* xf) noexcept {
    __try {
        reinterpret_cast<FnPlace>(A(kPlaceFn))(actor, mode, xf);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// Round 50: the game's cart place mode setter (1 into the world at xf, 2 stored as cargo) on a cart actor, only when its byte check
// passed and the pointers it dereferences without a check read (its cargo object +0xF8 and that object's +0x88; +0xD0's +0x34
// when set). `why`: the refusal.
bool CallPlace(std::uintptr_t actor, std::int32_t mode, const WorldTransform* xf, const char** why) noexcept {
    *why = nullptr;
    if (!(g_groups & kPlaceCall)) return *why = "the mode setter's byte check failed", false;
    if (mode == 1 && !xf) return *why = "no place", false;
    const std::uintptr_t cargo = mem::Q(actor + kActCargo);
    std::uint8_t b = 0;
    if (!cargo || !mem::Rd(cargo + 0x88, b)) return *why = "its cargo object is not readable", false;
    const std::uintptr_t d0 = mem::Q(actor + kActD0);
    float f = 0;
    if (d0 && !mem::Rd(d0 + 0x34, f)) return *why = "its +0xD0 object is not readable", false;
    if (!CallPlaceRaw(actor, mode, xf)) return *why = "the call FAULTED", false;
    return true;
}

bool SamEntity(std::uintptr_t* e_out, WorldTransform* wt) {
    game::Entity* e = nullptr;
    if (!game::TryGetLocalPlayer(&e) || !e) return false;
    if (wt && !game::TryGetTransform(e, wt)) return false;
    *e_out = reinterpret_cast<std::uintptr_t>(e);
    return true;
}
std::uint32_t OurWorld() {
    std::uint32_t c = 0;
    vshare::WorldReadyNow(&c);
    return c;
}

// ---------------------------------------------------------------- the census
bool ReadCar(std::uintptr_t o, Car& c) {
    std::uint8_t head[kHead];
    if (!o || !mem::Read(o, head, sizeof(head))) return false;
    std::uintptr_t vt = 0;
    std::memcpy(&vt, head, 8);
    if (vt != A(kCartVt)) return false;
    std::uint32_t id = 0;
    std::memcpy(&id, head + kActId, 4);
    if (!R::IsCartId(id) || !head[kActInUse]) return false;
    c.actor = o, c.id = id;
    std::memcpy(&c.state, head + kActState, 4);
    std::memcpy(c.pos, head + kActXf, 24);
    std::memcpy(c.rot, head + kActXf + 0x18, 36);
    std::memcpy(&c.a88, head + kActFlags, 4);
    // round 50: the place mode (1 the world, 2 stored as cargo) and the cargo object
    c.place = R::kPlaceUnknown;
    if (g_groups & kPlace) std::memcpy(&c.place, head + kActPlace, 4);
    std::memcpy(&c.cargo, head + kActCargo, 8);
    std::uintptr_t ep = 0;
    std::memcpy(&ep, head + kActEnt, 8);
    c.entity = 0, c.puller = R::kNoId, c.child = R::kNoId;
    if (ep) {
        const std::uintptr_t e = ep - 0x20;
        if (mem::Q(e) == A(kEntVt)) {
            c.entity = e;
            mem::Rd(e + kEPuller, c.puller);
            mem::Rd(e + kEChild, c.child);
            if (g_groups & kRide) {
                mem::Rd(e + kERider, c.rider);
                mem::Rd(e + kEMode, c.mode);
            }
        }
    }
    return true;
}

bool SamNear(const double (&p)[3], double m) {
    std::uintptr_t sam = 0;
    WorldTransform wt{};
    if (!SamEntity(&sam, &wt)) return false;
    const double sp[3] = {wt.pos.x, wt.pos.y, wt.pos.z};
    return R::Dist(p, sp) <= m;
}

void Walk() {
    for (auto& kv : g_cars) kv.second.seen = false;
    const std::uintptr_t reg = enemy::CensusRegistry();
    std::int32_t ng = 0;
    if (!reg || !mem::Rd(reg + kRegGroupCount, ng) || ng <= 0 || ng > 512) {
        g_cart_groups.clear();
        return;
    }
    const std::uintptr_t garr = mem::Q(reg + kRegGroups);
    if (!garr) return;
    // Round 17 (R3; perf_rules.hpp CartFullWalkDue): every 10 s, and every 2 s while no cart group is known; with perf_alone=1 and
    // no fresh actor index that 2 s is 10 s (the full walk was 4.3 ms here, about 12 ms on the tester's PC, every 2 s in a world
    // with no carriers). With actor_index=1 and a fresh index the full walk is a filter over it (no registry walk).
    const bool index_fresh = actidx::On() && actidx::Fresh(actidx::MaxAgeMs());
    const bool full = perfrules::CartFullWalkDue(g_now - g_last_full, !g_cart_groups.empty(), index_fresh, perfcost::AloneOn());
    std::vector<std::uintptr_t> found, objs;
    const std::uintptr_t cvt = A(kCartVt);
    // the index's carts (their vtable at the pass), each read again now (its vtable, ReadCar's header), grouped by their group
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> from_index;  // {group, actor}
    const bool use_index = full && actidx::Take(actidx::Use::carshare, actidx::MaxAgeMs(), "[carriers]");
    std::vector<std::uintptr_t> groups;
    if (use_index) {
        g_last_full = g_now;
        for (const actidx::Entry& e : actidx::Current()) {
            if (e.vt != cvt) continue;
            from_index.emplace_back(e.grp, e.o);
            if (std::find(groups.begin(), groups.end(), e.grp) == groups.end()) groups.push_back(e.grp);
        }
    } else if (full) {
        g_last_full = g_now;
        groups.resize(static_cast<std::size_t>(ng));
        if (!mem::Read(garr, groups.data(), groups.size() * 8)) return;
    } else groups = g_cart_groups;
    for (const std::uintptr_t g : groups) {
        std::int32_t cnt = 0;
        if (use_index) {
            objs.clear();
            for (const auto& ga : from_index)
                if (ga.first == g) objs.push_back(ga.second);
        } else {
            if (!g || !mem::Rd(g + kGrpCount, cnt) || cnt <= 0 || cnt > 8192) continue;
            const std::uintptr_t arr = mem::Q(g + kGrpActors);
            if (!arr) continue;
            objs.resize(static_cast<std::size_t>(cnt));
            if (!mem::Read(arr, objs.data(), objs.size() * 8)) continue;
        }
        bool any = false;
        for (const std::uintptr_t o : objs) {
            if (!o || mem::Q(o) != cvt) continue;
            any = true;
            Car tmp;
            if (!ReadCar(o, tmp)) continue;
            const bool is_new = g_cars.find(tmp.id) == g_cars.end();
            Car& c = g_cars[tmp.id];
            if (c.actor && c.actor != o) {
                // a new actor under the same id: our sleep bit belongs to the old one
                c.ours = 0, c.mirrored = false;
            }
            // carrier ride: a carrier first seen after this world load's first full census is new this session (a deploy)
            // (run 20261209-101819: a carrier of the save itself registered 15 s after the world load, 7 m from Sam's start place)
            if (is_new && g_census_done && g_now - g_census_ms >= kFreshAfterMs && SparesHere() && R::PosOk(tmp.pos) && SamNear(tmp.pos, kFreshNearM)) {
                c.fresh = true;
                Log("[carriers] %s: carrier 0x%06X is new this session (a deploy) at (%.1f, %.1f, %.1f)%s", RoleName(), tmp.id, tmp.pos[0], tmp.pos[1], tmp.pos[2],
                    g_role == 1 ? ": the guest's game draws it with a spare carrier of her sandbox" : "");
            }
            c.actor = tmp.actor, c.id = tmp.id, c.state = tmp.state, c.a88 = tmp.a88, c.entity = tmp.entity, c.puller = tmp.puller, c.child = tmp.child;
            c.rider = tmp.rider, c.mode = tmp.mode;
            if (c.place != tmp.place && c.seen_ms > -1e17 && (g_groups & kPlace) && (tmp.place == R::kPlaceStored || c.place == R::kPlaceStored))
                Log("[carriers] %s: carrier 0x%06X %s (place mode %d -> %d) at (%.1f, %.1f, %.1f)", RoleName(), tmp.id,
                    tmp.place == R::kPlaceStored ? "stored as cargo here (put away)" : "deployed in the world here", c.place, tmp.place, tmp.pos[0], tmp.pos[1], tmp.pos[2]);
            c.place = tmp.place, c.cargo = tmp.cargo;
            std::memcpy(c.pos, tmp.pos, sizeof(c.pos));
            std::memcpy(c.rot, tmp.rot, sizeof(c.rot));
            c.seen = true;
            c.seen_ms = g_now;
            if (Realized(c)) c.realized_ms = g_now;
            if (!c.home_ok && R::PosOk(c.pos)) {
                std::memcpy(c.home, c.pos, sizeof(c.home));
                c.home_ok = true;
            }
        }
        if (any) found.push_back(g);
    }
    if (full) {
        g_cart_groups = found;
        if (!g_census_done && !found.empty()) g_census_done = true, g_census_ms = g_now;
    }
}

// ---------------------------------------------------------------- carrier ride: the rider's side
// Our Sam in carrier c's actor frame (c's place from this walk).
bool SeatOf(const Car& c, const WorldTransform& sam, double (&lp)[3], float (&lr)[9]) {
    const double sp[3] = {sam.pos.x, sam.pos.y, sam.pos.z};
    float sr[9];
    std::memcpy(sr, &sam.rot, sizeof(sr));
    R::LocalOf(c.pos, c.rot, sp, sr, lp, lr);
    return R::SeatSane(lp, lr);
}
const char* CopyText(const Car& c) {
    if (c.alias) return "our spare drawing the host's carrier";
    if (c.mirrored) return "the partner's frames pose it here";
    return WeOwn(c) ? "ours" : "the partner's";
}
// Our Sam gets on / rides / gets off carrier c (the game's own ride parents him to it). Logs the mount, a line a second while he
// rides (the seat's drift from where it settled 1 s after the mount: does the parent carry him while the partner's frames move
// the copy?), and the get-off.
void RideState(Car& c, bool rides, const WorldTransform* sam) {
    c.cur_ok = rides && sam && SeatOf(c, *sam, c.cur_lpos, c.cur_lrot);
    if (rides && !c.riding) {
        c.riding = true, c.ride_ms = g_now, c.ride_log_ms = g_now, c.detach_pending = false, c.settled = false, c.seat_drift_max = 0;
        c.seat_on_sent = false, c.seat_ms = -1e18, c.noclaim_logged = false;
        std::memcpy(c.ride_from, c.pos, sizeof(c.ride_from));
        ++g_rides;
        Log("[carriers] %s: our Sam rides carrier 0x%06X (the game's ride: mode %d, rider 0x%06X%s, puller 0x%06X; %s): seat (%.2f, %.2f, %.2f)%s", RoleName(), c.id, c.mode,
            c.rider, c.rider == g_sam_id && g_sam_id != R::kNoId ? " = our Sam" : "", c.puller, CopyText(c), c.cur_lpos[0], c.cur_lpos[1], c.cur_lpos[2],
            c.cur_ok ? "" : " (not a sane seat)");
        return;
    }
    if (!rides && c.riding) {
        c.riding = false, c.off_ms = g_now, c.detach_pending = true, c.cur_ok = false;
        Log("[carriers] %s: our Sam got off carrier 0x%06X after %.1f s: it moved %.1f m while he rode, his seat drifted max %.2f m; mode %d, rider 0x%06X, puller "
            "0x%06X (%s)",
            RoleName(), c.id, (g_now - c.ride_ms) / 1000.0, R::Dist(c.pos, c.ride_from), c.seat_drift_max, c.mode, c.rider, c.puller, CopyText(c));
        return;
    }
    if (!rides || !c.cur_ok) return;
    if (!c.settled && g_now - c.ride_ms >= 1000) {
        c.settled = true;
        std::memcpy(c.mount_lpos, c.cur_lpos, sizeof(c.mount_lpos));
    }
    double drift = 0;
    if (c.settled) {
        drift = R::Dist(c.cur_lpos, c.mount_lpos);
        g_ride_drift.Add(drift);
        if (drift > c.seat_drift_max) c.seat_drift_max = drift;
    }
    if (g_now - c.ride_log_ms >= 1000) {
        c.ride_log_ms = g_now;
        Log("[carriers] %s: ride: carrier 0x%06X mode %d rider 0x%06X puller 0x%06X at (%.1f, %.1f, %.1f), moved %.1f m since the mount (%s); our Sam's seat (%.2f, %.2f, "
            "%.2f), drift %.2f m (max %.2f)",
            RoleName(), c.id, c.mode, c.rider, c.puller, c.pos[0], c.pos[1], c.pos[2], R::Dist(c.pos, c.ride_from), CopyText(c), c.cur_lpos[0], c.cur_lpos[1], c.cur_lpos[2],
            drift, c.seat_drift_max);
    }
}

// The holds of this world (our Sam pulls / rides it, a vehicle tows it, the dev tow), and the owner side's velocity.
void Classify() {
    std::uintptr_t sam = 0;
    std::uint32_t sam_id = R::kNoId;
    std::uintptr_t sam_parent = 0;
    WorldTransform sam_wt{};
    bool sam_xf = false;
    if (SamEntity(&sam, nullptr)) {
        mem::Rd(sam + kEId, sam_id);
        sam_parent = mem::Q(sam + kEParent);
        sam_xf = game::TryGetTransform(reinterpret_cast<game::Entity*>(sam), &sam_wt);
    }
    g_sam_id = sam_id;
    // the shared vehicles' entity ids (a tow's root)
    static vshare::Unit units[128];
    const std::size_t nu = vshare::SharedUnits(units, 128);
    struct Veh {
        std::uint32_t eid, host_id;
        bool ours;
    };
    std::vector<Veh> vehs;
    for (std::size_t i = 0; i < nu; ++i) {
        if (!units[i].entity) continue;
        std::uint32_t eid = R::kNoId;
        if (!mem::Rd(units[i].entity + kEId, eid) || eid == R::kNoId) continue;
        std::uint8_t owner = 0;
        std::uint32_t epoch = 0;
        if (!vdrive::OwnerOf(units[i].key.id, &owner, &epoch)) owner = 0;
        vehs.push_back({eid, units[i].key.id, owner == WeAre()});
    }
    for (auto& kv : g_cars) {
        Car& c = kv.second;
        if (!c.seen) continue;
        R::HoldIn in;
        in.root = R::RootOf(c.puller, [](std::uint32_t id) {
            const auto it = g_cars.find(id);
            return it == g_cars.end() ? R::kNoId : it->second.puller;
        });
        in.sam_id = sam_id;
        in.sam_rides = c.entity && sam_parent == c.entity;
        in.dev_tow = g_tow_id == c.id;
        for (const Veh& v : vehs)
            if (v.eid == in.root) in.vehicle_host_id = v.host_id, in.vehicle_ours = v.ours;
        c.hold = R::Classify(in);
        c.root = in.root;
        if (c.hold.ours) c.held_ms = g_now;
        if (g_groups & kRide) RideState(c, in.sam_rides, sam_xf ? &sam_wt : nullptr);
        if (c.hold.hold != c.logged_hold) {
            c.logged_hold = c.hold.hold;
            if (c.hold.hold != R::Hold::none)
                Log("[carriers] %s: carrier 0x%06X: %s%s (root id 0x%06X)", RoleName(), c.id, R::HoldText(c.hold.hold), c.hold.ours ? " (this world holds it)" : "", in.root);
            if (c.hold.hold == R::Hold::vehicle) Log("[carriers] %s: carrier 0x%06X: hitched to the shared vehicle 0x%06X (the host's id)", RoleName(), c.id, c.hold.tow_host_id);
        }
        // round 50, the guard: a jump of a copy we do not pose (a put-away's storage spot, a teleport) and the last place it was
        // deployed (GONE's place)
        c.jumped = GuardHere() && !c.mirrored && c.prev_ms > -1e17 && R::Jump(c.prev, c.prev_ms, c.pos, g_now);
        if (c.jumped) Log("[carriers] %s: carrier 0x%06X jumped %.1f m in %.0f ms (not a carrier's move)", RoleName(), c.id, R::Dist(c.prev, c.pos), g_now - c.prev_ms);
        if (!c.jumped && R::Deployed(Realized(c), c.place) && R::PosOk(c.pos)) std::memcpy(c.good, c.pos, sizeof(c.good)), c.good_ok = true;
        // velocity of our own carriers (the owner's frames)
        if (c.prev_ms > -1e17) R::Velocity(c.prev, c.prev_ms, c.pos, g_now, c.vel);
        std::memcpy(c.prev, c.pos, sizeof(c.prev));
        c.prev_ms = g_now;
        const double sp = std::sqrt(c.vel[0] * c.vel[0] + c.vel[1] * c.vel[1] + c.vel[2] * c.vel[2]);
        c.moving = !c.mirrored && sp > R::kMovingMps;
        if (c.moving || c.hold.ours) c.rest_sent = 0;
    }
}

// ---------------------------------------------------------------- messages
R::Entry EntryOf(const Car& c) {
    R::Entry e;
    e.id = c.id, e.hold = c.hold.hold, e.tow_host_id = c.hold.tow_host_id, e.epoch = c.own.epoch;
    e.flags = static_cast<std::uint8_t>((c.moving ? R::kFlagMoving : 0) | (c.hold.hold == R::Hold::ride ? R::kFlagRider : 0) | (c.fresh ? R::kFlagFresh : 0));
    for (int a = 0; a < 3; ++a) e.home[a] = static_cast<float>(c.home_ok ? c.home[a] : c.pos[a]), e.pos[a] = c.pos[a], e.vel[a] = c.vel[a];
    std::memcpy(e.rot, c.rot, sizeof(e.rot));
    // carrier ride: our spare drawing one of the host's carriers speaks with his id and home
    if (c.alias) {
        e.id = c.alias;
        std::memcpy(e.home, c.alias_home, sizeof(e.home));
    }
    return e;
}
bool Send(R::Msg& m) {
    if (g_now < g_mute_until) return false;  // dev (carriers 14): our CAR1 muted (the take-back test)
    m.from = WeAre();
    m.world = OurWorld();
    m.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(g_now) & 0xFFFFFFFFu);
    m.seq = ++g_seq;
    std::uint8_t buf[R::kMaxSize];
    const std::size_t n = R::Encode(m, buf, sizeof(buf));
    if (!n || !vshare::SendEvent(buf, n)) {
        if (++g_tx_fail <= 4) Log("[carriers] %s: CAR1 %s not sent (%s)", RoleName(), R::KindText(m.kind), n ? "the vehicle outbox refused it" : "a field out of range");
        return false;
    }
    ++g_tx;
    return true;
}
bool SendOne(R::Kind k, const Car& c, std::uint8_t reason = 0) {
    R::Msg m;
    m.kind = k, m.reason = reason, m.n = 1;
    m.e[0] = EntryOf(c);
    return Send(m);
}

bool FrameFresh(const Car& c) { return c.have_frame && g_now - c.frame_rx <= R::kMirrorHoldMs; }
int PartnerRank(const Car& c) { return FrameFresh(c) ? R::Rank(c.frame.hold) : 0; }

// Round 50 (r14), the guard: the owner's copy left its world (stored as cargo, out of the registry or not realized for 1 s, a jump).
// The guest gives it back at once (GONE to a guard partner, else her RELEASE now) and takes it as the host's at the next epoch; the
// host tells her mirror to end (GONE) when he had sent frames of it. Once per leave (gone_sent; cleared when it is deployed again).
void GuardGone(Car& c, bool peer) {
    const bool ours = g_role == 2 ? c.own.owner == R::kOwnerGuest : c.own.owner == R::kOwnerHost;
    if (!ours) return;
    const R::Gone why = R::GoneOf(c.seen, g_now - c.seen_ms, Realized(c), g_now - c.realized_ms, c.place, c.jumped);
    if (why == R::Gone::none) {
        if (c.seen && R::Deployed(Realized(c), c.place)) c.gone_sent = false;
        return;
    }
    if (c.gone_sent) return;
    if (g_role == 1 && !c.frames_out) return;  // the host never sent frames of it: her game mirrors nothing
    c.gone_sent = true;
    c.frames_out = false;
    R::Msg m;
    m.n = 1;
    m.e[0] = EntryOf(c);
    m.e[0].flags = static_cast<std::uint8_t>(why);
    if (c.good_ok)
        for (int a = 0; a < 3; ++a) m.e[0].pos[a] = c.good[a];
    bool sent = false;
    const bool guard_peer = peer && GuardPeer();
    if (guard_peer) {
        m.kind = R::Kind::gone;
        sent = Send(m);
        if (sent) ++g_gone_tx;
    } else if (g_role == 2 && peer) {
        m.kind = R::Kind::release;  // an older host: her RELEASE now (he answers BACK)
        sent = Send(m);
        if (sent) ++g_releases;
    }
    if (g_role == 2) {
        const std::uint32_t was = c.own.epoch;
        c.own.owner = R::kOwnerHost, ++c.own.epoch, c.releases = 0;
        Log("[carriers] guest: our copy of carrier 0x%06X left our world (%s) at (%.1f, %.1f, %.1f): %s %s; the host's again here (epoch %u -> %u)", c.id, R::GoneText(why),
            m.e[0].pos[0], m.e[0].pos[1], m.e[0].pos[2], guard_peer ? "GONE" : "RELEASE", !peer ? "not sent (no partner)" : sent ? "sent" : "NOT sent", was, c.own.epoch);
    } else {
        Log("[carriers] host: our carrier 0x%06X left our world (%s) at (%.1f, %.1f, %.1f): %s", c.id, R::GoneText(why), m.e[0].pos[0], m.e[0].pos[1], m.e[0].pos[2],
            !guard_peer ? "no GONE (the guest's CAPS3 lack the guard: her mirror ends 3 s after his last frame)" : sent ? "GONE sent (her mirror ends there)" : "GONE NOT sent");
    }
}

void OwnSteps(bool peer) {
    const bool ranked = RideOn();
    for (auto& kv : g_cars) {
        Car& c = kv.second;
        if (GuardHere()) GuardGone(c, peer);  // round 50: before the seen test (an owned copy that left the registry gives it back)
        if (!c.seen) continue;
        // round 50, the guard (carrier_ride=0 too): the host takes his carrier back while his Sam / vehicle holds his copy once her
        // frames say nobody holds it and it rests for 2 s, or her frames stopped
        if (GuardHere() && g_role == 1 && peer && c.own.owner == R::kOwnerGuest && c.hold.ours) {
            const double since_rx = c.have_frame ? g_now - c.frame_rx : g_now - c.held_ms;
            const bool fresh = since_rx <= R::kMirrorHoldMs;
            if (R::GuardTakeBack(true, true, fresh, c.frame.hold, (c.frame.flags & R::kFlagMoving) != 0, g_now - c.active_rx_ms)) {
                const std::uint32_t was = c.own.epoch;
                c.own.owner = R::kOwnerHost, ++c.own.epoch;
                c.have_frame = false;  // her mirror ends here
                ++g_guard_takebacks, ++g_backs;
                c.answer_ms = g_now, c.back_due = false, c.host_conflict_logged = false;
                const bool ok = SendOne(R::Kind::back, c);
                Log("[carriers] host: takes carrier 0x%06X back from the guest (guard: his Sam: %s; %s; epoch %u -> %u): BACK %s", c.id, R::HoldText(c.hold.hold),
                    fresh ? "her frames say nobody holds it, at rest for 2 s" : "her frames stopped", was, c.own.epoch, ok ? "sent" : "NOT sent");
                continue;
            }
        }
        if (g_role == 2) {
            // carrier ride: no claim while the host's fresh frames carry a hold that ranks at least hers (she rides his pulled carrier)
            const bool may = !ranked || R::GuestMayClaim(R::Rank(c.hold.hold), PartnerRank(c), FrameFresh(c));
            if (c.hold.ours && c.own.owner != R::kOwnerGuest && !may && !c.noclaim_logged) {
                c.noclaim_logged = true;
                Log("[carriers] guest: carrier 0x%06X %s here while the host's frames say %s: not claimed (the puller owns it)", c.id, R::HoldText(c.hold.hold),
                    R::HoldText(c.frame.hold));
            }
            if (c.hold.ours && may && c.own.owner != R::kOwnerGuest && peer && g_now - c.claim_ms >= R::kClaimGapMs && g_now >= c.deny_until) {
                c.claim_ms = g_now;
                ++g_claims;
                const bool ok = SendOne(R::Kind::claim, c);
                Log("[carriers] guest: CLAIM carrier 0x%06X (%s; home (%.1f, %.1f, %.1f), epoch %u) %s", c.id, R::HoldText(c.hold.hold), c.home[0], c.home[1], c.home[2],
                    c.own.epoch, ok ? "sent" : "NOT sent");
            }
            if (c.own.owner == R::kOwnerGuest && !c.hold.ours && !c.moving && g_now - c.held_ms >= R::kReleaseAfterMs && g_now - c.release_ms >= 1000 && peer) {
                c.release_ms = g_now;
                if (R::GuestReleaseGiveUp(c.own, c.releases)) {
                    ++g_release_giveups;
                    c.releases = 0;
                    Log("[carriers] guest: RELEASE of carrier 0x%06X unanswered %d times (an older host, or none of his carriers matches): the host's again here "
                        "(epoch %u)",
                        c.id, R::kMaxReleases, c.own.epoch);
                } else {
                    ++g_releases, ++c.releases;
                    const bool ok = SendOne(R::Kind::release, c);
                    Log("[carriers] guest: RELEASE carrier 0x%06X (her hold ended, at rest at (%.1f, %.1f, %.1f), epoch %u; try %d) %s", c.id, c.pos[0], c.pos[1], c.pos[2],
                        c.own.epoch, c.releases, ok ? "sent" : "NOT sent");
                }
            }
        } else {
            if (c.own.owner == R::kOwnerGuest && c.hold.ours && ranked && peer) {
                // carrier ride: his hold outranks hers (his pull while she rides; his ride after she let go): his again, BACK
                const int his = R::Rank(c.hold.hold), her = PartnerRank(c);
                const std::uint32_t was = c.own.epoch;
                if (R::HostTakeOver(c.own, his, her)) {
                    ++g_takeovers, ++g_backs;
                    c.answer_ms = g_now, c.back_due = false, c.host_conflict_logged = false;
                    const bool ok = SendOne(R::Kind::back, c);
                    Log("[carriers] host: takes carrier 0x%06X back from the guest (his Sam: %s outranks her %s; epoch %u -> %u): BACK %s", c.id, R::HoldText(c.hold.hold),
                        FrameFresh(c) ? R::HoldText(c.frame.hold) : "no fresh frame", was, c.own.epoch, ok ? "sent" : "NOT sent");
                } else if (!c.host_conflict_logged) {
                    c.host_conflict_logged = true;
                    Log("[carriers] host: his Sam: %s his copy of carrier 0x%06X while the guest's frames say %s (epoch %u): the puller owns it, her frames move it",
                        R::HoldText(c.hold.hold), c.id, FrameFresh(c) ? R::HoldText(c.frame.hold) : "nothing", c.own.epoch);
                }
            } else if (c.own.owner == R::kOwnerGuest && c.hold.ours && !c.host_conflict_logged) {
                c.host_conflict_logged = true;
                Log("[carriers] host: his Sam holds his copy of carrier 0x%06X while the guest owns it (epoch %u): her frames keep posing it", c.id, c.own.epoch);
            }
            if (!peer && c.own.owner == R::kOwnerGuest) {
                R::HostOnRelease(c.own);
                c.back_due = true;
                Log("[carriers] host: carrier 0x%06X back to the host (the link / her CAR1 is gone; epoch %u): BACK once she is back", c.id, c.own.epoch);
            }
            if (peer && c.back_due) {
                c.back_due = false;
                if (c.own.owner == R::kOwnerHost) {
                    ++g_backs;
                    c.answer_ms = g_now;
                    const bool ok = SendOne(R::Kind::back, c);
                    Log("[carriers] host: carrier 0x%06X: BACK to the guest after the take-back she did not hear (epoch %u) %s", c.id, c.own.epoch, ok ? "sent" : "NOT sent");
                }
            }
        }
    }
}

// The owner's frames: the carriers we own that this world holds or that move (15 a second), then 3 at rest (once a second).
void SendFrames() {
    R::Msg m;
    m.kind = R::Kind::frame;
    // carrier ride: 30 a second while the partner rides one of ours (smaller pose steps under the rider)
    g_fast = false;
    if (RideOn())
        for (const auto& kv : g_cars)
            if (kv.second.seen && WeOwn(kv.second) && kv.second.pseat_on && g_now - kv.second.pseat_rx <= R::kSeatFreshMs) g_fast = true;
    const bool move_due = g_now - g_last_frame >= (g_fast ? R::kRideGapMs : R::kMoveGapMs);
    bool any_moving = false;
    for (auto& kv : g_cars) {
        Car& c = kv.second;
        if (!c.seen || !WeOwn(c) || c.mirrored || m.n >= R::kMaxEntries) continue;
        // round 50, the guard: frames only of a copy realized and deployed here (never a storage spot, never a jump)
        if (GuardHere() && (!R::Deployed(Realized(c), c.place) || c.jumped || c.gone_sent)) continue;
        const bool active = c.moving || c.hold.ours;
        if (active && move_due) {
            m.e[m.n++] = EntryOf(c);
            c.last_send = g_now, c.frames_out = true;
            any_moving = true;
        } else if (!active && R::SendDue(false, g_now - c.last_send, c.rest_sent)) {
            m.e[m.n++] = EntryOf(c);
            c.last_send = g_now, c.frames_out = true;
            ++c.rest_sent;
        } else if (!active && c.fresh && g_role == 1 && SparesHere() && c.entity && c.state == 2 && g_now - c.last_send >= R::kFreshRestGapMs) {
            // carrier ride: a carrier new this session (realized: near a Sam) keeps a rest frame every 2 s, so a guest with no copy
            // draws it with a spare of hers (and one who joins later sees it)
            m.e[m.n++] = EntryOf(c);
            c.last_send = g_now, c.frames_out = true;
        }
    }
    if (!m.n) return;
    if (any_moving) g_last_frame = g_now;
    Send(m);
}

Car* Find(std::uint32_t id) {
    const auto it = g_cars.find(id);
    return it == g_cars.end() ? nullptr : &it->second;
}
// The copy here of the partner's carrier `id`: our spare drawing it (the guest), else ours with that id unless that one draws
// another of the host's carriers.
Car* ForPartner(std::uint32_t id) {
    const auto a = g_alias.find(id);
    if (a != g_alias.end()) {
        Car* c = Find(a->second);
        if (c && c->alias == id) return c;
        g_alias.erase(a);
    }
    Car* c = Find(id);
    if (c && c->alias && c->alias != id) return nullptr;
    return c;
}
R::MatchHow MatchOf(const Car& c, const R::Entry& e) {
    if (c.alias) return c.alias == e.id ? R::MatchHow::adopt : R::MatchHow::none;
    double ph[3] = {e.home[0], e.home[1], e.home[2]};
    double home[3] = {c.home[0], c.home[1], c.home[2]};
    if (!c.home_ok) home[0] = home[1] = home[2] = 0;
    return R::Match(c.id, home, c.pos, e.id, ph);
}

// Carrier ride, the guest: the host's carrier `e` has no copy here (new this session): draw it with a spare carrier of her sandbox
// world (R::PickSpare). Null: no spare (logged once per carrier).
Car* Adopt(const R::Entry& e) {
    std::uintptr_t sam = 0;
    WorldTransform wt{};
    const bool hs = SamEntity(&sam, &wt);
    const double sp[3] = {wt.pos.x, wt.pos.y, wt.pos.z};
    std::vector<R::Spare> spares;
    std::vector<Car*> cars;
    for (auto& kv : g_cars) {
        Car& k = kv.second;
        R::Spare s;
        s.id = k.id;
        s.usable = k.seen && k.actor && !k.mirrored && !k.alias && !k.have_frame && !k.riding && k.hold.hold == R::Hold::none && k.own.owner == R::kOwnerHost &&
                   k.id != g_deploy_id && k.id != g_tow_id && R::PosOk(k.pos);
        s.realized = k.entity && k.state == 2;
        s.dist = hs ? R::Dist(k.pos, sp) : -1;
        spares.push_back(s);
        cars.push_back(&k);
    }
    const int i = R::PickSpare(spares.data(), spares.size(), g_dev_adopt ? e.id : 0);
    if (i < 0) {
        if (g_no_spare_logged != e.id) {
            g_no_spare_logged = e.id;
            Log("[carriers] guest: the host's carrier 0x%06X (new this session) has no copy here and no spare carrier of hers is free (%zu known): not drawn", e.id,
                g_cars.size());
        }
        return nullptr;
    }
    Car& k = *cars[static_cast<std::size_t>(i)];
    k.alias = e.id;
    std::memcpy(k.alias_home, e.home, sizeof(k.alias_home));
    k.own = R::Own{R::kOwnerHost, e.epoch};
    g_alias[e.id] = k.id;
    ++g_adopts;
    // round 50 (carrier_spares=1): a spare stored as cargo in her sandbox is drawn only once it is in the world: the game's own place
    // mode setter puts it there at the host's carrier's place (her throwaway world only; the mirror then poses it)
    if (g_spares_cfg && R::Stored(k.place)) {
        WorldTransform xf{};
        xf.pos.x = e.pos[0], xf.pos.y = e.pos[1], xf.pos.z = e.pos[2];
        std::memcpy(&xf.rot, e.rot, sizeof(e.rot));
        const char* why = nullptr;
        const bool ok = CallPlace(k.actor, 1, &xf, &why);
        Log("[carriers] guest: our spare carrier 0x%06X was stored as cargo in her sandbox: put into the world at the host's carrier's place %s%s", k.id, ok ? "ok" : "NOT done: ",
            ok ? "" : why);
    }
    Log("[carriers] guest: the host's carrier 0x%06X (new this session, at (%.1f, %.1f, %.1f)) has no copy here: drawn with our spare carrier 0x%06X (%s, %.0f m from "
        "our Sam; her sandbox only)%s",
        e.id, e.pos[0], e.pos[1], e.pos[2], k.id, spares[static_cast<std::size_t>(i)].realized ? "realized" : "not realized", spares[static_cast<std::size_t>(i)].dist,
        g_dev_adopt ? " (dev: forced)" : "");
    return &k;
}

void OnFrameEntry(const R::Msg& m, const R::Entry& e) {
    Car* c = ForPartner(e.id);
    R::MatchHow how = c ? MatchOf(*c, e) : R::MatchHow::none;
    // hidden runs (carriers 8 1): the host's fresh carriers are drawn with a spare even when her world has the same one
    if (c && !c->alias && g_dev_adopt && g_role == 2 && (e.flags & R::kFlagFresh)) c = nullptr, how = R::MatchHow::none;
    if (how == R::MatchHow::none && g_role == 2 && m.from == R::kOwnerHost && SparesHere() && (e.flags & R::kFlagFresh) && (!Find(e.id) || g_dev_adopt)) {
        c = Adopt(e);
        if (c) how = R::MatchHow::adopt;
    }
    if (how == R::MatchHow::none) {
        if (!g_unknown_logged[e.id]) {
            g_unknown_logged[e.id] = true;
            Log("[carriers] %s: the %s's carrier 0x%06X (%s, home (%.1f, %.1f, %.1f)) has no matching copy here (%s): not drawn", RoleName(), OwnerName(m.from), e.id,
                R::HoldText(e.hold), e.home[0], e.home[1], e.home[2], c ? "same id, another home" : "no such id");
        }
        ++g_frames_dropped;
        return;
    }
    // the partner must own it in our view (the guest takes the host's newer epoch as his)
    if (g_role == 1) {
        const R::Answer a = R::HostOnGuestFrame(c->own, e.epoch);
        if (a != R::Answer::take) {
            ++g_frames_dropped;
            // his already (a take-back she did not hear, or his world reload): BACK with his epoch, at most once a second
            if (a == R::Answer::back_again && g_now - c->answer_ms >= R::kAnswerGapMs) {
                c->answer_ms = g_now;
                ++g_backs, ++g_backs_again;
                const bool ok = SendOne(R::Kind::back, *c);
                Log("[carriers] host: the guest's frame of carrier 0x%06X (her epoch %u) while it is his (epoch %u): BACK again %s", e.id, e.epoch, c->own.epoch,
                    ok ? "sent" : "NOT sent");
            }
            return;
        }
    } else {
        const R::Own was = c->own;
        if (!R::GuestOnHost(c->own, R::Kind::frame, e.epoch)) {
            ++g_frames_dropped;
            return;
        }
        if (was.owner == R::kOwnerGuest) {
            c->releases = 0;
            Log("[carriers] guest: the host's frame of carrier 0x%06X (epoch %u; hers was %u): the host's again", e.id, e.epoch, was.epoch);
        }
    }
    // round 50, the guard: a copy stored as cargo here is never posed (posing it would take it out of storage: the "stolen" report);
    // a frame that jumps from the last good one ends the mirror at the last good place (awake); the host's first frame of a mirror
    // must be near his copy (her frames never teleport his carrier to hers). Our spare drawing the host's carrier (her sandbox) is
    // not checked.
    if (GuardHere() && !c->alias) {
        if (R::Stored(c->place)) {
            c->stored_rx = g_now;
            std::memcpy(c->stored_pos, e.pos, sizeof(c->stored_pos));
            ++g_stored_drops;
            c->have_frame = false;  // ends a running mirror
            if (!c->stored_logged) {
                c->stored_logged = true;
                Log("[carriers] %s: the %s's carrier 0x%06X (%s, at (%.1f, %.1f, %.1f)): our copy is stored as cargo here: not posed (it stays in storage)", RoleName(),
                    OwnerName(m.from), e.id, R::HoldText(e.hold), e.pos[0], e.pos[1], e.pos[2]);
            }
            return;
        }
        c->stored_logged = false;
        const bool fresh = FrameFresh(*c);
        if (fresh && R::Jump(c->frame.pos, 0, e.pos, R::SenderGapMs(c->frame_sender_ms, m.sender_ms))) {
            ++g_jumps_refused;
            c->have_frame = false;
            Log("[carriers] %s: the %s's frame of carrier 0x%06X jumps %.1f m in %.0f ms (to (%.1f, %.1f, %.1f)): refused; the mirror ends at the last good place (%.1f, "
                "%.1f, %.1f), awake",
                RoleName(), OwnerName(m.from), e.id, R::Dist(c->frame.pos, e.pos), R::SenderGapMs(c->frame_sender_ms, m.sender_ms), e.pos[0], e.pos[1], e.pos[2],
                c->frame.pos[0], c->frame.pos[1], c->frame.pos[2]);
            return;
        }
        if (R::ApartDrop(fresh, g_role == 1, R::PosOk(c->pos) && R::PosOk(e.pos), R::Dist(c->pos, e.pos), R::ResumesOwnership(c->own, c->posed_epoch))) {
            ++g_apart_drops;
            if (!c->apart_logged) {
                c->apart_logged = true;
                Log("[carriers] host: the guest's frame of carrier 0x%06X at (%.1f, %.1f, %.1f) is %.1f m from his copy: not posed (her copy is not where his is)", e.id, e.pos[0],
                    e.pos[1], e.pos[2], R::Dist(c->pos, e.pos));
            }
            return;
        }
        c->apart_logged = false;
    }
    if (g_role == 1 && c->own.owner == R::kOwnerGuest) c->posed_epoch = c->own.epoch;
    c->frame_sender_ms = m.sender_ms;
    if (e.hold != R::Hold::none || (e.flags & R::kFlagMoving)) c->active_rx_ms = g_now;
    ++g_frames_rx;
    if (c->mirrored && R::PosOk(e.pos)) {
        Car now;
        if (ReadCar(c->actor, now) && now.id == c->id) g_err.Add(R::Dist(now.pos, e.pos));
    }
    if (c->how != how) {
        c->how = how;
        Log("[carriers] %s: the %s's carrier 0x%06X matches ours (%s; home %.2f m apart)", RoleName(), OwnerName(m.from), e.id, R::MatchText(how),
            c->home_ok ? std::sqrt((c->home[0] - e.home[0]) * (c->home[0] - e.home[0]) + (c->home[1] - e.home[1]) * (c->home[1] - e.home[1]) +
                                   (c->home[2] - e.home[2]) * (c->home[2] - e.home[2]))
                       : -1.0);
    }
    if (e.hold == R::Hold::vehicle && (!c->have_frame || c->frame.tow_host_id != e.tow_host_id))
        Log("[carriers] %s: the %s's carrier 0x%06X is hitched to the shared vehicle 0x%06X", RoleName(), OwnerName(m.from), e.id, e.tow_host_id);
    c->frame = e;
    c->have_frame = true;
    c->frame_rx = g_now;
}

// ---------------------------------------------------------------- carrier ride: SEAT
// The puller's side: the partner's Sam rides our copy of its carrier `e` (on) or got off (off).
void OnSeat(const R::Entry& e, bool same_world) {
    if (!RideHere()) return;
    ++g_seats_rx;
    Car* c = ForPartner(e.id);
    if (!same_world || !c || MatchOf(*c, e) == R::MatchHow::none) {
        if (!g_unknown_logged[e.id]) {
            g_unknown_logged[e.id] = true;
            Log("[carriers] %s: the %s's SEAT on carrier 0x%06X: %s: the partner body is not placed on it", RoleName(), PartnerName(), e.id,
                !same_world ? "not in our world" : "no matching copy here");
        }
        return;
    }
    const bool on = (e.flags & R::kSeatOn) != 0;
    double lp[3] = {e.pos[0], e.pos[1], e.pos[2]};
    float lr[9];
    std::memcpy(lr, e.rot, sizeof(lr));
    if (on && !R::SeatSane(lp, lr)) {
        if (++g_rx_bad <= 8) Log("[carriers] %s: the %s's SEAT on carrier 0x%06X is not a sane seat (%.2f, %.2f, %.2f): dropped", RoleName(), PartnerName(), c->id, lp[0], lp[1], lp[2]);
        return;
    }
    if (on != c->pseat_on)
        Log("[carriers] %s: the %s %s our carrier 0x%06X (SEAT%s%.2f, %.2f, %.2f)%s", RoleName(), PartnerName(), on ? "rides" : "got off", c->id, on ? ": its Sam at (" : " off; was (",
            on ? lp[0] : c->pseat_lpos[0], on ? lp[1] : c->pseat_lpos[1], on ? lp[2] : c->pseat_lpos[2],
            on ? ") in its frame: the partner body sits on our carrier" : "): the partner body follows its own pose again");
    c->pseat_on = on;
    c->pseat_rx = g_now;
    if (on) {
        std::memcpy(c->pseat_lpos, lp, sizeof(lp));
        std::memcpy(c->pseat_lrot, lr, sizeof(lr));
    } else {
        c->pseat_logged = false, c->seat_stored_logged = false;
    }
}
// The rider's side: SEAT at the mount, then at most 5 a second while the seat changes, a keepalive once a second; SEAT off at the
// get-off.
void SeatSteps() {
    if (!RideOn()) return;
    for (auto& kv : g_cars) {
        Car& c = kv.second;
        if (!c.seen) continue;
        if (c.riding && c.cur_ok) {
            const bool first = !c.seat_on_sent;
            const bool changed = !first && R::SeatChanged(c.sent_lpos, c.sent_lrot, c.cur_lpos, c.cur_lrot);
            if (!R::SeatDue(first, changed, g_now - c.seat_ms)) continue;
            R::Msg m;
            m.kind = R::Kind::seat, m.n = 1;
            m.e[0] = EntryOf(c);
            m.e[0].hold = R::Hold::ride, m.e[0].flags = R::kSeatOn;
            for (int a = 0; a < 3; ++a) m.e[0].pos[a] = c.cur_lpos[a], m.e[0].vel[a] = 0;
            std::memcpy(m.e[0].rot, c.cur_lrot, sizeof(m.e[0].rot));
            if (!Send(m)) continue;
            ++g_seats_tx, ++c.seats_tx;
            c.seat_ms = g_now, c.seat_on_sent = true;
            std::memcpy(c.sent_lpos, c.cur_lpos, sizeof(c.sent_lpos));
            std::memcpy(c.sent_lrot, c.cur_lrot, sizeof(c.sent_lrot));
            if (first)
                Log("[carriers] %s: SEAT on carrier 0x%06X sent to the %s: our Sam at (%.2f, %.2f, %.2f) in its frame (%s)", RoleName(), c.id, PartnerName(), c.cur_lpos[0],
                    c.cur_lpos[1], c.cur_lpos[2], CopyText(c));
        } else if (!c.riding && c.seat_on_sent) {
            R::Msg m;
            m.kind = R::Kind::seat, m.n = 1;
            m.e[0] = EntryOf(c);
            m.e[0].hold = R::Hold::ride, m.e[0].flags = 0;
            for (int a = 0; a < 3; ++a) m.e[0].pos[a] = c.sent_lpos[a], m.e[0].vel[a] = 0;
            std::memcpy(m.e[0].rot, c.sent_lrot, sizeof(m.e[0].rot));
            const bool ok = Send(m);
            c.seat_on_sent = false;
            Log("[carriers] %s: SEAT off on carrier 0x%06X sent to the %s (%u SEAT(s) this ride) %s", RoleName(), c.id, PartnerName(), c.seats_tx, ok ? "" : "NOT sent");
            c.seats_tx = 0;
        }
    }
}
// The rider's side, after getting off: the get-on made her Sam the copy's puller too; while the partner owns it with a pull / tow,
// the game's own detach (the player code's call: kAttach(cart, 0)) so she neither claims it back nor drags it against his frames.
void DetachSteps() {
    if (!RideOn()) return;
    for (auto& kv : g_cars) {
        Car& c = kv.second;
        if (!c.detach_pending) continue;
        const double since = g_now - c.off_ms;
        const bool still = g_sam_id != R::kNoId && c.puller == g_sam_id;
        if (!still || since > R::kDetachWindowMs) {
            c.detach_pending = false;
            Log("[carriers] %s: after the ride on carrier 0x%06X: our Sam %s its puller (%s)", RoleName(), c.id, still ? "is still" : "is not",
                still ? "the native state stays: our own pull" : "nothing to detach");
            continue;
        }
        if (WeOwn(c)) {
            c.detach_pending = false;
            Log("[carriers] %s: after the ride on carrier 0x%06X: ours (a ride the partner did not pull): our Sam stays its puller (the base game's state)", RoleName(), c.id);
            continue;
        }
        if (!R::DetachAfterRide(still, !WeOwn(c), PartnerRank(c), since)) continue;  // the partner's frames do not say pull / tow (yet)
        c.detach_pending = false;
        const bool can = (g_groups & kAttachG) && c.entity && c.state == 2;
        const bool ok = can && CallAttach(c.entity, 0);
        std::uint32_t p = R::kNoId;
        if (c.entity) mem::Rd(c.entity + kEPuller, p);
        ++g_detaches;
        Log("[carriers] %s: got off carrier 0x%06X that the %s's Sam pulls (%s): our Sam was still its puller: the game's detach %s (its puller now 0x%06X)", RoleName(), c.id,
            PartnerName(), R::HoldText(c.frame.hold), !can ? "not possible (byte check / not realized)" : ok ? "done" : "FAULTED", p);
    }
}

void OnMsg(std::uint8_t, const std::uint8_t* msg, std::size_t size, std::uint32_t, double now_ms) {
    if (!g_on) return;
    g_now = now_ms;
    R::Msg m;
    if (!R::Decode(msg, size, m)) {
        if (++g_rx_bad <= 4) Log("[carriers] %s: a CAR1 of %zu bytes did not decode: dropped", RoleName(), size);
        return;
    }
    ++g_rx;
    if (m.from == WeAre()) return;
    if (!coop::WorldReady(nullptr)) return;
    const bool same_world = vshare::PeerInOurWorld();
    if (m.kind == R::Kind::frame) {
        if (!same_world) {
            if (++g_rx_world <= 4) Log("[carriers] %s: CAR1 frames while the partner is not in our world: dropped", RoleName());
            return;
        }
        for (unsigned i = 0; i < m.n; ++i) OnFrameEntry(m, m.e[i]);
        return;
    }
    const R::Entry& e = m.e[0];
    if (m.kind == R::Kind::seat) {
        OnSeat(e, same_world);
        return;
    }
    Car* c = g_role == 1 ? Find(e.id) : ForPartner(e.id);
    if (g_role == 1) {
        if (m.kind == R::Kind::claim) {
            const bool known = c && MatchOf(*c, e) != R::MatchHow::none;
            Car dummy;
            Car& t = c ? *c : dummy;
            // carrier ride: ranked (her pull beats his ride, his pull beats her ride; a tie is his)
            R::OwnStep st = RideOn() ? R::HostOnClaimRanked(t.own, known, same_world, known && t.hold.ours ? R::Rank(t.hold.hold) : 0, R::Rank(e.hold))
                                     : R::HostOnClaim(t.own, known, same_world, known && t.hold.ours);
            // round 50, the guard: never a claim of a carrier stored as cargo on his side, nor of one whose copy is not where hers is
            if (GuardHere() && known && same_world) {
                const bool apart = R::PosOk(e.pos) && R::PosOk(t.pos) && R::Dist(e.pos, t.pos) > R::kApartM;
                const R::OwnStep g = R::HostOnClaimGuarded(t.own, known, same_world, false, R::Stored(t.place), apart);
                if (!g.grant && (g.deny == R::kDenyStored || g.deny == R::kDenyApart)) st = g, ++g_stored_denies;
            }
            if (st.grant) {
                t.own = st.next;
                ++g_grants;
                t.held_ms = g_now;
                const bool ok = SendOne(R::Kind::grant, t);
                Log("[carriers] host: the guest claims carrier 0x%06X (%s; %s): granted (epoch %u)%s", e.id, R::HoldText(e.hold), R::MatchText(MatchOf(t, e)), t.own.epoch,
                    ok ? "" : " (the GRANT was NOT sent)");
            } else {
                ++g_denies;
                R::Msg d;
                d.kind = R::Kind::deny, d.reason = static_cast<std::uint8_t>(st.deny), d.n = 1;
                d.e[0] = e;
                d.e[0].epoch = t.own.epoch;
                Send(d);
                Log("[carriers] host: the guest claims carrier 0x%06X (%s): DENIED (%s)", e.id, R::HoldText(e.hold), R::GuardDenyText(st.deny));
            }
        } else if (m.kind == R::Kind::gone && c) {
            // round 50, the guard: her copy left her world (put away, gone, a jump): his again at once (BACK); his mirror ends at the
            // last good place (awake), never at the storage spot
            ++g_gone_rx;
            const R::Gone why = static_cast<R::Gone>(e.flags <= 4 ? e.flags : 0);
            const bool was_mirrored = c->mirrored;
            c->have_frame = false;
            const std::uint32_t was = c->own.epoch;
            const bool hers = c->own.owner == R::kOwnerGuest;
            if (hers) R::HostOnRelease(c->own);
            c->answer_ms = g_now, c->back_due = false;
            ++g_backs;
            const bool ok = SendOne(R::Kind::back, *c);
            Log("[carriers] host: the guest's copy of carrier 0x%06X left her world (%s; her last good place (%.1f, %.1f, %.1f)): %s (epoch %u -> %u), BACK %s; %s", e.id,
                R::GoneText(why), e.pos[0], e.pos[1], e.pos[2], hers ? "the host's again" : "his already", was, c->own.epoch, ok ? "sent" : "NOT sent",
                was_mirrored ? "his mirror ends where her last good frame put it" : "no mirror of it here");
        } else if (m.kind == R::Kind::release && c) {
            // hers (any epoch: she let go of it): his again at a new epoch; his already (a take-back she did not hear, or his world
            // reload): BACK with his epoch again, at most once a second
            const std::uint32_t was = c->own.epoch;
            const R::Answer a = R::HostOnReleaseMsg(c->own);
            if (a == R::Answer::back_new || g_now - c->answer_ms >= R::kAnswerGapMs) {
                c->answer_ms = g_now;
                c->back_due = false;
                ++g_backs;
                if (a == R::Answer::back_again) ++g_backs_again;
                const bool ok = SendOne(R::Kind::back, *c);
                if (a == R::Answer::back_new)
                    Log("[carriers] host: the guest released carrier 0x%06X at (%.1f, %.1f, %.1f): the host's again (epoch %u)%s%s", e.id, e.pos[0], e.pos[1], e.pos[2],
                        c->own.epoch, e.epoch == was ? "" : " (her epoch differed)", ok ? "" : " (the BACK was NOT sent)");
                else
                    Log("[carriers] host: the guest releases carrier 0x%06X (her epoch %u) while it is his (epoch %u): BACK again %s", e.id, e.epoch, c->own.epoch,
                        ok ? "sent" : "NOT sent");
            }
        }
        return;
    }
    // the guest
    if (!c) return;
    // the host's word wins (round 45): a GRANT / BACK at any epoch (a lower one is his world reload)
    const R::Own was = c->own;
    if (m.kind == R::Kind::grant) {
        R::GuestOnHost(c->own, R::Kind::grant, e.epoch);
        c->releases = 0;
        if (was.owner != R::kOwnerGuest || was.epoch != e.epoch) {
            c->rest_sent = 0;
            Log("[carriers] guest: carrier 0x%06X granted: hers (epoch %u); her frames go to the host", e.id, e.epoch);
        }
    } else if (m.kind == R::Kind::deny) {
        c->deny_until = g_now + 3000;
        Log("[carriers] guest: the host DENIED carrier 0x%06X (%s): not claimed again for 3 s", e.id, R::GuardDenyText(static_cast<R::Deny>(m.reason)));
    } else if (m.kind == R::Kind::gone) {
        // round 50, the guard: the host's copy left his world (put away, a jump): her mirror ends at the last good place (awake)
        ++g_gone_rx;
        const bool was_mirrored = c->mirrored;
        c->have_frame = false;
        Log("[carriers] guest: the host's copy of carrier 0x%06X left his world (%s; his last good place (%.1f, %.1f, %.1f)): %s", e.id,
            R::GoneText(static_cast<R::Gone>(e.flags <= 4 ? e.flags : 0)), e.pos[0], e.pos[1], e.pos[2],
            was_mirrored ? "her mirror ends where his last good frame put it" : "no mirror of it here");
    } else if (m.kind == R::Kind::back) {
        R::GuestOnHost(c->own, R::Kind::back, e.epoch);
        c->releases = 0;
        if (was.owner != R::kOwnerHost || was.epoch != e.epoch)
            Log("[carriers] guest: carrier 0x%06X is the host's again (epoch %u%s)", e.id, e.epoch, was.owner == R::kOwnerGuest && e.epoch <= was.epoch ? "; her view was stale" : "");
    }
}

// ---------------------------------------------------------------- the mirrors (every tick)
void SetAsleep(Car& c, bool on) {
    if (on) {
        if ((c.a88 & kBitAsleep) || (c.ours & kBitAsleep)) return;  // asleep already (the game's, or ours)
        if (!CallBool(c.actor, kVtSleep, 1)) {
            if (++g_sleep_fail <= 4) Log("[carriers] %s: SetSleeping on carrier 0x%06X FAULTED", RoleName(), c.id);
            return;
        }
        c.ours |= kBitAsleep;
    } else if (c.ours & kBitAsleep) {
        Car now;
        if (ReadCar(c.actor, now) && now.id == c.id && (now.a88 & kBitAsleep)) CallBool(c.actor, kVtSleep, 0);
        c.ours &= ~kBitAsleep;
    }
}
void PoseMirrors() {
    if (!(g_groups & kPose)) return;
    // carrier ride: a mirror within kAwakeM of our Sam (or one he rides) is left awake while g_awake_near is on (does the game's
    // ride prompt target an asleep copy?)
    double sp[3] = {};
    bool have_sam = false;
    if (g_awake_near) {
        std::uintptr_t sam = 0;
        WorldTransform wt{};
        if (SamEntity(&sam, &wt)) have_sam = true, sp[0] = wt.pos.x, sp[1] = wt.pos.y, sp[2] = wt.pos.z;
    }
    for (auto& kv : g_cars) {
        Car& c = kv.second;
        // round 50, the guard: never pose nor put to sleep a copy stored as cargo here (our spare drawing the host's carrier excepted)
        const bool want = c.seen && c.have_frame && !WeOwn(c) && g_now - c.frame_rx <= R::kMirrorHoldMs && c.actor && !(GuardHere() && !c.alias && R::Stored(c.place));
        if (!want) {
            if (c.mirrored) {
                c.mirrored = false;
                SetAsleep(c, false);
                double d = c.home_ok ? R::Dist(c.pos, c.home) : -1;
                c.mirror_moved = R::Dist(c.pos, c.mirror_from);
                Log("[carriers] %s: mirror of carrier 0x%06X ended (%s): at (%.1f, %.1f, %.1f), moved %.1f m while mirrored, %.1f m from its home, %u pose(s); "
                    "place error p50 %.2f p95 %.2f max %.2f m (%llu)",
                    RoleName(), c.id, c.have_frame ? (WeOwn(c) ? "ours now" : "no frame for 3 s") : R::Stored(c.place) ? "stored here" : "GONE, a take-back or a refused frame", c.pos[0], c.pos[1], c.pos[2], c.mirror_moved, d, c.poses, R::Percentile(g_err.v, 0.5), R::Percentile(g_err.v, 0.95),
                    static_cast<double>(g_err.max), static_cast<unsigned long long>(g_err.n));
            }
            continue;
        }
        if (!c.mirrored) {
            c.mirrored = true;
            c.poses = 0;
            std::memcpy(c.mirror_from, c.frame.pos, sizeof(c.mirror_from));
            ++g_mirrors;
            Log("[carriers] %s: mirror of carrier 0x%06X started (the %s's frames: %s; %s): posed every tick, held asleep", RoleName(), c.id, OwnerName(c.own.owner),
                R::HoldText(c.frame.hold), R::MatchText(c.how));
        }
        const bool awake = g_awake_near && (c.riding || (have_sam && R::Dist(c.pos, sp) <= kAwakeM));
        SetAsleep(c, !awake);
        double p[3];
        R::Extrapolate(c.frame, g_now - c.frame_rx, p);
        WorldTransform xf{};
        xf.pos.x = p[0], xf.pos.y = p[1], xf.pos.z = p[2];
        std::memcpy(&xf.rot, c.frame.rot, sizeof(c.frame.rot));
        if (!CallXf(c.actor, xf)) {
            c.have_frame = false;
            if (++g_pose_fail <= 4) Log("[carriers] %s: the teleport of carrier 0x%06X FAULTED: left where it is", RoleName(), c.id);
            continue;
        }
        ++g_poses, ++c.poses;
    }
}

// The dev tow (hidden runs): the carrier kept 2.5 m behind our Sam once it is over 4 m from him; the ticks the game's own pull kept
// it within reach are counted apart (its move on those ticks is the game's pull).
void TowTick() {
    if (!g_tow_id) return;
    Car* c = Find(g_tow_id);
    std::uintptr_t sam = 0;
    WorldTransform wt{};
    if (!c || !c->actor || !SamEntity(&sam, &wt)) return;
    Car now;
    if (!ReadCar(c->actor, now) || now.id != c->id) return;
    const double sp[3] = {wt.pos.x, wt.pos.y, wt.pos.z};
    ++g_tow_ticks;
    const double d = R::Dist(now.pos, sp);
    if (g_tow_last_ok) {
        const double step = R::Dist(now.pos, g_tow_last);
        if (step < 2.0) g_tow_game_m += step;  // its own move since our last look (no teleport of ours in between)
    }
    if (d > R::kTowSlackM && (g_groups & kPose)) {
        double t[3];
        R::TowPlace(sp, wt.rot.m[1][0], wt.rot.m[1][1], t);
        WorldTransform x = wt;
        x.pos.x = t[0], x.pos.y = t[1], x.pos.z = t[2];
        if (CallXf(c->actor, x)) ++g_tow_assists;
        for (int a = 0; a < 3; ++a) g_tow_last[a] = t[a];
    } else {
        std::memcpy(g_tow_last, now.pos, sizeof(g_tow_last));
    }
    g_tow_last_ok = true;
    g_tow_max = (std::max)(g_tow_max, R::Dist(g_tow_last, g_tow_start));
}

void StatusLine(char* msg, std::size_t cap) {
    unsigned n = 0, held = 0, mirrored = 0, theirs = 0;
    for (const auto& kv : g_cars) {
        if (!kv.second.seen) continue;
        ++n;
        held += kv.second.hold.ours ? 1u : 0u, mirrored += kv.second.mirrored ? 1u : 0u, theirs += WeOwn(kv.second) ? 0u : 1u;
    }
    char line[900];
    if (RideHere())
        Log("[carriers] %s: ride: %s; rides %u, SEAT sent %u received %u, take-overs %u, detaches %u, spares drawn %u; the partner body on its seat p50 %.2f p95 %.2f "
            "max %.2f m (%llu); our seat's drift p50 %.2f p95 %.2f max %.2f m (%llu)",
            RoleName(), RideOn() ? "on" : "the partner's CAPS3 lack it", g_rides, g_seats_tx, g_seats_rx, g_takeovers, g_detaches, g_adopts, R::Percentile(g_seat_err.v, 0.5),
            R::Percentile(g_seat_err.v, 0.95), static_cast<double>(g_seat_err.max), static_cast<unsigned long long>(g_seat_err.n), R::Percentile(g_ride_drift.v, 0.5),
            R::Percentile(g_ride_drift.v, 0.95), static_cast<double>(g_ride_drift.max), static_cast<unsigned long long>(g_ride_drift.n));
    std::snprintf(line, sizeof(line),
                  "[carriers] %s: status: %s; the partner takes CAR1 %d; carriers %u (held here %u, owned by the partner %u, mirrored %u); CAR1 sent %u (failed %u), received %u "
                  "(bad %u, other world %u; frames %u, dropped %u); claims %u, grants %u, denies %u, releases %u (given up %u), backs %u (again %u); mirrors %u, poses %u "
                  "(faults %u, %u); place error p50 %.2f p95 %.2f max %.2f m (%llu); guard %s: GONE sent %u received %u, jumps refused %u, stored drops %u, apart drops %u, "
                  "stored / apart denies %u, take-backs %u, seats refused %u",
                  RoleName(), g_on ? "on" : R::GateText(g_gate), scene::PeerTakesCarriers() ? 1 : 0, n, held, theirs, mirrored, g_tx, g_tx_fail, g_rx, g_rx_bad, g_rx_world,
                  g_frames_rx, g_frames_dropped, g_claims, g_grants, g_denies, g_releases, g_release_giveups, g_backs, g_backs_again, g_mirrors, g_poses, g_pose_fail, g_sleep_fail, R::Percentile(g_err.v, 0.5),
                  R::Percentile(g_err.v, 0.95), static_cast<double>(g_err.max), static_cast<unsigned long long>(g_err.n), !GuardHere() ? "off" : GuardPeer() ? "on" : "on here only",
                  g_gone_tx, g_gone_rx, g_jumps_refused, g_stored_drops, g_apart_drops, g_stored_denies, g_guard_takebacks, g_seat_stored);
    Log("%s", line);
    Put(msg, cap, "%s", line + 11);
}

bool DevOk() { return dev::Enabled() && !dev::RealSaveRefusal() && automation::SavesRedirected(); }

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = R::GateOf(g_role, cfg.host_save, cfg.carrier_sync);
    if (g_gate != R::Gate::on) {
        if (g_role) Log("[carriers] %s: carrier sync %s", RoleName(), R::GateText(g_gate));
        return;
    }
    g_ride_cfg = cfg.carrier_ride;
    g_guard_cfg = cfg.carrier_guard;
    g_spares_cfg = cfg.carrier_spares;
    unsigned groups = kRead | kPose | kAttachG | kRide | kTarget | kPlace | kPlaceCall;
    struct Cls {
        std::uintptr_t vt, getter, rtti;
        const char* name;
    };
    const Cls classes[] = {{kCartVt, kCartGetter, kCartRtti, "DSCartGameActor"}, {kEntVt, kEntGetter, kEntRtti, "DSHoveringCartEntity"}};
    for (const Cls& k : classes) {
        ++g_checks_n;
        const std::uintptr_t getter = A(k.getter);
        const char* nm = mem::RttiName(A(k.rtti));
        if (mem::Q(A(k.vt)) == getter && mem::CodeMatches(getter, "48 8D 05 ?? ?? ?? ?? C3") && mem::RipTarget(getter, 3, 7) == A(k.rtti) && nm && std::strcmp(nm, k.name) == 0) {
            ++g_checks_ok;
            continue;
        }
        groups = 0;
        Log("[carriers] %s: the class %s (vtable 0x%llX) byte check FAILED: carrier sync OFF", RoleName(), k.name, static_cast<unsigned long long>(k.vt));
    }
    for (const Site& s : kSites) {
        ++g_checks_n;
        if (mem::CodeMatches(A(s.va), s.sig)) {
            ++g_checks_ok;
            continue;
        }
        groups &= ~s.group;
        Log("[carriers] %s: %s (0x%llX) byte check FAILED", RoleName(), s.name, static_cast<unsigned long long>(s.va));
    }
    for (const VtEntry& v : kVtEntries) {
        ++g_checks_n;
        if (mem::Q(A(kCartVt) + v.off) == A(v.fn)) {
            ++g_checks_ok;
            continue;
        }
        groups &= ~v.group;
        Log("[carriers] %s: the cart vtable +0x%X is not 0x%llX: byte check FAILED", RoleName(), v.off, static_cast<unsigned long long>(v.fn));
    }
    if (!(groups & kRead)) groups = 0;
    if (groups && !vshare::RegisterHandler(R::kSvmType, &OnMsg)) {
        groups = 0;
        Log("[carriers] %s: SVM1 type %u is taken: carrier sync OFF", RoleName(), R::kSvmType);
    }
    g_groups = groups;
    g_on = groups != 0;
    Log("[carriers] %s: carrier sync %s (%u/%u byte checks ok): the world whose Sam pulls / rides a carrier (or tows it) owns it (the host grants her CLAIM); the "
        "owner's CAR1 frames pose the other world's copy (actor id + home); mirrors %s; dev pull %s",
        RoleName(), g_on ? "on" : "OFF", g_checks_ok, g_checks_n, (groups & kPose) ? "on" : "OFF", (groups & kAttachG) ? "ok" : "OFF");
    if (!g_on) return;
    // round 50 (r14): the guard and her spares
    if (!g_guard_cfg)
        Log("[carriers] %s: carrier guard off (session.ini carrier_guard=0): round 45's carriers (the match ignores storage, no GONE)", RoleName());
    else
        Log("[carriers] %s: carrier guard on (place mode read %s): frames only of a deployed copy, GONE when it leaves the world, jumps refused, a stored copy "
            "never posed, no claim of one stored on the host's side, the host's take-back once she let go%s",
            RoleName(), (groups & kPlace) ? "ok" : "OFF: realized alone counts", cfg.carrier_copy ? "; carrier_copy=1 is not built in this version: off" : "");
    if (g_spares_cfg)
        Log("[carriers] %s: carrier spares on (carrier_spares=1): %s", RoleName(),
            g_role == 2 ? "the host's new carriers drawn with spares of her sandbox (a stored spare put into the world there)" : "his new carriers sent for her spares");
    if (!g_ride_cfg)
        Log("[carriers] %s: carrier ride off (session.ini carrier_ride=0): the host wins every tie, no SEAT", RoleName());
    else
        Log("[carriers] %s: carrier ride %s: holds ranked tow > pull > ride (the puller owns), SEAT (the rider's seat on the puller's carrier), the detach after a ride, "
            "%s",
            RoleName(), (groups & kRide) ? "on (with a partner whose CAPS3 say it)" : "OFF (the rider / mode byte check failed)",
            g_role == 2 ? "the host's new carriers drawn with spares of her sandbox" : "his new carriers sent for her spares");
}

bool Takes() noexcept { return g_on; }
bool TakesRide() noexcept { return RideHere(); }
bool TakesGuard() noexcept { return GuardHere(); }

bool RiderTarget(WorldTransform* target) noexcept {
    if (!target || !RideOn()) return false;
    const double now = link::NowMsPrecise();
    Car* best = nullptr;
    for (auto& kv : g_cars) {
        Car& c = kv.second;
        if (c.seen && c.actor && c.pseat_on && now - c.pseat_rx <= R::kSeatFreshMs) {
            // round 50, the guard: never seat the partner body on a copy stored as cargo here or not in the world (its actor is
            // wherever the cargo keeps it: run 20261213-180759 seated her body on his stored copy of the carrier she rode)
            if (GuardHere() && (R::Stored(c.place) || !Realized(c))) {
                if (!c.seat_stored_logged) {
                    c.seat_stored_logged = true;
                    ++g_seat_stored;
                    Log("[carriers] %s: the %s rides carrier 0x%06X, but our copy is %s: the partner body is not seated on it (it follows its own pose)",
                        RoleName(), g_role == 1 ? "guest" : "host", c.id, R::Stored(c.place) ? "stored as cargo here" : "not in the world here");
                }
                continue;
            }
            best = &c;
            break;
        }
    }
    if (!best) {
        g_rt_last = -1e18;
        return false;
    }
    Car cur;
    if (!ReadCar(best->actor, cur) || cur.id != best->id || !R::PosOk(cur.pos) || !R::RotOk(cur.rot)) return false;
    // led one tick along the carrier's velocity (ours: measured; a mirror: the owner's frame), as vdrive::SeatTarget does: the body is
    // placed before this frame's physics moves the carrier
    const double dt = g_rt_last > -1e17 ? (std::min)(0.05, (std::max)(0.0, (now - g_rt_last) / 1000.0)) : 0.0;
    g_rt_last = now;
    const float* v = best->mirrored ? best->frame.vel : best->vel;
    const double cp[3] = {cur.pos[0] + v[0] * dt, cur.pos[1] + v[1] * dt, cur.pos[2] + v[2] * dt};
    double wp[3];
    float wr[9];
    // the meter: the live partner body (placed last tick) against its seat on the carrier now
    if (game::Entity* be = realbody::LiveEntity()) {
        WorldTransform b{};
        if (game::TryGetTransform(be, &b)) {
            R::Compose(cur.pos, cur.rot, best->pseat_lpos, best->pseat_lrot, wp, wr);
            const double bp[3] = {b.pos.x, b.pos.y, b.pos.z};
            const double e = R::Dist(bp, wp);
            if (e < 5.0) g_seat_err.Add(e);
        }
    }
    R::Compose(cp, cur.rot, best->pseat_lpos, best->pseat_lrot, wp, wr);
    target->pos.x = wp[0], target->pos.y = wp[1], target->pos.z = wp[2];
    std::memcpy(&target->rot, wr, sizeof(wr));
    if (!best->pseat_logged) {
        best->pseat_logged = true;
        Log("[carriers] %s: the partner body sits on our carrier 0x%06X at its seat (%.2f, %.2f, %.2f) (%s)", RoleName(), best->id, best->pseat_lpos[0], best->pseat_lpos[1],
            best->pseat_lpos[2], CopyText(*best));
    }
    return true;
}

void Tick(double now_ms) noexcept {
    if (!g_on) return;
    g_now = now_ms;
    std::uint32_t lc = 0;
    const bool ready = coop::WorldReady(&lc);
    if (lc != g_load) {
        if (g_load != 0xFFFFFFFFu && !g_cars.empty()) Log("[carriers] %s: a world load: %zu carrier record(s) forgotten (no call on the old actors)", RoleName(), g_cars.size());
        g_load = lc;
        g_cars.clear(), g_cart_groups.clear(), g_unknown_logged.clear(), g_alias.clear();
        g_last_full = -1e18, g_deploy_id = 0, g_tow_id = 0, g_census_done = false, g_no_spare_logged = 0, g_fast = false;
        g_wake_id = 0, g_wake_actor = 0;
    }
    if (!ready) return;
    // round 50, dev (carriers 11): the realize's sleep cleared 1 s after it was set (the same toggle a mirror's end makes)
    if (g_wake_id && g_now >= g_wake_ms) {
        const std::uint32_t id = g_wake_id;
        g_wake_id = 0;
        Car now;
        if (ReadCar(g_wake_actor, now) && now.id == id) {
            const bool asleep = (now.a88 & kBitAsleep) != 0;
            const bool ok = !asleep || CallBool(g_wake_actor, kVtSleep, 0);
            Car after;
            ReadCar(g_wake_actor, after);
            Log("[carriers] %s: dev realize: carrier 0x%06X woken %s (state %d, place mode %d, entity %s)", RoleName(), id, !asleep ? "(it was awake)" : ok ? "ok" : "FAULTED",
                after.state, after.place, after.entity ? "yes" : "no");
        }
    }
    const bool peer = scene::PeerTakesCarriers() && vshare::PeerInOurWorld();
    if (scene::PeerHelloKnown() && !scene::PeerTakesCarriers() && !g_peer_logged) {
        g_peer_logged = true;
        Log("[carriers] %s: the partner does not take CAR1 (no kCap2Carriers in its scene CAPS: an older build, or carrier_sync=0 / host_save=0 there): nothing sent",
            RoleName());
    }
    if (peer != g_linked) {
        g_linked = peer;
        Log("[carriers] %s: %s", RoleName(), peer ? "the partner takes CAR1 in our world: carriers shared" : "carriers not shared now (no partner in our world)");
    }
    TowTick();
    if (g_now - g_last_walk >= (g_fast ? 30 : 50)) {
        g_last_walk = g_now;
        Walk();
        Classify();
        DetachSteps();  // carrier ride: before OwnSteps (her pull of a copy she just got off is not a claim)
        OwnSteps(peer);
        if (peer) {
            SeatSteps();  // carrier ride
            SendFrames();
        }
    }
    PoseMirrors();
    // carrier ride: the game's own cart ride prompt (the ride action's slot 1), logged on a change (read only)
    if (RideHere() && g_prompt_logs < 60) {
        static std::int32_t s_icon = -1;
        static std::uint32_t s_id = 0xFFFFFFFFu;
        static bool s_x = false;
        std::int32_t icon = 0;
        std::uint32_t id = 0;
        bool x = false;
        unsigned n = 0;
        if (ride::CartPrompt(&icon, &id, &x, &n) && (icon != s_icon || id != s_id || x != s_x)) {
            s_icon = icon, s_id = id, s_x = x;
            ++g_prompt_logs;
            const Car* c = R::IsCartId(id) ? Find(id) : nullptr;
            Log("[carriers] %s: the game's cart ride prompt (ride action slot 1): icon %d target 0x%06X%s (%s) (%u asks)", RoleName(), icon, id, x ? " crossed out" : "",
                c ? CopyText(*c) : "no carrier", n);
        }
    }
    // round 50 (read only): the ride action's TryStart started on a carrier (the press reached the game's own cart ride)
    if (g_on) {
        static unsigned s_try = 0;
        std::uint32_t tid = 0;
        const unsigned tn = ride::CartTryStarts(&tid);
        if (tn != s_try) {
            s_try = tn;
            const Car* c = Find(tid);
            Log("[carriers] %s: the game's ride action started on carrier 0x%06X (%u start(s); %s)", RoleName(), tid, tn, c ? CopyText(*c) : "no carrier");
        }
    }
    // carrier ride (dev runs only; read only): the ride action's cart targeting (its context +0x2B8 candidates, +0x220 their
    // entities, +0x238 their places (0x40 apart), +0x218 the pick, +0x2D0 bit 1 "in reach and faced": the slot 1 prompt's gate)
    static double s_tgt_ms = -1e18;
    static unsigned s_tgt_logs = 0;
    if (RideHere() && (g_groups & kTarget) && DevOk() && s_tgt_logs < 80 && g_now - s_tgt_ms >= 1000) {
        s_tgt_ms = g_now;
        std::uintptr_t sam = 0;
        WorldTransform wt{};
        const std::uintptr_t action = ride::CartAction();
        const std::uintptr_t ctx = action ? mem::Q(action + 0x60) : 0;
        if (ctx && SamEntity(&sam, &wt)) {
            const double sp[3] = {wt.pos.x, wt.pos.y, wt.pos.z};
            bool close_by = false;
            for (const auto& kv : g_cars)
                if (kv.second.seen && R::Dist(kv.second.pos, sp) <= 6.0) close_by = true;
            if (close_by) {
                ++s_tgt_logs;
                std::int32_t n = 0, pick = -1;
                std::uint8_t bits = 0;
                mem::Rd(ctx + 0x2B8, n);
                mem::Rd(ctx + 0x2BC, pick);
                mem::Rd(ctx + 0x2D0, bits);
                const std::uintptr_t sel = mem::Q(ctx + 0x218);
                char cand[400] = {};
                std::size_t used = 0;
                for (int i = 0; i < 2 && i < n && used < sizeof(cand) - 1; ++i) {
                    const std::uintptr_t ent = mem::Q(ctx + 0x220 + static_cast<std::uintptr_t>(i) * 8);
                    double cp[3] = {};
                    mem::Read(ctx + 0x238 + static_cast<std::uintptr_t>(i) * 0x40, cp, sizeof(cp));
                    std::uint32_t cid = R::kNoId;
                    for (const auto& kv : g_cars)
                        if (kv.second.entity && kv.second.entity == ent) cid = kv.second.id;
                    const double dx = cp[0] - sp[0], dy = cp[1] - sp[1];
                    const double hd = std::sqrt(dx * dx + dy * dy);
                    const double dot = hd > 1e-3 ? (dx * wt.rot.m[1][0] + dy * wt.rot.m[1][1]) / hd : 0;
                    used += static_cast<std::size_t>(std::snprintf(cand + used, sizeof(cand) - used, "; #%d carrier 0x%06X at (%.2f, %.2f, %.2f) %.2f m flat, dz %.2f, facing %.2f", i,
                                                                     cid, cp[0], cp[1], cp[2], hd, cp[2] - sp[2], dot));
                }
                Log("[carriers] %s: cart targeting: candidates %d, bits 0x%02X, pick %d (%s)%s", RoleName(), n, bits, pick, sel ? "set" : "none", cand);
            }
        }
    }
    if (g_now - g_last_status >= 10000 && (peer || g_tx || g_rx)) {
        g_last_status = g_now;
        StatusLine(nullptr, 0);
    }
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (!g_on) return Put(msg, cap, "carriers: %s", g_role ? (g_gate == R::Gate::on ? "OFF (a byte check failed)" : R::GateText(g_gate)) : "solo: off"), false;
    g_now = link::NowMsPrecise();
    if (!coop::WorldReady(nullptr)) return Put(msg, cap, "carriers: no world"), false;
    Walk();
    Classify();
    std::uintptr_t sam = 0;
    WorldTransform wt{};
    const bool have_sam = SamEntity(&sam, &wt);
    const double sp[3] = {wt.pos.x, wt.pos.y, wt.pos.z};
    if (op == 0) {
        StatusLine(msg, cap);
        return true;
    }
    if (op == 1) {
        const double radius = v[1] > 0 ? v[1] : 0;
        unsigned n = 0;
        Log("[carriers] %s: census: %zu carrier(s) known in this world", RoleName(), g_cars.size());
        for (const auto& kv : g_cars) {
            const Car& c = kv.second;
            if (!c.seen) continue;
            ++n;
            const double d = have_sam ? R::Dist(c.pos, sp) : -1;
            if (radius > 0 && d > radius) continue;
            Log("[carriers] %s:   carrier 0x%06X state %d entity %s place mode %d (%s) cargo %s asleep %d at (%.2f, %.2f, %.2f) home (%.2f, %.2f, %.2f) %.1f m from Sam; "
                "puller 0x%06X behind 0x%06X; rider 0x%06X mode %d; %s; owner %s (epoch %u)%s%s",
                RoleName(), c.id, c.state, c.entity ? "yes" : "no", c.place, R::Stored(c.place) ? "stored" : c.place == R::kPlaceWorld ? "world" : "?", c.cargo ? "yes" : "no",
                (c.a88 & kBitAsleep) ? 1 : 0, c.pos[0], c.pos[1], c.pos[2], c.home[0], c.home[1], c.home[2], d, c.puller, c.child, c.rider, c.mode,
                R::HoldText(c.hold.hold), OwnerName(c.own.owner), c.own.epoch, c.mirrored ? " MIRROR" : "", c.alias ? " (draws the host's carrier)" : c.fresh ? " NEW" : "");
        }
        Put(msg, cap, "carriers: %u in this world", n);
        return true;
    }
    if (op == 2) {
        if (!DevOk()) return Put(msg, cap, "carriers 2: dev tools and redirected saves only"), false;
        if (!(g_groups & kPose)) return Put(msg, cap, "carriers 2: the teleport's byte check failed"), false;
        if (!have_sam) return Put(msg, cap, "carriers 2: no Sam"), false;
        const double radius = v[1] > 0 ? v[1] : 3000.0;
        const std::uint32_t only_id = v[2] >= 256.0 && v[2] < 16777216.0 ? static_cast<std::uint32_t>(v[2]) : 0u;
        const Car* best = nullptr;
        double bd = radius;
        // any carrier of this world the partner is not moving (no mirror of his / her frames here), realized ones first; the
        // guest's hold of a host-owned one is what her CLAIM is for
        for (int pass = 0; pass < 2 && !best; ++pass)
            for (const auto& kv : g_cars) {
                const Car& c = kv.second;
                if (!c.seen || c.mirrored || (pass == 0 && (!c.entity || c.state != 2)) || !R::PosOk(c.pos)) continue;
                // v[2] >= 0x100: only that id (round 50: the sled run's carrier stored in both saves; a carrier the game itself put
                // into the world at load is nearer and has no copy in the guest's world)
                if (only_id && c.id != only_id) continue;
                const double d = R::Dist(c.pos, sp);
                if (d <= bd || only_id) bd = d, best = &c;
            }
        if (!best) return Put(msg, cap, "carriers 2: no carrier within %.0f m", radius), false;
        WorldTransform x = wt;
        x.pos.x += wt.rot.m[0][0] * 3.0, x.pos.y += wt.rot.m[0][1] * 3.0, x.pos.z += 0.5;
        const bool ok = CallXf(best->actor, x);
        g_deploy_id = best->id;
        // carrier ride (hidden runs): v[2] = 1 marks it new this session (a fresh deploy's stand-in: the host's frames say kFlagFresh)
        if (v[2] == 1 && SparesHere())
            if (Car* f = Find(best->id)) {
                f->fresh = true, f->last_send = -1e18;
                Log("[carriers] %s: dev deploy: carrier 0x%06X marked new this session (a fresh deploy's stand-in)", RoleName(), f->id);
            }
        Log("[carriers] %s: dev deploy: carrier 0x%06X (state %d, home (%.1f, %.1f, %.1f), %.1f m away) placed 3 m beside our Sam %s (a stand-in for a fresh deploy: "
            "a new carrier would have no copy in the partner's world)",
            RoleName(), best->id, best->state, best->home[0], best->home[1], best->home[2], bd, ok ? "ok" : "FAULTED");
        Put(msg, cap, "carriers 2: carrier 0x%06X deployed %s", best->id, ok ? "ok" : "FAULTED");
        return ok;
    }
    if (op == 3) {
        if (!DevOk()) return Put(msg, cap, "carriers 3: dev tools and redirected saves only"), false;
        Car* c = Find(g_deploy_id);
        if (!c) return Put(msg, cap, "carriers 3: nothing deployed (carriers 2 first)"), false;
        if (v[1] != 0) {
            if (!have_sam) return Put(msg, cap, "carriers 3: no Sam"), false;
            bool attached = false;
            std::uint32_t sam_id = R::kNoId, puller = R::kNoId;
            mem::Rd(sam + kEId, sam_id);
            if ((g_groups & kAttachG) && c->entity && c->state == 2) {
                const bool ok = CallAttach(c->entity, sam);
                mem::Rd(c->entity + kEPuller, puller);
                attached = ok && puller == sam_id && sam_id != R::kNoId;
                Log("[carriers] %s: dev pull: the game's cart attach on carrier 0x%06X with our Sam (id 0x%06X) as the puller %s: its puller now 0x%06X%s", RoleName(), c->id,
                    sam_id, ok ? "returned" : "FAULTED", puller, attached ? " (our Sam pulls it)" : " (not ours)");
            } else {
                Log("[carriers] %s: dev pull: no cart attach (%s)", RoleName(), !(g_groups & kAttachG) ? "its byte check failed" : "the carrier is not realized");
            }
            g_tow_id = c->id;
            std::memcpy(g_tow_start, c->pos, sizeof(g_tow_start));
            std::memcpy(g_tow_last, c->pos, sizeof(g_tow_last));
            g_tow_last_ok = true, g_tow_max = 0, g_tow_game_m = 0, g_tow_assists = 0, g_tow_ticks = 0;
            Log("[carriers] %s: dev pull on: carrier 0x%06X from (%.1f, %.1f, %.1f); the dev tow keeps it within %.0f m of our Sam (counted apart from the game's pull)",
                RoleName(), c->id, c->pos[0], c->pos[1], c->pos[2], R::kTowSlackM);
            Put(msg, cap, "carriers 3: pull on (game attach %s)", attached ? "ok" : "no");
            return true;
        }
        if (c->entity && (g_groups & kAttachG) && c->puller != R::kNoId) CallAttach(c->entity, 0);  // the player code's own detach
        Car now;
        const bool rd = ReadCar(c->actor, now) && now.id == c->id;
        const double moved = rd ? R::Dist(now.pos, g_tow_start) : -1;
        Log("[carriers] %s: dev pull off: carrier 0x%06X moved %.1f m from the pull start (max %.1f m); %.1f m of it by the game's own pull, %u dev tow assist(s) over %u "
            "tick(s)",
            RoleName(), c->id, moved, g_tow_max, g_tow_game_m, g_tow_assists, g_tow_ticks);
        g_tow_id = 0;
        Put(msg, cap, "carriers 3: pull off: moved %.1f m", moved);
        return true;
    }
    if (op == 4) {
        const double p50 = R::Percentile(g_err.v, 0.5), p95 = R::Percentile(g_err.v, 0.95);
        Log("[carriers] %s: place error: p50 %.2f p95 %.2f max %.2f m over %llu sample(s)%s", RoleName(), p50, p95, static_cast<double>(g_err.max),
            static_cast<unsigned long long>(g_err.n), v[1] == 1 ? " (reset)" : "");
        Put(msg, cap, "carriers 4: place error p50 %.2f p95 %.2f max %.2f m (%llu)", p50, p95, static_cast<double>(g_err.max), static_cast<unsigned long long>(g_err.n));
        if (v[1] == 1) g_err.Clear();
        return true;
    }
    if (op == 5) {
        // the deployed carrier (else the carrier v[1] names, else the one farthest from its home)
        const Car* c = Find(v[1] > 0 ? static_cast<std::uint32_t>(v[1]) : g_deploy_id);
        if (!c)  // the one that moved most while mirrored, else the one farthest from its home
            for (const auto& kv : g_cars) {
                const Car& k = kv.second;
                if (!k.seen || !k.home_ok) continue;
                const double km = k.mirrored ? R::Dist(k.pos, k.mirror_from) : k.mirror_moved;
                const double cm = !c ? -1 : c->mirrored ? R::Dist(c->pos, c->mirror_from) : c->mirror_moved;
                if (!c || km > cm || (km == cm && R::Dist(k.pos, k.home) > R::Dist(c->pos, c->home))) c = &k;
            }
        if (!c) return Put(msg, cap, "carriers 5: no carrier"), false;
        const double dh = c->home_ok ? R::Dist(c->pos, c->home) : -1, ds = have_sam ? R::Dist(c->pos, sp) : -1;
        const double mm = c->mirrored ? R::Dist(c->pos, c->mirror_from) : c->mirror_moved;
        Log("[carriers] %s: carrier 0x%06X at (%.1f, %.1f, %.1f): %.1f m from its home, %.1f m from our Sam; moved %.1f m while mirrored; %s; owner %s (epoch %u)%s", RoleName(),
            c->id, c->pos[0], c->pos[1], c->pos[2], dh, ds, mm, R::HoldText(c->hold.hold), OwnerName(c->own.owner), c->own.epoch, c->mirrored ? "; MIRROR" : "");
        Put(msg, cap, "carriers 5: 0x%06X %.1f m from its home", c->id, dh);
        return true;
    }
    if (op == 6) {
        // round 45 (review fix), hidden runs: the host's stale-view cases without a real reload / reconnect (a short link outage keeps
        // the link session, so the partner's world is not forgotten). v[1] 0: his records' ownership starts over (host, epoch 0) as his
        // world reload does (no message: her frames / RELEASE get BACK again); 1: he takes back every carrier she owns as a link drop
        // does (BACK once the partner is back: the next tick).
        if (g_role != 1) return Put(msg, cap, "carriers 6: the host only"), false;
        if (!DevOk()) return Put(msg, cap, "carriers 6: dev tools and redirected saves only"), false;
        const bool drop = v[1] == 1;
        unsigned n = 0;
        for (auto& kv : g_cars) {
            Car& c = kv.second;
            if (drop) {
                if (c.own.owner != R::kOwnerGuest) continue;
                R::HostOnRelease(c.own);
                c.back_due = true;
                ++n;
                Log("[carriers] host: dev: carrier 0x%06X back to the host as a link drop does (epoch %u): BACK once she is back", c.id, c.own.epoch);
            } else {
                if (c.own.owner == R::kOwnerGuest) ++n;
                c.own = R::Own{}, c.back_due = false, c.answer_ms = -1e18;
            }
        }
        if (!drop) Log("[carriers] host: dev: every carrier record's ownership starts over (host, epoch 0) as his world reload does; %u was the guest's", n);
        Put(msg, cap, "carriers 6: %s (%u of hers)", drop ? "link-drop take-back" : "reload reset", n);
        return true;
    }
    if (op == 7) {
        // carrier ride (hidden runs): our Sam placed v[2] m (default 2.2) beside a carrier, facing it, so the game's own ride prompt
        // can be pressed: v[1] 0 the nearest carrier the partner's frames pose here (else the deployed one), else the carrier v[1]
        if (!DevOk()) return Put(msg, cap, "carriers 7: dev tools and redirected saves only"), false;
        if (!have_sam) return Put(msg, cap, "carriers 7: no Sam"), false;
        const Car* c = v[1] > 0 ? Find(static_cast<std::uint32_t>(v[1])) : nullptr;
        if (v[1] < 0) {
            // v[1] -1: the nearest carrier realized at its own place (entity, state 2) within 300 m, not mirrored (it becomes the
            // deployed one for carriers 3); -2: the nearest carrier of the save wherever it is (its place: the game realizes it there)
            double bd = v[1] == -1 ? 300.0 : 1e9;
            for (const auto& kv : g_cars) {
                const Car& k = kv.second;
                if (!k.seen || k.mirrored || !R::PosOk(k.pos) || (v[1] == -1 && (!k.entity || k.state != 2))) continue;
                const double d = R::Dist(k.pos, sp);
                if (d <= bd) bd = d, c = &k;
            }
        }
        if (!c && v[1] == 0) {
            double bd = 300.0;
            for (const auto& kv : g_cars) {
                const Car& k = kv.second;
                if (!k.seen || !k.mirrored || !R::PosOk(k.pos)) continue;
                const double d = R::Dist(k.pos, sp);
                if (d <= bd) bd = d, c = &k;
            }
            if (!c) c = Find(g_deploy_id);
        }
        if (!c || !R::PosOk(c->pos)) return Put(msg, cap, "carriers 7: no carrier"), false;
        g_deploy_id = c->id;  // carriers 3 pulls the one we stand beside (the guest: her copy of the host's carrier)
        const double side = v[2] > 0 ? v[2] : 2.2;
        double ax = c->rot[0], ay = c->rot[1];
        const double an = std::sqrt(ax * ax + ay * ay);
        if (!(an > 1e-3)) ax = 1, ay = 0;
        else ax /= an, ay /= an;
        const double px = c->pos[0] + ax * side, py = c->pos[1] + ay * side;
        char why[160] = {};
        const bool ok = game::TeleportLocalPlayerFacing(px, py, c->pos[2], c->pos[0] - px, c->pos[1] - py, game::TeleportMode::place, why, sizeof(why));
        Log("[carriers] %s: dev: our Sam placed %.1f m beside carrier 0x%06X (%s; mode %d, rider 0x%06X, puller 0x%06X), facing it: %s%s%s", RoleName(), side, c->id,
            CopyText(*c), c->mode, c->rider, c->puller, ok ? "ok" : "FAILED", why[0] ? ": " : "", why);
        Put(msg, cap, "carriers 7: beside 0x%06X %s", c->id, ok ? "ok" : "FAILED");
        return ok;
    }
    if (op == 8) {
        // carrier ride (hidden runs): the guest: v[1] 1 draws the host's fresh carriers with a spare even when her world has the
        // same one (the dev deploy is no real fresh deploy); the host: v[1] 1 marks the deployed carrier new this session
        if (!DevOk()) return Put(msg, cap, "carriers 8: dev tools and redirected saves only"), false;
        if (!SparesHere()) return Put(msg, cap, "carriers 8: carrier ride and carrier_spares are off"), false;
        if (g_role == 2) {
            g_dev_adopt = v[1] == 1;
            Log("[carriers] guest: dev: the host's fresh carriers %s", g_dev_adopt ? "are drawn with a spare of hers (forced)" : "match by id + home first again");
            Put(msg, cap, "carriers 8: forced spares %s", g_dev_adopt ? "on" : "off");
            return true;
        }
        Car* c = Find(g_deploy_id);
        if (!c) return Put(msg, cap, "carriers 8: nothing deployed (carriers 2 first)"), false;
        c->fresh = v[1] == 1, c->last_send = -1e18;
        Log("[carriers] host: dev: carrier 0x%06X %s", c->id, c->fresh ? "marked new this session (a fresh deploy's stand-in)" : "no longer marked new");
        Put(msg, cap, "carriers 8: 0x%06X fresh %d", c->id, c->fresh ? 1 : 0);
        return true;
    }
    if (op == 10) {
        // carrier ride (hidden runs): v[1] 1: a mirror within 5 m of our Sam (or one he rides) is not held asleep
        if (!DevOk()) return Put(msg, cap, "carriers 10: dev tools and redirected saves only"), false;
        g_awake_near = v[1] == 1;
        Log("[carriers] %s: dev: mirrors near our Sam %s", RoleName(), g_awake_near ? "left awake (within 5 m, or ridden)" : "held asleep again");
        Put(msg, cap, "carriers 10: awake near %d", g_awake_near ? 1 : 0);
        return true;
    }
    if (op == 11) {
        // round 50 (hidden runs): the realize. v[1] > 0 the carrier with that id; the guest with v[1] 0: her copy stored here of the
        // carrier the host's frames name (the newest such frame within 5 s), at his frame's place; else the deployed one.
        // v[2] 1: 3 m beside our Sam. The game's place mode setter (mode 1: into the world, the realize pending), then the sleep
        // set now and cleared 1 s later (the toggle a mirror's end makes).
        if (!DevOk()) return Put(msg, cap, "carriers 11: dev tools and redirected saves only"), false;
        Car* c = nullptr;
        bool at_frame = false;
        if (v[1] == 0 && g_role == 2) {  // her stored copy the host's newest frame names, before the deployed one
            for (auto& kv : g_cars)
                if (kv.second.seen && R::Stored(kv.second.place) && g_now - kv.second.stored_rx <= 5000 && (!c || kv.second.stored_rx > c->stored_rx)) c = &kv.second;
            at_frame = c != nullptr;
        }
        if (!c) c = v[1] > 0 ? Find(static_cast<std::uint32_t>(v[1])) : Find(g_deploy_id);
        if (!c || !c->actor) return Put(msg, cap, "carriers 11: no carrier (carriers 2 / 7 first)"), false;
        WorldTransform xf{};
        if (v[2] == 1) {
            if (!have_sam) return Put(msg, cap, "carriers 11: no Sam"), false;
            xf = wt;
            xf.pos.x += wt.rot.m[0][0] * 3.0, xf.pos.y += wt.rot.m[0][1] * 3.0, xf.pos.z += 0.5;
        } else {
            const double* p = at_frame ? c->stored_pos : c->pos;
            xf.pos.x = p[0], xf.pos.y = p[1], xf.pos.z = p[2];
            std::memcpy(&xf.rot, c->rot, sizeof(c->rot));
            if (!R::RotOk(c->rot)) xf.rot = wt.rot;
        }
        const std::int32_t before = c->place;
        const int state_before = c->state;
        const char* why = nullptr;
        const bool placed = CallPlace(c->actor, 1, &xf, &why);
        const bool slept = (g_groups & kPose) && CallBool(c->actor, kVtSleep, 1);
        if (slept) g_wake_id = c->id, g_wake_actor = c->actor, g_wake_ms = g_now + 1000;
        Car after;
        ReadCar(c->actor, after);
        g_deploy_id = c->id;
        c->rest_sent = 0, c->last_send = -1e18, c->gone_sent = false;
        Log("[carriers] %s: dev realize: carrier 0x%06X%s at (%.1f, %.1f, %.1f): the game's place mode setter (mode 1) %s%s (place mode %d -> %d, state %d -> %d, entity %s); "
            "the sleep set %s (cleared in 1 s)",
            RoleName(), c->id, at_frame ? " (our stored copy of the host's carrier, at his frame's place)" : "", xf.pos.x, xf.pos.y, xf.pos.z, placed ? "ok" : "NOT done: ",
            placed ? "" : why, before, after.place, state_before, after.state, after.entity ? "yes" : "no", slept ? "ok" : "NOT done");
        Put(msg, cap, "carriers 11: 0x%06X placed %d slept %d", c->id, placed ? 1 : 0, slept ? 1 : 0);
        return placed || slept;
    }
    if (op == 12) {
        // round 50 (hidden runs): the put-away stand-in: the game's place mode setter's mode 2 (stored as cargo: the puller detached,
        // its cargo object hidden) on the deployed carrier (v[1] > 0: that id). The actor's side of CartToBaggage only (no cargo item
        // moves): the guard's "stored" leg.
        if (!DevOk()) return Put(msg, cap, "carriers 12: dev tools and redirected saves only"), false;
        Car* c = v[1] > 0 ? Find(static_cast<std::uint32_t>(v[1])) : Find(g_deploy_id);
        if (!c || !c->actor) return Put(msg, cap, "carriers 12: no carrier (carriers 2 / 7 / 11 first)"), false;
        const std::int32_t before = c->place;
        const char* why = nullptr;
        const bool ok = CallPlace(c->actor, 2, nullptr, &why);
        Car after;
        ReadCar(c->actor, after);
        Log("[carriers] %s: dev put-away: carrier 0x%06X: the game's place mode setter (mode 2, stored as cargo) %s%s (place mode %d -> %d, puller 0x%06X, state %d)", RoleName(),
            c->id, ok ? "ok" : "NOT done: ", ok ? "" : why, before, after.place, after.puller, after.state);
        if (g_tow_id == c->id) g_tow_id = 0;
        Put(msg, cap, "carriers 12: 0x%06X stored %d", c->id, ok ? 1 : 0);
        return ok;
    }
    if (op == 13) {
        // round 50 (hidden runs): the jump tests on the deployed carrier. 0: teleported 900 m (our own guard: GONE); 1: one forged
        // frame of it 900 m away to the partner (its receiver's filter), the carrier itself not moved.
        if (!DevOk()) return Put(msg, cap, "carriers 13: dev tools and redirected saves only"), false;
        Car* c = Find(g_deploy_id);
        if (!c || !c->actor) return Put(msg, cap, "carriers 13: nothing deployed"), false;
        if (v[1] == 1) {
            R::Msg m;
            m.kind = R::Kind::frame, m.n = 1;
            m.e[0] = EntryOf(*c);
            m.e[0].pos[0] += 900.0;
            m.e[0].flags = R::kFlagMoving;
            const bool ok = Send(m);
            Log("[carriers] %s: dev: a forged frame of carrier 0x%06X 900 m away (%.1f, %.1f, %.1f) %s (epoch %u)", RoleName(), c->id, m.e[0].pos[0], m.e[0].pos[1], m.e[0].pos[2],
                ok ? "sent" : "NOT sent", c->own.epoch);
            Put(msg, cap, "carriers 13: forged frame %s", ok ? "sent" : "NOT sent");
            return ok;
        }
        if (!(g_groups & kPose)) return Put(msg, cap, "carriers 13: the teleport's byte check failed"), false;
        WorldTransform x{};
        x.pos.x = c->pos[0] + 900.0, x.pos.y = c->pos[1], x.pos.z = c->pos[2];
        std::memcpy(&x.rot, c->rot, sizeof(c->rot));
        if (g_tow_id == c->id) g_tow_id = 0;
        const bool ok = CallXf(c->actor, x);
        Log("[carriers] %s: dev jump: carrier 0x%06X teleported 900 m to (%.1f, %.1f, %.1f) %s", RoleName(), c->id, x.pos.x, x.pos.y, x.pos.z, ok ? "ok" : "FAULTED");
        Put(msg, cap, "carriers 13: jump %s", ok ? "ok" : "FAULTED");
        return ok;
    }
    if (op == 14) {
        // round 50 (hidden runs): our CAR1 muted for v[1] seconds (default 8): the host's take-back after her frames stopped
        if (!DevOk()) return Put(msg, cap, "carriers 14: dev tools and redirected saves only"), false;
        const double s = v[1] > 0 ? v[1] : 8.0;
        g_mute_until = g_now + s * 1000.0;
        Log("[carriers] %s: dev: our CAR1 muted for %.0f s", RoleName(), s);
        Put(msg, cap, "carriers 14: muted %.0f s", s);
        return true;
    }
    if (op == 9) {
        // carrier ride: the summary (also in the status line)
        unsigned riding = 0, seats = 0;
        for (const auto& kv : g_cars) riding += kv.second.riding ? 1u : 0u, seats += kv.second.pseat_on && g_now - kv.second.pseat_rx <= R::kSeatFreshMs ? 1u : 0u;
        Log("[carriers] %s: ride summary: %s; our Sam rides %u now, the partner rides %u of ours now; rides %u, SEAT sent %u received %u, take-overs %u, detaches %u, "
            "spares drawn %u; the partner body on its seat p50 %.2f p95 %.2f max %.2f m (%llu)%s; our seat's drift p50 %.2f p95 %.2f max %.2f m (%llu)%s",
            RoleName(), !RideHere() ? "off" : RideOn() ? "on" : "the partner's CAPS3 lack it", riding, seats, g_rides, g_seats_tx, g_seats_rx, g_takeovers, g_detaches,
            g_adopts, R::Percentile(g_seat_err.v, 0.5), R::Percentile(g_seat_err.v, 0.95), static_cast<double>(g_seat_err.max),
            static_cast<unsigned long long>(g_seat_err.n), v[1] == 1 ? " (reset)" : "", R::Percentile(g_ride_drift.v, 0.5), R::Percentile(g_ride_drift.v, 0.95),
            static_cast<double>(g_ride_drift.max), static_cast<unsigned long long>(g_ride_drift.n), v[1] == 1 ? " (reset)" : "");
        Put(msg, cap, "carriers 9: rides %u, SEAT %u/%u, seat err p95 %.2f m", g_rides, g_seats_tx, g_seats_rx, R::Percentile(g_seat_err.v, 0.95));
        if (v[1] == 1) g_seat_err.Clear(), g_ride_drift.Clear();
        return true;
    }
    return Put(msg, cap, "carriers: unknown op %d (0 status, 1 census, 2 deploy, 3 pull, 4 place error, 5 moved, 6 stale-view test, 7 beside, 8 fresh, 9 ride, "
                         "11 realize, 12 put away, 13 jump, 14 mute)", op),
           false;
}

}  // namespace st::carshare
