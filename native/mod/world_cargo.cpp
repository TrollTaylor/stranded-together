// Round 43 (M9 G68): cargo on the ground in both worlds, and the host's cargo table (world_cargo.hpp; the pure part in
// world_cargo_rules.hpp; docs/coop-session.md "World cargo").
#include "world_cargo.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "bag_model.hpp"
#include "cargo_rules.hpp"
#include "cargo_drop_rules.hpp"
#include "cargo_strip.hpp"
#include "delivery.hpp"
#include "delivery_rules.hpp"
#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "give_rules.hpp"
#include "guest_kit.hpp"
#include "guest_state.hpp"
#include "handover.hpp"
#include "handover_rules.hpp"
#include "link.hpp"
#include "log.hpp"
#include "lost_take_rules.hpp"
#include "mule_theft.hpp"
#include "native_ui.hpp"
#include "newgame_together.hpp"
#include "online_gate.hpp"
#include "partner_gear.hpp"
#include "partner_holo.hpp"
#include "store_guard.hpp"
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
constexpr std::uintptr_t kLiCode = 0x34, kLiCase = 0x3B, kLiContents = 0x3C, kLiVolume = 0x3E, kLiLifeDur = 0x54;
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
constexpr std::uintptr_t kCargoId = 0x18;  // the piece's cargo id (a dynamic lost-cargo piece: bit 61)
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
// v1.5.3 (cargo_pick_newest=1, the host): the order of his picked-up pieces in the census (world_cargo_rules.hpp HeldOrder).
bool g_pick_newest = true;
R::HeldOrder g_held_order;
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
    std::uint16_t sid = 0;  // r15: the host's session id (CARRY names it)
    // r16 (B1, cargo_hold_keep): the memo for a load of his save (read at 1 Hz with mem::Rd while her slot still holds it taken):
    // the cargo id +0x18, where it lay when she picked it up, its condition; `left`: her DROP or GONE for it went out (C3)
    std::uint64_t cid = 0;
    float pick[3] = {};
    bool pick_known = false, cond_known = false, material = false, left = false;
    float life = 0, coat = 0, amount = 0;
};
LtMine g_lt_mine[L::kHoldMax];
unsigned g_lt_mine_next = 0;
// r16 (B1, cargo_hold_keep; lost_take_rules.hpp KeepPlan / KeepMatch / KeepNext): after a load of his save (her world serial
// changed) every remembered held pick-up is restored onto her Sam: her new world's twin of the same piece re-taken (the game's
// AddBaggageToPlayerByGameActorId), else a fresh copy given; her CARRY waits for it (at most 45 s)
bool g_keep_want = false, g_keep_vis_ok = false;
const char* g_keep_off_why = "off (cargo_hold_keep=0)";
struct KeepEntry {
    bool used = false;
    L::KeepSt st = L::KeepSt::waiting;
    LtMine m;                 // the memo at the load (m.idx: her slot before it)
    int twin = -1, new_idx = -1;
    bool by_id = false, twin_menu_told = false, released = false, take_failed = false;
    // r16 fixer (review): a take / give the game queued and the keep did not see land yet (KeepLateTick: a late landing is
    // adopted, or deleted when the hold ended or the entry has its copy already)
    bool watch_twin = false, watch_give = false;
    float twin_dist = -1;
    double st_ms = 0, at_m = -1;  // at_m: her Sam's distance from the twin at the take
    const char* why = "";
    std::uint32_t before[256] = {};  // giving: every slot of that NameCode in use before the give (on her Sam or anywhere)
    unsigned nbefore = 0;
};
KeepEntry g_keep[L::kHoldMax];
std::uint32_t g_keep_serial = 0;
double g_keep_since = -1e18;
bool g_keep_open = false;  // a keep list is being restored (its summary and CARRY not sent yet)
struct KeepRestored {      // this world's restored slots (no PICK for them; the guarded 'released' delete)
    bool used = false, given = false;
    int idx = -1;
    std::uint32_t code = 0;
    std::uint16_t sid = 0;
    std::uint64_t cid = 0;
};
KeepRestored g_keep_done[L::kHoldMax];
std::atomic<std::uintptr_t> g_keep_refuse[8] = {};  // twins hidden and refused after a failed re-take (StoryPre's test)
std::atomic<std::uint64_t> g_keep_refuse_cid[8] = {};  // r16 fixer: each refused twin's cargo id +0x18 (a reused slot is not refused)
// r16 fixer (review): a v1.0.10 host with lost_take=1 by hand holds her pieces but has no CARRY re-check (its CAPS3 lack
// kCap3CargoCarry): the keep runs only for a host whose CAPS3 said kCap3CargoCarry this session (kept across a link drop)
bool g_host_carry = false;
double g_keep_cut_shift = 0, g_keep_cut_last = -1;
unsigned g_keep_late_adopted = 0, g_keep_late_deleted = 0, g_keep_cut_waits = 0;
std::atomic<unsigned> g_keep_refuse_n{0}, g_keep_refusals{0};
unsigned g_keep_loads = 0, g_keep_taken = 0, g_keep_given = 0, g_keep_failed = 0, g_keep_skipped = 0, g_keep_rel_deleted = 0, g_keep_lines = 0,
         g_keep_carry_waits = 0;
unsigned KeepPendingN() {
    unsigned n = 0;
    for (const KeepEntry& k : g_keep) n += k.used && !L::KeepDone(k.st) ? 1u : 0u;
    return n;
}
bool KeepRestoredAt(int idx, std::uint32_t code) {
    for (const KeepRestored& r : g_keep_done)
        if (r.used && r.idx == idx && r.code == code) return true;
    return false;
}
// r15 (lost_take on by default): the host's pieces whose hold ended with the piece shown again where it lay (her world loaded
// again, the link went, her copy left her Sam): world_cargo 7's place after the hold (his pad pick-up of it is no longer refused)
struct LtShown {
    bool used = false;
    int host_idx = -1;
    std::uint16_t sid = 0;
    std::uint32_t code = 0;
    float at[3] = {};
};
LtShown g_lt_shown_at[4];
unsigned g_lt_shown_next = 0;
// r15 (B1, CARRY: BAG1 17, lost_take_rules.hpp): the guest sends every piece in her holders (1 Hz and on change) with her world
// serial and world epoch; the host decides her holds from it (held / missing) instead of her census' kHeld list, and re-checks
// every hold after her world changed (RecheckMatch) instead of releasing it.
L::Carry g_carry_rx;  // host: her newest CARRY
bool g_have_carry = false;
double g_carry_rx_ms = -1e18;
unsigned g_carry_rx_n = 0, g_lt_kept = 0, g_lt_rechecks = 0;
L::HerWorldWatch g_her_watch;          // host: her (serial, epoch) from her CARRYs
bool g_recheck_serial_set = false;     // host: her census showed a new world serial: the resolving CARRY must carry it
std::uint32_t g_recheck_serial = 0;
L::EpochCounter g_epoch;               // guest: her world-ready rising edges (and world_cargo 9's raises)
L::Carry g_carry_tx;                   // guest: her newest CARRY sent
double g_carry_tx_ms = -1e18, g_carry_check_ms = 0;
std::uint32_t g_carry_seq = 0;
unsigned g_carry_sent = 0, g_carry_lines = 0;
std::uint8_t g_carry_car_seen[16] = {};  // guest: the non-Sam carrier types her CARRY listed (logged once each)
unsigned g_carry_car_n = 0;
// r15 (B2, cargo_drop, both games; cargo_drop_rules.hpp): her explicit PICK / DROP / GONE, the host's 192-entry ledger. The guest
// reads her holders and the ground pieces near her Sam at 4 Hz (frozen while her world is not steady) and keeps every message in
// an outbox until answered; the host decides (held / his_first / hers; moved / made / refused) and answers.
namespace D = droprules;
bool g_drop_want = false, g_drop_on = false;
const char* g_drop_off_why = "off (cargo_drop=0)";
bool g_amount_ok = false, g_coat_ok = false, g_gone_delete = false, g_wasted_pred_ok = false;
bool g_sandbox_lost = false;  // r15 B3 (host): delivery_lost=2: her GONE "delivered in her sandbox" deletes his held piece
bool g_lost_job = false;      // r16 B3 (host): delivery_lost=3: instead, his game delivers his held piece (delivery.cpp's lost job)
int g_dlv_lost = 0;           // r16 B3: delivery_lost here (the guest: her keep makes her lost-cargo order of a re-taken twin with none)
unsigned g_dr_gone_job = 0, g_dr_gone_job_dup = 0, g_dr_gone_job_no = 0, g_lt_delivered = 0, g_keep_orders = 0;  // r16 B3
// r15 B3 (guest): the pieces her terminal's evaluation took (delivery.cpp's detour notes them right after the evaluation): their
// GONE says "delivered in her sandbox" even when the post deleted the slot before her 250 ms read saw the delivered bit.
struct SandboxNote {
    std::int32_t idx = -1;
    std::uint32_t code = 0;
    double t = 0;
};
SandboxNote g_sandbox_notes[16];
unsigned g_sandbox_next = 0, g_sandbox_noted = 0;
double g_wc_now = 0;  // the newest tick's clock (the notes' age)
bool SandboxNoted(std::uint32_t idx, std::uint32_t code) {
    for (const SandboxNote& n : g_sandbox_notes)
        if (n.idx == static_cast<std::int32_t>(idx) && n.code == code && g_wc_now - n.t < 60000) return true;
    return false;
}
D::Ledger g_ledger;  // host
// r22 (B), host: his loose pieces near him as of the newest census with no cargo menu up (droprules::MenuMemory)
D::MenuMemory g_menu_mem;
double g_menu_mem_ms = -1e18;
// r15 review fix (B1 / B2: every pick-up of a piece of his is a hold by default): a hold survives a link drop (kept hidden, his
// pick-up still refused; her first CARRY after the link is back re-checks it; released after kLinkKeepMs with the link still
// down) and a reload of his world (his piece looked for again where it lay and held again; her next CARRY re-checks it).
constexpr double kLinkKeepMs = 300000, kReholdMs = 60000;
double g_lt_link_down_ms = -1;
struct Rehold {
    bool used = false;
    std::uint16_t her_idx = 0, sid = 0;
    std::uint32_t code = 0;
    float at[3] = {};
    double until = 0;
};
Rehold g_rehold[lostrules::kHoldMax];
unsigned g_lt_reheld = 0, g_lt_link_kept = 0;
struct DropMeta {    // host: a make's DROP, answered when the made piece is found (GiveTick's making pass)
    bool used = false;
    std::uint32_t id = 0;
    std::uint16_t her_idx = 0, sid = 0;
    std::uint32_t code = 0;
    std::uint8_t life = cargorules::kCondUnknown, coat = cargorules::kCondUnknown, how = 1;
    float amount = 0;
    bool unmake = false;  // r15 review fix: she picked it back up before the made piece was found: deleted on arrival
};
DropMeta g_give_meta[R::kGiveMax];
unsigned g_dr_rx_pick = 0, g_dr_rx_drop = 0, g_dr_rx_gone = 0, g_dr_held = 0, g_dr_first = 0, g_dr_hers = 0, g_dr_unmade = 0, g_dr_claim = 0, g_dr_pick_refused = 0,
         g_dr_moved = 0, g_dr_made = 0, g_dr_again = 0, g_dr_drop_refused = 0, g_dr_dups = 0, g_dr_stale = 0, g_dr_gone_shown = 0, g_dr_gone_deleted = 0,
         g_dr_gone_nothing = 0, g_dr_amounts = 0, g_dr_conds = 0, g_dr_fail = 0, g_dr_lines = 0;
// guest
D::Outbox g_out;
enum class TkSt : std::uint8_t { carried = 0, settling, lying };
struct Track {
    bool used = false;
    std::uint16_t idx = 0, sid = 0, seq = 0;
    std::uint32_t code = 0;
    L::CarryWhere where = L::CarryWhere::none;
    TkSt st = TkSt::carried;
    D::Settle settle;
    float from[3] = {}, lay[3] = {};
    bool bound = false;          // her DROP was answered moved / made: a piece of his lies there
    std::uint32_t pending = 0;   // her DROP's id, until answered
    std::uint8_t life = cargorules::kCondUnknown;
    double since = 0;
};
constexpr unsigned kTrackMax = 128;
Track g_tracks[kTrackMax];
// r15 review fix: her PICK / DROP sequence comes from one counter per game process (a track's own counter restarted at 0 when
// her world changed and her tracks were rebuilt, so a reused slot looked like a resend or a stale message to the host's ledger)
std::uint16_t g_out_seq = 0;
std::uint16_t NextOutSeq() {
    if (++g_out_seq == 0) ++g_out_seq;
    return g_out_seq;
}
struct Dead {  // guest: her copies the mod just deleted (his_first): never tracked again while the delete lands (5 s)
    std::uint16_t idx = 0;
    std::uint32_t code = 0;
    double until = 0;
};
Dead g_dead[8];
unsigned g_dead_next = 0;
bool DeadNow(std::uint16_t idx, std::uint32_t code, double now) {
    for (Dead& d : g_dead) {
        if (d.code != code || d.idx != idx || d.until <= 0) continue;
        // review fix (r19): a delete deferred under a cargo screen (cargo_strip's gate) keeps its piece ignored until it is made,
        // then the usual 5 s while it lands (her census never tracks the still-present copy as hers meanwhile)
        if (cargostrip::DeletePending(idx, code)) {
            if (d.until < now + 5000) d.until = now + 5000;
            return true;
        }
        if (now < d.until) return true;
    }
    return false;
}
struct GNear {  // guest: her ground pieces within kGNearM of her Sam (the census' read), re-read at 4 Hz for her pick-ups
    std::uint16_t idx = 0;
    std::uint32_t code = 0;
    float pos[3] = {};
};
constexpr unsigned kGNearMax = 48;
constexpr double kGNearM = 8.0;
GNear g_gnear[kGNearMax];
unsigned g_gnear_n = 0, g_gnear_reads = 0;
double g_drop_steady_ms = 1e18, g_drop_carry_ms = -1e18;
std::uint32_t g_drop_world = 0, g_drop_epoch = 0;
bool g_drop_steady = false, g_drop_world_known = false;
std::uint32_t g_force_throw_code = 0;  // world_cargo 11: her next drop of that NameCode goes as thrown (the stand-in for a real throw)
unsigned g_dg_pick = 0, g_dg_drop = 0, g_dg_gone = 0, g_dg_sent = 0, g_dg_answers = 0, g_dg_first = 0, g_dg_first_deleted = 0, g_dg_resettle = 0, g_dg_freezes = 0,
         g_dg_lines = 0;
// cargo_story_lock (guest): her pick-up of story cargo refused (mule_theft's one detour on the can-move check)
bool g_story_on = false;
const char* g_story_off_why = "off (cargo_story_lock=0)";
std::atomic<unsigned> g_story_refusals{0};
std::atomic<std::uint32_t> g_story_code{0};
std::atomic<bool> g_story_sam_ok{false};
float g_story_sam[3] = {};  // her Sam, 4 Hz (the detour runs on the game thread, as the tick does)
unsigned g_story_skipped = 0;
unsigned g_story_logged = 0, g_story_lines = 0;
double g_story_line_ms = -1e18;
// guest_pack_clean (guest): her copy of his pack deleted at her first in-world load (no stored pack)
bool g_pack_want = false, g_pack_done = false;
const char* g_pack_off_why = "off (guest_pack_clean=0)";
double g_pack_wait_ms = -1;
unsigned g_pack_deleted = 0, g_pack_kept = 0, g_pack_failed = 0;
bool DropPeer();  // host: cargo_drop here and her CAPS3 say kCap3CargoDrop
// r16 (B2, cargo_menu_ground, both games; cargorules::MenuGround; docs/world-sync.md "The cargo menu's ground carrier"): a piece
// in the cargo menu's GROUND carrier (the menu's put-down, or adopted from the ground when the menu opened: +0x80 0xC, its
// holder slot's +0 0xC) lies on the ground in every read below. The mod's moves of such a piece wait until the game releases it
// (MenuWaitMove); the game's own deletes / pick-ups by id take it out of that carrier cleanly and do not wait.
// The menu carrier set [0x147BF5148] (a 0x1220-byte singleton: +0x90 the ground carrier, +0x11B8 bit 0x02 the menu's ground
// column active, 0x40 closing): its global and the game's own calls for world_cargo 13-15 (dev tools) byte-checked at Install.
bool g_menu_on = false, g_menu_sites_ok = false, g_menu_ctx_ok = false;
const char* g_menu_off_why = "off (cargo_menu_ground=0)";
struct MenuDefer {
    bool used = false, long_told = false;
    int idx = -1;
    std::uint32_t code = 0;
    const char* op = "";
    double first_ms = -1, seen_ms = 0, try_ms = -1;
    bool hm = false;      // r20: it waits for a menu's close or the piece's entity, never seen in the ground column
    double away_ms = -1;  // r20: no menu up and the piece has no entity since then
    unsigned tries = 0;  // r16 fixer: the game's releases of the ground carrier called for it (menu closed 60 s)
};
MenuDefer g_menu_defer[32];
unsigned g_menu_waits = 0, g_menu_went = 0, g_menu_gave_up = 0, g_menu_lines = 0, g_menu_ops = 0, g_menu_seen = 0, g_menu_released = 0, g_menu_other_car = 0;
// r20 (B1, cargo_hold_menu, both games; cargo_rules.hpp "r20 (B1"; docs/coop-session.md "Cargo menus and held pieces (r20)"): a
// piece held for her in his cargo menu crashed his game (ds.exe+0x3124365). The refusals step aside where the menu needs a yes
// (A), held pieces stay out of the menu's ground column (B), the menu's real open state (C), `away` (D), no hold ends under a
// menu (E), and a menu row whose piece has no slot is hidden from its two readers (F).
bool g_hm_on = false;
const char* g_hm_off_why = "off (cargo_hold_menu=0)";
std::atomic<bool> g_hm_rule{false}, g_hm_force_ok{false}, g_hm_ctx{false}, g_hm_gs_ok{false};  // the can-move rule's, any thread
std::atomic<std::uint64_t> g_hm_gs{0};
std::atomic<unsigned> g_hm_left{0}, g_hm_list_out{0}, g_hm_one_out{0}, g_hm_list_skip{0}, g_hm_rows_hidden{0}, g_hm_row_calls{0}, g_hm_rows_last{0}, g_hm_rows_most{0}, g_hm_story_forced{0};
std::atomic<std::uint32_t> g_hm_out_code{0}, g_hm_row_code{0}, g_hm_story_code{0};
std::atomic<int> g_hm_row_idx{-1};
std::atomic<bool> g_hm_row_held{false};
bool g_hm_list_ok = false, g_hm_rows_ok = false;       // B's and F's detours are in
bool g_hm_up = false, g_hm_settling = false;           // a menu is up now / closed less than kMenuSettleMs ago
double g_hm_edge_ms = -1e18, g_hm_notclear_ms = -1e18;  // the newest open / close, the newest tick either signal was not clear
unsigned g_hm_menus = 0, g_hm_drop_waits = 0, g_hm_gone_waits = 0, g_hm_lines = 0, g_hm_said_left = 0, g_hm_said_out = 0, g_hm_said_rows = 0, g_hm_said_story = 0;
bool g_hm_told_left = false, g_hm_told_out = false, g_hm_told_rows = false, g_hm_told_story = false;  // one line each per menu
std::uint32_t g_hm_drop_told[2 * D::kMenuWaitMax] = {};  // the ids of her waiting DROPs and GONEs logged already
unsigned g_hm_drop_told_next = 0;
// No hold ends and no decision about a piece of his is made now (a menu is up, or its close is not settled yet).
bool HmHold() { return g_hm_on && (g_hm_up || g_hm_settling); }
std::uintptr_t MenuGroundCar();  // the menu's ground carrier [[0x147BF5148] +0x90] (0: not known; below)
void MenuLog(const char* fmt, ...);
// The piece's holder is the cargo menu's ground carrier's slot (+0x80 0xC and the slot's +0 0xC; mem::Rd only). r16 fixer: and,
// when the ground carrier's address is known, the slot's carrier (+0x28, kSlotCarrier: byte-checked at kSlotCarrierSite) is that
// carrier (cargorules::MenuGroundCarrier).
bool MenuGroundOf(std::uint8_t held, std::uint64_t holder) {
    if (held != cargorules::kCarGround || !holder) return false;
    std::uint8_t st = 0;
    const bool rd = mem::Rd(static_cast<std::uintptr_t>(holder), st);
    if (!cargorules::MenuGround(held, true, rd, st)) return false;
    const std::uintptr_t car = MenuGroundCar();
    std::uint64_t slot_car = 0;
    const bool car_rd = car && mem::Rd(static_cast<std::uintptr_t>(holder) + kSlotCarrier, slot_car);
    if (cargorules::MenuGroundCarrier(car != 0, slot_car, car_rd, car)) return true;
    if (g_menu_other_car++ < 3)
        MenuLog("a piece's holder slot is of carrier type 12 but its carrier 0x%llX is not the cargo menu's ground carrier 0x%llX: not counted as on the ground",
                static_cast<unsigned long long>(slot_car), static_cast<unsigned long long>(car));
    return false;
}
void OKeyNote(int idx, std::uint32_t code, double now);  // r16 (B2): his piece's order key after his pick-up (below)
// r16 (B2, run 20261217-115250): the menu's release frees a piece with no entity for a moment (+0x21 1, no holder, entity
// index -1 until the game makes a new one): a piece seen in the menu's ground column within the last 3 s still lies on the
// ground while it has no entity (else his held piece's hold ended with 'shown again' at the menu's close: two pieces).
struct MenuRecent {
    int idx = -1;
    double ms = -1e18;
};
MenuRecent g_menu_recent[64];
double g_menu_clock = 0;  // the newest tick's clock (set by Tick; g_wc_now is declared below)
void MenuSeen(int idx) {
    MenuRecent* o = &g_menu_recent[0];
    for (MenuRecent& r : g_menu_recent) {
        if (r.idx == idx) {
            r.ms = g_menu_clock;
            return;
        }
        if (r.ms < o->ms) o = &r;
    }
    o->idx = idx, o->ms = g_menu_clock;
}
bool MenuRecentAt(int idx) {
    for (const MenuRecent& r : g_menu_recent)
        if (r.idx == idx && g_menu_clock - r.ms < 3000) return true;
    return false;
}
// The piece at idx lies in the menu's ground column now (remembered), or was there within 3 s and is loose with no entity yet.
bool MenuLyingAt(int idx, std::uint8_t held, std::uint64_t holder, std::int32_t eidx) {
    if (!g_menu_on) return false;
    if (MenuGroundOf(held, holder)) return MenuSeen(idx), true;
    return !holder && held != 1 && eidx < 0 && MenuRecentAt(idx);
}
// Lying on the ground: no holder and not on Sam, or (cargo_menu_ground=1) in the cargo menu's ground carrier.
bool LyingOf(std::uint8_t held, std::uint64_t holder) {
    if (!holder && held != 1) return true;
    return g_menu_on && MenuGroundOf(held, holder);
}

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
            // r16 (B2): a piece in the cargo menu's ground carrier lies there too (its entity is not needed: it lies by this Sam)
            const bool menu = MenuLyingAt(static_cast<int>(base + j), held, holder, eidx);
            const bool ground = ((!holder && held != 1 && eidx >= 0) || menu) && (static_cast<std::uint8_t>(t - 1) < 8 || t > 10);
            if (menu) ++g_menu_seen;
            const bool on_sam = held == 1 && d <= R::kOnSamM;
            if (!ground && !on_sam) continue;
            std::uintptr_t li = 0;
            std::memcpy(&li, b + kItem, 8);
            if (!ListItemOk(li)) continue;
            std::uint32_t code = 0;
            if (!mem::Rd(li + kLiCode, code)) continue;
            if (g_follow_on && g_follows.Parked(static_cast<int>(base + j), code)) continue;  // issue #31: her hidden copy (the host carries his)
            unsigned at = n;
            if (n >= kLocalMax) {  // r15 review fix: more than kLocalMax: the nearest kept (her pick-ups are read from the nearest)
                unsigned fi = 0;
                for (unsigned k = 1; k < n; ++k)
                    if (g_near[k].s.dist > g_near[fi].s.dist) fi = k;
                if (g_near[fi].s.dist <= d) continue;
                at = fi;
            } else {
                ++n;
            }
            Near& x = g_near[at];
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
    // r15 (B1): her census lists at most kMaxHeld picked-up pieces (kHeld); the pieces the host already answered "held" for go
    // last there (her CARRY carries them), so a new pick-up always finds room (her 5th pick-up was never seen before)
    static unsigned ord[kLocalMax];
    {
        unsigned k = 0;
        auto mine = [](const R::Seen& x) {
            if (g_role != 2 || !g_lt_on || !x.on_sam) return false;
            for (const LtMine& m : g_lt_mine)
                if (m.idx == static_cast<int>(x.idx) && m.code == x.code) return true;
            return false;
        };
        for (unsigned i = 0; i < n; ++i)
            if (!mine(g_near[i].s)) ord[k++] = i;
        for (unsigned i = 0; i < n; ++i)
            if (mine(g_near[i].s)) ord[k++] = i;
    }
    if (g_role == 1 && g_pick_newest) {  // v1.5.3: his new pick-ups before the pieces she was told of
        for (unsigned i = 0; i < n; ++i) seen[i] = g_near[i].s;
        g_held_order.Learn(seen, n, g_memo);
        std::stable_sort(ord, ord + n, [](unsigned a, unsigned b) { return g_held_order.Before(g_near[a].s, g_near[b].s); });
    }
    for (unsigned i = 0; i < n; ++i) seen[i] = g_near[ord[i]].s;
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
        FillPiece(g_near[ord[pick[j]]], fl[j], c.p[j]);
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
std::uintptr_t BagAt(int idx);
R::Where LiveWhereAt(int idx, std::uint32_t code);
// r22 (B), host: his loose pieces near him remembered at each census while no cargo menu is up. One the menu's close left without an
// entity for a moment (`away`: not in this census) keeps its old entry.
void MenuMemoryTick(double now) {
    if (!g_hm_on || g_role != 1 || HmHold()) return;
    static D::MenuMemory old;
    old = g_menu_mem;
    g_menu_mem.Clear(), g_menu_mem_ms = now;
    for (unsigned i = 0; i < g_n_local; ++i) {
        const R::Piece& p = g_local[i];
        const std::uintptr_t bag = BagAt(p.idx);
        std::uint64_t holder = 0;
        D::MenuLay y;
        if (!bag || !mem::Rd(bag + kHolder, holder) || holder || !mem::Rd(bag + kCargoId, y.cid)) continue;
        y.idx = p.idx, y.code = p.code;
        std::memcpy(y.at, p.pos, sizeof(y.at));
        if (const R::Entry* x = g_table.BySlot(R::kHostW, p.idx, p.code)) y.sid = x->sid;
        g_menu_mem.Put(y);
    }
    for (unsigned i = 0; i < old.n; ++i) {
        const D::MenuLay& y = old.e[i];
        std::uint64_t cid = 0;
        if (g_menu_mem.At(y.idx, y.code, y.cid) || LiveWhereAt(y.idx, y.code) != R::Where::away || !mem::Rd(BagAt(y.idx) + kCargoId, cid) || cid != y.cid) continue;
        g_menu_mem.Put(y);
    }
}
// r22 (B), host, before his census is merged: a loose piece back from his cargo menu (his empty census took its slot from the table)
// gets its old entry again. Without it her copy, when it had rolled more than kTwinM from his, was no twin of his any more: a second
// entry, and her next PICK "hers only". Order cargo is left as it was (merged by place).
void MenuRebind(const R::Census& c) {
    if (!g_hm_on || g_role != 1) return;
    unsigned n = 0;
    std::uint16_t sids[R::kMaxPieces] = {};
    for (unsigned i = 0; i < c.n; ++i) {
        const R::Piece& p = c.p[i];
        if ((p.flags & R::kHeld) || g_table.BySlot(R::kHostW, p.idx, p.code)) continue;
        const std::uintptr_t bag = BagAt(p.idx);
        std::uint64_t cid = 0, key = 0;
        if (!bag || !mem::Rd(bag + kCargoId, cid) || !mem::Rd(bag + kMission, key) || L::OrderBlocksHold(key, cid)) continue;
        const D::MenuLay* y = g_menu_mem.At(p.idx, p.code, cid);
        if (y && g_table.Rebind(p.idx, p.code, y->sid) && n < R::kMaxPieces) sids[n++] = y->sid;
    }
    if (!n || g_hm_lines >= 200) return;
    ++g_hm_lines;  // one line per menu
    char list[200] = {};
    std::size_t at = 0;
    for (unsigned i = 0; i < n && at + 8 < sizeof(list); ++i) at += static_cast<std::size_t>(std::snprintf(list + at, sizeof(list) - at, " %u", sids[i]));
    Log("[wcargo] host: hold menu: %u loose piece(s) of his on the ground again after his cargo menu keep their entries: sid%s", n, list);
}

