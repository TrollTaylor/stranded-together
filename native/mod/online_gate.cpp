// The online gate (online_gate.hpp; docs/world-sync.md "The online gate").
#include "online_gate.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "config.hpp"
#include "like_relay.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "world_rules.hpp"

namespace st::gate {
namespace {
namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

constexpr std::uintptr_t kRegisterNew = 0x143485040;
constexpr std::uintptr_t kDrain = 0x143482F30;
constexpr std::uintptr_t kTelemetry = 0x143484AC0;
constexpr std::uintptr_t kUpload = 0x142CB5BC0;
constexpr std::uintptr_t kOtgcCtor = 0x141B91D30;
// W2: the likes manager's sendLike sender (the only builder of the "urn:otgc_send_like" request: it calls the SendLike
// descriptor 0x1432B4590 and the OTGC ctor). Likes queue up from AddOwn on others' structures (0x142C9DDB0) and from
// driving on highways (HighwaysSendLikeProcessInterval): run 20261121-164550-two-games-ride-truck, the guest's game built
// two of them while riding the truck on the highway.
constexpr std::uintptr_t kLikeSend = 0x142E14820;
// W3 (round 7): the road online manager's create-road request (0x1434A13E0, its only caller 0x142E80BC1). It stores the
// road and sets the request flag +0x3090; the manager's update (0x1434A2B10) leaves state 0 for 1 on that flag, builds
// "urn:otgc_create_road" (descriptors 0x1432AA770 / 0x1432AA640, the OTGC ctor) and in state 2 sends
// "urn:otgc_road_upload". Entering the private room from the field calls it: run 20261122-171636-pr-self-off (hidden,
// game_server_writes 1) and the user's world-sync guest (round 7). The caller ignores the result (void).
constexpr std::uintptr_t kRoadRequest = 0x1434A13E0;
// M1 (round 36): every OTGC request goes out through a request task (a holder object of each owner: the likes manager's
// +0x13F8, the road manager's +0x3190 / +0x3248, ...) and the task send 0x1432B3CC0 (55 callers; task in rcx). The task
// holds the request built by the OTGC ctor at +0x38 (request vtable 0x143BC7CB8, its name string at request+8) and an
// optional LOCAL responder at +0x50. With a responder the send never touches the network: it calls responder vt+8
// (responder, &response, request, rdx) and, when the response stays null, runs the game's own failure path
// (0x1432B3E0A: task vt+0x20(task, 0), error +0x48 = 0xC739, done byte +0x30 = 1). Each owner's state machine then takes
// its error branch, exactly as for a failed network request (road manager 0x1434A2B10 case 4: done +0x30, error +0x48).
// Without a responder it arms the timeouts and calls the generic send 0x141B91050 (client, request, task), which is also
// the retry path's (0x1432B3EF0) and 24 other non-OTGC senders' (telemetry, auth, ...).
// The gate drops a write at the task send by lending the task a responder that answers nothing (FakeRespond) for that
// one call: the game fails the request locally. The generic send is a backstop: an OTGC write reaching it outside the
// task send (a path we do not know) is dropped there and logged "other send path" (its task then never completes).
constexpr std::uintptr_t kTaskSend = 0x1432B3CC0;
constexpr std::uintptr_t kHttpSend = 0x141B91050;
constexpr std::uintptr_t kReqVtable = 0x143BC7CB8;
constexpr std::uintptr_t kTaskRequest = 0x38, kTaskResponder = 0x50;
constexpr std::uintptr_t kSvcVtable = 0x143EDECC8;
constexpr std::uintptr_t kMgrGlobal = 0x147BF4960;  // DSConstructionPointManager*
constexpr std::uintptr_t kPool = 0x80, kSlot = 0x710;
constexpr unsigned kSlots = 3140;

// GitHub #32, the net probe (read only): the game's own "connecting" HUD icon (wrules::NetSample). The HUD manager
// [0x147C00128] (getter 0x1430125A0) holds the SaveLoadIconHUD state at +0xC8 (vtable 0x143E573E0, mask +0x20; bit 0
// LOADING, 1 SAVING, 2 NETWORK_CONNECTING = EDSUISaveLoadIconType 0/1/2). Its writer 0x1430AC3E0 (called each frame by the
// HUD manager's update 0x14300F640) sets bit 2 from DSNetLoginManager [0x147C16740] +0x309 (0x14346F670) and from the
// online-inventory counter **([0x147C0AFF8]+0x58) (0x14347BFD0) with the construction manager's facility slots
// [0x147BF4960]+0x56A6A0 (0x142C52FE0); the login state is +0x38 (0x14346F680, 7 = logged in).
constexpr std::uintptr_t kHudMgr = 0x147C00128, kHudIconState = 0xC8, kIconStateVt = 0x143E573E0, kIconMask = 0x20;
constexpr std::uintptr_t kLoginMgr = 0x147C16740, kLoginState = 0x38, kLoginBusy = 0x309;
constexpr std::uintptr_t kInvMgr = 0x147C0AFF8, kInvPending = 0x58;
constexpr std::uintptr_t kFacilitySlots = 0x56A6A0, kFacilitySlot = 0x18;
constexpr unsigned kFacilitySlotCount = 11;

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kRegisterNew, "48 89 74 24 18 57 48 83 EC 20 48 8B 02 48 8B F1 48 8B CA 48 8B FA FF 10 48 8D 4E 38", "online RegisterNew"},
    {kDrain,       "40 53 48 83 EC 50 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 30 48 89 7C 24 48", "online removal drain"},
    {kTelemetry,   "40 53 55 56 57 41 56 48 83 EC 40 48 8B AC 24 90 00 00 00", "online telemetry"},
    {kUpload,      "40 55 57 41 55 48 8D 6C 24 C0 48 81 EC 40 01 00 00", "materials upload"},
    {0x142CB5C10,  "48 81 C2 B8 00 00 00", "materials upload: the server id +0xB8"},
    {kOtgcCtor,    "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 41 56 48 83 EC 20 48 8D 05 ?? ?? ?? ?? 48 8B F1 48 89 01", "OTGC request ctor"},
    {0x142CAC843,  "80 BA AB 00 00 00 00", "createObject: offline gate 1 (cp+0xAB bit 7)"},
    {0x142CADA35,  "80 BA AB 00 00 00 00", "createObject: offline gate 2 (cp+0xAB bit 7)"},
    {kLikeSend,    "4C 8B DC 55 41 54 41 57 49 8D AB 48 FF FF FF 48 81 EC A0 01 00 00 48 8B", "likes: the sendLike sender"},
    {0x142E14BC9,  "E8 ?? ?? ?? ??", "likes: the SendLike descriptor call"},
    {0x142E14C04,  "E8 ?? ?? ?? ??", "likes: the OTGC ctor call"},
    {kRoadRequest, "40 56 48 83 EC 30 8B 81 38 30 00 00 48 8B F1 FF C8 83 F8 02 0F 86", "roads: the create-road request"},
    {0x1434A1527,  "C6 86 90 30 00 00 01", "roads: the request flag +0x3090"},
    {0x1434A2C10,  "41 80 BE 90 30 00 00 00 74 1A 41 BF 01 00 00 00", "roads: the update's state 0 -> 1 on +0x3090"},
    {0x142E80BC1,  "E8 ?? ?? ?? ??", "roads: the create-road request's caller"},
    {kTaskSend,    "48 89 5C 24 20 55 56 57 48 8D 6C 24 B9 48 81 EC C0 00 00 00", "OTGC task send"},
    {0x1432B3CE2,  "48 8B F9 48 8B 49 50 48 85 C9 0F 84", "OTGC task send: the local responder +0x50"},
    {0x1432B3CFA,  "4C 8B 47 38", "OTGC task send: the request +0x38"},
    {0x1432B3E0A,  "48 8B 07 33 D2 48 8B CF FF 50 20 BE 39 C7 00 00 89 77 48 48 8B 4D B7 C6 47 30 01", "OTGC task send: the local failure (0xC739, done +0x30)"},
    {kHttpSend,    "48 83 EC 28 E8 ?? ?? ?? ?? 48 85 C0 74 12 48 8B 48 18 48 8B 10 4C 8B 01 48 83 C4 28 49 FF 60 18", "generic request send"},
};
// GitHub #32: the net probe's sites (checked at Install when net_probe=1; a miss turns only the probe off)
constexpr Site kProbeSites[] = {
    {0x1430AC3E0, "40 53 48 83 EC 20 48 8B D9 48 8B 0D ?? ?? ?? ?? 48 85 C9 74 14 80 79 4A", "HUD icon writer"},
    {0x1430AC433, "48 83 3D ?? ?? ?? ?? 00 74 7D", "HUD icon writer: the login manager test"},
    {0x1430AC466, "48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0 74 05 40 84 FF 74 27 48 8B 05 ?? ?? ?? ?? 33 D2 48 8B 48 58 E8 ?? ?? ?? ?? 84 C0 74 20 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 74 0F 83 4B 20 04", "HUD icon writer: the connecting rule (bit 2)"},
    {0x14346F670, "0F B6 81 09 03 00 00 C3", "login manager: the attempt flag +0x309"},
    {0x14346F680, "80 79 38 07 0F 94 C0 C3", "login manager: logged in (+0x38 == 7)"},
    {0x14347BFD0, "48 8B 01 83 38 00 7E 03 B0 01 C3", "online inventory: the pending counter"},
    {0x142C52FE0, "45 33 D2 48 8D 81 A0 A6 56 00", "construction manager: the facility slots +0x56A6A0"},
    {0x1430A7BA0, "48 83 EC 28 E8 ?? ?? ?? ?? 48 8B 80 C8 00 00 00 48 83 C4 28 C3", "HUD manager: the SaveLoadIconHUD state +0xC8"},
    {0x1430A1477, "48 8D 05 ?? ?? ?? ?? C7 43 20 00 00 00 00 48 89 03", "SaveLoadIconHUD state: its vtable and mask +0x20"},
    {0x1430AC55C, "49 8B 85 80 00 00 00 40 0F B6 D5 8B 48 20 0F A3 D1", "SaveLoadIcon logic: the mask's bit test"},
    {0x1430125B9, "48 8B 05 ?? ?? ?? ?? 48 85 C0", "HUD manager getter: its global"},
    {0x14346F782, "83 79 08 02 48 8B D9 0F 85", "login manager update: the task state +8 (2 = running)"},
};
// Round 12 (GitHub #32, the cause; wrules::TicketCheck): the Steam login manager (FUN_143471680, 0x778 bytes, vtable
// 0x143EDE370) registers its GetAuthSessionTicketResponse_t callback (SteamAPI_RegisterCallback(mgr+0x338, 0xA3), callback
// vtable 0x143EDE350, Run = slot 1). Its state 1 (vt+0x50, 0x143471590) sets the login state 2 and stores the handle of
// its GetAuthSessionTicket at +0x764; the handler (rcx = mgr+0x338, rdx = the answer {u32 handle, i32 result}) sets 3 on
// any answer with result 1, then the state 3 step (0x14346FCF0) sends the login. Checked at Install when
// login_ticket_guard=1; a miss turns only the guard off.
constexpr std::uintptr_t kTicketRun = 0x1434714A0, kTicketCbOff = 0x338, kTicketOwn = 0x764;
constexpr std::uintptr_t kSteamLoginVt = 0x143EDE370, kTicketCbVt = 0x143EDE350, kLoginTicketAsk = 0x143471590;
constexpr Site kTicketSites[] = {
    {kTicketRun,  "40 53 48 83 EC 20 83 7A 04 01 48 8D 99 C8 FC FF FF 0F 85", "Steam login: the ticket answer's handler (result 1, mgr = rcx - 0x338)"},
    {0x143471534, "C6 43 38 03", "Steam login: the handler's login state 3"},
    {0x1434715D4, "C6 46 38 02", "Steam login: the ticket request's login state 2"},
    {0x14347161A, "89 86 64 07 00 00", "Steam login: the request's ticket handle +0x764"},
    {0x14346F680, "80 79 38 07 0F 94 C0 C3", "login manager: logged in (+0x38 == 7)"},
};
struct Rip {
    std::uintptr_t insn;
    unsigned off, len;
    std::uintptr_t want;
    const char* name;
};
constexpr Rip kProbeRips[] = {
    {0x1430AC433, 3, 8, kLoginMgr, "the icon writer's login manager test"},
    {0x1430AC466, 3, 7, kLoginMgr, "the icon writer's login manager"},
    {0x1430AC46D, 1, 5, 0x14346F670, "the icon writer's attempt-flag call"},
    {0x1430AC47B, 3, 7, kInvMgr, "the icon writer's online-inventory manager"},
    {0x1430AC488, 1, 5, 0x14347BFD0, "the icon writer's pending-counter call"},
    {0x1430AC491, 3, 7, kMgrGlobal, "the icon writer's construction manager"},
    {0x1430AC498, 1, 5, 0x142C52FE0, "the icon writer's facility-slot call"},
    {0x1430A7BA4, 1, 5, 0x1430125A0, "the icon state accessor's getter call"},
    {0x1430125B9, 3, 7, kHudMgr, "the HUD manager global"},
    {0x1430A1477, 3, 7, kIconStateVt, "the SaveLoadIconHUD state's vtable"},
};
// clang-format on

