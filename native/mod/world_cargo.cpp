// Round 43 (M9 G68): cargo on the ground in both worlds, and the host's cargo table (world_cargo.hpp; the pure part in
// world_cargo_rules.hpp; docs/coop-session.md "World cargo").
#include "world_cargo.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "bag_model.hpp"
#include "cargo_rules.hpp"
#include "cargo_strip.hpp"
#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "game_api.hpp"
#include "give_rules.hpp"
#include "guest_kit.hpp"
#include "handover.hpp"
#include "handover_rules.hpp"
#include "link.hpp"
#include "log.hpp"
#include "lost_take_rules.hpp"
#include "native_ui.hpp"
#include "online_gate.hpp"
#include "partner_gear.hpp"
#include "partner_holo.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "vehicle_sync.hpp"

namespace st::wcargo {
namespace {
namespace R = wcargorules;
namespace mem = partner::mem;
using game::WorldTransform;

// ---------------------------------------------------------------- the game's baggage manager (ds.exe RVAs)
// [0x147BF4968]: DSBaggage2 pieces at +0x20 + i * 0x240, 7832 slots (actor_census.cpp, shot_sync.cpp, dev_tools.cpp). Each piece:
// +0x21 in use, +0x28 its DSGameBaggageListItem (+0x34 NameCode, +0x3B case, +0x3E volume, +0x54 ContentsDurability), +0x34 the
// contents life, +0x38 the place (3 doubles), +0x50 the rotation rows (9 floats), +0x80 held (1), +0x90 the holder, +0xB0 the
// order, +0xD8 its entity index (-1: none; a piece lying in the world has one).
constexpr std::uintptr_t kMgrGlobal = 0x7BF4968;
constexpr std::uintptr_t kArray = 0x20, kStride = 0x240, kUse = 0x21, kItem = 0x28, kLife = 0x34, kPos = 0x38, kRot = 0x50, kHeld = 0x80, kHolder = 0x90,
                         kMission = 0xB0, kEntity = 0xD8;
constexpr std::uintptr_t kBagFlags = 0x204;  // DSBaggage2 flags (round 43: 0x80 delivered)
constexpr std::uint32_t kBagDelivered = 0x80;
constexpr std::uintptr_t kLiCode = 0x34, kLiCase = 0x3B, kLiVolume = 0x3E, kLiLifeDur = 0x54;
constexpr unsigned kBagMax = 7832;
struct Site {
    std::uintptr_t rva;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {0x2CD1380, "40 53 48 83 EC 20 48 8B 1D DB 35 F2 04 81 E1 FF FF 1F 00 8B C1 81 F9 FF FF 1F 00 74 30 25 FF 1F 00 00 48 8D 04 C0 48 C1 E0 06 "
                "80 7C 18 41 00 74 1C 48 8D 53 20 48 03 D0", "the baggage array (+0x20, 0x240 each, +0x21 in use)"},
    {0x2CA898B, "49 63 88 20 D6 44 00 49 8D 98 30 D6 44 00", "the baggage array's end (+0x44D620)"},
    {0x2CD9107, "80 BB 80 00 00 00 01 75 2D 40 84 ED 74 76 48 8B 83 90 00 00 00 0F B6 48 01", "the place step: +0x80 held, +0x90 holder"},
    {0x1FFF050, "48 8B 81 B0 00 00 00 C3", "DSBaggage2_GetMissionId (+0xB0)"},
    {0x2CA8F10, "49 8B 37 C5 F8 10 56 38 C5 FB 10 4E 48", "the baggage range query: the place +0x38"},
    {0x2CD1F60, "48 8B 41 28 0F B6 40 3B C3", "DSBaggage2_GetBaggageCaseType (list item +0x28, case +0x3B)"},
    {0x2C364EB, "83 BB D8 00 00 00 FF 75 4A 48 8B 8B 48 01 00 00", "a piece's entity index (+0xD8, -1 none)"},
    {0x2C5AD70, "44 8B 52 34 45 0F B6 D8 0F B6 42 3B 4C 8B C2 4C 8B C9 41 81 FA 71 5C 3F 09", "the model chooser (list item +0x34 NameCode, +0x3B case)"},
};
// Round 43 review fix: the live "where is his piece" read (LiveWhere) reads its holder slot's +0 carrier type and +0x28 carrier:
// the slot removal 0x142CA0490 reads both (mov rax,[rsi+0x28]; cmp byte [rax],8; ...; movzx ecx,byte [rsi]). A mismatch: no
// carrier is read (a held piece counts as on his Sam, none as in his shared vehicle: no grant from a vehicle), logged.
constexpr std::uintptr_t kSlotCarrierSite = 0x2CA050D;
constexpr const char* kSlotCarrierSig = "48 8B 46 28 41 B7 01 80 38 08 75 10 83 7E 04 00 B8 01 00 00 00 40 0F B6 ED 0F 44 E8 0F B6 0E 8D 41 FE 3C 03";
constexpr std::uintptr_t kSlotCarrierType = 0x0, kSlotCarrier = 0x28;
constexpr const char* kLifeSig = "48 8B 41 28 C5 E8 57 D2 C5 F8 57 C0 8B 50 54 C4 E1 EA 2A D2 C5 F8 2E D0 7A 02 74 1B C5 FA 10 49 34 C5 F2 5E D2";
// clang-format on
constexpr std::uintptr_t kLifeGetter = 0x2CD1FE0;  // GetContentsLifeRate: +0x34 / list item +0x54
// GitHub issue #31 (cargo_follow, the guest): her own copy of a piece follows the host's. The game's own baggage transform setter
// 0x142CB2E00 (bag, const WorldTransform*, u8 to the entity): unless the piece's +0x208 bit 0x100 is set it takes the piece's
// lock (+0x210), copies the place into +0x38 (3 doubles) and the rotation rows into +0x50 (0x3C bytes in all), and with the u8
// sends the set-transform message to the piece's entity (when it has one); about 40 callers in the game. The piece's entity is
// the manager's 0x142C55090 (mgr, bag): under the manager's lock, [mgr +0x46D198][bag +0xD8] (null when +0xD8 < 0). Both
// byte-checked at Install with the manager global; a mismatch turns off only the follow.
// clang-format off
constexpr std::uintptr_t kSetXf = 0x2CB2E00, kBagEntity = 0x2C55090, kBagEntityTable = 0x2C55103;
constexpr const char* kSetXfSig = "4C 8B DC 55 57 41 56 48 81 EC 80 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 70 F7 81 08 02 00 00 00 01 00 00 45 0F B6 F0 "
                                  "48 8B EA 48 8B F9 0F 85 ?? ?? ?? ?? 49 89 5B 18 48 8D 99 10 02 00 00 48 8B CB 49 89 73 20 FF 15 ?? ?? ?? ?? 85 C0 75 09 48 8B CB "
                                  "FF 15 ?? ?? ?? ?? C5 F8 10 45 00 C5 F8 11 47 38 C5 FB 10 4D 10 48 8D 75 18 48 8D 4F 50 C5 FB 11 4F 48";
constexpr const char* kBagEntitySig = "48 89 5C 24 18 41 56 48 83 EC 20 4C 8B 15 ?? ?? ?? ?? 48 89 6C 24 30 48 8B E9";
constexpr const char* kBagEntityTableSig = "48 63 86 D8 00 00 00 48 8B 74 24 38 85 C0 79 04 33 DB EB 0E 48 8B C8 48 8B 85 98 D1 46 00 48 8B 1C C8";
// clang-format on
constexpr std::uintptr_t kBagXfFlags = 0x208;
constexpr std::uint32_t kBagXfLocked = 0x100;
constexpr double kFollowHideEveryMs = 2000;  // a parked copy's entity hidden again (the game may stream a new one in)
// The user's Local test report after v1.0.6 (cargo_spawn, the guest): a piece of his with no copy in her world is MADE in her
// sandbox at his piece's place. The DSBaggage2Manager script export CreateBaggage(u32 nameCode, const WorldTransform*) is the
// thunk 0x142CD1450 (jmp 0x142CD6B20; registered as "CreateBaggage" by the export table 0x142C06C30). Its body builds a 0x90-byte
// request on the stack (+0 u8 type 4, +4 the code, the place's 3 doubles at +0x28, the rotation rows' 0x24 bytes at +0x40) and
// pushes it with 0x142C2A9C0 onto the manager's request array ([0x147BF4968] +0x46D9F0; no lock: the game thread only, as
// CreateAndAddBaggageToPlayer's type 3); the manager's update reads that array (0x142C955F0: type 4) and creates the piece at
// that transform with no holder through the same creator as the give (0x142C470E0). Everything byte-checked at Install (a
// mismatch turns off only the spawn); the call under __try, inside ScopeMirroring. The new piece's slot is found by the array scan
// (that NameCode, lying within kTwinM of the place, not in use with it before the request).
// clang-format off
constexpr std::uintptr_t kCreateThunk = 0x2CD1450, kCreateBody = 0x2CD6B20, kReqPush = 0x2C2A9C0, kReqType4 = 0x2C955F0;
constexpr const char* kCreateThunkSig = "E9 CB 56 00 00";
constexpr const char* kCreateBodySig = "4C 8B DC 48 81 EC C8 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 B0 00 00 00 C5 F8 10 05 ?? ?? ?? ?? "
                                       "C5 FC 10 0D ?? ?? ?? ?? 8B 05 ?? ?? ?? ?? C5 F8 11 44 24 31 C5 FC 11 4C 24 60 C5 FB 10 4A 10 C7 44 24 28 FF FF 1F 00 "
                                       "C7 44 24 2C FF FF 1F 00 C6 44 24 30 4F 41 89 43 B8 49 8D 43 98 41 C7 43 D8 00 00 00 00 C5 F8 57 C0 C4 C1 78 11 43 C8 "
                                       "C5 F8 10 02 48 83 C2 18 C6 44 24 20 04 89 4C 24 24 C5 F8 11 44 24 48 C5 FB 11 4C 24 58 48 3B C2 74 11 C5 FC 10 02 "
                                       "8B 42 20 C5 FC 11 44 24 60 41 89 43 B8 48 8B 0D ?? ?? ?? ?? 48 8D 54 24 20 48 81 C1 F0 D9 46 00 C5 F8 77 E8";
constexpr const char* kReqPushSig = "48 89 5C 24 20 56 48 83 EC 20 4C 8B 41 08 48 8B F2";
constexpr const char* kReqType4Sig = "45 0F B6 0F 41 80 F9 04 0F 85";
// clang-format on
constexpr unsigned kSpawnBeforeMax = 64;  // her pieces of that NameCode in use when the make was asked (the new one is not one of them)

constexpr double kTickMs = 250;           // props and the receive queue
constexpr double kStaleMs = 15000;        // a partner census older than this: its props go
constexpr double kRequestRetryMs = 3000;  // the guest resends an unanswered request (the same id)
constexpr unsigned kRequestTries = 4;
constexpr unsigned kLocalMax = 256;       // pieces near this Sam kept per read (census pick, twins)
constexpr unsigned kPropLogs = 40;

// ---------------------------------------------------------------- state
int g_role = 0;  // 1 host, 2 guest
R::Gate g_gate = R::Gate::off_solo;
bool g_on = false, g_sites_ok = false, g_life_ok = false;
const char* g_off_why = "";
bool g_test_grant = false;  // debug op 3 (host; dev tools and redirected saves): a grant is decided in the table only
GrantFn g_grant_fn = nullptr;
AnswerFn g_answer_fn = nullptr;
HandFn g_hand_fn = nullptr;          // round 43 (G69): BAG1 types 4 / 5
HandFn g_dlv_fn = nullptr;           // round 43 (G67): BAG1 types 6 / 7 (delivery.cpp)
ProxySidFn g_proxy_sid_fn = nullptr; // round 43 (G69): her proxies' session ids in her census
HandFn g_veh_fn = nullptr;           // round 43 (G71): BAG1 type 8 (vehicle_cargo.cpp)
HandFn g_theft_fn = nullptr;         // round 43 (G73): BAG1 type 9 (mule_theft.cpp)
SkipFn g_skip_fn = nullptr;          // round 43 (G71): pieces in a shared vehicle's carrier (not ground, not on Sam)
CarrierFn g_car_fn = nullptr;        // round 43 review fix: a carrier is a live shared vehicle's (vehicle_cargo.cpp, read now)
SeatFn g_seat_fn = nullptr;          // round 50 (r14): a shared carrier's slot type is the driver's pack (vehicle_cargo_seat=1)
bool g_where_ok = false;             // round 43 review fix: the holder slot's carrier fields' byte check

double g_next_census = 0, g_next_tick = 0, g_last_send = -1e18;
std::uint32_t g_seq = 0, g_world = 0;
bool g_world_known = false;
bool g_peer = false, g_peer_said_no = false;
std::uint32_t g_link_gen = 0;
R::Memo g_memo;
R::Census g_last_sent, g_local_census;
bool g_have_sent = false;
R::Piece g_local[kLocalMax];  // this world's pieces on the ground near this Sam (and kHeld), for the twin checks
unsigned g_n_local = 0;
float g_sam[3] = {};
bool g_have_sam = false;

R::Census g_rx;  // the partner's last census
bool g_have_rx = false;
double g_rx_ms = 0;

struct Prop {
    bool used = false;
    std::uint16_t idx = 0, sid = 0;
    std::uint32_t code = 0;
    std::uint8_t model = R::kModelNone;
    float pos[3] = {};
    float q[4] = {0, 0, 0, 1};
    holo::Spawn sp;
    bool live = false, rep_checked = false, checked = false;
    double live_ms = 0, coll_next_ms = 0;
    int coll_again = 0;
};
Prop g_props[R::kMaxPieces];
bool g_props_off = false;  // a collision that would not stay off or a fault: no more props this game run
const char* g_props_off_why = "";
bool g_model_refused[R::kDrawModels] = {};

R::Table g_table;  // host

// GitHub issue #31 (the guest, cargo_follow=1): her own copies that follow the host's pieces (world_cargo_rules.hpp Follows).
bool g_follow_want = false, g_follow_on = false;
const char* g_follow_off_why = "";
R::Follows g_follows;
game::Entity* g_follow_hidden[R::kFollowMax] = {};  // the entity hidden for that follow (parked)
double g_follow_hide_ms[R::kFollowMax] = {};
double g_follow_check_ms[R::kFollowMax] = {};       // a placed copy is read back then (0: no check pending)
std::uint32_t g_follow_rx_seq = 0;
bool g_follow_rx_seen = false;
unsigned g_follow_parks = 0, g_follow_places = 0, g_follow_releases = 0, g_follow_lost = 0, g_follow_fail = 0, g_follow_lines = 0;
double g_follow_err_max = 0;
std::uint32_t g_synth_req = 0x80000000u;
// cargo_spawn (the guest; needs the follow): her copies made in her sandbox (world_cargo_rules.hpp FollowStep's spawn / unmake)
bool g_spawn_want = false, g_spawn_on = false;
const char* g_spawn_off_why = "";
std::uint16_t g_spawn_before[R::kFollowMax][kSpawnBeforeMax] = {};
unsigned g_spawn_nbefore[R::kFollowMax] = {};
unsigned g_spawn_asked = 0, g_spawn_made = 0, g_spawn_late = 0, g_spawn_refused = 0, g_spawn_unmade = 0, g_spawn_kept = 0, g_spawn_adopted = 0;
// GitHub issue #36 (cargo_give, both games): her drop is a real piece for the host (world_cargo_rules.hpp Gives / GiveDecide).
// The host: his real piece moved to her drop place or made there, TAKE when he picks it up; the guest: her GIVE hello, her
// census names her copies of his pieces, her game deletes her piece on a TAKE.
bool g_give_want = false, g_give_on = false;
const char* g_give_off_why = "";
R::Gives g_gives;                                         // host
std::uint16_t g_give_before[R::kGiveMax][kSpawnBeforeMax] = {};
unsigned g_give_nbefore[R::kGiveMax] = {};
double g_give_hello_rx = -1e18, g_give_hello_tx = -1e18;  // host: her newest hello; guest: her newest sent
bool g_give_peer = false;                                 // host: her hello is fresh (she takes TAKE)
std::uint32_t g_give_take_seq = 0;
unsigned g_give_made = 0, g_give_moved = 0, g_give_again = 0, g_give_taken = 0, g_give_unmade = 0, g_give_left = 0, g_give_ended = 0, g_give_fail = 0,
         g_give_takes = 0, g_give_answers = 0, g_give_lines = 0, g_give_reset_unmade = 0;
// Review fixes (round 12): the pieces of hers a piece was made for (never twice), her world serial (a load of hers seen across a
// link drop), the made pieces kept in his world when her world was loaded again.
R::GivenSet g_given;  // host
std::uint32_t g_give_her_world = 0;
bool g_give_her_world_known = false;
unsigned g_give_kept_world = 0;
unsigned g_take_rx = 0, g_take_deleted = 0, g_take_proxy = 0, g_take_gone = 0, g_take_refused = 0, g_take_failed = 0;  // guest
struct TakeSeen {
    std::uint32_t id = 0;
    R::TakeResult r = R::TakeResult::failed;
};
TakeSeen g_take_seen[16];  // guest: the TAKEs answered (a resend gets the same answer, nothing deleted twice)
unsigned g_take_seen_next = 0;
struct GiveNoted {
    std::uint16_t idx = 0;
    std::uint32_t code = 0;
    R::GiveWhy why = R::GiveWhy::ok;
};
GiveNoted g_give_noted[32];  // host: her pieces whose "no real piece" reason was logged (once each)
unsigned g_give_noted_next = 0;
// Round 50 (r14, Discord "Guest picking up Lost Cargo is not synced on world pickup"; lost_take, both games, lost_take_rules.hpp):
// her pick-up of her copy of a piece both worlds have HOLDS his piece for her: hidden where it lies, his pick-up of it refused
// by the game's can-move check (the host's detour on 0x142CD2390, mule_theft's checked site), nothing deleted; her drop moves
// it there (#36's moved piece from then on). The guest logs the host's answer and her piece's order key (+0xB0) before, at
// the answer and 5 s after her pick-up (a dynamic lost-cargo mission would give it one in her sandbox).
namespace L = lostrules;
bool g_lt_want = false, g_lt_on = false, g_lt_guard = false;
const char* g_lt_off_why = "off (lost_take=0)";
L::Holds g_holds;                                          // host
std::atomic<std::uintptr_t> g_lt_addr[L::kHoldMax] = {};   // host: the held pieces' addresses (the detour's list test)
std::atomic<unsigned> g_lt_n{0}, g_lt_refusals{0}, g_lt_detour_faults{0};
std::atomic<std::uint32_t> g_lt_last_code{0};
unsigned g_lt_held = 0, g_lt_moved = 0, g_lt_shown = 0, g_lt_took = 0, g_lt_not_his = 0, g_lt_refused = 0, g_lt_far = 0, g_lt_lines = 0;
unsigned g_lt_refusals_logged = 0;
double g_lt_refusal_log_ms = -1e18;  // the next refusal summary (the game asks its can-move check every frame for a piece near Sam)
std::uint32_t g_lt_take_seq = 0;
struct LtOrder {  // guest: her ground pieces' order keys (the census' read), and the 5 s re-reads after a held answer
    std::uint16_t idx = 0;
    std::uint32_t code = 0;
    std::uint64_t mission = 0;
    double due_ms = -1;  // the re-read time (< 0: none)
    bool used = false;
};
LtOrder g_lt_ground[64];
unsigned g_lt_ground_next = 0;
LtOrder g_lt_due[8];
unsigned g_lt_rx = 0, g_lt_gained = 0;
// round 50 (r14, guest_state.cpp's holds-aware pack): her pieces the host answered "held" for (her slot, NameCode); counted while
// that slot still holds that piece taken (HeldForHer)
struct LtMine {
    int idx = -1;
    std::uint32_t code = 0;
};
LtMine g_lt_mine[16];
unsigned g_lt_mine_next = 0;

struct Pending {
    std::uint32_t id = 0;
    std::uint16_t sid = 0;
    std::uint32_t code = 0;
    float pos[3] = {};
    double sent_ms = 0;
    unsigned tries = 0;
};
Pending g_pending[4];
// Round 43 review fix: her request ids carry a per-process nonce (bits 16..30) above a counter, so a rejoin's ids never match
// the previous session's answers in the host's cache (an older host keys them on the id alone).
std::uint32_t g_req_nonce = 0, g_req_count = 0;
R::AnsweredIds g_answered;  // guest: the requests the host answered (a second answer to one is ignored)

// counters
unsigned g_reads = 0, g_sent = 0, g_rx_census = 0, g_rx_bad = 0, g_rx_req = 0, g_rx_ans = 0, g_props_made = 0, g_props_failed = 0, g_props_removed = 0,
         g_requests = 0, g_granted = 0, g_refused = 0, g_revokes = 0, g_host_pickups = 0, g_send_fail = 0, g_lines = 0;
double g_place_err_max = 0;

std::uintptr_t B(std::uintptr_t rva) { return mem::Base() + rva; }
const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
const char* Partner() { return g_role == 1 ? "the guest" : "the host"; }
void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    if (!msg || !cap) return;
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
}
const char* ModelText(std::uint8_t m) { return m < R::kDrawModels ? cargorules::ModelName(m) : "no model"; }

bool CheckSites() {
    const std::uintptr_t b = mem::Base();
    if (!b) return g_off_why = "no ds.exe image", false;
    for (const Site& s : kSites)
        if (!mem::CodeMatches(b + s.rva, s.sig)) {
            Log("[wcargo] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(0x140000000ull + s.rva));
            return g_off_why = "a byte check failed", false;
        }
    if (mem::RipTarget(b + 0x2CD1380 + 6, 3, 7) != b + kMgrGlobal) {
        Log("[wcargo] byte check FAILED: the baggage manager global (AddBaggageToTemporaryList)");
        return g_off_why = "a byte check failed", false;
    }
    g_where_ok = mem::CodeMatches(b + kSlotCarrierSite, kSlotCarrierSig);
    if (!g_where_ok)
        Log("[wcargo] the slot removal 0x142CA050D (a slot's +0 carrier type, +0x28 carrier) does not match: the live read of his piece reads no carrier "
            "(held: on his Sam; never in his shared vehicle)");
    g_life_ok = mem::CodeMatches(b + kLifeGetter, kLifeSig);
    if (!g_life_ok) Log("[wcargo] the contents-life getter 0x142CD1FE0 does not match: no condition is sent (unknown)");
    return true;
}

// Issue #31: the follow's game functions (the guest with cargo_follow=1). A mismatch: the follow off, logged; the rest stays.
bool CheckFollowSites() {
    const std::uintptr_t b = mem::Base();
    if (!b) return g_follow_off_why = "no ds.exe image", false;
    if (!mem::CodeMatches(b + kSetXf, kSetXfSig)) {
        Log("[wcargo] byte check FAILED: the baggage transform setter 0x142CB2E00 (+0x208 bit 0x100, +0x38 place, +0x50 rotation): the follow is off");
        return g_follow_off_why = "a byte check failed (the baggage transform setter)", false;
    }
    if (!mem::CodeMatches(b + kBagEntity, kBagEntitySig) || !mem::CodeMatches(b + kBagEntityTable, kBagEntityTableSig) ||
        mem::RipTarget(b + kBagEntity + 0xB, 3, 7) != b + kMgrGlobal) {
        Log("[wcargo] byte check FAILED: the piece's entity 0x142C55090 ([mgr +0x46D198][+0xD8]): the follow is off");
        return g_follow_off_why = "a byte check failed (the piece's entity)", false;
    }
    return true;
}

// cargo_spawn: the game's CreateBaggage export (the guest with cargo_spawn=1 and the follow on). A mismatch: the spawn off, logged.
bool CheckSpawnSites() {
    const std::uintptr_t b = mem::Base();
    if (!b) return g_spawn_off_why = "no ds.exe image", false;
    const bool thunk = mem::CodeMatches(b + kCreateThunk, kCreateThunkSig) && mem::RipTarget(b + kCreateThunk, 1, 5) == b + kCreateBody;
    const bool body = mem::CodeMatches(b + kCreateBody, kCreateBodySig) && mem::RipTarget(b + kCreateBody + 0xA5, 3, 7) == b + kMgrGlobal &&
                      mem::RipTarget(b + kCreateBody + 0xBB, 1, 5) == b + kReqPush;
    const bool push = mem::CodeMatches(b + kReqPush, kReqPushSig) && mem::CodeMatches(b + kReqType4, kReqType4Sig);
    if (!thunk || !body || !push) {
        Log("[wcargo] byte check FAILED: the game's CreateBaggage (%s): the made copies (cargo_spawn) are off",
            !thunk ? "its export thunk 0x142CD1450 -> 0x142CD6B20" : !body ? "its body 0x142CD6B20 (type 4, the manager global, the push)" : "the request push 0x142C2A9C0 / the type-4 read 0x142C955F0");
        return g_spawn_off_why = "a byte check failed (the game's CreateBaggage)", false;
    }
    return true;
}

bool LocalSam(float out[3]) {
    game::Entity* e = nullptr;
    WorldTransform t{};
    if (!game::TryGetLocalPlayer(&e) || !e || !game::TryGetTransform(e, &t)) return false;
    out[0] = static_cast<float>(t.pos.x), out[1] = static_cast<float>(t.pos.y), out[2] = static_cast<float>(t.pos.z);
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}

// A list item that is a DSGameBaggageListItem (its vtable's verdict cached).
bool ListItemOk(std::uintptr_t li) {
    static std::uintptr_t ok_vt[8] = {}, bad_vt[8] = {};
    static unsigned n_ok = 0, n_bad = 0;
    const std::uintptr_t vt = li ? mem::Q(li) : 0;
    if (!vt) return false;
    for (unsigned i = 0; i < n_ok; ++i)
        if (ok_vt[i] == vt) return true;
    for (unsigned i = 0; i < n_bad; ++i)
        if (bad_vt[i] == vt) return false;
    const char* n = partner::TypeName(reinterpret_cast<const void*>(li));
    const bool ok = n && std::strcmp(n, "DSGameBaggageListItem") == 0;
    if (ok && n_ok < 8) ok_vt[n_ok++] = vt;
    else if (!ok && n_bad < 8) bad_vt[n_bad++] = vt;
    return ok;
}

// ---------------------------------------------------------------- the census of this world
struct Near {
    R::Seen s;
    std::uintptr_t bag = 0;
    double pos[3] = {};
    float rot[3][3] = {};
    std::uint8_t use = 0;
    std::uint64_t mission = 0;
};
Near g_near[kLocalMax];

// Reads every piece in use: those lying near this Sam (ground) and those on this Sam. Fault-free reads only.
unsigned ReadNear(const float sam[3], unsigned* in_use) {
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    if (!mgr) return 0;
    constexpr unsigned kChunk = 256;
    static std::uint8_t buf[kChunk * kStride];
    unsigned n = 0, used = 0;
    const double lim = R::kDrawM + R::kTwinM + 5;
    for (unsigned base = 0; base < kBagMax; base += kChunk) {
        const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
        if (!mem::Read(mgr + kArray + kStride * base, buf, kStride * cnt)) continue;
        for (unsigned j = 0; j < cnt; ++j) {
            const std::uint8_t* b = buf + kStride * j;
            const std::uint8_t t = b[kUse];
            if (!t) continue;
            ++used;
            if (g_skip_fn && g_skip_fn(static_cast<std::uint16_t>(base + j))) continue;  // G71: in a shared vehicle (vehicle_cargo's census)
            double p[3];
            std::memcpy(p, b + kPos, sizeof(p));
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) continue;
            const double dx = p[0] - sam[0], dy = p[1] - sam[1], dz = p[2] - sam[2];
            const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d > lim) continue;
            std::int32_t eidx = -1;
            std::uint64_t holder = 0;
            std::memcpy(&eidx, b + kEntity, 4);
            std::memcpy(&holder, b + kHolder, 8);
            const std::uint8_t held = b[kHeld];
            // Round 43 (G67): a piece a delivery took (+0x204 bit 0x80, the game's delivered flag) is the game's now, not cargo.
            std::uint32_t bflags = 0;
            std::memcpy(&bflags, b + kBagFlags, 4);
            if (bflags & kBagDelivered) continue;
            const bool ground = !holder && held != 1 && eidx >= 0 && (static_cast<std::uint8_t>(t - 1) < 8 || t > 10);
            const bool on_sam = held == 1 && d <= R::kOnSamM;
            if (!ground && !on_sam) continue;
            std::uintptr_t li = 0;
            std::memcpy(&li, b + kItem, 8);
            if (!ListItemOk(li)) continue;
            std::uint32_t code = 0;
            if (!mem::Rd(li + kLiCode, code)) continue;
            if (g_follow_on && g_follows.Parked(static_cast<int>(base + j), code)) continue;  // issue #31: her hidden copy (the host carries his)
            if (n >= kLocalMax) continue;
            Near& x = g_near[n++];
            x = Near{};
            x.s.idx = static_cast<std::uint16_t>(base + j), x.s.code = code, x.s.ground = ground, x.s.on_sam = on_sam, x.s.dist = d;
            x.bag = mgr + kArray + kStride * (base + j);
            std::memcpy(x.pos, p, sizeof(p));
            std::memcpy(x.rot, b + kRot, sizeof(x.rot));
            x.use = t;
            std::memcpy(&x.mission, b + kMission, 8);
        }
    }
    if (in_use) *in_use = used;
    return n;
}