bool LostTryHold(std::uint16_t sid, std::uint32_t code);
void HerCopyClaims(const R::Events& ev) {
    if (DropPeer()) return;  // r15 (B2): her PICK decides (census flicker is never a pick-up)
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
        for (const L::Hold& h : g_holds.h)  // r22: a held piece back from his cargo menu keeps its entry
            for (unsigned i = 0; h.used && h.sid && i < c.n; ++i)
                if (static_cast<int>(c.p[i].idx) == h.host_idx && c.p[i].code == h.code) g_table.Rebind(h.host_idx, h.code, h.sid);
        MenuRebind(c);
        g_table.Merge(R::kHostW, c.p, c.n, c.world, c.sam, c.radius, &ev);
        MenuMemoryTick(now);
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
    if (g_role == 1) g_held_order.Sent(c);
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
    in.valid_state = R::LiveState(use);
    in.held = b[kHeld];
    in.has_holder = holder != 0;
    std::int32_t ent = -1;
    std::memcpy(&ent, b + kEntity, 4);
    in.menu_ground = MenuLyingAt(idx, b[kHeld], holder, ent);  // r16 (B2): adopted by an open cargo menu (or just released): on the ground
    in.has_entity = ent >= 0;
    if (g_hm_on && !holder && ent < 0) {  // r20 (D): loose with no entity: `away`, but never a piece a delivery took
        std::uint32_t bflags = 0;
        in.away_on = true, in.delivered = !mem::Rd(bag + kBagFlags, bflags) || (bflags & kBagDelivered) != 0;
    }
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
// ---- r16 (B2, cargo_menu_ground): the cargo menu's ground carrier (the menu carrier set's global checked at Install)
constexpr std::uintptr_t kMenuCtx = 0x7BF5148, kMenuGroundCar = 0x90, kMenuFlags = 0x11B8;
constexpr std::uint8_t kMenuOpenBit = 0x02, kMenuCloseBits = 0x42;
std::uintptr_t MenuCtx() { return g_menu_ctx_ok ? mem::Q(B(kMenuCtx)) : 0; }
// The menu's ground column is active (+0x11B8 bit 0x02: set when the menu opens, cleared by its close path).
bool MenuOpenNow() {
    const std::uintptr_t c = MenuCtx();
    std::uint8_t f = 0;
    return c && mem::Rd(c + kMenuFlags, f) && (f & kMenuOpenBit) != 0;
}
// r20 (C): the menu's two signals now (the game thread).
cargorules::MenuSignals MenuSignalsNow() {
    cargorules::MenuSignals s;
    s.ctx_ok = g_menu_ctx_ok;
    const std::uintptr_t c = MenuCtx();
    s.flags_read = c && mem::Rd(c + kMenuFlags, s.flags);
    std::uint64_t cur = 0, req = 0;
    s.gs_read = game::ReadGameState(&cur, &req);
    s.gs = cur | req;
    return s;
}
bool MenuIsUp() { return g_hm_on ? g_hm_up : MenuOpenNow(); }
bool MenuGroundAt(int idx) {
    const std::uintptr_t bag = BagAt(idx);
    std::uint8_t held = 0;
    std::uint64_t holder = 0;
    return bag && mem::Rd(bag + kHeld, held) && mem::Rd(bag + kHolder, holder) && MenuGroundOf(held, holder);
}
void MenuLog(const char* fmt, ...) {
    if (g_menu_lines >= 200) return;
    ++g_menu_lines;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    Log("[wcargo] %s: menu ground: %s", RoleName(), line);
}
// r20 (B1): the menu's edges for the holds (every frame in the world, the game thread), what the can-move rule reads from any
// thread, and one line per menu for each part that did something in it.
void HmLog(const char* fmt, ...) {
    if (g_hm_lines >= 200) return;
    ++g_hm_lines;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    Log("[wcargo] %s: hold menu: %s", RoleName(), line);
}
void HmReset() {  // this game left its world: no menu of the old one counts
    g_hm_up = g_hm_settling = false;
    g_menu_mem.Clear();
    g_hm_gs.store(0, std::memory_order_relaxed);
}
void HmTick(double now) {
    if (!g_hm_on) return;
    const cargorules::MenuSignals s = MenuSignalsNow();
    g_hm_gs.store(s.gs, std::memory_order_relaxed), g_hm_gs_ok.store(s.gs_read, std::memory_order_relaxed);
    if (!cargorules::MenuClear(s)) g_hm_notclear_ms = now;
    const bool up = cargorules::MenuUp(s);
    if (up != g_hm_up) {
        g_hm_up = up, g_hm_edge_ms = now, g_hm_settling = !up;
        if (up) {
            ++g_hm_menus;
            g_hm_told_left = g_hm_told_out = g_hm_told_rows = g_hm_told_story = false;
        }
        for (L::Hold& h : g_holds.h) {
            if (!h.used) continue;
            const std::uintptr_t bag = BagAt(h.host_idx);
            if (up) {
                // r22: a hold his last menu began and no step has read since: it lay when that menu opened (he may have it by now)
                if (!h.menu_new) h.menu_lay = R::LiesThere(LiveWhereAt(h.host_idx, h.code)), h.menu_slot = 0;
            } else h.menu_slot = bag ? mem::Q(bag + kHolder) : 0;
        }
        if (g_holds.Count() || g_hm_menus <= 20)
            HmLog("a cargo menu %s (+0x11B8 0x%02X, game state 0x%llX): %u piece(s) held for her%s", up ? "is up" : "closed", s.flags, static_cast<unsigned long long>(s.gs),
                  g_holds.Count(), up ? ": none is shown or moved until it closes" : "");
    }
    if (g_hm_settling && now - g_hm_edge_ms >= L::kMenuSettleMs) {
        g_hm_settling = false;
        for (L::Hold& h : g_holds.h)
            if (h.used) h.hide_ms = now;  // hidden again at once: the menu's close gives the pieces new entities
    }
    if (const unsigned n = g_hm_left.load(std::memory_order_relaxed); n != g_hm_said_left && !g_hm_told_left) {
        g_hm_told_left = true, g_hm_said_left = n;
        HmLog("the menu's own move of a piece the mod would refuse went to the game (%u in all): a refusal there would leave its row without a slot (the crash at "
              "ds.exe+0x3124365)", n);
    }
    if (const unsigned n = g_hm_list_out.load(std::memory_order_relaxed) + g_hm_one_out.load(std::memory_order_relaxed); n != g_hm_said_out && !g_hm_told_out) {
        g_hm_told_out = true, g_hm_said_out = n;
        HmLog("a piece %s kept out of the cargo menu's ground column (NameCode 0x%08X; %u in all)", g_role == 1 ? "held for her was" : "hidden for her keep was",
              g_hm_out_code.load(), n);
    }
    if (const unsigned n = g_hm_rows_hidden.load(std::memory_order_relaxed); n != g_hm_said_rows && !g_hm_told_rows) {
        g_hm_told_rows = true, g_hm_said_rows = n;
        HmLog("a menu row's piece has NO slot: slot #%d NameCode 0x%08X (%s; the newest refused move: NameCode 0x%08X): the row was hidden from the menu panel for that "
              "call (%u in all); without it this is the crash at ds.exe+0x3124365", g_hm_row_idx.load(), g_hm_row_code.load(),
              g_hm_row_held.load() ? "held for her" : "not held", g_lt_last_code.load(), n);
    }
    if (const unsigned n = g_hm_story_forced.load(std::memory_order_relaxed); n != g_hm_said_story && !g_hm_told_story) {
        g_hm_told_story = true, g_hm_said_story = n;
        HmLog("her cargo menu moved story cargo onto her Sam under the game's force flag (NameCode 0x%08X; %u in all): the story lock did not refuse it (it would leave the "
              "row without a slot)", g_hm_story_code.load(), n);
    }
}
// The mod's MOVE of piece idx (the baggage setter) waits while the piece sits in the cargo menu's ground carrier (true: wait,
// the caller tries again on a later tick). Logged once per piece when the wait starts, when the piece is released (the move goes
// ahead) and when the wait gives up (cargorules::MenuWaitStep: 10 min with the menu open, 60 s closed; the move then goes ahead).
bool CallRelease(std::uintptr_t car) noexcept;
bool MenuWaitMove(int idx, std::uint32_t code, const char* op, double now) {
    if ((!g_menu_on && !g_hm_on) || idx < 0) return false;
    MenuDefer* d = nullptr;
    for (MenuDefer& x : g_menu_defer)
        if (x.used && x.idx == idx && x.code == code) d = &x;
    const bool mg = g_menu_on && MenuGroundAt(idx);
    // r20 (C): `open` = not both signals read and clear, and the release needs them clear for the whole 60 s
    const bool open = g_hm_on ? !cargorules::MenuClear(MenuSignalsNow()) : MenuOpenNow();
    const cargorules::MenuWait w = cargorules::MenuWaitStep(true, mg, d ? d->first_ms : -1, now, open, d ? d->tries : 0, d ? d->try_ms : -1,
                                                            g_hm_on ? now - g_hm_notclear_ms : 1e18);
    // r20 (E): not in the ground column, but a menu is up (it may list or move the piece any moment), or, for the host, the piece
    // has no entity yet (a menu took it: back within a second or two of its close; far from his Sam: droprules::kAwayWaitMs)
    if (w == cargorules::MenuWait::go && g_hm_on) {
        const bool away = !HmHold() && g_role == 1 && LiveWhereAt(idx, code) == R::Where::away;
        if (HmHold() || D::AwayWaits(away, d ? d->away_ms : -1, now)) {
            if (!d) {
                for (MenuDefer& x : g_menu_defer)
                    if (!x.used && !d) d = &x;
                if (!d) return true;  // every entry busy: asked again
                *d = MenuDefer{};
                d->used = true, d->hm = true, d->idx = idx, d->code = code, d->op = op, d->first_ms = now;
                ++g_menu_waits;
                MenuLog("piece #%d NameCode 0x%08X: %s: %s waits", idx, code, away ? "it has no entity now" : "a cargo menu is up in this game", op);
            }
            d->seen_ms = now;
            if (away && d->away_ms < 0) d->away_ms = now;
            if (!away) d->away_ms = -1;
            return true;
        }
    }
    if (w == cargorules::MenuWait::go) {
        if (d && d->tries && now - d->try_ms < 5000) {  // the release frees a piece with no entity for a moment (run 115250): the move waits for it
            std::int32_t ent = -1;
            const std::uintptr_t bag = BagAt(idx);
            if (bag && mem::Rd(bag + kEntity, ent) && ent < 0) return true;
        }
        if (d) {
            ++g_menu_went;
            if (d->hm)
                MenuLog("piece #%d NameCode 0x%08X: the wait is over after %.1f s: %s goes ahead now%s", idx, code, (now - d->first_ms) / 1000.0, d->op,
                        LiveWhereAt(idx, code) == R::Where::away ? " (it still has no entity: only its place is written)" : "");
            else MenuLog("piece #%d NameCode 0x%08X left the cargo menu's ground column after %.1f s (%s): %s goes ahead now", idx, code, (now - d->first_ms) / 1000.0,
                    d->tries ? "the game's release the mod called" : "the game released it", d->op);
            *d = MenuDefer{};
        }
        return false;
    }
    if (!d) {
        for (MenuDefer& x : g_menu_defer)
            if (!x.used && !d) d = &x;
        if (!d) {  // every entry busy: the oldest goes
            d = &g_menu_defer[0];
            for (MenuDefer& x : g_menu_defer)
                if (x.first_ms < d->first_ms) d = &x;
        }
        *d = MenuDefer{};
        d->used = true, d->idx = idx, d->code = code, d->op = op, d->first_ms = now, d->seen_ms = now;
        ++g_menu_waits;
        MenuLog("piece #%d NameCode 0x%08X: in the cargo menu's ground column (the menu %s): %s waits until the game releases it", idx, code,
                open ? "is open" : "is closed: only its next close releases it", op);
        return true;
    }
    d->seen_ms = now;
    if (w == cargorules::MenuWait::release) {
        // r16 fixer (review): never moved while still in the carrier: the game's own release of the ground carrier (the menu's
        // close path's call, 0x142C4FFE0) re-places and frees its pieces; the move goes on a later tick once this one is loose
        const std::uintptr_t car = g_menu_sites_ok && !open ? MenuGroundCar() : 0;
        ++d->tries, d->try_ms = now;
        const bool r = car && CallRelease(car);
        if (r) ++g_menu_released;
        if (d->tries >= cargorules::kMenuReleaseTries && !r) ++g_menu_gave_up;
        MenuLog("piece #%d NameCode 0x%08X: still in the cargo menu's ground column %.0f s with the menu closed: the game's release of that carrier (0x142C4FFE0) %s "
                "(try %u of %u): %s waits until the piece is loose",
                idx, code, (now - d->first_ms) / 1000.0, r ? "called" : !car ? "NOT available (its byte checks or the carrier not read)" : "FAULTED", d->tries,
                cargorules::kMenuReleaseTries, d->op);
        return true;
    }
    if (open && !d->long_told && cargorules::MenuWaitLong(d->first_ms, now)) {
        d->long_told = true;
        MenuLog("piece #%d NameCode 0x%08X: the cargo menu has been open %.0f s with it in its ground column: %s still waits for its close", idx, code,
                (now - d->first_ms) / 1000.0, d->op);
    }
    return true;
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
    v.taken = !LyingOf(b[kHeld], holder);  // r16 (B2): in the cargo menu's ground carrier: not taken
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
            if (!LyingOf(b[kHeld], holder) || (bflags & kBagDelivered)) continue;  // r16 (B2): the menu's ground carrier counts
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
        if (!mem::Rd(bag + kUse, use) || !use || !mem::Rd(bag + kHeld, held) || held == 1 || !mem::Rd(bag + kHolder, holder) || !LyingOf(held, holder) ||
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
            if (!LyingOf(b[kHeld], holder) || (bflags & kBagDelivered)) continue;  // r16 (B2): the menu's ground carrier counts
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
void DropFollowPick(int idx, std::uint32_t code, const float lay[3], double now);  // r15 (B2)
// r22: she picked her copy up from that place just now: her PICK waits for his answer, or he holds his for her and his newest census
// is from before it. No second copy is made for it (run 20261221-203738: one was, 0.3 s after her pick-up).
bool HerCarries(int idx, std::uint32_t code);
bool PickedFromThere(std::uint32_t code, const float at[3]) {
    if (g_out.PickNear(code, at)) return true;
    for (const LtMine& m : g_lt_mine)
        if (m.idx >= 0 && m.code == code && m.pick_known && R::Dist(m.pick, at) <= R::kTwinM && HerCarries(m.idx, m.code)) return true;
    return false;
}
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
                              "game's DeleteBaggage (one of his piece in her world)%s",
                              f.host_idx, f.code, f.sid, idx, cargostrip::DeferredSuffix(why));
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
                if (PickedFromThere(f.code, p->pos)) break;  // r22: his piece there is the one she just picked up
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
                              "left by her; his next drop makes a new one)%s",
                              p ? "the host picked up" : "his census no longer has", f.host_idx, f.code, f.sid, idx, cargostrip::DeferredSuffix(why));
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
            if (d == R::FollowDo::place && MenuWaitMove(idx, f.code, "her copy's move to his piece's place", now)) break;  // r16 (B2)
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
                    DropFollowPick(idx, f.code, her.pos, now);  // r15 (B2): her PICK (a hidden copy is out of her census)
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
    if (R::LiesThere(w)) {  // r20: with or without an entity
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
void DropMade(unsigned k, int idx, double now);  // r15 (B2)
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
            DropMade(k, idx, now);  // r15 (B2): her DROP's condition / amount on it, DROPPED made
        } else if (now - g.ask_ms > R::kGiveWaitMs) {
            ++g.fails, ++g_give_fail;
            R::GiveEnd(g, now);
            GiveLog("her piece #%u NameCode 0x%08X: the made piece did not arrive in his world within %.0f s (%u failure(s))", g.her_idx, g.code, R::kGiveWaitMs / 1000, g.fails);
            DropMade(k, -1, now);
        }
    }
    // lying: his pick-up, her pick-up, her piece moved on
    for (R::Give& g : g_gives.g) {
        if (!g.used || g.st != R::GiveSt::lying) continue;
        const R::Where his = LiveWhereAt(g.host_idx, g.code);
        if (his == R::Where::ground) g.seen_ground = true;
        const R::Piece* q = HerPiece(g.her_idx, g.code, now);
        const bool fresh = g_have_rx && now - g_rx_ms < kStaleMs;
        // r15 (B2): with her PICK / DROP her census never decides (her PICK unmakes, her DROP puts his piece again)
        const R::HerSide her = DropPeer() ? R::HerSide::unknown : R::GiveHerSide(g, q, fresh && (g_rx.flags & R::kComplete), fresh ? g_rx.sam : nullptr, fresh ? g_rx.radius : 0);
        const R::GiveStep st = R::GiveHostStep(g, his, her);
        switch (st) {
            case R::GiveStep::none: break;
            case R::GiveStep::take:
                g.st = R::GiveSt::taken, g.take_id = 0x40000000u | (++g_give_take_seq & 0x3FFFFFFFu), g.take_tries = 0;
                ++g_give_taken;
                GiveLog("the host picked up his %s piece #%d NameCode 0x%08X (%s) at her piece #%u's place: TAKE #%u asks her game to delete hers", g.made ? "made" : "moved",
                        g.host_idx, g.code, R::WhereText(his), g.her_idx, g.take_id);
                OKeyNote(g.host_idx, g.code, now);  // r16 (B2): R2-A, his piece's order key after his pick-up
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
                if (q && MenuWaitMove(g.host_idx, g.code, "his piece's move to her piece's new place", now)) break;  // r16 (B2)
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
        if (!g.used || g.st != R::GiveSt::taken) continue;
        if (g.refused_ms >= 0) {  // r22: answered `refused`: only her DROP asks again
            if (now - g.refused_ms >= R::kTakeRefusedKeepMs) R::GiveEnd(g, now);
            continue;
        }
        if (now - g.take_ms < R::kTakeRetryMs) continue;
        if (g.take_tries >= R::kTakeTries) {
            ++g_give_fail;
            GiveLog("TAKE #%u for her piece #%u NameCode 0x%08X: no answer after %u tries: given up%s", g.take_id, g.her_idx, g.code, g.take_tries,
                    g.made ? " (her piece stays marked given: never a second piece made for it)" : "");
            R::GiveEnd(g, now);
            continue;
        }
        if (g_peer) SendTake(g, now);
    }
    // new: her pieces put down near his Sam (r15 B2: her DROP instead, any piece at any distance, when her CAPS3 say kCap3CargoDrop)
    if (DropPeer() || !peer_takes || !g_have_rx || now - g_rx_ms >= kStaleMs || !g_have_sam) return;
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
        if (d == R::GiveDo::move && MenuWaitMove(x->idx[R::kHostW], q.code, "his piece's move to her put-down", now)) continue;  // r16 (B2)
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
void DropMetaClear(const char* why);  // r15 review fix (B2): a make in flight ends with its give
void GiveReset(const char* why, bool forget) {
    DropMetaClear(why);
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
    DropMetaClear(why);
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
        r = R::TakeDecide(h.known, proxy, w == R::Where::on_sam, R::LiesThere(w), h.known ? R::Dist(h.pos, t.pos) : -1);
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
            if (R::TakeWaitsForDrop(g, a.result == R::TakeResult::refused)) {  // r22: her DROP may still be on its way
                if (g.refused_ms < 0) g.refused_ms = now;
                GiveLog("the guest's answer to TAKE #%u (her piece #%u NameCode 0x%08X): %s; he has his: a put-down of hers in the next %.0f s is asked to go again", a.id,
                        a.her_idx, a.code, R::TakeResultText(a.result), R::kTakeRefusedKeepMs / 1000);
                return;
            }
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
void KeepLog(const char* fmt, ...) {  // r16 (B1, cargo_hold_keep)
    if (g_keep_lines >= 200) return;
    ++g_keep_lines;
    char line[600];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    Log("[wcargo] guest: keep: %s", line);
}
// ---------------------------------------------------------------- r15 (B1): CARRY (lost_take_rules.hpp)
// The host: her CAPS3 say kCap3CargoCarry (her CARRY decides her holds; an older guest: her census, as before).
bool CarryPeer() { return g_role == 1 && g_lt_on && scene::PeerCaps3(scenerules::kCap3CargoCarry); }
// Where her piece at slot idx is from her own read (fault-free reads), or none: not hers to carry (not in use with that NameCode,
// on the ground, in a storage or on a terminal, delivered).
L::CarryWhere HerWhere(int idx, std::uint32_t code, std::uint8_t* carrier_out = nullptr) {
    const std::uintptr_t bag = BagAt(idx);
    std::uint8_t b[kBagFlags + 4];
    if (!bag || !mem::Read(bag, b, sizeof(b)) || !b[kUse]) return L::CarryWhere::none;
    std::uintptr_t li = 0, holder = 0;
    std::memcpy(&li, b + kItem, 8);
    std::memcpy(&holder, b + kHolder, 8);
    std::uint32_t k = 0, bflags = 0;
    if (!ListItemOk(li) || !mem::Rd(li + kLiCode, k) || k != code) return L::CarryWhere::none;
    std::memcpy(&bflags, b + kBagFlags, 4);
    L::HolderIn in;
    in.held = b[kHeld] == 1, in.has_holder = holder != 0, in.delivered = (bflags & kBagDelivered) != 0;
    if (holder) in.holder_read = mem::Rd(holder + 0, in.carrier) && mem::Rd(holder + 1, in.slot);
    if (carrier_out) *carrier_out = in.carrier;
    return L::CarryWhereOf(in);
}
bool HerCarries(int idx, std::uint32_t code) { return HerWhere(idx, code) != L::CarryWhere::none; }
// The guest: every piece in her holders now (her Sam always; a piece in a vehicle or on a carrier when the host holds it for her,
// or within 30 m of her Sam: her own vehicle). Held-for-her pieces first, then her Sam's, then the rest; complete when all fit.
constexpr double kCarryVehicleM = 30;
// r15 review fix: per slot, the last list item / holder / held seen and what they resolved to (NameCode, where): a late-game
// save keeps thousands of pieces in storages (lockers, terminals); each is read through ReadProcessMemory once, not every call.
struct CarryMemo {
    std::uint64_t holder = 0;
    std::uintptr_t li = 0;
    std::uint8_t held = 0xFF, carrier = 0, slot = 0, where = 0;
    bool holder_read = false, ok = false;  // ok: the list item read (code valid)
    std::uint32_t code = 0;
};
CarryMemo g_carry_memo[kBagMax];
bool BuildCarry(L::Carry& c) {
    c = L::Carry{};
    float sam[3] = {};
    if (!LocalSam(sam)) return false;
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    if (!mgr) return false;
    constexpr unsigned kChunk = 256;
    static std::uint8_t buf[kChunk * kStride];
    constexpr unsigned kCand = 160;
    static L::CarryItem cand[kCand];
    static std::uint8_t rank[kCand];
    unsigned nc = 0, over = 0;
    for (unsigned base = 0; base < kBagMax; base += kChunk) {
        const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
        if (!mem::Read(mgr + kArray + kStride * base, buf, kStride * cnt)) continue;
        for (unsigned j = 0; j < cnt; ++j) {
            const std::uint8_t* b = buf + kStride * j;
            if (!b[kUse]) continue;
            std::uint64_t holder = 0;
            std::memcpy(&holder, b + kHolder, 8);
            const bool held = b[kHeld] == 1;
            if (!held && !holder) continue;  // on the ground (her census' business)
            std::uint32_t bflags = 0;
            std::memcpy(&bflags, b + kBagFlags, 4);
            if (bflags & kBagDelivered) continue;
            std::uintptr_t li = 0;
            std::memcpy(&li, b + kItem, 8);
            const int idx = static_cast<int>(base + j);
            CarryMemo& mo = g_carry_memo[idx];
            if (mo.li != li || mo.holder != holder || mo.held != b[kHeld]) {
                mo = CarryMemo{};
                mo.li = li, mo.holder = holder, mo.held = b[kHeld];
                mo.ok = ListItemOk(li) && mem::Rd(li + kLiCode, mo.code);
                L::HolderIn hi;
                hi.held = held, hi.has_holder = holder != 0;
                if (mo.ok && holder) {
                    std::uint8_t cs[2] = {};
                    hi.holder_read = mem::Read(static_cast<std::uintptr_t>(holder), cs, sizeof(cs));
                    if (hi.holder_read) hi.carrier = cs[0], hi.slot = cs[1];
                }
                mo.holder_read = hi.holder_read, mo.carrier = hi.carrier, mo.slot = hi.slot;
                mo.where = static_cast<std::uint8_t>(L::CarryWhereOf(hi));
            }
            if (!mo.ok) continue;
            const std::uint32_t code = mo.code;
            L::HolderIn in;
            in.held = held, in.has_holder = holder != 0, in.holder_read = mo.holder_read, in.carrier = mo.carrier, in.slot = mo.slot;
            const L::CarryWhere w = static_cast<L::CarryWhere>(mo.where);
            if (w == L::CarryWhere::none) continue;
            std::uint16_t sid = 0;
            bool mine = false;
            for (const LtMine& m : g_lt_mine)
                if (m.idx == idx && m.code == code) mine = true, sid = m.sid;
            if (!mine && (w == L::CarryWhere::hands || w == L::CarryWhere::vehicle || w == L::CarryWhere::carrier)) {
                double p[3];
                std::memcpy(p, b + kPos, sizeof(p));
                const float pf[3] = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
                if (!R::Finite3(pf) || R::Dist(pf, sam) > (w == L::CarryWhere::hands ? R::kOnSamM : kCarryVehicleM)) continue;
            }
            if ((w == L::CarryWhere::vehicle || w == L::CarryWhere::carrier) && in.holder_read && g_carry_car_n < 16) {
                bool seen = false;
                for (unsigned k = 0; k < g_carry_car_n; ++k) seen = seen || g_carry_car_seen[k] == in.carrier;
                if (!seen) {
                    g_carry_car_seen[g_carry_car_n++] = in.carrier;
                    LtLog("CARRY: a piece of hers (slot #%d, NameCode 0x%08X) in a holder of carrier type %u (slot type %u): listed as %s", idx, code, in.carrier,
                          in.slot, L::CarryWhereText(w));
                }
            }
            if (nc >= kCand) {
                ++over;
                continue;
            }
            L::CarryItem& x = cand[nc];
            x = L::CarryItem{};
            x.slot = static_cast<std::uint16_t>(idx), x.code = code, x.where = static_cast<std::uint8_t>(w);
            const std::uint16_t proxy = (!mine && g_proxy_sid_fn) ? g_proxy_sid_fn(x.slot, code) : 0;
            x.sid = mine ? sid : proxy;
            x.flags = mine ? L::kCarryHeld : proxy ? L::kCarryProxy : L::kCarryHers;
            if (g_life_ok) {
                float life = 0;
                std::uint32_t dur = 0;
                std::memcpy(&life, b + kLife, 4);
                if (mem::Rd(li + kLiLifeDur, dur)) x.life = cargorules::CondByte(life, dur);
            }
            rank[nc] = mine ? 0 : (w == L::CarryWhere::back || w == L::CarryWhere::hands || w == L::CarryWhere::hips) ? 1 : 2;
            ++nc;
        }
    }
    for (std::uint8_t r = 0; r < 3; ++r)
        for (unsigned i = 0; i < nc && c.n < L::kCarryMax; ++i)
            if (rank[i] == r) c.it[c.n++] = cand[i];
    c.complete = over == 0 && c.n == nc;
    c.serial = coop::LocalWorldSerial(), c.epoch = g_epoch.epoch;
    return true;
}
bool CarrySame(const L::Carry& a, const L::Carry& b) {
    if (a.n != b.n || a.complete != b.complete || a.serial != b.serial || a.epoch != b.epoch) return false;
    for (unsigned i = 0; i < a.n; ++i)
        if (a.it[i].slot != b.it[i].slot || a.it[i].code != b.it[i].code || a.it[i].where != b.it[i].where || a.it[i].flags != b.it[i].flags) return false;
    return true;
}
// The guest: her CARRY to a host whose CAPS3 say kCap3CargoCarry (at once when it changed, else once a second).
void SendCarry(double now, bool force, const char* why) {
    if (g_role != 2 || !g_lt_on || !g_peer || !scene::PeerCaps3(scenerules::kCap3CargoCarry)) return;
    // r16 (B1, critique C10): while her held cargo is being taken back after a load of his save, no CARRY at all (every caller):
    // the host keeps each hold hidden until her first CARRY after the change, which must already list the restored pieces
    if (L::KeepHoldsCarry(KeepPendingN(), now, g_keep_since)) {
        if (g_keep_carry_waits++ == 0)
            KeepLog("her CARRY waits until her held cargo is back on her Sam (at most %.0f s after the load)", L::kKeepMaxMs / 1000.0);
        return;
    }
    L::Carry c;
    if (!BuildCarry(c)) return;
    const bool changed = !CarrySame(c, g_carry_tx);
    if (!force && !changed && now - g_carry_tx_ms < L::kCarryEveryMs) return;
    c.seq = ++g_carry_seq;
    std::uint8_t b[L::kCarryMaxSize];
    if (!Send(b, L::EncodeCarry(c, b, sizeof(b)), "BAG1 carry")) return;
    ++g_carry_sent;
    if ((changed || why) && g_carry_lines < 120) {
        ++g_carry_lines;
        LtLog("CARRY #%u sent (%s): %u piece(s) in her holders%s (%u held for her, %u proxies), world serial %u, epoch %u", c.seq, why ? why : "changed", c.n,
              c.complete ? ", complete" : ", not complete (more than 64)", c.Count(L::kCarryHeld), c.Count(L::kCarryProxy), c.serial, c.epoch);
    }
    g_carry_tx = c, g_carry_tx_ms = now;
}
void SendCarryNow(double now, const char* why) { SendCarry(now, true, why); }
// The guest, every 250 ms: once a second a full CARRY; between, the pieces of her last CARRY and her held pick-ups are read
// again (a drop, a delivery, a deletion is told at once).
void CarryTick(double now) {
    if (g_role != 2 || !g_lt_on) return;
    if (now - g_carry_tx_ms >= L::kCarryEveryMs) return SendCarry(now, false, nullptr);
    bool moved = false;
    for (unsigned i = 0; i < g_carry_tx.n && !moved; ++i)
        moved = static_cast<std::uint8_t>(HerWhere(g_carry_tx.it[i].slot, g_carry_tx.it[i].code)) != g_carry_tx.it[i].where;
    for (const LtMine& m : g_lt_mine)
        if (!moved && m.idx >= 0 && !g_carry_tx.Find(static_cast<std::uint16_t>(m.idx), m.code) && HerCarries(m.idx, m.code)) moved = true;
    if (moved) SendCarry(now, false, nullptr);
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
// r20 (A): cargorules::MayRefuse on this move, read now (any thread: mem::Rd and atomics only).
constexpr std::uintptr_t kHmForceChk = 0x2CD2404, kHmForceFlag = 0x7BF4955;
constexpr const char* kHmForceChkSig = "44 38 3D 4A 25 F2 04";
bool HmMayRefuse(const void* list, bool* forced_out) noexcept {
    if (forced_out) *forced_out = false;
    if (!g_hm_rule.load(std::memory_order_relaxed)) return true;
    std::uint8_t f = 0;
    const bool f_ok = g_hm_force_ok.load(std::memory_order_relaxed) && mem::Rd(B(kHmForceFlag), f);
    const bool forced = f_ok && f != 0;
    if (forced_out) *forced_out = forced;
    bool up = false, detached = false;
    if (!forced) {
        cargorules::MenuSignals s;
        s.ctx_ok = g_hm_ctx.load(std::memory_order_relaxed);
        const std::uintptr_t c = s.ctx_ok ? mem::Q(B(kMenuCtx)) : 0;
        s.flags_read = c && mem::Rd(c + kMenuFlags, s.flags);
        s.gs_read = g_hm_gs_ok.load(std::memory_order_relaxed), s.gs = g_hm_gs.load(std::memory_order_relaxed);
        up = cargorules::MenuUpNarrow(s);
        if (up) {
            std::uintptr_t pcs[32];
            unsigned n = 0;
            detached = !f_ok || !LtReadList(list, pcs, 32, &n) || n == 32;  // the flag or the whole list not read: never refuse under a menu
            for (unsigned i = 0; i < n && !detached; ++i) {
                if (!pcs[i]) continue;
                std::uint8_t held = 0;
                std::uint64_t holder = 0;
                const bool rd = mem::Rd(pcs[i] + kHeld, held) && mem::Rd(pcs[i] + kHolder, holder);
                detached = cargorules::Detached(rd, held, holder != 0);
            }
        }
    }
    return cargorules::MayRefuse(forced, up, detached);
}
std::uint64_t H_LtCanMove(void* list, void* dst, void* extra) {
    const bool rule = g_hm_rule.load(std::memory_order_relaxed);  // r20 (A): no slot asked: the game's own "no", as it always was
    if (list && !(rule && !dst) && g_lt_n.load(std::memory_order_relaxed)) {
        std::uintptr_t held[L::kHoldMax];
        for (unsigned j = 0; j < L::kHoldMax; ++j) held[j] = g_lt_addr[j].load(std::memory_order_relaxed);
        std::uintptr_t pcs[32];
        unsigned n = 0;
        if (!LtReadList(list, pcs, 32, &n)) {
            g_lt_detour_faults.fetch_add(1, std::memory_order_relaxed);  // fail safe: the game's own check
        } else if (L::ListHasHeld(pcs, n, held, L::kHoldMax) && rule && !HmMayRefuse(list, nullptr)) {
            g_hm_left.fetch_add(1, std::memory_order_relaxed);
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
        const std::uintptr_t a = x.used && !x.menu_new ? BagAt(x.host_idx) : 0;  // r22: menu_new: not refused to him in that menu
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
        if (!mem::Rd(bag + kUse, use) || !use || !mem::Rd(bag + kHeld, held) || held == 1 || !mem::Rd(bag + kHolder, holder) || !LyingOf(held, holder) ||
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
// r15 review fix: slot `idx` is in use with `code`, lying on his ground within kTwinM of `at` (fault-free reads only).
bool HisSameAt(int idx, std::uint32_t code, const float at[3]) {
    const std::uintptr_t bag = BagAt(idx);
    std::uint8_t use = 0, held = 0;
    std::uint64_t holder = 0;
    std::uintptr_t li = 0;
    std::uint32_t k = 0;
    double p[3];
    if (!bag || !mem::Rd(bag + kUse, use) || !use || !mem::Rd(bag + kHeld, held) || held == 1 || !mem::Rd(bag + kHolder, holder) || !LyingOf(held, holder) ||
        !mem::Read(bag + kPos, p, sizeof(p)) || !mem::Rd(bag + kItem, li) || !ListItemOk(li) || !mem::Rd(li + kLiCode, k) || k != code)
        return false;
    const float pf[3] = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
    return R::Finite3(pf) && R::Dist(pf, at) <= R::kTwinM;
}
// r22: slot `idx` is in use with that NameCode now (wherever the piece is), in a live state: not one his game has given up already
// (state 9, deleted a moment later); `any`: that one too.
bool HisSlotHas(int idx, std::uint32_t code, bool any = false) {
    const std::uintptr_t bag = BagAt(idx);
    std::uint8_t use = 0;
    std::uintptr_t li = 0;
    std::uint32_t k = 0;
    return bag && mem::Rd(bag + kUse, use) && (any ? use != 0 : R::LiveState(use)) && mem::Rd(bag + kItem, li) && ListItemOk(li) && mem::Rd(li + kLiCode, k) && k == code;
}
// r22: his piece at `idx` is `code` with a key that lets it be held (no order cargo) and nothing else of hers is about it.
bool HisFreeToHold(int idx, std::uint32_t code) {
    std::uint64_t key = 0, cid = 0;
    return HisSlotHas(idx, code) && mem::Rd(BagAt(idx) + kMission, key) && mem::Rd(BagAt(idx) + kCargoId, cid) && !L::OrderBlocksHold(key, cid) &&
           !g_holds.BySlot(idx) && !GiveSlotTaken(idx);
}
void LtVisible(int idx, bool on) {
    game::Entity* e = BagEntity(idx);
    if (!e) return;
    gate::ScopeMirroring m;
    partner::SetVisible(e, on);
}
void LtSend(L::Picked v, std::uint16_t her_idx, std::uint16_t sid, std::uint32_t code, std::uint8_t why = 0) {
    if (!g_peer) return;
    L::PickedMsg m;
    m.verdict = v, m.why = why, m.her_idx = her_idx, m.sid = sid, m.code = code;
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
    if (idx < 0 && in.on && in.peer && L::Holdable(in.kase, 0)) {  // r15: the far search for every case but story cargo
        idx = FindHisAt(code, x->pos);  // her pick-up outside his census: his whole world
        found_far = idx >= 0;
    }
    // r15 (the case fix): HIS piece's own list item decides (case +0x3B, contents byte +0x3C: cargorules::StoryOf); only story
    // cargo is refused. Not read: the census' case and no contents.
    bool case_read = false;
    if (idx >= 0) {
        std::uintptr_t li = 0;
        std::uint8_t kc[2] = {};
        if (BagAt(idx) && mem::Rd(BagAt(idx) + kItem, li) && ListItemOk(li) && mem::Read(li + kLiCase, kc, sizeof(kc)))
            in.kase = kc[0], in.contents = kc[1], case_read = true;
    }
    // order cargo by HIS piece's order key (+0xB0): her copy may gain one in her sandbox at her pick-up (a dynamic lost-cargo
    // mission of her game), his piece lying in his world has none then; no piece of his found: the table's flag
    std::uint64_t his_order = 0;
    const bool his_order_read = idx >= 0 && BagAt(idx) && mem::Rd(BagAt(idx) + kMission, his_order);
    std::uint64_t his_cid = 0;  // r22 (A): his game's own order of a lost package is no order cargo
    if (his_order) mem::Rd(BagAt(idx) + kCargoId, his_cid);
    in.order = his_order_read ? L::OrderBlocksHold(his_order, his_cid) : (x->flags & R::kOrder) != 0;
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
        LtLog("her pick-up of piece sid %u (NameCode 0x%08X, her slot #%u) at (%.2f, %.2f, %.2f): his piece NOT held: %s (case %u, contents %u%s)", sid, code, her_idx,
              static_cast<double>(x->pos[0]), static_cast<double>(x->pos[1]), static_cast<double>(x->pos[2]), L::WhyText(w), in.kase, in.contents,
              case_read ? ", his piece's list item" : ", the census' case: his piece not read");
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
    h->menu_lay = g_hm_on && g_hm_up;  // r20: held while his menu lists it: it lay loose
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
          "nothing deleted%s (his piece's order key 0x%llX%s; case %u, contents %u; %u held now)",
          sid, code, her_idx, idx, static_cast<double>(h->at[0]), static_cast<double>(h->at[1]), static_cast<double>(h->at[2]),
          found_far ? " (outside his census: found by the far search)" : "", g_lt_guard ? "; his pick-up of it is refused" : "", static_cast<unsigned long long>(order),
          order_read ? "" : ", not read", in.kase, in.contents, g_holds.Count());
    LtSend(L::Picked::held, her_idx, sid, code);
    return true;
}
// r15: a hold that ended with his piece shown again where it lay (world_cargo 7 after the hold).
void LtNoteShown(const L::Hold& h) {
    LtShown& z = g_lt_shown_at[g_lt_shown_next++ % 4];
    z.used = true, z.host_idx = h.host_idx, z.sid = h.sid, z.code = h.code;
    std::memcpy(z.at, h.at, sizeof(z.at));
}
// r22: he took his held piece: her waiting DROP of that slot is answered (never run: it would make a second piece); `at` gets the
// place she put hers down at.
bool DropPendHisFirst(std::uint16_t her_idx, std::uint32_t code, float at[3], double now);
// One hold ends (`step` says why); his piece shown (moved first for `move`).
bool LtEnd(L::Hold& h, L::Step step, const R::Piece* q, double now) {
    const char* why = "";
    bool moved = false;
    if (step == L::Step::move && q) {
        moved = FollowPlace(h.host_idx, h.code, *q, &why);
        if (!moved) LtLog("piece sid %u: her drop at (%.2f, %.2f, %.2f): his piece #%d NOT moved there (%s): shown again where it lay", h.sid,
                          static_cast<double>(q->pos[0]), static_cast<double>(q->pos[1]), static_cast<double>(q->pos[2]), h.host_idx, why);
    }
    // r22: his game deleted the piece meanwhile (it does that to a lost package with an order of its own when he leaves the area, or
    // stays far away from one he had carried): nothing of his to show, and she is told that hers is the only one left
    const bool gone = step == L::Step::show && !HisSlotHas(h.host_idx, h.code);
    if (step != L::Step::took && step != L::Step::delivered && (!gone || HisSlotHas(h.host_idx, h.code, true))) LtVisible(h.host_idx, true);  // r16 (B3): a delivered piece is never shown (C5b)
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
    } else if (step == L::Step::delivered) {  // r16 (B3): his game's lost job delivered his held piece
        ++g_lt_delivered;
        LtLog("piece sid %u: his game delivered his held piece #%d (delivery_lost=3's lost job): the hold ends, nothing shown; 'released' to her", h.sid, h.host_idx);
    } else if (step == L::Step::took) {
        ++g_lt_took;
        float put[3] = {h.at[0], h.at[1], h.at[2]};
        const bool dropped = DropPendHisFirst(h.her_idx, h.code, put, now);  // r22
        R::Give* g = g_give_on ? g_gives.New() : nullptr;
        if (g) {
            *g = R::Give{};
            g->used = true, g->her_idx = h.her_idx, g->code = h.code, g->sid = h.sid, g->made = false, g->host_idx = h.host_idx, g->st = R::GiveSt::taken;
            std::memcpy(g->at, put, sizeof(g->at));
            g->take_id = R::kHoldTakeId | (++g_lt_take_seq & 0x0FFFFFFFu), g->take_tries = 0;
            SendTake(*g, now);
        }
        LtLog("piece sid %u: he picked up his held piece #%d %s: the hold ends%s; %s", h.sid, h.host_idx,
              h.menu_new ? "in his cargo menu, where he had it listed before she took hers (his first)" : "anyway (the can-move refusal did not apply)",
              dropped ? ", her waiting DROP is answered 'he has it'" : "",
              g ? "TAKE asks her game to delete her copy (one owner: the one who holds it)" : "cargo_give is off: her copy stays (two pieces)");
    } else if (gone) {
        LtLog("piece sid %u: his held piece #%d is not in his world any more (his game deleted it, or is about to): the hold ends; her copy stays hers (the only one)", h.sid,
              h.host_idx);
    } else {
        ++g_lt_shown;
        LtNoteShown(h);
        LtLog("piece sid %u: %s: his piece #%d shown again where it lay (%.2f, %.2f, %.2f)", h.sid,
              step != L::Step::show ? "the hold ends"
              : CarryPeer()         ? "her CARRY no longer lists her copy (delivered or deleted in her sandbox) or his piece is not readable"
                                    : "her copy left her Sam (delivered, stored, or her census lost it) or his piece is not readable",
              h.host_idx,
              static_cast<double>(h.at[0]), static_cast<double>(h.at[1]), static_cast<double>(h.at[2]));
    }
    LtSend(L::Picked::released, h.her_idx, h.sid, h.code, gone ? L::kPickedWhyGone : 0);
    h = L::Hold{};
    LtPublish();
    return moved;
}
void LostReholdTick(double now);  // r15 review fix
L::Hold* HoldOfHer(std::uint16_t her_idx, std::uint32_t code, std::uint16_t sid);
// r22 (B): a hold that began in his cargo menu. True: the menu is still up (or settling): only noted where the piece is. After it a
// piece that lies there is held as any other from now on (hidden, refused); any other place is left to the hold's step (`took`).
bool MenuNewTick(L::Hold& h, R::Where his, double now) {
    if (!h.menu_new) return false;
    if (HmHold()) {
        if (his != R::Where::unknown) h.menu_his = !R::LiesThere(his);
        return true;
    }
    if (R::LiesThere(his)) {
        h.menu_new = h.menu_his = false, h.hide_ms = now;
        LtPublish();
        HmLog("piece sid %u NameCode 0x%08X: his cargo menu closed and he left his piece #%d where it lay: hidden and refused from now on (held for her)", h.sid, h.code,
              h.host_idx);
    }
    return false;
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
    LostReholdTick(now);
    // r15 review fix: a held ledger entry whose hold went (shown, released, moved, re-checked away) is not pinned any more
    for (D::Entry& x : g_ledger.e)
        if (x.st == D::St::held && !HoldOfHer(x.her_idx, x.code, 0)) x.st = D::St::ended, x.t_ms = now;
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
    const bool carry = CarryPeer();  // r15: her CARRY decides held / missing (an older guest: her census, as before)
    for (L::Hold& h : g_holds.h) {
        if (!h.used) continue;
        const R::Where his = LiveWhereAt(h.host_idx, h.code);
        if (MenuNewTick(h, his, now)) continue;  // r22 (B)
        const R::Piece* q = HerPiece(h.her_idx, h.code, now);
        L::Her her = L::Her::unknown;
        if (h.recheck && !carry) {
            h.recheck = false;  // r15 review fix: no CARRY from her build (any more): her census decides, as before
        }
        if (h.recheck) {
            her = L::Her::unknown;  // her world changed: hidden until her first CARRY after it (LostResolveRecheck)
        } else if (carry) {
            L::CarryView cv;
            cv.fresh = g_have_carry && now - g_carry_rx_ms <= L::kCarryFreshMs;
            cv.complete = g_carry_rx.complete;
            cv.listed = g_have_carry && g_carry_rx.Find(h.her_idx, h.code) != nullptr;
            cv.newer_than_census = !g_have_rx || g_carry_rx_ms >= g_rx_ms;
            her = L::HerFrom(cv, fresh, !DropPeer() && q && !(q->flags & R::kHeld));  // r15 (B2): her DROP moves it, not her census
        } else {
            her = L::HerOf(fresh, q != nullptr, q && (q->flags & R::kHeld));
        }
        L::MenuNow mn;  // r20 (E): his cargo menu
        mn.on = g_hm_on, mn.up = HmHold();
        mn.used_up = L::MenuUsedUp(h.menu_new, h.menu_his, his);  // r22
        if (mn.on && !mn.up) {
            const std::uintptr_t bag = BagAt(h.host_idx);
            const std::uintptr_t slot = bag ? mem::Q(bag + kHolder) : 0;
            mn.took_slot = L::MenuTookSlot(h.menu_lay, h.menu_slot, slot, g_give_on);
            if (his == R::Where::other && !g_give_on && L::MenuTookSlot(h.menu_lay, h.menu_slot, slot, true))
                HmLog("piece sid %u: his menu put his held piece #%d into another carrier, but cargo_give is off (no TAKE): the hold ends as before", h.sid, h.host_idx);
            if (his != R::Where::other) h.menu_lay = false, h.menu_slot = 0;  // a slot reached later is not this menu's
        }
        const L::Step st = L::StepOf(h, her, his, now, DropPeer() ? L::kDropGraceMs : L::kGoneGraceMs, mn);
        if (st == L::Step::none) continue;
        if (st == L::Step::hide) {
            h.hide_ms = now + L::kHideEveryMs;
            if (g_hm_on && !BagEntity(h.host_idx)) h.hide_ms = now + kTickMs;  // r20: hidden as soon as its entity is back
            LtVisible(h.host_idx, false);
            continue;
        }
        if (st == L::Step::move && q && MenuWaitMove(h.host_idx, h.code, "his held piece's move to her drop", now)) continue;  // r16 (B2)
        LtEnd(h, st, q, now);
    }
}
// r20 review fix: the holds something else ended while his cargo menu was up (`release`): shown once it closed, before LostTick
// reads them (a piece his menu took is left to it: `took`).
void LostReleaseWaits(double now) {
    if (g_role != 1 || !g_hm_on) return;
    L::MenuNow mn;
    mn.on = true, mn.up = HmHold();
    for (L::Hold& h : g_holds.h) {
        if (!h.used || !h.release) continue;
        const L::ReleaseDo d = L::ReleaseStep(mn, g_peer, LiveWhereAt(h.host_idx, h.code));
        if (d == L::ReleaseDo::wait) continue;
        h.release = false;
        if (d == L::ReleaseDo::show) LtEnd(h, L::Step::show, nullptr, now);
    }
}
// The link went / her world was loaded again: every hold ends, his pieces shown again where they lay.
void LostReleaseAll(const char* why) {
    if (g_role != 1 || !g_holds.Count()) return;
    if (HmHold()) {  // r20 review fix: never under his cargo menu
        for (L::Hold& h : g_holds.h) h.release = h.used;
        HmLog("%s: %u piece(s) held for her are shown again when his cargo menu closes", why, g_holds.Count());
        return;
    }
    unsigned n = 0;
    for (L::Hold& h : g_holds.h) {
        if (!h.used) continue;
        LtVisible(h.host_idx, true);
        if (R::Entry* x = g_table.Find(h.sid))
            if (x->owner == R::Owner::guest) x->owner = R::Owner::none, x->owner_req = 0;
        LtNoteShown(h);
        ++n, ++g_lt_shown;
        h = L::Hold{};
    }
    LtPublish();
    LtLog("%s: %u held piece(s) of his shown again where they lay (nothing was deleted)", why, n);
}
// r15 (B1), the host: her world changed (her CARRY's serial / epoch, or her census' serial): every hold stays hidden until her
// first CARRY after the change (LostResolveRecheck): a world-ready edge without a reload (the private room, a pull, a
// cutscene's end) keeps her pieces on her Sam, and releasing then would show his piece while she still carries hers.
void LostMarkRecheck(const char* why) {
    if (g_role != 1 || !g_holds.Count()) return;
    unsigned n = 0;
    for (L::Hold& h : g_holds.h)
        if (h.used && !h.recheck) h.recheck = true, h.missing_ms = -1, ++n;
    if (!n) return;
    ++g_lt_rechecks;
    LtLog("%s: %u hold(s) kept hidden until her first CARRY after it (re-check: kept when it still lists the piece held for her, else shown again)", why, n);
}
// Her CARRY lists the pieces she carries that the host holds for her FIRST (at most kHoldMax = 32 of its 64), so even a CARRY cut
// at 64 pieces (not complete) lists every one of them: the re-check takes her first CARRY after the change, complete or not.
void LostResolveRecheck(const L::Carry& c, bool serial_changed) {
    if (g_role != 1) return;
    bool any = false;
    for (const L::Hold& h : g_holds.h) any = any || (h.used && h.recheck);
    if (!any) return;
    if (g_recheck_serial_set && c.serial != g_recheck_serial) return;  // a CARRY from before her load (her census has the new serial)
    g_recheck_serial_set = false;
    bool used[L::kCarryMax] = {};
    unsigned kept = 0, shown = 0;
    const bool menu = HmHold();
    for (L::Hold& h : g_holds.h) {
        if (!h.used || !h.recheck) continue;
        if (h.job) {  // r16 (B3): her copy was delivered in her sandbox; his game's lost job decides (C4): kept, never shown here
            h.recheck = false, h.missing_ms = -1;
            ++kept;
            continue;
        }
        const int i = L::RecheckMatch(c, h.her_idx, h.code, used);
        if (i >= 0) {
            if (c.it[i].slot != h.her_idx)
                LtLog("piece sid %u: her copy is her slot #%u now (was #%u): the hold follows it", h.sid, c.it[i].slot, h.her_idx);
            h.recheck = false, h.her_idx = c.it[i].slot, h.missing_ms = -1;
            ++kept;
            continue;
        }
        if (menu) continue;  // r20 review fix: not shown under his cargo menu: re-checked by her next CARRY (every second)
        LtVisible(h.host_idx, true);
        if (R::Entry* x = g_table.Find(h.sid))
            if (x->owner == R::Owner::guest) x->owner = R::Owner::none, x->owner_req = 0;
        LtNoteShown(h);
        ++shown, ++g_lt_shown;
        LtLog("piece sid %u: her first CARRY after her world changed no longer lists her copy (NameCode 0x%08X) held: his piece #%d shown again where it lay "
              "(%.2f, %.2f, %.2f)", h.sid, h.code, h.host_idx, static_cast<double>(h.at[0]), static_cast<double>(h.at[1]), static_cast<double>(h.at[2]));
        LtSend(L::Picked::released, h.her_idx, h.sid, h.code);
        h = L::Hold{};
    }
    g_lt_kept += kept;
    LtPublish();
    if (menu && !kept) return;  // nothing decided yet
    if (shown)
        LtLog("%s: %u held piece(s) of his shown again where they lay (her first CARRY after it, serial %u epoch %u, no longer lists them held; nothing was "
              "deleted); %u hold(s) kept",
              serial_changed ? "her world was loaded again" : "her world changed (a world-ready edge)", shown, c.serial, c.epoch, kept);
    else
        LtLog("her world changed (serial %u, epoch %u): %u hold(s) kept (her first CARRY after it still lists them held for her), 0 shown again", c.serial,
              c.epoch, kept);
}
// The host: her CARRY.
void OnCarry(const L::Carry& c, double now) {
    ++g_carry_rx_n;
    const bool first = !g_have_carry;
    const std::uint32_t was_serial = g_her_watch.serial, was_epoch = g_her_watch.epoch;
    g_carry_rx = c, g_have_carry = true, g_carry_rx_ms = now;
    for (L::Hold& h : g_holds.h)  // r16 (B3): her copy's contents condition, written on his piece before his game delivers it
        if (h.used)
            if (const L::CarryItem* it = c.Find(h.her_idx, h.code))
                if (it->life != 0xFF) h.her_life = it->life;
    if (first) LtLog("her first CARRY #%u: %u piece(s) in her holders (%u held for her)%s, world serial %u, epoch %u", c.seq, c.n, c.Count(L::kCarryHeld),
                     c.complete ? "" : ", not complete", c.serial, c.epoch);
    const bool changed = g_her_watch.See(c.serial, c.epoch);
    const bool serial_changed = changed && c.serial != was_serial;
    if (changed) {
        char why[160];
        std::snprintf(why, sizeof(why), "her world changed (her CARRY: serial %u -> %u, epoch %u -> %u)", was_serial, c.serial, was_epoch, c.epoch);
        LostMarkRecheck(why);
    }
    LostResolveRecheck(c, serial_changed || g_recheck_serial_set);
}
// His world was loaded again: his slots are not valid any more; nothing to show (his pieces lie where his save has them).
void LostForget(const char* why) {
    if (g_role != 1) return;
    for (LtShown& z : g_lt_shown_at) z = LtShown{};  // r15: his slots and places after a hold are not valid any more either
    if (!g_holds.Count()) return;
    // r15 review fix: releasing here left her copy on her Sam and his piece free to pick up (two pieces). A slot that still holds
    // that piece where it lay (his world counter moved without a reload: a late join's offer) keeps its hold; any other is looked
    // for again where it lay once his world is in (LostReholdTick: held again, or 'released' after kReholdMs). A slot that is
    // another piece now is never touched (its entity is not ours to show).
    const double now = link::NowMsPrecise();
    unsigned kept = 0, again = 0;
    for (L::Hold& h : g_holds.h) {
        if (!h.used) continue;
        if (HisSameAt(h.host_idx, h.code, h.at)) {
            h.recheck = true, h.missing_ms = -1, h.hide_ms = now;  // hidden again at once; her next CARRY re-checks it
            ++kept;
            continue;
        }
        Rehold* r = nullptr;
        for (Rehold& x : g_rehold)
            if (!r && !x.used) r = &x;
        if (r) {
            *r = Rehold{};
            r->used = true, r->her_idx = h.her_idx, r->sid = h.sid, r->code = h.code, r->until = now + kReholdMs;
            std::memcpy(r->at, h.at, sizeof(r->at));
            ++again;
        } else {
            LtSend(L::Picked::released, h.her_idx, h.sid, h.code);
        }
        if (R::Entry* x = g_table.Find(h.sid))
            if (x->owner == R::Owner::guest) x->owner = R::Owner::none, x->owner_req = 0;
        h = L::Hold{};
    }
    LtPublish();
    LtLog("%s: %u hold(s) kept (the same piece where it lay: her next CARRY re-checks them), %u looked for again where they lay (held again when found)", why,
          kept, again);
}
// r15 review fix, the host: the link went with holds and her CARRY known: every hold stays hidden (his pick-up still refused)
// and is re-checked by her first CARRY after the link is back; LostLinkDownTick releases them after kLinkKeepMs.
void LostKeepAcrossLink(const char* why, double now) {
    const unsigned before = g_lt_rechecks;
    LostMarkRecheck(why);
    if (g_lt_rechecks != before) ++g_lt_link_kept;
    g_lt_link_down_ms = now;
}
void LostLinkDownTick(double now) {
    if (g_role != 1 || g_lt_link_down_ms < 0) return;
    if (!g_holds.Count()) {
        g_lt_link_down_ms = -1;
        return;
    }
    if (now - g_lt_link_down_ms >= kLinkKeepMs && !HmHold()) {  // r20 review fix: after his cargo menu, not under it
        g_lt_link_down_ms = -1;
        LostReleaseAll("the link stayed down for 5 minutes");
        return;
    }
    for (L::Hold& h : g_holds.h) {
        if (h.used && h.menu_new && (MenuNewTick(h, LiveWhereAt(h.host_idx, h.code), now) || h.menu_new)) continue;  // r22: his menu, or he has it
        if (h.used && now >= h.hide_ms) h.hide_ms = now + L::kHideEveryMs, LtVisible(h.host_idx, false);
    }
}
// r15 (B1), the guest: her world changed (a world-ready rising edge: a reload, a native retry, a Knot Space return, but also the
// private room, a pull: world_cargo 9 stands in for those). Only the remembered held pick-ups (guest_state's pack filter, the
// held flag in her CARRY) whose piece her holders no longer carry are forgotten; a piece she still carries stays hers, and the
// host keeps its hold (his re-check: her first CARRY after the change). The 5 s order-key re-reads and her ground
// pieces' order keys of slots that no longer hold that piece go too (a stale slot could match an unrelated piece).
bool HerCarries(int idx, std::uint32_t code);
void SendCarryNow(double now, const char* why);
void KeepBegin(const char* why, double now);
void LostHerWorld(const char* why, bool serial_changed = false) {
    if (serial_changed && g_keep_want && g_host_carry) {  // r16 (B1, cargo_hold_keep): a real load: every held pick-up is taken back
        KeepBegin(why, link::NowMsPrecise());
    } else {
        if (serial_changed && g_keep_want)
            KeepLog("%s: no keep: the host's build has no CARRY re-check (CAPS3 without kCap3CargoCarry: a v1.0.10 host with lost_take=1): his pieces are shown again "
                    "where they lay, as before", why);
        unsigned n = 0, kept = 0;
        for (LtMine& m : g_lt_mine) {
            if (m.idx < 0) continue;
            if (HerCarries(m.idx, m.code)) ++kept;
            else ++n, m = LtMine{};
        }
        if (n || kept)
            LtLog("%s (world epoch %u): %u remembered held pick-up(s) forgotten here (her holders no longer carry them: the host shows his pieces again where they lay), "
                  "%u kept (she still carries them: the host keeps their holds)",
                  why, g_epoch.epoch, n, kept);
    }
    for (LtOrder& o : g_lt_due)
        if (o.used && !HerCarries(o.idx, o.code)) o = LtOrder{};
    for (LtOrder& o : g_lt_ground)
        if (o.used && !HerRead(o.idx, o.code).known) o = LtOrder{};
}
// The guest: the host's answer to her pick-up. Her piece's order key now and before (the census' read); re-read in 5 s.
void DropOnPicked(const L::PickedMsg& m);
void KeepReleased(const L::PickedMsg& m, double now);
void OnPicked(const L::PickedMsg& m, double now) {
    ++g_lt_rx;
    DropOnPicked(m);  // r15 (B2): her PICK answered (the outbox); his_first deletes her copy
    if (m.verdict == L::Picked::his_first) return;
    const std::uintptr_t bag = BagAt(m.her_idx);
    std::uint64_t ord = 0;
    const bool rd = m.verdict == L::Picked::held && bag && HerRead(m.her_idx, m.code).known && mem::Rd(bag + kMission, ord);
    bool before_known = false;
    std::uint64_t before = 0;
    for (const LtOrder& o : g_lt_ground)
        if (o.used && o.idx == m.her_idx && o.code == m.code) before_known = true, before = o.mission;
    if (m.verdict != L::Picked::held) {
        unsigned forgot = 0;
        if (m.verdict == L::Picked::released) {  // r15: the hold ended: not hers to leave out of her saved pack any more
            for (LtMine& x : g_lt_mine)  // r16 fixer: by the host's sid too (a 'released' after his reload names her slot before her load)
                if (x.idx >= 0 && L::ReleasedNames(x.idx, x.sid, x.code, m.her_idx, m.sid, m.code)) x = LtMine{}, ++forgot;
            KeepReleased(m, now);  // r16 (B1): a keep entry not restored yet is skipped; a restored copy deleted (guarded, C11)
        }
        LtLog("the host's answer for her piece #%u NameCode 0x%08X (sid %u): %s%s", m.her_idx, m.code, m.sid, L::PickedText(m.verdict),
              forgot ? " (her remembered held pick-up forgotten)" : "");
        return;
    }
    LtLog("the host's answer for her pick-up of her piece #%u NameCode 0x%08X (sid %u): %s; her piece's order key %s0x%llX (before her pick-up %s0x%llX): %s", m.her_idx,
          m.code, m.sid, L::PickedText(m.verdict), rd ? "" : "NOT read ", static_cast<unsigned long long>(ord), before_known ? "" : "not read, ",
          static_cast<unsigned long long>(before), rd ? L::OrderKeyText(before, before_known, ord) : "-");
    if (rd && ord && ord != before) ++g_lt_gained;
    {  // round 50 (r14): guest_state leaves it out of her saved pack; r15: her CARRY flags it held (a resend is not a second entry)
        LtMine* slot = nullptr;
        for (LtMine& x : g_lt_mine)
            if (x.idx == static_cast<int>(m.her_idx) && x.code == m.code) slot = &x;
        if (!slot)
            for (LtMine& x : g_lt_mine)
                if (!slot && x.idx < 0) slot = &x;
        if (!slot) slot = &g_lt_mine[g_lt_mine_next++ % L::kHoldMax];
        const bool same = slot->idx == static_cast<int>(m.her_idx) && slot->code == m.code;  // a resend keeps the memo
        if (!same) *slot = LtMine{static_cast<int>(m.her_idx), m.code, m.sid};
        slot->sid = m.sid;
        if (!slot->pick_known) {  // r16 (B1): where it lay when she picked it up (her PICK's track, else her follow's first place)
            for (const Track& t : g_tracks)
                if (t.used && t.idx == m.her_idx && t.code == m.code && (t.lay[0] != 0 || t.lay[1] != 0 || t.lay[2] != 0) && R::Finite3(t.lay))
                    std::memcpy(slot->pick, t.lay, sizeof(slot->pick)), slot->pick_known = true;
            for (const R::Follow& f : g_follows.f)
                if (!slot->pick_known && f.used && f.her_idx == static_cast<int>(m.her_idx) && f.code == m.code && R::Finite3(f.origin))
                    std::memcpy(slot->pick, f.origin, sizeof(slot->pick)), slot->pick_known = true;
        }
    }
    SendCarryNow(now, "the host's held answer");
    for (LtOrder& o : g_lt_due)
        if (!o.used) {
            o.used = true, o.idx = m.her_idx, o.code = m.code, o.mission = ord, o.due_ms = now + L::kOrderCheckMs;
            break;
        }
}

// ---------------------------------------------------------------- r15 (B2): cargo_drop (cargo_drop_rules.hpp)
// The game's fields read and written here, beyond the census': +0x30 the coating, +0x34 the contents life (their durations in
// the list item at +0x58 / +0x54; the getters 0x142CD1F90 / 0x142CD1FE0 byte-checked), +0x100 the material amount (f32; a
// piece whose list item's +0x40 descriptor derives from DSGameRawMaterialtListItem: res_ledger's read site 0x142D10D74
// 'vaddss xmm0, xmm0, [rsi+0x100]' byte-checked), +0x204 / +0x208 / +0x20C the flags (logged on a made piece: the wasted-cargo
// report needs +0x204 0x100 / 0x200 or +0x20C 0x4000, the predicate 0x142CCE950 byte-checked; 0x800000 marks a piece made from
// server data, never deleted by cargo_gone_delete).
constexpr std::uintptr_t kCoat = 0x30, kAmount = 0x100, kBagXf2 = 0x20C, kLiMat = 0x40, kLiCoatDur = 0x58;
constexpr std::uint32_t kBagOnline = 0x800000;
constexpr std::uintptr_t kMatAmountSite = 0x2D10D74, kCoatGetterSite = 0x2CD1F90, kWastedPredSite = 0x2CCE950;
constexpr const char* kMatAmountSig = "C5 FA 58 86 00 01 00 00";
constexpr const char* kCoatGetterSig = "48 8B 41 28 C5 E8 57 D2 C5 F8 57 C0 8B 50 58 C4 E1 EA 2A D2 C5 F8 2E D0 7A 02 74 1B C5 FA 10 49 30";
constexpr const char* kWastedPredSig = "F7 81 04 02 00 00 00 03 00 00 75 0F F7 81 0C 02 00 00 00 40 00 00 75 03 32 C0 C3";

bool DropPeer() { return g_role == 1 && g_drop_on && scene::PeerCaps3(scenerules::kCap3CargoDrop); }
bool GuestDropOn() { return g_role == 2 && g_drop_on && scene::PeerCaps3(scenerules::kCap3CargoDrop); }
void DrLog(const char* fmt, ...) {
    if (g_dr_lines >= 400) return;
    ++g_dr_lines;
    char line[600];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    Log("[wcargo] %s: drop: %s", RoleName(), line);
}

// A material list item (its +0x40 descriptor's RTTI; cached by the descriptor's vtable).
bool MaterialItem(std::uintptr_t li) {
    static std::uintptr_t yes[8] = {}, no[8] = {};
    static unsigned ny = 0, nn = 0;
    const std::uintptr_t mat = li ? mem::Q(li + kLiMat) : 0;
    const std::uintptr_t vt = mat ? mem::Q(mat) : 0;
    if (!vt) return false;
    for (unsigned i = 0; i < ny; ++i)
        if (yes[i] == vt) return true;
    for (unsigned i = 0; i < nn; ++i)
        if (no[i] == vt) return false;
    const bool ok = mem::DerivesFrom(mem::RttiOf(mat), "DSGameRawMaterialtListItem");
    if (ok && ny < 8) yes[ny++] = vt;
    else if (!ok && nn < 8) no[nn++] = vt;
    return ok;
}
// One piece read now (fault-free reads only).
struct BagInfo {
    std::uintptr_t bag = 0, li = 0;
    std::uint32_t code = 0;
    std::uint8_t use = 0, held = 0, kase = 0, contents = 0, vol = 0;
    std::uint64_t holder = 0, order = 0;
    std::int32_t ent = -1;
    std::uint32_t f204 = 0, f208 = 0, f20c = 0, life_dur = 0, coat_dur = 0;
    float pos[3] = {}, q[4] = {0, 0, 0, 1};
    float life = 0, coat = 0, amount = 0;
    bool material = false;
    bool menu = false;  // r16 (B2, cargo_menu_ground=1): in the cargo menu's ground carrier (lying on the ground)
    bool Ground() const { return (!holder && held != 1) || menu; }
    std::uint8_t LifeByte() const { return g_life_ok ? cargorules::CondByte(life, life_dur) : cargorules::kCondUnknown; }
    std::uint8_t CoatByte() const { return g_coat_ok ? cargorules::CondByte(coat, coat_dur) : cargorules::kCondUnknown; }
};
bool ReadBag(int idx, BagInfo& o) {
    o = BagInfo{};
    o.bag = BagAt(idx);
    std::uint8_t b[kBagXf2 + 4];
    if (!o.bag || !mem::Read(o.bag, b, sizeof(b)) || !b[kUse]) return false;
    o.use = b[kUse], o.held = b[kHeld];
    std::memcpy(&o.li, b + kItem, 8);
    if (!ListItemOk(o.li) || !mem::Rd(o.li + kLiCode, o.code)) return false;
    std::memcpy(&o.holder, b + kHolder, 8);
    o.menu = g_menu_on && MenuGroundOf(o.held, o.holder);
    std::memcpy(&o.order, b + kMission, 8);
    std::memcpy(&o.ent, b + kEntity, 4);
    std::memcpy(&o.f204, b + kBagFlags, 4);
    std::memcpy(&o.f208, b + kBagXfFlags, 4);
    std::memcpy(&o.f20c, b + kBagXf2, 4);
    std::memcpy(&o.coat, b + kCoat, 4);
    std::memcpy(&o.life, b + kLife, 4);
    double p[3];
    std::memcpy(p, b + kPos, sizeof(p));
    for (int a = 0; a < 3; ++a) o.pos[a] = static_cast<float>(p[a]);
    float rot[3][3];
    std::memcpy(rot, b + kRot, sizeof(rot));
    R::QuatFromRows(rot, o.q);
    std::uint8_t lf[4] = {};
    if (mem::Read(o.li + kLiCase, lf, sizeof(lf))) o.kase = lf[0], o.contents = lf[1], o.vol = lf[3];
    mem::Rd(o.li + kLiLifeDur, o.life_dur);
    mem::Rd(o.li + kLiCoatDur, o.coat_dur);
    o.material = MaterialItem(o.li);
    if (o.material) std::memcpy(&o.amount, b + kAmount, 4);
    if (!std::isfinite(o.amount) || o.amount < 0) o.amount = 0;
    return R::Finite3(o.pos);
}
bool WriteF32(std::uintptr_t a, float v) {
    SIZE_T done = 0;
    return a && WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(a), &v, sizeof(v), &done) && done == sizeof(v);
}
// Her drop's condition and amount on his piece `idx` (made: hers; moved: the amount only lowered). Logged; counts.
void ApplyDropState(int idx, bool made, std::uint8_t life, std::uint8_t coat, float amount, const char* what) {
    BagInfo h;
    if (!ReadBag(idx, h)) return;
    unsigned set = 0;
    const double lv = handrules::ValueOf(life, h.life_dur), cv = handrules::ValueOf(coat, h.coat_dur);
    if (g_life_ok && lv >= 0 && WriteF32(h.bag + kLife, static_cast<float>(lv))) ++set;
    if (g_coat_ok && cv >= 0 && WriteF32(h.bag + kCoat, static_cast<float>(cv))) ++set;
    if (set) ++g_dr_conds;
    const double am = D::AmountFor(made, h.amount, amount);
    bool am_set = false;
    if (h.material && am >= 0 && g_amount_ok && WriteF32(h.bag + kAmount, static_cast<float>(am))) am_set = true, ++g_dr_amounts;
    float back = 0;
    if (h.material) mem::Rd(h.bag + kAmount, back);
    DrLog("%s piece #%d (NameCode 0x%08X): condition from her piece (%u field(s): contents %.1f%%, coating %.1f%%); %s", what, idx, h.code, set,
          cargorules::CondPercent(life), cargorules::CondPercent(coat), h.material ? "a material" : "not a material");
    if (h.material)
        DrLog("%s piece #%d (NameCode 0x%08X): material amount: his %.1f, hers %.1f -> %s, read back %.1f", what, idx, h.code, static_cast<double>(h.amount),
              static_cast<double>(amount),
              am_set ? "set" : (am >= 0 && !g_amount_ok) ? "NOT set (res_ledger's read site 0x142D10D74 does not match)" : am >= 0 ? "NOT set" : "left (never raised)",
              static_cast<double>(back));
}

// ---- the host
void DrSendPicked(D::Entry* e, std::uint16_t her_idx, std::uint16_t sid, std::uint32_t code, L::Picked v, std::uint8_t why) {
    L::PickedMsg m;
    m.verdict = v, m.why = why, m.her_idx = her_idx, m.sid = sid, m.code = code;
    std::uint8_t b[L::kPickedSize];
    if (g_peer) Send(b, L::EncodePicked(m, b, sizeof(b)), "BAG1 picked");
    if (e) e->ans_type = L::kTypePicked, e->ans_verdict = static_cast<std::uint8_t>(v), e->ans_why = why;
}
void DrSendDropped(D::Entry* e, std::uint32_t id, std::uint16_t sid, int host_idx, std::uint32_t code, D::Dropped v, D::DropWhy why) {
    D::DroppedMsg m;
    m.verdict = v, m.id = id, m.sid = sid, m.host_idx = host_idx >= 0 ? static_cast<std::uint16_t>(host_idx) : 0xFFFF, m.code = code, m.why = why;
    std::uint8_t b[D::kDroppedSize];
    if (g_peer) Send(b, D::EncodeDropped(m, b, sizeof(b)), "BAG1 dropped");
    if (e) e->ans_type = D::kTypeDropped, e->ans_verdict = static_cast<std::uint8_t>(v), e->ans_why = static_cast<std::uint8_t>(why), e->ans_id = id;
}
L::Hold* HoldOfHer(std::uint16_t her_idx, std::uint32_t code, std::uint16_t sid) {
    for (L::Hold& h : g_holds.h)
        if (h.used && h.her_idx == her_idx && h.code == code) return &h;
    if (sid)
        for (L::Hold& h : g_holds.h)
            if (h.used && h.sid == sid && h.code == code) return &h;
    return nullptr;
}
// His piece `idx` held for her (lost_take's hold: hidden where it lies, his pick-up refused). False: no free hold.
// r22 (B): `lay`: his cargo menu is up and lists it: where it lay before that menu; hidden and refused only once the menu closed.
bool HoldPiece(int idx, std::uint16_t sid, std::uint16_t her_idx, std::uint32_t code, bool far_find, double now, const D::MenuLay* lay = nullptr) {
    if (R::Give* g = g_give_on ? g_gives.ByHost(idx, code) : nullptr) {
        if (g->made) return false;
        R::GiveEnd(*g, now);
        LtLog("piece sid %u: the give of his moved piece #%d ends (she took her piece back): the hold takes over", sid, idx);
    }
    L::Hold* h = g_holds.New();
    if (!h) return false;
    *h = L::Hold{};
    h->used = true, h->sid = sid, h->host_idx = idx, h->her_idx = her_idx, h->code = code, h->since_ms = now, h->hide_ms = now + L::kHideEveryMs;
    h->menu_lay = g_hm_on && g_hm_up;  // r20: held while his menu lists it: it lay loose
    BagInfo b;
    if (ReadBag(idx, b)) std::memcpy(h->at, b.pos, sizeof(h->at));
    if (lay) {
        h->menu_new = h->menu_lay = true;
        if (!g_hm_up) h->menu_slot = b.holder;  // the menu closed just now (settling): the slot it left the piece in
        std::memcpy(h->at, lay->at, sizeof(h->at));  // in the menu its place is not one of the world
    } else {
        LtVisible(idx, false);
    }
    if (R::Entry* x = sid ? g_table.Find(sid) : nullptr) x->owner = R::Owner::guest, x->owner_req = 0;
    LtPublish();
    ++g_lt_held;
    if (far_find) ++g_lt_far;
    LtLog("her pick-up of piece sid %u (NameCode 0x%08X, her slot #%u): HIS piece #%d at (%.2f, %.2f, %.2f)%s HELD for her: %s, owner the guest, "
          "nothing deleted%s (his piece's order key 0x%llX; case %u, contents %u; %u held now; her PICK)",
          sid, code, her_idx, idx, static_cast<double>(h->at[0]), static_cast<double>(h->at[1]), static_cast<double>(h->at[2]),
          far_find ? " (outside his census: found by the far search)" : "",
          lay ? "his cargo menu is up and it lay there before (hidden and refused to him once the menu closes, unless he takes it there: then his is first)" : "hidden where it lies",
          !lay && g_lt_guard ? "; his pick-up of it is refused" : "", static_cast<unsigned long long>(b.order), b.kase,
          b.contents, g_holds.Count());
    return true;
}
// r15 review fix, the host: his world was loaded again: each piece of his that was held for her is found again where it lay
// (FindHisAt) and held again (re-checked by her next CARRY); not found within kReholdMs: 'released' (her copy stays hers).
void LostReholdTick(double now) {
    for (Rehold& r : g_rehold) {
        if (!r.used) continue;
        const int idx = FindHisAt(r.code, r.at);
        if (idx >= 0 && HoldPiece(idx, 0, r.her_idx, r.code, false, now)) {
            if (L::Hold* h = HoldOfHer(r.her_idx, r.code, 0)) h->recheck = true, h->missing_ms = -1;
            ++g_lt_reheld;
            LtLog("his world was loaded again: his piece #%d (NameCode 0x%08X) found again where it lay (%.2f, %.2f, %.2f): HELD for her again (her slot #%u; her next "
                  "CARRY re-checks it)",
                  idx, r.code, static_cast<double>(r.at[0]), static_cast<double>(r.at[1]), static_cast<double>(r.at[2]), r.her_idx);
            r = Rehold{};
            continue;
        }
        if (now < r.until) continue;
        LtSend(L::Picked::released, r.her_idx, r.sid, r.code);
        LtLog("his world was loaded again: no piece of his (NameCode 0x%08X) where it lay (%.2f, %.2f, %.2f) within %.0f s: 'released' (her copy stays hers)", r.code,
              static_cast<double>(r.at[0]), static_cast<double>(r.at[1]), static_cast<double>(r.at[2]), kReholdMs / 1000);
        r = Rehold{};
    }
}
// Her PICK (the host).
void OnPickMsg(const D::Pick& p, double now) {
    ++g_dr_rx_pick;
    D::Entry* e = g_ledger.Get(p.her_idx, p.code, now);
    D::PickIn in;
    // r15 review fix: a sequence counts only within one game process of hers (the id's nonce; her counter is per process, never
    // per track), and a recorded 'held' is repeated only while the hold exists
    const D::Resend rs = D::PickResend(e, p.id, p.seq, HoldOfHer(p.her_idx, p.code, 0) != nullptr, L::kTypePicked, static_cast<std::uint8_t>(L::Picked::held));
    if (rs == D::Resend::stale) {
        ++g_dr_stale;
        DrLog("her PICK #%u of her piece #%u (NameCode 0x%08X) is older than the newest message for that slot (seq %u < %u): answered 'not held', nothing done", p.id,
              p.her_idx, p.code, p.seq, e->seq);
        DrSendPicked(nullptr, p.her_idx, p.sid, p.code, L::Picked::refused, 0);
        return;
    }
    in.duplicate = rs == D::Resend::again;
    if (in.duplicate) {
        ++g_dr_dups;
        const L::Picked v = static_cast<L::Picked>(e->ans_verdict ? e->ans_verdict : 3);
        DrLog("her PICK #%u of her piece #%u (NameCode 0x%08X) again: answered from the record (%s)", p.id, p.her_idx, p.code, L::PickedText(v));
        DrSendPicked(nullptr, p.her_idx, p.sid, p.code, v, e->ans_why);
        return;
    }
    // his piece for it: her slot's hold, her slot's give (made / moved), the table (her census' sid or slot), the far_find search
    int idx = -1;
    bool far_find = false;
    std::uint16_t sid = p.sid;
    L::Hold* same = HoldOfHer(p.her_idx, p.code, 0);
    R::Give* g = g_give_on ? g_gives.Find(p.her_idx, p.code) : nullptr;
    if (g && g->st == R::GiveSt::making) {
        // r15 review fix: her DROP's piece is being made (not found in his world yet) and she picked hers back up: the made piece
        // is deleted when it arrives (DropMade), her copy is hers only; his world is never searched now (the new piece could be
        // found there and held)
        const unsigned k = static_cast<unsigned>(g - g_gives.g);
        if (g_give_meta[k].used) g_give_meta[k].unmake = true;
        ++g_dr_unmade;
        DrLog("her PICK #%u of her piece #%u (NameCode 0x%08X): the piece made for her DROP is not in his world yet: deleted when it arrives; hers only", p.id, p.her_idx,
              p.code);
        DrSendPicked(e, p.her_idx, 0, p.code, L::Picked::not_his, 0);
        if (e) e->st = D::St::hers, e->host_idx = -1, e->seq = p.seq, e->seq_known = true, e->nonce = p.id & D::kNonceMask, e->ans_id = p.id, e->t_ms = now;
        return;
    }
    if (same) idx = same->host_idx, sid = same->sid, in.held_same = true;
    if (idx < 0 && g && g->host_idx >= 0) {
        idx = g->host_idx;
        if (g->st == R::GiveSt::taken) in.his = R::Where::on_sam;  // he picked it up: TAKE in flight
        if (g->made && g->st == R::GiveSt::lying && R::LiesThere(LiveWhereAt(idx, p.code))) in.made_untouched = true;
    }
    if (idx < 0 && sid)
        if (const R::Entry* x = g_table.Find(sid))
            if (x->code == p.code && x->idx[R::kHostW] >= 0) idx = x->idx[R::kHostW];
    if (idx < 0)
        for (const R::Entry& x : g_table.e)
            if (x.used && x.code == p.code && x.idx[R::kGuestW] == static_cast<int>(p.her_idx) && x.idx[R::kHostW] >= 0) idx = x.idx[R::kHostW], sid = x.sid;
    // r15 review fix (run 20261214-171320): her census dropped her slot from the table entry before her PICK arrived and his
    // piece is already on his Sam (the far search reads only his ground): the table's piece of that NameCode where hers lay
    if (idx < 0)
        for (const R::Entry& x : g_table.e)
            if (idx < 0 && x.used && x.code == p.code && x.idx[R::kHostW] >= 0 && R::Dist(x.pos, p.pos) <= R::kTwinM) idx = x.idx[R::kHostW], sid = x.sid;
    if (idx < 0) {
        idx = FindHisAt(p.code, p.pos);
        far_find = idx >= 0;
    }
    if (idx < 0)  // r22: her census dropped her slot from the table just before this PICK, and her copy lay away from his
        if (const R::Entry* x = g_table.ByHerLast(p.her_idx, p.code); x && HisFreeToHold(x->idx[R::kHostW], p.code)) {
            idx = x->idx[R::kHostW], sid = x->sid;
            DrLog("her PICK #%u of her piece #%u (NameCode 0x%08X) at (%.2f, %.2f, %.2f): her copy of piece sid %u until just now, %.1f m from his #%d", p.id, p.her_idx,
                  p.code, static_cast<double>(p.pos[0]), static_cast<double>(p.pos[1]), static_cast<double>(p.pos[2]), sid, R::Dist(x->pos, p.pos), idx);
        }
    // r22 (B): his cargo menu is up (or closed and no census since): his loose pieces as they lay before it
    const D::MenuLay* lay = nullptr;
    if (!same && g_hm_on && (HmHold() || g_menu_mem_ms < g_hm_edge_ms)) {
        std::uint64_t cid = 0;
        if (idx >= 0) {
            if (mem::Rd(BagAt(idx) + kCargoId, cid)) lay = g_menu_mem.At(idx, p.code, cid);
        } else {
            const auto free = [&](const D::MenuLay& y) { return HisFreeToHold(y.idx, y.code) && mem::Rd(BagAt(y.idx) + kCargoId, cid) && cid == y.cid; };
            // by the session id first: her copy may have rolled away from his (run 20261221-205901: 5.5 m); then by the place
            const std::uint16_t hers = sid ? sid : g_table.SidOfHers(p.her_idx, p.code);
            lay = g_menu_mem.BySid(hers, p.code, free);
            if (lay && R::Dist(lay->at, p.pos) > R::kTwinM)
                DrLog("her PICK #%u of her piece #%u (NameCode 0x%08X) at (%.2f, %.2f, %.2f): her copy of piece sid %u, %.1f m from where his #%d lay before his cargo menu", p.id,
                      p.her_idx, p.code, static_cast<double>(p.pos[0]), static_cast<double>(p.pos[1]), static_cast<double>(p.pos[2]), hers, R::Dist(lay->at, p.pos), lay->idx);
            if (!lay) lay = g_menu_mem.Near(p.code, p.pos, free);
            if (lay) idx = lay->idx;
        }
    }
    if (idx >= 0 && !sid)
        for (const R::Entry& x : g_table.e)
            if (x.used && x.code == p.code && x.idx[R::kHostW] == idx) sid = x.sid;
    if (idx >= 0 && !sid)  // his piece outside his census: her census' entry for her piece names it
        for (const R::Entry& x : g_table.e)
            if (x.used && x.code == p.code && x.idx[R::kGuestW] == static_cast<int>(p.her_idx) && x.idx[R::kHostW] < 0) sid = x.sid;
    if (idx >= 0 && !sid && lay) sid = lay->sid;
    BagInfo hb;
    const bool hrd = idx >= 0 && ReadBag(idx, hb) && hb.code == p.code;
    in.found = idx >= 0 && hrd;
    if (in.found && in.his == R::Where::unknown) in.his = LiveWhereAt(idx, p.code);
    in.held_other = in.found && !same && g_holds.BySlot(idx) != nullptr;
    in.story = cargorules::StoryOf(hrd ? hb.kase : p.kase, hrd ? hb.contents : p.contents) != cargorules::Story::none;
    std::uint64_t hcid = 0;  // r22 (A): his game's own order of a lost package is no order cargo
    if (hrd) mem::Rd(hb.bag + kCargoId, hcid);
    in.order = hrd && L::OrderBlocksHold(hb.order, hcid) && !in.made_untouched;
    in.menu_lay = lay && hrd && HmHold() && !in.order && HisSlotHas(idx, p.code) && !(g && (g->made || g->st == R::GiveSt::taken)) && !(hb.f204 & kBagDelivered);
    in.full = e == nullptr;
    const D::PickDo d = D::PickDecide(in);
    std::uint8_t why = 0;
    switch (d) {
        case D::PickDo::hold:
            if (same) same->release = false;  // she holds it again
            if (same || HoldPiece(idx, sid, p.her_idx, p.code, far_find, now, in.menu_lay ? lay : nullptr)) {
                ++g_dr_held;
                DrSendPicked(e, p.her_idx, sid, p.code, L::Picked::held, 0);
                if (e) e->st = D::St::held, e->host_idx = idx, e->sid = sid;
                break;
            }
            why = L::kPickedWhyFull;  // no free hold (32): his first, never two pieces
            [[fallthrough]];
        case D::PickDo::his_first:
            ++g_dr_first;
            if (in.full) why = L::kPickedWhyFull;
            DrLog("her PICK #%u of her piece #%u (NameCode 0x%08X) at (%.2f, %.2f, %.2f): HIS FIRST (%s): her copy is asked to go", p.id, p.her_idx, p.code,
                  static_cast<double>(p.pos[0]), static_cast<double>(p.pos[1]), static_cast<double>(p.pos[2]),
                  why == L::kPickedWhyFull ? "his world is tracking too many shared pieces"
                  : in.held_other          ? "his piece is held for another piece of hers"
                                           : R::WhereText(in.his));
            DrSendPicked(e, p.her_idx, sid, p.code, L::Picked::his_first, why);
            if (e) e->st = D::St::ended, e->host_idx = idx;
            break;
        case D::PickDo::not_his:
            ++g_dr_hers;
            DrLog("her PICK #%u of her piece #%u (NameCode 0x%08X) at (%.2f, %.2f, %.2f): no piece of his there: hers only", p.id, p.her_idx, p.code,
                  static_cast<double>(p.pos[0]), static_cast<double>(p.pos[1]), static_cast<double>(p.pos[2]));
            DrSendPicked(e, p.her_idx, 0, p.code, L::Picked::not_his, 0);
            if (e) e->st = D::St::hers, e->host_idx = -1;
            break;
        case D::PickDo::unmake:
            ++g_dr_unmade;
            if (g && GiveUnmake(*g, " (she picked her own piece back up: her PICK)")) g_given.Drop(g->her_idx, g->code);
            if (g) R::GiveEnd(*g, now), ++g_give_unmade;
            DrSendPicked(e, p.her_idx, 0, p.code, L::Picked::not_his, 0);
            if (e) e->st = D::St::hers, e->host_idx = -1;
            break;
        case D::PickDo::claim: {
            ++g_dr_claim;
            DrLog("her PICK #%u of her piece #%u (NameCode 0x%08X): his piece #%d is ORDER cargo (order key 0x%llX): the hand-over's claim", p.id, p.her_idx, p.code, idx,
                  static_cast<unsigned long long>(hb.order));
            R::Request r;
            r.kind = R::ReqKind::her_copy, r.id = g_synth_req++, r.sid = sid, r.code = p.code;
            std::memcpy(r.pos, p.pos, sizeof(r.pos));
            const R::Answer a = HostClaim(r);
            if (g_peer) SendAnswer(a);
            DrSendPicked(e, p.her_idx, sid, p.code, L::Picked::refused, 0);
            if (e) e->st = D::St::h_ground, e->host_idx = idx;
            break;
        }
        case D::PickDo::refuse:
            ++g_dr_pick_refused;
            DrLog("her PICK #%u of her piece #%u (NameCode 0x%08X): story cargo (case %u, contents %u): not held (her game refuses that pick-up with cargo_story_lock)", p.id,
                  p.her_idx, p.code, hrd ? hb.kase : p.kase, hrd ? hb.contents : p.contents);
            DrSendPicked(e, p.her_idx, sid, p.code, L::Picked::refused, 0);
            break;
        case D::PickDo::again: break;
    }
    if (e) {
        e->seq = p.seq, e->seq_known = true, e->nonce = p.id & D::kNonceMask, e->ans_id = p.id, e->t_ms = now;
        std::memcpy(e->at, p.pos, sizeof(e->at));
    }
}
// Her drop as a census piece (LtEnd's / FollowPlace's input).
R::Piece PieceOfDrop(const D::Drop& m) {
    R::Piece q;
    q.idx = m.her_idx, q.code = m.code, q.sid = m.sid, q.kase = m.kase, q.vol = m.vol, q.life = m.life;
    std::memcpy(q.pos, m.pos, sizeof(q.pos));
    std::memcpy(q.q, m.q, sizeof(q.q));
    return q;
}
// r16 fixer (review): her DROP whose move waits for his open cargo menu is kept HERE and run again every second until the move
// goes (answered then): her outbox drops a message after 180 s (kOutMaxAgeMs) and his menu may stay open longer, which ended the
// pinned hold with 'shown again' (two pieces). A held piece's hold stays pinned by this re-run, not by her resends.
// r20 review fix: her GONE of a piece held for her waits the same way, and both lists have room for all of her outbox (16 before).
D::MenuWaitList<D::Drop> g_drop_pend;
D::MenuWaitList<D::GoneMsg> g_gone_pend;
unsigned DropPendN() { return g_drop_pend.Count(); }
void DropPendKeep(const D::Drop& m, double now) {
    if (!g_drop_pend.Keep(m, now) && (g_drop_pend.full <= 5 || g_drop_pend.full % 100 == 0))
        DrLog("her DROP #%u: %u are waiting for his cargo menu already: only her own resends keep this one", m.id, g_drop_pend.Count());
}
void DropPendClear(const char* why) {
    const unsigned n = g_drop_pend.Count(), k = g_gone_pend.Count();
    g_drop_pend.Clear(), g_gone_pend.Clear();
    if (n || k) DrLog("%u DROP(s) and %u GONE(s) of hers waiting for his cargo menu forgotten: %s", n, k, why);
}
bool DropPendHisFirst(std::uint16_t her_idx, std::uint32_t code, float at[3], double now) {
    bool any = false;
    for (auto& p : g_drop_pend.e) {
        if (!p.used || p.m.her_idx != her_idx || p.m.code != code) continue;
        const D::Drop m = p.m;
        D::Entry* e = g_ledger.Find(her_idx, code);
        if (D::DropStale(e, m.id, m.seq)) continue;  // she picked it up again since: its next run answers 'already'
        p = {};
        std::memcpy(at, m.pos, sizeof(m.pos));
        ++g_dr_drop_refused;
        DrLog("her DROP #%u of her piece #%u (NameCode 0x%08X) at (%.2f, %.2f, %.2f) waited for his cargo menu: REFUSED: %s", m.id, her_idx, code,
              static_cast<double>(m.pos[0]), static_cast<double>(m.pos[1]), static_cast<double>(m.pos[2]), D::DropWhyText(D::DropWhy::his_has_it));
        DrSendDropped(e, m.id, m.sid, -1, code, D::Dropped::refused, D::DropWhy::his_has_it);
        if (e) e->st = D::St::ended, e->seq = m.seq, e->seq_known = true, e->nonce = m.id & D::kNonceMask, e->t_ms = now;
        any = true;
    }
    return any;
}
// One line per message of hers that starts to wait (its re-runs every second are not logged).
bool HmWaitTold(std::uint32_t id) {
    for (const std::uint32_t t : g_hm_drop_told)
        if (t == id) return true;
    g_hm_drop_told[g_hm_drop_told_next++ % (sizeof(g_hm_drop_told) / sizeof(g_hm_drop_told[0]))] = id;
    return false;
}
// The held piece is not where it lay any more: on his Sam, in a vehicle, in another carrier, or used up by the menu it was held
// under (r22: delivered there, its slot empty). The hold's own step (LostTick) reads that first, then her message is decided
// without it.
bool HeldIsHisNow(const L::Hold* h) {
    if (!g_hm_on || !h) return false;
    const R::Where w = LiveWhereAt(h->host_idx, h->code);
    return w == R::Where::on_sam || w == R::Where::shared_vehicle || w == R::Where::other || L::MenuUsedUp(h->menu_new, h->menu_his, w);
}
void OnDropMsg(const D::Drop& m, double now);
void OnGoneMsg(const D::GoneMsg& m, double now, bool again);
void DropPendTick(double now) {
    if (g_role != 1) return;
    for (auto& p : g_gone_pend.e) {
        if (!p.used || now < p.next_ms) continue;
        const D::GoneMsg m = p.m;
        p = {};
        ++g_gone_pend.ran;
        OnGoneMsg(m, now, true);  // waits again or is decided and answered
    }
    for (auto& p : g_drop_pend.e) {
        if (!p.used || now < p.next_ms) continue;
        if (D::Entry* e0 = g_ledger.ById(p.m.id))
            if (e0->ans_type == D::kTypeDropped && e0->ans_verdict) {  // answered meanwhile (a resend of hers after the release)
                p = {};
                continue;
            }
        const D::Drop m = p.m;
        const double first = p.first_ms;
        p = {};
        ++g_drop_pend.ran;
        OnDropMsg(m, now);  // waits again (kept again below) or runs and answers
        for (auto& q : g_drop_pend.e)
            if (q.used && q.m.id == m.id) q.first_ms = first;
    }
}
// Her DROP (the host).
void OnDropMsg(const D::Drop& m, double now) {
    ++g_dr_rx_drop;
    for (const DropMeta& x : g_give_meta)
        if (x.used && x.id == m.id) {
            ++g_dr_dups;  // being made: answered when it is found
            return;
        }
    if (D::Entry* e0 = g_ledger.ById(m.id)) {
        if (e0->ans_type == D::kTypeDropped && e0->ans_verdict) {
            ++g_dr_dups;
            DrSendDropped(nullptr, m.id, e0->sid, e0->host_idx, m.code, static_cast<D::Dropped>(e0->ans_verdict), static_cast<D::DropWhy>(e0->ans_why));
            return;
        }
    }
    D::Entry* e = g_ledger.Find(m.her_idx, m.code);
    if (D::DropStale(e, m.id, m.seq)) {
        ++g_dr_stale;
        DrLog("her DROP #%u of her piece #%u (NameCode 0x%08X) is older than the newest message for that slot (seq %u < %u): answered 'already'", m.id, m.her_idx, m.code,
              m.seq, e->seq);
        DrSendDropped(nullptr, m.id, m.sid, -1, m.code, D::Dropped::already, D::DropWhy::none);
        return;
    }
    if (!e) e = g_ledger.New(m.her_idx, m.code, now);
    D::DropIn in;
    in.story = cargorules::StoryOf(m.kase, m.contents) != cargorules::Story::none;
    L::Hold* h = HoldOfHer(m.her_idx, m.code, (m.flags & D::kDropBound) ? m.sid : 0);
    in.held = h != nullptr;
    R::Give* g = g_give_on ? g_gives.Find(m.her_idx, m.code) : nullptr;
    in.taken = !h && g && g->st == R::GiveSt::taken;  // r22
    in.lying_for_slot = g && g->st == R::GiveSt::lying && g->host_idx >= 0 && R::LiesThere(LiveWhereAt(g->host_idx, m.code));
    const R::Entry* x = (m.flags & D::kDropBound) ? g_table.Find(m.sid) : nullptr;
    const int xidx = x && x->code == m.code ? x->idx[R::kHostW] : -1;
    in.bound = xidx >= 0 && !GiveSlotTaken(xidx) && !g_holds.BySlot(xidx);
    if (in.bound) in.his = LiveWhereAt(xidx, m.code);
    in.her_order = !(m.flags & D::kDropBound) && cargorules::OrderIdOf(m.order) != 0;
    in.full = e == nullptr;
    in.can_make = g_give_on && mem::Q(B(kMgrGlobal)) != 0;
    // r20 (E): nothing is decided about a piece of his while his cargo menu is up: kept here, run again every second. After it: a
    // held piece he has now (his Sam, a vehicle, another carrier) is LostTick's to end first; the DROP is then decided without it
    {
        const bool give_lying = g && g->st == R::GiveSt::lying;
        const bool menu = D::DropWaitsForMenu(HmHold(), h != nullptr, give_lying, in.bound);
        const bool his_now = !menu && HeldIsHisNow(h);
        if (menu || his_now) {
            if (h) h->menu_wait_ms = menu ? now + 5000 : -1;
            if (in.taken && g->refused_ms >= 0) g->refused_ms = now;  // r22: still known as his when the menu has closed
            if (!HmWaitTold(m.id)) {
                ++g_hm_drop_waits;
                HmLog("her DROP #%u of her piece #%u (NameCode 0x%08X) waits: %s", m.id, m.her_idx, m.code,
                      menu ? "his cargo menu is up" : "his held piece is not where it lay any more (the hold is read first)");
            }
            DropPendKeep(m, now);
            return;
        }
    }
    D::DropWhy why = D::DropWhy::none;
    const D::DropDo d = D::DropDecide(in, &why);
    const double dist = g_have_sam ? R::Dist(m.pos, g_sam) : -1;
    char head[240];
    std::snprintf(head, sizeof(head), "her DROP #%u (%s) of her piece #%u NameCode 0x%08X sid %u at (%.2f, %.2f, %.2f), %.1f m from his Sam", m.id, D::HowText(m.how), m.her_idx,
                  m.code, m.sid, static_cast<double>(m.pos[0]), static_cast<double>(m.pos[1]), static_cast<double>(m.pos[2]), dist);
    R::Piece q = PieceOfDrop(m);
    D::Dropped v = D::Dropped::refused;
    int his_idx = -1;
    // r16 (B2, cargo_menu_ground): his piece sits in his cargo menu's ground carrier (his open menu adopted it): the move waits;
    // her DROP stays unanswered (her outbox sends it again every 2 s) and a held piece's hold stays pinned meanwhile
    {
        const int target = d == D::DropDo::move_held ? h->host_idx : d == D::DropDo::again ? g->host_idx : d == D::DropDo::move_his ? xidx : -1;
        if (target >= 0 && MenuWaitMove(target, m.code, "his piece's move for her DROP", now)) {
            if (h && d == D::DropDo::move_held) h->menu_wait_ms = now + 5000;
            DropPendKeep(m, now);  // r16 fixer: run again here every second (her outbox gives up after 180 s)
            return;
        }
    }
    switch (d) {
        case D::DropDo::move_held: {
            his_idx = h->host_idx;
            const std::uint16_t hsid = h->sid;
            if (LtEnd(*h, L::Step::move, &q, now)) {
                v = D::Dropped::moved, ++g_dr_moved;
                ApplyDropState(his_idx, false, m.life, m.coat, m.amount, "his moved");
            } else {
                why = D::DropWhy::failed, ++g_dr_fail;
            }
            DrLog("%s: his held piece #%d (sid %u) %s", head, his_idx, hsid, v == D::Dropped::moved ? "moved there and shown" : "NOT moved (shown where it lay)");
            break;
        }
        case D::DropDo::again: {
            his_idx = g->host_idx;
            const char* w = "";
            if (FollowPlace(g->host_idx, m.code, q, &w)) {
                std::memcpy(g->at, m.pos, sizeof(g->at));
                ++g_give_again, ++g_dr_again;
                v = g->made ? D::Dropped::made : D::Dropped::moved;
                ApplyDropState(his_idx, g->made, m.life, m.coat, m.amount, g->made ? "his made" : "his moved");
                GiveLog("her piece #%u NameCode 0x%08X moved on: his piece #%d put at its place again (%.2f, %.2f, %.2f) (her DROP)", g->her_idx, g->code, g->host_idx,
                        static_cast<double>(g->at[0]), static_cast<double>(g->at[1]), static_cast<double>(g->at[2]));
            } else {
                why = D::DropWhy::failed, ++g_dr_fail;
                GiveLog("her piece #%u NameCode 0x%08X moved on: his piece #%d NOT put there again: %s (her DROP)", g->her_idx, g->code, g->host_idx, w);
            }
            break;
        }
        case D::DropDo::move_his: {
            R::Give* n = g_gives.New();
            if (!n) {
                why = D::DropWhy::full;
                break;
            }
            const char* w = "";
            *n = R::Give{};
            n->used = true, n->her_idx = m.her_idx, n->code = m.code, n->sid = m.sid, n->made = false, n->host_idx = xidx;
            std::memcpy(n->at, m.pos, sizeof(n->at));
            his_idx = xidx;
            if (FollowPlace(xidx, m.code, q, &w)) {
                n->st = R::GiveSt::lying, ++n->moves, n->seen_ground = true;
                ++g_give_moved, ++g_dr_moved;
                v = D::Dropped::moved;
                GiveLog("her piece #%u NameCode 0x%08X sid %u (%s) put down at (%.2f, %.2f, %.2f), %.1f m from his Sam: HIS piece #%d moved there with the game's baggage setter (the "
                        "same piece, nothing made; her DROP)",
                        m.her_idx, m.code, m.sid, cargorules::OrderIdOf(m.order) ? "his order cargo" : "his piece", static_cast<double>(m.pos[0]), static_cast<double>(m.pos[1]),
                        static_cast<double>(m.pos[2]), dist, xidx);
                ApplyDropState(xidx, false, m.life, m.coat, m.amount, "his moved");
            } else {
                ++n->fails, ++g_give_fail, ++g_dr_fail;
                R::GiveEnd(*n, now);
                why = D::DropWhy::failed;
                GiveLog("her piece #%u NameCode 0x%08X sid %u: his piece #%d NOT moved there: %s (her DROP)", m.her_idx, m.code, m.sid, xidx, w);
            }
            break;
        }
        case D::DropDo::make: {
            R::Give* n = g_gives.New();
            if (!n) {
                why = D::DropWhy::full;
                break;
            }
            const unsigned k = static_cast<unsigned>(n - g_gives.g);
            *n = R::Give{};
            n->used = true, n->her_idx = m.her_idx, n->code = m.code, n->made = true, n->sid = 0;
            std::memcpy(n->at, m.pos, sizeof(n->at));
            BeforeInto(g_give_before[k], &g_give_nbefore[k], m.code);
            WorldTransform t = AtOf(q);
            bool ok = false;
            {
                gate::ScopeMirroring sm;
                ok = CallCreate(m.code, &t);
            }
            if (!ok) {
                ++n->fails, ++g_give_fail, ++g_dr_fail;
                R::GiveEnd(*n, now);
                why = D::DropWhy::failed;
                GiveLog("her piece #%u NameCode 0x%08X: the CreateBaggage call faulted (her DROP)", m.her_idx, m.code);
                break;
            }
            n->st = R::GiveSt::making, n->ask_ms = now;
            DropMeta& mt = g_give_meta[k];
            mt = DropMeta{};
            mt.used = true, mt.id = m.id, mt.her_idx = m.her_idx, mt.sid = m.sid, mt.code = m.code, mt.life = m.life, mt.coat = m.coat, mt.amount = m.amount;
            mt.how = static_cast<std::uint8_t>(m.how);
            GiveLog("her piece #%u NameCode 0x%08X (%s) put down at (%.2f, %.2f, %.2f), %.1f m from his Sam: a real piece of that NameCode asked at its place in his world (the "
                    "game's CreateBaggage; her DROP, %s)",
                    m.her_idx, m.code, m.amount > 0 ? "a material" : "her piece", static_cast<double>(m.pos[0]), static_cast<double>(m.pos[1]), static_cast<double>(m.pos[2]),
                    dist, D::HowText(m.how));
            if (e) {
                e->st = D::St::made, e->seq = m.seq, e->seq_known = true, e->nonce = m.id & D::kNonceMask, e->ans_id = m.id, e->ans_type = D::kTypeDropped,
                e->ans_verdict = 0, e->t_ms = now;
                std::memcpy(e->at, m.pos, sizeof(e->at));
            }
            return;  // answered when the made piece is found (DropMade)
        }
        case D::DropDo::refuse:
            if (in.taken) {  // r22: the TAKE on its way looks for hers where it was: asked again at the place she put it
                std::memcpy(g->at, m.pos, sizeof(g->at));
                g->take_id = R::kHoldTakeId | (++g_lt_take_seq & 0x0FFFFFFFu), g->take_tries = 0, g->refused_ms = -1;
                SendTake(*g, now);
            }
            break;
        case D::DropDo::duplicate: return;
    }
    if (v == D::Dropped::refused) {
        ++g_dr_drop_refused;
        DrLog("%s: REFUSED: %s (her piece stays a prop in his world)", head, D::DropWhyText(why));
    }
    DrSendDropped(e, m.id, (m.flags & D::kDropBound) ? m.sid : 0, his_idx, m.code, v, why);
    if (e) {
        e->seq = m.seq, e->seq_known = true, e->nonce = m.id & D::kNonceMask, e->t_ms = now, e->host_idx = his_idx, e->sid = m.sid;
        std::memcpy(e->at, m.pos, sizeof(e->at));
        if (v == D::Dropped::refused) e->st = (e->st == D::St::made || e->st == D::St::held) ? D::St::ended : D::St::hers;
        else e->st = v == D::Dropped::made ? D::St::made : D::St::h_ground;
    }
}
// r15 review fix: the gives were cleared (his world or hers loaded again) while a DROP's make was in flight: its record goes with
// them (a later give in that slot never takes the old drop's condition / amount) and her DROP is answered refused.
void DropMetaClear(const char* why) {
    for (DropMeta& mt : g_give_meta) {
        if (!mt.used) continue;
        const DropMeta x = mt;
        mt = DropMeta{};
        if (D::Entry* e = g_ledger.ById(x.id)) e->st = D::St::ended;
        DrSendDropped(nullptr, x.id, 0, -1, x.code, D::Dropped::refused, D::DropWhy::failed);
        DrLog("her DROP #%u (her piece #%u NameCode 0x%08X): its make was in flight when %s: answered refused", x.id, x.her_idx, x.code, why);
    }
}
// GiveTick's making pass found the piece made for a DROP (idx >= 0) or gave up (-1): her condition / amount, DROPPED.
void DropMade(unsigned k, int idx, double now) {
    if (k >= R::kGiveMax || !g_give_meta[k].used) return;
    const DropMeta mt = g_give_meta[k];
    g_give_meta[k] = DropMeta{};
    if (mt.unmake) {  // r15 review fix: she picked hers back up while it was being made: never two pieces
        R::Give& g = g_gives.g[k];
        bool gone = idx < 0;
        if (idx >= 0 && g.used && g.host_idx == idx) {
            gone = GiveUnmake(g, " (she picked hers back up before it was found)");
            if (gone) g_given.Drop(g.her_idx, g.code);
            R::GiveEnd(g, now), ++g_give_unmade;
        }
        DrLog("her DROP #%u (her piece #%u NameCode 0x%08X): she picked hers back up before the made piece was found: %s; answered refused", mt.id, mt.her_idx, mt.code,
              idx < 0 ? "the made piece never arrived" : gone ? "the made piece DELETED from his world" : "the made piece could NOT be deleted");
        DrSendDropped(nullptr, mt.id, 0, -1, mt.code, D::Dropped::refused, D::DropWhy::failed);
        return;
    }
    D::Entry* e = g_ledger.ById(mt.id);
    if (idx < 0) {
        ++g_dr_fail;
        DrLog("her DROP #%u (her piece #%u NameCode 0x%08X): the made piece did not arrive: REFUSED (her piece stays a prop)", mt.id, mt.her_idx, mt.code);
        DrSendDropped(e, mt.id, 0, -1, mt.code, D::Dropped::refused, D::DropWhy::failed);
        if (e) e->st = D::St::hers;
        return;
    }
    ++g_dr_made;
    ApplyDropState(idx, true, mt.life, mt.coat, mt.amount, "his made");
    BagInfo b;
    if (ReadBag(idx, b))
        DrLog("her DROP #%u: made piece #%d NameCode 0x%08X flags +0x204 0x%08X +0x208 0x%08X +0x20C 0x%08X (wasted-report bits 0x300 / 0x4000: %s; server origin 0x800000: %s; "
              "the predicate 0x142CCE950 %s)",
              mt.id, idx, b.code, b.f204, b.f208, b.f20c, ((b.f204 & 0x300) || (b.f20c & 0x4000)) ? "SET" : "clear", (b.f204 & kBagOnline) ? "SET" : "clear",
              g_wasted_pred_ok ? "byte-checked" : "does NOT match");
    DrSendDropped(e, mt.id, 0, idx, mt.code, D::Dropped::made, D::DropWhy::none);
    if (e) e->st = D::St::made, e->host_idx = idx, e->t_ms = now;
}
// Her GONE (the host).
void OnGoneMsg(const D::GoneMsg& m, double now, bool again) {
    if (!again) ++g_dr_rx_gone;
    if (g_hm_on && D::GoneStale(g_ledger.Find(m.her_idx, m.code), m.id)) {  // it waited, and she has picked up / put down since
        ++g_dr_stale;
        DrLog("her GONE #%u (her piece #%u NameCode 0x%08X sid %u: %s) is older than the newest message for that slot: only noted, nothing done", m.id, m.her_idx, m.code,
              m.sid, D::GoneText(m.reason));
        g_gone_pend.Forget(m.id);
        DrSendDropped(nullptr, m.id, m.sid, -1, m.code, D::Dropped::gone_noted, D::DropWhy::gone_kept);
        return;
    }
    L::Hold* h = HoldOfHer(m.her_idx, m.code, m.sid);
    BagInfo b;
    const bool rd = h && ReadBag(h->host_idx, b) && b.code == m.code;
    const D::GoneDo d = D::GoneDecide(m.reason, h != nullptr, g_gone_delete, rd && (b.f204 & kBagOnline), g_sandbox_lost, g_lost_job);
    // r20 review fix: as her DROP: nothing is decided about a piece held for her while his cargo menu is up, nor before the hold's
    // step has read a piece he has now. Kept here, run again every second; the hold stays hidden until then
    if (D::GoneWaits(d, HmHold(), HeldIsHisNow(h))) {
        if (!HmWaitTold(m.id)) {
            ++g_hm_gone_waits;
            HmLog("her GONE #%u of her piece #%u (NameCode 0x%08X: %s) waits: %s", m.id, m.her_idx, m.code, D::GoneText(m.reason),
                  HmHold() ? "his cargo menu is up" : "his held piece is not where it lay any more (the hold is read first)");
        }
        if (!g_gone_pend.Keep(m, now) && (g_gone_pend.full <= 5 || g_gone_pend.full % 100 == 0))
            DrLog("her GONE #%u: %u are waiting for his cargo menu already: only her own resends keep this one", m.id, g_gone_pend.Count());
        return;
    }
    g_gone_pend.Forget(m.id);  // decided now: the kept copy never runs beside her resend
    D::DropWhy why = D::DropWhy::gone_kept;
    switch (d) {
        case D::GoneDo::nothing:
            ++g_dr_gone_nothing;
            DrLog("her GONE #%u (her piece #%u NameCode 0x%08X sid %u: %s): %s", m.id, m.her_idx, m.code, m.sid, D::GoneText(m.reason),
                  h ? "his own paths take care of his piece" : "no piece of his is held for it");
            break;
        case D::GoneDo::job: {  // r16 (B3, delivery_lost=3): his game delivers his held piece (delivery.cpp's lost job)
            const char* qwhy = nullptr;
            const int a = delivery::QueueLostJob(m.id, h->sid, h->her_idx, m.code, now, &qwhy);
            if (a == 0) {
                h->job = true, h->missing_ms = -1;  // C4: pinned (hidden, his pick-up refused) until the job ends
                ++g_dr_gone_job;
                DrLog("her GONE #%u (her piece #%u NameCode 0x%08X sid %u: %s): his game delivers his held piece #%d: a lost job queued (his own lost-cargo order, "
                      "the terminal path at its point); the hold stays hidden and pinned until the job ends (delivery_lost=3)", m.id, m.her_idx, m.code, h->sid,
                      D::GoneText(m.reason), h->host_idx);
                break;
            }
            if (a == 1) {
                ++g_dr_gone_job_dup;
                DrLog("her GONE #%u again (her piece #%u NameCode 0x%08X sid %u): its lost job is queued or ran already: only noted (never a second job)", m.id, m.her_idx,
                      m.code, h->sid);
                break;
            }
            ++g_dr_gone_job_no;
            DrLog("her GONE #%u (her piece #%u NameCode 0x%08X sid %u): the lost job was NOT queued (%s): his held piece #%d shown again where it lay (never deleted)", m.id,
                  m.her_idx, m.code, h->sid, qwhy ? qwhy : "?", h->host_idx);
            {
                char guest[64] = "", line[200];
                link::PeerName(guest, sizeof(guest), nullptr, nullptr);
                dlvrules::LostNotCountedLine(guest, line, sizeof(line));
                const nativeui::PostVerdict pv = nativeui::PostFrom("lost-delivery", line);
                DrLog("native line \"%s\" %s", line, pv == nativeui::PostVerdict::queued ? "posted" : "not posted (rate limit)");
            }
            ++g_dr_gone_shown;
            why = D::DropWhy::gone_shown;
            LtEnd(*h, L::Step::show, nullptr, now);
            break;
        }
        case D::GoneDo::remove: {
            const int idx = h->host_idx;
            const std::uint16_t sid = h->sid;
            const char* w = nullptr;
            bool ok = false;
            {
                gate::ScopeMirroring sm;
                ok = cargostrip::ProxyDelete(static_cast<std::uint32_t>(idx), m.code, &w);
            }
            if (ok) {
                ++g_dr_gone_deleted;
                why = D::DropWhy::gone_deleted;
                if (R::Entry* x = g_table.Find(sid))
                    if (x->owner == R::Owner::guest) x->owner = R::Owner::none, x->owner_req = 0;
                LtSend(L::Picked::released, h->her_idx, sid, m.code);
                *h = L::Hold{};
                LtPublish();
                DrLog("her GONE #%u (her piece #%u NameCode 0x%08X: %s): his held piece #%d DELETED from his world (DeleteBaggage; the host pays)%s", m.id, m.her_idx,
                      m.code, D::GoneText(m.reason), idx, cargostrip::DeferredSuffix(w));
                break;
            }
            DrLog("her GONE #%u: his held piece #%d NOT deleted (%s): shown again instead", m.id, idx, w ? w : "?");
            [[fallthrough]];
        }
        case D::GoneDo::show:
            ++g_dr_gone_shown;
            why = D::DropWhy::gone_shown;
            DrLog("her GONE #%u (her piece #%u NameCode 0x%08X: %s): his held piece #%d shown again where it lay%s", m.id, m.her_idx, m.code, D::GoneText(m.reason), h->host_idx,
                  m.reason == D::Gone::unknown ? " (a possible duplicate: the reason is not known)" : "");
            LtEnd(*h, L::Step::show, nullptr, now);
            break;
    }
    if (D::Entry* e = g_ledger.Find(m.her_idx, m.code)) e->st = D::St::ended, e->t_ms = now;
    DrSendDropped(nullptr, m.id, m.sid, -1, m.code, D::Dropped::gone_noted, why);
}

// ---- the guest
std::uint32_t NextOutId() { return R::NextRequestId(g_req_nonce, g_req_count); }
Track* TrackOf(std::uint16_t idx, std::uint32_t code) {
    for (Track& t : g_tracks)
        if (t.used && t.idx == idx && t.code == code) return &t;
    return nullptr;
}
Track* TrackNew(std::uint16_t idx, std::uint32_t code, double now) {
    Track* slot = nullptr;
    for (Track& t : g_tracks)
        if (!t.used) {
            slot = &t;
            break;
        }
    if (!slot)  // the oldest lying one goes
        for (Track& t : g_tracks)
            if (t.st == TkSt::lying && (!slot || t.since < slot->since)) slot = &t;
    if (!slot) return nullptr;
    *slot = Track{};
    slot->used = true, slot->idx = idx, slot->code = code, slot->since = now;
    return slot;
}
// The host's piece her copy at `idx` stands for (her held pick-up, her proxy, her follow copy), 0 none.
std::uint16_t HerSidOf(std::uint16_t idx, std::uint32_t code) {
    for (const LtMine& m : g_lt_mine)
        if (m.idx == static_cast<int>(idx) && m.code == code && m.sid) return m.sid;
    if (g_proxy_sid_fn)
        if (const std::uint16_t s = g_proxy_sid_fn(idx, code)) return s;
    for (const R::Follow& f : g_follows.f)
        if (f.used && f.sid && f.her_idx == static_cast<int>(idx) && f.code == code) return f.sid;
    return 0;
}
void QueueOut(std::uint8_t type, std::uint32_t id, std::uint16_t idx, std::uint32_t code, const std::uint8_t* b, std::size_t n, double now, const char* what) {
    if (!n) {
        DrLog("a %s for her piece #%u (NameCode 0x%08X) did NOT encode", what, idx, code);
        return;
    }
    g_out.Put(type, id, idx, code, b, n, now);
}
void SendPick(Track& t, const float lay[3], double now) {
    BagInfo b;
    ReadBag(t.idx, b);
    D::Pick p;
    p.id = NextOutId(), p.her_idx = t.idx, p.sid = HerSidOf(t.idx, t.code), p.code = t.code, p.kase = b.kase, p.contents = b.contents, p.seq = t.seq = NextOutSeq();
    std::memcpy(p.pos, lay, sizeof(p.pos));
    std::uint8_t buf[D::kPickSize];
    QueueOut(D::kTypePick, p.id, t.idx, t.code, buf, D::EncodePick(p, buf, sizeof(buf)), now, "PICK");
    ++g_dg_pick;
    if (g_dg_lines < 300) {
        ++g_dg_lines;
        DrLog("her pick-up of her piece #%u NameCode 0x%08X (case %u) where it lay (%.2f, %.2f, %.2f): PICK #%u (seq %u, sid %u) to the host", t.idx, t.code, b.kase,
              static_cast<double>(lay[0]), static_cast<double>(lay[1]), static_cast<double>(lay[2]), p.id, p.seq, p.sid);
    }
}
void SendDrop(Track& t, const BagInfo& b, D::How how, double now) {
    D::Drop m;
    m.how = how, m.id = NextOutId(), m.her_idx = t.idx, m.code = t.code, m.seq = t.seq = NextOutSeq();
    m.sid = HerSidOf(t.idx, t.code);
    if (!m.sid) m.sid = t.sid;
    m.flags = m.sid ? D::kDropBound : 0;
    std::memcpy(m.pos, b.pos, sizeof(m.pos));
    std::memcpy(m.q, b.q, sizeof(m.q));
    m.kase = b.kase, m.contents = b.contents, m.vol = b.vol, m.life = b.LifeByte(), m.coat = b.CoatByte(), m.amount = b.material ? b.amount : 0, m.order = b.order;
    m.life_dur = D::Clip16(b.life_dur), m.coat_dur = D::Clip16(b.coat_dur);
    std::uint8_t buf[D::kDropSize];
    QueueOut(D::kTypeDrop, m.id, t.idx, t.code, buf, D::EncodeDrop(m, buf, sizeof(buf)), now, "DROP");
    for (LtMine& x : g_lt_mine)  // r16 (B1, C3): a load before his answer never gives it back to her
        if (x.idx == static_cast<int>(t.idx) && x.code == t.code) x.left = true;
    t.pending = m.id, t.bound = false;
    ++g_dg_drop;
    if (how == D::How::resettled) ++g_dg_resettle;
    if (g_dg_lines < 300) {
        ++g_dg_lines;
        DrLog("her piece #%u NameCode 0x%08X %s at (%.2f, %.2f, %.2f): DROP #%u (seq %u, sid %u, case %u, contents %.1f%%, coating %.1f%%%s, order key 0x%llX) to the host", t.idx,
              t.code, D::HowText(how), static_cast<double>(m.pos[0]), static_cast<double>(m.pos[1]), static_cast<double>(m.pos[2]), m.id, m.seq, m.sid, m.kase,
              cargorules::CondPercent(m.life), cargorules::CondPercent(m.coat), b.material ? ", a material" : "", static_cast<unsigned long long>(m.order));
        if (b.material) DrLog("her piece #%u NameCode 0x%08X: material amount %.1f in her DROP #%u", t.idx, t.code, static_cast<double>(m.amount), m.id);
    }
}
void SendGone(Track& t, D::Gone r, double now) {
    D::GoneMsg m;
    m.reason = r, m.her_idx = t.idx, m.sid = HerSidOf(t.idx, t.code), m.code = t.code, m.id = NextOutId();
    if (!m.sid) m.sid = t.sid;
    std::uint8_t buf[D::kGoneSize];
    QueueOut(D::kTypeGone, m.id, t.idx, t.code, buf, D::EncodeGone(m, buf, sizeof(buf)), now, "GONE");
    for (LtMine& x : g_lt_mine)  // r16 (B1, C3): a load before his answer never gives it back to her (consumed, delivered, stored)
        if (x.idx == static_cast<int>(t.idx) && x.code == t.code) x.left = true;
    ++g_dg_gone;
    if (g_dg_lines < 300) {
        ++g_dg_lines;
        DrLog("her piece #%u NameCode 0x%08X (sid %u) left her holders without a drop: %s: GONE #%u to the host", t.idx, t.code, m.sid, D::GoneText(r), m.id);
    }
}
bool Consumable(std::uint32_t code) {
    for (const auto& x : giverules::kThrowables)
        if (x.code == code) return true;
    for (const auto& x : giverules::kSupplies)
        if (x.code == code) return true;
    for (const auto& x : giverules::kTools)
        if (x.code == code) return true;
    return false;
}
D::Gone GoneNow(const Track& t, const BagInfo& b, bool rd) {
    D::GoneIn in;
    in.pack_window = gstate::PackApplyWindow();
    in.delivered = (rd && b.code == t.code && (b.f204 & kBagDelivered)) || SandboxNoted(t.idx, t.code);  // r15 B3: her terminal took it
    in.last_life = t.life;
    in.slot_gone = !rd || b.code != t.code;
    in.consumable = Consumable(t.code);
    return D::GoneOf(in);
}
// Her world steady: in the world, 4 s after its last change, the order-cargo strip and the kit pass over (their deletions and
// gives are the mod's, never her drops / pick-ups).
bool DropSteady(double now, bool in_world) {
    const std::uint32_t w = coop::LocalWorldSerial();
    if (!in_world || !g_drop_world_known || w != g_drop_world || g_epoch.epoch != g_drop_epoch) {
        if (g_drop_steady) {
            ++g_dg_freezes;
            DrLog("her world changed (world serial %u -> %u, epoch %u -> %u, in the world: %s): her pick-up / drop reads frozen until it is steady again", g_drop_world, w,
                  g_drop_epoch, g_epoch.epoch, in_world ? "yes" : "no");
        }
        g_drop_steady = false, g_drop_world_known = in_world, g_drop_world = w, g_drop_epoch = g_epoch.epoch, g_drop_steady_ms = now + 4000;
        for (Track& t : g_tracks) t = Track{};
        g_gnear_n = 0;
        return false;
    }
    if (g_drop_steady) return true;
    if (now < g_drop_steady_ms || !cargostrip::PassSettled(w) || !guestkit::AfterLoadDone(w) || (g_pack_want && !g_pack_done)) return false;  // the mod's own deletions first
    if (L::KeepHoldsCarry(KeepPendingN(), now, g_keep_since)) return false;  // r16 (B1): the restored pieces are her steady start, never a PICK
    // steady: what her holders carry now is the start (no message for it)
    L::Carry c;
    if (!BuildCarry(c)) return false;
    unsigned n = 0;
    for (unsigned i = 0; i < c.n; ++i)
        if (Track* t = TrackNew(c.it[i].slot, c.it[i].code, now)) {
            t->where = static_cast<L::CarryWhere>(c.it[i].where), t->sid = c.it[i].sid, t->life = c.it[i].life;
            ++n;
        }
    g_drop_steady = true, g_drop_carry_ms = now;
    DrLog("her world is steady (world serial %u, epoch %u): her pick-ups and drops are read from now (%u piece(s) in her holders)", w, g_epoch.epoch, n);
    return true;
}
// The guest's 250 ms pass: the outbox, then her edges.
void DropGuestTick(double now, bool in_world) {
    if (!GuestDropOn()) return;
    if (g_peer)
        for (int k = 0; k < 4; ++k) {
            D::Out* o = g_out.Due(now);
            if (!o) break;
            o->sent_ms = now, ++o->tries;
            if (Send(o->bytes, o->len, o->type == D::kTypePick ? "BAG1 pick" : o->type == D::kTypeDrop ? "BAG1 drop" : "BAG1 gone")) ++g_dg_sent;
            if (o->tries == 2 || o->tries == 10)
                DrLog("%s #%u for her piece #%u (NameCode 0x%08X) is not answered yet: sent again (%u tries)",
                      o->type == D::kTypePick ? "PICK" : o->type == D::kTypeDrop ? "DROP" : "GONE", o->id, o->her_idx, o->code, o->tries);
        }
    if (!DropSteady(now, in_world)) return;
    // her ground pieces near her Sam, first: a piece of the last list found carried is a PICK (before the list is refreshed from
    // the 1 Hz census read, so a census read just after her pick-up never hides it)
    for (unsigned j = 0; j < g_gnear_n;) {
        const GNear gn = g_gnear[j];
        const L::CarryWhere w = HerWhere(gn.idx, gn.code);
        if (w == L::CarryWhere::none) {
            ++j;
            continue;
        }
        g_gnear[j] = g_gnear[--g_gnear_n];
        Track* t = TrackOf(gn.idx, gn.code);
        if (t && t->st != TkSt::lying) continue;  // already carried (the lying pass below says PICK for its own tracks)
        if (!t) t = TrackNew(gn.idx, gn.code, now);
        if (!t) continue;
        t->st = TkSt::carried, t->where = w, t->bound = false, t->pending = 0;
        std::memcpy(t->lay, gn.pos, sizeof(t->lay));
        if (L::KeepNoPick(KeepRestoredAt(gn.idx, gn.code))) continue;  // r16 (B1): the keep took it back after the load: no PICK
        SendPick(*t, gn.pos, now);
    }
    if (g_gnear_reads != g_reads && g_have_sam) {
        g_gnear_reads = g_reads;
        g_gnear_n = 0;
        for (unsigned i = 0; i < g_n_local && g_gnear_n < kGNearMax; ++i) {
            const R::Piece& p = g_local[i];
            if ((p.flags & R::kHeld) || R::Dist(p.pos, g_sam) > kGNearM) continue;
            const Track* t = TrackOf(p.idx, p.code);
            if (t && t->st != TkSt::lying) continue;
            GNear& gn = g_gnear[g_gnear_n++];
            gn.idx = p.idx, gn.code = p.code;
            std::memcpy(gn.pos, p.pos, sizeof(gn.pos));
        }
    }
    // new pieces in her holders (gives, her terminal, the hand-over's proxies): tracked silently; a copy the follow still watches
    // (not yet "hers") is left to the follow, whose release says PICK (DropFollowPick)
    if (now - g_drop_carry_ms >= 1000) {
        g_drop_carry_ms = now;
        L::Carry c;
        if (BuildCarry(c))
            for (unsigned i = 0; i < c.n; ++i) {
                if (TrackOf(c.it[i].slot, c.it[i].code) || DeadNow(c.it[i].slot, c.it[i].code, now)) continue;
                bool followed = false;
                for (const R::Follow& f : g_follows.f)
                    if (f.used && f.st != R::FollowSt::hers && f.her_idx == static_cast<int>(c.it[i].slot) && f.code == c.it[i].code) followed = true;
                if (followed) continue;
                if (Track* t = TrackNew(c.it[i].slot, c.it[i].code, now)) t->where = static_cast<L::CarryWhere>(c.it[i].where), t->sid = c.it[i].sid;
            }
    }
    // her tracked pieces
    float sam[3] = {};
    const bool have_sam = LocalSam(sam);
    for (Track& t : g_tracks) {
        if (!t.used) continue;
        if (DeadNow(t.idx, t.code, now)) {
            t = Track{};
            continue;
        }
        if (t.st == TkSt::carried) {
            const L::CarryWhere w = HerWhere(t.idx, t.code);
            BagInfo b;
            const bool rd = ReadBag(t.idx, b);
            if (w != L::CarryWhere::none) {
                t.where = w;
                if (rd && b.code == t.code) t.life = b.LifeByte();
                if (have_sam) std::memcpy(t.from, sam, sizeof(t.from));
                continue;
            }
            if (rd && b.code == t.code && b.Ground() && !(b.f204 & kBagDelivered)) {
                t.st = TkSt::settling, t.settle = D::Settle{};
                D::SettleStep(t.settle, b.pos, now);
                continue;
            }
            SendGone(t, GoneNow(t, b, rd), now);
            t = Track{};
            continue;
        }
        BagInfo b;
        const bool rd = ReadBag(t.idx, b);
        const L::CarryWhere w = rd && b.code == t.code ? HerWhere(t.idx, t.code) : L::CarryWhere::none;
        if (t.st == TkSt::settling) {
            if (w != L::CarryWhere::none) {  // back in her holders before it settled: nothing happened
                t.st = TkSt::carried, t.where = w;
                continue;
            }
            if (!rd || b.code != t.code || !b.Ground()) {
                SendGone(t, GoneNow(t, b, rd), now);
                t = Track{};
                continue;
            }
            if (!D::SettleStep(t.settle, b.pos, now)) continue;
            D::How how = D::HowOf(t.where, R::Dist(t.from, b.pos));
            if (g_force_throw_code && g_force_throw_code == t.code) {
                how = D::How::thrown;
                DrLog("world cargo 11: her drop of NameCode 0x%08X goes as THROWN (the stand-in for a real throw)", t.code);
                g_force_throw_code = 0;
            }
            SendDrop(t, b, how, now);
            t.st = TkSt::lying;
            std::memcpy(t.lay, b.pos, sizeof(t.lay));
            t.settle = D::Settle{};
            continue;
        }
        // lying: picked up again, gone (his TAKE, her census), or moved on the ground (re-settled)
        if (!rd || b.code != t.code) {
            t = Track{};
            continue;
        }
        if (w != L::CarryWhere::none) {
            t.st = TkSt::carried, t.where = w;
            const float lay[3] = {t.lay[0], t.lay[1], t.lay[2]};
            if (!L::KeepNoPick(KeepRestoredAt(t.idx, t.code))) SendPick(t, lay, now);  // r16 (B1): never for a restored piece
            t.bound = false, t.pending = 0;
            continue;
        }
        if (t.bound && R::Dist(b.pos, t.lay) > D::kResettleM && D::SettleStep(t.settle, b.pos, now)) {
            SendDrop(t, b, D::How::resettled, now);
            std::memcpy(t.lay, b.pos, sizeof(t.lay));
            t.settle = D::Settle{};
        }
    }
}
// The follow saw her pick up her copy of a piece of his (hidden while he carries his: out of her census, so the ground read
// above never lists it): her PICK, unless a track already says carried.
void DropFollowPick(int idx, std::uint32_t code, const float lay[3], double now) {
    if (!GuestDropOn() || !g_drop_steady || idx < 0 || idx > 0xFFFF) return;
    if (L::KeepNoPick(KeepRestoredAt(idx, code))) return;  // r16 (B1): her follow copy re-taken by the keep after a load: no PICK
    if (DeadNow(static_cast<std::uint16_t>(idx), code, now)) return;
    Track* t = TrackOf(static_cast<std::uint16_t>(idx), code);
    if (t && t->st != TkSt::lying) return;
    if (!t) t = TrackNew(static_cast<std::uint16_t>(idx), code, now);
    if (!t) return;
    t->st = TkSt::carried, t->where = HerWhere(static_cast<std::uint16_t>(idx), code), t->bound = false, t->pending = 0;
    std::memcpy(t->lay, lay, sizeof(t->lay));
    SendPick(*t, lay, now);
}
// The host's answer to her PICK (the guest): the outbox; his_first deletes her copy (DeleteBaggage) and posts one line.
void DropOnPicked(const L::PickedMsg& m) {
    if (g_role != 2) return;
    const std::uint32_t id = g_out.AnswerBy(D::kTypePick, m.her_idx, m.code);
    if (id) ++g_dg_answers;
    if (Track* t = TrackOf(m.her_idx, m.code))
        if (m.sid && m.verdict == L::Picked::held) t->sid = m.sid;
    if (m.verdict != L::Picked::his_first) return;
    ++g_dg_first;
    const char* why = nullptr;
    bool ok = false;
    const R::HerView v = HerRead(m.her_idx, m.code);
    if (v.known) {
        gate::ScopeMirroring sm;
        ok = cargostrip::ProxyDelete(m.her_idx, m.code, &why);
    } else {
        why = "her slot is not that piece any more";
    }
    if (ok) ++g_dg_first_deleted, guestkit::GivenAway(m.code);
    if (Track* t = TrackOf(m.her_idx, m.code)) *t = Track{};
    g_dead[g_dead_next++ % 8] = Dead{m.her_idx, m.code, link::NowMsPrecise() + 5000};
    char host[64] = "";
    link::PeerName(host, sizeof(host), nullptr, nullptr);
    char line[160];
    if (m.why == L::kPickedWhyFull) D::LineFull(host, line, sizeof(line));
    else D::LineHisFirst(host, line, sizeof(line));
    const nativeui::PostVerdict pv = nativeui::PostFrom("cargo-drop", line);
    DrLog("the host's answer to her PICK #%u of her piece #%u NameCode 0x%08X: HIS FIRST (%s): her copy %s%s%s; native line \"%s\" %s", id, m.her_idx, m.code,
          m.why == L::kPickedWhyFull ? "his world is tracking too many shared pieces" : "he had it first", ok ? "deleted" : "NOT deleted", why ? ": " : "", why ? why : "",
          line, pv == nativeui::PostVerdict::queued ? "posted" : "not posted (rate limit)");
}
void OnDroppedMsg(const D::DroppedMsg& m) {
    if (g_role != 2) return;
    const bool waiting = g_out.Answer(m.id);
    if (waiting) ++g_dg_answers;
    Track* t = nullptr;
    for (Track& x : g_tracks)
        if (x.used && x.pending == m.id) t = &x;
    if (t) {
        t->pending = 0;
        t->bound = m.verdict == D::Dropped::moved || m.verdict == D::Dropped::made;
        if (m.sid && t->bound) t->sid = m.sid;
    }
    if (g_dg_lines < 300) {
        ++g_dg_lines;
        DrLog("the host's answer to %s #%u (NameCode 0x%08X%s): %s%s%s%s", m.verdict == D::Dropped::gone_noted ? "her GONE" : "her DROP", m.id, m.code,
              t || m.verdict == D::Dropped::gone_noted ? "" : ", no piece of hers waits for it", D::DroppedText(m.verdict), m.why != D::DropWhy::none ? " (" : "",
              m.why != D::DropWhy::none ? D::DropWhyText(m.why) : "", m.why != D::DropWhy::none ? ")" : "");
        if (m.host_idx != 0xFFFF && (m.verdict == D::Dropped::moved || m.verdict == D::Dropped::made))
            DrLog("his piece is his slot #%u: he can pick it up with his game's own pick-up", m.host_idx);
    }
}

// ---- cargo_story_lock (the guest): mule_theft's detour asks this first (the game thread; mem::Rd reads only)
bool StoryPre(void* list, void* dst) noexcept {
    // r16 (B1, cargo_hold_keep): a twin of a held piece her game could not take back after a load (a fresh copy is on her Sam):
    // hidden and never picked up a second time (the game's plain refusal)
    if (g_keep_refuse_n.load(std::memory_order_relaxed)) {
        std::uintptr_t pcs[16];
        unsigned n = 0;
        if (LtReadList(list, pcs, 16, &n))
            for (unsigned i = 0; i < n; ++i)
                for (unsigned r = 0; r < 8; ++r) {
                    if (!pcs[i] || pcs[i] != g_keep_refuse[r].load(std::memory_order_relaxed)) continue;
                    // r16 fixer (review): only while that slot still holds the twin (its cargo id): a reused slot is not refused
                    std::uint64_t cid = 0;
                    if (!mem::Rd(pcs[i] + kCargoId, cid) || cid != g_keep_refuse_cid[r].load(std::memory_order_relaxed)) continue;
                    g_keep_refusals.fetch_add(1, std::memory_order_relaxed);
                    return true;
                }
    }
    // r15 review fix: only in a linked co-op session, never in her own New Game Together opening (story_lock::Refuse's gates):
    // with no host to carry it a refused body bag would soft-lock her
    if (!g_peer || !coop::Active() || ngt::GuestCoStarted()) return false;
    std::uint8_t car = 0;
    if (!mem::Rd(reinterpret_cast<std::uintptr_t>(dst), car) || !D::StoryLockRefuses(car, true)) return false;
    std::uintptr_t pcs[16];
    unsigned n = 0;
    if (!LtReadList(list, pcs, 16, &n)) return false;
    for (unsigned i = 0; i < n; ++i) {
        if (!pcs[i]) continue;
        std::uint64_t holder = 0;
        std::uint8_t held = 0, kc[2] = {};
        std::uintptr_t li = 0;
        if (!mem::Rd(pcs[i] + kHolder, holder) || !mem::Rd(pcs[i] + kHeld, held) || !LyingOf(held, holder)) continue;  // not lying on her ground (r16 B2: or her menu's ground column)
        // a piece lying by her Sam with an entity (a fresh piece the game adds to her Sam has none yet and lies elsewhere: run
        // 20261214-143147 refused a dev give before this check)
        std::int32_t ent = -1;
        double pd[3] = {};
        if (!g_story_sam_ok.load(std::memory_order_relaxed) || !mem::Rd(pcs[i] + kEntity, ent) || ent < 0 || !mem::Read(pcs[i] + kPos, pd, sizeof(pd))) {
            ++g_story_skipped;
            continue;
        }
        const float pf[3] = {static_cast<float>(pd[0]), static_cast<float>(pd[1]), static_cast<float>(pd[2])};
        if (!R::Finite3(pf) || R::Dist(pf, g_story_sam) > 8.0) {
            ++g_story_skipped;
            continue;
        }
        if (!mem::Rd(pcs[i] + kItem, li) || !li || !mem::Read(li + kLiCase, kc, sizeof(kc))) continue;
        if (cargorules::StoryOf(kc[0], kc[1]) == cargorules::Story::none) continue;
        std::uint32_t code = 0;
        mem::Rd(li + kLiCode, code);
        g_story_code.store(code, std::memory_order_relaxed);
        g_story_refusals.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    return false;
}
void StoryTick(double now) {
    if (!g_story_on) return;
    {
        float s[3] = {};
        const bool ok = LocalSam(s);
        if (ok) std::memcpy(g_story_sam, s, sizeof(s));
        g_story_sam_ok.store(ok, std::memory_order_relaxed);
    }
    const unsigned r = g_story_refusals.load(std::memory_order_relaxed);
    // the game asks the can-move check every frame while her pick-up prompt could show (run 20261214-143346: 1448 refusals by
    // one piece): one line per piece, again only after 120 s
    static std::uint32_t last_code = 0;
    const std::uint32_t code = g_story_code.load(std::memory_order_relaxed);
    if (r == g_story_logged || (code == last_code && now < g_story_line_ms)) return;
    last_code = code;
    char host[64] = "";
    link::PeerName(host, sizeof(host), nullptr, nullptr);
    char line[160];
    D::LineStory(host, line, sizeof(line));
    const nativeui::PostVerdict pv = nativeui::PostFrom("cargo-story", line);
    ++g_story_lines;
    Log("[wcargo] guest: story lock: her game's can-move check refused %u pick-up(s) of story cargo (NameCode 0x%08X; %u in all): native line \"%s\" %s",
        r - g_story_logged, g_story_code.load(), r, line, pv == nativeui::PostVerdict::queued ? "posted" : "not posted (rate limit)");
    g_story_logged = r, g_story_line_ms = now + 120000;
}

// ---- guest_pack_clean (the guest): her copy of his pack at her first in-world load (no stored pack)
void PackCleanTick(double now, bool in_world) {
    if (!g_pack_want || g_pack_done || g_role != 2) return;
    if (!in_world || !automation::SavesRedirected()) return;
    const std::uint32_t w = coop::LocalWorldSerial();
    if (!cargostrip::PassSettled(w)) return;
    if (g_pack_wait_ms < 0) g_pack_wait_ms = now;
    const int stored = gstate::StoredPack();
    const bool peer = scene::PeerCaps3(scenerules::kCap3CargoDrop);
    if ((stored < 0 || !peer) && now - g_pack_wait_ms < 20000) return;  // her state's answer / the host's CAPS3: 20 s at most
    const D::PackGate gate = D::PackGateOf(true, true, true, stored == 1, peer, false);
    g_pack_done = true;
    if (gate != D::PackGate::run) {
        g_pack_off_why = gate == D::PackGate::stored_pack ? "not run (her stored pack)" : "not run (no kCap3CargoDrop from the host)";
        Log("[wcargo] guest: pack clean: not run at her first load (%s)",
            gate == D::PackGate::stored_pack ? "her stored pack is put back instead (guest_state)"
                                             : "the host's CAPS3 do not say kCap3CargoDrop (an older host, cargo_drop off there, or a second guest)");
        return;
    }
    static cargostrip::HeldPiece held[160];
    int n = 0, total = 0;
    if (!cargostrip::ReadSamPieces(held, 160, &n, &total)) {
        Log("[wcargo] guest: pack clean: her Sam's pieces could not be read: not run");
        return;
    }
    for (int i = 0; i < n; ++i) {
        const cargostrip::HeldPiece& h = held[i];
        if (!h.item_ok) continue;
        const bool kit = giverules::Find(h.code) != nullptr;
        const bool held_or_proxy = HerSidOf(static_cast<std::uint16_t>(h.idx), h.code) != 0;
        const cargorules::Verdict v = cargorules::Classify(h.attr, h.kase, h.mission, h.contents);
        const bool story = cargorules::StoryOf(h.kase, h.contents) != cargorules::Story::none;
        const D::PackDo d = D::PackChoice(kit, held_or_proxy, v, story);
        if (d != D::PackDo::remove) {
            ++g_pack_kept;
            continue;
        }
        const char* why = nullptr;
        bool ok = false;
        {
            gate::ScopeMirroring sm;
            ok = cargostrip::KitDelete(h.idx, h.code, &why);
        }
        if (ok) ++g_pack_deleted, guestkit::GivenAway(h.code);
        else ++g_pack_failed;
        Log("[wcargo] guest: pack clean: her piece #%u NameCode 0x%08X (%s, case %u%s) %s%s%s", h.idx, h.code, cargorules::VerdictName(v), h.kase,
            h.amount > 0 ? ", a material" : "", ok ? "deleted (her copy of the host's pack: he carries it)" : "NOT deleted", why ? ": " : "", why ? why : "");
    }
    Log("[wcargo] guest: pack clean at her first load (world serial %u, no stored pack): %u piece(s) of his pack deleted from her Sam, %u kept (her kit, her gear, order / "
        "story cargo, held or proxied pieces), %u failed (%d piece(s) on her Sam)",
        w, g_pack_deleted, g_pack_kept, g_pack_failed, total);
}

unsigned TracksUsed() {
    unsigned n = 0;
    for (const Track& t : g_tracks) n += t.used ? 1u : 0u;
    return n;
}
const char* DropStatus(char* out, std::size_t cap) {
    if (g_role == 1)
        Put(out, cap,
            "cargo_drop: %s (her build %s); ledger %u used (%u held, %u hers, %u made, %u on his ground), %u evicted, %u full; PICK rx %u (%u held, %u his first, %u hers, "
            "%u made deleted, %u claims, %u refused); DROP rx %u (%u moved, %u made, %u put again, %u refused); GONE rx %u (%u shown, %u deleted, %u nothing); %u duplicate(s), "
            "%u stale; %u condition(s), %u amount(s) set; %u failed; amount writes %s, coating %s, the wasted-report predicate %s; gone_delete %s; lost jobs (r16 B3, delivery_lost=%d): %u queued, %u GONE(s) again, %u not queued; "
            "%u hold(s) delivered by his game",
            g_drop_on ? "on" : g_drop_off_why, DropPeer() ? "sends PICK / DROP / GONE" : "does not (her census decides, as before)", g_ledger.Used(),
            g_ledger.Count(D::St::held), g_ledger.Count(D::St::hers), g_ledger.Count(D::St::made), g_ledger.Count(D::St::h_ground), g_ledger.evicted, g_ledger.full,
            g_dr_rx_pick, g_dr_held, g_dr_first, g_dr_hers, g_dr_unmade, g_dr_claim, g_dr_pick_refused, g_dr_rx_drop, g_dr_moved, g_dr_made, g_dr_again, g_dr_drop_refused,
            g_dr_rx_gone, g_dr_gone_shown, g_dr_gone_deleted, g_dr_gone_nothing, g_dr_dups, g_dr_stale, g_dr_conds, g_dr_amounts, g_dr_fail,
            g_amount_ok ? "byte-checked" : "OFF", g_coat_ok ? "byte-checked" : "OFF", g_wasted_pred_ok ? "byte-checked" : "does NOT match", g_gone_delete ? "on" : "off", g_dlv_lost,
            g_dr_gone_job, g_dr_gone_job_dup, g_dr_gone_job_no, g_lt_delivered);
    else
        Put(out, cap,
            "cargo_drop: %s (the host %s); %s; %u tracked; PICK %u, DROP %u (%u re-settled), GONE %u; %u sent, %u answered, %u waiting, %u dropped (too old), %u overflow; "
            "%u his first (%u deleted); %u freeze(s); story lock %s (%u refusal(s), %u line(s)); pack clean %s (%u deleted, %u kept, %u failed); "
            "lost-cargo orders made after a keep (r16 B3): %u",
            g_drop_on ? "on" : g_drop_off_why, scene::PeerCaps3(scenerules::kCap3CargoDrop) ? "takes it" : "does not take it",
            g_drop_steady ? "her world steady" : "frozen (her world not steady)", TracksUsed(), g_dg_pick, g_dg_drop, g_dg_resettle, g_dg_gone, g_dg_sent, g_dg_answers,
            g_out.Count(), g_out.dropped, g_out.overflow, g_dg_first, g_dg_first_deleted, g_dg_freezes, g_story_on ? "on" : g_story_off_why, g_story_refusals.load(),
            g_story_lines, !g_pack_want ? g_pack_off_why : g_pack_done ? (g_pack_deleted || g_pack_kept ? "done" : g_pack_off_why) : "waiting", g_pack_deleted, g_pack_kept,
            g_pack_failed, g_keep_orders);
    return out;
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
                    if (g_give_her_world_known && c.world != g_give_her_world) {
                        // r15 (B1): with her CARRY the holds are re-checked (her first CARRY with that serial), never released by
                        // the serial alone; an older guest: released as before
                        if (!CarryPeer()) LostReleaseAll("her world was loaded again");
                        else if (!(g_her_watch.known && g_her_watch.serial == c.world)) {
                            g_recheck_serial_set = true, g_recheck_serial = c.world;
                            LostMarkRecheck("her world was loaded again (her census' world serial)");
                        }
                        GiveHerWorld("her world was loaded again");
                    }
                    g_give_her_world = c.world, g_give_her_world_known = true;
                }
                const bool first = !g_have_rx || world_changed;
                if (first && g_role == 1) g_held_order.Retell();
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
            case L::kTypeCarry: {  // r15 (B1): her CARRY (every piece in her holders)
                L::Carry c;
                if (g_role != 1 || !g_lt_on || !L::DecodeCarry(b, n, c)) {
                    ++g_rx_bad;
                    break;
                }
                OnCarry(c, now);
                break;
            }
            case D::kTypePick: {  // r15 (B2, cargo_drop): her pick-up of a piece lying in her world
                D::Pick p;
                if (!DropPeer() || !D::DecodePick(b, n, p)) {
                    ++g_rx_bad;
                    break;
                }
                OnPickMsg(p, now);
                break;
            }
            case D::kTypeDrop: {  // r15 (B2): her piece put down / thrown / unloaded / re-settled
                D::Drop m;
                if (!DropPeer() || !D::DecodeDrop(b, n, m)) {
                    ++g_rx_bad;
                    break;
                }
                OnDropMsg(m, now);
                break;
            }
            case D::kTypeDropped: {  // r15 (B2): the host's answer to her DROP / GONE
                D::DroppedMsg m;
                if (g_role != 2 || !D::DecodeDropped(b, n, m)) {
                    ++g_rx_bad;
                    break;
                }
                OnDroppedMsg(m);
                break;
            }
            case D::kTypeGone: {  // r15 (B2): her piece left her holders without a drop
                D::GoneMsg m;
                if (!DropPeer() || !D::DecodeGone(b, n, m)) {
                    ++g_rx_bad;
                    break;
                }
                OnGoneMsg(m, now, false);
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

// ---------------------------------------------------------------- r16 (B1): cargo_hold_keep (the guest; lost_take_rules.hpp)
// The Discord report "Fragile's screen sometimes goes black, she gets teleported back behind Sam ... the lost cargo on her back
// disappears": a load of the host's save (her story follow, his reload or Retry, her Retry, a Game Over, a rejoin) replaced her
// world, and her held copy (left out of her pack on purpose) was gone. Now every remembered held pick-up is taken back: her new
// world's twin of the same piece (his save has it lying where she picked hers up) re-taken onto her Sam with the game's own
// AddBaggageToPlayerByGameActorId, else a fresh copy given; its condition written back; her CARRY waits for it, so the host's
// hold follows the new slot (RecheckMatch). Game thread; mem::Rd / mem::Read only.
struct KeepHide {
    bool used = false;
    int idx = -1;
    std::uint32_t code = 0;
    std::uintptr_t addr = 0;  // r16 fixer: its refused address (dropped when the slot no longer holds that piece)
};
KeepHide g_keep_hide[8];
double g_keep_hide_ms = 0;
// The memo, at 1 Hz: each remembered held pick-up whose slot still holds it taken (never across a change of her world: the tick
// that sees the new serial runs LostHerWorld first, and a slot that no longer holds it taken is left as it was).
void KeepMemoTick() {
    if (g_role != 2 || !g_lt_on) return;
    for (LtMine& m : g_lt_mine) {
        if (m.idx < 0) continue;
        BagInfo b;
        if (!ReadBag(m.idx, b) || b.code != m.code || b.Ground()) continue;  // r16 (B2): her menu put-down is not taken
        std::uint64_t cid = 0;
        if (mem::Rd(b.bag + kCargoId, cid)) m.cid = cid;
        m.life = b.life, m.coat = b.coat, m.amount = b.amount, m.material = b.material, m.cond_known = true;
        if (!m.pick_known)
            for (const Track& t : g_tracks)
                if (t.used && t.idx == static_cast<std::uint16_t>(m.idx) && t.code == m.code && (t.lay[0] != 0 || t.lay[1] != 0 || t.lay[2] != 0) && R::Finite3(t.lay))
                    std::memcpy(m.pick, t.lay, sizeof(m.pick)), m.pick_known = true;
    }
}
// LostHerWorld on a change of her world serial (cargo_hold_keep=1): the keep list. Entries of an earlier keep not restored yet
// (a second load within 45 s) are carried over; every memo entry is planned (KeepPlan: the old slot is never trusted, C2).
void KeepBegin(const char* why, double now) {
    LtMine carry[L::kHoldMax];
    unsigned nc = 0;
    for (const KeepEntry& k : g_keep)
        if (k.used && !L::KeepDone(k.st) && !k.released && nc < L::kHoldMax) carry[nc++] = k.m;
    for (KeepEntry& k : g_keep) k = KeepEntry{};
    for (KeepRestored& r : g_keep_done) r = KeepRestored{};
    for (auto& r : g_keep_refuse) r.store(0, std::memory_order_relaxed);
    for (auto& r : g_keep_refuse_cid) r.store(0, std::memory_order_relaxed);
    g_keep_refuse_n.store(0, std::memory_order_relaxed);
    for (KeepHide& h : g_keep_hide) h = KeepHide{};
    g_keep_cut_shift = 0;
    unsigned kept = 0, n_left = 0, n_full = 0;
    char list[400] = {};
    std::size_t at = 0;
    auto add = [&](const LtMine& m) {
        KeepEntry& k = g_keep[kept++];
        k.used = true, k.m = m, k.st = L::KeepSt::waiting, k.st_ms = now;
        if (at + 90 < sizeof(list)) {
            const int w = std::snprintf(list + at, sizeof(list) - at, "%sNameCode 0x%08X sid %u (was her slot #%d, cargo id 0x%llX%s)", at ? "; " : "", m.code, m.sid, m.idx,
                                        static_cast<unsigned long long>(m.cid), m.pick_known ? "" : ", no pick-up place");
            if (w > 0) at += static_cast<std::size_t>(w);
            if (at >= sizeof(list)) at = sizeof(list) - 1;
        }
    };
    for (unsigned i = 0; i < nc && kept < L::kHoldMax; ++i) add(carry[i]);
    for (LtMine& m : g_lt_mine) {
        L::KeepIn in;
        in.on = true, in.serial_changed = true, in.used = m.idx >= 0, in.left = m.left, in.kept = kept;
        const L::KeepWhy w = L::KeepPlan(in);
        if (w == L::KeepWhy::keep) add(m);
        else if (w == L::KeepWhy::left) ++n_left;
        else if (w == L::KeepWhy::full) ++n_full;
        m = LtMine{};  // her slots start over after a load of his save
    }
    g_keep_serial = coop::LocalWorldSerial(), g_keep_since = now, g_keep_open = kept > 0, g_keep_carry_waits = 0;
    if (kept) ++g_keep_loads;
    g_keep_skipped += n_left + n_full;
    if (kept || n_left || n_full)
        KeepLog("%s (world serial %u, epoch %u): %u held piece(s) to take back (%s), %u skipped (%u dropped / gone before the load, %u over the cap)", why, g_keep_serial,
                g_epoch.epoch, kept, at ? list : "-", n_left + n_full, n_left, n_full);
}
// The host's 'released' (the guest): a keep entry not restored yet is skipped (the host shows his piece where it lay); a restored
// copy is deleted only while that slot still holds it, undelivered, on her Sam (C11), so there are never two.
void KeepReleased(const L::PickedMsg& m, double now) {
    (void)now;
    if (g_role != 2) return;
    const bool his_gone = m.why == L::kPickedWhyGone;  // r22: his piece is gone: hers is the only one, never deleted, still taken back
    for (KeepEntry& k : g_keep) {
        if (his_gone || !k.used || k.m.sid != m.sid || k.m.code != m.code) continue;
        k.released = true;  // r16 fixer: a take / give still watched (KeepLateTick) is deleted if it lands later
        if (!L::KeepDone(k.st)) {
            k.st = L::KeepSt::failed, k.why = "the host ended the hold meanwhile";
            KeepLog("NameCode 0x%08X sid %u: the host ended the hold before it was back on her Sam: not taken back (his piece is shown where it lay)%s", k.m.code, k.m.sid,
                    k.watch_twin || k.watch_give ? "; a take / give the game still runs is deleted if it lands" : "");
        }
    }
    for (KeepRestored& r : g_keep_done) {
        // r16 fixer (review): by the host's sid as well as her slot (his 'released' after his reload carries her slot before her load)
        if (!r.used || !L::ReleasedNames(r.idx, r.sid, r.code, m.her_idx, m.sid, m.code)) continue;
        BagInfo b;
        const bool rd = ReadBag(r.idx, b);
        std::uint64_t cid = 0;
        if (rd) mem::Rd(b.bag + kCargoId, cid);
        L::KeepRelIn in;
        in.restored = true, in.same_code = rd && b.code == r.code, in.same_id = rd && cid == r.cid, in.on_sam = rd && b.held == 1,
        in.delivered = rd && (b.f204 & kBagDelivered) != 0, in.his_gone = his_gone;
        const char* why = nullptr;
        bool del = false;
        const bool want = L::KeepReleasedDeletes(in);
        if (want) {
            gate::ScopeMirroring sm;
            del = cargostrip::KitDelete(static_cast<std::uint32_t>(r.idx), r.code, &why);
            if (del) ++g_keep_rel_deleted, guestkit::GivenAway(r.code);
        }
        KeepLog("the host ended the hold of piece sid %u: her restored copy (slot #%d, NameCode 0x%08X) %s%s%s", m.sid, r.idx, r.code,
                his_gone ? "stays hers: his piece is not in his world any more"
                : !want ? "is not on her Sam any more (she put it down or delivered it): nothing deleted"
                : del ? "deleted from her sandbox (his piece is shown in his world: never two)" : "could NOT be deleted",
                why ? ": " : "", why ? why : "");
        r = KeepRestored{};
    }
}
// Her new world's twin candidates: in use with a waiting entry's NameCode, lying (no holder, not held, not delivered) or in the
// cargo menu's ground carrier (+0x80 0xC, its holder slot's +0 0xC: r16 B2); never a restored slot.
unsigned KeepScan(L::TwinCand* out, unsigned cap) {
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    if (!mgr) return 0;
    std::uint32_t codes[L::kHoldMax];
    L::KeepWant wants[L::kHoldMax];
    unsigned ncodes = 0;
    for (const KeepEntry& k : g_keep)
        if (k.used && k.st == L::KeepSt::waiting && ncodes < L::kHoldMax) {
            L::KeepWant& w = wants[ncodes];
            w = L::KeepWant{};
            w.code = k.m.code, w.cid = k.m.cid, w.pick_known = k.m.pick_known;
            std::memcpy(w.pick, k.m.pick, sizeof(w.pick));
            codes[ncodes++] = k.m.code;
        }
    if (!ncodes) return 0;
    constexpr unsigned kChunk = 256;
    static std::uint8_t buf[kChunk * kStride];
    unsigned n = 0;
    for (unsigned base = 0; base < kBagMax && n < cap; base += kChunk) {
        const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
        if (!mem::Read(mgr + kArray + kStride * base, buf, kStride * cnt)) continue;
        for (unsigned j = 0; j < cnt && n < cap; ++j) {
            const std::uint8_t* b = buf + kStride * j;
            const std::uint8_t t = b[kUse];
            if (!t || !(static_cast<std::uint8_t>(t - 1) < 8 || t > 10)) continue;
            std::uint64_t holder = 0;
            std::uint32_t bflags = 0;
            std::memcpy(&holder, b + kHolder, 8);
            std::memcpy(&bflags, b + kBagFlags, 4);
            if (bflags & kBagDelivered) continue;
            bool menu = false;
            if (holder || b[kHeld] == 1) {
                if (!MenuGroundOf(b[kHeld], holder)) continue;
                menu = true;
            }
            std::uintptr_t li = 0;
            std::memcpy(&li, b + kItem, 8);
            std::uint32_t k = 0;
            if (!ListItemOk(li) || !mem::Rd(li + kLiCode, k)) continue;
            bool want = false;
            for (unsigned c = 0; c < ncodes && !want; ++c) want = codes[c] == k;
            if (!want || KeepRestoredAt(static_cast<int>(base + j), k)) continue;
            double p[3];
            std::memcpy(p, b + kPos, sizeof(p));
            std::uint64_t cid = 0;
            std::memcpy(&cid, b + kCargoId, 8);
            float pf[3];
            for (int a = 0; a < 3; ++a) pf[a] = static_cast<float>(p[a]);
            if (!L::KeepCandWanted(k, cid, pf, wants, ncodes)) continue;  // r16 fixer: the cap is never spent on far pieces of a common NameCode
            L::TwinCand& x = out[n++];
            x = L::TwinCand{};
            x.idx = static_cast<int>(base + j), x.code = k, x.menu_ground = menu, x.cargo_id = cid;
            for (int a = 0; a < 3; ++a) x.pos[a] = pf[a];
        }
    }
    return n;
}
bool KeepOnSam(int idx, std::uint32_t code) {
    BagInfo b;
    return idx >= 0 && ReadBag(idx, b) && b.code == code && b.held == 1;
}
// A given copy: the highest slot of that NameCode on her Sam that was not there before the give and is nobody else's.
int KeepFindGiven(const KeepEntry& k) {
    static cargostrip::HeldPiece pcs[128];
    int n = 0, total = 0;
    if (!cargostrip::ReadSamPieces(pcs, 128, &n, &total)) return -1;
    int best = -1;
    for (int i = 0; i < n; ++i) {
        if (pcs[i].code != k.m.code) continue;
        const int idx = static_cast<int>(pcs[i].idx);
        bool old = false;
        for (unsigned j = 0; j < k.nbefore && !old; ++j) old = k.before[j] == pcs[i].idx;
        old = old || idx == k.twin;  // r16 fixer (review): its own twin landing late is never taken for the given copy
        for (const LtMine& x : g_lt_mine) old = old || (x.idx == idx && x.code == k.m.code);
        for (const KeepEntry& o : g_keep) old = old || (o.used && &o != &k && (o.new_idx == idx || (o.st == L::KeepSt::taking && o.twin == idx)));
        if (!old && idx > best) best = idx;
    }
    return best;
}
void KeepHideTwin(KeepEntry& k) {
    if (k.twin < 0) return;
    if (g_keep_vis_ok) LtVisible(k.twin, false);
    bool listed = false;
    const std::uintptr_t a = BagAt(k.twin);
    for (KeepHide& h : g_keep_hide)
        if (!listed && !h.used) h.used = true, h.idx = k.twin, h.code = k.m.code, h.addr = a, listed = true;
    std::uint64_t cid = 0;
    if (a) mem::Rd(a + kCargoId, cid);
    unsigned n = 0;
    for (unsigned i = 0; i < 8; ++i)
        if (a && !g_keep_refuse[i].load(std::memory_order_relaxed) && !n)
            g_keep_refuse_cid[i].store(cid, std::memory_order_relaxed), g_keep_refuse[i].store(a, std::memory_order_relaxed), n = 1;
    unsigned live = 0;
    for (auto& r : g_keep_refuse) live += r.load(std::memory_order_relaxed) ? 1u : 0u;
    g_keep_refuse_n.store(live, std::memory_order_relaxed);
    KeepLog("NameCode 0x%08X sid %u: her twin (slot #%d) could not be taken back: hidden%s and %s (she cannot hold two)", k.m.code, k.m.sid, k.twin,
            g_keep_vis_ok ? "" : " NOT (no entity byte checks)", g_story_on ? "its pick-up refused by her game's can-move check" : "NOT refused (cargo_story_lock's detour is off)");
}
unsigned SlotsOfCode(std::uint32_t code, std::uint32_t* out, unsigned cap);
void KeepGive(KeepEntry& k, double now) {
    // r16 fixer: every slot of that NameCode in use now (her Sam's and any lying one), so a late give is never confused with a
    // piece she picks up meanwhile (KeepLateTick)
    k.nbefore = SlotsOfCode(k.m.code, k.before, 256);
    const char* why = nullptr;
    bool ok = false;
    {
        gate::ScopeMirroring sm;
        ok = guestkit::GiveToSam(k.m.code, &why);
    }
    if (ok) {
        k.st = L::KeepSt::giving, k.st_ms = now, k.watch_give = true;
        KeepLog("NameCode 0x%08X sid %u: %s: a fresh copy asked onto her Sam (CreateAndAddBaggageToPlayer)", k.m.code, k.m.sid,
                k.twin >= 0 ? "her twin was not taken back" : "no twin of it in her new world");
    } else {
        k.st = L::KeepSt::failed, k.why = why ? why : "the give was refused";
        ++g_keep_failed;
        KeepLog("NameCode 0x%08X sid %u: NOT given back: %s (the host shows his piece where it lay)", k.m.code, k.m.sid, k.why);
    }
    if (k.twin >= 0) KeepHideTwin(k);
}
void KeepFinish(KeepEntry& k, int idx, bool given) {
    k.st = given ? L::KeepSt::given : L::KeepSt::taken, k.new_idx = idx;
    if (given) k.watch_give = false;
    else if (idx == k.twin) k.watch_twin = false;
    BagInfo b;
    const bool rd = ReadBag(idx, b);
    unsigned set = 0;
    if (rd && k.m.cond_known) {
        if (g_life_ok && std::fabs(b.life - k.m.life) > 1e-4f && WriteF32(b.bag + kLife, k.m.life)) ++set;
        if (g_coat_ok && std::fabs(b.coat - k.m.coat) > 1e-4f && WriteF32(b.bag + kCoat, k.m.coat)) ++set;
        if (k.m.material && b.material && g_amount_ok && std::fabs(b.amount - k.m.amount) > 1e-3f && WriteF32(b.bag + kAmount, k.m.amount)) ++set;
    }
    // C8: a twin his save had hidden (his held piece's SetVisible(false), if the game saved it) is shown on her back; harmless
    // when it is already shown (her sandbox only). The entity's visibility has no checked getter: not read.
    if (g_keep_vis_ok) LtVisible(idx, true);
    std::uint64_t ord = 0, cid = 0;
    if (rd) mem::Rd(b.bag + kMission, ord), mem::Rd(b.bag + kCargoId, cid);
    // r16 (B3, delivery_lost=3): a re-taken lost twin without her lost-cargo order would not be listed by her terminal (its
    // builder lists running lost orders only): made in her sandbox by the game's own handler (her world). A fresh copy has no
    // lost-cargo id: she puts it down for the host to deliver (one native line).
    if (!given && g_dlv_lost == 3 && !ord && L::LostId(cid)) {
        std::uint64_t key = 0;
        const char* why = nullptr;
        const bool ok = delivery::LostOrderMake(idx, &key, &why);
        if (ok) ++g_keep_orders, ord = key;
        KeepLog("NameCode 0x%08X sid %u: her re-taken twin #%d had no lost-cargo order: %s0x%llX%s%s", k.m.code, k.m.sid, idx,
                ok ? "made in her sandbox by the game's own handler (0x1433AF510): order key " : "NOT made (", static_cast<unsigned long long>(key),
                ok ? "" : "): ", ok ? "" : (why ? why : "?"));
    }
    if (given && g_dlv_lost == 3 && L::LostId(k.m.cid)) {
        char host[64] = "", line[160];
        link::PeerName(host, sizeof(host), nullptr, nullptr);
        dlvrules::LostGivenLine(host, line, sizeof(line));
        const nativeui::PostVerdict pv = nativeui::PostFrom("cargo-keep", line);
        KeepLog("NameCode 0x%08X sid %u: her fresh copy has no lost-cargo id: native line \"%s\" %s", k.m.code, k.m.sid, line,
                pv == nativeui::PostVerdict::queued ? "posted" : "not posted (rate limit)");
    }
    LtMine nm = k.m;
    nm.idx = idx, nm.left = false;
    if (cid) nm.cid = cid;
    LtMine* slot = nullptr;
    for (LtMine& x : g_lt_mine)
        if (!slot && x.idx < 0) slot = &x;
    if (!slot) slot = &g_lt_mine[g_lt_mine_next++ % L::kHoldMax];
    *slot = nm;
    for (KeepRestored& r : g_keep_done)
        if (!r.used) {
            r.used = true, r.given = given, r.idx = idx, r.code = k.m.code, r.sid = k.m.sid, r.cid = cid;
            break;
        }
    if (given) {
        ++g_keep_given;
        KeepLog("NameCode 0x%08X sid %u: given back: a fresh copy on her Sam, her slot #%d (was #%d); condition %u value(s) set; order key +0xB0 0x%llX, cargo id 0x%llX "
                "(a fresh copy has no lost-cargo id: put it down for the host to deliver)",
                k.m.code, k.m.sid, idx, k.m.idx, set, static_cast<unsigned long long>(ord), static_cast<unsigned long long>(cid));
    } else {
        ++g_keep_taken;
        KeepLog("NameCode 0x%08X sid %u: re-taken (her twin slot #%d, cargo id 0x%llX%s, %.1f m from her PICK place, at %.0f m) onto her Sam: her slot #%d (was #%d); condition "
                "%u value(s) set; order key +0xB0 0x%llX; shown on her Sam",
                k.m.code, k.m.sid, idx, static_cast<unsigned long long>(cid), k.by_id ? ", the same lost-cargo id" : "", static_cast<double>(k.twin_dist), k.at_m, idx,
                k.m.idx, set, static_cast<unsigned long long>(ord));
    }
}
// r16 fixer (review): every slot in use with NameCode `code` (on her Sam, lying, anywhere): mem::Read chunks only.
unsigned SlotsOfCode(std::uint32_t code, std::uint32_t* out, unsigned cap) {
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    if (!mgr || !out) return 0;
    constexpr unsigned kChunk = 256;
    static std::uint8_t buf[kChunk * kStride];
    unsigned n = 0;
    for (unsigned base = 0; base < kBagMax && n < cap; base += kChunk) {
        const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
        if (!mem::Read(mgr + kArray + kStride * base, buf, kStride * cnt)) continue;
        for (unsigned j = 0; j < cnt && n < cap; ++j) {
            const std::uint8_t* b = buf + kStride * j;
            if (!b[kUse]) continue;
            std::uintptr_t li = 0;
            std::memcpy(&li, b + kItem, 8);
            std::uint32_t k = 0;
            if (ListItemOk(li) && mem::Rd(li + kLiCode, k) && k == code) out[n++] = base + j;
        }
    }
    return n;
}
// A cutscene plays in her game (the game's stop gates; false when not readable).
bool KeepCutNow() {
    std::uint64_t flags = 0;
    std::uint32_t mask = 0;
    return game::ReadStopGates(&flags, &mask) && (flags & game::kGameStateCutscene) != 0;
}
bool KeepMineAt(int idx, std::uint32_t code) {
    for (const LtMine& x : g_lt_mine)
        if (x.idx == idx && x.code == code) return true;
    return false;
}
// r16 fixer (review): a take / give the game ran after the keep stopped waiting for it (lost_take_rules KeepLateNext).
void KeepLateAct(KeepEntry& k, L::KeepLateDo d, int idx, bool give, double now) {
    const char* what = give ? "fresh copy" : "twin";
    if (d == L::KeepLateDo::none) return;
    (give ? k.watch_give : k.watch_twin) = false;
    if (d == L::KeepLateDo::stop) {
        KeepLog("NameCode 0x%08X sid %u: its %s did not land on her Sam within %.0f s after the keep: no longer watched", k.m.code, k.m.sid, what,
                (L::kKeepMaxMs + L::kKeepLateMs) / 1000.0);
        return;
    }
    if (d == L::KeepLateDo::adopt) {
        ++g_keep_late_adopted;
        KeepFinish(k, idx, give);
        KeepLog("NameCode 0x%08X sid %u: its %s landed on her Sam late (slot #%d): adopted as the restored piece (her CARRY lists it)", k.m.code, k.m.sid, what, idx);
        if (!g_keep_open) SendCarryNow(now, "a held piece landed back late");
        return;
    }
    const char* why = nullptr;
    bool del = false;
    {
        gate::ScopeMirroring sm;
        del = cargostrip::KitDelete(static_cast<std::uint32_t>(idx), k.m.code, &why);
    }
    if (del) ++g_keep_late_deleted, guestkit::GivenAway(k.m.code);
    KeepLog("NameCode 0x%08X sid %u: its %s landed on her Sam late (slot #%d) %s: %s%s%s", k.m.code, k.m.sid, what, idx,
            k.released ? "after the host ended the hold" : "with its copy already on her Sam", del ? "deleted from her sandbox (never two)" : "could NOT be deleted",
            why ? ": " : "", why ? why : "");
}
void KeepLateTick(double now) {
    if (g_role != 2) return;
    const bool expired = now - g_keep_since >= L::kKeepMaxMs + L::kKeepLateMs;
    for (KeepEntry& k : g_keep) {
        if (!k.used || (!k.watch_twin && !k.watch_give)) continue;
        if (k.watch_twin && k.st != L::KeepSt::taking) {  // taking: the main loop's own confirm
            const bool landed = k.twin >= 0 && KeepOnSam(k.twin, k.m.code) && !KeepMineAt(k.twin, k.m.code);
            const bool copy = k.st == L::KeepSt::taken || k.st == L::KeepSt::given;
            KeepLateAct(k, L::KeepLateNext(landed, k.released, copy, expired), k.twin, false, now);
        }
        if (k.watch_give && k.st != L::KeepSt::giving) {  // giving: the main loop's own confirm
            const int g = KeepFindGiven(k);
            const bool copy = k.st == L::KeepSt::taken || k.st == L::KeepSt::given;
            KeepLateAct(k, L::KeepLateNext(g >= 0, k.released, copy, expired), g, true, now);
        }
    }
}
// The restore, every 250 ms tick while a keep list is open (the game thread).
void KeepRestoreTick(double now, bool in_world) {
    if (g_role != 2) return;
    if (in_world && now >= g_keep_hide_ms) {  // a refused twin's entity hidden again (the game may stream a new one in)
        g_keep_hide_ms = now + 2000;
        for (KeepHide& h : g_keep_hide) {
            if (!h.used) continue;
            if (HerRead(h.idx, h.code).known) {
                if (g_keep_vis_ok) LtVisible(h.idx, false);
                continue;
            }
            // r16 fixer (review): the twin left that slot (deleted, taken by the host's TAKE): its refusal goes, the slot may be reused
            unsigned live = 0;
            for (unsigned r = 0; r < 8; ++r) {
                if (h.addr && g_keep_refuse[r].load(std::memory_order_relaxed) == h.addr)
                    g_keep_refuse[r].store(0, std::memory_order_relaxed), g_keep_refuse_cid[r].store(0, std::memory_order_relaxed);
                live += g_keep_refuse[r].load(std::memory_order_relaxed) ? 1u : 0u;
            }
            g_keep_refuse_n.store(live, std::memory_order_relaxed);
            KeepLog("her refused twin (slot #%d, NameCode 0x%08X) is gone from that slot: its pick-up refusal ends", h.idx, h.code);
            h = KeepHide{};
        }
    }
    if (in_world && coop::LocalWorldSerial() == g_keep_serial) KeepLateTick(now);  // r16 fixer: takes / gives landing late
    if (!g_keep_open || !in_world || coop::LocalWorldSerial() != g_keep_serial) return;
    const std::uint32_t serial = g_keep_serial;
    // r16 fixer (review): no baggage call during a cutscene in her game; the 45 s cap (and her CARRY's wait) move on meanwhile
    const bool cut = KeepCutNow();
    {
        const double dt = g_keep_cut_last >= 0 ? now - g_keep_cut_last : 0;
        if (cut) {
            const double s = L::KeepCutShift(dt, g_keep_cut_shift);
            if (s > 0) {
                if (g_keep_cut_shift <= 0) ++g_keep_cut_waits, KeepLog("her world serial %u: a cutscene plays in her game: the keep waits (its cap moves on, at most %.0f s)", serial, L::kKeepCutMaxMs / 1000.0);
                g_keep_since += s, g_keep_cut_shift += s;
            }
        }
        g_keep_cut_last = now;
    }
    const bool ready = !cut && cargostrip::PassSettled(serial) && (guestkit::Enabled() ? guestkit::AfterLoadDone(serial) : now - g_keep_since >= 8000) &&
                       (!g_pack_want || g_pack_done);
    static L::TwinCand cand[128];
    unsigned nc = 0;
    bool any_wait = false;
    for (const KeepEntry& k : g_keep) any_wait = any_wait || (k.used && k.st == L::KeepSt::waiting);
    if (ready && any_wait) nc = KeepScan(cand, 128);
    bool used[128] = {};
    for (const KeepEntry& k : g_keep)
        if (k.used && k.twin >= 0 && k.st != L::KeepSt::waiting)
            for (unsigned i = 0; i < nc; ++i)
                if (cand[i].idx == k.twin) used[i] = true;
    float sam[3] = {};
    const bool have_sam = LocalSam(sam);
    unsigned calls = 0;
    for (unsigned e = 0; e < L::kHoldMax; ++e) {
        KeepEntry& k = g_keep[e];
        if (!k.used || L::KeepDone(k.st)) continue;
        L::KeepView v;
        v.st = k.st, v.now = now, v.since = g_keep_since, v.st_ms = k.st_ms, v.ready = ready, v.take_off = k.take_failed;
        L::KeepTwin tw;
        if (k.st == L::KeepSt::waiting && ready) {
            tw = L::KeepMatch(cand, nc, k.m.code, k.m.cid, k.m.pick, k.m.pick_known, used);
            v.twin = tw.cand >= 0, v.twin_menu = tw.waits_menu;
        }
        int given_idx = -1;
        if (k.st == L::KeepSt::taking) v.on_sam = KeepOnSam(k.twin, k.m.code);
        if (k.st == L::KeepSt::giving) v.on_sam = (given_idx = KeepFindGiven(k)) >= 0;
        switch (L::KeepNext(v)) {
            case L::KeepDo::wait:
                if (v.twin_menu && !k.twin_menu_told) {
                    k.twin_menu_told = true;
                    KeepLog("NameCode 0x%08X sid %u: her twin (slot #%d) is in the cargo menu's ground column: taken back when the game releases it", k.m.code, k.m.sid,
                            cand[tw.cand].idx);
                }
                break;
            case L::KeepDo::take: {
                if (calls >= L::kKeepPerTick) break;
                ++calls;
                const L::TwinCand& c = cand[tw.cand];
                k.twin = c.idx, k.by_id = tw.by_id, k.twin_dist = tw.dist;
                k.at_m = have_sam ? R::Dist(c.pos, sam) : -1.0;
                std::int32_t ent = -1;
                if (const std::uintptr_t bag = BagAt(c.idx)) mem::Rd(bag + kEntity, ent);
                const char* why = nullptr;
                const bool ok = guestkit::TakeToSam(static_cast<std::uint32_t>(c.idx), &why);
                KeepLog("NameCode 0x%08X sid %u: her twin slot #%d (%s, cargo id 0x%llX, %.1f m from her PICK place, %.0f m from her Sam, entity index %d; its visibility is "
                        "not readable): %s%s%s",
                        k.m.code, k.m.sid, c.idx, tw.by_id ? "the same lost-cargo id" : "the same NameCode where she picked hers up", static_cast<unsigned long long>(c.cargo_id),
                        static_cast<double>(tw.dist), k.at_m, ent, ok ? "asked onto her Sam (AddBaggageToPlayerByGameActorId)" : "NOT asked: ", ok ? "" : (why ? why : "?"), "");
                if (ok) k.st = L::KeepSt::taking, k.st_ms = now, k.watch_twin = true;
                else k.take_failed = true;
                break;
            }
            case L::KeepDo::give:
                if (calls >= L::kKeepPerTick) break;
                ++calls;
                if (k.st == L::KeepSt::taking) KeepLog("NameCode 0x%08X sid %u: her twin slot #%d is not on her Sam %.0f s after the take: a fresh copy instead", k.m.code, k.m.sid,
                                                    k.twin, L::kKeepConfirmMs / 1000.0);
                else if (v.twin && k.twin < 0) k.twin = cand[tw.cand].idx;
                KeepGive(k, now);
                break;
            case L::KeepDo::taken: KeepFinish(k, k.twin, false); break;
            case L::KeepDo::given: KeepFinish(k, given_idx, true); break;
            case L::KeepDo::fail:
                k.why = k.st == L::KeepSt::giving ? "the fresh copy was not seen on her Sam" : !ready ? "her world's passes were not over within 45 s" : "not back within 45 s";
                k.st = L::KeepSt::failed;
                ++g_keep_failed;
                KeepLog("NameCode 0x%08X sid %u: NOT taken back: %s (the host shows his piece where it lay)", k.m.code, k.m.sid, k.why);
                break;
        }
    }
    if (KeepPendingN() && now - g_keep_since < L::kKeepMaxMs) return;
    for (KeepEntry& k : g_keep)  // the cap: whatever is left goes back where she found it
        if (k.used && !L::KeepDone(k.st)) k.st = L::KeepSt::failed, k.why = "not back within 45 s", ++g_keep_failed;
    g_keep_open = false;
    unsigned taken = 0, given = 0, failed = 0, rel = 0, all = 0;
    for (const KeepEntry& k : g_keep) {
        if (!k.used) continue;
        ++all;
        taken += k.st == L::KeepSt::taken ? 1u : 0u, given += k.st == L::KeepSt::given ? 1u : 0u;
        if (k.st == L::KeepSt::failed) ++failed, rel += k.released ? 1u : 0u;
    }
    KeepLog("her world serial %u: %u of %u held piece(s) back on her Sam (%u re-taken, %u given), %u not (%u ended by the host meanwhile) after %.1f s: her CARRY goes now",
            serial, taken + given, all, taken, given, failed, rel, (now - g_keep_since) / 1000.0);
    if (failed > rel) {
        char host[64] = "";
        link::PeerName(host, sizeof(host), nullptr, nullptr);
        char line[200];
        std::snprintf(line, sizeof(line), "%s's save loaded: the cargo you carried is back where you found it", host[0] ? host : "The host");
        const nativeui::PostVerdict pv = nativeui::PostFrom("cargo-keep", line);
        KeepLog("native line \"%s\" %s", line, pv == nativeui::PostVerdict::queued ? "posted" : "not posted (rate limit)");
    }
    SendCarryNow(now, "her held cargo is back after the load");
}
// world_cargo 16: the keep's status (read only).
void KeepStatus(double now) {
    unsigned n = 0;
    for (unsigned e = 0; e < L::kHoldMax; ++e) {
        const KeepEntry& k = g_keep[e];
        if (!k.used) continue;
        ++n;
        Log("[wcargo] guest: keep status: NameCode 0x%08X sid %u (was her slot #%d), cargo id 0x%llX, pick-up place %s(%.2f, %.2f, %.2f), condition %s(contents %.3f, "
            "coating %.3f%s), %s%s%s; twin slot #%d, new slot #%d",
            k.m.code, k.m.sid, k.m.idx, static_cast<unsigned long long>(k.m.cid), k.m.pick_known ? "" : "not known ", static_cast<double>(k.m.pick[0]),
            static_cast<double>(k.m.pick[1]), static_cast<double>(k.m.pick[2]), k.m.cond_known ? "" : "not read ", static_cast<double>(k.m.life),
            static_cast<double>(k.m.coat), k.m.material ? ", a material" : "", L::KeepStText(k.st), k.st == L::KeepSt::failed ? ": " : "",
            k.st == L::KeepSt::failed ? k.why : "", k.twin, k.new_idx);
    }
    unsigned memo = 0;
    for (const LtMine& m : g_lt_mine) {
        if (m.idx < 0) continue;
        ++memo;
        Log("[wcargo] guest: keep memo: her slot #%d NameCode 0x%08X sid %u, cargo id 0x%llX, pick-up place %s(%.2f, %.2f, %.2f), condition %s, %s", m.idx, m.code, m.sid,
            static_cast<unsigned long long>(m.cid), m.pick_known ? "" : "not known ", static_cast<double>(m.pick[0]), static_cast<double>(m.pick[1]),
            static_cast<double>(m.pick[2]), m.cond_known ? "read" : "not read", m.left ? "her DROP / GONE sent (never restored)" : "restored at a load");
    }
    Log("[wcargo] guest: keep status: %s; %u entr(y/ies) in the last keep (%u pending, %s), %u remembered held pick-up(s); %u load(s) kept, %u re-taken, %u given, %u failed, "
        "%u skipped, %u restored copies deleted on 'released', %u twin refusal(s)",
        g_keep_want ? "on" : g_keep_off_why, n, KeepPendingN(),
        g_keep_open ? (L::KeepHoldsCarry(KeepPendingN(), now, g_keep_since) ? "her CARRY waits" : "her CARRY goes") : "done", memo, g_keep_loads, g_keep_taken,
        g_keep_given, g_keep_failed, g_keep_skipped, g_keep_rel_deleted, g_keep_refusals.load());
}

void PeerLost(const char* why) {
    if (g_have_rx || g_props_made || g_table.Count()) Log("[wcargo] %s: %s: the partner's props go%s", RoleName(), why, g_role == 1 ? ", the guest's pieces leave the table, her grants are revoked" : "");
    ClearProps(why);
    if (g_role == 2) FollowReset(why);
    if (g_role == 1) GivePeerLost(why);  // GitHub issue #36 (review fix, round 12): gives kept across a link drop
    // round 50 (r14, lost_take): his held pieces shown again where they lay; r15 review fix: with her CARRY known they stay held
    // (hidden, re-checked by her first CARRY after the link is back; released after 5 minutes without it)
    if (g_role == 1) {
        if (g_have_carry && g_holds.Count()) LostKeepAcrossLink(why, link::NowMsPrecise());
        else LostReleaseAll(why);
    }
    g_have_carry = false, g_her_watch = L::HerWorldWatch{}, g_recheck_serial_set = false;  // r15: her next CARRY starts over
    g_carry_tx = L::Carry{}, g_carry_tx_ms = -1e18;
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

// ---- r16 (B2, cargo_menu_ground): the cargo menu's ground carrier, its byte checks and world_cargo 13-15 (dev tools)
// The game's own calls (docs/world-sync.md "The cargo menu's ground carrier"; signatures read from ds.exe):
//   0x142CA1A70 (piece, u8 1): a piece out of its holder slot (jumps to the menu executor's own slot removal 0x142CA0490)
//   0x142C7DBD0 (carrier, u8 slot type 0, piece, u32 0, u8 1): a piece onto a carrier's slot (the executor's own add; the game's
//     overflow call at 0x142D1E240 puts a piece onto the menu's ground carrier [[0x147BF5148] +0x90] exactly so)
//   0x142CF5130 (menu set, piece): the menu-open adoption of a loose piece near Sam into the ground carrier
//   0x142C4FFE0 (carrier, 0): the menu-close release of the ground carrier's pieces (the close path 0x142D14F10 calls it when
//     +0x11B8 & 0x42 == 0x42, then clears 0x02 / 0x40; the per-frame 0x142D1E380 calls the close path)
constexpr std::uintptr_t kMenuDetach = 0x2CA1A70, kCarrierAdd = 0x2C7DBD0, kMenuAdopt = 0x2CF5130, kMenuRelease = 0x2C4FFE0, kMenuOverflow = 0x2D1E239,
                         kMenuCloseChk = 0x2D1501D, kMenuFrame = 0x2D1E380;
// clang-format off
constexpr Site kMenuSites[] = {
    {kMenuDetach, "48 8B 81 90 00 00 00 48 85 C0 74 12 44 0F B6 C2 45 33 C9 48 8B D1 48 8B", "the slot detach 0x142CA1A70"},
    {kCarrierAdd, "48 89 5C 24 10 55 56 57 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 30 33 C0 0F B6 FA", "the carrier add 0x142C7DBD0"},
    {kMenuOverflow, "48 8B 0D 08 6F ED 04 45 33 C9 4C 8B C3 C6 44 24 20 01 33 D2 48 8B 89 90 00 00 00 E8 77 F9 F5 FF", "the menu's ground overflow call 0x142D1E239"},
    {kMenuAdopt, "40 53 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 30 33 C0 48 8B D9 48 8D 4C 24 20 48", "the menu-open adoption 0x142CF5130"},
    {kMenuRelease, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 48 8D 99 A0 00 00 00 48 8B F1 48 8B CB 48", "the menu-close release 0x142C4FFE0"},
    {kMenuCloseChk, "0F B6 8F B8 11 00 00 0F B6 C1 24 42 3C 42 0F 85", "the close path's check 0x142D1501D (+0x11B8 & 0x42)"},
    {kMenuFrame, "48 8B 0D ?? ?? ?? ?? 48 85 C9 0F 85 80 6B FF FF C3", "the per-frame close call 0x142D1E380"},
};
// clang-format on
bool CheckMenuSites() {
    const std::uintptr_t b = mem::Base();
    if (!b) return false;
    bool ok = true;
    for (const Site& s : kMenuSites)
        if (!mem::CodeMatches(b + s.rva, s.sig)) {
            Log("[wcargo] %s: menu ground: byte check FAILED: %s (world_cargo 13-15 off)", RoleName(), s.name);
            ok = false;
        }
    // the menu carrier set's global: the overflow call's and the per-frame call's RIP targets
    g_menu_ctx_ok = mem::CodeMatches(b + kMenuOverflow, kMenuSites[2].sig) && mem::RipTarget(b + kMenuOverflow, 3, 7) == b + kMenuCtx &&
                    mem::CodeMatches(b + kMenuFrame, kMenuSites[6].sig) && mem::RipTarget(b + kMenuFrame, 3, 7) == b + kMenuCtx;
    if (!g_menu_ctx_ok) Log("[wcargo] %s: menu ground: the menu carrier set's global 0x147BF5148 is not where its callers say: its open bit is not read (moves wait at most 60 s)", RoleName());
    if (mem::RipTarget(b + kMenuOverflow + 0x1B, 1, 5) != b + kCarrierAdd) ok = false, Log("[wcargo] %s: menu ground: the overflow call does not call 0x142C7DBD0", RoleName());
    return ok && g_menu_ctx_ok;
}
bool CallDetach(std::uintptr_t piece) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, std::uint8_t)>(B(kMenuDetach))(piece, 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallCarrierAdd(std::uintptr_t car, std::uintptr_t piece, std::uint64_t* ret) noexcept {
    __try {
        *ret = reinterpret_cast<std::uint64_t (*)(std::uintptr_t, std::uint8_t, std::uintptr_t, std::uint32_t, std::uint8_t)>(B(kCarrierAdd))(car, 0, piece, 0, 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallAdopt(std::uintptr_t ctx, std::uintptr_t piece) noexcept {
    __try {
        reinterpret_cast<std::uint64_t (*)(std::uintptr_t, std::uintptr_t)>(B(kMenuAdopt))(ctx, piece);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallRelease(std::uintptr_t car) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, std::uint64_t)>(B(kMenuRelease))(car, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
std::uintptr_t MenuGroundCar() {
    const std::uintptr_t c = MenuCtx();
    const std::uintptr_t car = c ? mem::Q(c + kMenuGroundCar) : 0;
    std::uint8_t t = 0;
    return car && mem::Rd(car, t) ? car : 0;
}
std::uint8_t MenuFlags() {
    const std::uintptr_t c = MenuCtx();
    std::uint8_t f = 0;
    return c && mem::Rd(c + kMenuFlags, f) ? f : 0xFF;
}
// ---- r20 (B1, cargo_hold_menu): B (held pieces stay out of the menu's ground column) and F (a row without a slot is hidden)
//   0x142CF51A0 (menu set, list* {i32 count, i32 cap, piece** data}): the menu open's adoption of the loose pieces near Sam as a
//     list (called at 0x14284BDF3): rcx = [set +0x90], r8d = 0, jmp 0x142C7E090. The callee reads the list only, stops when the
//     column is full and skips pieces whose +0x21 is not 1, so a list without some of them is a normal one.
//   0x142CF5130 (menu set, piece): one piece (floating-carrier items, pieces of another carrier; world_cargo 14).
//   0x143123980 (ret*, u8, row*): the menu panel's weight sums (its row loop at 0x143124350 reads [[row +0x30] +0x90] +0x28 of
//     every type-2 row: the crash). The rows' model is [[0x147C00128] +0x1B0]: +0x78 i32 count, +0x80 data, 0x48 bytes a row
//     (+0 u8 type, +0x30 the piece).
//   0x14316BA80 (model): the panel's selection step, the same read in its first loop (0x14316BAE1).
constexpr std::uintptr_t kHmListAdopt = 0x2CF51A0, kHmListAdd = 0x2C7E090, kHmSums = 0x3123980, kHmSumsModel = 0x3123A14, kHmSumsLoop = 0x3124350, kHmSelect = 0x316BA80,
                         kHmSelectLoop = 0x316BAE1, kHmUiGetter = 0x30125A0, kHmUiLoad = 0x30125B9, kHmUiGlobal = 0x7C00128;
constexpr std::uintptr_t kHmModel = 0x1B0, kHmRowN = 0x78, kHmRowData = 0x80, kHmRowStride = 0x48, kHmRowBag = 0x30;
// clang-format off
constexpr Site kHmListSites[] = {
    {kHmListAdopt, "48 8B 89 90 00 00 00 45 33 C0 E9 E1 8E F8 FF", "the menu open's list adoption 0x142CF51A0"},
    {kHmListAdd, "40 57 48 83 EC 40 48 89 5C 24 50 48 8D B9 A0 00 00 00 48 89 6C 24 58 48 8B D9", "the carrier's list add 0x142C7E090"},
};
constexpr Site kHmRowSites[] = {
    {kHmSums, "40 55 56 57 41 54 48 8D AC 24 F8 14 FE FF B8 08 EC 01 00 E8", "the menu panel's sums 0x143123980"},
    {kHmSumsModel, "E8 87 EB EE FF 41 8B D4 45 8B CC 89 95 40 01 00 00 4C 8B B8 B0 01 00 00", "its rows' model ([0x147C00128] +0x1B0)"},
    {kHmSumsLoop, "80 3E 02 75 6A 48 8B 5E 30 48 85 DB 74 61 48 8B 83 90 00 00 00 4C 8B 78 28", "its row loop 0x143124350 (the crash)"},
    {kHmSelect, "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 41 54 41 56 48 83 EC 30 4C 89 7C 24 50 48 8B D9 E8", "the menu panel's selection step 0x14316BA80"},
    {kHmSelectLoop, "80 3F 02 0F 85 B8 00 00 00 48 8B 47 30 48 85 C0 0F 84 AB 00 00 00 48 8B 80 90 00 00 00", "its row loop 0x14316BAE1"},
};
// clang-format on
std::atomic<bool> g_hm_bypass{false};  // dev only: world_cargo 14's own adoption of a held piece (the can-move rule's test under a real menu)
bool HmKeepOut(std::uintptr_t p) noexcept {
    if (g_hm_bypass.load(std::memory_order_relaxed)) return false;
    std::uint8_t kind = 0;
    if (!p || !mem::Rd(p + 0x20, kind) || kind == cargorules::kMenuKindKeep) return false;
    if (g_role == 1) {
        for (unsigned j = 0; j < L::kHoldMax; ++j)
            if (g_lt_addr[j].load(std::memory_order_relaxed) == p) return true;
        return false;
    }
    for (unsigned r = 0; r < 8; ++r) {  // the guest: her keep's hidden twin only (never story cargo: its callers have detached it)
        if (g_keep_refuse[r].load(std::memory_order_relaxed) != p) continue;
        std::uint64_t cid = 0;
        if (mem::Rd(p + kCargoId, cid) && cid == g_keep_refuse_cid[r].load(std::memory_order_relaxed)) return true;
    }
    return false;
}
bool HmAnyKept() noexcept { return g_role == 1 ? g_lt_n.load(std::memory_order_relaxed) != 0 : g_keep_refuse_n.load(std::memory_order_relaxed) != 0; }
void HmNoteOut(std::uintptr_t p) noexcept {
    std::uintptr_t li = 0;
    std::uint32_t k = 0;
    if (mem::Rd(p + kItem, li) && ListItemOk(li) && mem::Rd(li + kLiCode, k)) g_hm_out_code.store(k, std::memory_order_relaxed);
}
struct HmList {
    std::int32_t n = 0, cap = 0;
    std::uintptr_t* data = nullptr;
};
using FnHmListAdopt = std::uint64_t (*)(void*, void*);
using FnHmAdopt = std::uint64_t (*)(void*, void*);
using FnHmPanel = std::uint64_t (*)(void*, void*, void*, void*);
FnHmListAdopt o_hm_list = nullptr;
FnHmAdopt o_hm_one = nullptr;
FnHmPanel o_hm_sums = nullptr, o_hm_select = nullptr;
std::uint64_t H_HmListAdopt(void* ctx, void* list) {
    if (list && HmAnyKept()) {
        std::int32_t n = 0;
        std::uintptr_t data = 0, in[cargorules::kMenuListMax], out[cargorules::kMenuListMax];
        const std::uintptr_t a = reinterpret_cast<std::uintptr_t>(list);
        if (mem::Rd(a, n) && mem::Rd(a + 8, data) && n > 0 && n <= static_cast<std::int32_t>(cargorules::kMenuListMax) && data &&
            mem::Read(data, in, static_cast<std::size_t>(n) * sizeof(in[0]))) {
            unsigned skipped = 0;
            const int k = cargorules::MenuListFilter(in, n, out, static_cast<int>(cargorules::kMenuListMax), &skipped, [](std::uintptr_t p) {
                const bool o = HmKeepOut(p);
                if (o) HmNoteOut(p);
                return o;
            });
            if (k >= 0 && skipped) {
                g_hm_list_out.fetch_add(skipped, std::memory_order_relaxed);
                HmList mine;
                mine.n = k, mine.cap = static_cast<std::int32_t>(cargorules::kMenuListMax), mine.data = out;
                return o_hm_list(ctx, &mine);
            }
        } else if (n > 0) {
            g_hm_list_skip.fetch_add(1, std::memory_order_relaxed);  // too long or not read: the game's list as it is (the can-move rule covers it)
        }
    }
    return o_hm_list(ctx, list);
}
std::uint64_t H_HmAdopt(void* ctx, void* piece) {
    if (piece && HmAnyKept() && HmKeepOut(reinterpret_cast<std::uintptr_t>(piece))) {
        HmNoteOut(reinterpret_cast<std::uintptr_t>(piece));
        g_hm_one_out.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    return o_hm_one(ctx, piece);
}
// F: the rows of `model` whose piece has no slot get type 0 for one call of the game's (WriteProcessMemory: never a fault), then
// their type back if the row is still that piece's. Any thread; anything unreadable: the call as it is.
struct HmHidden {
    std::uintptr_t row = 0, bag = 0;
};
std::uintptr_t HmModel() noexcept {
    const std::uintptr_t ui = mem::Q(B(kHmUiGlobal));
    return ui ? mem::Q(ui + kHmModel) : 0;
}
unsigned HmHideRows(std::uintptr_t model, HmHidden* out, unsigned cap, unsigned* n2, bool write) noexcept {
    if (n2) *n2 = 0;
    std::int32_t cnt = 0;
    std::uintptr_t data = 0;
    // the reads first, in their own statement: as an argument next to `cnt` they may run after `cnt` was copied (0 rows, always)
    const bool got = model && mem::Rd(model + kHmRowN, cnt) && mem::Rd(model + kHmRowData, data) && data;
    if (!cargorules::MenuRowsOk(got, cnt)) return 0;
    constexpr int kChunk = 32;
    std::uint8_t b[kChunk * kHmRowStride];
    unsigned n = 0;
    for (int at = 0; at < cnt; at += kChunk) {
        const int k = cnt - at < kChunk ? cnt - at : kChunk;
        if (!mem::Read(data + kHmRowStride * static_cast<unsigned>(at), b, kHmRowStride * static_cast<unsigned>(k))) return n;
        for (int i = 0; i < k; ++i) {
            const std::uint8_t* r = b + kHmRowStride * static_cast<unsigned>(i);
            std::uintptr_t bag = 0, slot = 0;
            std::memcpy(&bag, r + kHmRowBag, sizeof(bag));
            if (r[0] != 2 || !bag) continue;
            if (n2) ++*n2;
            const bool rd = mem::Rd(bag + kHolder, slot);
            if (!cargorules::MenuRowStranded(r[0], bag, rd, slot) || n >= cap) continue;
            HmHidden& h = out[n++];
            h.row = data + kHmRowStride * static_cast<unsigned>(at + i), h.bag = bag;
            if (!write) continue;
            const std::uint8_t zero = 0;
            SIZE_T done = 0;
            WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(h.row), &zero, 1, &done);
            std::uintptr_t li = 0;
            std::uint32_t code = 0;
            if (mem::Rd(bag + kItem, li) && ListItemOk(li)) mem::Rd(li + kLiCode, code);
            const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
            bool held = false;
            for (unsigned j = 0; j < L::kHoldMax; ++j) held = held || g_lt_addr[j].load(std::memory_order_relaxed) == bag;
            g_hm_row_idx.store(mgr && bag > mgr ? static_cast<int>((bag - mgr - kArray) / kStride) : -1, std::memory_order_relaxed);
            g_hm_row_code.store(code, std::memory_order_relaxed), g_hm_row_held.store(held, std::memory_order_relaxed);
            g_hm_rows_hidden.fetch_add(1, std::memory_order_relaxed);
        }
    }
    return n;
}
constexpr unsigned kHmHideMax = 256;
std::uint64_t HmPanelCall(FnHmPanel fn, std::uintptr_t model, void* a, void* b, void* c, void* d) {
    HmHidden hid[kHmHideMax];
    unsigned seen = 0;
    const unsigned n = HmHideRows(model, hid, kHmHideMax, &seen, true);
    g_hm_rows_last.store(seen, std::memory_order_relaxed);
    if (seen > g_hm_rows_most.load(std::memory_order_relaxed)) g_hm_rows_most.store(seen, std::memory_order_relaxed);
    g_hm_row_calls.fetch_add(1, std::memory_order_relaxed);
    const std::uint64_t r = fn(a, b, c, d);
    for (unsigned i = 0; i < n; ++i) {
        std::uint8_t t = 0xFF;
        std::uintptr_t bag = 0;
        if (!mem::Rd(hid[i].row, t) || t != 0 || !mem::Rd(hid[i].row + kHmRowBag, bag) || bag != hid[i].bag) continue;  // the rows were made again meanwhile
        const std::uint8_t two = 2;
        SIZE_T done = 0;
        WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(hid[i].row), &two, 1, &done);
    }
    return r;
}
std::uint64_t H_HmSums(void* a, void* b, void* c, void* d) { return HmPanelCall(o_hm_sums, HmModel(), a, b, c, d); }
std::uint64_t H_HmSelect(void* a, void* b, void* c, void* d) { return HmPanelCall(o_hm_select, reinterpret_cast<std::uintptr_t>(a), a, b, c, d); }
bool HmSites(const Site* s, unsigned n, const char* what) {
    bool ok = true;
    for (unsigned i = 0; i < n; ++i)
        if (!mem::CodeMatches(mem::Base() + s[i].rva, s[i].sig)) {
            Log("[wcargo] %s: hold menu: byte check FAILED: %s (%s off)", RoleName(), s[i].name, what);
            ok = false;
        }
    return ok;
}
template <class Fn>
bool HmHook(std::uintptr_t rva, void* detour, Fn* orig, const char* what) {
    void* t = reinterpret_cast<void*>(B(rva));
    MH_STATUS st = MH_CreateHook(t, detour, reinterpret_cast<void**>(orig));
    if (st == MH_OK) st = MH_EnableHook(t);
    if (st == MH_OK) return true;
    if (st != MH_ERROR_ALREADY_CREATED) MH_RemoveHook(t);
    Log("[wcargo] %s: hold menu: the detour on %s FAILED (%s)", RoleName(), what, MH_StatusToString(st));
    return false;
}
// After CheckMenuSites (it byte-checks 0x142CF5130, which is detoured here).
void InstallHoldMenu(bool want) {
    g_hm_on = want && g_on;
    g_hm_off_why = !want ? "off (cargo_hold_menu=0)" : !g_on ? "off (world cargo off)" : "";
    if (!g_hm_on) {
        Log("[wcargo] %s: hold menu (a cargo menu and the pieces held for her, cargo_hold_menu): %s", RoleName(), g_hm_off_why);
        return;
    }
    const std::uintptr_t b = mem::Base();
    const bool force = mem::CodeMatches(b + kHmForceChk, kHmForceChkSig) && mem::RipTarget(b + kHmForceChk, 3, 7) == b + kHmForceFlag;
    if (!force) Log("[wcargo] %s: hold menu: byte check FAILED: the can-move check's force flag 0x142CD2404 ([0x147BF4955]): the mod never refuses a move while a cargo menu is up", RoleName());
    g_hm_force_ok.store(force), g_hm_ctx.store(g_menu_ctx_ok);
    g_hm_rule.store(true);
    if (g_menu_sites_ok && HmSites(kHmListSites, 2, "keeping held pieces out of the menu")) {
        if (mem::RipTarget(b + kHmListAdopt + 10, 1, 5) != b + kHmListAdd)
            Log("[wcargo] %s: hold menu: byte check FAILED: the list adoption does not jump to 0x142C7E090", RoleName());
        else
            g_hm_list_ok = HmHook(kHmListAdopt, reinterpret_cast<void*>(&H_HmListAdopt), &o_hm_list, "the menu open's list adoption 0x142CF51A0") &&
                           HmHook(kMenuAdopt, reinterpret_cast<void*>(&H_HmAdopt), &o_hm_one, "the menu-open adoption 0x142CF5130");
    }
    if (HmSites(kHmRowSites, 5, "the menu row guard")) {
        if (mem::RipTarget(b + kHmSumsModel, 1, 5) != b + kHmUiGetter || mem::RipTarget(b + kHmUiLoad, 3, 7) != b + kHmUiGlobal)
            Log("[wcargo] %s: hold menu: byte check FAILED: the menu panel's model getter 0x1430125A0 ([0x147C00128])", RoleName());
        else {
            const bool s = HmHook(kHmSums, reinterpret_cast<void*>(&H_HmSums), &o_hm_sums, "the menu panel's sums 0x143123980");
            const bool c = HmHook(kHmSelect, reinterpret_cast<void*>(&H_HmSelect), &o_hm_select, "the menu panel's selection step 0x14316BA80");
            g_hm_rows_ok = s && c;
        }
    }
    Log("[wcargo] %s: hold menu (a cargo menu and the pieces held for her, cargo_hold_menu): on (refusals step aside %s; held pieces %s; the menu's open state from +0x11B8 bit "
        "0x80 and the game state; no held piece is shown or moved while a menu is up; a menu row without a slot %s)",
        RoleName(), force ? "under the game's force flag and for pieces the menu took out" : "while any cargo menu is up (the force flag is not read)",
        g_hm_list_ok ? "stay out of its ground column" : "NOT kept out of its ground column", g_hm_rows_ok ? "is hidden from the panel" : "is NOT guarded");
}
const char* HoldMenuStatus(char* out, std::size_t cap) {
    Put(out, cap, "hold menu (r20): %s; menu %s (%u seen%s); %u move(s) left to the game, %u piece(s) kept out (%u by the list, %u one by one, %u list(s) not filtered), %u row(s) "
                  "hidden in %u panel call(s) (%u baggage row(s) in the last, %u at most), %u forced story move(s), %u DROP(s) waited, %u GONE(s) waited",
        g_hm_on ? "on" : g_hm_off_why, MenuIsUp() ? "up" : "closed", g_hm_menus, g_hm_settling ? ", settling" : "", g_hm_left.load(), g_hm_list_out.load() + g_hm_one_out.load(),
        g_hm_list_out.load(), g_hm_one_out.load(), g_hm_list_skip.load(), g_hm_rows_hidden.load(), g_hm_row_calls.load(), g_hm_rows_last.load(), g_hm_rows_most.load(), g_hm_story_forced.load(), g_hm_drop_waits, g_hm_gone_waits);
    return out;
}
// One piece's menu-relevant fields in the log (all mem::Rd).
void MenuStatus(int idx, const char* tag) {
    const std::uintptr_t bag = BagAt(idx);
    std::uint8_t use = 0, held = 0, st0 = 0, st1 = 0;
    std::uint32_t f84 = 0;
    std::uint64_t f88 = 0, holder = 0, okey = 0, scar = 0;
    double p[3] = {};
    std::int32_t eidx = -1;
    if (bag) {
        mem::Rd(bag + kUse, use), mem::Rd(bag + kHeld, held), mem::Rd(bag + 0x84, f84), mem::Rd(bag + 0x88, f88), mem::Rd(bag + kHolder, holder), mem::Rd(bag + kMission, okey);
        mem::Read(bag + kPos, p, sizeof(p)), mem::Rd(bag + kEntity, eidx);
        if (holder)
            mem::Rd(static_cast<std::uintptr_t>(holder), st0), mem::Rd(static_cast<std::uintptr_t>(holder) + 1, st1),
                mem::Rd(static_cast<std::uintptr_t>(holder) + kSlotCarrier, scar);
    }
    const std::uintptr_t gcar = MenuGroundCar();
    MenuLog("%s: piece #%d: +0x21 %u, +0x80 0x%X, +0x84 0x%X, +0x88 0x%llX, +0xB0 0x%llX, holder slot %s (+0 0x%X, +1 0x%X, its carrier %s), at (%.2f, %.2f, %.2f), entity "
            "index %d, %s; %s; world %s; menu +0x11B8 0x%02X",
            tag, idx, use, held, f84, static_cast<unsigned long long>(f88), static_cast<unsigned long long>(okey), holder ? "set" : "none", st0, st1,
            !holder ? "-" : !gcar ? "(the menu's ground carrier not read)" : scar == gcar ? "the menu's ground carrier" : "another carrier", p[0], p[1], p[2], eidx,
            MenuGroundOf(held, holder) ? "in the cargo menu's ground column" : held == 1 ? "on Sam" : !holder ? "loose on the ground" : "in another holder",
            LyingOf(held, holder) ? "lies on the ground for world_cargo" : "taken for world_cargo", coop::WorldReady(nullptr) ? "ready" : "NOT ready", MenuFlags());
}
// world_cargo 15 1: the game's own close path releases the pieces on a later frame; the read-back after it
struct MenuRel {
    int idx = -1;
    double pos[3] = {};
};
MenuRel g_menu_rel[16];
unsigned g_menu_rel_n = 0;
double g_menu_rel_due = -1;
std::uint8_t g_menu_rel_before = 0;
unsigned MenuPiecesNow(MenuRel* out, unsigned cap) {
    unsigned n = 0;
    for (int i = 0; i < static_cast<int>(kBagMax) && n < cap; ++i) {
        const std::uintptr_t bag = BagAt(i);
        std::uint8_t use = 0;
        if (!bag || !mem::Rd(bag + kUse, use) || !use || !MenuGroundAt(i)) continue;
        out[n].idx = i;
        mem::Read(bag + kPos, out[n].pos, sizeof(out[n].pos));
        ++n;
    }
    return n;
}
void MenuRelLog(const char* how) {
    for (unsigned i = 0; i < g_menu_rel_n; ++i) {
        const std::uintptr_t bag = BagAt(g_menu_rel[i].idx);
        double p[3] = {};
        if (bag) mem::Read(bag + kPos, p, sizeof(p));
        const double dx = p[0] - g_menu_rel[i].pos[0], dy = p[1] - g_menu_rel[i].pos[1], dz = p[2] - g_menu_rel[i].pos[2];
        char tag[160];
        std::snprintf(tag, sizeof(tag), "after %s, moved %.2f m", how, std::sqrt(dx * dx + dy * dy + dz * dz));
        MenuStatus(g_menu_rel[i].idx, tag);
    }
}
// The menu's open bit's edges (logged; the census of its ground carrier at each)
bool g_menu_was_open = false;
void MenuWatchTick(double now) {
    if (!g_menu_on) return;
    const bool open = MenuIsUp();
    if (open != g_menu_was_open) {
        MenuRel tmp[16];
        const unsigned n = MenuPiecesNow(tmp, 16);
        MenuLog("the cargo menu's ground column %s (+0x11B8 0x%02X): %u piece(s) in its ground carrier", open ? "opened" : "closed", MenuFlags(), n);
        g_menu_was_open = open;
    }
    if (g_menu_rel_due > 0 && now >= g_menu_rel_due) {
        g_menu_rel_due = -1;
        MenuRel tmp[16];
        const unsigned left = MenuPiecesNow(tmp, 16);
        const std::uint8_t f = MenuFlags();
        if (f != 0xFF && (f & kMenuCloseBits) == kMenuCloseBits) {  // the game's close path did not run (its own gates): the byte put back
            const std::uintptr_t c = MenuCtx();
            SIZE_T done = 0;
            const bool w = c && WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(c + kMenuFlags), &g_menu_rel_before, 1, &done) && done == 1;
            MenuLog("world cargo 15 1: the game's close path did NOT run (menu +0x11B8 still 0x%02X): put back to 0x%02X (%s), %u piece(s) still in the ground carrier", f,
                    g_menu_rel_before, w ? "written" : "write FAILED", left);
        } else {
            MenuLog("world cargo 15 1: the game's close path ran: menu +0x11B8 now 0x%02X, %u piece(s) still in the ground carrier", f, left);
        }
        MenuRelLog("the game's close path");
    }
    for (MenuDefer& d : g_menu_defer)  // a wait nobody asked about again for 5 min: forgotten
        if (d.used && now - d.seen_ms > 300000) d = MenuDefer{};
}
// r16 (B2, R2-A proof): his piece's order key after his pick-up of a piece at her drop (his own lost-cargo order, if any)
struct OKey {
    int idx = -1;
    std::uint32_t code = 0;
    double due = -1;
};
OKey g_okey[8];
void OKeyLog(int idx, std::uint32_t code, const char* when) {
    const std::uintptr_t bag = BagAt(idx);
    std::uint64_t key = 0;
    std::uint8_t held = 0;
    const bool rd = bag && mem::Rd(bag + kMission, key) && mem::Rd(bag + kHeld, held);
    GiveLog("his piece #%d NameCode 0x%08X: order key +0xB0 0x%016llX %s (%s%s)", idx, code, static_cast<unsigned long long>(key), when,
            !rd ? "unreadable" : key ? "an order of his: his game's own lost-cargo order" : "no order", rd && held == 1 ? ", on his Sam" : "");
}
void OKeyNote(int idx, std::uint32_t code, double now) {
    OKeyLog(idx, code, "at his pick-up");
    for (OKey& k : g_okey)
        if (k.due < 0) {
            k.idx = idx, k.code = code, k.due = now + 3000;
            return;
        }
}
void OKeyTick(double now) {
    for (OKey& k : g_okey)
        if (k.due > 0 && now >= k.due) {
            OKeyLog(k.idx, k.code, "3 s after his pick-up");
            k = OKey{};
        }
}
// The newest piece of a NameCode (0: any) on this Sam, else -1.
int NewestOnSam(std::uint32_t want) {
    for (int i = static_cast<int>(kBagMax) - 1; i >= 0; --i) {
        const std::uintptr_t bag = BagAt(i);
        std::uint8_t use = 0, held = 0;
        std::uintptr_t li = 0;
        std::uint32_t code = 0;
        if (!bag || !mem::Rd(bag + kUse, use) || !use || !(static_cast<std::uint8_t>(use - 1) < 8 || use > 10) || !mem::Rd(bag + kHeld, held) || held != 1) continue;
        if (!mem::Rd(bag + kItem, li) || !ListItemOk(li) || !mem::Rd(li + kLiCode, code)) continue;
        if (want && code != want) continue;
        return i;
    }
    return -1;
}
// The nearest piece lying loose within 4 m of this Sam (a NameCode: only that one), else -1.
int NearestLoose(std::uint32_t want, double* dist) {
    float sam[3] = {};
    if (!LocalSam(sam)) return -1;
    int best = -1;
    double bd = 4.0;
    for (int i = 0; i < static_cast<int>(kBagMax); ++i) {
        const std::uintptr_t bag = BagAt(i);
        std::uint8_t use = 0, held = 0;
        std::uint64_t holder = 0;
        double p[3] = {};
        if (!bag || !mem::Rd(bag + kUse, use) || !use || !(static_cast<std::uint8_t>(use - 1) < 8 || use > 10) || !mem::Rd(bag + kHeld, held) ||
            !mem::Rd(bag + kHolder, holder) || holder || held == 1 || !mem::Read(bag + kPos, p, sizeof(p)))
            continue;
        if (want) {
            std::uintptr_t li = 0;
            std::uint32_t code = 0;
            if (!mem::Rd(bag + kItem, li) || !ListItemOk(li) || !mem::Rd(li + kLiCode, code) || code != want) continue;
        }
        const float pf[3] = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
        const double d = R::Dist(pf, sam);
        if (d < bd) bd = d, best = i;
    }
    if (dist) *dist = bd;
    return best;
}
std::uint32_t CodeAt(int idx) {
    const std::uintptr_t bag = BagAt(idx);
    std::uintptr_t li = 0;
    std::uint32_t code = 0;
    return bag && mem::Rd(bag + kItem, li) && ListItemOk(li) && mem::Rd(li + kLiCode, code) ? code : 0;
}
// ---- r20 (B1): world_cargo 16 (the menu, its ground column, its rows and the held pieces, read only) and 17 (the menu's own
// snapshot save and restore under an own key: what a cancelled preview does)
//   0x142C6A000 (manager, i32 key, list* of carriers {i32 count, i32 cap, carrier** data}, u8, void** extra): the snapshot save
//     (an entry with the same key is replaced); the menu passes the set itself (+0 is its carrier array), +0xBC and [+0x1178]
//   0x142CA61C0 (manager, i32 key, u8* out, void** out, u8): the restore (the menu's wrapper 0x142D10DE0 passes +0xBC, +0x1178, 0)
constexpr std::uintptr_t kSnapSave = 0x2C6A000, kSnapRestore = 0x2CA61C0, kSnapWrap = 0x2D10DE0;
constexpr const char* kSnapSaveSig = "48 8B C4 41 57 48 81 EC B0 00 00 00 4C 63 91 58 DE 46 00 45 33 DB 48 89 58 10 4D 8B F8";
constexpr const char* kSnapRestoreSig = "40 55 48 8D AC 24 B0 16 FE FF B8 50 EA 01 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 10 E9 01 00 44 8B 91 58 DE 46 00";
constexpr std::int32_t kSnapKey = 0x53545231;
unsigned MenuDump(const char* when, unsigned* col, unsigned* rows2) {
    const cargorules::MenuSignals s = MenuSignalsNow();
    unsigned n = 0;
    for (int i = 0; i < static_cast<int>(kBagMax); ++i) {
        const std::uintptr_t bag = BagAt(i);
        std::uint8_t use = 0, held = 0;
        std::uintptr_t slot = 0;
        if (!bag || !mem::Rd(bag + kUse, use) || !use || !mem::Rd(bag + kHeld, held) || !mem::Rd(bag + kHolder, slot)) continue;
        const L::Hold* h = g_role == 1 ? g_holds.BySlot(i) : nullptr;
        const bool in = MenuGroundOf(held, slot);
        if (!in && !h) continue;
        n += in ? 1u : 0u;
        Log("[wcargo] %s: menu dump (%s): piece #%d NameCode 0x%08X: %s%s, +0x80 0x%X, +0x90 %s", RoleName(), when, i, CodeAt(i), in ? "in the menu's ground column" : "not in the menu",
            h ? ", held for her" : "", held, slot ? "set" : "0");
    }
    HmHidden bad[kHmHideMax];
    unsigned r2 = 0;
    const unsigned k = HmHideRows(HmModel(), bad, kHmHideMax, &r2, false);
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal)), mdl = HmModel();
    std::int32_t raw = -1;
    std::uintptr_t rows = 0;
    std::uint8_t ty[12] = {};
    char tys[64] = "";
    if (mdl) mem::Rd(mdl + kHmRowN, raw), mem::Rd(mdl + kHmRowData, rows);
    for (int i = 0, at = 0; rows && i < raw && i < 12; ++i)
        if (mem::Rd(rows + kHmRowStride * static_cast<unsigned>(i), ty[i])) at += std::snprintf(tys + at, sizeof(tys) - static_cast<std::size_t>(at), "%s%u", i ? " " : "", ty[i]);
    Log("[wcargo] %s: menu dump (%s): the panel's row list: model %s, %d row(s), data %s, types %s", RoleName(), when, mdl ? "read" : "NOT READ", raw, rows ? "set" : "0", tys[0] ? tys : "-");
    for (unsigned i = 0; i < k && i < 16; ++i) {
        const int idx = mgr && bad[i].bag > mgr ? static_cast<int>((bad[i].bag - mgr - kArray) / kStride) : -1;
        Log("[wcargo] %s: menu dump (%s): a row WITHOUT A SLOT: piece #%d NameCode 0x%08X%s", RoleName(), when, idx, CodeAt(idx),
            g_role == 1 && g_holds.BySlot(idx) ? ", held for her" : "");
    }
    char st[700];
    Log("[wcargo] %s: menu dump (%s): +0x11B8 0x%02X (%s), game state 0x%llX (%s): the menu is %s; %u piece(s) in its ground column, %u held for her; %u baggage row(s), %u "
        "without a slot; %s",
        RoleName(), when, s.flags, !s.flags_read ? "not read" : (s.flags & cargorules::kMenuUpBit) ? "bit 0x80 set" : "bit 0x80 clear", static_cast<unsigned long long>(s.gs),
        !s.gs_read ? "not read" : (s.gs & cargorules::kBagMenuGs) ? "a cargo screen" : "no cargo screen", cargorules::MenuUp(s) ? "UP" : "closed", n, g_holds.Count(), r2, k,
        HoldMenuStatus(st, sizeof(st)));
    if (col) *col = n;
    if (rows2) *rows2 = r2;
    return k;
}
bool CallSnap(std::uintptr_t mgr, std::uintptr_t ctx) noexcept {
    std::uint8_t b = 0;
    void* x = nullptr;
    if (!mem::Rd(ctx + 0xBC, b) || !mem::Rd(ctx + 0x1178, x)) return false;
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, std::int32_t, std::uintptr_t, std::uint8_t, void**)>(B(kSnapSave))(mgr, kSnapKey, ctx, b, &x);
        reinterpret_cast<void (*)(std::uintptr_t, std::int32_t, std::uintptr_t, std::uintptr_t, std::uint8_t)>(B(kSnapRestore))(mgr, kSnapKey, ctx + 0xBC, ctx + 0x1178, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool SnapCommand(char* msg, std::size_t cap) {
    if (!dev::Enabled() || dev::RealSaveRefusal()) return Put(msg, cap, "world cargo 17: dev tools and redirected saves only"), false;
    if (!coop::WorldReady(nullptr)) return Put(msg, cap, "world cargo 17: not in the world"), false;
    const std::uintptr_t b = mem::Base(), ctx = MenuCtx(), mgr = mem::Q(B(kMgrGlobal));
    if (!mem::CodeMatches(b + kSnapSave, kSnapSaveSig) || !mem::CodeMatches(b + kSnapRestore, kSnapRestoreSig) || !ctx || !mgr)
        return Put(msg, cap, "world cargo 17: the snapshot save / restore is not byte-checked"), false;
    if (!cargorules::MenuUp(MenuSignalsNow())) return Put(msg, cap, "world cargo 17: no cargo menu is up"), false;
    unsigned c0 = 0, c1 = 0;
    const unsigned bad0 = MenuDump("before the restore", &c0, nullptr);
    const bool ok = CallSnap(mgr, ctx);
    const unsigned bad1 = MenuDump("after the restore", &c1, nullptr);
    Log("[wcargo] %s: world cargo 17: the menu's snapshot saved (0x142C6A000) and restored (0x142CA61C0): %s; pieces in the ground column %u -> %u, rows without a slot %u -> %u",
        RoleName(), ok ? "called" : "FAULT", c0, c1, bad0, bad1);
    return Put(msg, cap, "world cargo 17: ground column %u -> %u, rows without a slot %u -> %u", c0, c1, bad0, bad1), ok;
}
bool MenuCommand(int op, const double (&v)[3], char* msg, std::size_t cap) {
    if (!g_menu_sites_ok) return Put(msg, cap, "world cargo %d: the cargo menu's calls are not byte-checked (%s)", op, g_menu_on ? "see the log" : g_menu_off_why), false;
    if (!dev::Enabled() || dev::RealSaveRefusal()) return Put(msg, cap, "world cargo %d: dev tools and redirected saves only", op), false;
    if (!coop::WorldReady(nullptr)) return Put(msg, cap, "world cargo %d: not in the world", op), false;
    const std::uintptr_t car = MenuGroundCar(), ctx = MenuCtx();
    if (!car || !ctx) return Put(msg, cap, "world cargo %d: no cargo menu ground carrier read", op), false;
    ++g_menu_ops;
    if (op == 13) {  // the menu put-down stand-in: the newest piece of a NameCode on this Sam onto the menu's ground carrier
        const std::uint32_t want = v[1] > 0 && v[1] <= 4294967295.0 ? static_cast<std::uint32_t>(v[1]) : 0;
        const int idx = NewestOnSam(want);
        if (idx < 0) return Put(msg, cap, "world cargo 13: no piece%s on this Sam", want ? " of that NameCode" : ""), false;
        const std::uintptr_t bag = BagAt(idx);
        MenuStatus(idx, "world cargo 13 (the menu put-down), before");
        std::uint64_t ret = 0;
        const bool d = CallDetach(bag), a = d && CallCarrierAdd(car, bag, &ret);
        MenuStatus(idx, d && a ? "world cargo 13, after the detach and the add onto the menu's ground carrier" : "world cargo 13, after a FAULT");
        // the add can leave a piece loose (the r16 run: her held lost-cargo copy, which has an order key in her sandbox): logged as it is
        const bool mg = MenuGroundAt(idx);
        std::uint8_t held = 0;
        std::uint64_t holder = 0;
        const bool loose = bag && mem::Rd(bag + kHeld, held) && mem::Rd(bag + kHolder, holder) && !holder && held != 1;
        MenuLog("world cargo 13: piece #%d NameCode 0x%08X: detach %s, add %s (returned 0x%llX): %s", idx, CodeAt(idx), d ? "ok" : "FAULT", a ? "ok" : d ? "FAULT" : "skipped",
                static_cast<unsigned long long>(ret), mg ? "in the cargo menu's ground column" : loose ? "loose on the ground (the add did not keep it in the menu's carrier)" : "elsewhere");
        return Put(msg, cap, "world cargo 13: piece #%d %s", idx, mg ? "in the menu's ground column" : loose ? "loose on the ground" : "FAILED"), d && a && (mg || loose);
    }
    if (op == 14) {  // the menu-open adoption stand-in (a slot, a NameCode lying within 4 m, else the nearest loose piece)
        int idx = -1;
        double dist = -1;
        if (v[1] >= 1 && v[1] < kBagMax) idx = static_cast<int>(v[1]);
        else idx = NearestLoose(v[1] >= kBagMax && v[1] <= 4294967295.0 ? static_cast<std::uint32_t>(v[1]) : 0, &dist);
        if (idx < 0) return Put(msg, cap, "world cargo 14: no loose piece within 4 m"), false;
        const std::uintptr_t bag = BagAt(idx);
        MenuStatus(idx, "world cargo 14 (the menu-open adoption), before");
        const bool past = v[2] == 1 && g_hm_list_ok && g_role == 1 && g_holds.BySlot(idx);
        if (past) MenuLog("world cargo 14: his piece #%d held for her goes into the ground column past cargo_hold_menu's filter (a test of the can-move rule)", idx);
        g_hm_bypass.store(past);
        const bool a = CallAdopt(ctx, bag);
        g_hm_bypass.store(false);
        MenuStatus(idx, a ? "world cargo 14, after the adoption" : "world cargo 14, after a FAULT");
        const L::Hold* h = g_role == 1 ? g_holds.BySlot(idx) : nullptr;
        const bool out = g_hm_list_ok && h && !MenuGroundAt(idx);  // r20 (B): his held piece never enters the column
        if (out)
            MenuLog("world cargo 14: his piece #%d held for her (sid %u) was kept out of the cargo menu's ground column (cargo_hold_menu)", idx, h->sid);
        if (h && MenuGroundAt(idx)) {  // only from the column: 0x142D1A590 reads the piece's slot (it faults on a loose piece). H5: his open menu's take of his piece held for her
            std::uint64_t res = 0;
            bool moved = false;
            const char* why = "";
            const bool c = storeguard::MenuTakeToPack(bag, &res, &moved, &why);
            MenuLog("world cargo 14: his piece #%d held for her (sid %u): the cargo menu's take onto his backpack (0x142D1A590): %s, reason %llu (%s), the piece %s", idx,
                    h->sid, c ? "called" : why, static_cast<unsigned long long>(res), res == 3 ? "refused" : res == 0 ? "moved" : "other", moved ? "MOVED" : "stayed");
        }
        if (out) return Put(msg, cap, "world cargo 14: piece #%d held for her: kept out of the menu", idx), a;
        return Put(msg, cap, "world cargo 14: piece #%d %s", idx, a && MenuGroundAt(idx) ? "adopted into the menu's ground column" : "FAILED"), a && MenuGroundAt(idx);
    }
    // 15: the menu-close release (15 1: the game's own close path on its next frame)
    g_menu_rel_n = MenuPiecesNow(g_menu_rel, 16);
    const std::uint8_t before = MenuFlags();
    if (v[1] == 1) {
        const std::uint8_t want = static_cast<std::uint8_t>(before | kMenuCloseBits);
        SIZE_T done = 0;
        const bool w = WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(ctx + kMenuFlags), &want, 1, &done) && done == 1;
        g_menu_rel_due = link::NowMsPrecise() + 400, g_menu_rel_before = before;
        MenuLog("world cargo 15 1: menu +0x11B8 0x%02X -> 0x%02X (%s): the game's own close path releases %u piece(s) on its next frame", before, want, w ? "written" : "write FAILED",
                g_menu_rel_n);
        return Put(msg, cap, "world cargo 15 1: %u piece(s), close bits %s", g_menu_rel_n, w ? "set" : "FAILED"), w;
    }
    const bool r = CallRelease(car);
    MenuLog("world cargo 15: the menu-close release 0x142C4FFE0 %s: %u piece(s) were in the ground carrier; menu +0x11B8 0x%02X -> 0x%02X", r ? "called" : "FAULT", g_menu_rel_n,
            before, MenuFlags());
    MenuRelLog("the release");
    MenuRel tmp[16];
    const unsigned left = MenuPiecesNow(tmp, 16);
    return Put(msg, cap, "world cargo 15: %u released, %u left", g_menu_rel_n, left), r && left == 0;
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
        "%u refused, %u can-move refusal(s), %u answer(s) rx, %u order key(s) gained; CARRY (r15): %s, %u sent, %u received (newest: %u piece(s), %u held for her, %s, "
        "serial %u, epoch %u, %.1f s old), %u re-check(s), %u hold(s) kept by a re-check, world epoch %u; keep (r16): %s, %u load(s), %u re-taken, %u given, %u failed, %u pending; "
        "menu ground (r16): %s, menu %s, %u read as ground, %u move(s) waited, %u went after the release, %u gave up, %u release(s) called, %u other type-12 carrier(s), "
        "%u dev op(s); DROPs waiting for his menu: %u",
        RoleName(), g_on ? "on" : g_off_why, g_peer ? "yes" : "no", g_reads, g_sent, g_local_census.n, g_rx_census, g_have_rx ? g_rx.n : 0,
        g_have_rx ? "current" : "none", g_rx_bad, live, g_props_made, g_props_failed, g_props_removed, g_place_err_max, g_props_off ? "; OFF: " : "",
        g_props_off ? g_props_off_why : "", g_table.Count(), ho, go, gr, g_table.full, g_requests, g_granted, g_refused, g_revokes, g_host_pickups,
        g_test_grant ? "on" : "off", static_cast<unsigned long long>(rx), static_cast<unsigned long long>(dropped),
        g_follow_on ? "on" : g_follow_off_why, g_follows.Count(R::FollowSt::parked), g_follows.Count(R::FollowSt::placed), g_follows.Count(R::FollowSt::hers),
        g_follows.Count(R::FollowSt::lost), g_follow_parks, g_follow_places, g_follow_releases, g_follow_fail, g_follow_err_max, g_spawn_on ? "on" : g_spawn_off_why,
        g_follows.Count(R::FollowSt::making), g_spawn_asked, g_spawn_made, g_spawn_late, g_spawn_refused, g_spawn_unmade, g_spawn_kept, g_spawn_adopted,
        g_lt_on ? (g_role == 1 ? (g_lt_guard ? "on (his pick-up refused)" : "on (no can-move refusal)") : "on") : g_lt_off_why, g_holds.Count(), g_lt_held, g_lt_far,
        g_lt_moved, g_lt_shown, g_lt_took, g_lt_not_his, g_lt_refused, g_lt_refusals.load(), g_lt_rx, g_lt_gained,
        !g_lt_on ? "off" : (g_role == 1 ? (CarryPeer() ? "her build sends it" : "her build does not send it (her census decides)")
                                        : (scene::PeerCaps3(scenerules::kCap3CargoCarry) ? "the host takes it" : "the host does not take it")),
        g_carry_sent, g_carry_rx_n, g_role == 1 ? g_carry_rx.n : g_carry_tx.n, g_role == 1 ? g_carry_rx.Count(L::kCarryHeld) : g_carry_tx.Count(L::kCarryHeld),
        (g_role == 1 ? g_carry_rx.complete : g_carry_tx.complete) ? "complete" : "not complete", g_role == 1 ? g_carry_rx.serial : g_carry_tx.serial,
        g_role == 1 ? g_carry_rx.epoch : g_carry_tx.epoch, (link::NowMsPrecise() - (g_role == 1 ? g_carry_rx_ms : g_carry_tx_ms)) / 1000.0, g_lt_rechecks, g_lt_kept,
        g_epoch.epoch, g_role == 1 ? "the guest's" : g_keep_want ? "on" : g_keep_off_why, g_keep_loads, g_keep_taken, g_keep_given, g_keep_failed, KeepPendingN(),
        g_menu_on ? "on" : g_menu_off_why, !g_menu_ctx_ok ? "unread" : MenuIsUp() ? "open" : "closed", g_menu_seen, g_menu_waits, g_menu_went, g_menu_gave_up, g_menu_released,
        g_menu_other_car, g_menu_ops, DropPendN());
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
    g_pick_newest = cfg.cargo_pick_newest;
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
    // r16 (B1, cargo_hold_keep, the guest): her held cargo taken back onto her Sam after any load of the host's save
    g_keep_want = g_role == 2 && g_lt_on && cfg.cargo_hold_keep;
    g_keep_off_why = !cfg.cargo_hold_keep ? "off (cargo_hold_keep=0)" : !g_lt_on ? "off (lost_take is off)" : "";
    if (g_keep_want) g_keep_vis_ok = CheckFollowSites();
    if (g_role == 2)
        Log("[wcargo] guest: hold keep (her held cargo taken back onto her Sam after a load of the host's save, cargo_hold_keep): %s", g_keep_want
                ? (g_keep_vis_ok ? "on (her new world's twin of the same piece re-taken, else a fresh copy; her CARRY waits for it)"
                                 : "on, WITHOUT the visibility fix (the piece's entity byte checks failed)")
                : g_keep_off_why);
    // r16 (B2, cargo_menu_ground, both games): a piece in the cargo menu's ground carrier lies on the ground for every read
    g_menu_off_why = !cfg.cargo_menu_ground ? "off (cargo_menu_ground=0)" : !g_on ? "off (world cargo off)" : "";
    g_menu_on = cfg.cargo_menu_ground && g_on;
    if (g_on) g_menu_sites_ok = CheckMenuSites();
    Log("[wcargo] %s: menu ground (a piece in the cargo menu's ground carrier lies on the ground: her menu drops are DROPs, an open menu changes nothing, "
        "cargo_menu_ground): %s%s",
        RoleName(), g_menu_on ? "on (the mod's moves of such a piece wait until the game releases it)" : g_menu_off_why,
        g_menu_sites_ok ? "; the menu's calls byte-checked (world_cargo 13-15)" : "; the menu's calls not checked (world_cargo 13-15 off)");
    InstallHoldMenu(cfg.cargo_hold_menu);  // r20 (B1): after CheckMenuSites (its detours cover one of those sites)
    // r15 (B2, cargo_drop, both games): her explicit PICK / DROP / GONE and the host's ledger (CAPS3 kCap3CargoDrop). It needs
    // lost_take (the holds) here; the host makes / moves with cargo_give's checked setter and CreateBaggage.
    g_drop_want = cfg.cargo_drop;
    g_drop_off_why = !cfg.cargo_drop ? "off (cargo_drop=0)" : !g_on ? "off (world cargo off)" : !g_lt_on ? "off (lost_take is off)" : "";
    g_drop_on = g_drop_want && g_on && g_lt_on;
    g_gone_delete = g_role == 1 && cfg.cargo_gone_delete;
    g_sandbox_lost = g_role == 1 && cfg.delivery_lost >= 2;  // r15 B3 (2); r16 B3 (3: the same GONE, his game delivers instead of the delete)
    g_lost_job = g_role == 1 && cfg.delivery_lost == 3;
    g_dlv_lost = cfg.delivery_lost;
    if (g_drop_on && g_role == 1) {
        const std::uintptr_t b = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        g_amount_ok = mem::CodeMatches(b + kMatAmountSite, kMatAmountSig);
        g_coat_ok = mem::CodeMatches(b + kCoatGetterSite, kCoatGetterSig);
        g_wasted_pred_ok = mem::CodeMatches(b + kWastedPredSite, kWastedPredSig);
        Log("[wcargo] host: cargo drop byte checks: the material amount read site 0x142D10D74 %s, the coating getter 0x142CD1F90 %s, the contents-life getter %s, the "
            "wasted-report predicate 0x142CCE950 %s (only logged: a piece made for her drop has none of its bits set by the mod)",
            g_amount_ok ? "matches" : "does NOT match (amounts not written)", g_coat_ok ? "matches" : "does NOT match (coating not written)",
            g_life_ok ? "matches" : "does NOT match", g_wasted_pred_ok ? "matches" : "does NOT match");
    } else if (g_drop_on) {
        const std::uintptr_t b = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        g_coat_ok = mem::CodeMatches(b + kCoatGetterSite, kCoatGetterSig);
        g_amount_ok = mem::CodeMatches(b + kMatAmountSite, kMatAmountSig);
    }
    Log("[wcargo] %s: cargo drop (her pick-ups / drops / losses sent explicitly, the host's 192-entry ledger, cargo_drop): %s%s", RoleName(),
        !g_drop_on ? g_drop_off_why
        : g_role == 1 ? "on (any piece she puts down, at any distance: his own piece moved there or a real one made there, her condition and amount on it; her pick-up of a "
                        "piece of his holds it; with an older guest her census decides, as before)"
                      : "on (her PICK / DROP / GONE kept until the host answers; frozen while her world is not steady)",
        g_drop_on && g_role == 1 ? (g_gone_delete ? "; her GONE (used / destroyed) deletes his held piece (cargo_gone_delete)" : "; her GONE shows his held piece again (cargo_gone_delete=0)")
                                 : "");
    // r15 (B2, cargo_story_lock, the guest): her pick-up of story cargo lying in her world refused (mule_theft's one detour)
    g_story_off_why = !cfg.cargo_story_lock ? "off (cargo_story_lock=0)" : g_role != 2 ? "the host's own" : !g_on ? "off (world cargo off)" : "";
    if (g_role == 2 && cfg.cargo_story_lock && g_on) {
        const char* why = nullptr;
        g_story_on = mtheft::ShareCanMove(&StoryPre, &why);
        if (!g_story_on) g_story_off_why = why ? why : "off (the can-move detour failed)";
    }
    if (g_role == 2)
        Log("[wcargo] guest: story lock (her pick-up of story cargo refused by her game's can-move check 0x142CD2390, cargo_story_lock): %s",
            g_story_on ? "on (the host carries story cargo; her game says no and one native line names him)" : g_story_off_why);
    // r15 (B2, guest_pack_clean, the guest): her copy of his pack deleted at her first load when her state has no stored pack
    g_pack_want = g_role == 2 && cfg.guest_pack_clean && g_on;
    g_pack_off_why = !cfg.guest_pack_clean ? "off (guest_pack_clean=0)" : g_role != 2 ? "the guest's only" : !g_on ? "off (world cargo off)" : "";
    if (g_role == 2)
        Log("[wcargo] guest: pack clean (her copy of the host's pack deleted at her first load with no stored pack, guest_pack_clean): %s",
            g_pack_want ? "on (her kit, her gear, order / story cargo and held / proxied pieces kept)" : g_pack_off_why);
    Log("[wcargo] %s: world cargo %s%s", RoleName(), g_on ? "on" : "off: ", g_on ? (g_role == 1 ? " (cargo on the ground near each Sam drawn in the other world; the host keeps the cargo table)"
                                                                                        : " (cargo on the ground near each Sam drawn in the other world; pick-ups of the host's pieces are requests to him)")
                                                                     : g_off_why);
}

bool Takes() noexcept { return g_on; }
bool DropOn() noexcept { return g_drop_on; }  // r15 (B2): scene CAPS3 kCap3CargoDrop
bool LostTakeOn() noexcept { return g_lt_on; }
bool CarryOn() noexcept { return g_lt_on; }  // r15 (B1): CARRY comes with lost_take (CAPS3 kCap3CargoCarry)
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

void NoteSandboxDelivered(std::uint32_t idx, std::uint32_t code) noexcept {
    if (g_role != 2 || !code) return;
    SandboxNote& n = g_sandbox_notes[g_sandbox_next++ % 16];
    n.idx = static_cast<std::int32_t>(idx), n.code = code, n.t = g_wc_now;
    ++g_sandbox_noted;
    Log("[wcargo] guest: her terminal delivered her piece #%u (NameCode 0x%08X) in her sandbox: its GONE says so (delivery_lost)", idx, code);
}

// ---- r16 (B3, delivery_lost=3; the host; game thread): delivery.cpp's lost job on a hold
bool LostHold(std::uint16_t sid, LostHoldView* out) noexcept {
    if (g_role != 1 || !sid) return false;
    L::Hold* h = g_holds.Find(sid);
    if (!h) return false;
    if (out) {
        *out = LostHoldView{};
        out->host_idx = h->host_idx, out->her_idx = h->her_idx, out->code = h->code, out->her_life = h->her_life, out->job = h->job;
        std::memcpy(out->at, h->at, sizeof(out->at));
    }
    return true;
}
bool LostJobPin(std::uint16_t sid, bool on) noexcept {
    L::Hold* h = g_role == 1 && sid ? g_holds.Find(sid) : nullptr;
    if (!h) return false;
    h->job = on, h->missing_ms = -1;
    return true;
}
void LtSuspendRefusal(int host_idx, bool suspend) noexcept {
    if (g_role != 1) return;
    if (!suspend) return LtPublish();  // every hold's address again (a hold that ended is not)
    const std::uintptr_t a = BagAt(host_idx);
    unsigned n = 0;
    for (unsigned j = 0; j < L::kHoldMax; ++j) {
        const std::uintptr_t x = g_lt_addr[j].load(std::memory_order_relaxed);
        if (a && x == a) g_lt_addr[j].store(0, std::memory_order_relaxed);
        else if (x) ++n;
    }
    g_lt_n.store(n, std::memory_order_relaxed);
}
unsigned LtRefusals() noexcept { return g_lt_refusals.load(); }
// r20 (B1, cargo_hold_menu; any thread): mule_theft's detour asks this before its own tests (the story lock counts and posts).
bool CanMoveMayRefuse(const void* list, const void* dst) noexcept {
    bool forced = false;
    if (HmMayRefuse(list, &forced)) return true;
    if (!forced || g_role != 2 || !g_story_on) return false;
    // the menu's action 0x84 moves under the force flag: her story cargo onto her Sam is noted (never refused there)
    std::uint8_t car = 0;
    std::uintptr_t pcs[16];
    unsigned n = 0;
    if (!mem::Rd(reinterpret_cast<std::uintptr_t>(dst), car) || !D::StoryLockRefuses(car, true) || !LtReadList(list, pcs, 16, &n)) return false;
    for (unsigned i = 0; i < n; ++i) {
        std::uintptr_t li = 0;
        std::uint8_t kc[2] = {};
        if (!pcs[i] || !mem::Rd(pcs[i] + kItem, li) || !ListItemOk(li) || !mem::Read(li + kLiCase, kc, sizeof(kc))) continue;
        if (cargorules::StoryOf(kc[0], kc[1]) == cargorules::Story::none) continue;
        std::uint32_t code = 0;
        mem::Rd(li + kLiCode, code);
        g_hm_story_code.store(code, std::memory_order_relaxed), g_hm_story_forced.fetch_add(1, std::memory_order_relaxed);
        break;
    }
    return false;
}
void LostJobCondition(int host_idx, std::uint8_t life) noexcept {
    if (g_role == 1 && life != 0xFF) ApplyDropState(host_idx, false, life, 0xFF, -1.0f, "his held piece (lost job)");
}
bool LostJobEnd(std::uint16_t sid, bool delivered, const char* why) noexcept {
    L::Hold* h = g_role == 1 && sid ? g_holds.Find(sid) : nullptr;
    if (!h) return false;
    h->job = false;
    const bool wait = !delivered && HmHold();  // r20 review fix: never shown under his cargo menu
    if (!delivered)
        LtLog("piece sid %u: his game's lost job ended without a delivery (%s): his piece #%d is shown again where it lay%s", sid, why ? why : "?", h->host_idx,
              wait ? " when his cargo menu closes" : "");
    if (wait) return h->release = true;
    LtEnd(*h, delivered ? L::Step::delivered : L::Step::show, nullptr, g_wc_now);
    return true;
}

void Tick(double now_ms) noexcept {
    g_wc_now = now_ms, g_menu_clock = now_ms;
    if (!g_on) return;
    const bool peer = scene::PeerTakesWorldCargo();
    if (peer != g_peer) {
        if (peer) Log("[wcargo] %s: %s takes BAG1 (scene CAPS kCap2WorldCargo): the census goes out", RoleName(), Partner()), g_lt_link_down_ms = -1;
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
    // r15 (B1), the guest: her world epoch counts every world-ready rising edge (not only the mod's own loads: a native retry, a
    // Knot Space return, anything that drops WorldReady for a moment); her CARRY carries it, the host re-checks her holds on it
    const bool epoch_rise = g_role == 2 && g_epoch.Step(in_world) && g_epoch.epoch > 1;
    if (in_world) HmTick(now_ms);  // r20 (B1): the cargo menu's edges, before anything reads a hold
    else if (g_hm_on) HmReset();
    if (!in_world) {
        if (g_have_rx || g_n_local) {
            ClearProps("this game left the world (loading, the title)");
            g_have_rx = false, g_n_local = 0;
        }
        if (g_role == 2 && now_ms >= g_next_tick) DropGuestTick(now_ms, false);  // r15 (B2): her reads freeze; her outbox still goes
        return;
    }
    const std::uint32_t world = coop::LocalWorldSerial();
    const bool world_changed = g_world_known && world != g_world;
    if (world_changed) {
        ClearProps("this game's world was loaded again");
        g_memo.Clear();
        g_held_order.Clear();
        g_have_sent = false;
        if (g_role == 2) FollowHerWorld();  // issue #31: her copies lie where her save has them again
        if (g_role == 1) GiveReset("his world was loaded again", true);  // issue #36: his slots are not valid any more
        if (g_role == 1) LostForget("his world was loaded again");        // round 50 (r14, lost_take): his slots are not valid any more
        if (g_role == 1) DropPendClear("his world was loaded again");     // r16 fixer: her resends (if any) are decided again
    }
    if (g_role == 2 && g_lt_on && (epoch_rise || world_changed)) {  // r15 (B1): only what her holders no longer carry is forgotten
        LostHerWorld(world_changed ? "her world was loaded again" : "her world changed (a world-ready edge without a new world serial)", world_changed);
        g_carry_tx_ms = -1e18;  // her CARRY with the new epoch goes out at once (the host's re-check)
    }
    g_world = world, g_world_known = true;
    if (now_ms >= g_next_census) {
        g_next_census = now_ms + 1000;
        CensusTick(now_ms);
    }
    if (now_ms < g_next_tick) return;
    g_next_tick = now_ms + kTickMs;
    if (peer) Drain(now_ms);
    if (g_role == 2 && scene::PeerCaps3(scenerules::kCap3CargoCarry)) g_host_carry = true;  // r16 fixer: the keep's host gate (sticky)
    else if (g_role == 2 && scene::PeerCaps3(scenerules::kCap3LostTake)) g_host_carry = false;
    LostReleaseWaits(now_ms);    // r20 review fix: holds ended under his cargo menu, shown after it (with or without the link)
    if (peer) LostTick(now_ms);  // round 50 (r14, lost_take): before the give (her drop of a held piece becomes #36's moved piece)
    if (peer) DropPendTick(now_ms);  // r16 fixer: her DROPs waiting for his cargo menu
    else if (g_role == 1) LostLinkDownTick(now_ms), LostReholdTick(now_ms);  // r15 review fix: holds kept across a link drop
    if (g_role == 2 && g_lt_on) {  // r16 (B1, cargo_hold_keep): the memo at 1 Hz, the restore after a load of his save
        static double memo_ms = 0;
        if (now_ms >= memo_ms) memo_ms = now_ms + 1000, KeepMemoTick();
        KeepRestoreTick(now_ms, true);
    }
    if (peer) CarryTick(now_ms);  // r15 (B1): the guest's CARRY (1 Hz and on change)
    if (g_role == 2 && peer) DropGuestTick(now_ms, true);  // r15 (B2, cargo_drop): her PICK / DROP / GONE and her outbox
    if (g_role == 2) StoryTick(now_ms), PackCleanTick(now_ms, true);  // r15 (B2): the story lock's line; her pack clean
    if (peer) GiveHello(now_ms), GiveTick(now_ms);  // issue #36 (cargo_give): the guest's hello; the host's real pieces for her drops
    MenuWatchTick(now_ms), OKeyTick(now_ms);           // r16 (B2): the menu's open edges, world_cargo 15 1's read-back, the order-key re-read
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
    return R::WhereOut(LiveWhereAt(idx, code));  // r20: `away` is `other` for the other files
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
    char line[2000];  // r15: the status line grew (CARRY); the log line takes 2047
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
        Log("[wcargo] status: %s", DropStatus(line, sizeof(line)));  // r15 (B2)
        Log("[wcargo] status: %s", HoldMenuStatus(line, sizeof(line)));  // r20 (B1)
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
        L::Hold after;  // r15: no hold of that NameCode now: the newest hold that ended with his piece shown again where it lay
        if (!best)
            for (unsigned k = 0; k < 4 && !best; ++k) {
                const LtShown& z = g_lt_shown_at[(g_lt_shown_next + 3 - k) % 4];
                if (!z.used || (want && z.code != want)) continue;
                after.used = true, after.host_idx = z.host_idx, after.sid = z.sid, after.code = z.code;
                std::memcpy(after.at, z.at, sizeof(after.at));
                best = &after;
            }
        if (!best) return Put(msg, cap, "world cargo 7: no piece of his is held for her (nor shown again after a hold)"), false;
        const bool held_now = best != &after;
        double dx = sam[0] - best->at[0], dy = sam[1] - best->at[1];
        double len = std::sqrt(dx * dx + dy * dy);
        if (len < 0.05) dx = 1, dy = 0, len = 1;
        const double x = best->at[0] + dx / len * away, y = best->at[1] + dy / len * away;
        double gz = 0;
        const int gr = dev::GroundUnder(x, y, best->at[2] + 2.0, best->at[2] - 5.0, &gz);
        const double tz = gr > 0 && std::isfinite(gz) ? (gz == 0 ? 0.001 : gz) : static_cast<double>(best->at[2]);
        char why[200] = {};
        const bool ok = dev::GotoFacing(x, y, tz, best->at[0] - x, best->at[1] - y, held_now ? "next to his held piece" : "next to his piece shown again", why, sizeof(why));
        Log("[wcargo] host: to his %s (slot #%d, sid %u) NameCode 0x%08X at (%.2f, %.2f, %.2f): his Sam to (%.2f, %.2f, %.2f), %.1f m from it, facing it (%s); "
            "pieces of that NameCode lying there now: %u: %s",
            held_now ? "held piece" : "piece shown again after its hold", best->host_idx, best->sid, best->code, static_cast<double>(best->at[0]), static_cast<double>(best->at[1]), static_cast<double>(best->at[2]), x, y, tz, away,
            gr > 0 ? "the ground there" : "the piece's height", CountAt(best->code, best->at), why);
        return Put(msg, cap, "world cargo 7: %s", why), ok;
    }
    if (op == 8) {  // r15 (lost_take on by default): this world's pieces of one NameCode (read only; fault-free reads), either game
        const std::uint32_t want = v[1] > 0 && v[1] <= 4294967295.0 ? static_cast<std::uint32_t>(v[1]) : 0;
        const double radius = v[2] > 0 && v[2] <= 2000 ? v[2] : 30.0;
        if (!want) return Put(msg, cap, "world cargo 8 <NameCode> [m]"), false;
        if (!coop::WorldReady(nullptr)) return Put(msg, cap, "world cargo 8: not in the world"), false;
        float sam[3] = {};
        if (!LocalSam(sam)) return Put(msg, cap, "world cargo 8: no local Sam"), false;
        const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
        if (!mgr) return Put(msg, cap, "world cargo 8: no baggage manager"), false;
        unsigned held = 0, holder_n = 0, lying = 0, beyond = 0;
        char list[700] = {};
        std::size_t at = 0;
        for (unsigned i = 0; i < kBagMax; ++i) {
            const std::uintptr_t bag = mgr + kArray + kStride * i;
            std::uint8_t use = 0, hd = 0;
            std::uintptr_t li = 0;
            std::uint32_t k = 0;
            if (!mem::Rd(bag + kUse, use) || !use || !mem::Rd(bag + kItem, li) || !ListItemOk(li) || !mem::Rd(li + kLiCode, k) || k != want) continue;
            std::uint64_t holder = 0, order = 0;
            std::uint32_t bflags = 0;
            double p[3] = {};
            float amount = -1;  // r15 (B2): a material piece's amount (+0x100)
            if (MaterialItem(li)) mem::Rd(bag + kAmount, amount);
            mem::Rd(bag + kHeld, hd);
            mem::Rd(bag + kHolder, holder);
            mem::Rd(bag + kMission, order);
            mem::Rd(bag + kBagFlags, bflags);
            const bool pos_ok = mem::Read(bag + kPos, p, sizeof(p));
            const char* kind = nullptr;
            if (hd == 1) kind = "held", ++held;
            else if (holder && !MenuGroundOf(static_cast<std::uint8_t>(hd), holder)) kind = "in a holder", ++holder_n;
            else {  // r16 (B2): a piece in the cargo menu's ground column lies on the ground (named so)
                const float pf[3] = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
                if (!pos_ok || !R::Finite3(pf) || R::Dist(pf, sam) > radius) {
                    ++beyond;
                    continue;
                }
                kind = holder ? "lying, in the cargo menu's ground column" : "lying", ++lying;
            }
            const float pf[3] = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
            if (at + 120 < sizeof(list)) {
                char am[32] = "";
                if (amount >= 0) std::snprintf(am, sizeof(am), ", amount %.1f", static_cast<double>(amount));
                const int w = std::snprintf(list + at, sizeof(list) - at, "%s#%u %s at (%.2f, %.2f, %.2f) %.1f m, order key 0x%llX%s%s%s", at ? "; " : "", i, kind, p[0], p[1], p[2],
                                            pos_ok && R::Finite3(pf) ? R::Dist(pf, sam) : -1.0, static_cast<unsigned long long>(order), am,
                                            (bflags & kBagDelivered) ? ", delivered" : "", g_role == 1 && g_holds.BySlot(static_cast<int>(i)) ? ", held for her (hidden)" : "");
                if (w > 0) at += static_cast<std::size_t>(w);
                if (at >= sizeof(list)) at = sizeof(list) - 1;  // r15: a cut entry never moves the counter past the buffer
            }
        }
        Log("[wcargo] %s: pieces of NameCode 0x%08X in this world: %u held, %u in a holder, %u lying within %.0f m of this Sam (%u lying farther): %s", RoleName(), want, held,
            holder_n, lying, radius, beyond, at ? list : "none listed");
        return Put(msg, cap, "world cargo 8: NameCode 0x%08X: %u held, %u in a holder, %u lying within %.0f m", want, held, holder_n, lying, radius), true;
    }
    if (op == 9) {  // r15 (B1)'s run: her world epoch raised without a reload (a world-ready edge that is not a load), CARRY now
        if (g_role != 2) return Put(msg, cap, "world cargo 9: the guest's world epoch (this is the host)"), false;
        if (!g_lt_on) return Put(msg, cap, "world cargo 9: lost take is %s", g_lt_off_why), false;
        if (!dev::Enabled()) return Put(msg, cap, "world cargo 9: dev tools only"), false;
        ++g_epoch.epoch;
        Log("[wcargo] guest: world cargo 9: her world epoch raised to %u without a reload (as a private room exit or a pull: a world-ready edge, no new world)",
            g_epoch.epoch);
        LostHerWorld("her world changed (world cargo 9: an edge without a reload)");
        SendCarryNow(link::NowMsPrecise(), "world cargo 9: her world epoch raised");
        return Put(msg, cap, "world cargo 9: epoch %u, CARRY %s", g_epoch.epoch, g_carry_tx.epoch == g_epoch.epoch ? "sent" : "NOT sent"), true;
    }
    if (op == 11) {  // r15 (B2)'s run: the guest's next drop of a NameCode goes as thrown (the stand-in for a real throw; dev tools)
        if (g_role != 2) return Put(msg, cap, "world cargo 11: the guest's drops (this is the host)"), false;
        if (!g_drop_on) return Put(msg, cap, "world cargo 11: cargo drop is %s", g_drop_off_why), false;
        if (!dev::Enabled()) return Put(msg, cap, "world cargo 11: dev tools only"), false;
        g_force_throw_code = v[1] > 0 && v[1] <= 4294967295.0 ? static_cast<std::uint32_t>(v[1]) : 0;
        Log("[wcargo] guest: world cargo 11: her next drop of NameCode 0x%08X goes as thrown", g_force_throw_code);
        return Put(msg, cap, "world cargo 11: next drop of 0x%08X goes as thrown", g_force_throw_code), true;
    }
    if (op == 12) {  // r15 (B2): the host's ledger / the guest's tracks and outbox in the log
        const double now = link::NowMsPrecise();
        unsigned n = 0;
        if (g_role == 1) {
            for (const D::Entry& e : g_ledger.e) {
                if (e.st == D::St::free || n >= 60) continue;
                ++n;
                Log("[wcargo] host: ledger: her piece #%u NameCode 0x%08X sid %u: %s, his slot %d, seq %u, answer type %u verdict %u why %u, %.0f s ago", e.her_idx, e.code, e.sid,
                    D::StText(e.st), e.host_idx, e.seq, e.ans_type, e.ans_verdict, e.ans_why, (now - e.t_ms) / 1000);
            }
            return Put(msg, cap, "world cargo 12: ledger %u used, %u listed", g_ledger.Used(), n), true;
        }
        for (const Track& t : g_tracks) {
            if (!t.used || n >= 60) continue;
            ++n;
            Log("[wcargo] guest: track: her piece #%u NameCode 0x%08X sid %u: %s (%s), seq %u, %s%s", t.idx, t.code, t.sid,
                t.st == TkSt::carried ? "carried" : t.st == TkSt::settling ? "settling" : "lying", L::CarryWhereText(t.where), t.seq, t.bound ? "his piece lies there" : "not bound",
                t.pending ? ", DROP waiting" : "");
        }
        return Put(msg, cap, "world cargo 12: %u tracked, %u waiting in the outbox", n, g_out.Count()), true;
    }
    if (op >= 13 && op <= 15) return MenuCommand(op, v, msg, cap);  // r16 (B2, cargo_menu_ground): the cargo menu's ground carrier (dev tools)
    if (op == 18) {  // r22's run: her loose piece of a NameCode nearest her Sam rolled away: moved m meters along x, nobody told
        if (g_role != 2) return Put(msg, cap, "world cargo 18: a piece of the guest's world (this is the host)"), false;
        if (!dev::Enabled() || dev::RealSaveRefusal()) return Put(msg, cap, "world cargo 18: dev tools and redirected saves only"), false;
        const std::uint32_t want = v[1] > 0 && v[1] <= 4294967295.0 ? static_cast<std::uint32_t>(v[1]) : 0;
        const double by = std::fabs(v[2]) >= 0.5 && std::fabs(v[2]) <= 20 ? v[2] : 5.0;
        const R::Piece* best = nullptr;
        for (unsigned i = 0; i < g_n_local; ++i)
            if (g_local[i].code == want && (!best || R::Dist(g_local[i].pos, g_sam) < R::Dist(best->pos, g_sam))) best = &g_local[i];
        if (!best) return Put(msg, cap, "world cargo 18: no piece of NameCode 0x%08X on the ground near this Sam", want), false;
        R::Piece to = *best;
        to.pos[0] = static_cast<float>(best->pos[0] + by);
        double gz = 0;
        if (dev::GroundUnder(to.pos[0], to.pos[1], best->pos[2] + 5.0, best->pos[2] - 10.0, &gz) > 0 && std::isfinite(gz)) to.pos[2] = static_cast<float>(gz + 0.2);
        const char* why = "";
        const bool ok = FollowPlace(best->idx, want, to, &why);
        Log("[wcargo] guest: world cargo 18: her loose piece #%u NameCode 0x%08X moved from (%.2f, %.2f, %.2f) to (%.2f, %.2f, %.2f) (the stand-in for a roll): %s", best->idx, want,
            static_cast<double>(best->pos[0]), static_cast<double>(best->pos[1]), static_cast<double>(best->pos[2]), static_cast<double>(to.pos[0]),
            static_cast<double>(to.pos[1]), static_cast<double>(to.pos[2]), ok ? "ok" : why);
        return Put(msg, cap, "world cargo 18: %s", ok ? "moved" : why), ok;
    }
    if (op == 17) return SnapCommand(msg, cap);  // r20 (B1): the menu's snapshot save + restore under an own key (dev tools)
    if (op == 16) {  // r16 (B1, cargo_hold_keep): the keep's status in the log (read only); r20 (B1): the menu dump, both roles
        unsigned col = 0, r2 = 0;
        const unsigned bad = MenuDump("now", &col, &r2);
        if (g_role != 2)
            return Put(msg, cap, "world cargo 16: menu %s, %u in its ground column, %u held for her, %u row(s), %u without a slot", MenuIsUp() ? "up" : "closed", col,
                       g_holds.Count(), r2, bad),
                   true;
        KeepStatus(link::NowMsPrecise());
        return Put(msg, cap, "world cargo 16: keep %s, %u pending, %u re-taken, %u given, %u failed", g_keep_want ? "on" : "off", KeepPendingN(), g_keep_taken, g_keep_given,
                   g_keep_failed),
               true;
    }
    if (op == 10) {  // r15 (B1): the newest CARRY (the host's received one, the guest's sent one) in the log
        if (!g_lt_on) return Put(msg, cap, "world cargo 10: lost take is %s", g_lt_off_why), false;
        const L::Carry& c = g_role == 1 ? g_carry_rx : g_carry_tx;
        Log("[wcargo] %s: CARRY #%u (%s): %u piece(s)%s, world serial %u, epoch %u", RoleName(), c.seq, g_role == 1 ? "her newest" : "her newest sent", c.n,
            c.complete ? ", complete" : ", not complete", c.serial, c.epoch);
        for (unsigned i = 0; i < c.n; ++i)
            Log("[wcargo] %s:   CARRY slot #%u NameCode 0x%08X sid %u %s, life %u, %s", RoleName(), c.it[i].slot, c.it[i].code, c.it[i].sid,
                L::CarryWhereText(static_cast<L::CarryWhere>(c.it[i].where)), c.it[i].life,
                (c.it[i].flags & L::kCarryHeld) ? "held for her" : (c.it[i].flags & L::kCarryProxy) ? "the hand-over's proxy" : "hers");
        return Put(msg, cap, "world cargo 10: CARRY #%u, %u piece(s), %u held for her", c.seq, c.n, c.Count(L::kCarryHeld)), true;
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
               "[NameCode] [m] next to his piece at her drop (host), 7 [NameCode] [m] next to his piece held for her, else shown again after its hold (host, lost_take), 8 <NameCode> [m] this world's pieces of a NameCode, "
               "9 her world epoch raised without a reload (guest, dev tools), 10 the newest CARRY, 11 <NameCode> her next drop of it goes as thrown (guest, dev tools), 12 the "
               "host's cargo drop ledger / the guest's tracks, 13 [NameCode] the menu put-down of the newest such piece on this Sam (dev tools), 14 [slot | NameCode] the "
               "menu-open adoption of a piece lying within 4 m (dev tools; his held piece: also the menu's take, H5), 15 [1] the menu-close release (1: the game's own close "
               "path; dev tools), 16 the cargo menu's state, ground column and rows and the held pieces (on the guest also her keep across loads, cargo_hold_keep), 17 the open cargo "
               "menu's snapshot saved and restored (dev tools)"),
           false;
}

}  // namespace st::wcargo