std::atomic<bool> g_ok{false};
std::atomic<bool> g_sync_on{false};
bool g_automation = false;
// round 5: set at Install for a world-sync guest and never cleared: a stop of world sync (a fault, the co-op session
// ending) must not reopen her game to the server (her world is still a copy of the host's save)
bool g_guest_locked = false;
bool g_test_late = false;  // gate_test_late=1 in a hidden run: the create-road request reaches the late drop
int g_role = 0;
char g_off[160] = "not installed";
thread_local int t_mirroring = 0;
std::atomic<std::uint32_t> c_mirror_leak{0};  // GitHub #32: a non-zero flag found by ResetMirroring
bool g_host_vanilla = false;                   // gate_host_vanilla=1 (GitHub #32)

// GitHub #32: the net probe
bool g_probe_on = false;
char g_probe_off[160] = "net_probe=0";
double g_probe_next = 0;
int g_probe_login = -2;  // the last login state logged (-2: none yet)
wrules::NetSample g_probe_last;
wrules::NetIconWatch g_icon;

// round 12 (GitHub #32): the login ticket guard
bool g_ticket_on = false;
char g_ticket_off[160] = "login_ticket_guard=0";
std::atomic<std::uint32_t> c_ticket_pass{0}, c_ticket_drop{0};
using FnTicket = void (*)(std::uintptr_t, const void*);
FnTicket o_ticket = nullptr;