// Fills one census piece from a near piece (the list item's fields read now).
void FillPiece(const Near& x, std::uint8_t flags, R::Piece& p) {
    p = R::Piece{};
    p.idx = x.s.idx, p.code = x.s.code, p.flags = flags;
    p.pos[0] = static_cast<float>(x.pos[0]), p.pos[1] = static_cast<float>(x.pos[1]), p.pos[2] = static_cast<float>(x.pos[2]);
    R::QuatFromRows(x.rot, p.q);
    p.use = x.use;
    if (x.mission) p.flags |= R::kOrder, p.order = static_cast<std::uint16_t>(x.mission & 0xFFFF);
    const std::uint8_t m = gear::CargoModelOf(x.bag);
    p.model = m < R::kDrawModels ? m : R::kModelNone;
    const std::uintptr_t li = mem::Q(x.bag + kItem);
    std::uint8_t lf[4] = {};
    if (li && mem::Read(li + kLiCase, lf, sizeof(lf))) p.kase = lf[0], p.vol = lf[3];
    if (g_life_ok && li) {
        float life = 0;
        std::uint32_t dur = 0;
        if (mem::Rd(x.bag + kLife, life) && mem::Rd(li + kLiLifeDur, dur)) p.life = cargorules::CondByte(life, dur);
    }
}

// This world's census now (pieces + the memo), into g_local_census; the local list for the twin checks.
bool BuildCensus(double now, unsigned* in_use) {
    if (!LocalSam(g_sam)) return g_have_sam = false, false;
    g_have_sam = true;
    const unsigned n = ReadNear(g_sam, in_use);
    static R::Seen seen[kLocalMax];
    for (unsigned i = 0; i < n; ++i) seen[i] = g_near[i].s;
    unsigned pick[R::kMaxPieces];
    std::uint8_t fl[R::kMaxPieces];
    double radius = 0;
    bool complete = false;
    const unsigned k = R::PickCensus(seen, n, g_memo, pick, fl, &radius, &complete);
    R::Census& c = g_local_census;
    c = R::Census{};
    c.flags = static_cast<std::uint8_t>((g_role == 1 ? R::kFromHost : 0) | (complete ? R::kComplete : 0));
    c.sender_ms = static_cast<std::uint32_t>(now);
    c.world = coop::LocalWorldSerial();
    std::memcpy(c.sam, g_sam, sizeof(c.sam));
    c.radius = static_cast<float>(radius);
    c.n = static_cast<std::uint8_t>(k);
    for (unsigned j = 0; j < k; ++j) {
        FillPiece(g_near[pick[j]], fl[j], c.p[j]);
        if (g_role == 2 && g_proxy_sid_fn) c.p[j].sid = g_proxy_sid_fn(c.p[j].idx, c.p[j].code);  // round 43 (G69): her proxy names his piece
        // GitHub issue #36 (cargo_give): her copy of one of his pieces that she took (it followed his piece, or was made for it)
        // names his piece too: when she puts it down, the host moves HIS piece there (never a second one made)
        if (g_role == 2 && g_give_on && !c.p[j].sid)
            for (const R::Follow& f : g_follows.f)
                if (f.used && f.sid && f.her_idx == c.p[j].idx && f.code == c.p[j].code && (f.st == R::FollowSt::hers || f.st == R::FollowSt::placed)) {
                    c.p[j].sid = f.sid;
                    break;
                }
    }
    // round 50 (r14, lost_take): her ground pieces' order keys (+0xB0), for the before / after check of her pick-up
    if (g_role == 2 && g_lt_on)
        for (unsigned i = 0; i < n; ++i) {
            if (!g_near[i].s.ground) continue;
            LtOrder* slot = nullptr;
            for (LtOrder& o : g_lt_ground)
                if (o.used && o.idx == g_near[i].s.idx && o.code == g_near[i].s.code) slot = &o;
            if (!slot) slot = &g_lt_ground[g_lt_ground_next++ % 64];
            slot->used = true, slot->idx = g_near[i].s.idx, slot->code = g_near[i].s.code, slot->mission = g_near[i].mission;
        }
    // every ground piece near (for the twin checks against the partner's pieces)
    g_n_local = 0;
    for (unsigned i = 0; i < n && g_n_local < kLocalMax; ++i) {
        if (!g_near[i].s.ground) continue;
        R::Piece& p = g_local[g_n_local++];
        p = R::Piece{};
        p.idx = g_near[i].s.idx, p.code = g_near[i].s.code;
        for (int a = 0; a < 3; ++a) p.pos[a] = static_cast<float>(g_near[i].pos[a]);
    }
    ++g_reads;
    return true;
}

// ---------------------------------------------------------------- sending
bool Send(const std::uint8_t* b, std::size_t n, const char* what) {
    if (!n || !link::SendCombat(b, n)) {
        ++g_send_fail;
        if (g_send_fail <= 5) Log("[wcargo] %s: a %s was NOT sent (%s)", RoleName(), what, n ? "the link refused it" : "it did not encode");
        return false;
    }
    return true;
}
void SendAnswer(const R::Answer& a) {
    std::uint8_t b[R::kAnswerSize];
    Send(b, R::EncodeAnswer(a, b, sizeof(b)), "BAG1 answer");
}

void GiveOnHostPick(std::uint16_t sid, std::uint32_t code);
void LogEvents(const R::Events& ev) {
    for (unsigned i = 0; i < ev.n; ++i) {
        const R::Event& e = ev.e[i];
        const char* w = e.world == R::kHostW ? "the host's world" : "the guest's world";
        switch (e.kind) {
            case R::Event::added: Log("[wcargo] host: table: piece sid %u (NameCode 0x%08X) added from %s", e.sid, e.code, w); break;
            case R::Event::twin: Log("[wcargo] host: table: piece sid %u (NameCode 0x%08X) lies in both worlds (matched by NameCode and place)", e.sid, e.code); break;
            case R::Event::picked_host:
                ++g_host_pickups;
                Log("[wcargo] host: table: piece sid %u (NameCode 0x%08X) picked up by the host: owner the host", e.sid, e.code);
                if (g_role == 1 && g_give_on) GiveOnHostPick(e.sid, e.code);  // GitHub issue #36: her copy of it goes
                break;
            case R::Event::gone_world: Log("[wcargo] host: table: piece sid %u is no longer on the ground in %s", e.sid, w); break;
            case R::Event::removed: Log("[wcargo] host: table: piece sid %u removed (in neither world)", e.sid); break;
            case R::Event::revoke: {
                ++g_revokes;
                Log("[wcargo] host: table: piece sid %u: the guest's grant is revoked (%s)", e.sid,
                    e.world == R::kHostW ? "the host picked it up: exactly one owner, the one who holds it" : "her world or the link went");
                R::Answer a;
                a.verdict = R::Verdict::revoked, a.owner = R::Owner::none, a.req = 0, a.sid = e.sid, a.code = e.code;
                if (const R::Entry* x = g_table.Find(e.sid)) a.owner = x->owner;
                if (g_peer) SendAnswer(a);
                break;
            }
            case R::Event::world_reset: Log("[wcargo] host: table: %s was loaded again: its pieces' slots start over", w); break;
            case R::Event::her_copy_taken:  // her copy of a piece in both worlds, picked up in her sandbox: answered by HerCopyClaims
                Log("[wcargo] host: table: the guest picked up her copy of piece sid %u in her world: a pick-up request", e.sid);
                break;
        }
    }
    if (ev.lost) Log("[wcargo] host: table: %u more event(s) not logged", ev.lost);
}

int HostHeldNow(std::uint16_t sid);
R::Answer HostClaim(const R::Request& r);

bool LostTryHold(std::uint16_t sid, std::uint32_t code);
void HerCopyClaims(const R::Events& ev) {
    for (unsigned i = 0; i < ev.n; ++i) {
        if (ev.e[i].kind != R::Event::her_copy_taken) continue;
        // round 50 (r14, lost_take): his piece of a piece both worlds have, held (hidden) for her: no claim, no refusal line
        if (g_lt_on && g_role == 1 && LostTryHold(ev.e[i].sid, ev.e[i].code)) continue;
        // GitHub issue #36: she took back her own piece that has a real piece of his at its place (made for it, or his moved
        // there): the give steps (a made one goes, a moved one stays his); no claim, no refusal line on her screen
        if (g_give_on) {
            const R::Entry* x = g_table.Find(ev.e[i].sid);
            if (x && x->idx[R::kHostW] >= 0 && g_gives.ByHost(x->idx[R::kHostW], ev.e[i].code)) continue;
        }
        R::Request r;
        r.kind = R::ReqKind::her_copy, r.id = g_synth_req++, r.sid = ev.e[i].sid, r.code = ev.e[i].code;
        const R::Answer a = HostClaim(r);
        if (g_peer) SendAnswer(a);
    }
}

void CensusTick(double now) {
    unsigned in_use = 0;
    if (!BuildCensus(now, &in_use)) return;
    R::Census& c = g_local_census;
    if (g_role == 1) {  // the host's table learns his world first, then his census carries its session ids and owners
        R::Events ev;
        g_table.Merge(R::kHostW, c.p, c.n, c.world, c.sam, c.radius, &ev);
        LogEvents(ev);
        HerCopyClaims(ev);
        for (unsigned i = 0; i < c.n; ++i) {
            R::Entry* x = g_table.BySlot(R::kHostW, c.p[i].idx, c.p[i].code);
            if (!x) continue;
            c.p[i].sid = x->sid;
            if (x->owner == R::Owner::host) c.p[i].flags |= R::kOwnHost;
            if (x->owner == R::Owner::guest) c.p[i].flags |= R::kOwnGuest;
        }
        // round 50 (r14, lost_take): a piece held for her is hidden in his world: never in the census she draws props from
        if (g_lt_on && g_holds.Count()) {
            unsigned k = 0;
            for (unsigned i = 0; i < c.n; ++i)
                if (!g_holds.BySlot(c.p[i].idx)) c.p[k++] = c.p[i];
            c.n = static_cast<std::uint8_t>(k);
        }
    }
    if (!g_peer) return;
    const bool changed = !g_have_sent || R::CensusMoved(g_last_sent, c);
    if (!R::SendDue(changed, g_last_send, now)) return;
    c.seq = ++g_seq;
    std::uint8_t b[R::kMaxSize];
    if (!Send(b, R::EncodeCensus(c, b, sizeof(b)), "BAG1 census")) return;
    g_last_sent = c, g_have_sent = true, g_last_send = now;
    ++g_sent;
    if (changed && g_lines < 200) {
        ++g_lines;
        Log("[wcargo] %s: census #%u sent: %u piece(s) on the ground within %.0f m of this Sam%s (%u in use in this world)", RoleName(), c.seq, c.n,
            static_cast<double>(c.radius), (c.flags & R::kComplete) ? ", complete" : "", in_use);
        for (unsigned i = 0; i < c.n && i < 8; ++i) {
            const R::Piece& p = c.p[i];
            Log("[wcargo] %s:   piece #%u NameCode 0x%08X sid %u, %s (case %u), at (%.2f, %.2f, %.2f), %.1f m from this Sam%s%s%s%s", RoleName(), p.idx, p.code, p.sid,
                ModelText(p.model), p.kase, static_cast<double>(p.pos[0]), static_cast<double>(p.pos[1]), static_cast<double>(p.pos[2]), R::Dist(p.pos, c.sam),
                (p.flags & R::kHeld) ? ", now on this Sam (picked up)" : "", (p.flags & R::kFromSam) ? ", dropped by this player" : "",
                (p.flags & R::kOrder) ? ", order cargo" : "", (p.flags & R::kOwnGuest) ? ", granted to the guest" : "");
        }
    }
}

