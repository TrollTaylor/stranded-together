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
#include "cargo_drop_rules.hpp"
#include "cargo_strip.hpp"
#include "coop_session.hpp"
#include "dev_tools.hpp"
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
    std::uint16_t sid = 0;  // r15: the host's session id (CARRY names it)
};
LtMine g_lt_mine[L::kHoldMax];
unsigned g_lt_mine_next = 0;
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
    for (const Dead& d : g_dead)
        if (d.code == code && d.idx == idx && now < d.until) return true;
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
void DropFollowPick(int idx, std::uint32_t code, const float lay[3], double now);  // r15 (B2)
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
// r15 review fix: slot `idx` is in use with `code`, lying on his ground within kTwinM of `at` (fault-free reads only).
bool HisSameAt(int idx, std::uint32_t code, const float at[3]) {
    const std::uintptr_t bag = BagAt(idx);
    std::uint8_t use = 0, held = 0;
    std::uint64_t holder = 0;
    std::uintptr_t li = 0;
    std::uint32_t k = 0;
    double p[3];
    if (!bag || !mem::Rd(bag + kUse, use) || !use || !mem::Rd(bag + kHeld, held) || held == 1 || !mem::Rd(bag + kHolder, holder) || holder ||
        !mem::Read(bag + kPos, p, sizeof(p)) || !mem::Rd(bag + kItem, li) || !ListItemOk(li) || !mem::Rd(li + kLiCode, k) || k != code)
        return false;
    const float pf[3] = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
    return R::Finite3(pf) && R::Dist(pf, at) <= R::kTwinM;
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
// One hold ends (`step` says why); his piece shown (moved first for `move`).
bool LtEnd(L::Hold& h, L::Step step, const R::Piece* q, double now) {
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
        LtNoteShown(h);
        LtLog("piece sid %u: %s: his piece #%d shown again where it lay (%.2f, %.2f, %.2f)", h.sid,
              step != L::Step::show ? "the hold ends"
              : CarryPeer()         ? "her CARRY no longer lists her copy (delivered or deleted in her sandbox) or his piece is not readable"
                                    : "her copy left her Sam (delivered, stored, or her census lost it) or his piece is not readable",
              h.host_idx,
              static_cast<double>(h.at[0]), static_cast<double>(h.at[1]), static_cast<double>(h.at[2]));
    }
    LtSend(L::Picked::released, h.her_idx, h.sid, h.code);
    h = L::Hold{};
    LtPublish();
    return moved;
}
void LostReholdTick(double now);  // r15 review fix
L::Hold* HoldOfHer(std::uint16_t her_idx, std::uint32_t code, std::uint16_t sid);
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
        const L::Step st = L::StepOf(h, her, his, now, DropPeer() ? L::kDropGraceMs : L::kGoneGraceMs);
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
    for (L::Hold& h : g_holds.h) {
        if (!h.used || !h.recheck) continue;
        const int i = L::RecheckMatch(c, h.her_idx, h.code, used);
        if (i >= 0) {
            if (c.it[i].slot != h.her_idx)
                LtLog("piece sid %u: her copy is her slot #%u now (was #%u): the hold follows it", h.sid, c.it[i].slot, h.her_idx);
            h.recheck = false, h.her_idx = c.it[i].slot, h.missing_ms = -1;
            ++kept;
            continue;
        }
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
    if (now - g_lt_link_down_ms >= kLinkKeepMs) {
        g_lt_link_down_ms = -1;
        LostReleaseAll("the link stayed down for 5 minutes");
        return;
    }
    for (L::Hold& h : g_holds.h)
        if (h.used && now >= h.hide_ms) h.hide_ms = now + L::kHideEveryMs, LtVisible(h.host_idx, false);
}
// r15 (B1), the guest: her world changed (a world-ready rising edge: a reload, a native retry, a Knot Space return, but also the
// private room, a pull: world_cargo 9 stands in for those). Only the remembered held pick-ups (guest_state's pack filter, the
// held flag in her CARRY) whose piece her holders no longer carry are forgotten; a piece she still carries stays hers, and the
// host keeps its hold (his re-check: her first CARRY after the change). The 5 s order-key re-reads and her ground
// pieces' order keys of slots that no longer hold that piece go too (a stale slot could match an unrelated piece).
bool HerCarries(int idx, std::uint32_t code);
void SendCarryNow(double now, const char* why);
void LostHerWorld(const char* why) {
    unsigned n = 0, kept = 0;
    for (LtMine& m : g_lt_mine) {
        if (m.idx < 0) continue;
        if (HerCarries(m.idx, m.code)) ++kept;
        else ++n, m = LtMine{};
    }
    for (LtOrder& o : g_lt_due)
        if (o.used && !HerCarries(o.idx, o.code)) o = LtOrder{};
    for (LtOrder& o : g_lt_ground)
        if (o.used && !HerRead(o.idx, o.code).known) o = LtOrder{};
    if (n || kept)
        LtLog("%s (world epoch %u): %u remembered held pick-up(s) forgotten here (her holders no longer carry them: the host shows his pieces again where they lay), "
              "%u kept (she still carries them: the host keeps their holds)",
              why, g_epoch.epoch, n, kept);
}
// The guest: the host's answer to her pick-up. Her piece's order key now and before (the census' read); re-read in 5 s.
void DropOnPicked(const L::PickedMsg& m);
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
        if (m.verdict == L::Picked::released)  // r15: the hold ended: not hers to leave out of her saved pack any more
            for (LtMine& x : g_lt_mine)
                if (x.idx == static_cast<int>(m.her_idx) && x.code == m.code) x = LtMine{}, ++forgot;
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
        *slot = LtMine{static_cast<int>(m.her_idx), m.code, m.sid};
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
    bool Ground() const { return !holder && held != 1; }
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
bool HoldPiece(int idx, std::uint16_t sid, std::uint16_t her_idx, std::uint32_t code, bool far_find, double now) {
    if (R::Give* g = g_give_on ? g_gives.ByHost(idx, code) : nullptr) {
        if (g->made) return false;
        R::GiveEnd(*g, now);
        LtLog("piece sid %u: the give of his moved piece #%d ends (she took her piece back): the hold takes over", sid, idx);
    }
    L::Hold* h = g_holds.New();
    if (!h) return false;
    *h = L::Hold{};
    h->used = true, h->sid = sid, h->host_idx = idx, h->her_idx = her_idx, h->code = code, h->since_ms = now, h->hide_ms = now + L::kHideEveryMs;
    BagInfo b;
    if (ReadBag(idx, b)) std::memcpy(h->at, b.pos, sizeof(h->at));
    LtVisible(idx, false);
    if (R::Entry* x = sid ? g_table.Find(sid) : nullptr) x->owner = R::Owner::guest, x->owner_req = 0;
    LtPublish();
    ++g_lt_held;
    if (far_find) ++g_lt_far;
    LtLog("her pick-up of piece sid %u (NameCode 0x%08X, her slot #%u): HIS piece #%d at (%.2f, %.2f, %.2f)%s HELD for her: hidden where it lies, owner the guest, "
          "nothing deleted%s (his piece's order key 0x%llX; case %u, contents %u; %u held now; her PICK)",
          sid, code, her_idx, idx, static_cast<double>(h->at[0]), static_cast<double>(h->at[1]), static_cast<double>(h->at[2]),
          far_find ? " (outside his census: found by the far search)" : "", g_lt_guard ? "; his pick-up of it is refused" : "", static_cast<unsigned long long>(b.order), b.kase,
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
        if (g->made && g->st == R::GiveSt::lying && LiveWhereAt(idx, p.code) == R::Where::ground) in.made_untouched = true;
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
    if (idx >= 0 && !sid)
        for (const R::Entry& x : g_table.e)
            if (x.used && x.code == p.code && x.idx[R::kHostW] == idx) sid = x.sid;
    if (idx >= 0 && !sid)  // his piece outside his census: her census' entry for her piece names it
        for (const R::Entry& x : g_table.e)
            if (x.used && x.code == p.code && x.idx[R::kGuestW] == static_cast<int>(p.her_idx) && x.idx[R::kHostW] < 0) sid = x.sid;
    BagInfo hb;
    const bool hrd = idx >= 0 && ReadBag(idx, hb) && hb.code == p.code;
    in.found = idx >= 0 && hrd;
    if (in.found && in.his == R::Where::unknown) in.his = LiveWhereAt(idx, p.code);
    in.held_other = in.found && !same && g_holds.BySlot(idx) != nullptr;
    in.story = cargorules::StoryOf(hrd ? hb.kase : p.kase, hrd ? hb.contents : p.contents) != cargorules::Story::none;
    in.order = hrd && hb.order != 0 && !in.made_untouched;
    in.full = e == nullptr;
    const D::PickDo d = D::PickDecide(in);
    std::uint8_t why = 0;
    switch (d) {
        case D::PickDo::hold:
            if (same || HoldPiece(idx, sid, p.her_idx, p.code, far_find, now)) {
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
    in.lying_for_slot = g && g->st == R::GiveSt::lying && g->host_idx >= 0 && LiveWhereAt(g->host_idx, m.code) == R::Where::ground;
    const R::Entry* x = (m.flags & D::kDropBound) ? g_table.Find(m.sid) : nullptr;
    const int xidx = x && x->code == m.code ? x->idx[R::kHostW] : -1;
    in.bound = xidx >= 0 && !GiveSlotTaken(xidx) && !g_holds.BySlot(xidx);
    if (in.bound) in.his = LiveWhereAt(xidx, m.code);
    in.her_order = !(m.flags & D::kDropBound) && cargorules::OrderIdOf(m.order) != 0;
    in.full = e == nullptr;
    in.can_make = g_give_on && mem::Q(B(kMgrGlobal)) != 0;
    D::DropWhy why = D::DropWhy::none;
    const D::DropDo d = D::DropDecide(in, &why);
    const double dist = g_have_sam ? R::Dist(m.pos, g_sam) : -1;
    char head[240];
    std::snprintf(head, sizeof(head), "her DROP #%u (%s) of her piece #%u NameCode 0x%08X sid %u at (%.2f, %.2f, %.2f), %.1f m from his Sam", m.id, D::HowText(m.how), m.her_idx,
                  m.code, m.sid, static_cast<double>(m.pos[0]), static_cast<double>(m.pos[1]), static_cast<double>(m.pos[2]), dist);
    R::Piece q = PieceOfDrop(m);
    D::Dropped v = D::Dropped::refused;
    int his_idx = -1;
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
        case D::DropDo::refuse: break;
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
void OnGoneMsg(const D::GoneMsg& m, double now) {
    ++g_dr_rx_gone;
    L::Hold* h = HoldOfHer(m.her_idx, m.code, m.sid);
    BagInfo b;
    const bool rd = h && ReadBag(h->host_idx, b) && b.code == m.code;
    const D::GoneDo d = D::GoneDecide(m.reason, h != nullptr, g_gone_delete, rd && (b.f204 & kBagOnline), g_sandbox_lost);
    D::DropWhy why = D::DropWhy::gone_kept;
    switch (d) {
        case D::GoneDo::nothing:
            ++g_dr_gone_nothing;
            DrLog("her GONE #%u (her piece #%u NameCode 0x%08X sid %u: %s): %s", m.id, m.her_idx, m.code, m.sid, D::GoneText(m.reason),
                  h ? "his own paths take care of his piece" : "no piece of his is held for it");
            break;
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
                DrLog("her GONE #%u (her piece #%u NameCode 0x%08X: %s): his held piece #%d DELETED from his world (DeleteBaggage; the host pays)", m.id, m.her_idx, m.code,
                      D::GoneText(m.reason), idx);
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
            SendPick(t, lay, now);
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
        if (!mem::Rd(pcs[i] + kHolder, holder) || holder || !mem::Rd(pcs[i] + kHeld, held) || held == 1) continue;  // not lying on her ground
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
            "%u stale; %u condition(s), %u amount(s) set; %u failed; amount writes %s, coating %s, the wasted-report predicate %s; gone_delete %s",
            g_drop_on ? "on" : g_drop_off_why, DropPeer() ? "sends PICK / DROP / GONE" : "does not (her census decides, as before)", g_ledger.Used(),
            g_ledger.Count(D::St::held), g_ledger.Count(D::St::hers), g_ledger.Count(D::St::made), g_ledger.Count(D::St::h_ground), g_ledger.evicted, g_ledger.full,
            g_dr_rx_pick, g_dr_held, g_dr_first, g_dr_hers, g_dr_unmade, g_dr_claim, g_dr_pick_refused, g_dr_rx_drop, g_dr_moved, g_dr_made, g_dr_again, g_dr_drop_refused,
            g_dr_rx_gone, g_dr_gone_shown, g_dr_gone_deleted, g_dr_gone_nothing, g_dr_dups, g_dr_stale, g_dr_conds, g_dr_amounts, g_dr_fail,
            g_amount_ok ? "byte-checked" : "OFF", g_coat_ok ? "byte-checked" : "OFF", g_wasted_pred_ok ? "byte-checked" : "does NOT match", g_gone_delete ? "on" : "off");
    else
        Put(out, cap,
            "cargo_drop: %s (the host %s); %s; %u tracked; PICK %u, DROP %u (%u re-settled), GONE %u; %u sent, %u answered, %u waiting, %u dropped (too old), %u overflow; "
            "%u his first (%u deleted); %u freeze(s); story lock %s (%u refusal(s), %u line(s)); pack clean %s (%u deleted, %u kept, %u failed)",
            g_drop_on ? "on" : g_drop_off_why, scene::PeerCaps3(scenerules::kCap3CargoDrop) ? "takes it" : "does not take it",
            g_drop_steady ? "her world steady" : "frozen (her world not steady)", TracksUsed(), g_dg_pick, g_dg_drop, g_dg_resettle, g_dg_gone, g_dg_sent, g_dg_answers,
            g_out.Count(), g_out.dropped, g_out.overflow, g_dg_first, g_dg_first_deleted, g_dg_freezes, g_story_on ? "on" : g_story_off_why, g_story_refusals.load(),
            g_story_lines, !g_pack_want ? g_pack_off_why : g_pack_done ? (g_pack_deleted || g_pack_kept ? "done" : g_pack_off_why) : "waiting", g_pack_deleted, g_pack_kept,
            g_pack_failed);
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
                OnGoneMsg(m, now);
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
        "serial %u, epoch %u, %.1f s old), %u re-check(s), %u hold(s) kept by a re-check, world epoch %u",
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
        g_epoch.epoch);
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
    // r15 (B2, cargo_drop, both games): her explicit PICK / DROP / GONE and the host's ledger (CAPS3 kCap3CargoDrop). It needs
    // lost_take (the holds) here; the host makes / moves with cargo_give's checked setter and CreateBaggage.
    g_drop_want = cfg.cargo_drop;
    g_drop_off_why = !cfg.cargo_drop ? "off (cargo_drop=0)" : !g_on ? "off (world cargo off)" : !g_lt_on ? "off (lost_take is off)" : "";
    g_drop_on = g_drop_want && g_on && g_lt_on;
    g_gone_delete = g_role == 1 && cfg.cargo_gone_delete;
    g_sandbox_lost = g_role == 1 && cfg.delivery_lost == 2;  // r15 B3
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

void Tick(double now_ms) noexcept {
    g_wc_now = now_ms;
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
        g_have_sent = false;
        if (g_role == 2) FollowHerWorld();  // issue #31: her copies lie where her save has them again
        if (g_role == 1) GiveReset("his world was loaded again", true);  // issue #36: his slots are not valid any more
        if (g_role == 1) LostForget("his world was loaded again");        // round 50 (r14, lost_take): his slots are not valid any more
    }
    if (g_role == 2 && g_lt_on && (epoch_rise || world_changed)) {  // r15 (B1): only what her holders no longer carry is forgotten
        LostHerWorld(world_changed ? "her world was loaded again" : "her world changed (a world-ready edge without a new world serial)");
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
    if (peer) LostTick(now_ms);  // round 50 (r14, lost_take): before the give (her drop of a held piece becomes #36's moved piece)
    else if (g_role == 1) LostLinkDownTick(now_ms), LostReholdTick(now_ms);  // r15 review fix: holds kept across a link drop
    if (peer) CarryTick(now_ms);  // r15 (B1): the guest's CARRY (1 Hz and on change)
    if (g_role == 2 && peer) DropGuestTick(now_ms, true);  // r15 (B2, cargo_drop): her PICK / DROP / GONE and her outbox
    if (g_role == 2) StoryTick(now_ms), PackCleanTick(now_ms, true);  // r15 (B2): the story lock's line; her pack clean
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
            else if (holder) kind = "in a holder", ++holder_n;
            else {
                const float pf[3] = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
                if (!pos_ok || !R::Finite3(pf) || R::Dist(pf, sam) > radius) {
                    ++beyond;
                    continue;
                }
                kind = "lying", ++lying;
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
               "host's cargo drop ledger / the guest's tracks"),
           false;
}

}  // namespace st::wcargo