thread_local int t_in_send = 0;  // inside H_send's pass-through (the generic send below it is the same request)

std::atomic<std::uint32_t> c_reg{0}, c_drain{0}, c_tel{0}, c_up{0}, c_reg_pass{0}, c_drain_pass{0}, c_tel_pass{0}, c_up_pass{0}, c_otgc{0}, c_otgc_w{0},
    c_like{0}, c_like_pass{0}, c_road{0}, c_road_pass{0}, c_w_drop{0}, c_w_sent{0}, c_w_other{0}, c_would{0};

// the mod's construction points, host: the pool address AND the structure's id (cp+0x30). A pool slot is reused for a
// later structure (the host's own vanilla build): the id tells them apart (round 5).
SRWLOCK g_mod_lock = SRWLOCK_INIT;
constexpr unsigned kModCap = 512;
struct ModCp {
    std::uintptr_t cp;
    std::int32_t id;
};
ModCp g_mod[kModCap];
unsigned g_mod_n = 0;

// OTGC names seen (logged once each)
SRWLOCK g_name_lock = SRWLOCK_INIT;
constexpr unsigned kNameCap = 96;
char g_names[kNameCap][48];
unsigned g_name_n = 0;

using FnReg = void (*)(std::uintptr_t, std::uintptr_t);
using FnDrain = void (*)(std::uintptr_t, std::uintptr_t);
using FnTel = void (*)(std::uintptr_t, std::uintptr_t, std::uint8_t, std::uintptr_t, std::uintptr_t);
using FnUp = std::uint64_t (*)(std::uintptr_t, std::uintptr_t);
using FnOtgc = std::uintptr_t (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t);
using FnLike = void (*)(std::uintptr_t, const void*);
FnLike o_like = nullptr;
// 12 integer arguments (the caller converts its floats with vcvttss2si): passed through as they are
using FnRoad = void (*)(std::uintptr_t, std::uintptr_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t,
                        std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t);
FnRoad o_road = nullptr;
FnReg o_reg = nullptr;
FnDrain o_drain = nullptr;
FnTel o_tel = nullptr;
FnUp o_up = nullptr;
FnOtgc o_otgc = nullptr;
using FnSend = void (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t);
FnSend o_send = nullptr;
using FnHttp = void (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t);
FnHttp o_http = nullptr;

// The responder lent to a task whose write is dropped: vt+8 (responder, &response, request, rdx) leaves the response null
// (the caller zeroed it), so the task send takes the game's own local failure path. Every other slot answers 0.
std::uintptr_t FakeRespond(std::uintptr_t, std::uintptr_t* out, std::uintptr_t, std::uintptr_t) {
    if (out) *out = 0;
    return 0;
}
std::uintptr_t FakeNoop(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t) { return 0; }
void* g_fake_vt[8] = {};
struct FakeResponder {
    void* const* vt;
};
FakeResponder g_fake{g_fake_vt};

// names logged once each (dropped / would send / sent writes; "read" requests keep g_names)
SRWLOCK g_wname_lock = SRWLOCK_INIT;
constexpr unsigned kWNameCap = 64;
char g_wnames[kWNameCap][52];
unsigned g_wname_n = 0;
bool FirstWrite(const char* tag, const char* name) noexcept {
    char key[52];
    std::snprintf(key, sizeof(key), "%c%s", tag[0], name);
    bool seen = false;
    AcquireSRWLockExclusive(&g_wname_lock);
    for (unsigned i = 0; i < g_wname_n && !seen; ++i) seen = std::strcmp(g_wnames[i], key) == 0;
    if (!seen && g_wname_n < kWNameCap) std::snprintf(g_wnames[g_wname_n++], sizeof(g_wnames[0]), "%s", key);
    ReleaseSRWLockExclusive(&g_wname_lock);
    return !seen;
}