// ---------------------------------------------------------------- the host: requests
// Round 43 review fix: where his piece at slot idx (NameCode code) is, read NOW (held, its holder slot's carrier and that
// carrier's type; Sam's carrier wins), never from the 1 Hz census (vehicle_cargo's bitmap is only a hint, logged when it
// disagrees). Fault-free reads only.
R::Where LiveWhereAt(int idx, std::uint32_t code) {
    if (idx < 0 || static_cast<unsigned>(idx) >= kBagMax) return R::Where::unknown;
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    if (!mgr) return R::Where::unknown;
    const std::uintptr_t bag = mgr + kArray + kStride * static_cast<unsigned>(idx);
    std::uint8_t b[kEntity + 4];
    if (!mem::Read(bag, b, sizeof(b))) return R::Where::unknown;
    R::WhereIn in;
    const std::uint8_t use = b[kUse];
    std::uintptr_t li = 0, holder = 0;
    std::memcpy(&li, b + kItem, 8);
    std::memcpy(&holder, b + kHolder, 8);
    std::uint32_t k = 0;
    in.read = use && ListItemOk(li) && mem::Rd(li + kLiCode, k) && k == code;
    in.valid_state = use && (static_cast<std::uint8_t>(use - 1) < 8 || use > 10);
    in.held = b[kHeld];
    in.has_holder = holder != 0;
    std::int32_t ent = -1;
    std::memcpy(&ent, b + kEntity, 4);
    in.has_entity = ent >= 0;
    if (holder && g_where_ok) {
        std::uintptr_t car = 0;
        in.holder_read = mem::Rd(holder + kSlotCarrierType, in.carrier_type) && mem::Rd(holder + kSlotCarrier, car) && car;
        in.carrier_shared = in.holder_read && in.carrier_type != R::kCarrierSam && g_car_fn && g_car_fn(car);
        std::uint8_t slot_type = 0;  // round 50 (r14): the slot's +1 slot type (store_guard.cpp's read of the menu's slots)
        in.seat_pack = in.carrier_shared && g_seat_fn && mem::Rd(holder + 1, slot_type) && g_seat_fn(slot_type);
    }
    return R::WhereOf(in);
}

int HostHeldNow(std::uint16_t sid) {
    const R::Entry* x = g_table.Find(sid);
    if (!x || x->idx[R::kHostW] < 0) return -1;
    const int idx = x->idx[R::kHostW];
    const R::Where w = LiveWhereAt(idx, x->code);
    const bool hint = g_skip_fn && g_skip_fn(static_cast<std::uint16_t>(idx));  // vehicle_cargo's last census: only a hint
    if (hint != (w == R::Where::shared_vehicle) && w != R::Where::unknown)
        Log("[wcargo] host: piece sid %u (slot #%d): the last census had it %sin his shared vehicle; read now: %s (the live read decides)", sid, idx, hint ? "" : "not ",
            R::WhereText(w));
    return R::HeldNowOf(w);
}

R::Answer HostClaim(const R::Request& r) {
    ++g_requests;
    // which entry the claim names (by sid, else NameCode and place), for the live read and the grant handler
    std::uint16_t sid = r.sid;
    if (!g_table.Find(sid) || g_table.Find(sid)->code != r.code) {
        sid = 0;
        double bd = R::kTwinM;
        for (const R::Entry& y : g_table.e)
            if (y.used && y.code == r.code && R::Dist(y.pos, r.pos) <= bd) bd = R::Dist(y.pos, r.pos), sid = y.sid;
    }
    const int held_now = sid ? HostHeldNow(sid) : -1;
    bool possible = g_test_grant;
    const R::Entry* x = sid ? g_table.Find(sid) : nullptr;
    if (!possible && g_grant_fn && x && x->owner == R::Owner::none && x->idx[R::kHostW] >= 0 && held_now != 1) possible = g_grant_fn(*x);
    R::Events ev;
    const R::Answer a = g_table.Claim(r, held_now, possible, &ev, g_link_gen);
    LogEvents(ev);
    if (a.verdict == R::Verdict::granted) ++g_granted;
    else ++g_refused;
    unsigned ho = 0, go = 0, gr = 0;
    g_table.Owners(&ho, &go, &gr);
    Log("[wcargo] host: the guest's %s request #%u for piece sid %u (NameCode 0x%08X): %s; owner %s (the host's piece read now: %s)%s; table owners: %u the host, %u the guest, %u "
        "on the ground",
        r.kind == R::ReqKind::her_copy ? "her-copy" : "pick-up", r.id, a.sid, r.code, R::VerdictText(a.verdict), R::OwnerText(a.owner),
        held_now == 1 ? "on his Sam" : held_now == 0 ? "on the ground" : "not readable", g_test_grant && a.verdict == R::Verdict::granted ? " (test grant: the table only)" : "",
        ho, go, gr);
    return a;
}

// ---------------------------------------------------------------- issue #31: her own copy follows the host's piece (the guest)
std::uintptr_t BagAt(int idx) {
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    if (!mgr || idx < 0 || static_cast<unsigned>(idx) >= kBagMax) return 0;
    return mgr + kArray + kStride * static_cast<unsigned>(idx);
}
// Her copy at slot idx read now (in use with that NameCode; taken: on her Sam or on any holder). Fault-free reads only.
R::HerView HerRead(int idx, std::uint32_t code) {
    R::HerView v;
    const std::uintptr_t bag = BagAt(idx);
    std::uint8_t b[kEntity + 4];
    if (!bag || !mem::Read(bag, b, sizeof(b)) || !b[kUse]) return v;
    std::uintptr_t li = 0, holder = 0;
    std::memcpy(&li, b + kItem, 8);
    std::memcpy(&holder, b + kHolder, 8);
    std::uint32_t k = 0;
    if (!ListItemOk(li) || !mem::Rd(li + kLiCode, k) || k != code) return v;
    v.known = true;
    v.taken = b[kHeld] == 1 || holder != 0;
    double p[3];
    std::memcpy(p, b + kPos, sizeof(p));
    for (int a = 0; a < 3; ++a) v.pos[a] = static_cast<float>(p[a]);
    return v;
}
// Her copy of a piece: a piece of that NameCode on the ground (in use, on no holder, not held, not delivered; with or without an
// entity: a piece far from her Sam may have none) within kTwinM of the place his piece first lay, not already another follow's,
// and never on her Sam this session (her census memo: her own cargo is never taken over; R::PickHerCopy decides).
void FollowLog(const char* fmt, ...);
int SearchHer(std::uint32_t code, const float origin[3]) {
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    if (!mgr) return -1;
    constexpr unsigned kChunk = 256;
    static std::uint8_t buf[kChunk * kStride];
    constexpr unsigned kCandMax = 32;
    R::HerCand cand[kCandMax];
    unsigned nc = 0;
    for (unsigned base = 0; base < kBagMax; base += kChunk) {
        const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
        if (!mem::Read(mgr + kArray + kStride * base, buf, kStride * cnt)) continue;
        for (unsigned j = 0; j < cnt; ++j) {
            const std::uint8_t* b = buf + kStride * j;
            const std::uint8_t t = b[kUse];
            if (!t || !(static_cast<std::uint8_t>(t - 1) < 8 || t > 10) || b[kHeld] == 1) continue;
            std::uint64_t holder = 0;
            std::uint32_t bflags = 0;
            std::memcpy(&holder, b + kHolder, 8);
            std::memcpy(&bflags, b + kBagFlags, 4);
            if (holder || (bflags & kBagDelivered)) continue;
            double p[3];
            std::memcpy(p, b + kPos, sizeof(p));
            const float pf[3] = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
            if (!R::Finite3(pf)) continue;
            if (R::Dist(pf, origin) > R::kTwinM) continue;
            std::uintptr_t li = 0;
            std::memcpy(&li, b + kItem, 8);
            std::uint32_t k = 0;
            if (!ListItemOk(li) || !mem::Rd(li + kLiCode, k) || k != code) continue;
            if (nc >= kCandMax) continue;
            R::HerCand& c = cand[nc++];
            c.idx = static_cast<int>(base + j), c.code = k, c.lying = true;
            c.hers = g_memo.WasOnSam(static_cast<std::uint16_t>(base + j), k);
            std::memcpy(c.pos, pf, sizeof(c.pos));
        }
    }
    const int best = R::PickHerCopy(cand, nc, code, origin, g_follows);
    unsigned own = 0;
    for (unsigned i = 0; i < nc; ++i) own += cand[i].hers ? 1u : 0u;
    if (own) FollowLog("%u piece(s) of hers with NameCode 0x%08X lie at the place the host's first lay: she had them on her Sam this session, never taken over", own, code);
    return best;
}
// The pieces of that NameCode lying (no holder, not held) within kTwinM of `at` in her world now (world_cargo 4's proof that the
// place his piece first lay is empty in her world after her copy followed it).
unsigned CountAt(std::uint32_t code, const float at[3]) {
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    if (!mgr) return 0;
    unsigned n = 0;
    for (unsigned i = 0; i < kBagMax; ++i) {
        const std::uintptr_t bag = mgr + kArray + kStride * i;
        std::uint8_t use = 0, held = 0;
        std::uint64_t holder = 0;
        double p[3];
        if (!mem::Rd(bag + kUse, use) || !use || !mem::Rd(bag + kHeld, held) || held == 1 || !mem::Rd(bag + kHolder, holder) || holder ||
            !mem::Read(bag + kPos, p, sizeof(p)))
            continue;
        const float pf[3] = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
        if (!R::Finite3(pf) || R::Dist(pf, at) > R::kTwinM) continue;
        std::uintptr_t li = 0;
        std::uint32_t k = 0;
        if (mem::Rd(bag + kItem, li) && ListItemOk(li) && mem::Rd(li + kLiCode, k) && k == code) ++n;
    }
    return n;
}
// The piece's entity (the game's own getter; null: none now, a piece far away may have none).
game::Entity* BagEntity(int idx) {
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    const std::uintptr_t bag = BagAt(idx);
    if (!mgr || !bag) return nullptr;
    std::int32_t eidx = -1;
    if (!mem::Rd(bag + kEntity, eidx) || eidx < 0) return nullptr;
    return reinterpret_cast<game::Entity* (*)(std::uintptr_t, std::uintptr_t)>(B(kBagEntity))(mgr, bag);
}
void FollowLog(const char* fmt, ...) {
    if (g_follow_lines >= 300) return;
    ++g_follow_lines;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    Log("[wcargo] guest: follow: %s", line);
}
// Hide / show her copy's entity (the game's Entity SetVisible). A copy with no entity now: nothing to hide (hidden when it gets one).
void FollowHide(unsigned k, int idx, double now) {
    g_follow_hide_ms[k] = now + kFollowHideEveryMs;
    game::Entity* e = BagEntity(idx);
    if (!e) return;
    gate::ScopeMirroring m;
    if (partner::SetVisible(e, false)) g_follow_hidden[k] = e;
}
void FollowShow(unsigned k, int idx) {
    game::Entity* e = BagEntity(idx);
    if (e) {
        gate::ScopeMirroring m;
        partner::SetVisible(e, true);
    }
    g_follow_hidden[k] = nullptr;
}
// Her copy put at his piece's place: the game's own baggage transform setter (the place, the rotation, the entity). Her sandbox
// only; inside ScopeMirroring (no online call). False: refused (the piece's +0x208 bit 0x100) or the slot is not hers any more.
bool FollowPlace(int idx, std::uint32_t code, const R::Piece& p, const char** why) {
    const std::uintptr_t bag = BagAt(idx);
    std::uint32_t fl = 0;
    if (!bag || !HerRead(idx, code).known) return *why = "her copy's slot is not that piece any more", false;
    if (!mem::Rd(bag + kBagXfFlags, fl)) return *why = "her copy's flags could not be read", false;
    if (fl & kBagXfLocked) return *why = "her copy is locked by the game (+0x208 bit 0x100)", false;
    WorldTransform t{};
    t.pos.x = p.pos[0], t.pos.y = p.pos[1], t.pos.z = p.pos[2];
    R::RowsFromQuat(p.q, t.rot.m);
    {
        gate::ScopeMirroring m;
        reinterpret_cast<void (*)(std::uintptr_t, const WorldTransform*, std::uint8_t)>(B(kSetXf))(bag, &t, 1);
    }
    double back[3] = {};
    if (!mem::Read(bag + kPos, back, sizeof(back))) return *why = "her copy's place could not be read back", false;
    const float bf[3] = {static_cast<float>(back[0]), static_cast<float>(back[1]), static_cast<float>(back[2])};
    if (R::Dist(bf, p.pos) > 0.05) return *why = "her copy's place did not take", false;
    return true;
}

// cargo_spawn: the game's CreateBaggage (the request is consumed by the manager's next update). __try: a fault is reported.
bool CallCreate(std::uint32_t code, const WorldTransform* t) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uint32_t, const WorldTransform*)>(B(kCreateThunk))(code, t);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// This world's pieces of that NameCode in use now (any place), before a make: the new piece is none of them.
void BeforeInto(std::uint16_t* out, unsigned* n, std::uint32_t code) {
    *n = 0;
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    if (!mgr) return;
    constexpr unsigned kChunk = 256;
    static std::uint8_t buf[kChunk * kStride];
    for (unsigned base = 0; base < kBagMax; base += kChunk) {
        const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
        if (!mem::Read(mgr + kArray + kStride * base, buf, kStride * cnt)) continue;
        for (unsigned j = 0; j < cnt && *n < kSpawnBeforeMax; ++j) {
            const std::uint8_t* b = buf + kStride * j;
            if (!b[kUse]) continue;
            std::uintptr_t li = 0;
            std::memcpy(&li, b + kItem, 8);
            std::uint32_t c = 0;
            if (!li || !mem::Rd(li + kLiCode, c) || c != code) continue;
            out[(*n)++] = static_cast<std::uint16_t>(base + j);
        }
    }
}
void SpawnBefore(unsigned k, std::uint32_t code) { BeforeInto(g_spawn_before[k], &g_spawn_nbefore[k], code); }
// A made piece: that NameCode, lying (a valid state, no holder, not held, not delivered) within kTwinM of the place asked, not in
// use with it before the make (`before`), not `taken` (another follow's / give's). -1: not there yet. Fault-free reads only.
int FindNew(const std::uint16_t* before, unsigned nbefore, std::uint32_t code, const float at[3], bool (*taken)(int idx)) {
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    if (!mgr) return -1;
    constexpr unsigned kChunk = 256;
    static std::uint8_t buf[kChunk * kStride];
    int best = -1;
    double bd = R::kTwinM;
    for (unsigned base = 0; base < kBagMax; base += kChunk) {
        const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
        if (!mem::Read(mgr + kArray + kStride * base, buf, kStride * cnt)) continue;
        for (unsigned j = 0; j < cnt; ++j) {
            const std::uint8_t* b = buf + kStride * j;
            const std::uint8_t t = b[kUse];
            if (!t || !(static_cast<std::uint8_t>(t - 1) < 8 || t > 10) || b[kHeld] == 1) continue;
            std::uint64_t holder = 0;
            std::uint32_t bflags = 0;
            std::memcpy(&holder, b + kHolder, 8);
            std::memcpy(&bflags, b + kBagFlags, 4);
            if (holder || (bflags & kBagDelivered)) continue;
            double p[3];
            std::memcpy(p, b + kPos, sizeof(p));
            const float pf[3] = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
            if (!R::Finite3(pf) || R::Dist(pf, at) > bd) continue;
            const int idx = static_cast<int>(base + j);
            bool was = false;
            for (unsigned i = 0; i < nbefore && !was; ++i) was = before[i] == idx;
            if (was || (taken && taken(idx))) continue;
            std::uintptr_t li = 0;
            std::memcpy(&li, b + kItem, 8);
            std::uint32_t c = 0;
            if (!ListItemOk(li) || !mem::Rd(li + kLiCode, c) || c != code) continue;
            bd = R::Dist(pf, at), best = idx;
        }
    }
    return best;
}
// The made piece of a follow (cargo_spawn): no other follow's.
int SpawnFind(unsigned k, std::uint32_t code, const float at[3]) {
    return FindNew(g_spawn_before[k], g_spawn_nbefore[k], code, at, [](int idx) { return g_follows.Bound(idx); });
}
// cargo_spawn: a piece of that NameCode asked at his piece's place in her world (the game's CreateBaggage; her sandbox only, inside
// ScopeMirroring: no online call). False: refused (why).
bool SpawnAsk(unsigned k, const R::Piece& p, const char** why) {
    if (!automation::SavesRedirected()) return *why = "her saves are not redirected (never on a real save)", false;
    if (!mem::Q(B(kMgrGlobal))) return *why = "no baggage manager", false;
    SpawnBefore(k, p.code);
    WorldTransform t{};
    t.pos.x = p.pos[0], t.pos.y = p.pos[1], t.pos.z = p.pos[2];
    R::RowsFromQuat(p.q, t.rot.m);
    bool ok = false;
    {
        gate::ScopeMirroring m;
        ok = CallCreate(p.code, &t);
    }
    if (!ok) return *why = "the CreateBaggage call faulted", false;
    return true;
}
// cargo_spawn: her made copy deleted (the game's DeleteBaggage through cargo_strip's verified path). False: not deleted (why).
// cargo_spawn: the hand-over gave her his piece `sid` as a proxy of its own (a request granted, not her copy at `not_slot`): no
// made copy of it beside the proxy in her world (it would be two of his piece there)
bool ProxyOfSid(std::uint16_t sid, int not_slot) {
    if (!sid) return false;
    handover::ProxyView v[handrules::kMaxProxies];
    const unsigned n = handover::ProxiesNow(v, handrules::kMaxProxies);
    for (unsigned i = 0; i < n && i < handrules::kMaxProxies; ++i)
        if (v[i].sid == sid && v[i].slot != not_slot) return true;
    return false;
}

bool SpawnDelete(int idx, std::uint32_t code, const char** why) {
    if (idx < 0) return *why = "no slot", false;
    gate::ScopeMirroring m;
    return cargostrip::ProxyDelete(static_cast<std::uint32_t>(idx), code, why);
}

// One pass over the follows (the 250 ms tick): the host's census learnt, each follow stepped and its action carried out.
void FollowTick(double now) {
    if (!g_follow_on) return;
    const bool fresh = g_have_rx && now - g_rx_ms < kStaleMs;
    if (fresh && (!g_follow_rx_seen || g_rx.seq != g_follow_rx_seq)) {
        g_follow_rx_seen = true, g_follow_rx_seq = g_rx.seq;
        const unsigned added = g_follows.Learn(g_rx.p, g_rx.n, now, g_spawn_on);
        if (added && g_follow_lines < 60)
            FollowLog("%u piece(s) of the host's on the ground seen for the first time: the places they lie remembered", added);
    }
    for (unsigned k = 0; k < R::kFollowMax; ++k) {
        R::Follow& f = g_follows.f[k];
        if (!f.used) continue;
        const R::Piece* p = nullptr;
        if (fresh)
            for (unsigned i = 0; i < g_rx.n; ++i)
                if (g_rx.p[i].idx == f.host_idx && g_rx.p[i].code == f.code) p = &g_rx.p[i];
        // cargo_spawn: a made piece is looked for until it is in her world (or too late: lost again, counted)
        if (f.st == R::FollowSt::making) {
            const int idx = SpawnFind(k, f.code, f.target);
            if (idx >= 0) {
                R::FollowMade(f, idx);
                ++g_spawn_made;
                const R::HerView her = HerRead(idx, f.code);
                g_follow_check_ms[k] = now + 1000;
                FollowLog("her copy of the host's piece #%u NameCode 0x%08X sid %u made in her world at his piece's place (%.2f, %.2f, %.2f): slot #%d at (%.2f, %.2f, "
                          "%.2f), %.0f ms after the ask: a real piece of her world she can pick up (cargo_spawn); no prop of his there",
                          f.host_idx, f.code, f.sid, static_cast<double>(f.target[0]), static_cast<double>(f.target[1]), static_cast<double>(f.target[2]), idx,
                          static_cast<double>(her.pos[0]), static_cast<double>(her.pos[1]), static_cast<double>(her.pos[2]), now - f.make_ms);
            } else if (R::FollowMakeLate(f, now)) {
                R::FollowMakeFailed(f);
                ++g_spawn_late;
                FollowLog("her copy of the host's piece #%u NameCode 0x%08X sid %u was NOT in her world %.0f ms after the ask (%u failed of %u): his piece a prop as before",
                          f.host_idx, f.code, f.sid, now - f.make_ms, f.spawn_fails, R::kSpawnFailMax);
            }
            continue;
        }
        // cargo_spawn: her proxy of his piece (the hand-over, not her copy) is in her world: nothing made for it; a made copy deleted
        if (g_spawn_on && (f.made || f.st == R::FollowSt::lost) && ProxyOfSid(f.sid, f.her_idx)) {
            if (f.made && f.her_idx >= 0 && f.st == R::FollowSt::placed) {
                const char* why = nullptr;
                const int idx = f.her_idx;
                if (SpawnDelete(idx, f.code, &why)) {
                    ++g_spawn_unmade;
                    g_follow_hidden[k] = nullptr, g_follow_check_ms[k] = 0;
                    FollowLog("the host's piece #%u NameCode 0x%08X sid %u is her proxy now (the hand-over): her made copy (slot #%d) deleted from her world with the "
                              "game's DeleteBaggage (one of his piece in her world)",
                              f.host_idx, f.code, f.sid, idx);
                    R::FollowDone(f, R::FollowDo::unmake, true, p);
                } else {
                    FollowLog("the host's piece #%u sid %u is her proxy now: her made copy (slot #%d) could not be deleted yet (%s)", f.host_idx, f.sid, idx,
                              why ? why : "?");
                }
            }
            continue;
        }
        // cargo_spawn: his complete census no longer has his piece although her made copy's place lies well inside it
        const bool his_gone = g_spawn_on && fresh && !p && (g_rx.flags & R::kComplete) && f.made && R::Dist(f.target, g_rx.sam) <= g_rx.radius - R::kGoneMarginM;
        for (int round = 0; round < 2; ++round) {  // a search, then the step it was for
            const R::HerView her = f.her_idx >= 0 ? HerRead(f.her_idx, f.code) : R::HerView{};
            const R::FollowDo d = R::FollowStep(f, p, her, g_spawn_on, his_gone);
            if (d == R::FollowDo::none) break;
            if (d == R::FollowDo::spawn) {  // cargo_spawn: his piece with no copy of hers
                const bool twin = R::LocalTwin(*p, g_local, g_n_local);
                const double dist = g_have_sam ? R::Dist(p->pos, g_sam) : -1.0;
                if (!R::SpawnWanted(f, *p, dist, twin)) break;
                const int there = SearchHer(f.code, p->pos);  // a piece of hers lies there already (no entity now): it is her copy
                if (there >= 0) {
                    R::FollowAdopt(f, there, *p);
                    ++g_spawn_adopted;
                    FollowLog("the host's piece #%u NameCode 0x%08X sid %u lies at (%.2f, %.2f, %.2f) where a piece of hers lies too (slot #%d): it is her copy there", f.host_idx,
                              f.code, f.sid, static_cast<double>(p->pos[0]), static_cast<double>(p->pos[1]), static_cast<double>(p->pos[2]), there);
                    break;
                }
                const char* why = "";
                const bool ok = SpawnAsk(k, *p, &why);
                f.make_ms = now;
                R::FollowDone(f, d, ok, p);
                if (ok) {
                    ++g_spawn_asked;
                    FollowLog("the host's piece #%u NameCode 0x%08X sid %u lies at (%.2f, %.2f, %.2f), %.1f m from her Sam, with no copy in her world (%s): a piece of that "
                              "NameCode asked there in her world (the game's CreateBaggage; her sandbox only)",
                              f.host_idx, f.code, f.sid, static_cast<double>(p->pos[0]), static_cast<double>(p->pos[1]), static_cast<double>(p->pos[2]), dist,
                              f.no_origin ? "he carried it in" : "her copy went or was never there");
                } else {
                    ++g_spawn_refused;
                    FollowLog("the host's piece #%u NameCode 0x%08X sid %u: her copy could NOT be asked: %s (%u failed of %u; his piece a prop as before)", f.host_idx, f.code,
                              f.sid, why, f.spawn_fails, R::kSpawnFailMax);
                }
                break;
            }
            if (d == R::FollowDo::unmake) {  // cargo_spawn: he picked his piece up (or it left his world): her made copy deleted
                const char* why = nullptr;
                const int idx = f.her_idx;
                if (SpawnDelete(idx, f.code, &why)) {
                    ++g_spawn_unmade;
                    g_follow_hidden[k] = nullptr, g_follow_check_ms[k] = 0;
                    FollowLog("%s his piece #%u NameCode 0x%08X sid %u: her made copy (slot #%d) deleted from her world with the game's DeleteBaggage (no hidden piece "
                              "left by her; his next drop makes a new one)",
                              p ? "the host picked up" : "his census no longer has", f.host_idx, f.code, f.sid, idx);
                    R::FollowDone(f, d, true, p);
                } else {  // not deleted: hidden where it lies, as a copy from the save (moved to his next drop)
                    ++g_spawn_kept;
                    FollowHide(k, idx, now);
                    FollowLog("her made copy (slot #%d) of the host's piece #%u sid %u could NOT be deleted (%s): hidden where it lies instead, followed as a copy from the save",
                              idx, f.host_idx, f.sid, why ? why : "?");
                    R::FollowDone(f, R::FollowDo::park, true, p);
                }
                break;
            }
            if (d == R::FollowDo::search) {
                const int idx = SearchHer(f.code, f.origin);
                R::FollowSearched(f, idx);
                if (idx < 0) {
                    ++g_follow_lost;
                    FollowLog("the host's piece #%u NameCode 0x%08X sid %u (first seen at (%.2f, %.2f, %.2f)): no copy of hers lies there (nothing of hers follows: "
                              "his piece stays a prop)",
                              f.host_idx, f.code, f.sid, static_cast<double>(f.origin[0]), static_cast<double>(f.origin[1]), static_cast<double>(f.origin[2]));
                    break;
                }
                FollowLog("the host's piece #%u NameCode 0x%08X sid %u: her copy is slot #%d (where his first lay)", f.host_idx, f.code, f.sid, idx);
                continue;
            }
            const int idx = f.her_idx;
            bool ok = true;
            const char* why = "";
            switch (d) {
                case R::FollowDo::park:
                    FollowHide(k, idx, now);
                    ++g_follow_parks;
                    FollowLog("the host picked up his piece #%u NameCode 0x%08X sid %u: her copy (slot #%d) hidden where it lies (%.2f, %.2f, %.2f), out of her census%s",
                              f.host_idx, f.code, f.sid, idx, static_cast<double>(her.pos[0]), static_cast<double>(her.pos[1]), static_cast<double>(her.pos[2]),
                              g_follow_hidden[k] ? "" : " (no entity now: hidden when it gets one)");
                    break;
                case R::FollowDo::place:
                    ok = FollowPlace(idx, f.code, *p, &why);
                    if (ok) {
                        FollowShow(k, idx);
                        ++g_follow_places;
                        g_follow_check_ms[k] = now + 1000;
                        FollowLog("the host put his piece #%u NameCode 0x%08X sid %u down at (%.2f, %.2f, %.2f): her copy (slot #%d) moved there from (%.2f, %.2f, %.2f) and "
                                  "shown: a real piece of her world she can pick up; no prop of his there",
                                  f.host_idx, f.code, f.sid, static_cast<double>(p->pos[0]), static_cast<double>(p->pos[1]), static_cast<double>(p->pos[2]), idx,
                                  static_cast<double>(her.pos[0]), static_cast<double>(her.pos[1]), static_cast<double>(her.pos[2]));
                    } else {
                        ++g_follow_fail;
                        FollowShow(k, idx);
                        FollowLog("her copy (slot #%d) of the host's piece #%u sid %u could NOT be moved to his piece's place: %s (left where it is, shown; his piece stays a prop)",
                                  idx, f.host_idx, f.sid, why);
                    }
                    break;
                case R::FollowDo::release:
                    FollowShow(k, idx);
                    ++g_follow_releases;
                    FollowLog("she picked up her copy (slot #%d) of the host's piece #%u NameCode 0x%08X sid %u: hers (her sandbox only; his piece stays his, his world unchanged)",
                              idx, f.host_idx, f.code, f.sid);
                    break;
                case R::FollowDo::gone:
                    g_follow_hidden[k] = nullptr;
                    ++g_follow_lost;
                    if (f.st == R::FollowSt::hers)  // cargo_spawn: her taken copy left her world (a revoke deleted her proxy, she delivered it)
                        FollowLog("her taken copy (slot #%d) of the host's piece #%u sid %u is not in her world any more: no copy of hers (cargo_spawn: his next drop makes one)",
                                  idx, f.host_idx, f.sid);
                    else
                        FollowLog("her copy (slot #%d) of the host's piece #%u sid %u is not in her world any more: nothing follows (his piece a prop as before)", idx, f.host_idx,
                                  f.sid);
                    break;
                default: break;
            }
            R::FollowDone(f, d, ok, p);
            break;
        }
        // a parked copy: hidden again now and then (the game may stream a new entity in)
        if (f.st == R::FollowSt::parked && f.her_idx >= 0 && now >= g_follow_hide_ms[k]) {
            FollowHide(k, f.her_idx, now);
        }
        // a placed copy read back once, against his piece
        if (g_follow_check_ms[k] && now >= g_follow_check_ms[k]) {
            g_follow_check_ms[k] = 0;
            if (f.st == R::FollowSt::placed && f.her_idx >= 0) {
                const R::HerView her = HerRead(f.her_idx, f.code);
                WorldTransform back{};
                game::Entity* e = BagEntity(f.her_idx);
                const bool ent = e && game::TryGetTransform(e, &back);
                const float ep[3] = {static_cast<float>(back.pos.x), static_cast<float>(back.pos.y), static_cast<float>(back.pos.z)};
                const double d = her.known ? R::Dist(her.pos, f.target) : -1;
                if (d > g_follow_err_max) g_follow_err_max = d;
                FollowLog("her copy (slot #%d) of the host's piece #%u sid %u read back at (%.2f, %.2f, %.2f): %.3f m from his piece%s%s", f.her_idx, f.host_idx, f.sid,
                          static_cast<double>(her.pos[0]), static_cast<double>(her.pos[1]), static_cast<double>(her.pos[2]), d,
                          d >= 0 && d <= 1.0 ? " (within 1 m)" : " (MORE than 1 m)", ent ? "" : "; no entity now (the game makes it there when she comes near)");
                if (ent)
                    FollowLog("her copy's entity at (%.2f, %.2f, %.2f): %.3f m from his piece; %.1f m from her Sam", back.pos.x, back.pos.y, back.pos.z, R::Dist(ep, f.target),
                              g_have_sam ? R::Dist(ep, g_sam) : -1.0);
            }
        }
    }
}
// His pieces' copies of hers shown again and the follows forgotten (his world was loaded again, the link went, the follow off).
void FollowReset(const char* why) {
    if (!g_follow_on) return;
    unsigned shown = 0, unmade = 0;
    for (unsigned k = 0; k < R::kFollowMax; ++k) {
        const R::Follow& f = g_follows.f[k];
        // cargo_spawn: a made copy still lying in her world (not hers) goes with the follow (never an untracked second piece)
        const char* w = nullptr;
        if (f.used && f.made && f.st == R::FollowSt::placed && f.her_idx >= 0 && !HerRead(f.her_idx, f.code).taken && SpawnDelete(f.her_idx, f.code, &w))
            ++unmade, ++g_spawn_unmade;
        else if (f.used && f.st == R::FollowSt::parked && f.her_idx >= 0) FollowShow(k, f.her_idx), ++shown;
        g_follow_hidden[k] = nullptr, g_follow_check_ms[k] = 0;
    }
    if (unmade) FollowLog("%s: %u made copy/copies deleted from her world (cargo_spawn)", why, unmade);
    if (g_follows.Count(R::FollowSt::parked) || g_follows.Count(R::FollowSt::placed)) FollowLog("%s: the follows end (%u hidden copy/copies shown again)", why, shown);
    g_follows.Clear();
    g_follow_rx_seen = false;
}
// Her world was loaded again: her copies lie where her save has them; every follow starts again (his pieces' places kept).
void FollowHerWorld() {
    if (!g_follow_on) return;
    for (unsigned k = 0; k < R::kFollowMax; ++k) g_follow_hidden[k] = nullptr, g_follow_check_ms[k] = 0;
    g_follows.HerWorldReset();
}
bool FollowCovers(const R::Piece& p) {
    if (!g_follow_on) return false;
    for (const R::Follow& f : g_follows.f)
        if (R::FollowCovers(f, p)) return true;
    return false;
}

// ---------------------------------------------------------------- props of the partner's pieces
void RemoveProp(Prop& p, const char* why) {
    if (!p.used) return;
    char step[96] = {};
    if (p.sp.e || p.sp.sp) holo::SpawnTeardown(p.sp, why, step, sizeof(step));
    ++g_props_removed;
    if (g_props_removed <= kPropLogs) Log("[wcargo] %s: prop of %s's piece #%u (%s) removed: %s", RoleName(), Partner(), p.idx, ModelText(p.model), why);
    p = Prop{};
}
void ClearProps(const char* why) {
    for (Prop& p : g_props) RemoveProp(p, why);
}
void PropsOff(const char* why) {
    g_props_off = true;
    g_props_off_why = why;
    Log("[wcargo] %s: props of %s's cargo off for this game run: %s", RoleName(), Partner(), why);
    ClearProps("props off");
}
WorldTransform AtOf(const R::Piece& p) {
    WorldTransform t{};
    t.pos.x = p.pos[0], t.pos.y = p.pos[1], t.pos.z = p.pos[2];
    R::RowsFromQuat(p.q, t.rot.m);
    return t;
}

void MakeProp(const R::Piece& p, double now) {
    if (g_model_refused[p.model]) return;
    Prop* slot = nullptr;
    for (Prop& x : g_props)
        if (!x.used) {
            slot = &x;
            break;
        }
    if (!slot) return;
    const WorldTransform at = AtOf(p);
    game::Entity* e = nullptr;
    char why[200] = {};
    if (!gear::MakeBagProp(p.model, at, &e, why, sizeof(why)) || !e) {
        ++g_props_failed;
        g_model_refused[p.model] = true;
        Log("[wcargo] %s: prop of %s's piece #%u (%s) NOT made: %s (that model is not tried again this game run)", RoleName(), Partner(), p.idx, ModelText(p.model),
            why[0] ? why : "no entity");
        return;
    }
    Prop& s = *slot;
    s = Prop{};
    s.used = true;
    s.idx = p.idx, s.sid = p.sid, s.code = p.code, s.model = p.model;
    std::memcpy(s.pos, p.pos, sizeof(s.pos));
    std::memcpy(s.q, p.q, sizeof(s.q));
    s.sp.direct = true, s.sp.realized = true, s.sp.e = e;
    partner::ReadVtable(e, &s.sp.vt);
    partner::ReadGuid(e, &s.sp.guid);
    partner::SetVisible(e, false);
    partner::WakeIfAsleep(e);
    if (!vsync::CopyCollisionOff(e, "world cargo prop")) {
        RemoveProp(s, "its collision could not be turned off");
        PropsOff("a prop's collision could not be turned off");
        return;
    }
    if (!game::TrySetTransform(e, at)) {
        RemoveProp(s, "set transform fault");
        PropsOff("a transform could not be set");
        return;
    }
    partner::SetVisible(e, true);
    s.live = true, s.live_ms = now, s.coll_next_ms = now + 1000;
    ++g_props_made;
    if (g_props_made <= kPropLogs)
        Log("[wcargo] %s: prop of %s's piece #%u NameCode 0x%08X sid %u made: %s at (%.2f, %.2f, %.2f), collision off, %.1f m from this Sam", RoleName(), Partner(), p.idx,
            p.code, p.sid, ModelText(p.model), static_cast<double>(p.pos[0]), static_cast<double>(p.pos[1]), static_cast<double>(p.pos[2]),
            g_have_sam ? R::Dist(p.pos, g_sam) : -1.0);
}

// Round 43 (G69): the guest carries a proxy of the host's piece `sid` (handover's registry, asked with idx 0xFFFF and code 0).
bool HasProxy(std::uint16_t sid) { return g_proxy_sid_fn && g_proxy_sid_fn(0xFFFF, sid) == sid; }

void PropsTick(double now) {
    if (g_props_off) return;
    const bool have = g_have_rx && now - g_rx_ms < kStaleMs && g_have_sam;
    // which of the partner's pieces want a prop
    bool want[R::kMaxPieces] = {};
    unsigned n_want = 0;
    if (have)
        for (unsigned i = 0; i < g_rx.n; ++i) {
            const R::Piece& p = g_rx.p[i];
            const bool twin = R::LocalTwin(p, g_local, g_n_local);
            const bool proxy_here = g_role == 2 && p.sid && g_proxy_sid_fn && HasProxy(p.sid);  // round 43 (G69)
            const R::PropWhy w = R::PropFor(p, R::Dist(p.pos, g_sam), twin, proxy_here);
            want[i] = w == R::PropWhy::draw && !(g_role == 2 && FollowCovers(p));  // issue #31: her own copy lies there
            n_want += want[i] ? 1u : 0u;
            static std::uint32_t twin_logged[16] = {};
            static unsigned n_twin_logged = 0;
            if (w == R::PropWhy::twin) {
                bool seen = false;
                for (unsigned k = 0; k < n_twin_logged; ++k) seen = seen || twin_logged[k] == (p.code ^ (static_cast<std::uint32_t>(p.idx) << 16));
                if (!seen && n_twin_logged < 16) {
                    twin_logged[n_twin_logged++] = p.code ^ (static_cast<std::uint32_t>(p.idx) << 16);
                    Log("[wcargo] %s: %s's piece #%u NameCode 0x%08X lies in this world too (the same piece): no prop", RoleName(), Partner(), p.idx, p.code);
                }
            }
        }
    // props that go: not wanted any more, moved, or destroyed by the game
    for (Prop& s : g_props) {
        if (!s.used) continue;
        int match = -1;
        for (unsigned i = 0; i < g_rx.n && have; ++i)
            if (want[i] && g_rx.p[i].idx == s.idx && g_rx.p[i].code == s.code) match = static_cast<int>(i);
        if (match < 0) {
            bool covered = false;
            for (unsigned i = 0; i < g_rx.n && have && g_role == 2; ++i)
                if (g_rx.p[i].idx == s.idx && g_rx.p[i].code == s.code) covered = FollowCovers(g_rx.p[i]);
            RemoveProp(s, covered ? "her own copy of it lies there now (issue #31: a real piece of her world)"
                          : have  ? "no longer on the ground in the partner's world (picked up, delivered, gone or out of range)"
                                  : "the partner's census went stale");
            continue;
        }
        want[match] = false;  // has its prop
        const R::Piece& p = g_rx.p[match];
        s.sid = p.sid;
        if (!holo::SpawnAlive(s.sp)) {
            s.sp = holo::Spawn{};  // the game removed it: nothing of ours to tear down
            RemoveProp(s, "destroyed by the game");
            continue;
        }
        if (R::Dist(p.pos, s.pos) > R::kMoveM || std::fabs(p.q[3] - s.q[3]) > 0.01f) {  // moved in the partner's world: placed again
            std::memcpy(s.pos, p.pos, sizeof(s.pos));
            std::memcpy(s.q, p.q, sizeof(s.q));
            if (!game::TrySetTransform(s.sp.e, AtOf(p))) {
                RemoveProp(s, "set transform fault");
                PropsOff("a transform could not be set");
                return;
            }
            s.checked = false, s.live_ms = now;
        }
        if (now >= s.coll_next_ms) {
            s.coll_next_ms = now + 1000;
            const int k = vsync::CopyCollisionKeepOff(s.sp.e, "world cargo prop");
            if (k == 0) ++s.coll_again;
            if (k < 0 || s.coll_again > 3) {
                RemoveProp(s, k < 0 ? "its collision could not be kept off" : "its collision kept coming back");
                PropsOff("a prop's collision would not stay off");
                return;
            }
        }
        if (!s.rep_checked && now - s.live_ms >= 1500) {
            s.rep_checked = true;
            int bound = -1, entries = -1;
            if (bagmodel::RepState(s.sp.e, &bound, &entries) && bound > 0 && entries == 0) {
                bagmodel::NoteUndrawn();
                g_model_refused[s.model] = true;
                Log("[wcargo] %s: prop of %s's piece #%u (%s): its model rep has %d handler(s) bound but 0 mesh entries 1.5 s after it was made (not drawn): "
                    "removed, that model not tried again",
                    RoleName(), Partner(), s.idx, ModelText(s.model), bound);
                RemoveProp(s, "model rep without meshes");
                continue;
            }
        }
        if (!s.checked && now - s.live_ms >= 1000) {  // where it is, read back from the game, against the partner's real piece
            s.checked = true;
            WorldTransform back{};
            if (game::TryGetTransform(s.sp.e, &back)) {
                const float bp[3] = {static_cast<float>(back.pos.x), static_cast<float>(back.pos.y), static_cast<float>(back.pos.z)};
                const double d = R::Dist(bp, p.pos);
                if (d > g_place_err_max) g_place_err_max = d;
                Log("[wcargo] %s: prop of %s's piece #%u NameCode 0x%08X sid %u (%s) read back at (%.2f, %.2f, %.2f): %.3f m from where %s's game has the piece%s; "
                    "%.1f m from this Sam",
                    RoleName(), Partner(), s.idx, s.code, s.sid, ModelText(s.model), static_cast<double>(bp[0]), static_cast<double>(bp[1]), static_cast<double>(bp[2]), d,
                    Partner(), d <= 1.0 ? " (within 1 m)" : " (MORE than 1 m)", R::Dist(bp, g_sam));
            }
        }
    }
    // new props: at most 2 per tick
    unsigned made = 0;
    for (unsigned i = 0; i < g_rx.n && have && made < 2; ++i)
        if (want[i]) MakeProp(g_rx.p[i], now), ++made;
}