// A Decima string (chars, its length at -8) into `name` (printable ASCII); false when unreadable.
bool ReadDecimaString(std::uintptr_t s, char* name, std::size_t cap) noexcept {
    name[0] = 0;
    std::int32_t len = 0;
    if (!s || !mem::Rd(s - 8, len) || len <= 0) return false;
    const std::size_t n = static_cast<std::size_t>(len) < cap - 1 ? static_cast<std::size_t>(len) : cap - 1;
    if (!mem::Read(s, name, n)) {
        name[0] = 0;
        return false;
    }
    name[n] = 0;
    for (std::size_t i = 0; i < n; ++i)
        if (static_cast<unsigned char>(name[i]) < 0x20 || static_cast<unsigned char>(name[i]) > 0x7E) name[i] = '?';
    return true;
}
// The name of an OTGC request object (vtable 0x143BC7CB8, name at +8); false for anything else.
bool OtgcRequestName(std::uintptr_t req, char* name, std::size_t cap) noexcept {
    name[0] = 0;
    if (!req || mem::Q(req) != A(kReqVtable)) return false;
    return ReadDecimaString(mem::Q(req + 8), name, cap);
}
wrules::OtgcIn OtgcState() noexcept {
    wrules::OtgcIn o;
    o.role = g_role;
    o.automation = g_automation;
    o.guest_locked = g_guest_locked;
    return o;
}