// ---------------------------------------------------------------- the guest: requests and answers
bool SendRequest(Pending& q, double now_ms) {
    R::Request r;
    r.kind = R::ReqKind::pickup, r.id = q.id, r.sid = q.sid, r.code = q.code;
    std::memcpy(r.pos, q.pos, sizeof(r.pos));
    for (unsigned i = 0; i < g_rx.n; ++i)
        if (g_rx.p[i].sid == q.sid && q.sid) r.host_idx = g_rx.p[i].idx;
    std::uint8_t b[R::kRequestSize];
    if (!Send(b, R::EncodeRequest(r, b, sizeof(b)), "BAG1 request")) return false;
    q.sent_ms = now_ms, ++q.tries;  // round 43 review fix: on the tick's clock (link::NowMsPrecise), as the retry compares
    return true;
}

void OnAnswer(const R::Answer& a) {
    ++g_rx_ans;
    if (g_answered.Duplicate(a.req)) {  // round 43 review fix: a resend crossed the first answer: nothing again (no second line)
        static unsigned dups = 0;
        if (++dups <= 20) Log("[wcargo] guest: the host's answer to request #%u again (%s): already answered, ignored", a.req, R::VerdictText(a.verdict));
        return;
    }
    bool mine = false;
    for (Pending& q : g_pending)
        if (q.id && q.id == a.req) mine = true, q = Pending{};
    Log("[wcargo] guest: the host's answer%s for piece sid %u (NameCode 0x%08X)%s: %s; owner %s", a.req ? "" : " (a revoke)", a.sid, a.code,
        a.req ? (mine ? "" : " (to a request of the table: her copy picked up)") : "", R::VerdictText(a.verdict), R::OwnerText(a.owner));
    char host[64] = {};
    link::PeerName(host, sizeof(host), nullptr, nullptr);
    char line[160] = {};
    R::RefusalNotice(host, a.verdict, line, sizeof(line));
    bool followed = false;  // issue #31: she took her own copy that followed his piece: hers, nothing of his was asked for
    for (const R::Follow& f : g_follows.f) followed = followed || (g_follow_on && !mine && a.sid && f.used && f.sid == a.sid && f.st == R::FollowSt::hers);
    if (line[0] && followed) {
        Log("[wcargo] guest: no info-log line: she took her own copy that followed his piece (issue #31: hers)");
        line[0] = 0;
    }
    if (line[0]) {
        const bool q = nativeui::Post(line);
        Log("[wcargo] guest: native info log: \"%s\"%s", line, q ? " (queued)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)");
    }
    if (g_answer_fn) g_answer_fn(a);
}

// ---------------------------------------------------------------- GitHub issue #36: her drop is a real piece for the host
void GiveLog(const char* fmt, ...) {
    if (g_give_lines >= 300) return;
    ++g_give_lines;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    Log("[wcargo] %s: give: %s", RoleName(), line);
}
bool GiveSlotTaken(int idx) {
    for (const R::Give& x : g_gives.g)
        if (x.used && x.st != R::GiveSt::ended && x.host_idx == idx) return true;
    return false;
}
// Her piece in her newest census, by slot and NameCode (nullptr: not in it or her census is stale).
const R::Piece* HerPiece(std::uint16_t idx, std::uint32_t code, double now) {
    if (!g_have_rx || now - g_rx_ms >= kStaleMs) return nullptr;
    for (unsigned i = 0; i < g_rx.n; ++i)
        if (g_rx.p[i].idx == idx && g_rx.p[i].code == code) return &g_rx.p[i];
    return nullptr;
}
bool SendTake(R::Give& g, double now) {
    R::Take t;
    t.id = g.take_id, t.her_idx = g.her_idx, t.sid = g.sid, t.code = g.code;
    std::memcpy(t.pos, g.at, sizeof(t.pos));
    std::uint8_t b[R::kTakeSize];
    g.take_ms = now, ++g.take_tries;
    if (!Send(b, R::EncodeTake(t, b, sizeof(b)), "BAG1 take")) return false;
    ++g_give_takes;
    return true;
}
// His piece made for her piece deleted from his world (the game's DeleteBaggage through cargo_strip's verified path; inside
// ScopeMirroring). Only while it still lies on his ground: one he picked up is his.
bool GiveUnmake(R::Give& g, const char* why_ctx) {
    const char* why = nullptr;
    const R::Where w = LiveWhereAt(g.host_idx, g.code);
    bool ok = false;
    if (w == R::Where::ground) {
        gate::ScopeMirroring m;
        ok = cargostrip::ProxyDelete(static_cast<std::uint32_t>(g.host_idx), g.code, &why);
    } else {
        why = w == R::Where::unknown ? "not in his world any more" : "not on his ground any more (his now)";
    }
    GiveLog("the piece made for her piece #%u NameCode 0x%08X (his slot #%d) %s: %s%s%s", g.her_idx, g.code, g.host_idx, ok ? "deleted from his world" : "NOT deleted", why_ctx,
            why ? ": " : "", why ? why : "");
    return ok;
}
// The host hears his own pick-up through the table (a piece in both worlds picked up by his Sam): the give of that piece, if
// any, steps at once (the 250 ms tick would too: this only logs which entry it was).
void GiveOnHostPick(std::uint16_t sid, std::uint32_t code) {
    const R::Entry* x = g_table.Find(sid);
    if (!x || x->idx[R::kHostW] < 0) return;
    if (R::Give* g = g_gives.ByHost(x->idx[R::kHostW], code))
        GiveLog("the host picked up his piece #%d (sid %u, NameCode 0x%08X) lying at her piece #%u's place: her piece is asked to go", g->host_idx, sid, code, g->her_idx);
}
// Her piece's "no real piece for the host" reason, logged once per piece and reason.
void GiveNote(const R::Piece& q, R::GiveWhy w) {
    for (const GiveNoted& n : g_give_noted)
        if (n.idx == q.idx && n.code == q.code && n.why == w) return;
    g_give_noted[g_give_noted_next++ % 32] = GiveNoted{q.idx, q.code, w};
    GiveLog("her piece #%u NameCode 0x%08X sid %u at (%.2f, %.2f, %.2f): no real piece in his world: %s", q.idx, q.code, q.sid, static_cast<double>(q.pos[0]),
            static_cast<double>(q.pos[1]), static_cast<double>(q.pos[2]), R::GiveWhyText(w));
}
// The host's 250 ms pass (after the drain: her newest census is in g_rx).
void GiveTick(double now) {
    if (!g_give_on || g_role != 1) return;
    const bool peer_takes = g_peer && now - g_give_hello_rx < R::kGiveHelloStaleMs;
    if (peer_takes != g_give_peer) {
        g_give_peer = peer_takes;
        GiveLog("the guest's game %s", peer_takes ? "takes TAKE (her GIVE hello): a piece she puts down becomes a real piece in his world"
                                                  : "no longer takes TAKE (no GIVE hello for 15 s): her pieces stay props in his world");
    }
    // making: the made piece's slot
    for (unsigned k = 0; k < R::kGiveMax; ++k) {
        R::Give& g = g_gives.g[k];
        if (!g.used || g.st != R::GiveSt::making) continue;
        const int idx = FindNew(g_give_before[k], g_give_nbefore[k], g.code, g.at, GiveSlotTaken);
        if (idx >= 0) {
            g.host_idx = idx, g.st = R::GiveSt::lying;
            ++g_give_made;
            GiveLog("her piece #%u NameCode 0x%08X: a real piece made in his world at her piece's place: his slot #%d, %.0f ms after the ask", g.her_idx, g.code, idx,
                    now - g.ask_ms);
        } else if (now - g.ask_ms > R::kGiveWaitMs) {
            ++g.fails, ++g_give_fail;
            R::GiveEnd(g, now);
            GiveLog("her piece #%u NameCode 0x%08X: the made piece did not arrive in his world within %.0f s (%u failure(s))", g.her_idx, g.code, R::kGiveWaitMs / 1000, g.fails);
        }
    }
    // lying: his pick-up, her pick-up, her piece moved on
    for (R::Give& g : g_gives.g) {
        if (!g.used || g.st != R::GiveSt::lying) continue;
        const R::Where his = LiveWhereAt(g.host_idx, g.code);
        if (his == R::Where::ground) g.seen_ground = true;
        const R::Piece* q = HerPiece(g.her_idx, g.code, now);
        const bool fresh = g_have_rx && now - g_rx_ms < kStaleMs;
        const R::HerSide her = R::GiveHerSide(g, q, fresh && (g_rx.flags & R::kComplete), fresh ? g_rx.sam : nullptr, fresh ? g_rx.radius : 0);
        const R::GiveStep st = R::GiveHostStep(g, his, her);
        switch (st) {
            case R::GiveStep::none: break;
            case R::GiveStep::take:
                g.st = R::GiveSt::taken, g.take_id = 0x40000000u | (++g_give_take_seq & 0x3FFFFFFFu), g.take_tries = 0;
                ++g_give_taken;
                GiveLog("the host picked up his %s piece #%d NameCode 0x%08X (%s) at her piece #%u's place: TAKE #%u asks her game to delete hers", g.made ? "made" : "moved",
                        g.host_idx, g.code, R::WhereText(his), g.her_idx, g.take_id);
                SendTake(g, now);
                break;
            case R::GiveStep::unmake:
                if (GiveUnmake(g, her == R::HerSide::taken ? " (she took her piece back)" : " (her piece left her world)")) g_given.Drop(g.her_idx, g.code);
                ++g_give_unmade;
                R::GiveEnd(g, now);
                break;
            case R::GiveStep::leave:
                ++g_give_left;
                GiveLog("her piece #%u NameCode 0x%08X %s: his moved piece #%d stays where it lies (it is his)", g.her_idx, g.code,
                        her == R::HerSide::taken ? "taken back by her" : "left her world", g.host_idx);
                R::GiveEnd(g, now);
                break;
            case R::GiveStep::again: {
                const char* why = "";
                if (q && FollowPlace(g.host_idx, g.code, *q, &why)) {
                    std::memcpy(g.at, q->pos, sizeof(g.at));
                    ++g_give_again;
                    GiveLog("her piece #%u NameCode 0x%08X moved on: his piece #%d put at its place again (%.2f, %.2f, %.2f)", g.her_idx, g.code, g.host_idx,
                            static_cast<double>(g.at[0]), static_cast<double>(g.at[1]), static_cast<double>(g.at[2]));
                } else {
                    ++g.fails, ++g_give_fail;
                    GiveLog("her piece #%u NameCode 0x%08X moved on: his piece #%d NOT put there again: %s", g.her_idx, g.code, g.host_idx, q ? why : "her piece not in her census");
                    if (g.fails >= R::kGiveFailMax) {
                        if (g.made && GiveUnmake(g, " (it could not follow her piece)")) g_given.Drop(g.her_idx, g.code);
                        R::GiveEnd(g, now);
                    }
                }
                break;
            }
            case R::GiveStep::end:
                ++g_give_ended;
                GiveLog("his piece #%d NameCode 0x%08X (for her piece #%u) is %s: the give ends%s", g.host_idx, g.code, g.her_idx, R::WhereText(his),
                        g.made ? " (her piece stays marked given: never a second piece made for it)" : "");
                R::GiveEnd(g, now);
                break;
        }
    }
    // taken: her answer, else the TAKE again
    for (R::Give& g : g_gives.g) {
        if (!g.used || g.st != R::GiveSt::taken || now - g.take_ms < R::kTakeRetryMs) continue;
        if (g.take_tries >= R::kTakeTries) {
            ++g_give_fail;
            GiveLog("TAKE #%u for her piece #%u NameCode 0x%08X: no answer after %u tries: given up%s", g.take_id, g.her_idx, g.code, g.take_tries,
                    g.made ? " (her piece stays marked given: never a second piece made for it)" : "");
            R::GiveEnd(g, now);
            continue;
        }
        if (g_peer) SendTake(g, now);
    }
    // new: her pieces put down near his Sam
    if (!peer_takes || !g_have_rx || now - g_rx_ms >= kStaleMs || !g_have_sam) return;
    unsigned acts = 0;
    for (unsigned i = 0; i < g_rx.n && acts < 2; ++i) {
        const R::Piece& q = g_rx.p[i];
        if (q.flags & R::kHeld) continue;
        if (g_gives.Find(q.idx, q.code) || g_gives.Quiet(q.idx, q.code, now)) continue;
        R::GiveIn in;
        in.peer_takes = true, in.flags = q.flags;
        in.twin = R::LocalTwin(q, g_local, g_n_local);
        in.dist = R::Dist(q.pos, g_sam);
        in.fails = g_gives.FailsOf(q.idx, q.code);
        in.names_his = q.sid != 0;                          // review fix (round 12): a sid proves his counterpart
        in.gear = giverules::Find(q.code) != nullptr;       // review fix: a make only for gear from her kit
        in.given = g_given.Has(q.idx, q.code);              // review fix: made once already
        const R::Entry* x = q.sid ? g_table.Find(q.sid) : nullptr;
        in.bound = x && x->code == q.code && x->idx[R::kHostW] >= 0 && !GiveSlotTaken(x->idx[R::kHostW]);
        if (in.bound) in.his = LiveWhereAt(x->idx[R::kHostW], q.code);
        R::GiveWhy why = R::GiveWhy::ok;
        const R::GiveDo d = R::GiveDecide(in, &why);
        if (d == R::GiveDo::none) {
            if (why != R::GiveWhy::not_hers && why != R::GiveWhy::distant && why != R::GiveWhy::held) GiveNote(q, why);
            continue;
        }
        R::Give* g = g_gives.New();
        if (!g) {
            GiveNote(q, R::GiveWhy::failed);
            continue;
        }
        const unsigned k = static_cast<unsigned>(g - g_gives.g);
        g->used = true, g->her_idx = q.idx, g->code = q.code, g->fails = in.fails;
        std::memcpy(g->at, q.pos, sizeof(g->at));
        ++acts;
        if (d == R::GiveDo::move) {
            const char* why_s = "";
            g->sid = q.sid, g->made = false, g->host_idx = x->idx[R::kHostW];
            if (FollowPlace(g->host_idx, q.code, q, &why_s)) {
                g->st = R::GiveSt::lying, ++g->moves, g->seen_ground = true;
                ++g_give_moved;
                GiveLog("her piece #%u NameCode 0x%08X sid %u (%s) put down at (%.2f, %.2f, %.2f), %.1f m from his Sam: HIS piece #%d moved there with the game's baggage setter (the same "
                        "piece, nothing made)",
                        q.idx, q.code, q.sid, (q.flags & R::kOrder) ? "his order cargo" : "his piece", static_cast<double>(q.pos[0]), static_cast<double>(q.pos[1]),
                        static_cast<double>(q.pos[2]), in.dist, g->host_idx);
            } else {
                ++g->fails, ++g_give_fail;
                R::GiveEnd(*g, now);
                GiveLog("her piece #%u NameCode 0x%08X sid %u: his piece #%d NOT moved there: %s (%u failure(s))", q.idx, q.code, q.sid, g->host_idx, why_s, g->fails);
            }
            continue;
        }
        // make: a real piece of that NameCode at her piece's place in his world (the game's CreateBaggage, inside ScopeMirroring)
        g->made = true, g->sid = 0;
        BeforeInto(g_give_before[k], &g_give_nbefore[k], q.code);
        WorldTransform t = AtOf(q);
        bool ok = false;
        if (mem::Q(B(kMgrGlobal))) {
            gate::ScopeMirroring m;
            ok = CallCreate(q.code, &t);
        }
        if (ok) {
            g->st = R::GiveSt::making, g->ask_ms = now;
            g_given.Put(q.idx, q.code);  // review fix (round 12): never a second piece made for this piece of hers
            GiveLog("her piece #%u NameCode 0x%08X (%s) put down at (%.2f, %.2f, %.2f), %.1f m from his Sam: a real piece of that NameCode asked at its place in his world (the "
                    "game's CreateBaggage)",
                    q.idx, q.code, ModelText(q.model), static_cast<double>(q.pos[0]), static_cast<double>(q.pos[1]), static_cast<double>(q.pos[2]), in.dist);
        } else {
            ++g->fails, ++g_give_fail;
            R::GiveEnd(*g, now);
            GiveLog("her piece #%u NameCode 0x%08X: the CreateBaggage call faulted (%u failure(s))", q.idx, q.code, g->fails);
        }
    }
}
// The host: his own world was loaded again (`forget`: his slots are not valid: nothing is deleted, every give forgotten; the
// given marks stay, her pieces are still hers). Without `forget` (not used since the round 12 review): made pieces still lying go.
void GiveReset(const char* why, bool forget) {
    unsigned unmade = 0, n = 0;
    for (R::Give& g : g_gives.g) {
        if (!g.used || g.st == R::GiveSt::ended) continue;
        ++n;
        if (!forget && g.made && g.st == R::GiveSt::lying && GiveUnmake(g, " (the give ends)")) ++unmade;
    }
    g_give_reset_unmade += unmade;
    if (n) GiveLog("%s: %u give(s) end%s, %u made piece(s) deleted from his world", why, n, forget ? " (forgotten: his world was loaded again)" : "", unmade);
    g_gives.Clear();
}
// Review fix (round 12): the link went. Every give is kept (her world may still be the same when she is back: her piece, his piece
// and a TAKE not answered yet all still count); a TAKE goes again from its first try once the link is back. Her world loaded
// again in between is seen from her next census' world serial (GiveHerWorld).
void GivePeerLost(const char* why) {
    unsigned n = 0, taken = 0;
    for (R::Give& g : g_gives.g) {
        if (!g.used || g.st == R::GiveSt::ended) continue;
        ++n;
        if (g.st == R::GiveSt::taken) g.take_tries = 0, g.take_ms = -1e18, ++taken;
    }
    if (n) GiveLog("%s: %u give(s) kept (%u TAKE(s) go again when the link is back), %u piece(s) of hers marked given", why, n, taken, g_given.n);
}
// Review fix (round 12): her world was loaded again (another world serial in her census, also across a link drop). Her slots are
// not valid any more: every give ends and the given marks go. A made piece still lying on his ground STAYS in his world: her
// piece went with her old world (or her new world has it too, from his save): his is a piece of his world, never deleted here.
void GiveHerWorld(const char* why) {
    unsigned n = 0, kept = 0;
    for (R::Give& g : g_gives.g) {
        if (!g.used || g.st == R::GiveSt::ended) continue;
        ++n;
        if (g.made && g.st == R::GiveSt::lying) {
            ++kept;
            GiveLog("the piece made for her piece #%u NameCode 0x%08X (his slot #%d) stays in his world: %s (her piece went with her old world, or her new world "
                    "has it from his save)",
                    g.her_idx, g.code, g.host_idx, why);
        }
    }
    g_give_kept_world += kept;
    if (n || g_given.n) GiveLog("%s: %u give(s) end, %u made piece(s) left in his world, %u given mark(s) cleared", why, n, kept, g_given.n);
    g_gives.Clear();
    g_given.Clear();
}
// The guest: the host's TAKE. Her piece deleted (the game's DeleteBaggage) unless it is her proxy (the hand-over removes it) or not
// where the TAKE says. A TAKE seen before gets the same answer (nothing deleted twice).
void OnTake(const R::Take& t) {
    ++g_take_rx;
    R::TakeResult r = R::TakeResult::failed;
    bool seen = false;
    for (const TakeSeen& s : g_take_seen)
        if (s.id == t.id) seen = true, r = s.r;
    const char* why = nullptr;
    if (!seen) {
        const R::HerView h = HerRead(t.her_idx, t.code);
        const bool proxy = h.known && handover::IsProxy(t.her_idx, t.code);
        const R::Where w = h.known ? LiveWhereAt(t.her_idx, t.code) : R::Where::unknown;
        r = R::TakeDecide(h.known, proxy, w == R::Where::on_sam, w == R::Where::ground, h.known ? R::Dist(h.pos, t.pos) : -1);
        if (r == R::TakeResult::deleted) {
            gate::ScopeMirroring m;
            if (!cargostrip::ProxyDelete(t.her_idx, t.code, &why)) r = R::TakeResult::failed;
            else guestkit::GivenAway(t.code);  // review fix (round 12): never back in her kit / pack at the next load
        }
        g_take_seen[g_take_seen_next++ % 16] = TakeSeen{t.id, r};
        switch (r) {
            case R::TakeResult::deleted: ++g_take_deleted; break;
            case R::TakeResult::proxy: ++g_take_proxy; break;
            case R::TakeResult::not_there: ++g_take_gone; break;
            case R::TakeResult::refused: ++g_take_refused; break;
            case R::TakeResult::failed: ++g_take_failed; break;
        }
        GiveLog("the host's TAKE #%u for her piece #%u NameCode 0x%08X (he picked up his piece at (%.2f, %.2f, %.2f)): %s%s%s", t.id, t.her_idx, t.code,
                static_cast<double>(t.pos[0]), static_cast<double>(t.pos[1]), static_cast<double>(t.pos[2]), R::TakeResultText(r), why ? ": " : "", why ? why : "");
    }
    R::Taken a;
    a.id = t.id, a.result = r, a.her_idx = t.her_idx, a.code = t.code;
    std::uint8_t b[R::kTakenSize];
    Send(b, R::EncodeTaken(a, b, sizeof(b)), "BAG1 taken");
}
void OnTaken(const R::Taken& a, double now) {
    ++g_give_answers;
    for (R::Give& g : g_gives.g)
        if (g.used && g.st == R::GiveSt::taken && g.take_id == a.id) {
            R::GiveEnd(g, now);
            const bool gone = R::TakeLeftNoPiece(a.result);
            if (gone) g_given.Drop(g.her_idx, g.code);  // review fix (round 12): her piece is gone: the mark can go
            GiveLog("the guest's answer to TAKE #%u (her piece #%u NameCode 0x%08X): %s%s", a.id, a.her_idx, a.code, R::TakeResultText(a.result),
                    gone || !g.made ? "" : " (her piece stays marked given: never a second piece made for it)");
            return;
        }
    GiveLog("the guest's answer to TAKE #%u again (%s): already ended", a.id, R::TakeResultText(a.result));
}
// The guest's GIVE hello every kGiveHelloMs while the give is on (the host makes real pieces only for a game that takes TAKE).
void GiveHello(double now) {
    if (!g_give_on || g_role != 2 || !g_peer || now - g_give_hello_tx < R::kGiveHelloMs) return;
    std::uint8_t b[R::kGiveHelloSize];
    if (Send(b, R::EncodeGiveHello(coop::LocalWorldSerial(), b, sizeof(b)), "BAG1 give hello")) g_give_hello_tx = now;
}

// ---------------------------------------------------------------- round 50 (r14): lost_take (lost_take_rules.hpp)
void LtLog(const char* fmt, ...) {
    if (g_lt_lines >= 300) return;
    ++g_lt_lines;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    Log("[wcargo] %s: lost take: %s", RoleName(), line);
}
// The host's detour on the game's baggage can-move check 0x142CD2390 (list*, dst slot*, extra*; mule_theft.cpp has the RE): a
// move list naming a piece held for her is refused with the game's own plain refusal (reason 3 in [0x147BF4950]). Every other
// move goes to the game unchanged.
constexpr std::uintptr_t kLtCanMove = 0x2CD2390, kLtReasonStore = 0x2CD23E7, kLtReason = 0x7BF4950;
constexpr const char* kLtCanMoveSig = "48 89 5C 24 20 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 70 0B FF FF B8 90 F5 00 00 E8";
constexpr const char* kLtReasonStoreSig = "44 89 3D 62 25 F2 04";
constexpr std::uint32_t kLtRefused = 3;
using FnLtCanMove = std::uint64_t (*)(void*, void*, void*);
FnLtCanMove o_lt_can_move = nullptr;
// r14 fixer: the list is read with mem::Rd / mem::Read (fault-free: DS's own VEH crash reporter fires on a first-chance access
// violation even when SEH catches it), and the reason is stored with WriteProcessMemory (its address is the byte-checked store's
// rip target, 0x142CD23E7 'mov [rip+0x04F22562], r15d').
bool LtReadList(const void* list, std::uintptr_t* out, unsigned cap, unsigned* n) noexcept {
    const std::uintptr_t a = reinterpret_cast<std::uintptr_t>(list);
    std::int32_t cnt = 0;
    if (!mem::Rd(a, cnt)) return false;
    if (cnt <= 0 || cnt > 8192) return *n = 0, true;
    const unsigned k = static_cast<unsigned>(cnt) < cap ? static_cast<unsigned>(cnt) : cap;
    if (!mem::Read(a + 0x10, out, k * sizeof(std::uintptr_t))) return false;
    *n = k;
    return true;
}
void LtWriteReason(std::uint32_t v) noexcept {
    SIZE_T done = 0;
    WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(B(kLtReason)), &v, sizeof(v), &done);
}
std::uint64_t H_LtCanMove(void* list, void* dst, void* extra) {
    if (list && g_lt_n.load(std::memory_order_relaxed)) {
        std::uintptr_t held[L::kHoldMax];
        for (unsigned j = 0; j < L::kHoldMax; ++j) held[j] = g_lt_addr[j].load(std::memory_order_relaxed);
        std::uintptr_t pcs[32];
        unsigned n = 0;
        if (!LtReadList(list, pcs, 32, &n)) {
            g_lt_detour_faults.fetch_add(1, std::memory_order_relaxed);  // fail safe: the game's own check
        } else if (L::ListHasHeld(pcs, n, held, L::kHoldMax)) {
            LtWriteReason(kLtRefused);
            for (unsigned i = 0; i < n; ++i)
                for (unsigned j = 0; j < L::kHoldMax; ++j)
                    if (pcs[i] && pcs[i] == held[j]) {
                        std::uintptr_t li = 0;
                        std::uint32_t k = 0;
                        if (mem::Rd(pcs[i] + kItem, li) && ListItemOk(li) && mem::Rd(li + kLiCode, k)) g_lt_last_code.store(k, std::memory_order_relaxed);
                    }
            g_lt_refusals.fetch_add(1, std::memory_order_relaxed);
            return 0;
        }
    }
    return o_lt_can_move(list, dst, extra);
}
bool LtHook() {
    const std::uintptr_t b = mem::Base();
    if (!b || !mem::CodeMatches(b + kLtCanMove, kLtCanMoveSig) || !mem::CodeMatches(b + kLtReasonStore, kLtReasonStoreSig)) {
        Log("[wcargo] host: lost take: byte check FAILED: the baggage can-move check 0x142CD2390 / its reason store 0x142CD23E7: his pick-up of a held piece is NOT refused");
        return false;
    }
    void* target = reinterpret_cast<void*>(b + kLtCanMove);
    MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(&H_LtCanMove), reinterpret_cast<void**>(&o_lt_can_move));
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) {
        if (st != MH_ERROR_ALREADY_CREATED) MH_RemoveHook(target);
        Log("[wcargo] host: lost take: the detour on the baggage can-move check 0x142CD2390 FAILED (%s): his pick-up of a held piece is NOT refused", MH_StatusToString(st));
        return false;
    }
    return true;
}
void LtPublish() {
    unsigned n = 0;
    for (unsigned j = 0; j < L::kHoldMax; ++j) {
        const L::Hold& x = g_holds.h[j];
        const std::uintptr_t a = x.used ? BagAt(x.host_idx) : 0;
        g_lt_addr[j].store(a, std::memory_order_relaxed);
        n += a ? 1u : 0u;
    }
    g_lt_n.store(n, std::memory_order_relaxed);
}
// His piece of that NameCode lying (no holder, not held, not delivered; with or without an entity) within kTwinM of `at`
// anywhere in his world (her pick-up far from his Sam: his census lists only the nearest 24 within 120 m). Fault-free reads.
int FindHisAt(std::uint32_t code, const float at[3]) {
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    if (!mgr) return -1;
    int best = -1;
    double bd = R::kTwinM;
    for (unsigned i = 0; i < kBagMax; ++i) {
        const std::uintptr_t bag = mgr + kArray + kStride * i;
        std::uint8_t use = 0, held = 0;
        std::uint64_t holder = 0;
        std::uint32_t bflags = 0;
        double p[3];
        if (!mem::Rd(bag + kUse, use) || !use || !mem::Rd(bag + kHeld, held) || held == 1 || !mem::Rd(bag + kHolder, holder) || holder ||
            !mem::Rd(bag + kBagFlags, bflags) || (bflags & kBagDelivered) || !mem::Read(bag + kPos, p, sizeof(p)))
            continue;
        const float pf[3] = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
        if (!R::Finite3(pf) || R::Dist(pf, at) > bd) continue;
        std::uintptr_t li = 0;
        std::uint32_t k = 0;
        if (!mem::Rd(bag + kItem, li) || !ListItemOk(li) || !mem::Rd(li + kLiCode, k) || k != code) continue;
        if (g_holds.BySlot(static_cast<int>(i)) || GiveSlotTaken(static_cast<int>(i))) continue;
        bd = R::Dist(pf, at), best = static_cast<int>(i);
    }
    return best;
}
void LtVisible(int idx, bool on) {
    game::Entity* e = BagEntity(idx);
    if (!e) return;
    gate::ScopeMirroring m;
    partner::SetVisible(e, on);
}
void LtSend(L::Picked v, std::uint16_t her_idx, std::uint16_t sid, std::uint32_t code) {
    if (!g_peer) return;
    L::PickedMsg m;
    m.verdict = v, m.her_idx = her_idx, m.sid = sid, m.code = code;
    std::uint8_t b[L::kPickedSize];
    Send(b, L::EncodePicked(m, b, sizeof(b)), "BAG1 picked");
}
// The host: her pick-up of her copy of the table's piece `sid` (her_copy_taken). True: his piece is held for her (no claim).
bool LostTryHold(std::uint16_t sid, std::uint32_t code) {
    R::Entry* x = g_table.Find(sid);
    if (!x || x->code != code) return false;
    const double now = link::NowMsPrecise();
    const std::uint16_t her_idx = x->idx[R::kGuestW] >= 0 ? static_cast<std::uint16_t>(x->idx[R::kGuestW]) : 0;
    L::In in;
    in.on = g_lt_on, in.peer = scene::PeerCaps3(scenerules::kCap3LostTake);
    in.kase = x->kase;
    int idx = x->idx[R::kHostW];
    bool found_far = false;
    if (idx < 0 && in.on && in.peer && in.kase == L::kCaseNormal) {
        idx = FindHisAt(code, x->pos);  // her pick-up outside his census: his whole world
        found_far = idx >= 0;
    }
    // order cargo by HIS piece's order key (+0xB0): her copy may gain one in her sandbox at her pick-up (a dynamic lost-cargo
    // mission of her game), his piece lying in his world has none then; no piece of his found: the table's flag
    std::uint64_t his_order = 0;
    const bool his_order_read = idx >= 0 && BagAt(idx) && mem::Rd(BagAt(idx) + kMission, his_order);
    in.order = his_order_read ? his_order != 0 : (x->flags & R::kOrder) != 0;
    in.found = idx >= 0;
    in.his = in.found ? LiveWhereAt(idx, code) : R::Where::unknown;
    in.host_owns = x->owner == R::Owner::host;
    in.already = g_holds.Find(sid) || (idx >= 0 && g_holds.BySlot(idx));
    in.holds = g_holds.Count();
    // a piece #36 moved to her drop before (she took it back): the hold takes over (a piece MADE for hers stays the give's)
    R::Give* g = (idx >= 0 && g_give_on) ? g_gives.ByHost(idx, code) : nullptr;
    if (g && g->made) return false;
    const L::Why w = L::Decide(in);
    if (w == L::Why::off || w == L::Why::no_peer || w == L::Why::order || w == L::Why::already) {  // the claim as before
        LtLog("her pick-up of piece sid %u (NameCode 0x%08X, her slot #%u): not held (%s; the table's flags 0x%02X, his piece #%d order key 0x%llX%s): the claim as before",
              sid, code, her_idx, L::WhyText(w), x->flags, idx, static_cast<unsigned long long>(his_order), his_order_read ? "" : " not read");
        return false;
    }
    if (w != L::Why::ok) {
        if (w == L::Why::not_found) ++g_lt_not_his;
        else ++g_lt_refused;
        LtLog("her pick-up of piece sid %u (NameCode 0x%08X, her slot #%u) at (%.2f, %.2f, %.2f): his piece NOT held: %s", sid, code, her_idx,
              static_cast<double>(x->pos[0]), static_cast<double>(x->pos[1]), static_cast<double>(x->pos[2]), L::WhyText(w));
        LtSend(w == L::Why::not_found ? L::Picked::not_his : L::Picked::refused, her_idx, sid, code);
        return false;
    }
    if (g) {
        R::GiveEnd(*g, now);
        LtLog("piece sid %u: the give of his moved piece #%d ends (she took her piece back): the hold takes over", sid, idx);
    }
    L::Hold* h = g_holds.New();
    if (!h) return false;
    *h = L::Hold{};
    h->used = true, h->sid = sid, h->host_idx = idx, h->her_idx = her_idx, h->code = code, h->since_ms = now, h->hide_ms = now + L::kHideEveryMs;
    const std::uintptr_t bag = BagAt(idx);
    double p[3] = {};
    if (bag && mem::Read(bag + kPos, p, sizeof(p)))
        for (int a = 0; a < 3; ++a) h->at[a] = static_cast<float>(p[a]);
    std::uint64_t order = 0;
    const bool order_read = bag && mem::Rd(bag + kMission, order);
    LtVisible(idx, false);
    x->owner = R::Owner::guest, x->owner_req = 0;
    LtPublish();
    ++g_lt_held;
    if (found_far) ++g_lt_far;
    LtLog("her pick-up of piece sid %u (NameCode 0x%08X, her slot #%u): HIS piece #%d at (%.2f, %.2f, %.2f)%s HELD for her: hidden where it lies, owner the guest, "
          "nothing deleted%s (his piece's order key 0x%llX%s)",
          sid, code, her_idx, idx, static_cast<double>(h->at[0]), static_cast<double>(h->at[1]), static_cast<double>(h->at[2]),
          found_far ? " (outside his census: found by the far search)" : "", g_lt_guard ? "; his pick-up of it is refused" : "", static_cast<unsigned long long>(order),
          order_read ? "" : ", not read");
    LtSend(L::Picked::held, her_idx, sid, code);
    return true;
}
// One hold ends (`step` says why); his piece shown (moved first for `move`).
void LtEnd(L::Hold& h, L::Step step, const R::Piece* q, double now) {
    const char* why = "";
    bool moved = false;
    if (step == L::Step::move && q) {
        moved = FollowPlace(h.host_idx, h.code, *q, &why);
        if (!moved) LtLog("piece sid %u: her drop at (%.2f, %.2f, %.2f): his piece #%d NOT moved there (%s): shown again where it lay", h.sid,
                          static_cast<double>(q->pos[0]), static_cast<double>(q->pos[1]), static_cast<double>(q->pos[2]), h.host_idx, why);
    }
    if (step != L::Step::took) LtVisible(h.host_idx, true);
    if (R::Entry* x = g_table.Find(h.sid))
        if (x->owner == R::Owner::guest) x->owner = R::Owner::none, x->owner_req = 0;
    if (moved) {
        ++g_lt_moved;
        double back[3] = {};
        const std::uintptr_t bag = BagAt(h.host_idx);
        const bool rb = bag && mem::Read(bag + kPos, back, sizeof(back));
        const float bf[3] = {static_cast<float>(back[0]), static_cast<float>(back[1]), static_cast<float>(back[2])};
        const double err = rb ? R::Dist(bf, q->pos) : -1;
        // from now on #36's moved piece: his pick-up of it asks her game to delete hers (TAKE)
        R::Give* g = (g_give_on && g_give_peer && !g_gives.Find(q->idx, q->code)) ? g_gives.New() : nullptr;
        if (g) {
            *g = R::Give{};
            g->used = true, g->her_idx = q->idx, g->code = q->code, g->sid = h.sid, g->made = false, g->host_idx = h.host_idx, g->st = R::GiveSt::lying,
            g->moves = 1, g->seen_ground = true;
            std::memcpy(g->at, q->pos, sizeof(g->at));
        }
        LtLog("piece sid %u: she put hers down at (%.2f, %.2f, %.2f): HIS piece #%d moved there with the game's baggage setter and shown (read back %.2f m from hers)%s",
              h.sid, static_cast<double>(q->pos[0]), static_cast<double>(q->pos[1]), static_cast<double>(q->pos[2]), h.host_idx, err,
              g ? "; from now on #36's moved piece (his pick-up of it asks her game to delete hers)" : g_give_on ? "" : " (cargo_give off: no TAKE when he picks it up)");
    } else if (step == L::Step::took) {
        ++g_lt_took;
        R::Give* g = g_give_on ? g_gives.New() : nullptr;
        if (g) {
            *g = R::Give{};
            g->used = true, g->her_idx = h.her_idx, g->code = h.code, g->sid = h.sid, g->made = false, g->host_idx = h.host_idx, g->st = R::GiveSt::taken;
            std::memcpy(g->at, h.at, sizeof(g->at));
            g->take_id = 0x50000000u | (++g_lt_take_seq & 0x0FFFFFFFu), g->take_tries = 0;
            SendTake(*g, now);
        }
        LtLog("piece sid %u: he picked up his held piece #%d anyway (the can-move refusal did not apply): the hold ends; %s", h.sid, h.host_idx,
              g ? "TAKE asks her game to delete her copy (one owner: the one who holds it)" : "cargo_give is off: her copy stays (two pieces)");
    } else {
        ++g_lt_shown;
        LtLog("piece sid %u: %s: his piece #%d shown again where it lay (%.2f, %.2f, %.2f)", h.sid,
              step == L::Step::show ? "her copy left her Sam (delivered, stored, or her census lost it) or his piece is not readable" : "the hold ends", h.host_idx,
              static_cast<double>(h.at[0]), static_cast<double>(h.at[1]), static_cast<double>(h.at[2]));
    }
    LtSend(L::Picked::released, h.her_idx, h.sid, h.code);
    h = L::Hold{};
    LtPublish();
}
// The host's 250 ms pass (after the drain: her newest census is in g_rx; before the give).
void LostTick(double now) {
    if (g_role == 2) {  // her 5 s re-reads of her piece's order key
        for (LtOrder& o : g_lt_due) {
            if (!o.used || now < o.due_ms) continue;
            const std::uintptr_t bag = BagAt(o.idx);
            std::uint64_t m = 0;
            const bool rd = bag && HerRead(o.idx, o.code).known && mem::Rd(bag + kMission, m);
            if (rd && m && m != o.mission) ++g_lt_gained;
            LtLog("her piece #%u NameCode 0x%08X 5 s after her pick-up: order key %s0x%llX (at the host's answer 0x%llX): %s", o.idx, o.code, rd ? "" : "NOT read ",
                  static_cast<unsigned long long>(m), static_cast<unsigned long long>(o.mission), rd ? L::OrderKeyText(o.mission, true, m) : "her slot is not that piece any more");
            o = LtOrder{};
        }
        return;
    }
    if (!g_lt_on || !g_holds.Count()) {
        const unsigned r = g_lt_refusals.load();
        if (r != g_lt_refusals_logged) g_lt_refusals_logged = r;
        return;
    }
    const unsigned r = g_lt_refusals.load();
    if (r != g_lt_refusals_logged && now >= g_lt_refusal_log_ms) {  // one line per 10 s at most (the game asks every frame while he is near)
        LtLog("the game's can-move check refused %u move(s) of a held piece (NameCode 0x%08X): his pick-up of a piece held for her (%u in all)", r - g_lt_refusals_logged,
              g_lt_last_code.load(), r);
        g_lt_refusals_logged = r;
        g_lt_refusal_log_ms = now + 10000;
    }
    const bool fresh = g_have_rx && now - g_rx_ms < kStaleMs;
    for (L::Hold& h : g_holds.h) {
        if (!h.used) continue;
        const R::Where his = LiveWhereAt(h.host_idx, h.code);
        const R::Piece* q = HerPiece(h.her_idx, h.code, now);
        const L::Her her = L::HerOf(fresh, q != nullptr, q && (q->flags & R::kHeld));
        const L::Step st = L::StepOf(h, her, his, now);
        if (st == L::Step::none) continue;
        if (st == L::Step::hide) {
            h.hide_ms = now + L::kHideEveryMs;
            LtVisible(h.host_idx, false);
            continue;
        }
        LtEnd(h, st, q, now);
    }
}
// The link went / her world was loaded again: every hold ends, his pieces shown again where they lay.
void LostReleaseAll(const char* why) {
    if (g_role != 1 || !g_holds.Count()) return;
    unsigned n = 0;
    for (L::Hold& h : g_holds.h) {
        if (!h.used) continue;
        LtVisible(h.host_idx, true);
        if (R::Entry* x = g_table.Find(h.sid))
            if (x->owner == R::Owner::guest) x->owner = R::Owner::none, x->owner_req = 0;
        ++n, ++g_lt_shown;
        h = L::Hold{};
    }
    LtPublish();
    LtLog("%s: %u held piece(s) of his shown again where they lay (nothing was deleted)", why, n);
}
// His world was loaded again: his slots are not valid any more; nothing to show (his pieces lie where his save has them).
void LostForget(const char* why) {
    if (g_role != 1 || !g_holds.Count()) return;
    const unsigned n = g_holds.Count();
    g_holds.Clear();
    LtPublish();
    LtLog("%s: %u hold(s) forgotten (his pieces lie where his save has them)", why, n);
}
// The guest: the host's answer to her pick-up. Her piece's order key now and before (the census' read); re-read in 5 s.
void OnPicked(const L::PickedMsg& m, double now) {
    ++g_lt_rx;
    const std::uintptr_t bag = BagAt(m.her_idx);
    std::uint64_t ord = 0;
    const bool rd = m.verdict == L::Picked::held && bag && HerRead(m.her_idx, m.code).known && mem::Rd(bag + kMission, ord);
    bool before_known = false;
    std::uint64_t before = 0;
    for (const LtOrder& o : g_lt_ground)
        if (o.used && o.idx == m.her_idx && o.code == m.code) before_known = true, before = o.mission;
    if (m.verdict != L::Picked::held) {
        LtLog("the host's answer for her piece #%u NameCode 0x%08X (sid %u): %s", m.her_idx, m.code, m.sid, L::PickedText(m.verdict));
        return;
    }
    LtLog("the host's answer for her pick-up of her piece #%u NameCode 0x%08X (sid %u): %s; her piece's order key %s0x%llX (before her pick-up %s0x%llX): %s", m.her_idx,
          m.code, m.sid, L::PickedText(m.verdict), rd ? "" : "NOT read ", static_cast<unsigned long long>(ord), before_known ? "" : "not read, ",
          static_cast<unsigned long long>(before), rd ? L::OrderKeyText(before, before_known, ord) : "-");
    if (rd && ord && ord != before) ++g_lt_gained;
    g_lt_mine[g_lt_mine_next++ % 16] = LtMine{static_cast<int>(m.her_idx), m.code};  // round 50 (r14): guest_state leaves it out of her saved pack
    for (LtOrder& o : g_lt_due)
        if (!o.used) {
            o.used = true, o.idx = m.her_idx, o.code = m.code, o.mission = ord, o.due_ms = now + L::kOrderCheckMs;
            break;
        }
}