bool InPool(std::uintptr_t cp) noexcept {
    const std::uintptr_t mgr = mem::Q(A(kMgrGlobal));
    if (!mgr || cp < mgr + kPool) return false;
    const std::uintptr_t off = cp - (mgr + kPool);
    return off < kSlots * kSlot && off % kSlot == 0;
}
bool IsMod(std::uintptr_t cp) noexcept {
    std::int32_t id = 0;
    if (!mem::Rd(cp + 0x30, id)) return false;
    bool hit = false;
    AcquireSRWLockShared(&g_mod_lock);
    for (unsigned i = 0; i < g_mod_n && !hit; ++i) hit = g_mod[i].cp == cp && g_mod[i].id == id;
    ReleaseSRWLockShared(&g_mod_lock);
    return hit;
}
bool Drops(std::uintptr_t cp, const char* call, wrules::GateCall kind) noexcept {
    wrules::GateIn g;
    g.call = kind;
    g.host_vanilla = g_host_vanilla;
    g.role = g_role;
    g.sync_on = g_sync_on.load(std::memory_order_acquire);
    g.automation = g_automation;
    g.mirroring = t_mirroring > 0;
    g.guest_locked = g_guest_locked;
    g.cp_known = cp && InPool(cp);
    if (g.cp_known) {
        std::uint8_t ab = 0;
        mem::Rd(cp + 0xAB, ab);
        g.cp_offline = (ab & 0x80) != 0;
        g.cp_mod = IsMod(cp);
    }
    const bool drop = wrules::GateDrops(g);
    // G05 (round 36): a hidden run drops everything; where the real-use rules would let the call through, say so, so the
    // host's real-use gate is exercised in every two-game run (the host's own build: "would send"; the guest's: dropped)
    if (drop && g.automation && !wrules::GateDropsRealUse(g)) {
        if (c_would.fetch_add(1) < 16) {
            std::int32_t id = 0;
            if (g.cp_known) mem::Rd(cp + 0x30, id);
            Log("[gate] would send %s of structure %d in real use (%s; dropped: hidden run)", call, id, g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo");
        }
    }
    return drop;
}

void H_reg(std::uintptr_t svc, std::uintptr_t cp) {
    if (Drops(cp, "RegisterNew", wrules::GateCall::reg)) {
        if (c_reg.fetch_add(1) < 8) {
            std::int32_t id = 0;
            std::uint8_t type = 0;
            mem::Rd(cp + 0x30, id);
            mem::Rd(cp + 0x34, type);
            Log("[gate] dropped RegisterNew of structure %d (%s)%s", id, wrules::TypeName(type), g_automation ? " (hidden run)" : "");
        }
        return;
    }
    ++c_reg_pass;
    o_reg(svc, cp);
}
void H_drain(std::uintptr_t svc, std::uintptr_t cp) {
    if (Drops(cp, "the removal drain", wrules::GateCall::drain)) {
        ++c_drain;
        return;
    }
    ++c_drain_pass;
    o_drain(svc, cp);
}
void H_tel(std::uintptr_t svc, std::uintptr_t obj, std::uint8_t kind, std::uintptr_t ev, std::uintptr_t p5) {
    if (Drops(obj, "telemetry", wrules::GateCall::telemetry)) {
        ++c_tel;
        // the original with no object only releases the event reference (its own early-out path) and returns
        o_tel(svc, 0, kind, ev, p5);
        return;
    }
    ++c_tel_pass;
    o_tel(svc, obj, kind, ev, p5);
}
std::uint64_t H_up(std::uintptr_t handler, std::uintptr_t cp) {
    if (Drops(cp, "the materials upload", wrules::GateCall::upload)) {
        ++c_up;
        return 0;
    }
    ++c_up_pass;
    return o_up(handler, cp);
}
// The OTGC request ctor: every request the game builds. M1 (round 36): a write is only noted here ("built"); whether it
// goes out is decided at the task send (H_send) and logged there: "[gate] OTGC WRITE request: <name>" means it is SENT
// (or, in a hidden run, would be sent in real use), "[gate] dropped OTGC write: <name>" that the gate failed it locally.
std::uintptr_t H_otgc(std::uintptr_t self, std::uintptr_t desc, std::uintptr_t body) {
    const std::uintptr_t r = o_otgc(self, desc, body);
    ++c_otgc;
    // desc[0] = the request name (a Decima string: chars, length at -8)
    char name[48] = {};
    if (!ReadDecimaString(mem::Q(desc), name, sizeof(name))) std::snprintf(name, sizeof(name), "<unreadable>");
    if (wrules::OtgcWriteName(name)) {
        ++c_otgc_w;
        if (FirstWrite("b", name)) Log("[gate] OTGC write built: %s (first of its kind; the send decides)", name);
        return r;
    }
    bool seen = false;
    AcquireSRWLockExclusive(&g_name_lock);
    for (unsigned i = 0; i < g_name_n && !seen; ++i) seen = std::strcmp(g_names[i], name) == 0;
    if (!seen && g_name_n < kNameCap) std::snprintf(g_names[g_name_n++], sizeof(g_names[0]), "%s", name);
    ReleaseSRWLockExclusive(&g_name_lock);
    if (!seen) Log("[gate] OTGC request (read): %s (first of its kind)", name);
    return r;
}

// The request task send (M1, round 36). A write the rules drop is failed locally by the game itself (see kTaskSend).
void H_send(std::uintptr_t task, std::uintptr_t a2, std::uintptr_t a3) {
    char name[48];
    const std::uintptr_t req = task ? mem::Q(task + kTaskRequest) : 0;
    if (!OtgcRequestName(req, name, sizeof(name)) || !wrules::OtgcWriteName(name)) {
        ++t_in_send;
        o_send(task, a2, a3);
        --t_in_send;
        return;
    }
    const wrules::OtgcIn st = OtgcState();
    if (!wrules::OtgcWriteDrops(st)) {
        ++c_w_sent;
        Log("[gate] OTGC WRITE request: %s", name);  // goes out (the supervisor's game_server_writes)
        ++t_in_send;
        o_send(task, a2, a3);
        --t_in_send;
        return;
    }
    std::uintptr_t prev = 0;
    if (!mem::Rd(task + kTaskResponder, prev) || prev) {
        // a task that already answers locally never reaches the network: the game's own path
        if (FirstWrite("l", name)) Log("[gate] OTGC write %s has a local responder already: left to the game", name);
        ++t_in_send;
        o_send(task, a2, a3);
        --t_in_send;
        return;
    }
    const bool real_pass = !wrules::OtgcWriteDropsRealUse(st);
    if (real_pass) {
        // a hidden run: the real-use rules would send it (the host's or a solo game's own write)
        if (c_would.fetch_add(1) < 16 || FirstWrite("w", name))
            Log("[gate] OTGC WRITE request: %s would be sent in real use (%s); dropped: hidden run", name, g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo");
    } else if (c_w_drop.load() < 64 || FirstWrite("d", name)) {
        Log("[gate] dropped OTGC write: %s (failed locally; %s)", name, g_automation ? "hidden run" : "the guest never writes to the game server");
    }
    ++c_w_drop;
    volatile std::uintptr_t* slot = reinterpret_cast<volatile std::uintptr_t*>(task + kTaskResponder);
    *slot = reinterpret_cast<std::uintptr_t>(&g_fake);
    o_send(task, a2, a3);
    *slot = 0;
}

// The generic request send (backstop): an OTGC write reaching it outside H_send is a path the gate does not know.
void H_http(std::uintptr_t client, std::uintptr_t req, std::uintptr_t task) {
    if (t_in_send) {
        o_http(client, req, task);
        return;
    }
    char name[48];
    if (!OtgcRequestName(req, name, sizeof(name)) || !wrules::OtgcWriteName(name)) {
        o_http(client, req, task);
        return;
    }
    const wrules::OtgcIn st = OtgcState();
    if (!wrules::OtgcWriteDrops(st)) {
        ++c_w_sent;
        Log("[gate] OTGC WRITE request: %s (generic send)", name);
        o_http(client, req, task);
        return;
    }
    const bool first = c_w_other.fetch_add(1) < 16 || FirstWrite("o", name);
    ++c_w_drop;
    if (wrules::OtgcWriteDropsRealUse(st)) {
        if (first) Log("[gate] dropped OTGC write: %s (other send path: its task never completes)", name);
    } else {
        ++c_would;
        if (first) Log("[gate] OTGC WRITE request: %s would be sent in real use (other send path); dropped: hidden run", name);
    }
}

// The likes sender: dropped in every hidden run (both games) and on a world-sync guest (her world is a copy of the host's
// save: its likes would go out with her account for the host's world). Real use, host or solo: vanilla.
void H_like(std::uintptr_t mgr, const void* p) {
    if (g_automation || (g_role == 2 && (g_guest_locked || g_sync_on.load(std::memory_order_acquire)))) {
        if (c_like.fetch_add(1) == 0) Log("[gate] dropped the likes manager's sendLike%s (further ones counted)", g_automation ? " (hidden run)" : " (world sync guest)");
        if (g_role == 2) likes::NoteGameLike(mgr, p);  // round 48 (M14 G123): her likes go to the host, shown there only (like_relay)
        return;
    }
    ++c_like_pass;
    o_like(mgr, p);
}

// The create-road request (W3): dropped where the likes are (every hidden run, a world-sync guest). Dropped, the manager
// stays in state 0: no "urn:otgc_create_road", no "urn:otgc_road_upload". Real use, host or solo: vanilla.
void H_road(std::uintptr_t mgr, std::uintptr_t a2, std::uint64_t a3, std::uint64_t a4, std::uint64_t a5, std::uint64_t a6, std::uint64_t a7,
            std::uint64_t a8, std::uint64_t a9, std::uint64_t a10, std::uint64_t a11, std::uint64_t a12) {
    if (g_test_late) {
        // a hidden run's test of the late drop: the request goes on; the task send fails its urn:otgc_create_road locally
        if (c_road_pass++ == 0) Log("[gate] gate_test_late: the road manager's create-road request goes on to the late drop (hidden run)");
        o_road(mgr, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12);
        return;
    }
    if (g_automation || (g_role == 2 && (g_guest_locked || g_sync_on.load(std::memory_order_acquire)))) {
        if (c_road.fetch_add(1) < 4)
            Log("[gate] dropped the road manager's create-road request (no urn:otgc_create_road / road_upload)%s",
                g_automation ? " (hidden run)" : " (world sync guest)");
        return;
    }
    ++c_road_pass;
    o_road(mgr, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12);
}

// ---- GitHub #32: the net probe (reads only, mem::Rd: DS's VEH reports even caught access violations)
std::uintptr_t Ptr(std::uintptr_t at) noexcept {
    std::uintptr_t v = 0;
    return mem::Rd(at, v) ? v : 0;
}
wrules::NetSample ProbeSample() noexcept {
    wrules::NetSample s;
    const std::uintptr_t hud = Ptr(A(kHudMgr));
    const std::uintptr_t st = hud ? Ptr(hud + kHudIconState) : 0;
    std::uint32_t mask = 0;
    if (st && Ptr(st) == A(kIconStateVt) && mem::Rd(st + kIconMask, mask)) s.icon = (mask & 4u) != 0;
    const std::uintptr_t lm = Ptr(A(kLoginMgr));
    std::uint8_t b = 0;
    if (lm && mem::Rd(lm + kLoginState, b)) s.login = b;
    if (lm && mem::Rd(lm + kLoginBusy, b)) s.login_busy = b;
    std::int32_t task = 0;
    if (lm && mem::Rd(lm + 8, task)) s.login_task = task;
    const std::uintptr_t inv = Ptr(A(kInvMgr));
    const std::uintptr_t q = inv ? Ptr(inv + kInvPending) : 0;
    const std::uintptr_t c = q ? Ptr(q) : 0;
    std::int32_t n = 0;
    if (c && mem::Rd(c, n)) s.pending = n;
    const std::uintptr_t cpm = Ptr(A(kMgrGlobal));
    if (cpm) {
        for (unsigned i = 0; i < kFacilitySlotCount; ++i) {
            std::uintptr_t w = 0;
            if (!mem::Rd(cpm + kFacilitySlots + i * kFacilitySlot, w)) break;
            if (w) {
                s.slot = static_cast<int>(i);
                break;
            }
        }
    }
    return s;
}
const char* RoleName() noexcept { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
void ProbeInstall(const Config& config) noexcept {
    if (!config.net_probe) return;
    for (const Site& s : kProbeSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) {
            Log("[world] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
            std::snprintf(g_probe_off, sizeof(g_probe_off), "this game build differs (%s)", s.name);
            Log("[gate] net probe OFF: %s", g_probe_off);
            return;
        }
    for (const Rip& r : kProbeRips)
        if (mem::RipTarget(A(r.insn), r.off, r.len) != A(r.want)) {
            Log("[world] byte check FAILED: %s (0x%llX)", r.name, static_cast<unsigned long long>(r.insn));
            std::snprintf(g_probe_off, sizeof(g_probe_off), "this game build differs (%s)", r.name);
            Log("[gate] net probe OFF: %s", g_probe_off);
            return;
        }
    g_probe_on = true;
    g_probe_off[0] = 0;
    Log("[gate] net probe ON (%s): the game's 'connecting' icon (SaveLoadIconHUD bit 2) and its inputs, read only", RoleName());
}
void ProbeTick(double now) noexcept {
    if (!g_probe_on || now < g_probe_next) return;
    g_probe_next = now + 200;
    const wrules::NetSample s = ProbeSample();
    g_probe_last = s;
    if (s.login != g_probe_login) {
        if (g_probe_login == -2)
            Log("[gate] net: login state (first read) %d (%s; a login attempt running: %d)", s.login, s.login == 7 ? "online" : s.login < 0 ? "unreadable" : "not online",
                s.login_busy);
        else
            Log("[gate] net: login state %d -> %d (%s; a login attempt running: %d; login task %d)", g_probe_login, s.login,
                s.login == 7 ? "online" : s.login < 0 ? "unreadable" : "not online", s.login_busy, s.login_task);
        g_probe_login = s.login;
    }
    const wrules::NetCause why = wrules::NetCauseOf(s);
    switch (g_icon.Step(s.icon, now)) {
        case wrules::NetIconWatch::Ev::on:
            Log("[gate] net: the game's 'connecting' icon ON (%s): %s; login state %d, attempt %d, login task %d, pending %d, facility slot %d; mirroring leaks %u",
                RoleName(), wrules::NetCauseName(why), s.login, s.login_busy, s.login_task, s.pending, s.slot, c_mirror_leak.load());
            break;
        case wrules::NetIconWatch::Ev::off:
            Log("[gate] net: the game's 'connecting' icon OFF after %.1f s (%s; login state %d, pending %d, facility slot %d)", g_icon.last_ms / 1000.0, RoleName(),
                s.login, s.pending, s.slot);
            break;
        case wrules::NetIconWatch::Ev::still:
            Log("[gate] net: the game's 'connecting' icon still ON after %.0f s (%s): %s; login state %d, attempt %d, login task %d, pending %d, facility slot %d; "
                "gate dropped %u, ticket answers ignored %u, mirroring leaks %u",
                g_icon.OnFor(now) / 1000.0, RoleName(), wrules::NetCauseName(why), s.login, s.login_busy, s.login_task, s.pending, s.slot, DroppedTotal(),
                c_ticket_drop.load(), c_mirror_leak.load());
            break;
        default: break;
    }
}

bool Hook(std::uintptr_t va, void* det, void** orig, const char* name) {
    void* t = reinterpret_cast<void*>(A(va));
    MH_STATUS s = MH_CreateHook(t, det, orig);
    if (s == MH_OK) s = MH_EnableHook(t);
    if (s != MH_OK) Log("[gate] hook %s 0x%llX: %s", name, static_cast<unsigned long long>(va), MH_StatusToString(s));
    return s == MH_OK;
}

// ---- Round 12 (GitHub #32): the login ticket guard (wrules::TicketCheck). Runs on the thread that pumps the Steam
// callbacks; reads with mem::Rd only. Anything unreadable, or a manager that is not the Steam one: the game's own handler.
void H_ticket(std::uintptr_t cb, const void* answer) {
    wrules::TicketIn t;
    t.guard = g_ticket_on;
    const std::uintptr_t mgr = cb - kTicketCbOff;
    std::uint8_t st = 0;
    std::uint32_t h = 0, own = 0;
    if (t.guard && cb > kTicketCbOff && Ptr(mgr) == A(kSteamLoginVt) && mem::Rd(mgr + kLoginState, st) &&
        mem::Rd(reinterpret_cast<std::uintptr_t>(answer), h) && mem::Rd(mgr + kTicketOwn, own)) {
        t.login = st, t.handle = h, t.own = own;
    }
    const wrules::TicketVerdict v = wrules::TicketCheck(t);
    if (v == wrules::TicketVerdict::pass) {
        if (t.guard && c_ticket_pass.fetch_add(1) < 8)
            Log("[gate] login: a Steam ticket answer taken (%s: handle %u, login state %d)", wrules::TicketVerdictName(v), h, t.login);
        o_ticket(cb, answer);
        return;
    }
    const std::uint32_t n = c_ticket_drop.fetch_add(1) + 1;
    if (n <= 16 || n % 100 == 0)
        Log("[gate] login: ignored a Steam ticket answer (%s: handle %u, ours %u, login state %d stays; another game on this Steam account "
            "asked for it) #%u",
            wrules::TicketVerdictName(v), h, own, t.login, n);
}
void TicketInstall(const Config& config) noexcept {
    if (!config.login_ticket_guard) return;
    for (const Site& s : kTicketSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) {
            Log("[world] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
            std::snprintf(g_ticket_off, sizeof(g_ticket_off), "this game build differs (%s)", s.name);
            Log("[gate] login ticket guard OFF: %s", g_ticket_off);
            return;
        }
    if (mem::Q(A(kTicketCbVt) + 8) != A(kTicketRun) || mem::Q(A(kSteamLoginVt) + 0x50) != A(kLoginTicketAsk)) {
        std::snprintf(g_ticket_off, sizeof(g_ticket_off), "this game build differs (the Steam login manager's vtables)");
        Log("[world] byte check FAILED: the Steam login vtables 0x%llX / 0x%llX", static_cast<unsigned long long>(kTicketCbVt),
            static_cast<unsigned long long>(kSteamLoginVt));
        Log("[gate] login ticket guard OFF: %s", g_ticket_off);
        return;
    }
    const MH_STATUS init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        std::snprintf(g_ticket_off, sizeof(g_ticket_off), "MinHook init failed");
        Log("[gate] login ticket guard OFF: %s", g_ticket_off);
        return;
    }
    if (!Hook(kTicketRun, reinterpret_cast<void*>(&H_ticket), reinterpret_cast<void**>(&o_ticket), "Steam login ticket answer")) {
        std::snprintf(g_ticket_off, sizeof(g_ticket_off), "the detour could not be installed");
        Log("[gate] login ticket guard OFF: %s", g_ticket_off);
        return;
    }
    g_ticket_off[0] = 0;
    g_ticket_on = true;
    Log("[gate] login ticket guard ON (%s): the game's Steam login takes a ticket answer only for its own ticket while it waits for it "
        "(another game on this Steam account no longer turns its login state 7 into 3)",
        RoleName());
}

}  // namespace

void Install(const Config& config, bool sync_wanted) noexcept {
    g_automation = automation::Enabled();
    g_role = config.role == Role::host ? 1 : config.role == Role::guest ? 2 : 0;
    g_host_vanilla = config.gate_host_vanilla;
    ProbeInstall(config);   // GitHub #32: read only, world sync on or off
    TicketInstall(config);  // round 12 (GitHub #32, the cause): every role, world sync on or off
    // M1 G02 (round 36): every host_save guest gets the gate, world sync or not (her world is a copy of the host's save)
    if (!wrules::GateNeeded(g_automation, sync_wanted, g_role, config.host_save)) {
        std::snprintf(g_off, sizeof(g_off), "not needed (world_sync off, not a host_save guest, not a hidden run)");
        return;
    }
    const bool lock = wrules::GuestLocked(g_role, sync_wanted, config.host_save);
    for (const Site& s : kSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) {
            Log("[world] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
            std::snprintf(g_off, sizeof(g_off), "this game build differs (%s)", s.name);
            Log("[gate] OFF: %s", g_off);
            return;
        }
    const std::uintptr_t vt = A(kSvcVtable);
    if (mem::Q(vt + 0x28) != A(kRegisterNew) || mem::Q(vt + 0x38) != A(kDrain) || mem::Q(vt + 0xB8) != A(kTelemetry)) {
        std::snprintf(g_off, sizeof(g_off), "this game build differs (the online service's vtable slots)");
        Log("[world] byte check FAILED: online service vtable 0x%llX slots +0x28/+0x38/+0xB8", static_cast<unsigned long long>(kSvcVtable));
        Log("[gate] OFF: %s", g_off);
        return;
    }
    if (mem::RipTarget(A(0x142E80BC1), 1, 5) != A(kRoadRequest)) {
        std::snprintf(g_off, sizeof(g_off), "this game build differs (the create-road request's caller)");
        Log("[world] byte check FAILED: the create-road request's caller 0x142E80BC1");
        Log("[gate] OFF: %s", g_off);
        return;
    }
    if (mem::RipTarget(A(0x142E14BC9), 1, 5) != A(0x1432B4590) || mem::RipTarget(A(0x142E14C04), 1, 5) != A(kOtgcCtor)) {
        std::snprintf(g_off, sizeof(g_off), "this game build differs (the sendLike sender's calls)");
        Log("[world] byte check FAILED: the sendLike sender 0x142E14820 calls");
        Log("[gate] OFF: %s", g_off);
        return;
    }
    if (mem::RipTarget(A(kOtgcCtor + 0x15), 3, 7) != A(kReqVtable)) {
        std::snprintf(g_off, sizeof(g_off), "this game build differs (the OTGC request vtable)");
        Log("[world] byte check FAILED: the OTGC ctor's request vtable 0x%llX", static_cast<unsigned long long>(kReqVtable));
        Log("[gate] OFF: %s", g_off);
        return;
    }
    for (void*& slot : g_fake_vt) slot = reinterpret_cast<void*>(&FakeNoop);
    g_fake_vt[1] = reinterpret_cast<void*>(&FakeRespond);
    // locked before any detour goes in: a guest whose detours only partly went in still drops through those
    g_guest_locked = lock;
    g_test_late = g_automation && config.gate_test_late;
    const MH_STATUS init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        std::snprintf(g_off, sizeof(g_off), "MinHook init failed");
        return;
    }
    const bool ok = Hook(kRegisterNew, reinterpret_cast<void*>(&H_reg), reinterpret_cast<void**>(&o_reg), "RegisterNew") &&
                    Hook(kDrain, reinterpret_cast<void*>(&H_drain), reinterpret_cast<void**>(&o_drain), "drain") &&
                    Hook(kTelemetry, reinterpret_cast<void*>(&H_tel), reinterpret_cast<void**>(&o_tel), "telemetry") &&
                    Hook(kUpload, reinterpret_cast<void*>(&H_up), reinterpret_cast<void**>(&o_up), "upload") &&
                    Hook(kOtgcCtor, reinterpret_cast<void*>(&H_otgc), reinterpret_cast<void**>(&o_otgc), "OTGC ctor") &&
                    Hook(kLikeSend, reinterpret_cast<void*>(&H_like), reinterpret_cast<void**>(&o_like), "sendLike") &&
                    Hook(kRoadRequest, reinterpret_cast<void*>(&H_road), reinterpret_cast<void**>(&o_road), "create-road request") &&
                    Hook(kTaskSend, reinterpret_cast<void*>(&H_send), reinterpret_cast<void**>(&o_send), "OTGC task send") &&
                    Hook(kHttpSend, reinterpret_cast<void*>(&H_http), reinterpret_cast<void**>(&o_http), "generic request send");
    if (!ok) {
        std::snprintf(g_off, sizeof(g_off), "a detour could not be installed");
        Log("[gate] OFF: %s (the detours that went in pass by their rules)%s", g_off,
            g_guest_locked ? "; WARNING: this guest's game-server writes may NOT all be blocked" : "");
        return;
    }
    g_off[0] = 0;
    g_ok.store(true);
    Log("[gate] online gate ON (%s%s%s): RegisterNew, removal drain, telemetry, materials upload, likes and create-road %s; OTGC writes %s", g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo",
        g_guest_locked ? ", locked for the session" : "",
        g_automation ? ", hidden run" : "",
        g_automation ? "ALWAYS dropped (hidden run)" : g_guest_locked ? "ALWAYS dropped (a host-save guest, for the whole session)" : "dropped for the mod's structures",
        g_automation ? "ALL failed locally (hidden run; 'would be sent in real use' logged)" : g_guest_locked ? "ALL failed locally (the guest never writes to the game server)" : "sent (vanilla)");
}

bool Ok() noexcept { return g_ok.load(); }
const char* OffReason() noexcept { return Ok() ? "" : g_off; }
void SetSyncOn(bool on) noexcept { g_sync_on.store(on, std::memory_order_release); }

ScopeMirroring::ScopeMirroring() noexcept { ++t_mirroring; }
// GitHub #32: never below 0 (a ResetMirroring inside an open scope, e.g. an __except below it, must not make it negative)
ScopeMirroring::~ScopeMirroring() {
    if (t_mirroring > 0) --t_mirroring;
}
bool Mirroring() noexcept { return t_mirroring > 0; }
void ResetMirroring(const char* where) noexcept {
    if (t_mirroring == 0) return;
    const int was = t_mirroring;
    t_mirroring = 0;
    const std::uint32_t n = c_mirror_leak.fetch_add(1) + 1;
    if (n <= 16 || n % 100 == 0)
        Log("[gate] mirroring flag leaked: found at %d %s (thread %lu): reset (leak #%u; until now every online call of this thread dropped "
            "and the world-sync detours passed as the mod's own)",
            was, where ? where : "", GetCurrentThreadId(), n);
}
std::uint32_t MirroringLeaks() noexcept { return c_mirror_leak.load(); }

void Tick(double now_ms) noexcept {
    ResetMirroring("at the world tick");
    ProbeTick(now_ms);
}
void LogNetProbe(const char* when) noexcept {
    if (!g_probe_on) {
        Log("[gate] net probe %s: off (%s); mirroring leaks %u", when ? when : "now", g_probe_off, c_mirror_leak.load());
        return;
    }
    const wrules::NetSample s = ProbeSample();
    Log("[gate] net probe %s (%s): icon %s (%s); ON %u time(s), %.1f s in all, longest %.1f s, still-on warnings %u; login state %d, attempt %d, "
        "login task %d, pending %d, facility slot %d; ticket guard %s (taken %u, ignored %u); mirroring leaks %u",
        when ? when : "now", RoleName(), s.icon ? "ON" : "off", wrules::NetCauseName(wrules::NetCauseOf(s)), g_icon.ons, g_icon.total_ms / 1000.0,
        g_icon.longest_ms / 1000.0, g_icon.stills, s.login, s.login_busy, s.login_task, s.pending, s.slot, g_ticket_on ? "on" : g_ticket_off,
        c_ticket_pass.load(), c_ticket_drop.load(), c_mirror_leak.load());
}

void NoteModCp(std::uintptr_t cp) noexcept {
    std::int32_t id = 0;
    if (!cp || !mem::Rd(cp + 0x30, id)) return;
    AcquireSRWLockExclusive(&g_mod_lock);
    bool have = false;
    for (unsigned i = 0; i < g_mod_n && !have; ++i)
        if (g_mod[i].cp == cp) {
            g_mod[i].id = id;  // the slot's structure now
            have = true;
        }
    if (!have) {
        if (g_mod_n < kModCap) g_mod[g_mod_n++] = {cp, id};
        else g_mod[(cp / kSlot) % kModCap] = {cp, id};  // full: overwrite one
    }
    ReleaseSRWLockExclusive(&g_mod_lock);
}

Counts GetCounts() noexcept {
    Counts c;
    c.reg = c_reg, c.drain = c_drain, c.telemetry = c_tel, c.upload = c_up;
    c.reg_pass = c_reg_pass, c.drain_pass = c_drain_pass, c.telemetry_pass = c_tel_pass, c.upload_pass = c_up_pass;
    c.otgc = c_otgc, c.otgc_write = c_otgc_w;
    c.likes = c_like, c.likes_pass = c_like_pass;
    c.otgc_write_dropped = c_w_drop, c.otgc_write_sent = c_w_sent, c.otgc_write_other_path = c_w_other, c.would_send = c_would;
    c.roads = c_road, c.roads_pass = c_road_pass;
    return c;
}
std::uint32_t DroppedTotal() noexcept { return c_reg + c_drain + c_tel + c_up + c_like + c_road + c_w_drop; }
void LogCounts(const char* when) noexcept {
    const Counts c = GetCounts();
    Log("[gate] %s: dropped register %u, drain %u, telemetry %u, upload %u, likes %u, create-road %u, OTGC writes %u (other path %u) (total %u); passed register %u, "
        "drain %u, telemetry %u, upload %u, likes %u, create-road %u, OTGC writes %u; would send in real use %u; OTGC requests built %u (write %u); mirroring leaks %u%s",
        when ? when : "counts", c.reg, c.drain, c.telemetry, c.upload, c.likes, c.roads, c.otgc_write_dropped, c.otgc_write_other_path, DroppedTotal(), c.reg_pass,
        c.drain_pass, c.telemetry_pass, c.upload_pass, c.likes_pass, c.roads_pass, c.otgc_write_sent, c.would_send, c.otgc, c.otgc_write, c_mirror_leak.load(),
        Ok() ? "" : " [gate not installed]");
    LogNetProbe(when);
}

}  // namespace st::gate