void Drain(double now) {
    std::uint8_t b[link::kWorldCargoMax];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    while (link::PopWorldCargo(b, sizeof(b), n, gen)) {
        if (gen != g_link_gen) {  // round 43 review fix: a new link session (a rejoin): the old session's answers never match
            if (g_link_gen) {
                Log("[wcargo] %s: a new link session (%u -> %u): %s", RoleName(), g_link_gen, gen,
                    g_role == 1 ? "the answered requests of the last one are dropped" : "the answers seen in the last one are forgotten");
                if (g_role == 1) g_table.ClearAnswers();
                else g_answered.Clear();
            }
            g_link_gen = gen;
        }
        switch (R::TypeOf(b, n)) {
            case 1: {
                R::Census c;
                if (!R::DecodeCensus(b, n, c) || ((c.flags & R::kFromHost) != 0) != (g_role == 2)) {
                    ++g_rx_bad;
                    break;
                }
                const bool world_changed = g_have_rx && c.world != g_rx.world;
                if (world_changed) ClearProps("the partner's world was loaded again");
                if (world_changed && g_role == 2) FollowReset("the host's world was loaded again");
                if (g_role == 1) {  // GitHub issue #36 (review fix, round 12: seen across a link drop too)
                    if (g_give_her_world_known && c.world != g_give_her_world) LostReleaseAll("her world was loaded again"), GiveHerWorld("her world was loaded again");
                    g_give_her_world = c.world, g_give_her_world_known = true;
                }
                const bool first = !g_have_rx || world_changed;
                g_rx = c, g_have_rx = true, g_rx_ms = now;
                ++g_rx_census;
                if (first || g_rx_census <= 3)
                    Log("[wcargo] %s: %s's census #%u: %u piece(s) on the ground within %.0f m of %s's Sam (its world serial %u)", RoleName(), Partner(), c.seq, c.n,
                        static_cast<double>(c.radius), Partner(), c.world);
                if (g_role == 1) {
                    R::Events ev;
                    g_table.Merge(R::kGuestW, c.p, c.n, c.world, c.sam, c.radius, &ev);
                    LogEvents(ev);
                    HerCopyClaims(ev);
                }
                break;
            }
            case 2: {
                R::Request r;
                if (g_role != 1 || !R::DecodeRequest(b, n, r)) {
                    ++g_rx_bad;
                    break;
                }
                ++g_rx_req;
                SendAnswer(HostClaim(r));
                break;
            }
            case 3: {
                R::Answer a;
                if (g_role != 2 || !R::DecodeAnswer(b, n, a)) {
                    ++g_rx_bad;
                    break;
                }
                OnAnswer(a);
                break;
            }
            case R::kTypeTake: {  // GitHub issue #36 (cargo_give): the host picked up the real piece made / moved for her piece
                R::Take t;
                if (g_role != 2 || !g_give_on || !R::DecodeTake(b, n, t)) {
                    ++g_rx_bad;
                    break;
                }
                OnTake(t);
                break;
            }
            case R::kTypeTaken: {
                R::Taken a;
                if (g_role != 1 || !g_give_on || !R::DecodeTaken(b, n, a)) {
                    ++g_rx_bad;
                    break;
                }
                OnTaken(a, now);
                break;
            }
            case L::kTypePicked: {  // round 50 (r14, lost_take): the host's answer to her pick-up of a piece both worlds have
                L::PickedMsg m;
                if (g_role != 2 || !g_lt_on || !L::DecodePicked(b, n, m)) {
                    ++g_rx_bad;
                    break;
                }
                OnPicked(m, now);
                break;
            }
            case R::kTypeGiveHello: {
                if (g_role != 1 || !R::DecodeGiveHello(b, n, nullptr)) {
                    ++g_rx_bad;
                    break;
                }
                g_give_hello_rx = now;  // counted even with the give off here (the status says she has it)
                break;
            }
            default:  // round 43: the hand-over's types 4 / 5 (G69), the delivery's 6 / 7 (G67), the vehicle cargo's 8 (G71), THEFT 9 (G73)
                if (!(g_hand_fn && g_hand_fn(b, n, now)) && !(g_dlv_fn && g_dlv_fn(b, n, now)) && !(g_veh_fn && g_veh_fn(b, n, now)) &&
                    !(g_theft_fn && g_theft_fn(b, n, now)))
                    ++g_rx_bad;
                break;
        }
    }
}

void PeerLost(const char* why) {
    if (g_have_rx || g_props_made || g_table.Count()) Log("[wcargo] %s: %s: the partner's props go%s", RoleName(), why, g_role == 1 ? ", the guest's pieces leave the table, her grants are revoked" : "");
    ClearProps(why);
    if (g_role == 2) FollowReset(why);
    if (g_role == 1) GivePeerLost(why);  // GitHub issue #36 (review fix, round 12): gives kept across a link drop
    if (g_role == 1) LostReleaseAll(why);  // round 50 (r14, lost_take): his held pieces shown again where they lay
    g_give_hello_rx = -1e18, g_give_hello_tx = -1e18;
    g_have_rx = false;
    g_have_sent = false;
    if (g_role == 1) {
        R::Events ev;
        g_table.LinkLost(&ev);
        for (unsigned i = 0; i < ev.n; ++i)
            if (ev.e[i].kind == R::Event::revoke) ++g_revokes;
    }
    for (Pending& q : g_pending) q = Pending{};
    g_answered.Clear();
}

const char* StatusLine(char* out, std::size_t cap) {
    unsigned ho = 0, go = 0, gr = 0, live = 0;
    g_table.Owners(&ho, &go, &gr);
    for (const Prop& p : g_props) live += p.used ? 1u : 0u;
    std::uint64_t rx = 0, dropped = 0;
    link::WorldCargoCounts(&rx, &dropped);
    Put(out, cap,
        "%s: %s; partner takes BAG1: %s; census: %u read(s), %u sent (last %u piece(s)); partner's census: %u received (%u piece(s), %s), %u bad; props: %u live, %u made, "
        "%u failed, %u removed, read-back error max %.3f m%s%s; table: %u entr(y/ies), owners %u the host / %u the guest / %u on the ground, %u full; requests: %u (%u granted, %u "
        "refused), %u revoke(s), %u host pick-up(s); test grant %s; link: %llu BAG1 received, %llu dropped; follow (issue #31): %s, %u parked / %u placed / %u hers / %u "
        "lost now, %u park(s), %u place(s), %u release(s), %u failed, read-back error max %.3f m; made copies (cargo_spawn): %s, %u making, %u asked, %u made, %u late, "
        "%u refused, %u deleted, %u kept, %u adopted; lost take: %s, %u held now, %u held, %u far, %u moved to her drop, %u shown again, %u taken by him, %u not his, "
        "%u refused, %u can-move refusal(s), %u answer(s) rx, %u order key(s) gained",
        RoleName(), g_on ? "on" : g_off_why, g_peer ? "yes" : "no", g_reads, g_sent, g_local_census.n, g_rx_census, g_have_rx ? g_rx.n : 0,
        g_have_rx ? "current" : "none", g_rx_bad, live, g_props_made, g_props_failed, g_props_removed, g_place_err_max, g_props_off ? "; OFF: " : "",
        g_props_off ? g_props_off_why : "", g_table.Count(), ho, go, gr, g_table.full, g_requests, g_granted, g_refused, g_revokes, g_host_pickups,
        g_test_grant ? "on" : "off", static_cast<unsigned long long>(rx), static_cast<unsigned long long>(dropped),
        g_follow_on ? "on" : g_follow_off_why, g_follows.Count(R::FollowSt::parked), g_follows.Count(R::FollowSt::placed), g_follows.Count(R::FollowSt::hers),
        g_follows.Count(R::FollowSt::lost), g_follow_parks, g_follow_places, g_follow_releases, g_follow_fail, g_follow_err_max, g_spawn_on ? "on" : g_spawn_off_why,
        g_follows.Count(R::FollowSt::making), g_spawn_asked, g_spawn_made, g_spawn_late, g_spawn_refused, g_spawn_unmade, g_spawn_kept, g_spawn_adopted,
        g_lt_on ? (g_role == 1 ? (g_lt_guard ? "on (his pick-up refused)" : "on (no can-move refusal)") : "on") : g_lt_off_why, g_holds.Count(), g_lt_held, g_lt_far,
        g_lt_moved, g_lt_shown, g_lt_took, g_lt_not_his, g_lt_refused, g_lt_refusals.load(), g_lt_rx, g_lt_gained);
    return out;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = R::GateOf(g_role, cfg.host_save, cfg.world_cargo ? 1 : 0);
    if (g_role == 0) return;
    g_off_why = R::GateText(g_gate);
    {
        LARGE_INTEGER qpc{};
        QueryPerformanceCounter(&qpc);
        g_req_nonce = R::RequestNonce(static_cast<std::uint64_t>(qpc.QuadPart) ^ (static_cast<std::uint64_t>(GetCurrentProcessId()) << 32));
    }
    if (g_gate == R::Gate::on) {
        g_sites_ok = CheckSites();
        g_on = g_sites_ok;
    }
    // GitHub issue #31: the guest's own copy follows the host's piece (cargo_follow; the guest only: her sandbox world)
    g_follow_want = g_role == 2 && cfg.cargo_follow;
    g_follow_off_why = g_role != 2 ? "the host's world is never moved (his side keeps props)" : !cfg.cargo_follow ? "off (cargo_follow=0)" : !g_on ? "off (world cargo off)" : "";
    if (g_follow_want && g_on) g_follow_on = CheckFollowSites();
    if (g_role == 2)
        Log("[wcargo] guest: her copy follows the host's piece (issue #31, cargo_follow): %s", g_follow_on ? "on (her own copy is hidden while he carries his, moved to where he puts it down)" : g_follow_off_why);
    // the v1.0.6 Local test report: a piece of his with no copy of hers made in her sandbox (cargo_spawn; the guest, with the follow)
    g_spawn_want = g_role == 2 && cfg.cargo_spawn;
    g_spawn_off_why = !cfg.cargo_spawn ? "off (cargo_spawn=0)" : !g_follow_on ? "off (the follow is off)" : "";
    if (g_spawn_want && g_follow_on) g_spawn_on = CheckSpawnSites();
    if (g_role == 2)
        Log("[wcargo] guest: a piece of the host's with no copy in her world (cargo_spawn): %s",
            g_spawn_on ? "on (made as a real piece of her world at his piece's place with the game's CreateBaggage, deleted when he picks his up; her sandbox only)" : g_spawn_off_why);
    // GitHub issue #36: her drop is a real piece for the host (cargo_give, both games). The host moves his piece (the transform
    // setter, byte-checked with the follow's) or makes one (CreateBaggage, byte-checked with cargo_spawn's); the guest needs none.
    g_give_want = cfg.cargo_give;
    g_give_off_why = !cfg.cargo_give ? "off (cargo_give=0)" : !g_on ? "off (world cargo off)" : "";
    if (g_give_want && g_on) {
        if (g_role == 1) {
            const bool fs = CheckFollowSites(), ss = fs && CheckSpawnSites();
            g_give_on = fs && ss;
            if (!g_give_on) g_give_off_why = !fs ? "off (the baggage setter's byte checks failed)" : "off (CreateBaggage's byte checks failed)";
        } else {
            g_give_on = true;
        }
    }
    Log("[wcargo] %s: her drop a real piece for the host (issue #36, cargo_give): %s", RoleName(),
        !g_give_on ? g_give_off_why
        : g_role == 1 ? "on (a piece she puts down near his Sam: his own piece moved there, or a real one made there; his pick-up deletes hers)"
                      : "on (her GIVE hello goes out; the host's TAKE deletes her piece when he picks up his)");
    // round 50 (r14, lost_take, both games): her pick-up of a piece both worlds have holds his piece for her. The host hides it with
    // the follow's checked entity getter and SetVisible, moves it with the follow's checked setter, refuses his pick-up through the
    // can-move check's detour (mule_theft's checked site; a miss: no refusal, his pick-up ends the hold instead)
    g_lt_want = cfg.lost_take;
    if (g_lt_want && !g_on) g_lt_off_why = "off (world cargo off)";
    if (g_lt_want && g_on) {
        if (g_role == 1) {
            g_lt_on = CheckFollowSites();
            if (!g_lt_on) g_lt_off_why = "off (the baggage setter's / entity's byte checks failed)";
            else g_lt_guard = LtHook();
        } else {
            g_lt_on = true;
        }
    }
    Log("[wcargo] %s: lost take (her pick-up of a piece both worlds have holds his piece for her, lost_take): %s", RoleName(),
        !g_lt_on ? g_lt_off_why
        : g_role == 1 ? (g_lt_guard ? "on (his piece hidden where it lies, nothing deleted; his pick-up of it refused by the game's can-move check 0x142CD2390; her drop moves it there)"
                                    : "on, WITHOUT the can-move refusal (see above: his pick-up of a held piece ends the hold and asks her game to delete hers)")
                      : "on (the host's answers and her piece's order key are logged)");
    Log("[wcargo] %s: world cargo %s%s", RoleName(), g_on ? "on" : "off: ", g_on ? (g_role == 1 ? " (cargo on the ground near each Sam drawn in the other world; the host keeps the cargo table)"
                                                                                        : " (cargo on the ground near each Sam drawn in the other world; pick-ups of the host's pieces are requests to him)")
                                                                     : g_off_why);
}

bool Takes() noexcept { return g_on; }
bool LostTakeOn() noexcept { return g_lt_on; }
// Round 50 (r14, guest_state.cpp): her pieces the host holds for her (lost_take), still taken by her (fault-free reads).
int HeldForHer(std::uint32_t* codes, std::uint32_t* idxs, int cap) noexcept {
    int n = 0;
    if (g_role != 2 || !codes || !idxs) return 0;
    for (const LtMine& m : g_lt_mine) {
        if (m.idx < 0 || n >= cap) continue;
        const R::HerView v = HerRead(m.idx, m.code);
        if (v.known && v.taken) codes[n] = m.code, idxs[n] = static_cast<std::uint32_t>(m.idx), ++n;
    }
    return n;
}  // round 50 (r14): lost_take on here (scene CAPS3 kCap3LostTake)

void Tick(double now_ms) noexcept {
    if (!g_on) return;
    const bool peer = scene::PeerTakesWorldCargo();
    if (peer != g_peer) {
        if (peer) Log("[wcargo] %s: %s takes BAG1 (scene CAPS kCap2WorldCargo): the census goes out", RoleName(), Partner());
        else PeerLost("the partner no longer takes BAG1 (the link went)");
        g_peer = peer;
        g_peer_said_no = false;
    }
    if (!peer && !g_peer_said_no && scene::PeerHelloKnown()) {
        static double since = 0;
        if (!since) since = now_ms;
        if (now_ms - since > 10000) {  // CAPS follows the HELLO; an older build sends none
            g_peer_said_no = true;
            since = 0;
            Log("[wcargo] %s: %s's build does not take BAG1 (no kCap2WorldCargo in its scene CAPS): nothing is sent to it, nothing drawn from it", RoleName(), Partner());
        }
    }
    std::uint32_t load = 0;
    const bool in_world = coop::WorldReady(&load);
    if (!in_world) {
        if (g_have_rx || g_n_local) {
            ClearProps("this game left the world (loading, the title)");
            g_have_rx = false, g_n_local = 0;
        }
        return;
    }
    const std::uint32_t world = coop::LocalWorldSerial();
    if (g_world_known && world != g_world) {
        ClearProps("this game's world was loaded again");
        g_memo.Clear();
        g_have_sent = false;
        if (g_role == 2) FollowHerWorld();  // issue #31: her copies lie where her save has them again
        if (g_role == 1) GiveReset("his world was loaded again", true);  // issue #36: his slots are not valid any more
        if (g_role == 1) LostForget("his world was loaded again");        // round 50 (r14, lost_take): his slots are not valid any more
    }
    g_world = world, g_world_known = true;
    if (now_ms >= g_next_census) {
        g_next_census = now_ms + 1000;
        CensusTick(now_ms);
    }
    if (now_ms < g_next_tick) return;
    g_next_tick = now_ms + kTickMs;
    if (peer) Drain(now_ms);
    if (peer) LostTick(now_ms);  // round 50 (r14, lost_take): before the give (her drop of a held piece becomes #36's moved piece)
    if (peer) GiveHello(now_ms), GiveTick(now_ms);  // issue #36 (cargo_give): the guest's hello; the host's real pieces for her drops
    if (g_role == 2 && peer) FollowTick(now_ms);  // issue #31: before the props (a followed piece gets no prop)
    PropsTick(now_ms);
    if (g_role == 2 && peer)  // her unanswered requests go again (the same id: the same answer)
        for (Pending& q : g_pending) {
            if (!q.id || now_ms - q.sent_ms < kRequestRetryMs) continue;
            if (q.tries >= kRequestTries) {
                Log("[wcargo] guest: request #%u for piece sid %u: no answer after %u tries: given up", q.id, q.sid, q.tries);
                q = Pending{};
                continue;
            }
            SendRequest(q, now_ms);
        }
}

void SetGrantHandler(GrantFn fn) noexcept { g_grant_fn = fn; }
void SetAnswerHandler(AnswerFn fn) noexcept { g_answer_fn = fn; }

bool RequestPickup(std::uint16_t sid, std::uint32_t code, const float pos[3], std::uint32_t* req_id) noexcept {
    if (!g_on || g_role != 2 || !g_peer) return false;
    Pending* slot = nullptr;
    for (Pending& q : g_pending)
        if (!q.id) {
            slot = &q;
            break;
        }
    if (!slot) slot = &g_pending[0];
    *slot = Pending{};
    slot->id = R::NextRequestId(g_req_nonce, g_req_count), slot->sid = sid, slot->code = code;
    if (pos) std::memcpy(slot->pos, pos, sizeof(slot->pos));
    if (!SendRequest(*slot, link::NowMsPrecise())) {
        *slot = Pending{};
        return false;
    }
    if (req_id) *req_id = slot->id;
    Log("[wcargo] guest: pick-up request #%u sent to the host for his piece sid %u (NameCode 0x%08X) at (%.2f, %.2f, %.2f)", slot->id, sid, code,
        static_cast<double>(slot->pos[0]), static_cast<double>(slot->pos[1]), static_cast<double>(slot->pos[2]));
    return true;
}

bool ReleaseGrant(std::uint16_t sid, const char* why) noexcept {
    if (g_role != 1) return false;
    R::Entry* x = g_table.Find(sid);
    if (!x || x->owner != R::Owner::guest) return false;
    x->owner = R::Owner::none, x->owner_req = 0;
    Log("[wcargo] host: table: piece sid %u: the guest's grant ends (%s): nobody owns it", sid, why ? why : "released");
    return true;
}

void SetHandHandler(HandFn fn) noexcept { g_hand_fn = fn; }
void SetDeliveryHandler(HandFn fn) noexcept { g_dlv_fn = fn; }
void SetProxySidFn(ProxySidFn fn) noexcept { g_proxy_sid_fn = fn; }
void SetVehicleHandler(HandFn fn) noexcept { g_veh_fn = fn; }
void SetTheftHandler(HandFn fn) noexcept { g_theft_fn = fn; }
void SetCarrierSkipFn(SkipFn fn) noexcept { g_skip_fn = fn; }
void SetSharedCarrierFn(CarrierFn fn) noexcept { g_car_fn = fn; }
void SetSeatPackFn(SeatFn fn) noexcept { g_seat_fn = fn; }
wcargorules::Where LiveWhere(int idx, std::uint32_t code) noexcept {
    if (!g_on) return R::Where::unknown;
    return LiveWhereAt(idx, code);
}

std::uint16_t PlaceVehicle(std::uint16_t idx, std::uint32_t code, const float pos[3], std::uint8_t model, std::uint8_t kase, std::uint32_t vehicle,
                           bool* granted) noexcept {
    if (granted) *granted = false;
    if (g_role != 1 || !g_on) return 0;
    R::Events ev;
    const bool had = g_table.BySlot(R::kHostW, idx, code) != nullptr;
    R::Entry* x = g_table.PlaceVehicle(idx, code, pos, model, kase, vehicle, &ev);
    LogEvents(ev);
    if (!x) return 0;
    if (!had) Log("[wcargo] host: table: piece sid %u (NameCode 0x%08X) lies in his shared vehicle 0x%X", x->sid, code, vehicle);
    if (granted) *granted = x->owner == R::Owner::guest;
    return x->sid;
}

bool LeftVehicle(std::uint16_t idx, std::uint32_t code, const char* why) noexcept {
    if (g_role != 1 || !g_on) return false;
    R::Events ev;
    const R::Entry* x = g_table.BySlot(R::kHostW, idx, code);
    const std::uint16_t sid = x ? x->sid : 0;
    if (!g_table.LeftVehicle(idx, code, &ev)) return false;
    Log("[wcargo] host: table: piece sid %u (NameCode 0x%08X) left his shared vehicle (%s)", sid, code, why ? why : "gone");
    LogEvents(ev);
    return true;
}

bool SendBag(const std::uint8_t* b, std::size_t n, const char* what) noexcept {
    if (!g_on || !g_peer) return false;
    return Send(b, n, what ? what : "BAG1 message");
}

bool SendRevoke(std::uint16_t sid, std::uint32_t code) noexcept {
    if (!g_on || !g_peer || g_role != 1) return false;
    R::Answer a;
    a.verdict = R::Verdict::revoked, a.owner = R::Owner::none, a.req = 0, a.sid = sid, a.code = code;
    if (const R::Entry* x = g_table.Find(sid)) a.owner = x->owner;
    SendAnswer(a);
    return true;
}

int HostGranted(std::uint16_t sid, double* rx_ms) noexcept {
    if (rx_ms) *rx_ms = g_rx_ms;
    if (g_role != 2 || !g_have_rx || !sid) return -1;
    for (unsigned i = 0; i < g_rx.n; ++i)
        if (g_rx.p[i].sid == sid) return (g_rx.p[i].flags & R::kOwnGuest) ? 1 : 0;
    return -1;
}

bool TableEntry(std::uint16_t sid, wcargorules::Entry* out) noexcept {
    if (g_role != 1 || !out) return false;
    const R::Entry* x = g_table.Find(sid);
    if (!x) return false;
    *out = *x;
    return true;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    char line[1400];
    if (op == 0) {
        Log("[wcargo] status (%s)", StatusLine(line, sizeof(line)));
        if (g_role == 1)
            for (const R::Entry& x : g_table.e) {
                if (!x.used) continue;
                Log("[wcargo] status:   sid %u NameCode 0x%08X %s at (%.2f, %.2f, %.2f): host slot %d%s, guest slot %d%s, owner %s", x.sid, x.code, ModelText(x.model),
                    static_cast<double>(x.pos[0]), static_cast<double>(x.pos[1]), static_cast<double>(x.pos[2]), x.idx[R::kHostW], x.held[R::kHostW] ? " (on his Sam)" : "",
                    x.idx[R::kGuestW], x.held[R::kGuestW] ? " (on her Sam)" : "", R::OwnerText(x.owner));
            }
        // GitHub issue #36 (cargo_give)
        if (g_role == 1)
            Log("[wcargo] status: give (issue #36): %s; her GIVE hello %s; %u making / %u lying / %u taken now; %u made, %u moved, %u put again, %u taken by him, %u TAKE(s) "
                "sent, %u answered, %u made deleted (she took hers back / it left), %u moved left his, %u ended, %u deleted at a reset, %u failed; %u piece(s) of hers "
                "marked given, %u made piece(s) left in his world at her loads",
                g_give_on ? "on" : g_give_off_why, g_give_peer ? "fresh" : "none", g_gives.Count(R::GiveSt::making), g_gives.Count(R::GiveSt::lying),
                g_gives.Count(R::GiveSt::taken), g_give_made, g_give_moved, g_give_again, g_give_taken, g_give_takes, g_give_answers, g_give_unmade, g_give_left, g_give_ended,
                g_give_reset_unmade, g_give_fail, g_given.n, g_give_kept_world);
        else
            Log("[wcargo] status: give (issue #36): %s; TAKE(s) from the host: %u (%u deleted, %u her proxy left to the hand-over, %u not there, %u refused, %u failed)",
                g_give_on ? "on" : g_give_off_why, g_take_rx, g_take_deleted, g_take_proxy, g_take_gone, g_take_refused, g_take_failed);
        unsigned ho = 0, go = 0, gr = 0;
        g_table.Owners(&ho, &go, &gr);
        return Put(msg, cap, "world cargo: %u sent, %u received, %u prop(s) made; table %u (owners %u host, %u guest)", g_sent, g_rx_census, g_props_made, g_table.Count(),
                   ho, go),
               true;
    }
    if (!g_on) return Put(msg, cap, "world cargo: off (%s)", g_off_why), false;
    if (op == 1) {
        if (!coop::WorldReady(nullptr)) return Put(msg, cap, "world cargo: not in the world"), false;
        const double now = link::NowMsPrecise();  // round 43 review fix: the tick's clock
        unsigned in_use = 0;
        if (!BuildCensus(now, &in_use)) return Put(msg, cap, "world cargo: no local Sam"), false;
        const R::Census& c = g_local_census;
        Log("[wcargo] %s: census now: %u piece(s) on the ground within %.0f m of this Sam (%u near read, %u in use in this world)", RoleName(), c.n, static_cast<double>(c.radius),
            g_n_local, in_use);
        for (unsigned i = 0; i < c.n; ++i) {
            const R::Piece& p = c.p[i];
            Log("[wcargo] %s:   piece #%u NameCode 0x%08X %s (case %u, volume %u, +0x21 %u), life %d, at (%.2f, %.2f, %.2f), %.1f m%s%s%s", RoleName(), p.idx, p.code,
                ModelText(p.model), p.kase, p.vol, p.use, p.life == 0xFF ? -1 : p.life, static_cast<double>(p.pos[0]), static_cast<double>(p.pos[1]),
                static_cast<double>(p.pos[2]), R::Dist(p.pos, c.sam), (p.flags & R::kHeld) ? ", on this Sam (picked up)" : "",
                (p.flags & R::kFromSam) ? ", dropped by this player" : "", (p.flags & R::kOrder) ? ", order cargo" : "");
        }
        return Put(msg, cap, "world cargo: census %u piece(s)", c.n), true;
    }
    if (op == 2) {
        if (g_role != 2) return Put(msg, cap, "world cargo 2: the guest asks the host (this is the host)"), false;
        if (!g_peer) return Put(msg, cap, "world cargo 2: the host does not take BAG1"), false;
        if (!g_have_rx) return Put(msg, cap, "world cargo 2: no census from the host yet"), false;
        const unsigned want = v[1] > 0 ? static_cast<unsigned>(v[1]) : 0;
        int best = -1;
        double bd = 1e18;
        for (int pass = 0; pass < 2 && best < 0; ++pass)  // the nearest drawn prop first (her view of his piece), then any
            for (unsigned i = 0; i < g_rx.n; ++i) {
                const R::Piece& p = g_rx.p[i];
                if (want ? p.sid != want : (p.flags & R::kHeld) != 0) continue;
                bool drawn = false;
                for (const Prop& s : g_props) drawn = drawn || (s.used && s.idx == p.idx && s.code == p.code);
                if (!want && pass == 0 && !drawn) continue;
                const double d = g_have_sam ? R::Dist(p.pos, g_sam) : 0;
                if (d < bd) bd = d, best = static_cast<int>(i);
            }
        if (best < 0) return Put(msg, cap, "world cargo 2: no such host piece in his census"), false;
        const R::Piece& p = g_rx.p[best];
        std::uint32_t id = 0;
        if (!RequestPickup(p.sid, p.code, p.pos, &id)) return Put(msg, cap, "world cargo 2: the request was not sent"), false;
        return Put(msg, cap, "world cargo: request #%u for sid %u sent", id, p.sid), true;
    }
    if (op == 3) {
        if (g_role != 1) return Put(msg, cap, "world cargo 3: the host's table only"), false;
        if (!dev::Enabled() || dev::RealSaveRefusal()) return Put(msg, cap, "world cargo 3: dev tools and redirected saves only"), false;
        g_test_grant = v[1] != 0;
        Log("[wcargo] host: test: grants are %s", g_test_grant ? "decided in the table only (world_cargo 3 1: nothing is handed over, no save changes)" : "refused unless the hand-over carries the piece (world_cargo 3 0)");
        return Put(msg, cap, "world cargo: test grant %s", g_test_grant ? "on" : "off"), true;
    }
    if (op == 4) {  // issue #31: the guest's follows
        if (g_role != 2) return Put(msg, cap, "world cargo 4: the guest's follows (this is the host: his world is never moved)"), false;
        if (!g_follow_on) return Put(msg, cap, "world cargo 4: the follow is %s", g_follow_off_why), false;
        unsigned n = 0;
        for (const R::Follow& f : g_follows.f) {
            if (!f.used) continue;
            ++n;
            const R::HerView her = f.her_idx >= 0 ? HerRead(f.her_idx, f.code) : R::HerView{};
            Log("[wcargo] guest: follow status: the host's piece #%u NameCode 0x%08X sid %u, first at (%.2f, %.2f, %.2f): %s; her copy slot %d%s at (%.2f, %.2f, %.2f), "
                "%u place(s); at its first place in her world now: %u piece(s) of that NameCode",
                f.host_idx, f.code, f.sid, static_cast<double>(f.origin[0]), static_cast<double>(f.origin[1]), static_cast<double>(f.origin[2]), R::FollowText(f.st), f.her_idx,
                f.her_idx < 0 ? "" : !her.known ? " (gone)" : her.taken ? " (taken: on her Sam or a holder)" : " (on the ground)", static_cast<double>(her.pos[0]),
                static_cast<double>(her.pos[1]), static_cast<double>(her.pos[2]), f.places, CountAt(f.code, f.origin));
        }
        return Put(msg, cap, "world cargo: %u follow(s): %u parked, %u placed, %u hers", n, g_follows.Count(R::FollowSt::parked), g_follows.Count(R::FollowSt::placed),
                   g_follows.Count(R::FollowSt::hers)),
               true;
    }
    if (op == 5) {  // cargo_spawn's run: the guest is put next to her copy of his piece lying on the ground, facing it (a dev goto)
        if (g_role != 2) return Put(msg, cap, "world cargo 5: the guest's copies (this is the host)"), false;
        if (!g_follow_on) return Put(msg, cap, "world cargo 5: the follow is %s", g_follow_off_why), false;
        const std::uint32_t want = v[1] > 0 && v[1] <= 4294967295.0 ? static_cast<std::uint32_t>(v[1]) : 0;
        const double away = v[2] > 0.3 && v[2] <= 5 ? v[2] : 0.9;
        float sam[3] = {};
        if (!LocalSam(sam)) return Put(msg, cap, "world cargo 5: no local Sam"), false;
        int best = -1;
        R::HerView bh;
        for (unsigned k = 0; k < R::kFollowMax; ++k) {  // a made copy first, then the nearest
            const R::Follow& f = g_follows.f[k];
            if (!f.used || f.st != R::FollowSt::placed || f.her_idx < 0 || (want && f.code != want)) continue;
            const R::HerView h = HerRead(f.her_idx, f.code);
            if (!h.known || h.taken) continue;
            if (best >= 0) {
                const R::Follow& b = g_follows.f[best];
                if (b.made && !f.made) continue;
                if (b.made == f.made && R::Dist(h.pos, sam) >= R::Dist(bh.pos, sam)) continue;
            }
            best = static_cast<int>(k), bh = h;
        }
        if (best < 0) return Put(msg, cap, "world cargo 5: no copy of hers of the host's pieces lies on the ground"), false;
        const R::Follow& f = g_follows.f[best];
        // her spot: on the far side of the piece from his Sam (his census' Sam: never between them, never at his body), else toward hers
        double dx = sam[0] - bh.pos[0], dy = sam[1] - bh.pos[1];
        if (g_have_rx) {
            const double hx = bh.pos[0] - g_rx.sam[0], hy = bh.pos[1] - g_rx.sam[1];
            if (hx * hx + hy * hy > 0.09) dx = hx, dy = hy;
        }
        double len = std::sqrt(dx * dx + dy * dy);
        if (len < 0.05) dx = 1, dy = 0, len = 1;
        const double x = bh.pos[0] + dx / len * away, y = bh.pos[1] + dy / len * away;
        double gz = 0;
        int gr = dev::GroundUnder(x, y, bh.pos[2] + 2.0, bh.pos[2] - 5.0, &gz);
        const double tz = gr > 0 && std::isfinite(gz) ? (gz == 0 ? 0.001 : gz) : static_cast<double>(bh.pos[2]);
        char why[200] = {};
        const bool ok = dev::GotoFacing(x, y, tz, bh.pos[0] - x, bh.pos[1] - y, "next to her copy", why, sizeof(why));
        Log("[wcargo] guest: to her %s copy (slot #%d) of the host's piece #%u NameCode 0x%08X sid %u at (%.2f, %.2f, %.2f): her Sam to (%.2f, %.2f, %.2f), %.1f m from it, "
            "facing it (%s): %s",
            f.made ? "made" : "moved", f.her_idx, f.host_idx, f.code, f.sid, static_cast<double>(bh.pos[0]), static_cast<double>(bh.pos[1]), static_cast<double>(bh.pos[2]), x, y,
            tz, away, gr > 0 ? "the ground there" : "the piece's height", why);
        return Put(msg, cap, "world cargo 5: %s", why), ok;
    }
    if (op == 7) {  // round 50 (r14, lost_take)'s run: the host is put next to his piece held (hidden) for her, facing it (a dev goto)
        if (g_role != 1) return Put(msg, cap, "world cargo 7: the host's held pieces (this is the guest)"), false;
        if (!g_lt_on) return Put(msg, cap, "world cargo 7: lost take is %s", g_lt_off_why), false;
        if (!dev::Enabled()) return Put(msg, cap, "world cargo 7: dev tools only"), false;
        const std::uint32_t want = v[1] > 0 && v[1] <= 4294967295.0 ? static_cast<std::uint32_t>(v[1]) : 0;
        const double away = v[2] > 0.3 && v[2] <= 5 ? v[2] : 0.9;
        float sam[3] = {};
        if (!LocalSam(sam)) return Put(msg, cap, "world cargo 7: no local Sam"), false;
        const L::Hold* best = nullptr;
        for (const L::Hold& h : g_holds.h)
            if (h.used && (!want || h.code == want) && (!best || R::Dist(h.at, sam) < R::Dist(best->at, sam))) best = &h;
        if (!best) return Put(msg, cap, "world cargo 7: no piece of his is held for her"), false;
        double dx = sam[0] - best->at[0], dy = sam[1] - best->at[1];
        double len = std::sqrt(dx * dx + dy * dy);
        if (len < 0.05) dx = 1, dy = 0, len = 1;
        const double x = best->at[0] + dx / len * away, y = best->at[1] + dy / len * away;
        double gz = 0;
        const int gr = dev::GroundUnder(x, y, best->at[2] + 2.0, best->at[2] - 5.0, &gz);
        const double tz = gr > 0 && std::isfinite(gz) ? (gz == 0 ? 0.001 : gz) : static_cast<double>(best->at[2]);
        char why[200] = {};
        const bool ok = dev::GotoFacing(x, y, tz, best->at[0] - x, best->at[1] - y, "next to his held piece", why, sizeof(why));
        Log("[wcargo] host: to his held piece (slot #%d, sid %u) NameCode 0x%08X at (%.2f, %.2f, %.2f): his Sam to (%.2f, %.2f, %.2f), %.1f m from it, facing it (%s); "
            "pieces of that NameCode lying there now: %u: %s",
            best->host_idx, best->sid, best->code, static_cast<double>(best->at[0]), static_cast<double>(best->at[1]), static_cast<double>(best->at[2]), x, y, tz, away,
            gr > 0 ? "the ground there" : "the piece's height", CountAt(best->code, best->at), why);
        return Put(msg, cap, "world cargo 7: %s", why), ok;
    }
    if (op == 6) {  // GitHub issue #36's run: the host is put next to his real piece lying at her piece's place, facing it (a dev goto)
        if (g_role != 1) return Put(msg, cap, "world cargo 6: the host's pieces at her drops (this is the guest)"), false;
        if (!g_give_on) return Put(msg, cap, "world cargo 6: the give is %s", g_give_off_why), false;
        if (!dev::Enabled()) return Put(msg, cap, "world cargo 6: dev tools only"), false;
        const std::uint32_t want = v[1] > 0 && v[1] <= 4294967295.0 ? static_cast<std::uint32_t>(v[1]) : 0;
        const double away = v[2] > 0.3 && v[2] <= 5 ? v[2] : 0.9;
        float sam[3] = {};
        if (!LocalSam(sam)) return Put(msg, cap, "world cargo 6: no local Sam"), false;
        const R::Give* best = nullptr;
        R::HerView bh;
        for (const R::Give& g : g_gives.g) {
            if (!g.used || g.st != R::GiveSt::lying || g.host_idx < 0 || (want && g.code != want)) continue;
            const R::HerView h = HerRead(g.host_idx, g.code);  // his piece (the read is the same in either world)
            if (!h.known || h.taken) continue;
            if (best && R::Dist(h.pos, sam) >= R::Dist(bh.pos, sam)) continue;
            best = &g, bh = h;
        }
        if (!best) return Put(msg, cap, "world cargo 6: no piece of his lies at a piece she put down"), false;
        // his spot: on the far side of the piece from her Sam (her census' Sam), else toward his
        double dx = sam[0] - bh.pos[0], dy = sam[1] - bh.pos[1];
        if (g_have_rx) {
            const double hx = bh.pos[0] - g_rx.sam[0], hy = bh.pos[1] - g_rx.sam[1];
            if (hx * hx + hy * hy > 0.09) dx = hx, dy = hy;
        }
        double len = std::sqrt(dx * dx + dy * dy);
        if (len < 0.05) dx = 1, dy = 0, len = 1;
        const double x = bh.pos[0] + dx / len * away, y = bh.pos[1] + dy / len * away;
        double gz = 0;
        const int gr = dev::GroundUnder(x, y, bh.pos[2] + 2.0, bh.pos[2] - 5.0, &gz);
        const double tz = gr > 0 && std::isfinite(gz) ? (gz == 0 ? 0.001 : gz) : static_cast<double>(bh.pos[2]);
        char why[200] = {};
        const bool ok = dev::GotoFacing(x, y, tz, bh.pos[0] - x, bh.pos[1] - y, "next to his piece at her drop", why, sizeof(why));
        Log("[wcargo] host: to his %s piece (slot #%d) NameCode 0x%08X at her piece #%u's place (%.2f, %.2f, %.2f): his Sam to (%.2f, %.2f, %.2f), %.1f m from it, facing it "
            "(%s): %s",
            best->made ? "made" : "moved", best->host_idx, best->code, best->her_idx, static_cast<double>(bh.pos[0]), static_cast<double>(bh.pos[1]),
            static_cast<double>(bh.pos[2]), x, y, tz, away, gr > 0 ? "the ground there" : "the piece's height", why);
        return Put(msg, cap, "world cargo 6: %s", why), ok;
    }
    return Put(msg, cap,
               "world cargo: 0 status, 1 census, 2 [sid] request (guest), 3 <0|1> test grant (host), 4 the follows (guest), 5 [NameCode] [m] next to her copy (guest), 6 "
               "[NameCode] [m] next to his piece at her drop (host), 7 [NameCode] [m] next to his piece held for her (host, lost_take)"),
           false;
}

}  // namespace st::wcargo
