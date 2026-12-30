// Round 32 B: the cutscene presence and the P1 / P2 / P3 probes. See scene_sync.hpp and docs/real-partner-body.md section 44.
#include "scene_sync.hpp"

#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "coop_session.hpp"
#include "cut_follow.hpp"
#include "cut_mirror.hpp"
#include "movie_follow.hpp"
#include "dev_tools.hpp"
#include "game_actions.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_tackle.hpp"
#include "mission_watch.hpp"
#include "move_fade.hpp"
#include "mule_theft.hpp"
#include "bot_share.hpp"
#include "carrier_share.hpp"
#include "vehicle_battery.hpp"
#include "garage_share.hpp"
#include "vehicle_share.hpp"
#include "ping_relay.hpp"
#include "hey_relay.hpp"
#include "throw_sync.hpp"
#include "war_gimmicks.hpp"
#include "bt_catlink.hpp"
#include "bt_sense.hpp"
#include "bt_clock.hpp"
#include "bt_sync.hpp"
#include "enemy_combat.hpp"
#include "like_relay.hpp"
#include "partner_look.hpp"
#include "settings_match.hpp"
#include "newgame_together.hpp"
#include "world_cargo.hpp"
#include "world_share.hpp"
#include "delivery.hpp"
#include "vehicle_cargo.hpp"
#include "handover.hpp"
#include "res_ledger.hpp"
#include "bb_state.hpp"
#include "sub_relay.hpp"
#include "overlay/overlay_input.hpp"
#include "partner_source.hpp"
#include "player_roster.hpp"
#include "player_sync.hpp"
#include "real_body.hpp"
#include "rescue_rules.hpp"
#include "room_rules.hpp"
#include "story_catalogue.hpp"
#include "ride_together.hpp"
#include "scene_rules.hpp"
#include "notice_rules.hpp"
#include "boss_puppet.hpp"
#include "boss_sync.hpp"
#include "shot_sync.hpp"
#include "enemy_sync.hpp"
#include "enemy_phit.hpp"
#include "friendly_fire.hpp"
#include "fun.hpp"
#include "guest_state.hpp"
#include "shot_wire.hpp"
#include "story_catalogue.hpp"
#include "story_jump.hpp"
#include "story_state.hpp"

#pragma intrinsic(_ReturnAddress)

namespace st::scene {
namespace {
namespace mem = partner::mem;
namespace R = scenerules;
namespace nrules = st::notice::rules;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// "; root sqCs02S00400 (story, mission 50, row 9 cs02_s00400)" from the runtime root table (tools/testenv/cut-roots.txt,
// GitHub issue #2), else "; cut cs02_s00400" from the older cut catalogue (tools/testenv/cutscenes.txt), else "; root not in
// the root table" for a non-zero GUID, so every logged cut names what it is (or shows it is a root to add).
void CutTag(const std::uint8_t* guid, char* out, std::size_t cap) noexcept {
    if (!cap) return;
    out[0] = 0;
    if (!guid || storycat::GuidZero(guid)) return;
    if (storycat::FindRoot(guid) >= 0) {
        char rt[160];
        storycat::RootText(guid, rt, sizeof(rt));
        std::snprintf(out, cap, "; root %s", rt);
        return;
    }
    const char* n = storycat::CutName(guid);
    if (n) std::snprintf(out, cap, "; cut %s", n);
    else std::snprintf(out, cap, "; root not in the root table");
}

// ---------------------------------------------------------------- game addresses (ds.exe, Director's Cut)
// The sequence a player is bound to (design section 4; [V] from the code below, the offsets proven by the byte checks):
// Entity::IsBoundToSequence 0x142381700 takes the entity's CRITICAL_SECTION at +0x288 (TryEnterCriticalSection, else
// EnterCriticalSection: the IAT slots 0x143B3A578 / 0x143B3A588), looks the SequenceComponent up in the component table at
// +0x90 (0x1422B2A60 with the type 0x144B67BC0) and reports component +0x50 (the Sequence) non-zero. The lookup is a pure
// binary search: table +0x08 the components, +0x10 the count (i32), +0x18 the sorted keys (i16); the type is {u16 key,
// u16 range}; a hit when (u16)(keys[i] - key) <= range. It is replicated here with reads under the same lock (no game call).
constexpr std::uintptr_t kIsBound = 0x142381700;
constexpr std::uintptr_t kLookup = 0x1422B2A60;
constexpr std::uintptr_t kLookupTail = 0x1422B2AD0;  // the range check and the component load
constexpr std::uintptr_t kSeqType = 0x144B67BC0;
constexpr std::uintptr_t kEntityLock = 0x288, kEntityComponents = 0x90, kCompSequence = 0x50;
// GetSequenceCurrentFrameNumber 0x1424D07C0 (component +0x50, then +0x378); Sequence::Update at 0x1424AEF74 reads the frame
// +0x378 and the stop frame +0x33C. SetEndState 0x1424C1110 finds the root (+0x450 the parent link, the parent at link - 0x20)
// and reads its resource through the StreamingRef at root +0x58 (0x141DDE990: P = [ref], L = [P], loaded when bit 59 of
// [P+8], the resource [L+0x20]; replicated with reads, its refcount inc / dec is net zero). The GUID at resource +8 [R].
constexpr std::uintptr_t kFrameGetter = 0x1424D07C0;
constexpr std::uintptr_t kSeqUpdateFrame = 0x1424AEF74;
constexpr std::uintptr_t kSetEndState = 0x1424C1110;
constexpr std::uintptr_t kStreamRef = 0x141DDE990;
constexpr std::uintptr_t kSeqFrame = 0x378, kSeqStop = 0x33C, kSeqParent = 0x450, kSeqRef = 0x58, kResGuid = 8;
// IsRootVisible 0x1426A0DE0: cmp dword [scene-hide counter], 0 (real_body.cpp's check, the same bytes).
constexpr std::uintptr_t kIsRootVisible = 0x1426A0DE0;
// The cutscene pause (the pause / skip research [D], scratchpad round32/r-pause-skip.md): the UI globals *0x147C00128 (its
// getter 0x1430125A0 creates or asserts on null, so never called: read directly), DemoPause = UIG +0x298 (getter 0x143102670),
// the skip state = UIG +0x2B0 (getter 0x1432764F0). DSUIDemoPauseMenuFunction's vtable 0x143E6B060: slot 3 OnOpen
// 0x1431105E0, slot 5 OnClose 0x14310FFB0 (it clears DemoPause +0x29 at its end). The open request 0x143112570(DemoPause,
// mode) stores the mode at +0x28 and pushes the page; the SkipMenu actions OnContinue 0x1432778D0 (skip flags &= ~1) and OnSkip
// 0x14327B090 (skip flags |= 2). 0x147BE630A: the skip confirm byte (the fade end at 0x14310F776 sets it and calls PageFinished).
// The sequence seek-all 0x1424AE820(seq, frame) is what the skip runs.
constexpr std::uintptr_t kUigGlobal = 0x147C00128;
constexpr std::uintptr_t kUigCheck = 0x1430125B9;  // in the getter: mov rax, [UIG]; test; jnz
constexpr std::uintptr_t kUigGetter = 0x1430125A0;
constexpr std::uintptr_t kGetDemoPause = 0x143102670;
constexpr std::uintptr_t kGetSkipState = 0x1432764F0;
constexpr std::uintptr_t kDemoPauseVt = 0x143E6B060;
constexpr std::uintptr_t kPauseOpen = 0x143112570;
constexpr std::uintptr_t kOnContinue = 0x1432778D0;
constexpr std::uintptr_t kOnSkip = 0x14327B090;
constexpr std::uintptr_t kOnOpen = 0x1431105E0, kOnOpenTail = 0x14311061D;
constexpr std::uintptr_t kOnClose = 0x14310FFB0, kOnCloseTail = 0x14310FFE6;
constexpr std::uintptr_t kSeekAll = 0x1424AE820;
constexpr std::uintptr_t kSkipConfirm = 0x14310F776;  // mov rcx, [menu sys]; mov byte [0x147BE630A], 1; ...; jmp PageFinished
constexpr std::uintptr_t kSkipByte = 0x147BE630A;
constexpr std::uintptr_t kMenuSysGlobal = 0x1457965F8;
constexpr std::uintptr_t kPageFinished = 0x141B1EB60;
constexpr std::uintptr_t kUigDemoPause = 0x298, kUigSkipState = 0x2B0;
// Stage E (design section 7): the area manager *0x147AE90E8 (+0x48 the area, +0xA8 valid: game::ReadArea through the checked
// GetCurrentArea fast path). Its pending change +0x4C: RequestSwitchArea 0x1432C6B80 (RequestAreaChange 0x1426368A0 calls it
// with the global, then sets DSGameState AreaChanging) compares the target with +0x48 and stores it at +0x4C; 0xFFFF while
// none is pending (the story jump tools' runs).
constexpr std::uintptr_t kAreaMgrGlobal = 0x147AE90E8;
constexpr std::uintptr_t kRequestAreaGlobalLoad = 0x1426368B4;  // mov rax, [0x147AE90E8]
constexpr std::uintptr_t kAreaMgrPending = 0x4C;

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// The sequence reads (the presence's GUID, bound, frame).
constexpr Site kDetectSites[] = {
    {kIsBound, "48 89 5C 24 10 57 48 83 EC 20 48 8D 99 88 02 00 00 48 8B F9 48 8B CB FF 15 ?? ?? ?? ?? 85 C0 75 09 48 8B CB FF 15 ?? ?? ?? ?? "
               "48 8D 8F 90 00 00 00 48 8D 15 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 75 05 40 32 FF EB 09 48 83 78 50 00",
     "Entity::IsBoundToSequence"},
    {kLookup, "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 48 8B 59 18 4C 8B DA 48 63 41 10 48 8B F9", "component lookup"},
    {kLookupTail, "41 0F B7 00 66 41 2B 03 66 41 3B 43 02 77 21 48 8B 47 08 4C 2B C3 49 D1 F8 49 63 C8 48 8B 04 C8", "component lookup tail"},
    {kFrameGetter, "48 83 EC 28 48 85 C9 74 2C 48 81 C1 90 00 00 00 48 8D 15 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 74 14 48 8B 40 50 48 85 C0 74 0B 8B 80 78 03 00 00",
     "GetSequenceCurrentFrameNumber"},
    {kSeqUpdateFrame, "8B 87 78 03 00 00 8B 8F 3C 03 00 00", "Sequence::Update frame / stop frame"},
    {kSetEndState, "48 89 5C 24 18 55 56 57 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 38 48 8B 81 50 04 00 00 48 8B D9 48 85 C0 89 54 24 30 "
                   "8B F2 48 8D 48 E0 48 0F 44 CB 48 83 C1 58 E8 ?? ?? ?? ??",
     "Sequence::SetEndState (root, resource)"},
    {kStreamRef, "48 89 5C 24 20 57 48 83 EC 20 48 8B 01 33 C9 89 4C 24 30 48 89 74 24 40 48 8B 38 48 85 FF 74 33 48 8B 40 08 48 C1 E8 34 84 C0 79 27 48 8B 7F 20",
     "StreamingRef resource read"},
};
constexpr Site kHideSite = {kIsRootVisible, "48 83 B9 38 03 00 00 00 75 0C 83 3D ?? ?? ?? ?? 00 75 03 B0 01 C3 32 C0", "IsRootVisible"};
// The pause reads and calls (ops 2..4 and the hooks' state).
constexpr Site kUiSites[] = {
    {kUigCheck, "48 8B 05 ?? ?? ?? ?? 48 85 C0 75 1B", "UI globals getter"},
    {kGetDemoPause, "48 83 EC 28 E8 ?? ?? ?? ?? 48 8B 80 98 02 00 00 48 83 C4 28 C3", "DemoPause getter"},
    {kGetSkipState, "48 83 EC 28 E8 ?? ?? ?? ?? 48 8B 80 B0 02 00 00 48 83 C4 28 C3", "skip state getter"},
};
constexpr Site kOpenSite = {kPauseOpen, "48 89 5C 24 08 57 48 83 EC 20 0F B6 DA 48 8B F9 E8 ?? ?? ?? ?? 33 D2 48 8B C8 E8 ?? ?? ?? ?? 84 C0 75 2D 88 5F 28",
                            "DemoPause open request"};
constexpr Site kContinueSite = {kOnContinue, "48 83 EC 28 E8 ?? ?? ?? ?? 48 8B 88 B0 02 00 00 80 61 20 FE 48 83 C4 28 C3", "SkipMenu OnContinue"};
constexpr Site kSkipSite = {kOnSkip, "48 83 EC 28 E8 ?? ?? ?? ?? 48 8B 88 B0 02 00 00 80 49 20 02 E8 ?? ?? ?? ??", "SkipMenu OnSkip"};
constexpr Site kOnOpenSites[] = {
    {kOnOpen, "40 53 48 83 EC 20 48 8B D9 33 D2 B1 06 E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? C7 40 28 01 00 00 00", "DemoPause OnOpen"},
    {kOnOpenTail, "80 7B 28 03 0F 94 C1 88 48 21 E8 ?? ?? ?? ?? 80 7B 28 04 0F 94 C1 88 48 22", "DemoPause OnOpen (kind 3 / 4 flags)"},
};
constexpr Site kOnCloseSites[] = {
    {kOnClose, "40 53 48 83 EC 20 48 8B D9 B1 06 E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? C7 40 28 00 00 00 00", "DemoPause OnClose"},
    {kOnCloseTail, "C6 43 29 00", "DemoPause OnClose (+0x29 cleared)"},
};
constexpr Site kSeekSite = {kSeekAll, "40 53 55 56 57 41 54 41 57 48 83 EC 58 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 48 48 8B 99 B0 03 00 00",
                            "sequence seek-all"};
constexpr Site kConfirmSite = {kSkipConfirm, "48 8B 0D ?? ?? ?? ?? C6 05 ?? ?? ?? ?? 01 48 83 C4 28 E9 ?? ?? ?? ??", "skip confirm (630A + PageFinished)"};
constexpr Site kPageSite = {kPageFinished, "48 89 5C 24 08 57 48 83 EC 30 48 8B F9 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ??", "menu page finished"};
constexpr Site kAreaSites[] = {
    {0x1432C6BCC, "66 3B 6E 48 0F 84 ?? ?? ?? ?? 0F B7 CD E8 ?? ?? ?? ??", "RequestSwitchArea: target vs +0x48"},
    {0x1432C6C13, "8B D3 66 89 6E 4C C1 EA 10 48 8B CE 66 33 D3 44 89 BE A0 00 00 00", "RequestSwitchArea: target -> +0x4C"},
};

// ---------------------------------------------------------------- state
struct Cfg {
    bool sync = true, hold = true, host_save = false, probes = false;
    bool pause_sync = true;  // session.ini cutscene_pause_sync (Stage C)
    int guest_skip = 1;      // session.ini cutscene_guest_skip: 0 never, 1 solo
    int role = 0;  // 1 host, 2 guest, 0 solo / echo
    bool stage_c = false;  // a host or guest of a host_save=1 session with cutscene_sync=1: the pause / skip detours go in
    bool story_warn = false;  // round 32 D: STORYTAG out and in (host_save=0, story_warn=1, a host or guest)
    bool section = false;       // round 32 E: section_follow=1 for a host or guest with cutscene_sync=1 (AREA out / in)
    bool section_hold = true;   // session.ini section_hold
    bool follow_area = true;    // round 33 S2: session.ini section_follow_area (0: the flashbacks only)
    bool cut_follow = false;    // round 33 S3: cut_follow=1 for a host or guest of a host_save=1 session with cutscene_sync=1 (CUTPLAN)
    bool intro_link = false;    // round 34: section_intro_link=1 for a guest of a host_save=1 session with section follow on
    bool rescue = false;        // round 35 S0: section_rescue=1 for a guest of a host_save=1 session with section follow on
    bool story_seam = false;    // round 24 (r24): down_story_seam=1 (the guest, with down_rejoin)
    bool down_rejoin = false;   // round 38 (G31): down_rejoin=1 for a host or guest of a host_save=1 session with cutscene_sync=1
    bool faint_regroup = false; // round 38 (G35): faint_regroup=1 for a host or guest with cutscene_sync=1 (the regroup: host_save=1)
    bool orders = false;        // round 39 (G40): order_relay=1 for a host or guest with cutscene_sync=1 (kCapOrders in the HELLO)
    bool mission = false;       // round 39 (G45): mission_watch=1 for a host or guest of a host_save=1 session with cutscene_sync=1 (NODE)
    bool sub = false;           // round 39 (G48): sub_relay=1 for a host or guest with cutscene_sync=1 (kCapSub in the HELLO: SUB1)
    bool ft_room_offer = false; // GitHub issue #27 follow-up: ft_room_offer=1 (the follow held by his room becomes the offer)
    bool ft_follow = false;     // round 41 (G57): ft_follow=1 for a host or guest with cutscene_sync=1 (FAST; the follow: host_save=1)
    bool frange_follow = false; // round 41 (G58): frange_follow=1 (the guest: Frange followed; 0, the default: not followed, a banner only)
    bool terminal_free = true;               // v1.5.3: session.ini cutscene_terminal_free
    int hold_max_s = R::kHoldMaxDefaultS;  // round 38 (G33): session.ini cutscene_hold_max_s (0: only the 10 min cap)
    bool resync = false;          // GitHub issue #2 r5 stage 3: cut_resync=1 with the cut follow on (CAPS3 kCap3Resync; RESYNC)
    bool skip_relay_test = false; // ... cut_skip_relay_test=1 in a hidden run (the host): his SKIP is not sent (the stuck-copy test)
    bool force = false;           // GitHub issue #2 r5 stage 5: cut_force=1 with the cut follow on (CAPS3 kCap3Force, informational)
    bool area_early = false;      // GitHub issue #2 r5 stage 6: cut_follow_area_early=1, cut_follow_area_s > 0, the cut follow on (the early section follow)
    bool move_room_guard = false; // GitHub issue #27: move_room_guard=1 (no automatic move near a private room; R::MoveGuardWhy)
    bool room_own = false;        // v1.5.3: cut_room_own=1 (never held behind a private room's cutscene, nor in her own room)
    bool tp_beside = false;       // r16 fixer: follow_tp_beside=1 (the area follow on foot and the arrival snap land at his side)
    int split = 0;                 // split screen (split_player, 0 off): SplitWord for the other game on this PC
} g_cfg;
// ---------------------------------------------------------------- GitHub issue #27: the move guard (move_room_guard)
// This game's and the partner's private room state and the room passages (the lift, the room's own cutscenes), each tick;
// scene::MoveGuard() gives R::MoveGuardWhy's refusal to every automatic move (cut_follow.cpp's pull and plan teleport,
// coop_session.cpp's teleports to the host, this file's fast travel follow, faint regroup and arrival placement).
struct MoveGuardState {
    bool local_in = false;
    double local_left_ms = -1;     // when this game's room state last cleared (-1 never)
    unsigned local_edges = 0;      // its enter / leave edges this session (the fast travel follow's drop)
    bool passage = false;
    double passage_end_ms = -1;
    const char* last = nullptr;    // the last refusal logged
    bool partner_room = false;     // the refusal is for the partner's private room (R::MoveGuardPartnerRoom; ft_room_offer)
    bool partner_in = false;       // the partner is in its private room now (ft_room_offer: R::FastRoomSat)
} g_mg;
std::atomic<const char*> g_mg_why{nullptr};
// Round 38 (G33): the guest's 'Keep playing' (the F9 menu's button through coop_session, or scene 9): taken by Presence.
std::atomic<bool> g_keep_req{false};
std::atomic<const char*> g_keep_src{""};
// Round 38 (G33), hidden runs only (scene 8): the host's AREA carries a fake moment (Game Over / Knot Space bits) until
// fake_until (local clock). Nothing in the host's own game changes.
struct FakeMoment {
    std::uint64_t gs = 0;
    double until = 0;
} g_fake_mom;
bool g_installed = false;
bool g_detect_ok = false;  // the sequence reads
bool g_hide_ok = false;
std::uintptr_t g_hide_counter = 0;
bool g_ui_ok = false;        // UIG, DemoPause, the skip state
bool g_open_ok = false, g_continue_ok = false, g_skip_ok = false, g_page_ok = false, g_byte_ok = false;
char g_detect_off[160] = {}, g_pause_off[160] = {};
bool g_pending_ok = false;  // Stage E: the area manager's pending area +0x4C (RequestSwitchArea's store, the global)
// Stage C (section 45): the detours that are in, and what they make possible.
bool g_hook_open = false, g_hook_close = false, g_hook_skip = false;
bool g_hook_seek = false;   // the seek-all detour (the probes' alone: hidden runs, dev_tools)
bool g_mirror_ok = false;   // the pause mirror: Stage C, cutscene_pause_sync=1, OnOpen / OnClose hooked, the open and OnContinue verified
bool g_skipctl_ok = false;  // the skip control: Stage C, OnSkip hooked
// Written by the game thread's tick, read by the detours (whatever thread the UI runs them on).
std::atomic<const char*> g_skip_refuse{nullptr};  // the guest's OnSkip is refused now, and why (nullptr: allowed)
std::atomic<bool> g_pause_open{false};           // our DemoPause is open (OnOpen .. OnClose)
constexpr std::uint16_t kPadStart = 0x0010;       // XINPUT_GAMEPAD_START

// ---------------------------------------------------------------- reads
int B(std::uintptr_t a) {
    std::uint8_t v = 0;
    return a && mem::Rd(a, v) ? v : -1;
}
std::uintptr_t Uig() { return g_ui_ok ? mem::Q(A(kUigGlobal)) : 0; }
std::uintptr_t DemoPause() {
    const std::uintptr_t u = Uig();
    return u ? mem::Q(u + kUigDemoPause) : 0;
}
std::uintptr_t SkipState() {
    const std::uintptr_t u = Uig();
    return u ? mem::Q(u + kUigSkipState) : 0;
}
int SkipByte() { return g_byte_ok ? B(A(kSkipByte)) : -1; }
unsigned long long Va(const void* ra) {
    const std::uintptr_t a = reinterpret_cast<std::uintptr_t>(ra);
    return mem::InImage(a) ? static_cast<unsigned long long>(a - mem::Base() + kImage) : static_cast<unsigned long long>(a);
}

// The entity's lock, guarded (a stale entity faults inside kernel32: seh_guard leaves that to this __except).
bool TryLock(std::uintptr_t cs) {
    __try {
        return TryEnterCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(cs)) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void Unlock(std::uintptr_t cs) {
    __try {
        LeaveCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(cs));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// 0x1422B2A60 replicated with reads (see above): 0 when none or unreadable. The type's {key, range} is filled at run time (the
// image holds 0xFFFF 0xFFFF there, which would match anything): read each time, refused while still 0xFFFF.
std::uintptr_t FindComponent(std::uintptr_t tbl) {
    std::uint16_t key = 0xFFFF, range = 0xFFFF;
    if (!mem::Rd(A(kSeqType), key) || !mem::Rd(A(kSeqType) + 2, range) || key == 0xFFFF) return 0;
    std::int32_t n = 0;
    const std::uintptr_t keys = mem::Q(tbl + 0x18), comps = mem::Q(tbl + 8);
    if (!keys || !comps || !mem::Rd(tbl + 0x10, n) || n <= 0 || n > 4096) return 0;
    std::int32_t lo = 0, count = n;
    while (count > 0) {  // lower_bound, signed 16-bit keys (cmp word / jge)
        const std::int32_t half = count >> 1;
        std::int16_t k = 0;
        if (!mem::Rd(keys + 2u * static_cast<std::uintptr_t>(lo + half), k)) return 0;
        if (k < static_cast<std::int16_t>(key)) {
            lo += half + 1;
            count -= half + 1;
        } else {
            count = half;
        }
    }
    if (lo >= n) return 0;
    std::uint16_t k = 0;
    if (!mem::Rd(keys + 2u * static_cast<std::uintptr_t>(lo), k) || static_cast<std::uint16_t>(k - key) > range) return 0;
    return mem::Q(comps + 8u * static_cast<std::uintptr_t>(lo));
}

struct Local {
    bool gs_ok = false;
    std::uint64_t cur = 0, req = 0;
    std::uint8_t kind = 0;
    bool seq_ok = false, bound = false;  // seq_ok: the lookup ran (the lock was free)
    std::uintptr_t seq = 0, root = 0, res = 0;
    int steps = 0;
    bool frame_ok = false;
    std::uint32_t frame = 0, stop = 0;
    std::uint8_t guid[16] = {};
    bool flags_ok = false;
    std::uint64_t flags = 0;
    bool hide_ok = false;
    std::int32_t scene_hide = 0;
    bool area_ok = false;
    std::uint16_t area = 0;
    bool self_shown = false;
};

void ReadSequence(std::uintptr_t sam, Local& l) {
    if (!g_detect_ok || !sam) return;
    std::uint8_t probe[sizeof(CRITICAL_SECTION)];
    if (!mem::Read(sam + kEntityLock, probe, sizeof(probe))) return;
    if (!TryLock(sam + kEntityLock)) return;  // held elsewhere this tick: the next one
    const std::uintptr_t comp = FindComponent(sam + kEntityComponents);
    const std::uintptr_t seq = comp ? mem::Q(comp + kCompSequence) : 0;
    Unlock(sam + kEntityLock);
    l.seq_ok = true;
    l.bound = seq != 0;
    l.seq = seq;
    if (!seq) return;
    l.frame_ok = mem::Rd(seq + kSeqFrame, l.frame) && mem::Rd(seq + kSeqStop, l.stop);
    std::uintptr_t root = seq;
    for (int i = 0; i < 8; ++i) {
        const std::uintptr_t p = mem::Q(root + kSeqParent);
        if (!p) break;
        root = p - 0x20;
        ++l.steps;
    }
    l.root = root;
    const std::uintptr_t p = mem::Q(root + kSeqRef);
    std::uint64_t fl = 0;
    const std::uintptr_t ld = p ? mem::Q(p) : 0;
    if (!ld || !mem::Rd(p + 8, fl) || !((fl >> 59) & 1)) return;  // not loaded
    l.res = mem::Q(ld + 0x20);
    if (l.res && !mem::Read(l.res + kResGuid, l.guid, 16)) std::memset(l.guid, 0, 16);
}

Local ReadLocal(game::Entity* local) {
    Local l;
    l.gs_ok = game::ReadGameState(&l.cur, &l.req);
    l.kind = l.gs_ok ? R::KindOf(l.cur | l.req) : 0;
    const std::uintptr_t sam = reinterpret_cast<std::uintptr_t>(local);
    ReadSequence(sam, l);
    if (local) l.flags_ok = partner::ReadFlags(local, &l.flags);
    l.hide_ok = g_hide_ok && mem::Rd(g_hide_counter, l.scene_hide);
    l.area_ok = game::ReadArea(&l.area);
    l.self_shown = realbody::SelfShown();
    return l;
}

// ---------------------------------------------------------------- presence
struct LocalCut {
    std::uint8_t kind = 0, flags = 0;
    std::uint8_t guid[16] = {};
    std::uint8_t last_guid[16] = {};  // the last non-zero GUID of this cutscene and when it was first seen
    double kind_since = 0, guid_since = 0;
    double raw_ms = 0;  // the last tick the raw kind was non-zero (the kCutFallMs debounce)
    std::uint32_t cut_no = 0, frame = 0, stop = 0;
    std::uint64_t gs = 0;  // DSGameState current | requested, this tick
    // round 33 S3 (the cut follow's drift line): this tick's root sequence and its frame (0 / false when Sam is not bound)
    bool bound = false, root_frame_ok = false;
    std::uintptr_t root = 0;
    std::uint32_t root_frame = 0;
    std::uint16_t area = 0xFFFF;  // this game's area this tick (0xFFFF unknown)
    // GitHub issue #2 (the cut follow's late demo): a kind change into a demo (kind 1) inside a running cut, e.g. an in-game
    // cutscene that runs straight into its demo, counts a new segment (all cuts; never a GUID change: sub-sequences churn
    // inside one demo) and when it began (local clock)
    std::uint32_t seg_no = 0;
    double seg_ms = 0;
} g_lc;
struct PartnerCut {
    bool have = false;
    R::CutMsg cut;
    double rx_ms = 0, since = 0, guid_first = 0;
} g_pc;
struct Link {
    std::uint32_t gen = 0;
    bool up = false, beacon = false, hello_sent = false, peer_hello = false, wait_logged = false, silent_logged = false;
    double next_info_ms = 0, hello_ms = 0, next_cut_ms = 0;
    int hellos = 0;
    std::uint16_t seq = 0;
    R::HelloMsg peer;
    R::CutMsg last_sent;
    bool sent_any = false;
    const char* end_reason = nullptr;  // why the partner's cutscene ended, when not by its own CUT
    std::uint64_t tx_hello = 0, tx_cut = 0, rx_hello = 0, rx_cut = 0, rx_reserved = 0, rx_bad = 0, rx_stale = 0, unsent = 0;
    std::uint64_t tx_plan = 0, rx_plan = 0;  // round 33 S3 (this link session's)
    std::uint32_t peer_caps2 = 0;  // round 42 (the Hey relay): the partner's CAPS (0 until one came: an older build sends none)
    bool peer_caps = false;
    std::uint64_t tx_caps = 0, rx_caps = 0;
    std::uint32_t peer_caps3 = 0;  // GitHub issue #2 r5 stage 3: the partner's CAPS3 (0 until one came: an older build sends none)
    bool peer_caps3_seen = false;
    std::uint64_t tx_caps3 = 0, tx_resync = 0, rx_resync = 0;
    std::uint64_t tx_fhit = 0, rx_fhit = 0;  // friendly fire's FHIT
    std::uint64_t tx_movie = 0, rx_movie = 0;  // GitHub issue #2 extra D3
    std::uint64_t tx_facts = 0, rx_facts = 0, rx_factreq = 0;  // GitHub issue #2 r5 stage 4
} g_ln;
// More than two players, the host (docs/coop-session.md "More than two players"): what each further guest (link slot 1 and up) takes, by
// her own HELLO / CAPS / CAPS3. g_ln, g_pc and all that comes from the partner stay the first guest's. What the host tells everybody
// goes out while anybody takes it (AnyCan), so the others keep following him when the first guest leaves.
struct LaterPeer {
    std::uint32_t gen = 0, resync = 0;
    bool hello = false, ready = false;  // ready: linked, her HELLO is here and ours went out
    R::HelloMsg peer;
    std::uint32_t caps2 = 0, caps3 = 0;
};
LaterPeer g_lp[link::kMaxGuests];
bool g_said_hello = false;          // the host's HELLO, CAPS and CAPS3 went out once: the link keeps them for whoever joins later
std::uint32_t g_state_epoch = 0;    // StateEpoch
R::Episode g_ep;
double g_link_ms = 0;  // round 33 S3: the episode linked since (local clock; 0 not linked)
View g_view;
SRWLOCK g_view_lock = SRWLOCK_INIT;
double g_hold_since = 0;

// Round 32 D (story_warn=1, host_save=0): each game sends its story (STORYTAG) on a change and every 5 s and compares the
// partner's with its own (game thread).
struct StoryTag {
    bool have_peer = false;
    R::StoryTagMsg peer;
    double peer_ms = 0;
    R::StoryTagMsg last_sent;
    bool sent_any = false;
    double next_send_ms = 0, next_cmp_ms = 0;
    std::uint64_t tx = 0, rx = 0;
    std::uint64_t logged = 0;   // the differing pair logged last (0: same, or never compared)
    char text[160] = {};
} g_stag;

// Stage C: the pause mirror and the skip (game thread only; the detours hand their events over through g_ev).
struct Mirror {
    double echo_open_until = 0, echo_close_until = 0;  // our own open / close request for the partner: its OnOpen / OnClose is no news
    bool echo_for_skip = false;  // the echo open is the guest's skip mirror's (no "Paused by" banner)
    bool by_partner = false;     // our open pause was opened by the partner's PAUSE ("Paused by <partner>")
    double open_since = 0;       // the last OnOpen
    bool start_prev = false;     // the held guest's START (kept from the game by the hold)
    double press_ms = 0;
    int skip_phase = 0;          // the guest's skip mirror: 1 the pause opening, 2 open: OnSkip after kSkipSettleMs
    double skip_t = 0;
    std::uint32_t skip_cut_no = 0;
    const char* skip_who = "host skipped";  // GitHub issue #2 r5 stage 3: or "stuck-copy escape" (LocalSkip)
    std::uint8_t skip_guid[16] = {};
    bool watch = false;          // 3 s after a skip: did the cutscene end here?
    double watch_at = 0;
    const char* watch_who = "";
    std::uint32_t watch_cut_no = 0;
    std::uint8_t watch_guid[16] = {};
    long watch_seek = 0;         // round 34: the skip path's seek-all count at the skip (a later one: the skip ran)
    std::uint64_t tx_pause = 0, tx_resume = 0, tx_skip = 0, rx_pause = 0, rx_resume = 0, rx_skip = 0;
} g_mx;
volatile LONG g_refused_n = 0;

// Stage E (design section 7): the host's area tracker and its AREA; the guest's section hold (game thread).
R::SectionState g_hs;
SectionEvents g_sev;
std::uint16_t g_pending_now = R::kNoArea;  // the pending area read this tick (kNoArea: none / not changing / unreadable)
std::uint64_t g_bits_logged = 0;
struct AreaLink {
    bool sent_any = false;
    R::AreaMsg last;
    double next_ms = 0;
    std::uint64_t tx = 0, rx = 0;
} g_al;
struct PartnerArea {
    bool have = false;
    R::AreaMsg msg;
    double rx_ms = 0;
    // Round 33 S2: the host's settled area (no change under way) and when its AREA first named it (local clock; 0 none): a
    // host pose received after that (+ kFollowPoseAfterMs) is that area's (R::HostPoseInArea).
    std::uint16_t since_area = R::kNoArea;
    double area_since = 0;
} g_pa;
// Round 38 review fix (G33): the guest's tracker of the host's down (DownWatchTick: his AREA's Knot Space / Game Over until he
// is back) is on: his cutscenes meanwhile (his death's, his wake-up's) hold her only in a linear section (Presence).
bool g_host_down = false;
struct GuestSection {
    bool p_in = false;            // the host's last fresh AREA said: in a section
    std::uint32_t p_no = 0;
    std::uint16_t p_section = 0;
    std::uint8_t p_phase = 0;     // its phase then (entering then open: the entry was cancelled)
    bool followed = false;        // this game is in the host's section
    double end_ms = 0;            // the host's last section end (local clock)
    bool held_at_end = false;
    double hold_since = 0;        // the banner's start (the 10 min cap)
    double held_from = 0;         // the hold's start (the released-after times)
    double left_since = 0;        // the host left the section with this game still in it: since
    bool fresh = false;           // the host's AREA was fresh last tick
    std::uint8_t p_mom = 0;       // the host's moment last tick
    bool boss_quiet = false;      // round 35: the boss-battle banner dropped (she is in the same synced fight)
    double synced_ms = 0;         // round 35: her last tick in a synced fight (the 2 s hold over feed gaps)
    R::SectionHoldOut out;
    char banner[200] = {};
    char event[200] = {};         // round 40: its stable text for the info log (SectionEventText; "" none)
} g_gx;
// Round 38 (G31, docs/coop-session.md "The guest down in the open world"): her down state over SCN1 DOWN (down_rejoin=1).
// The guest sends hers on a change and every 1 s while down (every 5 s while up); the host keeps the newest (stale after
// kDownStaleMs) for its banner and hands her ask for its newest save to coop_session (GuestDownAsk, any thread).
constexpr double kDownStaleMs = 6000;
struct DownLink {
    // the guest's
    R::DownMsg sent;
    bool sent_any = false;
    double next_ms = 0;
    std::uint32_t asks = 0;  // her asks this run (counting up: the DOWN request_no)
    std::uint32_t ask = 0;   // this down episode's newest ask (0 none)
    std::uint64_t tx = 0, rx = 0;
    // the host's
    bool have = false;
    R::DownMsg peer;
    double rx_ms = 0;
    std::uint32_t seen_ask = 0;           // the newest ask number received this link session
    std::uint8_t shown = R::kDownUp;      // the code logged last
} g_dn;
std::atomic<std::uint32_t> g_dn_ask{0};  // the host: her newest ask coop_session has not taken yet (0 none)
// Round 38 (M4 G35, docs/coop-session.md "A faint"): each game's own faint (its gs bit 14, its Sam's position) and, the guest,
// the host's (his AREA's kGsFaint, his newest pose); the regroup after one that moved a player more than 200 m (FaintTick).
struct FaintState {
    R::FaintTrack self, host;
    R::RegroupOffer offer;
    double back_at = 0;        // the teleport to the host is due (0 none); retried until back_until
    double back_until = 0;
    const char* back_what = "";
    double back_from[3] = {};  // where she was (the check line)
    double check_at = 0;       // the "within N m" line after the teleport
    double banner_until = 0;   // her own faint's banner
    char banner[200] = {};
    char text[200] = {};       // the banner this tick ("" none)
    char event[200] = {};      // round 40: its stable text for the info log (no seconds; "" none)
    std::uint32_t regroups = 0;
    bool told_no_pos = false;
} g_ft;
std::atomic<bool> g_faint_peer{false};  // the partner takes the faint codes (kCapFaint): enemy_sync's beacon reads it
std::atomic<bool> g_nodes_peer{false};   // round 39 (G45): the partner takes NODE (kCapNode): mission_watch reads it
std::atomic<bool> g_orders_peer{false};  // round 39 (G40): the partner takes ORD1 (kCapOrders): order_relay reads it
std::atomic<bool> g_cargo_peer{false};   // round 40 (M6): the partner takes ORD1's cargo trailer (kCapCargo)
std::atomic<bool> g_sub_peer{false};     // round 39 (G48): the partner takes SUB1 (kCapSub): sub_relay reads it
std::atomic<bool> g_hey_peer{false};     // round 42 (the Hey relay): the partner takes HEY1 (CAPS kCap2Hey): hey_relay reads it
std::atomic<bool> g_wcargo_peer{false};  // round 43 (G68): the partner takes BAG1 (CAPS kCap2WorldCargo): world_cargo reads it
std::atomic<bool> g_dlv_peer{false};     // round 43 (G67): the partner takes the delivery (CAPS kCap2Delivery): delivery reads it
std::atomic<bool> g_vcar_peer{false};    // round 43 (G71): the partner takes VCAR (CAPS kCap2VehicleCargo): vehicle_cargo reads it
std::atomic<bool> g_mtheft_peer{false};  // round 43 (G73): the partner takes THEFT (CAPS kCap2MuleTheft): mule_theft reads it
std::atomic<bool> g_carriers_peer{false};  // round 44 (G76): the partner takes CAR1 (CAPS kCap2Carriers)
std::atomic<bool> g_vbat_peer{false};      // round 44 (G83): the partner takes VBT1 (CAPS kCap2VehicleBattery)
std::atomic<bool> g_garage_peer{false};    // round 44 (G82): the partner takes PARK (CAPS kCap2Garage)
std::atomic<bool> g_online_peer{false};    // round 44 (G85): the partner mirrors the host's online vehicles (CAPS kCap2OnlineVehicles)
std::atomic<bool> g_pods_peer{false};      // round 44 (G77): the partner mirrors the host's landed cargo pods (CAPS kCap2WorldPods)
std::atomic<bool> g_roads_peer{false};     // round 45 (G80 phase B): the partner takes road devotes (CAPS kCap2Roads)
std::atomic<bool> g_idtab_peer{false};     // round 45 (M11 G87): the partner keys enemies by the per-GUID id table (CAPS kCap2EnemyIdtab)
std::atomic<bool> g_corpse_peer{false};    // round 45 (M11 G90): the partner takes the host's corpses (CAPS kCap2EnemyCorpse)
std::atomic<bool> g_carry_peer{false};     // round 45 (M11 G100): the partner takes the carried down MULEs (CAPS kCap2EnemyCarry)
std::atomic<bool> g_melee_peer{false};     // round 45 (M11 G93): the partner takes the PHIT relay's more strikes (CAPS kCap2EnemyMelee)
std::atomic<bool> g_alert_peer{false};     // round 45 (M11 G95): the partner takes her camp alerts (CAPS kCap2EnemyAlert)
std::atomic<bool> g_ram_peer{false};       // round 45 (M11 G99): the partner takes STH1 truck rams (CAPS kCap2TruckRam)
std::atomic<bool> g_throw_peer{false};     // round 46 (M12 G101): the partner takes THR1 throws (CAPS kCap2Throw): throw_sync reads it
std::atomic<bool> g_catlink_peer{false};   // round 46 (M12 G105): the partner takes the catcher link (CAPS kCap2CatcherLink): bt_catlink reads it
std::atomic<bool> g_titan_peer{false};     // round 47 (M13 G108): the partner takes the Titan link (CAPS kCap2TitanLink): bt_catlink reads it
std::atomic<bool> g_warshell_peer{false};  // round 47 (M13 G111): the partner takes the war shells (CAPS kCap2WarShells): throw_sync reads it
std::atomic<bool> g_lcensus_peer{false};   // round 47 (M13 G106): the partner takes the catcher census in BST1 (CAPS kCap2LinkCensus): boss_sync reads it
std::atomic<bool> g_btsense_peer{false};   // round 46 (M12 G103 / G104): the partner takes HGZ (CAPS kCap2BtSense): bt_sense reads it
std::atomic<bool> g_bthunt_peer{false};    // round 47 (M13 D3): the partner takes HGZ's kHfHunt (CAPS kCap2BtHunt): bt_sense reads it
std::atomic<bool> g_like_peer{false};      // round 48 (M14 G123): the partner takes / sends LIKE (CAPS kCap2Like on the host): like_relay reads it
std::atomic<bool> g_look_peer{false};      // round 48 (M14 G120 / G128): the partner takes LOOK (CAPS kCap2Look): partner_look reads it
std::atomic<bool> g_ngt_peer{false};       // GitHub issue #3: the partner takes NGT (CAPS kCap2NewGameTogether): coop_session reads it
std::atomic<bool> g_sets_peer{false};      // round 48 (M14 G126): the partner takes SETS (CAPS kCap2Settings): settings_match reads it
std::atomic<bool> g_time_peer{false};      // round 48 (M14 G115): the partner takes WXCLK (CAPS kCap2Time): bt_clock reads it
std::atomic<bool> g_bots_peer{false};    // round 44 (G75): the partner takes BOT1 (CAPS kCap2Bots): bot_share reads it
std::atomic<bool> g_hand_peer{false};    // round 43 (G69): the partner takes the hand-over (CAPS kCap2Handover): handover reads it
std::atomic<bool> g_bb_peer{false};      // round 42 (G64): the partner takes BBS1 (kCapBb): bb_state reads it
std::atomic<bool> g_ledger_peer{false};  // round 42 (G63): the partner takes LDG1 (kCapLedger): res_ledger reads it
std::atomic<bool> g_hello_known{false};  // round 42 (G63): the partner's HELLO arrived on this link (its caps are known)
std::atomic<bool> g_ping_peer{false};    // round 41 (G60): the partner takes PNG1 (kCapPing): ping_relay reads it
std::atomic<bool> g_faint_accept{false};  // scene 10 (hidden runs): the guest's offer accepted as by the key
// Round 41 (M7 G57, docs/coop-session.md "Fast travel"): each game's own fast travel (its gs bit 12, its Sam's position; FAST start /
// end to a partner with kCapFast) and the partner's (its FAST: the travel hold, and on the guest the follow after the host's).
struct FastState {
    R::FaintTrack self;           // this game's own (R::FaintStep with kFastJumpM)
    std::uint64_t tx = 0, rx = 0;
    // the partner's
    R::TravelHold hold;           // its FAST start .. end (enemy mirrors kept meanwhile)
    std::uint32_t peer_no = 0;    // its newest FAST's number
    bool follow = false;          // the guest: the host's FAST end (moved) waits to be followed
    double follow_since = 0;
    unsigned follow_room_edges = 0;  // GitHub issue #27: her room edges (g_mg.local_edges) at his FAST end
    bool follow_host_room = false;   // ft_room_offer=1: the guard held this follow for the host's private room since his FAST end
    R::FastMsg peer;              // ... that FAST end
    double follow_from[3] = {};   // where she was (the check line)
    const char* wait_why = nullptr;  // the last wait reason logged
    double next_try = 0;          // the teleport's retry (1 s)
    double check_at = 0;          // the "within N m" line after the teleport
    std::uint32_t follows = 0;
    double banner_until = 0;      // the info log's line (the guest: "<host> fast-travelled ..."; the host: "<guest> ... away")
    char banner[200] = {};
    char text[200] = {};          // this tick's ("" none)
} g_fast;
std::atomic<bool> g_fast_local{false};    // this game's own gs bit 12 (vehicle_sync: the parked report kept meanwhile)
std::atomic<bool> g_fast_partner{false};  // the partner's travel hold (enemy_sync: no "host far" release meanwhile)
std::atomic<std::uint32_t> g_fast_partner_no{0};
void OnPartnerFast(const R::FastMsg& m, double now);  // with FastTick below
// Round 32 E: the guest's own area change into a flashback (no save there) and back out of it. Round 33 S2: into every area
// the host is in (R::FollowDecide).
struct AreaFollow {
    R::FollowState st;
    R::FollowStage stage = R::FollowStage::off;  // this tick's (SectionHold reads it)
    std::uint16_t target = R::kNoArea;           // ... and its target (round 34: the intro link's "following")
    char last[200] = {};          // the last wait reason logged
    bool frange_told = false;     // round 41 (G58): "the host is in Frange: not followed" logged (until he leaves it)
    double test_hold_until = 0;   // round 41 (G58), scene 11 (hidden runs): no follow until then (local clock)
    bool test_stale = false;      // ... and the next follow takes the host's pose as not fresh (the facility path)
} g_af;
// Round 41 (G58): the arrival snap after a landing beside the host's vehicle, at a facility or at his last position
// (R::ArrivalSnapDecide): to him when farther than 20 m, else onto the ground when a ray says she is off it; a check line 3 s after.
struct Arrival {
    bool pend = false;            // a follow of ArrivalSnapAfter's kinds was requested: armed once she is in `target`
    R::FollowPose kind = R::FollowPose::none;
    int target = -1;
    double req_ms = 0;            // the follow's request (local clock)
    bool armed = false;
    double landed_ms = 0;
    double next_try = 0;          // the placement's 1 s pace
    double ray_next = 0;          // the ground ray's 0.5 s pace
    bool ground_off = false, ground_fixed = false;
    bool placed_host = false;     // one to_host per landing (a vehicle driving on would be chased every second otherwise)
    double ground_z = 0;
    int snaps = 0;
    double check_at = 0;          // the "arrival check" line
    char why[120] = {};           // the last wait logged
} g_arr;
// Round 34: the section intro link (the guest's; R::IntroTrack / IntroLinked / IntroSkipKeep / IntroSkipDue): the anchors, and
// the host's SKIP kept for this game's copy of the host's section intro (game thread).
struct Intro {
    R::IntroTrack t;
    std::uint16_t area = R::kNoArea;   // this game's last readable area
    bool loading = false;              // this tick: a load or its setup here
    bool kept = false;
    double kept_ms = 0;                // local clock: the SKIP's arrival
    std::uint32_t kept_cut_no = 0;     // the host's cut number
    std::uint32_t kept_no = 0;         // the host's section_no
    std::uint16_t kept_section = 0;
    double kept_host_in = 0, kept_host_cut = 0;
    std::uint8_t kept_guid[16] = {};
    const char* wait_why = nullptr;    // the last wait reason logged
} g_intro;

const char* RoleText(int r) { return r == 1 ? "host" : r == 2 ? "guest" : "solo"; }

bool Send(const std::uint8_t* b, std::size_t n) {
    if (!n) return false;
    if (!link::SendCombat(b, n)) {
        ++g_ln.unsent;
        return false;
    }
    ++g_ln.seq;
    return true;
}

// Does a further guest take it: one of these bits of her caps, caps2 or caps3? All 0: does any of them listen at all?
bool LaterCan(std::uint32_t caps, std::uint32_t caps2 = 0, std::uint32_t caps3 = 0) {
    for (unsigned k = 1; k < link::Slots(); ++k)
        if (const LaterPeer& p = g_lp[k]; p.ready && ((!caps && !caps2 && !caps3) || (p.peer.caps & caps) || (p.caps2 & caps2) || (p.caps3 & caps3))) return true;
    return false;
}

void SendHello(double now) {
    R::HelloMsg h;
    h.caps = static_cast<std::uint16_t>(R::kCapCut | (g_mirror_ok ? R::kCapPause : 0) | (g_skipctl_ok ? R::kCapSkip : 0) |
                                        (g_cfg.story_warn ? R::kCapStoryTag : 0) | (g_cfg.section ? R::kCapArea : 0) |
                                        (g_cfg.cut_follow ? R::kCapCutPlan : 0) | (g_cfg.down_rejoin ? R::kCapDown : 0) |
                                        (g_cfg.faint_regroup ? R::kCapFaint : 0) | (g_cfg.orders ? R::kCapOrders | R::kCapCargo : 0) |
                                        (g_cfg.mission && missionwatch::Active() ? R::kCapNode : 0) |
                                        (g_cfg.sub && subrelay::Takes() ? R::kCapSub : 0) | (g_cfg.ft_follow ? R::kCapFast : 0) |
                                        (ping::Takes() ? R::kCapPing : 0) | (ledger::Takes() ? R::kCapLedger : 0) |
                                        (bbstate::Takes() ? R::kCapBb : 0));
    h.role = static_cast<std::uint8_t>(g_cfg.role);
    std::uint8_t b[R::kScnHelloSize];
    if (!Send(b, R::EncodeHello(g_ln.seq, h, b, sizeof(b)))) return;
    ++g_ln.tx_hello;
    ++g_ln.hellos;
    g_ln.hello_sent = true;
    g_ln.hello_ms = now;
    if (g_ln.hellos == 1) Log("[scene] hello sent (role %s, caps 0x%X)", RoleText(g_cfg.role), h.caps);
    // Round 42 (the Hey relay): the caps after the HELLO's full u16, right after it (an older build counts it as bad, nothing else).
    const std::uint32_t caps2 = (hey::Takes() ? R::kCap2Hey : 0) | (wcargo::Takes() ? R::kCap2WorldCargo : 0) |  // round 43 (G68)
                                (handover::Takes() ? R::kCap2Handover : 0) |                                    // round 43 (G69)
                                (delivery::Takes() ? R::kCap2Delivery : 0) |                                    // round 43 (G67)
                                (vcargo::Takes() ? R::kCap2VehicleCargo : 0) |                                  // round 43 (G71)
                                (mtheft::Takes() ? R::kCap2MuleTheft : 0) |                                     // round 43 (G73)
                                (botshare::Takes() ? R::kCap2Bots : 0) |                                        // round 44 (G75)
                                (carshare::Takes() ? R::kCap2Carriers : 0) |                                    // round 44 (G76)
                                (vbattery::Takes() ? R::kCap2VehicleBattery : 0) |                              // round 44 (G83)
                                (garage::Takes() ? R::kCap2Garage : 0) |                                        // round 44 (G82)
                                (vshare::TakesOnlineVehicles() ? R::kCap2OnlineVehicles : 0) |                  // round 44 (G85)
                                (wshare::TakesPods() ? R::kCap2WorldPods : 0) |                                 // round 44 (G77)
                                (ledger::TakesRoads() ? R::kCap2Roads : 0) |                                    // round 45 (G80 phase B)
                                (esync::TakesIdtab() ? R::kCap2EnemyIdtab : 0) |                                // round 45 (M11 G87)
                                (esync::TakesCorpses() ? R::kCap2EnemyCorpse : 0) |                             // round 45 (M11 G90)
                                (esync::TakesCarry() ? R::kCap2EnemyCarry : 0) |                                // round 45 (M11 G100)
                                (ephit::TakesMore() ? R::kCap2EnemyMelee : 0) |                                 // round 45 (M11 G93)
                                (esync::TakesAlert() ? R::kCap2EnemyAlert : 0) |                                // round 45 (M11 G95)
                                (vhit::TakesRams() ? R::kCap2TruckRam : 0) |                                    // round 45 (M11 G99)
                                (throws::Takes() ? R::kCap2Throw : 0) |                                         // round 46 (M12 G101)
                                (bt::sense::Takes() ? R::kCap2BtSense : 0) |                                    // round 46 (M12 G103 / G104)
                                (bt::catlink::Takes() ? R::kCap2CatcherLink : 0) |                              // round 46 (M12 G105)
                                (bosssync::TakesLinkCensus() ? R::kCap2LinkCensus : 0) |                        // round 47 (M13 G106)
                                (bt::catlink::TakesTitan() ? R::kCap2TitanLink : 0) |                           // round 47 (M13 G108)
                                (war::TakesShells() ? R::kCap2WarShells : 0) |                                  // round 47 (M13 G111)
                                (bt::sense::TakesHunt() ? R::kCap2BtHunt : 0) |                                 // round 47 (M13 D3)
                                (bt::clock::Takes() ? R::kCap2Time : 0) |                                       // round 48 (M14 G115)
                                (likes::Takes() ? R::kCap2Like : 0) |                                           // round 48 (M14 G123)
                                (plook::Takes() ? R::kCap2Look : 0) |                                           // round 48 (M14 G120 / G128)
                                (setmatch::Takes() ? R::kCap2Settings : 0) |                                    // round 48 (M14 G126)
                                (ngt::Takes() ? R::kCap2NewGameTogether : 0) |                                  // GitHub issue #3
                                (cutfollow::TakesRelay() ? R::kCap2CutRelay : 0);                               // GitHub issue #2
    std::uint8_t c[R::kScnCapsSize];
    if (!Send(c, R::EncodeCaps(g_ln.seq, caps2, c, sizeof(c)))) return;
    ++g_ln.tx_caps;
    if (g_ln.tx_caps == 1) Log("[scene] caps sent (caps2 0x%X)", caps2);
    // GitHub issue #2 r5 stage 3: CAPS3 right after (caps2 is full); an older build counts it as bad, nothing else
    const std::uint32_t caps3 = (g_cfg.resync ? R::kCap3Resync : 0) | (cutmirror::MirrorTakes() ? R::kCap3FactMirror : 0) |  // r5 stage 4
                                (g_cfg.force ? R::kCap3Force : 0) |                                                        // r5 stage 5
                                (moviefollow::Takes() ? R::kCap3MovieFollow : 0) |                                         // extra D3
                                (carshare::TakesRide() ? R::kCap3CarrierRide : 0) |                                        // carrier ride
                                (carshare::TakesGuard() ? R::kCap3CarrierGuard : 0) |                                      // round 50 (r14)
                                (likes::TakesVisitThanks() ? R::kCap3VisitLike : 0) |                                      // friendly visits
                                (ecombat::TakesVitals() ? R::kCap3EnemyVitals : 0) |                                       // round 49 (r12-health)
                                (bt::HpTakes() ? R::kCap3BtHealth : 0) |                                                   // round 49 (r12-health)
                                (bt::DmTakes() ? R::kCap3BtDamage : 0) |                                                   // round 20 (bt_damage)
                                (bt::catlink::TakesOctopus() ? R::kCap3OctopusLink : 0) |                                  // round 20 (the Octopus)
                                (wcargo::LostTakeOn() ? R::kCap3LostTake : 0) |                                            // round 50 (r14)
                                (wcargo::CarryOn() ? R::kCap3CargoCarry : 0) |                                             // r15 (B1): CARRY
                                (wcargo::DropOn() ? R::kCap3CargoDrop : 0) |                                               // r15 (B2): PICK / DROP
                                (gstate::On() ? R::kCap3GuestState : 0) |                                                  // round 50 (r14)
                                (gstate::PackOnHere() ? R::kCap3GuestPack : 0) |                                           // r15 (B4)
                                (delivery::TakesGroup() ? R::kCap3DeliveryGroup : 0) |                                     // r15 (B3): DLV2
                                (setmatch::TakesLang() ? R::kCap3SetsLang : 0) |                                           // round 18 (B3b): SETS language
                                // round 50 (r14): the guest takes the delivery receipt (LIKE kLikeFlagDelivery); the host takes CRD1
                                ((g_cfg.role == 2 ? likes::TakesDeliveryLikes() : delivery::TakesCredit()) ? R::kCap3DeliveryLikes : 0) |
                                ff::Caps3();  // friendly fire: the Rule bit (both), the On bit (the host's friendly_fire=1)
    std::uint8_t c3[R::kScnCaps3Size];
    if (!Send(c3, R::EncodeCaps3(g_ln.seq, caps3, c3, sizeof(c3)))) return;
    ++g_ln.tx_caps3;
    if (g_ln.tx_caps3 == 1) Log("[scene] caps3 sent (caps3 0x%X)", caps3);
    g_said_hello = true;
}

R::CutMsg CurrentCut(double now) {
    R::CutMsg m;
    m.kind = g_lc.kind;
    m.flags = g_lc.flags;
    std::memcpy(m.guid, g_lc.guid, 16);
    m.frame = g_lc.frame;
    m.stop = g_lc.stop;
    m.cut_no = g_lc.cut_no;
    auto ms = [&](double since) -> std::uint32_t {
        const double d = since > 0 ? now - since : 0;
        return d <= 0 ? 0u : d > 3600000.0 ? 3600000u : static_cast<std::uint32_t>(d);
    };
    m.kind_ms = g_lc.kind ? ms(g_lc.kind_since) : 0;
    m.guid_ms = R::GuidZero(g_lc.guid) ? 0 : ms(g_lc.guid_since);
    return m;
}

void SendCut(double now) {
    const R::CutMsg m = CurrentCut(now);
    std::uint8_t b[R::kScnCutSize];
    if (!Send(b, R::EncodeCut(g_ln.seq, m, b, sizeof(b)))) return;
    ++g_ln.tx_cut;
    g_ln.last_sent = m;
    g_ln.sent_any = true;
    g_ln.next_cut_ms = now + 500;  // 2 Hz while in a cutscene
}

void OnPartnerCut(const R::CutMsg& m, double now) {
    const bool was_in = g_pc.have && g_pc.cut.kind != 0;
    if (m.kind != 0 && (!was_in || m.cut_no != g_pc.cut.cut_no)) g_pc.since = now - m.kind_ms;
    if (!R::GuidZero(m.guid) && (!was_in || !R::GuidEq(m.guid, g_pc.cut.guid))) g_pc.guid_first = now - m.guid_ms;
    g_pc.cut = m;
    g_pc.rx_ms = now;
    g_pc.have = true;
}

void NewGeneration(std::uint32_t gen) {
    if (g_ep.on) g_ln.end_reason = "a new link session";
    const std::uint64_t keep[] = {g_ln.tx_hello, g_ln.tx_cut, g_ln.rx_hello, g_ln.rx_cut, g_ln.rx_reserved, g_ln.rx_bad, g_ln.rx_stale, g_ln.unsent};
    const char* reason = g_ln.end_reason;
    g_ln = Link{};
    g_ln.tx_hello = keep[0], g_ln.tx_cut = keep[1], g_ln.rx_hello = keep[2], g_ln.rx_cut = keep[3], g_ln.rx_reserved = keep[4], g_ln.rx_bad = keep[5],
    g_ln.rx_stale = keep[6], g_ln.unsent = keep[7];
    g_ln.end_reason = reason;
    g_ln.gen = gen;
    g_pc = PartnerCut{};
    moviefollow::OnNewLink();  // issue #2 extra D3 review fix: the host's flashback serials are per process
    ff::OnNewLink();           // friendly fire: off until the new link's CAPS3
    fun::OnNewLink();          // Fun modes: the host sends his rule again, the guest waits for it
    g_stag.have_peer = false;   // Stage D: the new link's partner sends its own tag
    g_stag.sent_any = false;
    g_al.sent_any = false;      // Stage E: the host's AREA again at once
    g_pa.have = false;
    g_pa.since_area = R::kNoArea;  // round 33 S2: the new link's host names its area afresh
    g_pa.area_since = 0;
    // round 34: the section intro's anchors are the old link's (its first AREA is not a start seen live); a kept SKIP goes
    if (g_intro.kept) Log("[scene] section intro: the host's skip (cut #%u) dropped (a new link session)", g_intro.kept_cut_no);
    g_intro.t = R::IntroTrack{};
    g_intro.kept = false;
    g_intro.wait_why = nullptr;
    // round 38 (G31): the guest's DOWN again at once; the host takes the new link's asks afresh (her numbers may restart)
    g_dn.sent_any = false;
    g_dn.have = false;
    g_dn.seen_ask = 0;
    g_dn_ask.store(0);
    if (g_dn.shown != R::kDownUp) Log("[scene] the guest's down state dropped (a new link session)");
    g_dn.shown = R::kDownUp;
    // round 41 (G57): the old partner's travel and the follow of it go
    if (g_fast.follow) Log("[scene] fast travel follow: dropped (a new link session)");
    g_fast.follow = false;
    g_fast.hold = R::TravelHold{};
    g_fast.peer_no = 0;
    cutmirror::OnNewLink();  // GitHub issue #2 r5 stage 4: the old partner's facts go; the new link's are asked afresh
}

// Round 38 (G31), the host: the guest's DOWN (game thread, from Drain).
void OnGuestDown(const R::DownMsg& m, double now) {
    g_dn.have = true;
    g_dn.peer = m;
    g_dn.rx_ms = now;
    if (m.code != g_dn.shown) {
        if (m.code == R::kDownFaint)  // round 38 (G35): a notice only (no save ask)
            Log("[scene] the guest fainted (%s, %.0f s): '%s' on your screen", m.area == R::kNoArea ? "area unknown" : R::AreaLabel(m.area),
                m.down_ms / 1000.0, "<guest> fainted (knocked out)");
        else if (m.code != R::kDownUp)
            Log("[scene] the guest is down (%s, %s, %.0f s): '%s' on your screen", R::DownCodeName(m.code), m.area == R::kNoArea ? "area unknown" : R::AreaLabel(m.area),
                m.down_ms / 1000.0, "<guest> is down");
        else
            Log("[scene] the guest is up again");
        g_dn.shown = m.code;
    }
    if (m.code == R::kDownUp) {
        g_dn_ask.store(0);
        return;
    }
    if (m.request_no && m.request_no != g_dn.seen_ask) {
        g_dn.seen_ask = m.request_no;
        g_dn_ask.store(m.request_no);
        Log("[scene] the guest asks for your newest save (ask #%u, down %.0f s, %s): coop offers it", m.request_no, m.down_ms / 1000.0,
            m.area == R::kNoArea ? "area unknown" : R::AreaLabel(m.area));
    }
}

// Round 38 (G31), the host: her DOWN goes stale (no DOWN for kDownStaleMs: the link or her game stopped sending).
void DownHostTick(double now) {
    if (!g_dn.have || now - g_dn.rx_ms <= kDownStaleMs) return;
    g_dn.have = false;
    g_dn_ask.store(0);
    if (g_dn.shown != R::kDownUp) Log("[scene] the guest's down state went stale (no DOWN for %.0f s): the banner ends", kDownStaleMs / 1000.0);
    g_dn.shown = R::kDownUp;
}

// Stage C, defined with the pause calls below: the partner's PAUSE / RESUME / SKIP (game thread, from Drain).
void OnRemotePause(const R::PauseMsg& m, double now);
void OnRemoteResume(const R::ResumeMsg& m, double now);
void OnRemoteSkip(const R::SkipMsg& m, double now);

// More than two players, the host: his whole state goes out again, for a guest who begins to listen or who missed some of it. The others
// get it once more; all of it is absolute.
void SendStateAgain() {
    ++g_state_epoch;
    g_ln.sent_any = false;
    g_al.sent_any = false;
    g_stag.sent_any = false;
}
// A message of a further guest: what she takes, and her ask for a resync (the link lets nothing else of hers through:
// players_rules.hpp AcceptFromLater).
void OnLaterMessage(unsigned k, const std::uint8_t* b, std::size_t n, std::uint32_t gen) {
    if (k >= link::kMaxGuests || !link::RxCurrent(gen)) {
        ++g_ln.rx_stale;
        return;
    }
    LaterPeer& p = g_lp[k];
    if (gen != p.gen) p = LaterPeer{}, p.gen = gen;
    R::ScnHeader h;
    if (!R::DecodeScnHeader(b, n, h)) {
        ++g_ln.rx_bad;
        return;
    }
    if (h.type == R::kScnHello) {
        R::HelloMsg m;
        if (!R::DecodeHello(b, n, m) || m.role != 2) {
            ++g_ln.rx_bad;
            return;
        }
        if (!p.hello) Log("[scene] guest %u hello (caps 0x%X)", k + 1, m.caps);
        p.hello = true;
        p.peer = m;
    } else if (h.type == R::kScnCaps || h.type == R::kScnCaps3) {
        const bool three = h.type == R::kScnCaps3;
        std::uint32_t& mine = three ? p.caps3 : p.caps2;
        std::uint32_t c = 0;
        if (three ? !R::DecodeCaps3(b, n, c) : !R::DecodeCaps(b, n, c)) {
            ++g_ln.rx_bad;
            return;
        }
        if (c != mine) Log("[scene] guest %u caps%d 0x%X", k + 1, three ? 3 : 2, c);
        mine = c;
    } else if (h.type == R::kScnResync) {
        R::ResyncMsg m;
        if (!R::DecodeResync(b, n, m)) {
            ++g_ln.rx_bad;
            return;
        }
        if (!p.hello || g_cfg.role != 1) return;
        Log("[scene] cut resync: guest %u asks for a resync (your cut #%u: %s)%s", k + 1, m.cut_no, R::ResyncReasonName(m.reason),
            g_cfg.resync ? "" : ": not taken here (cut_resync=0)");
        if (g_cfg.resync) coop::HostCutResync(m.cut_no, static_cast<int>(m.reason), k);
    } else {
        ++g_ln.rx_reserved;
    }
}
// Each tick after the drain: who still listens, who began to, who missed something. True: a further guest is linked.
bool LaterTick() {
    bool up = false;
    if (link::Slots() > 1) {
        // The first guest's line was away for a moment and the others were told things meanwhile. (A new session of hers starts with her
        // HELLO: Drain.)
        const std::uint32_t resync = link::ResyncEpoch(0);
        if (resync != g_lp[0].resync && g_ln.peer_hello && g_ln.gen == link::Generation()) {
            Log("[scene] guest 1 missed some messages: your cutscene, area and story steps go out again");
            SendStateAgain();
        }
        g_lp[0].resync = resync;
    }
    for (unsigned k = 1; k < link::Slots(); ++k) {
        LaterPeer& p = g_lp[k];
        if (!link::SlotUp(k)) {
            if (p.ready) Log("[scene] guest %u is gone", k + 1);
            p.ready = false;
            continue;
        }
        up = true;
        if (const std::uint32_t gen = link::SlotGeneration(k); gen != p.gen) p = LaterPeer{}, p.gen = gen;
        const bool ready = p.hello && g_said_hello;
        const std::uint32_t resync = link::ResyncEpoch(k);
        if (ready && (!p.ready || resync != p.resync)) {
            Log("[scene] guest %u %s: your cutscene, area and story steps go out again", k + 1, p.ready ? "missed some messages" : "listens");
            SendStateAgain();
        }
        p.ready = ready;
        p.resync = resync;
    }
    return up;
}

void Drain(double now) {
    std::uint8_t b[link::kSceneMax];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    for (int i = 0; i < 32 && link::PopScene(b, sizeof(b), n, gen); ++i) {
        if (const unsigned k = link::RxSlot()) {
            OnLaterMessage(k, b, n, gen);
            continue;
        }
        // The message's generation is the authority (odradek_sync.cpp's rule): one of a newer link session (queued before the
        // 100 ms Generation() check moved on) starts that session here first, so its HELLO is not lost; only older ones are stale.
        if (static_cast<std::int32_t>(gen - g_ln.gen) < 0) {
            ++g_ln.rx_stale;
            continue;
        }
        if (gen != g_ln.gen) {
            NewGeneration(gen);
            g_ln.up = link::GetInfo().connected;
            g_ln.next_info_ms = now + 100;
        }
        R::ScnHeader h;
        if (!R::DecodeScnHeader(b, n, h)) {
            ++g_ln.rx_bad;
            continue;
        }
        if (h.type == R::kScnHello) {
            R::HelloMsg m;
            if (!R::DecodeHello(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_ln.rx_hello;
            const bool first = !g_ln.peer_hello;
            g_ln.peer_hello = true;
            g_ln.peer = m;
            if (first) Log("[session] peer: scene hello caps 0x%X, role %s", m.caps, RoleText(m.role));  // round 49 (M15 G132)
            if (first && !g_cfg.sync) {
                Log("[scene] partner hello (role %s, caps 0x%X): our cutscene_sync is 0, the presence stays off", RoleText(m.role), m.caps);
            } else if (first) {
                Log("[scene] partner hello (role %s, caps 0x%X): cutscene presence on", RoleText(m.role), m.caps);
                // Answer it once (per generation): our own hello may have been lost, and the partner stops resending once it has
                // one. Its hello proves channel 6 as its SEH1 beacon would. Then what we play now, at once.
                g_ln.beacon = true;
                SendHello(now);
                if (link::Slots() > 1) SendStateAgain();  // what went to the others before her HELLO passed her by
                if (g_ln.hello_sent) SendCut(now);
            }
        } else if (h.type == R::kScnCut) {
            R::CutMsg m;
            if (!R::DecodeCut(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_ln.rx_cut;
            if (g_ln.peer_hello) OnPartnerCut(m, now);
        } else if (h.type == R::kScnPause) {
            R::PauseMsg m;
            if (!R::DecodePause(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            if (g_ln.peer_hello) OnRemotePause(m, now);
        } else if (h.type == R::kScnResume) {
            R::ResumeMsg m;
            if (!R::DecodeResume(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            if (g_ln.peer_hello) OnRemoteResume(m, now);
        } else if (h.type == R::kScnSkip) {
            R::SkipMsg m;
            if (!R::DecodeSkip(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            if (g_ln.peer_hello) OnRemoteSkip(m, now);
        } else if (h.type == R::kScnStoryTag) {
            R::StoryTagMsg m;
            if (!R::DecodeStoryTag(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_stag.rx;
            if (g_ln.peer_hello && g_cfg.story_warn) {
                g_stag.have_peer = true;
                g_stag.peer = m;
                g_stag.peer_ms = now;
            }
        } else if (h.type == R::kScnArea) {
            R::AreaMsg m;
            if (!R::DecodeArea(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_al.rx;
            if (g_ln.peer_hello && g_cfg.section && g_cfg.role == 2) {  // Stage E: the host's area
                g_pa.have = true;
                g_pa.msg = m;
                g_pa.rx_ms = now;
                // round 33 S2: since when the host's settled area is this one
                const bool settled = m.area != R::kNoArea && m.pending == R::kNoArea && !(m.gs & R::kGsAreaChanging);
                if (!settled) {
                    g_pa.since_area = R::kNoArea;
                    g_pa.area_since = 0;
                } else if (g_pa.since_area != m.area || g_pa.area_since <= 0) {
                    g_pa.since_area = m.area;
                    g_pa.area_since = now;
                }
            }
        } else if (h.type == R::kScnCutPlan) {  // round 33 S3: the host's cutscene plan
            R::CutPlanMsg m;
            if (!R::DecodeCutPlan(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_ln.rx_plan;
            if (g_ln.peer_hello && g_cfg.role == 2) {
                cutmirror::NotePlan(storycat::FindDemoNet(m.net, m.kind == R::kPlanFact ? m.play : nullptr, storycat::kRowsMax), m.cut_no, now);  // r5 stage 4
                cutfollow::OnPlan(m, now);
            }
        } else if (h.type == R::kScnCutAsk) {  // GitHub issue #2: the guest's held trigger
            R::CutAskMsg m;
            if (!R::DecodeCutAsk(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            if (g_ln.peer_hello && g_cfg.role == 1) cutfollow::OnAsk(m, now);
        } else if (h.type == R::kScnCutAns) {  // GitHub issue #2: the host's answer to her CUTASK
            R::CutAnsMsg m;
            if (!R::DecodeCutAns(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            if (g_ln.peer_hello && g_cfg.role == 2) cutfollow::OnAns(m, now);
        } else if (h.type == R::kScnDown) {  // round 38 (G31): the guest's down state
            R::DownMsg m;
            if (!R::DecodeDown(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_dn.rx;
            if (g_ln.peer_hello && g_cfg.role == 1 && g_cfg.down_rejoin) OnGuestDown(m, now);
        } else if (h.type == R::kScnNode) {  // round 39 (G45): the host's mission graph steps
            R::NodeMsg m;
            if (!R::DecodeNode(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            if (g_ln.peer_hello && g_cfg.role == 2 && g_cfg.mission) missionwatch::OnHostNode(m, now);
        } else if (h.type == R::kScnCaps) {  // round 42 (the Hey relay): the partner's caps2
            std::uint32_t c2 = 0;
            if (!R::DecodeCaps(b, n, c2)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_ln.rx_caps;
            if (!g_ln.peer_caps || c2 != g_ln.peer_caps2) {
                Log("[scene] partner caps (caps2 0x%X)", c2);
                Log("[session] peer: caps2 0x%X", c2);  // round 49 (M15 G132): the session header
            }
            g_ln.peer_caps = true;
            g_ln.peer_caps2 = c2;
        } else if (h.type == R::kScnCaps3) {  // GitHub issue #2 r5 stage 3: the partner's caps3
            std::uint32_t c3 = 0;
            if (!R::DecodeCaps3(b, n, c3)) {
                ++g_ln.rx_bad;
                continue;
            }
            if (!g_ln.peer_caps3_seen || c3 != g_ln.peer_caps3) {
                Log("[scene] partner caps3 (caps3 0x%X)", c3);
                Log("[session] peer: caps3 0x%X", c3);
            }
            g_ln.peer_caps3_seen = true;
            g_ln.peer_caps3 = c3;
            ff::OnPeerCaps3(c3);  // friendly fire: the guest follows the host's bits
        } else if (h.type == R::kScnResync) {  // GitHub issue #2 r5 stage 3: the guest asks the host for a resync
            R::ResyncMsg m;
            if (!R::DecodeResync(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_ln.rx_resync;
            if (g_ln.peer_hello && g_cfg.role == 1) {
                Log("[scene] cut resync: the guest asks for a resync (your cut #%u: %s)", m.cut_no, R::ResyncReasonName(m.reason));
                if (g_cfg.resync) coop::HostCutResync(m.cut_no, static_cast<int>(m.reason));
                else Log("[scene] cut resync: not taken here (cut_resync=0)");
            }
        } else if (h.type == R::kScnFacts) {  // GitHub issue #2 r5 stage 4: the host's facts (the guest)
            R::FactsMsg m;
            if (!R::DecodeFacts(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_ln.rx_facts;
            if (g_ln.peer_hello && g_cfg.role == 2) cutmirror::OnFacts(m, now);
        } else if (h.type == R::kScnFhit) {  // friendly fire: the partner's strike on our Sam (friendly_fire.cpp gates and applies it)
            ++g_ln.rx_fhit;
            if (g_ln.peer_hello) ff::OnFhit(b, n);
        } else if (h.type == R::kScnFun) {  // Fun modes: the host's rule (the guest)
            if (g_ln.peer_hello && g_cfg.role == 2) fun::OnRule(b, n);
        } else if (h.type == R::kScnRoster) {  // more than two players: who is in the session (the guest; needs no HELLO)
            if (g_cfg.role != 2 || !roster::OnMessage(b, n, gen)) ++g_ln.rx_bad;
        } else if (h.type == R::kScnMovie) {  // GitHub issue #2 extra D3: the host's private-room flashback (the guest)
            moviefollow::MovieMsg m;
            if (!moviefollow::DecodeMovie(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_ln.rx_movie;
            if (g_ln.peer_hello && g_cfg.role == 2) moviefollow::OnMovie(m, now);
        } else if (h.type == R::kScnFactReq) {  // GitHub issue #2 r5 stage 4: the guest asks for the facts now (the host)
            std::uint32_t crc = 0;
            if (!R::DecodeFactReq(b, n, crc)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_ln.rx_factreq;
            if (g_ln.peer_hello && g_cfg.role == 1) cutmirror::OnFactReq(crc, now);
        } else if (h.type == R::kScnLike) {  // round 48 (M14 G123): the guest's likes, shown on the host
            R::LikeMsg m;
            if (!R::DecodeLike(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            if (g_ln.peer_hello && g_cfg.role == 1) likes::OnPartnerLike(m, gen, now);
            else if (g_ln.peer_hello && g_cfg.role == 2) likes::OnHostThanks(m, gen, now);  // friendly visits: the host's thank-you (kCap3VisitLike)
        } else if (h.type == R::kScnLook) {  // round 48 (M14 G120 / G128): the partner's look (its skeleton light, battery, wear, paint)
            R::LookMsg m;
            if (!R::DecodeLook(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            if (g_ln.peer_hello) plook::OnPartnerLook(m, gen, now);
        } else if (h.type == R::kScnSets) {  // round 48 (M14 G126): the partner's difficulty
            R::SetsMsg m;
            if (!R::DecodeSets(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            if (g_ln.peer_hello) setmatch::OnPartnerSets(m, gen, now);
        } else if (h.type == R::kScnFast) {  // round 41 (G57): the partner's fast travel
            R::FastMsg m;
            if (!R::DecodeFast(b, n, m)) {
                ++g_ln.rx_bad;
                continue;
            }
            ++g_fast.rx;
            if (g_ln.peer_hello && g_cfg.ft_follow) OnPartnerFast(m, now);
        } else {
            ++g_ln.rx_reserved;
        }
    }
}

void UpdateLocal(const Local& l, double now) {
    const std::uint8_t kind = l.kind;
    g_lc.gs = l.gs_ok ? (l.cur | l.req) : 0;
    g_lc.root = 0;  // round 33 S3: this tick's root only (a debounced tick below keeps none)
    g_lc.bound = g_lc.root_frame_ok = false;
    if (kind) g_lc.raw_ms = now;
    // A raw gap shorter than kCutFallMs (the one tick between back-to-back sequences): the last CUT stands unchanged (kind,
    // flags, GUID, frame), so the partner sees no end, no new cut number and no GUID change.
    else if (g_lc.kind && now - g_lc.raw_ms < R::kCutFallMs) return;
    if (kind == R::kCutscene && g_lc.kind && g_lc.kind != kind) {  // issue #2: the same cut runs on into a demo
        ++g_lc.seg_no;
        g_lc.seg_ms = now;
    }
    if (kind && !g_lc.kind) {
        ++g_lc.cut_no;
        g_lc.kind_since = now;
        std::memset(g_lc.last_guid, 0, 16);
        g_lc.guid_since = 0;
    }
    if (!kind) {
        std::memset(g_lc.last_guid, 0, 16);
        g_lc.guid_since = 0;
        g_lc.kind_since = 0;
    }
    g_lc.kind = kind;
    // Stage C: our pause open (the held guest's START toggles by it) and this guest held (the host's pause goes to it).
    g_lc.flags = static_cast<std::uint8_t>(R::FlagsOf(l.cur | l.req, l.bound) | (g_pause_open.load() ? R::kFlagPaused : 0) |
                                           (g_ep.held ? R::kFlagHeld : 0));
    std::uint8_t guid[16] = {};
    if (kind && l.bound) std::memcpy(guid, l.guid, 16);  // the GUID only counts inside a cutscene
    if (!R::GuidZero(guid) && !R::GuidEq(guid, g_lc.last_guid)) {
        std::memcpy(g_lc.last_guid, guid, 16);
        g_lc.guid_since = now;
    }
    std::memcpy(g_lc.guid, guid, 16);
    g_lc.frame = l.bound && l.frame_ok ? l.frame : 0;
    g_lc.stop = l.bound && l.frame_ok ? l.stop : 0;
    g_lc.bound = kind && l.bound && l.frame_ok;
    g_lc.root = g_lc.bound ? l.root : 0;
    g_lc.root_frame = 0;
    g_lc.root_frame_ok = g_lc.root && mem::Rd(g_lc.root + kSeqFrame, g_lc.root_frame);
    g_lc.area = l.area_ok ? l.area : 0xFFFF;
}

void PeerName(char* out, std::size_t cap) {
    out[0] = 0;
    std::uint32_t gen = 0;
    bool from_host = false;
    if (!link::PeerName(out, cap, &gen, &from_host)) out[0] = 0;
}

// Round 34: the section intro rule's inputs. This game's side: its last readable area, its arrival, its cutscene's start and GUID.
void IntroLocal(R::IntroIn& in) {
    in.local_guest = g_cfg.role == 2;
    in.host_save = g_cfg.host_save;
    in.local_area = g_intro.area;
    in.local_in_ms = g_intro.t.local_in_ms;
    in.local_cut_ms = g_lc.kind ? g_lc.kind_since : 0;
    std::memcpy(in.local_guid, g_lc.guid, 16);
}
// ... and the host's, live: its section start seen live, its fresh CUT.
R::IntroIn IntroNow(double now) {
    R::IntroIn in;
    IntroLocal(in);
    in.host_section = g_intro.t.section;
    in.host_in_ms = g_intro.t.host_in_ms;
    const bool cut = g_pc.have && g_pc.cut.kind != 0 && now - g_pc.rx_ms <= R::kPartnerStaleMs;
    in.host_cut_ms = cut ? g_pc.since : 0;
    if (cut) std::memcpy(in.host_guid, g_pc.cut.guid, 16);
    return in;
}

void Presence(double now) {
    const bool partner_cut = g_cfg.sync && g_ln.up && g_ln.peer_hello && g_pc.have && g_pc.cut.kind != 0 && now - g_pc.rx_ms <= R::kPartnerStaleMs;
    if (g_ep.on && !partner_cut && !g_ln.end_reason)
        g_ln.end_reason = !g_ln.up ? "link lost" : (g_pc.have && g_pc.cut.kind != 0) ? "no CUT for 3 s" : nullptr;
    R::StepIn in;
    in.now = now;
    in.partner_cut = partner_cut;
    in.kind = g_pc.cut.kind;
    std::memcpy(in.guid, g_pc.cut.guid, 16);
    in.partner_since = g_pc.since;
    // round 33 S3: a cutscene the cut follow started on both (cutfollow::LinkWindowMs) links within 30 s
    const bool both = partner_cut && g_lc.kind != 0;
    const double cut_window = cutfollow::LinkWindowMs(g_lc.cut_no, g_pc.cut.cut_no);
    const bool guid_linked = both && !g_ep.linked && R::Linked(g_lc.guid, g_lc.guid_since, g_pc.cut.guid, g_pc.guid_first, cut_window);
    // round 34: the guest's copy of the host's section intro (no root GUID, no CUTPLAN: each game's own begins at its arrival)
    const bool intro_linked = both && !g_ep.linked && !guid_linked && g_cfg.intro_link && R::IntroLinked(IntroNow(now));
    in.linked = both && (g_ep.linked || guid_linked || intro_linked);
    in.h.sync_on = g_cfg.sync;
    in.h.hold_on = g_cfg.hold;
    in.h.local_guest = g_cfg.role == 2;
    in.h.host_save = g_cfg.host_save;
    in.h.session = coop::Active() && coop::SessionRole() == 2;
    in.h.in_world = in.h.session && coop::WorldReady(nullptr);  // never held at the title screen or in a load
    in.h.link_up = g_ln.up;
    in.h.release_ms = g_cfg.hold_max_s * 1000.0;  // round 38 (G33): 0 = only the 10 min cap
    // Round 38 review fix (G33): the host down in the open world (no section of his, nor one this game is in): a banner only
    {
        const bool area_fresh = g_pa.have && now - g_pa.rx_ms <= R::kAreaStaleMs;
        in.h.host_down = g_cfg.role == 2 && g_host_down;
        in.h.linear = (area_fresh && g_pa.msg.phase != R::kSecOpen && g_pa.msg.section) || (g_lc.area != R::kNoArea && R::LinearArea(g_lc.area));
    }
    // v1.5.3: a terminal is each player's own: his terminal / delivery cut-ins hold nobody, and she is never held at one of hers.
    // The lift to and from the private room (class cut-in too) is cut_room_own's (in.h.room below).
    in.terminal_free = g_cfg.terminal_free;
    if (partner_cut && !R::GuidZero(in.guid)) {
        const storycat::RootRow* r = storycat::Root(storycat::FindRoot(in.guid));
        in.known = r && storycat::RootClassOf(*r) == storycat::kRootCutin && !storycat::RootRoomPassage(in.guid) ? R::CutKnown::cutin : R::CutKnown::other;
    }
    in.partner_terminal = sync::PartnerActivity(nullptr, nullptr, nullptr) == wire::Activity::terminal;
    in.h.local_terminal = (g_lc.gs & 0x3) != 0;  // TerminalOperation, TerminalOperationSimple
    // v1.5.3 (cut_room_own): the private room is each player's own: his room cutscene, or any while she is in hers, never holds her
    in.h.room = g_cfg.room_own && partner_cut && (g_mg.local_in || (g_pc.cut.flags & R::kFlagInRoom) != 0 || storycat::RootRoomPassage(g_pc.cut.guid));
    // Round 38 (G33): the player's 'Keep playing' for this cutscene (taken only while held: a stale press never counts later)
    if (g_keep_req.exchange(false)) {
        const char* src = g_keep_src.load();
        if (g_ep.on && g_ep.held) {
            g_ep.keep = true;
            Log("[scene] Keep playing chosen (%s) after %.1f s held: the guest's input is free, the banner stays", src, (now - g_hold_since) / 1000.0);
        } else {
            Log("[scene] Keep playing (%s) ignored: not held behind the host's cutscene", src);
        }
    }
    const bool was_held = g_ep.held;
    const bool was_on = g_ep.on;
    const R::StepOut o = R::StepEpisode(g_ep, in);
    const bool guest = g_cfg.role == 2;
    const char* who = guest ? "host" : "guest";
    char gt[40], nm[192];
    R::GuidText(in.guid, gt, sizeof(gt));
    CutTag(in.guid, nm, sizeof(nm));
    if (o.begin) {
        if (o.decision.what == R::Hold::hold) Log("[scene] host cutscene kind %d (guid %s): guest held%s", in.kind, gt, nm);
        else if (o.decision.what == R::Hold::none) Log("[scene] %s cutscene kind %d (guid %s): %s, not held%s", who, in.kind, gt, o.decision.why, nm);
        else if (guest) Log("[scene] host cutscene kind %d (guid %s): banner only (%s)%s", in.kind, gt, o.decision.why, nm);
        else Log("[scene] guest cutscene kind %d (guid %s): banner only (the host is never held)%s", in.kind, gt, nm);
    } else if (o.guid_changed) {
        Log("[scene] %s cutscene now kind %d (guid %s)%s", who, in.kind, gt, nm);
    }
    if (o.linked && intro_linked) {
        char gl[40];
        R::GuidText(g_lc.guid, gl, sizeof(gl));
        Log("[scene] linked (section intro, %s, begins %.1f s apart: the host's cut #%u, ours #%u; host guid %s, ours %s)", R::SectionName(g_intro.t.section),
            (g_lc.kind_since - g_pc.since) / 1000.0, g_pc.cut.cut_no, g_lc.cut_no, gt, gl);
    } else if (o.linked) {
        Log("[scene] linked (guid %s)%s", gt, nm);
    }
    if (o.linked) g_link_ms = now;
    if (!g_ep.linked) g_link_ms = 0;
    if (o.hold_on && !o.begin) Log("[scene] host cutscene kind %d (guid %s): guest held%s", in.kind, gt, nm);
    if (o.hold_on) g_hold_since = now;
    if (o.hold_off && !o.end)
        Log("[scene] guest released during the host's cutscene (%s, held %.1f s)", o.decision.why, (now - g_hold_since) / 1000.0);
    if (o.end) {
        const double s = o.lasted_ms / 1000.0;
        const char* why = g_ln.end_reason;
        if (was_held && !why) Log("[scene] host cutscene over (%.1f s): guest released", s);
        else if (was_held) Log("[scene] host cutscene ended by %s (%.1f s): guest released", why, s);
        else Log("[scene] %s cutscene over (%.1f s)%s%s", who, s, why ? ": " : "", why ? why : "");
    }
    if (!g_ep.on) g_ln.end_reason = nullptr;
    // the co-op view
    View v;
    if (g_ep.on && g_ep.what != R::Hold::none) {
        char name[64];
        PeerName(name, sizeof(name));
        const char* n = name[0] ? name : guest ? "The host" : "Your partner";
        const bool paused = g_mirror_ok && (g_pc.cut.flags & R::kFlagPaused) != 0;  // Stage C: the partner's pause is open
        // round 38 (G33): held with cutscene_hold_max_s: the seconds until she goes on; released by Keep playing: "you keep playing"
        const double secs = (now - g_ep.since) / 1000.0;
        const double go_in = g_ep.held && g_cfg.hold_max_s > 0 ? (secs < g_cfg.hold_max_s ? g_cfg.hold_max_s - secs : 0.0) : -1.0;
        R::BannerText(n, secs, g_ep.held, v.banner, sizeof(v.banner), paused, go_in, g_ep.kept);
        // round 40: the info log's line (no seconds, no pause flag); a held one says when it is over
        nrules::CutEventText(n, g_ep.held, g_ep.kept, g_cfg.hold_max_s, v.event, sizeof(v.event));
        if (g_ep.held) nrules::CutEndText(n, v.event_end, sizeof(v.event_end));
        v.hold = g_ep.held;
        v.keep_offer = g_ep.held;  // round 38: the F9 menu offers Keep playing
    }
    if (g_mx.by_partner && g_pause_open.load()) {  // Stage C: our pause, opened by the partner's
        char name[64];
        PeerName(name, sizeof(name));
        R::PausedByText(name[0] ? name : guest ? "the host" : "the guest", v.banner, sizeof(v.banner));
        std::snprintf(v.event, sizeof(v.event), "%s", v.banner);
        v.event_end[0] = 0;
    }
    std::snprintf(v.story, sizeof(v.story), "%s", g_stag.text);
    // Stage E: the host's linear section / moment, under a cutscene's banner; its hold adds to the cutscene's.
    if (g_gx.banner[0] && !v.banner[0]) {
        std::snprintf(v.banner, sizeof(v.banner), "%s", g_gx.banner);
        std::snprintf(v.event, sizeof(v.event), "%s", g_gx.event);
        v.section = true;
    }
    if (g_gx.out.what == R::Hold::hold) v.hold = true;
    // Round 38 (G31), the host: the guest is down (her fresh DOWN). It replaces "<guest> is in a cutscene": her death and the
    // Seam play as one (run 20261204-003245); only a pause the guest opened (the pause mirror's text) stays.
    if (!guest && g_cfg.down_rejoin && g_dn.have && g_dn.peer.code != R::kDownUp && !(g_mx.by_partner && g_pause_open.load())) {
        char name[64];
        PeerName(name, sizeof(name));
        if (g_dn.peer.code == R::kDownFaint)  // round 38 (G35)
            std::snprintf(v.banner, sizeof(v.banner), "%s fainted (knocked out)", name[0] ? name : "Your partner");
        else
            std::snprintf(v.banner, sizeof(v.banner), "%s is down (%s): %s", name[0] ? name : "Your partner", R::DownCodeName(g_dn.peer.code),
                          (g_dn.peer.flags & R::kDownWantsSave) ? "she rejoins you at your newest save" : "she rejoins you soon");
        std::snprintf(v.event, sizeof(v.event), "%s", v.banner);  // stable (round 40)
        v.event_end[0] = 0;
    }
    // Round 38 (G35), the guest: the regroup offer after the host's faint, or her own faint's "you are taken back" (not over a
    // cutscene hold's banner)
    if (guest && g_ft.text[0] && !v.hold) {
        std::snprintf(v.banner, sizeof(v.banner), "%s", g_ft.text);
        std::snprintf(v.event, sizeof(v.event), "%s", g_ft.event);
        v.event_end[0] = 0;
        v.section = false;
    }
    // Round 41 (G57): the partner's fast travel (the guest: the host's, "you are taken to them"; the host: the guest's own), one
    // stable line in the info log (the banner box is dev-only); not over a hold or the faint's line
    if (g_fast.text[0] && !v.hold && !(guest && g_ft.text[0])) {
        std::snprintf(v.banner, sizeof(v.banner), "%s", g_fast.text);
        std::snprintf(v.event, sizeof(v.event), "%s", g_fast.text);
        v.event_end[0] = 0;
        v.section = false;
    }
    bool changed = false;
    AcquireSRWLockExclusive(&g_view_lock);
    changed = (g_view.hold != v.hold) || ((g_view.banner[0] != 0) != (v.banner[0] != 0)) || std::strcmp(g_view.story, v.story) != 0 ||
              g_view.section != v.section || g_view.keep_offer != v.keep_offer || std::strcmp(g_view.event, v.event) != 0;
    g_view = v;
    ReleaseSRWLockExclusive(&g_view_lock);
    if (changed || was_held != g_ep.held || was_on != g_ep.on) coop::RefreshView();  // the hold's release at once
}

void LinkTick(double now) {
    if (g_cfg.role != 1 && g_cfg.role != 2) return;
    if (now >= g_ln.next_info_ms) {
        g_ln.next_info_ms = now + 100;
        const std::uint32_t gen = link::Generation();
        if (gen != g_ln.gen) NewGeneration(gen);
        g_ln.up = link::GetInfo().connected;
    }
    Drain(now);
    const bool later_up = LaterTick();
    if (!g_cfg.sync || (!g_ln.up && !later_up)) return;
    // for the further guests, once (the link gives it to every later one); it goes to the first guest too and he takes a second one
    if (later_up && !g_said_hello) SendHello(now);
    if (g_ln.up && !g_ln.beacon) {
        shotw::Beacon b;
        double age = 0;
        g_ln.beacon = shots::PeerBeacon(&b, &age);
        if (!g_ln.beacon && !g_ln.wait_logged) {
            g_ln.wait_logged = true;
            Log("[scene] waiting for the partner's SEH1 beacon (it proves channel 6) before the hello");
        }
    }
    if (g_ln.up && g_ln.beacon && (!g_ln.hello_sent || (!g_ln.peer_hello && g_ln.hellos < 3 && now - g_ln.hello_ms > 10000))) SendHello(now);
    if (g_ln.up && g_ln.hello_sent && !g_ln.peer_hello && !g_ln.silent_logged && now - g_ln.hello_ms > 30000) {
        g_ln.silent_logged = true;
        Log("[scene] no partner SCN1 hello after 30 s (its cutscene_sync is 0): the presence is off");
    }
    if (!(g_ln.up && g_ln.peer_hello && g_ln.hello_sent) && !LaterCan(0)) return;
    const R::CutMsg m = CurrentCut(now);
    if (!g_ln.sent_any || R::CutChanged(m, g_ln.last_sent) || (m.kind != 0 && now >= g_ln.next_cut_ms)) SendCut(now);
}

// ---------------------------------------------------------------- Stage D: STORYTAG (story_warn=1, host_save=0)
R::StoryTagMsg TagOf(const storyrules::Summary& s) {
    R::StoryTagMsg m;
    auto u16 = [](int x) { return static_cast<std::uint16_t>(x < 0 ? 0 : x > 0xFFFF ? 0xFFFF : x); };
    m.episode = s.episode >= 0 && s.episode <= 15 ? static_cast<std::uint8_t>(s.episode) : 0xFF;
    m.main_done = u16(s.main_done);
    m.sub_done = u16(s.sub_done);
    m.highest_order = u16(s.highest_done_order);
    m.done_crc = s.done_crc;
    return m;
}

int EpisodeOf(std::uint8_t e) { return e == 0xFF ? -1 : static_cast<int>(e); }

bool PeerCan(std::uint16_t cap);   // defined with the pause calls below
bool AnyCan(std::uint16_t cap);

void StoryTagTick(double now) {
    if (!g_cfg.story_warn || now < g_stag.next_cmp_ms) return;
    g_stag.next_cmp_ms = now + 1000;
    const bool peer_ok = AnyCan(R::kCapStoryTag);
    storyrules::Summary s;
    const bool mine = story::ReadNow(&s) && s.valid;
    R::StoryTagMsg me;
    if (mine) me = TagOf(s);
    if (mine && peer_ok) {
        const bool changed = !g_stag.sent_any || me.done_crc != g_stag.last_sent.done_crc || me.episode != g_stag.last_sent.episode;
        if (changed || now >= g_stag.next_send_ms) {
            std::uint8_t b[R::kScnStoryTagSize];
            if (Send(b, R::EncodeStoryTag(g_ln.seq, me, b, sizeof(b)))) {
                ++g_stag.tx;
                if (!g_stag.sent_any) Log("[story] story tag sent to the partner (episode %d, %u + %u done, done crc 0x%08X)", EpisodeOf(me.episode),
                                          me.main_done, me.sub_done, me.done_crc);
                g_stag.sent_any = true;
                g_stag.last_sent = me;
                g_stag.next_send_ms = now + 5000;
            }
        }
    }
    char text[160] = "";
    const bool fresh = peer_ok && g_stag.have_peer && now - g_stag.peer_ms < 15000;
    if (mine && fresh) {
        const R::StoryTagMsg& p = g_stag.peer;
        char name[64];
        PeerName(name, sizeof(name));
        const char* n = name[0] ? name : "your partner";
        if (me.done_crc != p.done_crc || me.episode != p.episode) {
            std::snprintf(text, sizeof(text), "Your story differs from %s's (episode %d vs %d, %u vs %u missions done)", n, EpisodeOf(me.episode),
                          EpisodeOf(p.episode), static_cast<unsigned>(me.main_done + me.sub_done), static_cast<unsigned>(p.main_done + p.sub_done));
            const std::uint64_t key = ((static_cast<std::uint64_t>(p.done_crc ^ (static_cast<std::uint32_t>(p.episode) << 24)) << 32) |
                                       (me.done_crc ^ (static_cast<std::uint32_t>(me.episode) << 24))) | 1ull;
            if (key != g_stag.logged) {
                g_stag.logged = key;
                Log("[story] differs from %s (theirs: episode %d, main %u, sub %u done, done crc 0x%08X; ours: episode %d, main %u, sub %u done, done "
                    "crc 0x%08X)",
                    n, EpisodeOf(p.episode), p.main_done, p.sub_done, p.done_crc, EpisodeOf(me.episode), me.main_done, me.sub_done, me.done_crc);
            }
        } else if (g_stag.logged) {
            g_stag.logged = 0;
            Log("[story] same as %s's again (episode %d, %u + %u done)", n, EpisodeOf(me.episode), me.main_done, me.sub_done);
        }
    }
    if (std::strcmp(text, g_stag.text) != 0) {
        std::snprintf(g_stag.text, sizeof(g_stag.text), "%s", text);
        coop::RefreshView();
    }
}

// ---------------------------------------------------------------- the probe (op 1)
struct Probe {
    bool on = false;
    double t0 = 0, last_frame_log = 0, frame_since = 0;
    bool have = false, stall_logged = false;
    Local last;
    std::uint32_t last_frame = 0;
} g_probe;

void LogLocal(const char* head, const Local& l, double now) {
    char gt[40], nm[192];
    R::GuidText(l.guid, gt, sizeof(gt));
    CutTag(l.guid, nm, sizeof(nm));
    Log("[scene] %s +%.3f s: gs cur 0x%llX req 0x%llX (kind %d %s) bound %d frame %u stop %u guid %s asleep %d visible %d scene_hide %d area %d "
        "self %d%s",
        head, (now - g_probe.t0) / 1000.0, static_cast<unsigned long long>(l.cur), static_cast<unsigned long long>(l.req), l.kind, R::KindName(l.kind),
        l.seq_ok ? (l.bound ? 1 : 0) : -1, l.frame, l.stop, gt, l.flags_ok ? ((l.flags & 0x100) ? 1 : 0) : -1, l.flags_ok ? ((l.flags & 0x2) ? 1 : 0) : -1,
        l.hide_ok ? l.scene_hide : -1, l.area_ok ? static_cast<int>(l.area) : -1, l.self_shown ? 1 : 0, nm);
}

bool Differs(const Local& a, const Local& b) {
    return a.cur != b.cur || a.req != b.req || a.seq_ok != b.seq_ok || a.bound != b.bound || a.stop != b.stop || std::memcmp(a.guid, b.guid, 16) != 0 ||
           ((a.flags ^ b.flags) & 0x102) != 0 || a.flags_ok != b.flags_ok || a.scene_hide != b.scene_hide || a.hide_ok != b.hide_ok ||
           a.area != b.area || a.area_ok != b.area_ok || a.self_shown != b.self_shown;
}

void ProbeTick(const Local& l, double now) {
    if (!g_probe.on) return;
    if (!g_probe.have || Differs(l, g_probe.last)) {
        LogLocal("probe", l, now);
        if (l.res && (!g_probe.have || std::memcmp(l.guid, g_probe.last.guid, 16) != 0)) {
            const char* sn = mem::RttiName(mem::RttiOf(l.seq));
            const char* rn = mem::RttiName(mem::RttiOf(l.root));
            const char* res = mem::RttiName(mem::RttiOf(l.res));
            const char* cn = storycat::CutName(l.guid);
            char rt[160];
            storycat::RootText(l.guid, rt, sizeof(rt));
            Log("[scene] probe: sequence 0x%llX (%s), root 0x%llX (%s, %d parent steps), resource 0x%llX (%s); root %s; cut %s", static_cast<unsigned long long>(l.seq),
                sn ? sn : "?", static_cast<unsigned long long>(l.root), rn ? rn : "?", l.steps, static_cast<unsigned long long>(l.res), res ? res : "?", rt,
                cn ? cn : "not in the catalogue");
        }
        g_probe.last = l;
        g_probe.have = true;
        g_probe.last_frame_log = now;
    } else if (l.bound && l.frame != g_probe.last_frame && now - g_probe.last_frame_log >= 500) {
        Log("[scene] probe +%.3f s: frame %u / %u", (now - g_probe.t0) / 1000.0, l.frame, l.stop);
        g_probe.last_frame_log = now;
    }
    if (l.bound && l.frame_ok) {
        if (l.frame != g_probe.last_frame) {
            g_probe.last_frame = l.frame;
            g_probe.frame_since = now;
            g_probe.stall_logged = false;
        } else if (!g_probe.stall_logged && g_probe.frame_since && now - g_probe.frame_since >= 300) {
            g_probe.stall_logged = true;
            Log("[scene] probe +%.3f s: frame stalled at %u / %u (%.0f ms)", (now - g_probe.t0) / 1000.0, l.frame, l.stop, now - g_probe.frame_since);
        }
    } else {
        g_probe.frame_since = 0;
    }
}

// ---------------------------------------------------------------- the pause (ops 2..4) and the hooks
void PauseBytes(char* out, std::size_t cap) {
    const std::uintptr_t dp = DemoPause(), ss = SkipState();
    std::snprintf(out, cap, "DemoPause 0x%llX +0x18 %d +0x21 %d +0x22 %d +0x28 %d +0x29 %d; skip state +0x18 %d +0x20 %d +0x21 %d +0x22 %d +0x28 %d; 630A %d",
                  static_cast<unsigned long long>(dp), B(dp ? dp + 0x18 : 0), B(dp ? dp + 0x21 : 0), B(dp ? dp + 0x22 : 0), B(dp ? dp + 0x28 : 0),
                  B(dp ? dp + 0x29 : 0), B(ss ? ss + 0x18 : 0), B(ss ? ss + 0x20 : 0), B(ss ? ss + 0x21 : 0), B(ss ? ss + 0x22 : 0),
                  B(ss ? ss + 0x28 : 0), SkipByte());
}

struct Follow {
    double at = 0;
    const char* what = nullptr;
} g_follow;

using FnOpen = void (*)(std::uintptr_t, std::uint8_t);
using FnVoid = void (*)();
using FnPage = void (*)(std::uintptr_t);
using FnThis = void (*)(std::uintptr_t);
using FnSeek = void (*)(std::uintptr_t, std::uint32_t);

bool CallOpen(std::uintptr_t dp, std::uint8_t mode) {
    __try {
        reinterpret_cast<FnOpen>(A(kPauseOpen))(dp, mode);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallVoid(std::uintptr_t va) {
    __try {
        reinterpret_cast<FnVoid>(A(va))();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallPage(std::uintptr_t menu_sys) {
    __try {
        reinterpret_cast<FnPage>(A(kPageFinished))(menu_sys);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

FnThis o_open = nullptr, o_close = nullptr;
FnVoid o_skip = nullptr;
FnSeek o_seek = nullptr;
volatile LONG g_seek_n = 0;
volatile LONG g_skip_seek_n = 0;  // round 34: seek-alls from the menu skip path 0x143574EA5 (a skip that ran)

const char* VtNote(std::uintptr_t self) { return mem::Q(self) == A(kDemoPauseVt) ? "" : ", NOT the DemoPause vtable"; }

// The game's original OnSkip, past our refusal (the guest's skip mirror): the trampoline when OnSkip is hooked.
bool CallSkipOriginal() {
    __try {
        if (o_skip) o_skip();
        else reinterpret_cast<FnVoid>(A(kOnSkip))();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool WriteByte(std::uintptr_t a, std::uint8_t v) {
    std::uint8_t probe = 0;
    if (!a || !mem::Rd(a, probe)) return false;
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(a) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The detours' events, for the game thread's tick (the UI may run OnOpen / OnClose / OnSkip on its own thread: the sends,
// the echo flags and the mirror state stay on the game thread).
enum class EvType : std::uint8_t { open, close, skip };
struct HookEv {
    EvType type = EvType::open;
    int kind = 0, b29 = 0, b630 = 0;
    long seek = 0;  // skip: the skip path's seek-all count before OnSkip ran (round 34: WatchTick)
};
SRWLOCK g_ev_lock = SRWLOCK_INIT;
HookEv g_ev[16];
int g_ev_n = 0;
volatile LONG g_ev_lost = 0;
void PushEv(const HookEv& e) {
    AcquireSRWLockExclusive(&g_ev_lock);
    if (g_ev_n < 16) g_ev[g_ev_n++] = e;
    else InterlockedIncrement(&g_ev_lost);
    ReleaseSRWLockExclusive(&g_ev_lock);
}
int TakeEv(HookEv (&out)[16]) {
    AcquireSRWLockExclusive(&g_ev_lock);
    const int n = g_ev_n;
    for (int i = 0; i < n; ++i) out[i] = g_ev[i];
    g_ev_n = 0;
    ReleaseSRWLockExclusive(&g_ev_lock);
    return n;
}

// The guest's Skip item, hidden while its skip is refused (section 45; [I] from the SkipMenu data source 0x143272C40: its two
// bindings read skip state +0x22 and +0x22 || +0x21, which OnOpen just set from the page kind). Unverified: logged.
void HideSkip(std::uintptr_t ss, const char* why) {
    const int b21 = B(ss + 0x21), b22 = B(ss + 0x22);
    if (b21 <= 0 && b22 <= 0) {
        Log("[scene] guest pause: Skip item left as is (skip state +0x21 %d +0x22 %d; %s)", b21, b22, why);
        return;
    }
    const bool ok = WriteByte(ss + 0x21, 0) && WriteByte(ss + 0x22, 0);
    Log("[scene] guest pause: Skip item %s (skip state +0x21 %d -> 0, +0x22 %d -> 0; %s; unverified)", ok ? "hidden" : "NOT hidden (write failed)", b21, b22, why);
}

void H_open(std::uintptr_t self) {
    const unsigned long long from = Va(_ReturnAddress());
    o_open(self);
    const std::uintptr_t ss = SkipState();
    const int kind = B(self + 0x28);
    if (g_cfg.probes)
        Log("[scene] hook OnOpen (0x%llX%s) from 0x%llX: kind +0x28 %d +0x18 %d +0x29 %d; skip state +0x20 %d +0x21 %d +0x22 %d; 630A %d",
            static_cast<unsigned long long>(self), VtNote(self), from, kind, B(self + 0x18), B(self + 0x29), B(ss ? ss + 0x20 : 0),
            B(ss ? ss + 0x21 : 0), B(ss ? ss + 0x22 : 0), SkipByte());
    g_pause_open.store(true);
    if (g_cfg.role == 2 && g_skipctl_ok && ss) {
        if (const char* why = g_skip_refuse.load()) HideSkip(ss, why);
    }
    HookEv e;
    e.type = EvType::open;
    e.kind = kind;
    PushEv(e);
}
void H_close(std::uintptr_t self) {
    const unsigned long long from = Va(_ReturnAddress());
    const int b29 = B(self + 0x29), b630 = SkipByte();  // before: OnClose clears +0x29 at its end
    o_close(self);
    if (g_cfg.probes)
        Log("[scene] hook OnClose (0x%llX%s) from 0x%llX: before +0x29 %d 630A %d; after +0x18 %d +0x29 %d 630A %d (%s)", static_cast<unsigned long long>(self),
            VtNote(self), from, b29, b630, B(self + 0x18), B(self + 0x29), SkipByte(), (b29 > 0 || b630 > 0) ? "looks like a skip" : "looks like a resume");
    g_pause_open.store(false);
    HookEv e;
    e.type = EvType::close;
    e.b29 = b29;
    e.b630 = b630;
    PushEv(e);
}
void H_skip() {
    const unsigned long long from = Va(_ReturnAddress());
    // Stage C: the guest's Skip is refused (the original not run) while its cutscene is linked to the host's, or always with
    // cutscene_guest_skip=never; the host's skip goes to the guest after the original (the tick sends SKIP).
    if (g_cfg.role == 2 && g_skipctl_ok) {
        if (const char* why = g_skip_refuse.load()) {
            InterlockedIncrement(&g_refused_n);
            Log("[scene] guest skip refused (%s)", why);
            return;
        }
    }
    const std::uintptr_t ss0 = SkipState();
    const int before = B(ss0 ? ss0 + 0x20 : 0);
    const long seek = g_skip_seek_n;
    o_skip();
    if (g_cfg.probes) {
        char t[300];
        PauseBytes(t, sizeof(t));
        Log("[scene] hook OnSkip from 0x%llX: skip state +0x20 before %d; after: %s", from, before, t);
    }
    HookEv e;
    e.type = EvType::skip;
    e.seek = seek;
    PushEv(e);
}
void H_seek(std::uintptr_t seq, std::uint32_t frame) {
    const unsigned long long from = Va(_ReturnAddress());
    o_seek(seq, frame);
    const LONG n = InterlockedIncrement(&g_seek_n);
    if (from == 0x143574EA5ull) InterlockedIncrement(&g_skip_seek_n);  // the menu skip's own path (the scene 4 / Skip item)
    // the SkipSequence event's two skip paths are always logged: 0x143574EA5 (menu, 630A) and 0x1435750B0 (hold release)
    if (n <= 40 || n % 200 == 0 || from == 0x143574EA5ull || from == 0x1435750B0ull) {
        const std::uintptr_t dp = DemoPause();
        Log("[scene] hook seek-all #%ld (seq 0x%llX frame %u) from 0x%llX: 630A %d DemoPause +0x18 %d +0x29 %d", n, static_cast<unsigned long long>(seq),
            frame, from, SkipByte(), B(dp ? dp + 0x18 : 0), B(dp ? dp + 0x29 : 0));
    }
}

bool Matches(const Site& s) { return mem::CodeMatches(A(s.va), s.sig); }
template <std::size_t N>
const Site* FirstMismatch(const Site (&sites)[N]) {
    for (const Site& s : sites)
        if (!Matches(s)) return &s;
    return nullptr;
}

bool Hook(std::uintptr_t va, void* detour, void** orig, const char* name) {
    void* target = reinterpret_cast<void*>(A(va));
    MH_STATUS st = MH_CreateHook(target, detour, orig);
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) Log("[scene] hook %s (0x%llX) off: %s", name, static_cast<unsigned long long>(va), MH_StatusToString(st));
    return st == MH_OK;
}

void InstallChecks() {
    // the sequence reads
    if (const Site* s = FirstMismatch(kDetectSites)) {
        std::snprintf(g_detect_off, sizeof(g_detect_off), "%s (0x%llX) byte check failed", s->name, static_cast<unsigned long long>(s->va));
    } else if (mem::RipTarget(A(kIsBound) + 0x31, 3, 7) != A(kSeqType) || mem::RipTarget(A(kIsBound) + 0x38, 1, 5) != A(kLookup)) {
        std::snprintf(g_detect_off, sizeof(g_detect_off), "IsBoundToSequence does not name the SequenceComponent type / the lookup");
    } else if (mem::RipTarget(A(kSetEndState) + 58, 1, 5) != A(kStreamRef)) {
        std::snprintf(g_detect_off, sizeof(g_detect_off), "SetEndState does not call the StreamingRef read");
    } else if (std::uint32_t ty = 0; !mem::Rd(A(kSeqType), ty)) {
        std::snprintf(g_detect_off, sizeof(g_detect_off), "the SequenceComponent type is unreadable");
    } else {
        g_detect_ok = true;
    }
    if (g_detect_ok)
        Log("[scene] sequence reads verified (Sam's SequenceComponent at +0x90 / +0x50; frame +0x378, stop +0x33C, root +0x450 - 0x20, "
            "resource +0x58, GUID +8)");
    else Log("[scene] sequence reads off (kind only, no GUID / bound / frame): %s", g_detect_off);
    if (Matches(kHideSite)) {
        g_hide_counter = mem::RipTarget(A(kIsRootVisible) + 10, 2, 7);
        std::int32_t v = 0;
        g_hide_ok = g_hide_counter && mem::Rd(g_hide_counter, v);
    }
    if (!g_hide_ok) Log("[scene] the scene-hide counter is off (IsRootVisible byte check)");
    // the pause
    if (const Site* s = FirstMismatch(kUiSites)) {
        std::snprintf(g_pause_off, sizeof(g_pause_off), "%s (0x%llX) byte check failed", s->name, static_cast<unsigned long long>(s->va));
    } else if (mem::RipTarget(A(kUigCheck), 3, 7) != A(kUigGlobal) || mem::RipTarget(A(kGetDemoPause) + 4, 1, 5) != A(kUigGetter) ||
               mem::RipTarget(A(kGetSkipState) + 4, 1, 5) != A(kUigGetter)) {
        std::snprintf(g_pause_off, sizeof(g_pause_off), "the UI globals getters do not name 0x%llX", static_cast<unsigned long long>(kUigGlobal));
    } else if (mem::Q(A(kDemoPauseVt) + 3 * 8) != A(kOnOpen) || mem::Q(A(kDemoPauseVt) + 5 * 8) != A(kOnClose)) {
        std::snprintf(g_pause_off, sizeof(g_pause_off), "the DemoPause vtable 0x%llX does not hold OnOpen / OnClose", static_cast<unsigned long long>(kDemoPauseVt));
    } else {
        g_ui_ok = true;
    }
    if (g_ui_ok) {
        g_open_ok = Matches(kOpenSite);
        g_continue_ok = Matches(kContinueSite) && mem::RipTarget(A(kOnContinue) + 4, 1, 5) == A(kUigGetter);
        g_skip_ok = Matches(kSkipSite) && mem::RipTarget(A(kOnSkip) + 4, 1, 5) == A(kUigGetter);
        g_page_ok = Matches(kPageSite) && Matches(kConfirmSite) && mem::RipTarget(A(kSkipConfirm), 3, 7) == A(kMenuSysGlobal) &&
                    mem::RipTarget(A(kSkipConfirm) + 18, 1, 5) == A(kPageFinished);
        g_byte_ok = Matches(kConfirmSite) && mem::RipTarget(A(kSkipConfirm) + 7, 2, 7) == A(kSkipByte);
        Log("[scene] pause sites: UI globals ok, open %s, OnContinue %s, OnSkip %s, PageFinished %s, skip byte 630A %s", g_open_ok ? "ok" : "OFF",
            g_continue_ok ? "ok" : "OFF", g_skip_ok ? "ok" : "OFF", g_page_ok ? "ok" : "OFF", g_byte_ok ? "ok" : "OFF");
    } else {
        Log("[scene] pause calls off: %s", g_pause_off);
    }
    // Stage E: the area manager's pending area (+0x4C, RequestSwitchArea's store; RequestAreaChange loads the global)
    if (const Site* s = FirstMismatch(kAreaSites))
        Log("[scene] area pending read off: %s (0x%llX) byte check failed (a section start is seen at its arrival only)", s->name,
            static_cast<unsigned long long>(s->va));
    else if (mem::RipTarget(A(kRequestAreaGlobalLoad), 3, 7) != A(kAreaMgrGlobal))
        Log("[scene] area pending read off: RequestAreaChange does not load the area manager 0x%llX", static_cast<unsigned long long>(kAreaMgrGlobal));
    else g_pending_ok = true;
}

void InstallHooks() {
    // The pause menu's OnOpen / OnClose / OnSkip: Stage C's pause mirror and skip control (a host_save=1 session), and the
    // P2 / P3 logging (hidden runs or dev_tools; the seek-all detour is the probes' alone). At start-up, never mid-game
    // (enabling a hook suspends every thread). Each one checks its own bytes and goes off alone.
    const char* what = g_cfg.probes ? "probe" : "pause";
    const char* state[4] = {"off", "off", "off", g_cfg.probes ? "off" : "not used"};
    if (!g_ui_ok) {
        Log("[scene] %s hooks off: the pause sites are not verified", what);
        return;
    }
    if (const Site* s = FirstMismatch(kOnOpenSites))
        Log("[scene] hook OnOpen off: %s (0x%llX) byte check failed", s->name, static_cast<unsigned long long>(s->va));
    else if ((g_hook_open = Hook(kOnOpen, reinterpret_cast<void*>(&H_open), reinterpret_cast<void**>(&o_open), "OnOpen")))
        state[0] = "on";
    if (const Site* s = FirstMismatch(kOnCloseSites))
        Log("[scene] hook OnClose off: %s (0x%llX) byte check failed", s->name, static_cast<unsigned long long>(s->va));
    else if ((g_hook_close = Hook(kOnClose, reinterpret_cast<void*>(&H_close), reinterpret_cast<void**>(&o_close), "OnClose")))
        state[1] = "on";
    if (!g_skip_ok) Log("[scene] hook OnSkip off: %s (0x%llX) byte check failed", kSkipSite.name, static_cast<unsigned long long>(kSkipSite.va));
    else if ((g_hook_skip = Hook(kOnSkip, reinterpret_cast<void*>(&H_skip), reinterpret_cast<void**>(&o_skip), "OnSkip")))
        state[2] = "on";
    if (!g_cfg.probes) {
    } else if (!Matches(kSeekSite)) {
        Log("[scene] hook seek-all off: %s (0x%llX) byte check failed", kSeekSite.name, static_cast<unsigned long long>(kSeekSite.va));
    } else if (Hook(kSeekAll, reinterpret_cast<void*>(&H_seek), reinterpret_cast<void**>(&o_seek), "seek-all")) {
        state[3] = "on";
        g_hook_seek = true;
    }
    Log("[scene] %s hooks: OnOpen %s, OnClose %s, OnSkip %s, seek-all %s", what, state[0], state[1], state[2], state[3]);
}

bool OpsAllowed() { return g_cfg.probes; }

// The skip's last step. OnSkip only arms it (skip state +0x20 |= 2); DemoPause's Update then shows the fade element for kinds
// 1 / 2 / 4 (kind 3 shows none), sets +0x29 = 1 and clears bit 2; the fade's end, OnFadeAnimationEnd 0x14310F700, is what
// sets 630A = 1 and calls PageFinished (its tail is kSkipConfirm). A kind-3 page never gets that call (run 20261128-124410:
// the scene stayed frozen with the page open), so once Update has run we do the tail ourselves: 630A = 1, PageFinished(menu
// system). The page closes, the frames resume, and the SkipSequence event's next tick consumes 630A (seek to the event's end
// frame, terminate). Kinds 1 / 2 / 4 get 1.5 s for the game's own fade end first.
struct SkipFinish {
    bool on = false;
    double t0 = 0;
    int kind = -1;
} g_skip_fin;
bool PutByte(std::uintptr_t va, std::uint8_t v) {
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(va) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void ArmSkipFinish(std::uintptr_t dp, double now) { g_skip_fin = {true, now, B(dp + 0x28)}; }
void SkipFinishTick(double now) {
    if (!g_skip_fin.on) return;
    const std::uintptr_t dp = DemoPause(), ss = SkipState();
    char t[300];
    if (!dp || B(dp + 0x18) <= 0) {
        PauseBytes(t, sizeof(t));
        Log("[scene] skip: the pause page closed by itself %.0f ms after OnSkip (kind %d): %s", now - g_skip_fin.t0, g_skip_fin.kind, t);
        g_skip_fin.on = false;
        return;
    }
    const bool updated = ss && (B(ss + 0x20) & 2) == 0 && B(dp + 0x29) == 1;
    // Kinds 1 / 2 / 4 show the fade element, and its end (OnFadeAnimationEnd) does more than our tail (the screen fade,
    // the e240 / e270 pair): only kind 3, which never gets that call, is finished by us; the others are watched.
    if (updated && g_skip_fin.kind == 3) {
        g_skip_fin.on = false;
        const std::uintptr_t ms = mem::Q(A(kMenuSysGlobal));
        if (!g_byte_ok || !g_page_ok || !ms) {
            Log("[scene] skip: the fade end's step is off (630A %s, PageFinished %s); the page stays open", g_byte_ok ? "ok" : "OFF", g_page_ok && ms ? "ok" : "OFF");
            return;
        }
        char before[300];
        PauseBytes(before, sizeof(before));
        const bool ok = PutByte(A(kSkipByte), 1) && CallPage(ms);
        PauseBytes(t, sizeof(t));
        Log("[scene] skip finished (630A = 1, PageFinished: the fade end's step) %s %.0f ms after OnSkip, kind %d: before %s; after %s", ok ? "called" : "FAULTED",
            now - g_skip_fin.t0, g_skip_fin.kind, before, t);
        g_follow = {now + 500, "the skip finish"};
    } else if (now - g_skip_fin.t0 > 3000) {
        g_skip_fin.on = false;
        PauseBytes(t, sizeof(t));
        Log("[scene] skip: %s within 3 s (kind %d): %s", updated ? "the fade end did not close the page" : "the pause did not process OnSkip", g_skip_fin.kind, t);
    }
}

// ---------------------------------------------------------------- Stage C: the pause mirror and the skip (section 45)
bool PeerCan(std::uint16_t cap) { return g_ln.up && g_ln.peer_hello && g_ln.hello_sent && (g_ln.peer.caps & cap) != 0; }
// ... or, for what the host tells everybody, a further guest does. With two players the same as PeerCan. AnyCan2 / AnyCan3: a CAPS / CAPS3 bit.
bool AnyCan(std::uint16_t cap) { return PeerCan(cap) || LaterCan(cap); }
bool AnyCan2(std::uint32_t bit) {
    return (g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps && (g_ln.peer_caps2 & bit) != 0) || LaterCan(0, bit);
}
bool AnyCan3(std::uint32_t bit) {
    return (g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps3_seen && (g_ln.peer_caps3 & bit) != 0) || LaterCan(0, 0, bit);
}

R::MirrorIn MirrorNow(double now) {
    R::MirrorIn in;
    in.pause_sync = g_cfg.pause_sync && g_mirror_ok;
    in.host_save = g_cfg.host_save;
    in.partner = AnyCan(R::kCapPause);
    in.others = LaterCan(R::kCapPause);
    in.local_cut = g_lc.kind != 0;
    in.local_cut_no = g_lc.cut_no;
    in.partner_cut = g_pc.have && g_pc.cut.kind != 0 && now - g_pc.rx_ms <= R::kPartnerStaleMs;
    in.partner_cut_no = g_pc.cut.cut_no;
    in.linked = g_ep.linked && in.local_cut;
    in.partner_held = g_pc.have && (g_pc.cut.flags & R::kFlagHeld) != 0;  // a held guest has no cutscene: its CUT only on change
    in.held = g_ep.held;
    in.pause_open = g_pause_open.load();
    in.menu_open = (g_lc.gs & (game::kGameStatePauseMenu | game::kGameStateSystemPause)) != 0;
    return in;
}

void SendPause(std::uint32_t cut_no, std::uint8_t kind, std::uint8_t flags) {
    R::PauseMsg m;
    m.cut_no = cut_no;
    m.kind = kind > R::kPageKindMax ? 0 : kind;
    m.flags = flags;
    std::uint8_t b[R::kScnPauseSize];
    if (Send(b, R::EncodePause(g_ln.seq, m, b, sizeof(b)))) ++g_mx.tx_pause;
}
void SendResume(std::uint32_t cut_no, std::uint8_t flags) {
    R::ResumeMsg m;
    m.cut_no = cut_no;
    m.flags = flags;
    std::uint8_t b[R::kScnResumeSize];
    if (Send(b, R::EncodeResume(g_ln.seq, m, b, sizeof(b)))) ++g_mx.tx_resume;
}
void SendSkip(std::uint32_t cut_no, const std::uint8_t (&guid)[16]) {
    R::SkipMsg m;
    m.cut_no = cut_no;
    std::memcpy(m.guid, guid, 16);
    std::uint8_t b[R::kScnSkipSize];
    if (Send(b, R::EncodeSkip(g_ln.seq, m, b, sizeof(b)))) ++g_mx.tx_skip;
}

// The DemoPause object for an open request (nullptr and why when there is none).
std::uintptr_t PauseTarget(const char** why) {
    if (!g_ui_ok || !g_open_ok) return *why = "the open request's byte check", 0;
    const std::uintptr_t dp = DemoPause();
    if (!dp) return *why = "no DemoPause object (the UI is not up)", 0;
    if (mem::Q(dp) != A(kDemoPauseVt)) return *why = "UIG +0x298 is not a DemoPause (vtable)", 0;
    return dp;
}

// `seek`: the skip path's seek-all count before OnSkip ran (a later one says the skip ran: round 34, WatchTick).
void StartWatch(double now, const char* who, long seek) {
    g_mx.watch = true;
    g_mx.watch_at = now + R::kSkipCheckMs;
    g_mx.watch_who = who;
    g_mx.watch_cut_no = g_lc.cut_no;
    std::memcpy(g_mx.watch_guid, g_lc.guid, 16);
    g_mx.watch_seek = seek;
}

void OnRemotePause(const R::PauseMsg& m, double now) {
    ++g_mx.rx_pause;
    const R::MirrorIn in = MirrorNow(now);
    const R::Decision d = R::RemotePauseOpens(in, m);
    const char* held = (m.flags & R::kPauseHeld) ? ", held" : "";
    if (!d.act) {
        if (!in.local_cut && in.partner_cut && R::MirrorGate(in).act)
            Log("[scene] partner paused its cutscene (cut #%u, kind %d): no cutscene here, the banner says so", m.cut_no, m.kind);
        else Log("[scene] partner PAUSE (cut #%u, kind %d%s): ignored (%s)", m.cut_no, m.kind, held, d.why);
        return;
    }
    const char* why = "";
    const std::uintptr_t dp = PauseTarget(&why);
    if (!dp) return Log("[scene] partner PAUSE (cut #%u%s): cannot open the pause here (%s)", m.cut_no, held, why);
    g_mx.echo_open_until = now + R::kEchoMs;
    g_mx.echo_for_skip = false;
    const bool ok = CallOpen(dp, 3);
    if (!ok) g_mx.echo_open_until = 0;
    Log("[scene] partner PAUSE (cut #%u%s; %s): opening the pause (kind 3)%s", m.cut_no, held, d.why, ok ? "" : ": the open FAULTED");
}

void OnRemoteResume(const R::ResumeMsg& m, double now) {
    ++g_mx.rx_resume;
    const R::MirrorIn in = MirrorNow(now);
    const R::Decision d = R::RemoteResumeCloses(in, m);
    const char* held = (m.flags & R::kPauseHeld) ? ", held" : "";
    if (!d.act) {
        if (!in.local_cut && in.partner_cut && R::MirrorGate(in).act) Log("[scene] partner resumed its cutscene (cut #%u)", m.cut_no);
        else Log("[scene] partner RESUME (cut #%u%s): ignored (%s)", m.cut_no, held, d.why);
        return;
    }
    if (!g_continue_ok) return Log("[scene] partner RESUME (cut #%u%s): cannot close the pause here (OnContinue's byte check)", m.cut_no, held);
    g_mx.echo_close_until = now + R::kEchoMs;
    const bool ok = CallVoid(kOnContinue);
    if (!ok) g_mx.echo_close_until = 0;
    Log("[scene] partner RESUME (cut #%u%s; %s): closing the pause (OnContinue)%s", m.cut_no, held, d.why, ok ? "" : ": FAULTED");
}

// The guest's skip mirror of the host's skip (proven: runs 144915 / 145212): our pause first (kind 3, an echo with no "Paused
// by" banner), then OnSkip past our refusal 300 ms after it opened and the 3 s check (SkipMirrorTick, WatchTick). The caller
// checked g_skipctl_ok and that no skip is under way. nullptr: started (`*open`: the pause was already open); else why not.
const char* StartSkipMirror(double now, bool* open, const char* who = "host skipped") {
    g_mx.skip_who = who;
    g_mx.skip_cut_no = g_lc.cut_no;
    std::memcpy(g_mx.skip_guid, g_lc.guid, 16);
    *open = g_pause_open.load();
    if (*open) {
        g_mx.skip_phase = 2;
        g_mx.skip_t = g_mx.open_since;
        return nullptr;
    }
    const char* why = "";
    const std::uintptr_t dp = PauseTarget(&why);
    if (!dp) return why;
    g_mx.echo_open_until = now + R::kEchoMs;
    g_mx.echo_for_skip = true;
    if (!CallOpen(dp, 3)) {
        g_mx.echo_open_until = 0;
        return "the pause open FAULTED";
    }
    g_mx.skip_phase = 1;
    g_mx.skip_t = now;
    return nullptr;
}

// Round 34: is this game following into the host's section (its area follow awaits / runs / settles for it)?
bool IntroFollowing(std::uint16_t section) {
    if (!section) return false;
    if (g_af.st.awaiting && g_af.st.target == section) return true;
    return (g_af.stage == R::FollowStage::settling || g_af.stage == R::FollowStage::running) && g_af.target == section;
}

// Round 34: the host's SKIP that RemoteSkipApplies refused (the section intro has no root GUID): kept for this game's copy
// of the host's section intro (R::IntroSkipKeep)? false: not this rule's (the caller logs the plain refusal).
bool IntroKeep(const R::SkipMsg& m, double now, const char* why, const char* gt, const char* gl, const char* nm) {
    if (!g_cfg.intro_link) return false;
    const R::IntroIn in = IntroNow(now);
    const R::Decision k = R::IntroSkipKeep(in, IntroFollowing(in.host_section), m.cut_no, g_pc.cut.cut_no);
    if (!k.act) {
        Log("[scene] host skipped (cut #%u, guid %s%s): ignored here (%s; ours kind %d guid %s; section intro: %s)", m.cut_no, gt, nm, why, g_lc.kind, gl, k.why);
        return true;
    }
    if (!g_skipctl_ok) {
        Log("[scene] host skipped (guid %s%s): NOT skipped here (the OnSkip detour is off)", gt, nm);
        return true;
    }
    if (g_intro.kept) Log("[scene] section intro: the host's skip (cut #%u) replaced by its newer one", g_intro.kept_cut_no);
    g_intro.kept = true;
    g_intro.kept_ms = now;
    g_intro.kept_cut_no = m.cut_no;
    g_intro.kept_no = g_intro.t.live_no;
    g_intro.kept_section = in.host_section;
    g_intro.kept_host_in = in.host_in_ms;
    g_intro.kept_host_cut = in.host_cut_ms;
    std::memcpy(g_intro.kept_guid, in.host_guid, 16);
    g_intro.wait_why = nullptr;
    Log("[scene] section intro: the host skipped its intro (cut #%u, %s, section #%u; its cutscene began %.1f s after its arrival): kept for this "
        "game's copy (%s)",
        m.cut_no, R::SectionName(in.host_section), g_intro.kept_no, (in.host_cut_ms - in.host_in_ms) / 1000.0, k.why);
    return true;
}

void OnRemoteSkip(const R::SkipMsg& m, double now) {
    ++g_mx.rx_skip;
    char gt[40], gl[40], nm[192];
    R::GuidText(m.guid, gt, sizeof(gt));
    R::GuidText(g_lc.guid, gl, sizeof(gl));
    CutTag(m.guid, nm, sizeof(nm));
    const R::Decision d = R::RemoteSkipApplies(g_cfg.role == 2, g_cfg.host_save, g_lc.kind != 0, g_lc.guid, m);
    if (!d.act) {
        // round 18 (B1): her rootless copy of that host cut (no root GUID, Sam not bound now, her game in a cutscene state): the
        // dead-copy escape's host-skip trigger (cut_follow.cpp DeadTick) instead of "ignored here"
        double ago = 0;
        if (g_cfg.role == 2 && g_cfg.host_save && g_lc.kind != 0 && R::GuidZero(g_lc.guid) && cutfollow::DeadHostSkip(m.cut_no, now, &ago))
            return Log("[scene] host skipped (cut #%u, guid %s%s): her rootless copy of that cut (no root GUID here, started %.1f s ago): the dead-copy escape",
                       m.cut_no, gt, nm, ago);
        if (g_cfg.role == 2 && g_cfg.host_save && IntroKeep(m, now, d.why, gt, gl, nm)) return;
        return Log("[scene] host skipped (cut #%u, guid %s%s): ignored here (%s; ours kind %d guid %s)", m.cut_no, gt, nm, d.why, g_lc.kind, gl);
    }
    if (!g_skipctl_ok) return Log("[scene] host skipped (guid %s%s): NOT skipped here (the OnSkip detour is off)", gt, nm);
    if (g_mx.skip_phase) return Log("[scene] host skipped (guid %s%s): a skip is already under way here", gt, nm);
    bool open = false;
    if (const char* why = StartSkipMirror(now, &open)) return Log("[scene] host skipped (guid %s%s): NOT skipped here (%s)", gt, nm, why);
    Log("[scene] host skipped (cut #%u, guid %s%s): skipping here too (%s)", m.cut_no, gt, nm, open ? "the pause is open" : "opening the pause first");
}

// Round 34: the kept SKIP, each tick (R::IntroSkipDue on the kept host fields: it still runs after the host's CUT ended).
void IntroSkipTick(double now) {
    if (!g_intro.kept) return;
    if (g_intro.t.live_no != g_intro.kept_no) {
        g_intro.kept = false;
        return Log("[scene] section intro: the host's skip (cut #%u) dropped (the host left its section #%u)", g_intro.kept_cut_no, g_intro.kept_no);
    }
    R::IntroIn in;
    IntroLocal(in);
    in.host_section = g_intro.kept_section;
    in.host_in_ms = g_intro.kept_host_in;
    in.host_cut_ms = g_intro.kept_host_cut;
    std::memcpy(in.host_guid, g_intro.kept_guid, 16);
    const char* why = "";
    R::KeptSkip k = R::IntroSkipDue(in, g_intro.kept_ms, now, &why);
    // never into a load, nor over another skip under way here
    if (k == R::KeptSkip::run && g_intro.loading) k = R::KeptSkip::wait, why = "a load runs here";
    if (k == R::KeptSkip::run && g_mx.skip_phase) k = R::KeptSkip::wait, why = "a skip is already under way here";
    if (k == R::KeptSkip::wait) {
        if (why != g_intro.wait_why) Log("[scene] section intro: the host's skip (cut #%u) waits (%s)", g_intro.kept_cut_no, why);
        g_intro.wait_why = why;
        return;
    }
    g_intro.kept = false;
    if (k == R::KeptSkip::drop) return Log("[scene] section intro: the host's skip (cut #%u) dropped (%s)", g_intro.kept_cut_no, why);
    const double in_s = (now - g_lc.kind_since) / 1000.0, after_s = (now - g_intro.kept_ms) / 1000.0;
    bool open = false;
    if (const char* fail = StartSkipMirror(now, &open))
        return Log("[scene] section intro: the host's skip (cut #%u) NOT applied here (%s; this game's cut #%u, %.1f s in)", g_intro.kept_cut_no, fail, g_lc.cut_no,
                   in_s);
    Log("[scene] section intro: the host's skip (cut #%u) applies to this game's copy (cut #%u, %.1f s in, %.1f s after the SKIP): skipping here too (%s)",
        g_intro.kept_cut_no, g_lc.cut_no, in_s, after_s, open ? "the pause is open" : "opening the pause first");
}

// The detours' events: our pause opened / closed, our skip ran.
void OnHookEvents(double now) {
    HookEv ev[16];
    const int n = TakeEv(ev);
    for (int i = 0; i < n; ++i) {
        const HookEv& e = ev[i];
        const R::MirrorIn in = MirrorNow(now);
        // OnSkip ran (a refused one pushes no event): a kind-3 page never gets the game's fade end, so arm our finish
        if (e.type == EvType::skip) {
            if (const std::uintptr_t dp = DemoPause()) ArmSkipFinish(dp, now);
        }
        if (e.type == EvType::open) {
            g_mx.open_since = now;
            const bool echo = g_mx.echo_open_until > 0 && now <= g_mx.echo_open_until;
            if (echo) {
                g_mx.echo_open_until = 0;
                g_mx.by_partner = !g_mx.echo_for_skip;
                if (g_mx.echo_for_skip) Log("[scene] host skipped: pause page opened here for the skip (kind %d)", e.kind);
                else Log("[scene] partner paused: pause page opened (kind %d)", e.kind);
                continue;
            }
            g_mx.by_partner = false;
            if (!g_mirror_ok) continue;
            const R::Decision d = R::LocalOpenSends(in, false);
            if (d.act) {
                SendPause(g_lc.cut_no, static_cast<std::uint8_t>(e.kind < 0 ? 0 : e.kind), 0);
                Log("[scene] local pause (kind %d, cut #%u): PAUSE sent (%s)", e.kind, g_lc.cut_no, d.why);
            } else {
                Log("[scene] local pause (kind %d, cut #%u): not sent (%s)", e.kind, g_lc.cut_no, d.why);
            }
        } else if (e.type == EvType::close) {
            const bool skip_bytes = e.b29 > 0 || e.b630 > 0;
            const bool echo = g_mx.echo_close_until > 0 && now <= g_mx.echo_close_until;
            if (echo) g_mx.echo_close_until = 0;
            g_mx.by_partner = false;
            if (!g_mirror_ok) continue;
            const R::Decision d = R::LocalCloseSends(in, echo, skip_bytes);
            if (d.act) {
                SendResume(g_lc.cut_no, 0);
                Log("[scene] local resume (cut #%u): RESUME sent (%s)", g_lc.cut_no, d.why);
            } else if (echo) {
                Log("[scene] partner resumed: pause page closed");
            } else if (skip_bytes) {
                Log("[scene] pause closed by a skip (+0x29 %d, 630A %d): no RESUME", e.b29, e.b630);
            } else {
                Log("[scene] local resume (cut #%u): not sent (%s)", g_lc.cut_no, d.why);
            }
        } else if (g_cfg.role == 1 && g_skipctl_ok) {
            char gt[40], nm[192];
            R::GuidText(g_lc.guid, gt, sizeof(gt));
            CutTag(g_lc.guid, nm, sizeof(nm));
            const char* why = !g_cfg.host_save ? "host_save=0" : g_lc.kind == 0 ? "no cutscene here" : !AnyCan(R::kCapSkip) ? "no partner with the skip"
                              : g_cfg.skip_relay_test ? "cut_skip_relay_test=1 (a hidden-run test: the skip does not reach the guest)"
                                                      : nullptr;
            if (!why) {
                SendSkip(g_lc.cut_no, g_lc.guid);
                Log("[scene] host skip (cut #%u, guid %s%s): SKIP sent", g_lc.cut_no, gt, nm);
            } else {
                Log("[scene] host skip (cut #%u, guid %s%s): not sent (%s)", g_lc.cut_no, gt, nm, why);
            }
            if (g_lc.kind) StartWatch(now, "host skip", e.seek);
        } else if (g_cfg.role == 2 && g_skipctl_ok) {
            const R::Decision d = R::MaySkip(static_cast<R::GuestSkip>(g_cfg.guest_skip), true, g_cfg.host_save, g_ep.linked && g_lc.kind != 0);
            Log("[scene] guest skip allowed (%s)", d.why);
            if (g_lc.kind) StartWatch(now, "guest skip", e.seek);
        }
    }
}

// The held guest's START (the hold keeps it from the game; input::RidePadButtons records the pad before that) and the
// scene 5 / 6 debug actions: PAUSE / RESUME to the host, for the host's cutscene.
bool SendHeld(R::Press p, const char* src, double now) {
    const R::MirrorIn in = MirrorNow(now);
    if (p == R::Press::none || !R::MirrorGate(in).act || !in.held || !in.partner_cut) return false;
    if (p == R::Press::pause) SendPause(g_pc.cut.cut_no, 0, R::kPauseHeld);
    else SendResume(g_pc.cut.cut_no, R::kPauseHeld);
    Log("[scene] held: %s: %s sent to the host (its cut #%u)", src, p == R::Press::pause ? "PAUSE" : "RESUME", g_pc.cut.cut_no);
    return true;
}
void HeldPressTick(double now) {
    if (!g_mirror_ok || g_cfg.role != 2) return;
    const bool held = g_ep.held && overlay::input::WaitBlocked();
    const bool down = held && (overlay::input::RidePadButtons(300) & kPadStart) != 0;
    if (down && !g_mx.start_prev && now - g_mx.press_ms >= R::kPressGapMs) {
        g_mx.press_ms = now;
        const R::MirrorIn in = MirrorNow(now);
        const R::Press p = R::HeldPress(in, (g_pc.cut.flags & R::kFlagPaused) != 0);
        if (!SendHeld(p, "START", now)) Log("[scene] held: START: nothing sent (%s)", R::MirrorGate(in).act ? "the host is not in a cutscene" : R::MirrorGate(in).why);
    }
    g_mx.start_prev = down;
}

void SkipMirrorTick(double now) {
    char gt[40];
    R::GuidText(g_mx.skip_guid, gt, sizeof(gt));
    const char* who = g_mx.skip_who ? g_mx.skip_who : "host skipped";
    if (g_mx.skip_phase == 1) {
        if (g_pause_open.load()) {
            g_mx.skip_phase = 2;
            g_mx.skip_t = now;
        } else if (now - g_mx.skip_t > R::kSkipOpenWaitMs) {
            g_mx.skip_phase = 0;
            Log("[scene] %s: NOT skipped here (the pause did not open within 2 s; guid %s)", who, gt);
        }
    }
    if (g_mx.skip_phase == 2 && now - g_mx.skip_t >= R::kSkipSettleMs) {
        g_mx.skip_phase = 0;
        if (!g_pause_open.load()) Log("[scene] %s: the pause closed before OnSkip (guid %s): OnSkip not called", who, gt);
        const long seek = g_skip_seek_n;
        const bool ok = g_pause_open.load() && CallSkipOriginal();
        if (ok) {
            Log("[scene] %s: OnSkip called here (guid %s)", who, gt);
            if (const std::uintptr_t dp = DemoPause()) ArmSkipFinish(dp, now);  // CallSkipOriginal skips the detour
        } else if (g_pause_open.load()) Log("[scene] %s: OnSkip FAULTED here (guid %s)", who, gt);
        g_mx.watch = true;
        g_mx.watch_at = now + R::kSkipCheckMs;
        g_mx.watch_who = who;
        g_mx.watch_cut_no = g_mx.skip_cut_no;
        std::memcpy(g_mx.watch_guid, g_mx.skip_guid, 16);
        g_mx.watch_seek = seek;
    }
}

void WatchTick(double now) {
    if (!g_mx.watch || now < g_mx.watch_at) return;
    g_mx.watch = false;
    char gt[40], nm[192];
    R::GuidText(g_mx.watch_guid, gt, sizeof(gt));
    CutTag(g_mx.watch_guid, nm, sizeof(nm));
    const bool landed = R::SkipLanded(g_mx.watch_cut_no, g_mx.watch_guid, g_lc.kind, g_lc.cut_no, g_lc.guid);
    // Round 34 (run 20261128-212618): a skip that worked leaves the cutscene state on for ~34 s (the scene's remainder, then a
    // bound tail), so "still plays after 3 s" is no proof of a failure. The skip's own seek-all (the menu skip path
    // 0x143574EA5, ~140 ms after OnSkip; the probes' detour) is: counted as the skip having run.
    const bool seeked = g_hook_seek && g_skip_seek_n != g_mx.watch_seek;
    if (std::strcmp(g_mx.watch_who, "host skipped") == 0) {
        if (landed) Log("[scene] host skipped: skipped here too (guid %s%s; now kind %d, cut #%u)", gt, nm, g_lc.kind, g_lc.cut_no);
        else if (seeked)
            Log("[scene] host skipped: skipped here too (the skip path's seek-all ran; the cutscene state is still on: guid %s%s, kind %d, cut #%u)", gt, nm,
                g_lc.kind, g_lc.cut_no);
        else Log("[scene] host skipped: NOT skipped here after 3 s (guid %s%s; frame %u / %u)", gt, nm, g_lc.frame, g_lc.stop);
    } else {
        if (landed) Log("[scene] %s: the cutscene ended here within 3 s (guid %s%s; now kind %d, cut #%u)", g_mx.watch_who, gt, nm, g_lc.kind, g_lc.cut_no);
        else if (seeked)
            Log("[scene] %s: the cutscene still plays here after 3 s (guid %s%s; frame %u / %u), but the skip ran (the skip path's seek-all)", g_mx.watch_who,
                gt, nm, g_lc.frame, g_lc.stop);
        else Log("[scene] %s: the cutscene still plays here after 3 s (guid %s%s; frame %u / %u)", g_mx.watch_who, gt, nm, g_lc.frame, g_lc.stop);
    }
}

void MirrorTick(double now) {
    if (!g_hook_open && !g_hook_close && !g_hook_skip) return;
    OnHookEvents(now);
    if (g_mx.echo_open_until > 0 && now > g_mx.echo_open_until) {
        g_mx.echo_open_until = 0;
        Log("[scene] %s: no OnOpen within 2 s (the game did not open the pause)", g_mx.echo_for_skip ? "host skipped" : "partner PAUSE");
    }
    if (g_mx.echo_close_until > 0 && now > g_mx.echo_close_until) {
        g_mx.echo_close_until = 0;
        Log("[scene] partner RESUME: no OnClose within 2 s (the pause stays open)");
    }
    HeldPressTick(now);
    IntroSkipTick(now);  // round 34: the host's SKIP kept for this game's copy of its section intro
    SkipMirrorTick(now);
    WatchTick(now);
}

// After Presence: the guest's OnSkip refusal for the detour (and the Skip item's hiding at the next OnOpen).
void SkipRuleTick() {
    if (!g_skipctl_ok || g_cfg.role != 2) return;
    const R::Decision d = R::MaySkip(static_cast<R::GuestSkip>(g_cfg.guest_skip), true, g_cfg.host_save, g_ep.linked && g_lc.kind != 0);
    g_skip_refuse.store(d.act ? nullptr : d.why);
}

void FollowTick(double now) {
    SkipFinishTick(now);
    if (!g_follow.what || now < g_follow.at) return;
    char t[300];
    PauseBytes(t, sizeof(t));
    Log("[scene] 0.5 s after %s: %s", g_follow.what, t);
    g_follow.what = nullptr;
}

// ---------------------------------------------------------------- Stage E: linear sections (design section 7, section 46)
int Ar(std::uint16_t a) { return a == R::kNoArea ? -1 : static_cast<int>(a); }

// Round 34: this game is in a load or its setup: the host's kSecIn test (HostSectionTick), for the guest's arrival (the area
// manager already names the target area during the load and the loading screen's Accept wait; coop::WorldReady is "the
// player entity stable 5 s", not "the load is over": run 20261128-211912, true 6.5 s before the Accept). Review fix: also the
// switch itself (AreaChanging bit 29; the pending area is read only under it) and the loading screen's Accept wait
// (WaitCloseLoadingScreen bit 41, cleared by OnPressAccept; story_jump.cpp's Accept test sees Loading clear then).
bool LocalLoading(const Local& l) {
    constexpr std::uint64_t kLoadBits = (1ull << 22) | (1ull << 26) | R::kGsAreaChanging | (1ull << 41);  // Loading, Setup, AreaChanging, WaitCloseLs
    return !l.gs_ok || game::LoadOrSetup(nullptr, nullptr) != nullptr || ((l.cur | l.req) & kLoadBits) != 0;
}

// The area manager's pending area (RequestSwitchArea's store): kNoArea when none or its check failed.
std::uint16_t ReadPending() {
    if (!g_pending_ok) return R::kNoArea;
    const std::uintptr_t mgr = mem::Q(A(kAreaMgrGlobal));
    std::uint16_t p = R::kNoArea;
    return mgr && mem::Rd(mgr + kAreaMgrPending, p) ? p : R::kNoArea;
}

void BitsText(std::uint64_t gs, char* out, std::size_t cap) {
    static const struct {
        std::uint64_t bit;
        const char* name;
    } kBits[] = {{R::kGsSubspace, "Subspace"},          {R::kGsKnotSpace, "KnotSpace"},          {R::kGsGameOver, "GameOver"},
                 {R::kGsBossBattle, "BossBattle"},      {R::kGsNight, "Night"},                  {R::kGsWW1, "WW1"},
                 {R::kGsBeach, "M650Beach"},            {R::kGsHiggsFight, "HiggsFistfight"},    {R::kGsStaySubspace, "StaySubspace"},
                 {R::kGsCliffMemories, "MemoriesOfCliff"}, {R::kGsStaffRoll, "EndingStaffRoll"}, {R::kGsFiringRange, "FiringRange"}};
    out[0] = 0;
    std::size_t n = 0;
    for (const auto& e : kBits) {
        if (!(gs & e.bit) || n + 1 >= cap) continue;
        const int w = std::snprintf(out + n, cap - n, "%s%s", n ? ", " : "", e.name);
        if (w < 0) break;
        n += static_cast<std::size_t>(w);
        if (n >= cap) n = cap - 1;
    }
    if (!out[0]) std::snprintf(out, cap, "none");
}

// The host's area tracker (every tick, its own reads): the section edges for story follow (GetSectionEvents) and its AREA.
void HostSectionTick(double now, const Local& l) {
    if (g_cfg.role != 1 || !g_cfg.section) return;
    const std::uint64_t gs = g_lc.gs;
    constexpr std::uint64_t kLoadBits = (1ull << 22) | (1ull << 26);  // DSGameState Loading, Setup
    R::SectionIn in;
    in.now = now;
    in.loading = game::LoadOrSetup(nullptr, nullptr) != nullptr || (gs & kLoadBits) != 0;
    in.ok = l.area_ok;
    in.area = l.area;
    in.changing = (gs & R::kGsAreaChanging) != 0;
    in.pending_ok = g_pending_ok;
    g_pending_now = in.changing ? ReadPending() : R::kNoArea;
    in.pending = g_pending_now;
    const R::SectionOut o = R::StepSection(g_hs, in);
    const std::uint64_t named = gs & R::kAreaGsMask & ~R::kGsAreaChanging;
    if (l.gs_ok && named != g_bits_logged) {
        g_bits_logged = named;
        char t[200];
        BitsText(named, t, sizeof(t));
        Log("[scene] host state bits: %s (gs 0x%llX)", t, static_cast<unsigned long long>(gs));
    }
    if (o.edge == R::SectionEdge::none) return;
    ++g_sev.edges;
    g_sev.edge = static_cast<int>(o.edge);
    g_sev.story = o.story;
    g_sev.cancelled = o.cancelled;
    g_sev.from = o.from;
    g_sev.to = o.to;
    g_sev.section = o.section;
    const char* tail = o.first    ? " (the first reading: the session's own load carries it)"
                       : !o.story ? " (reached by a load: no story follow)"
                                  : "";
    const bool entering = g_hs.phase == R::kSecEntering;
    const int to = entering && o.edge != R::SectionEdge::end ? static_cast<int>(o.section) : Ar(o.to);
    switch (o.edge) {
        case R::SectionEdge::start:
            Log("[scene] host area %d -> %d: section start (%s, section #%u%s)%s", Ar(o.from), to, R::SectionName(o.section), g_hs.no,
                entering ? ", changing" : "", tail);
            break;
        case R::SectionEdge::moved:
            Log("[scene] host area %d -> %d: section moved to %s (section #%u)%s", Ar(o.from), to, R::SectionName(o.section), g_hs.no, tail);
            break;
        case R::SectionEdge::end:
            if (o.cancelled)
                Log("[scene] host area %d -> %d: section end (%s, %.1f s): the change to %d did not come within 3 s", Ar(o.from), Ar(o.to),
                    R::SectionName(o.section), o.lasted_ms / 1000.0, static_cast<int>(o.section));
            else
                Log("[scene] host area %d -> %d: section end (%s, %.1f s)%s", Ar(o.from), Ar(o.to), R::SectionName(o.section), o.lasted_ms / 1000.0,
                    tail);
            break;
        case R::SectionEdge::none: break;
    }
}

// The host's AREA: on a change and every 2 s, to a guest that can read it.
void AreaSendTick(double now) {
    if (g_cfg.role != 1 || !g_cfg.section || !g_hs.have || !AnyCan(R::kCapArea)) return;
    // round 38 (G33): scene 8's fake moment (hidden runs) rides on the real state bits until it runs out
    if (g_fake_mom.until > 0 && now >= g_fake_mom.until) {
        Log("[scene] fake host moment over (gs 0x%llX): the AREA carries the real state again", static_cast<unsigned long long>(g_fake_mom.gs));
        g_fake_mom = FakeMoment{};
    }
    R::AreaMsg m = R::AreaOf(g_hs, g_pending_now, g_lc.gs | g_fake_mom.gs);
    m.gs = R::AreaGsFor(m.gs, AnyCan(R::kCapFaint));  // round 38 (G35): the Faint bit only while a guest takes it
    if (g_al.sent_any && !R::AreaChanged(m, g_al.last) && now < g_al.next_ms) return;
    std::uint8_t b[R::kScnAreaSize];
    if (!Send(b, R::EncodeArea(g_ln.seq, m, b, sizeof(b)))) return;
    if (!g_al.tx)
        Log("[scene] AREA sent to the guest (area %d, %s%s%s; on a change and every 2 s)", Ar(m.area), R::PhaseName(m.phase), m.section ? ", " : "",
            m.section ? R::SectionName(m.section) : "");
    ++g_al.tx;
    g_al.sent_any = true;
    g_al.last = m;
    g_al.next_ms = now + R::kAreaRepeatMs;
}

// Round 33 S2 (round 32 E for the flashbacks): the guest of a host-held save session takes every area change of the host's
// itself (R::FollowDecide): once the host's area has differed from this game's for 2 s with no change under way on the host,
// this game requests the same area change (storyjump::FollowAreaAt) at the host's own position when that is fresh (< 1 s)
// and in the host's area, else at the area's arrival point, else (the way back) at its pose before its last follow, else it
// waits. Into each linear section (the flashbacks, the Beach, Frange, the nightmares), from one to the next, back out to the
// open world and across the open regions. Never while its own change runs, while a save of the host's is on its way to it
// (story follow: that load lands it there), within 10 s of its last area change, or into a load or a cutscene (the world
// gate); a refused try again after 3 s, each distinct reason logged once. An area entered this way has no mission on the
// guest: the host's next save there (story follow; for the flashbacks the exit save) brings the mission state.
void AreaFollowTick(double now, const Local& l, const R::AreaMsg& p, bool fresh, bool loading) {
    storyjump::FollowTick(now);
    if (g_cfg.role != 2) return;
    const char* incoming = coop::HostSaveIncoming();
    R::FollowIn in;
    in.on = g_cfg.host_save && coop::Active() && coop::SessionRole() == 2 && coop::WorldReady(nullptr);
    in.all = g_cfg.follow_area;
    in.fresh = fresh;
    in.host = p;
    in.local_ok = l.area_ok;
    in.local_area = l.area;
    in.running = storyjump::FollowBusy();
    in.incoming = incoming != nullptr;
    in.local_loading = loading;  // round 34: landed when out of the load, not at the request
    in.now = now;
    in.frange = g_cfg.frange_follow;  // round 41 (G58): 0 (the default): Frange is not followed
    // GitHub issue #2 r5 stage 6 (cut_follow_area_s > 0): at his area-change begin where her landing needs no pose of his
    in.early = g_cfg.area_early;
    if (in.early) {
        const int oa = storyjump::FollowOriginArea();
        in.origin_area = oa >= 0 && oa <= 0xFFFF ? static_cast<std::uint16_t>(oa) : R::kNoArea;
    }
    const R::FollowOut o = R::FollowDecide(g_af.st, in);
    g_af.stage = o.stage;
    g_af.target = o.target;
    if (o.landed) {
        Log("[scene] section follow: in area %d with the host after %.1f s", static_cast<int>(l.area), o.landed_after_ms / 1000.0);
        if (g_arr.pend && g_arr.target == static_cast<int>(l.area)) {  // round 41 (G58): the arrival snap's window opens
            g_arr.pend = false, g_arr.armed = true, g_arr.landed_ms = now;
            g_arr.next_try = g_arr.ray_next = 0, g_arr.ground_off = g_arr.ground_fixed = false, g_arr.why[0] = 0;
            Log("[scene] arrival: landed %s in %s (area %d), %.1f s after her request: the snap watches her for %.0f s (to the host past %.0f m, else "
                "to the ground)",
                R::FollowPoseText(g_arr.kind), R::AreaLabel(g_arr.target), g_arr.target, (now - g_arr.req_ms) / 1000.0, R::kArrivalSnapMs / 1000.0,
                R::kArrivalNearM);
        }
    }
    if (o.not_followed && !g_af.frange_told) {  // round 41 (G58): Frange (frange_follow=0): she stays, the banner says so
        g_af.frange_told = true;
        Log("[scene] section follow: the host is in %s (area %d): not followed (%s); she stays in area %d, a banner only (no hold)",
            R::AreaLabel(o.target), static_cast<int>(o.target), o.why, static_cast<int>(l.area));
    } else if (!o.not_followed && p.area != R::kFrangeArea) {
        g_af.frange_told = false;
    }
    if (o.stage == R::FollowStage::off && o.act == R::FollowAct::none) g_af.last[0] = 0;  // nothing to follow: a new wait logs again
    const int to = static_cast<int>(o.target), cur = static_cast<int>(l.area);
    auto wait = [&](const char* why) {
        if (std::strcmp(why, g_af.last) == 0) return;
        std::snprintf(g_af.last, sizeof(g_af.last), "%s", why);
        Log("[scene] section follow: the area change to %s (area %d) waits: %s", R::AreaLabel(to), to, why);
    };
    if (o.act == R::FollowAct::wait) return wait(incoming ? incoming : o.why);
    if (o.act != R::FollowAct::follow) return;
    if (g_af.test_hold_until > now) {  // round 41 (G58), scene 11: hidden runs only; the stage stays settling (no hold)
        g_af.stage = R::FollowStage::settling;
        return wait("a test hold (scene 11, hidden runs)");
    }
    // where it lands
    double hp[3] = {};
    float yaw = 0;
    bool riding = false;
    double rx = 0;
    const bool have = sync::PartnerNewestPose(hp, &yaw, &riding, &rx);
    storyrules::ArrivalPose ap{};
    R::FollowPoseIn pi;
    pi.host_ok = have;
    pi.host_age_ms = have ? now - rx : 1e18;
    if (g_af.test_stale && pi.host_age_ms <= R::kFollowPoseMaxMs) pi.host_age_ms = R::kFollowPoseMaxMs + 1;  // scene 11 <s> 1
    pi.host_in_area = have && g_pa.since_area == o.target && R::HostPoseInArea(rx, g_pa.area_since);
    pi.host_riding = riding;
    const bool frange = to == R::kFrangeArea && g_cfg.frange_follow;
    pi.arrival_ok = frange ? storyrules::FrangeArrival(&ap) : storyrules::ArrivalPoint(to, &ap);
    pi.origin_ok = storyjump::FollowOriginArea() == to;
    // round 41 (G58): the facility nearest the host's last position in that region, else the region's default one
    double fac_m = -1;
    const storyrules::Facility* fac = pi.host_in_area ? storyrules::FacilityNear(to, hp[0], hp[1], &fac_m) : nullptr;
    const storyrules::Facility* fac_def = storyrules::FacilityDefault(to);
    pi.facility_ok = fac != nullptr;
    pi.facility_default_ok = fac_def != nullptr;
    pi.linear = R::LinearArea(to);
    const R::FollowPose pose = R::ChooseFollowPose(pi);
    if (pose == R::FollowPose::none) {
        R::FollowRefused(g_af.st, now);
        g_af.stage = R::FollowStage::waiting;
        return wait(have && riding ? "the host rides (his pose is not fresh) and the area has no arrival point or facility"
                                   : "no fresh host position in that area and the area has no arrival point or facility");
    }
    char m[200] = {};
    char where[160] = {};
    bool ok = false;
    double lp[3] = {};
    float lr[9] = {};
    switch (pose) {
        case R::FollowPose::host:
            if (g_cfg.tp_beside) {  // r16 fixer (review): at his side (1.5 m to his right), never 1 m behind him
                const double p3[3] = {hp[0], hp[1], hp[2]};
                double vp[3];
                float vr[9];
                R::FollowSideTransform(p3, yaw, vp, vr);
                for (int i = 0; i < 3; ++i) lp[i] = vp[i];
                for (int i = 0; i < 9; ++i) lr[i] = vr[i];
                ok = storyjump::FollowAreaAtPose(to, lp, lr, "at the host's side", false, m, sizeof(m));
                Log("[scene] section follow: the landing goes %.1f m to the host's right at (%.1f, %.1f, %.1f), his pose %.0f ms old (follow_tp_beside)", R::kSideM, lp[0],
                    lp[1], lp[2], pi.host_age_ms);
            } else {
                ok = storyjump::FollowAreaAt(to, hp, yaw, m, sizeof(m));
            }
            break;
        case R::FollowPose::arrival:
            ok = frange ? storyjump::FollowAreaAtPose(to, ap.pos, ap.rot, ap.locator, false, m, sizeof(m)) : storyjump::FollowArea(to, m, sizeof(m));
            break;
        case R::FollowPose::origin: ok = storyjump::FollowArea(-1, m, sizeof(m)); break;
        case R::FollowPose::vehicle: {
            const double p3[3] = {hp[0], hp[1], hp[2]};
            double vp[3];
            float vr[9];
            R::VehicleSideTransform(p3, yaw, vp, vr);
            for (int i = 0; i < 3; ++i) lp[i] = vp[i];
            for (int i = 0; i < 9; ++i) lr[i] = vr[i];
            std::snprintf(where, sizeof(where), "%.0f m beside the host's vehicle at (%.1f, %.1f, %.1f)", R::kVehicleSideM, hp[0], hp[1], hp[2]);
            ok = storyjump::FollowAreaAtPose(to, lp, lr, "beside the host's vehicle", false, m, sizeof(m));
            break;
        }
        case R::FollowPose::host_last: {
            const double p3[3] = {hp[0], hp[1], hp[2]};
            double vp[3];
            float vr[9];
            if (g_cfg.tp_beside) R::FollowSideTransform(p3, yaw, vp, vr);  // r16 fixer: at his side, never behind him
            else R::FollowTransform(p3, yaw, vp, vr);
            for (int i = 0; i < 3; ++i) lp[i] = vp[i];
            for (int i = 0; i < 9; ++i) lr[i] = vr[i];
            std::snprintf(where, sizeof(where), "his last position (%.1f, %.1f, %.1f), %.0f s old%s", hp[0], hp[1], hp[2], pi.host_age_ms / 1000.0,
                          g_cfg.tp_beside ? ", 1.5 m to its right" : "");
            ok = storyjump::FollowAreaAtPose(to, lp, lr, "the host's last position", false, m, sizeof(m));
            break;
        }
        case R::FollowPose::facility:
        case R::FollowPose::facility_default: {
            const storyrules::Facility* f = pose == R::FollowPose::facility ? fac : fac_def;
            storyrules::ArrivalPose fp{};
            storyrules::FacilityArrival(*f, &fp);
            if (pose == R::FollowPose::facility)
                std::snprintf(where, sizeof(where), "%s (%.0f m from the host's last position (%.1f, %.1f), %s)", f->name, fac_m, hp[0], hp[1],
                              f->game_arrival ? "the game's arrival" : "its delivery point");
            else
                std::snprintf(where, sizeof(where), "%s (no host position in that region)", f->name);
            ok = storyjump::FollowAreaAtPose(to, fp.pos, fp.rot, f->name, false, m, sizeof(m));
            break;
        }
        case R::FollowPose::none: break;
    }
    if (!ok) {
        // review fix: a refusal of this game's own Sam (a ride, a menu: only the player's input clears it) waits without a hold
        const bool local = storyjump::FollowRefusedOnSam();
        R::FollowRefused(g_af.st, now, local);
        g_af.stage = R::RefusedStage(local);
        return wait(m[0] ? m : "the area change was refused");
    }
    R::FollowRequested(g_af.st, now, o.target);
    g_af.last[0] = 0;
    g_af.test_stale = false;
    g_arr = Arrival{};  // a new follow: the old snap is over
    if (R::ArrivalSnapAfter(pose)) g_arr.pend = true, g_arr.kind = pose, g_arr.target = to, g_arr.req_ms = now;
    Log("[scene] section follow: the host is in %s (area %d): this game follows by the same area change (area %d -> %d, %s%s%s): %s%s", R::AreaLabel(to), to,
        cur, to, R::FollowPoseText(pose), where[0] ? ": " : "", where, m, o.early ? " (at the host's area-change begin: cut_follow_area_early)" : "");
}

bool SamPos(game::Entity* local, double (&p)[3]);  // with FaintTick below
// Round 41 (G58): the arrival snap (R::ArrivalSnapDecide) after a follow landing beside the host's vehicle, at a facility or at
// his last position: past 20 m from his fresh pose in her area she is placed beside him (game::TeleportLocalPlayer, place: its
// own ground probe), else a ray under her (dev::GroundUnder) that says she is in the ground or hangs over it puts her on it once;
// done within 20 m of him, or after 60 s. A line 3 s after each placement says how far from him she is. The guest only.
void ArrivalTick(double now, const Local& l, game::Entity* local) {
    if (g_cfg.role != 2) return;
    double hp[3] = {};
    float yaw = 0;
    bool riding = false;
    double rx = 0;
    if (g_arr.check_at > 0 && now >= g_arr.check_at) {
        g_arr.check_at = 0;
        double pos[3] = {};
        const bool have = sync::PartnerNewestPose(hp, &yaw, &riding, &rx);
        if (SamPos(local, pos) && have && now - rx <= R::kFollowPoseMaxMs) {
            const double dx = pos[0] - hp[0], dy = pos[1] - hp[1], dz = pos[2] - hp[2];
            Log("[scene] arrival check (%s): she is %.1f m from the host (%.1f m flat, dz %.1f; he %s) in area %d", R::FollowPoseText(g_arr.kind),
                std::sqrt(dx * dx + dy * dy + dz * dz), std::sqrt(dx * dx + dy * dy), dz, riding ? "rides" : "on foot", static_cast<int>(l.area));
        } else {
            Log("[scene] arrival check: no fresh host position (or hers): not measured");
        }
    }
    if (!g_arr.armed) return;
    double pos[3] = {};
    const bool pos_ok = SamPos(local, pos);
    const bool have = sync::PartnerNewestPose(hp, &yaw, &riding, &rx);
    R::ArrivalSnapIn in;
    in.armed = true;
    in.landed_ms = g_arr.landed_ms;
    in.now = now;
    in.placed_host = g_arr.placed_host;
    in.host_fresh = have && now - rx <= R::kFollowPoseMaxMs && l.area_ok && static_cast<int>(l.area) == g_arr.target && g_pa.since_area == g_arr.target &&
                    R::HostPoseInArea(rx, g_pa.area_since);
    if (in.host_fresh && pos_ok) {
        const double dx = pos[0] - hp[0], dy = pos[1] - hp[1], dz = pos[2] - hp[2];
        in.gap_m = std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    char gm[200] = {};
    in.can = pos_ok && l.area_ok && static_cast<int>(l.area) == g_arr.target && !LocalLoading(l) && !ride::Carried() && coop::WorldReady(nullptr) &&
             !storyjump::FollowBusy() && now >= g_arr.next_try;
    if (const char* gw = g_mg_why.load(); in.can && gw) {  // GitHub issue #27: the move guard (she waits; the arrival ends as before)
        in.can = false;
        std::snprintf(gm, sizeof(gm), "%s", gw);
    }
    if (in.can) in.can = game::PlacementGate(gm, sizeof(gm)) == 0;
    if (pos_ok && now >= g_arr.ray_next && now - g_arr.landed_ms >= R::kArrivalSettleMs) {
        g_arr.ray_next = now + 500.0;
        double gz = 0;
        if (dev::GroundUnder(pos[0], pos[1], pos[2] + R::kGroundRayUpM, pos[2] - R::kGroundRayDownM, &gz) != 0)
            g_arr.ground_off = R::GroundOff(pos[2], gz), g_arr.ground_z = gz;
        else
            g_arr.ground_off = false;  // no ground found under her: nothing to put her on (the fall rescue owns a fall)
    }
    in.ground_off = g_arr.ground_off;
    in.ground_fixed = g_arr.ground_fixed;
    const char* why = "";
    const R::ArrivalSnap a = R::ArrivalSnapDecide(in, &why);
    const double after = (now - g_arr.landed_ms) / 1000.0;
    if (a == R::ArrivalSnap::wait) {
        if (std::strcmp(g_arr.why, why) != 0) {
            std::snprintf(g_arr.why, sizeof(g_arr.why), "%s", why);
            if (std::strcmp(why, "the spawn settles") != 0)
                Log("[scene] arrival: waits %.1f s after the landing: %s%s%s", after, why, gm[0] ? ": " : "", gm);
        }
        return;
    }
    if (a == R::ArrivalSnap::done || a == R::ArrivalSnap::none) {
        if (a == R::ArrivalSnap::done && in.gap_m >= 0)
            Log("[scene] arrival: done (%s) %.1f s after the landing (%s: she is %.1f m from the host; %d snap%s)", R::FollowPoseText(g_arr.kind), after,
                why, in.gap_m, g_arr.snaps, g_arr.snaps == 1 ? "" : "s");
        else if (a == R::ArrivalSnap::done)
            Log("[scene] arrival: done (%s) %.1f s after the landing (%s; %d snap%s)", R::FollowPoseText(g_arr.kind), after, why, g_arr.snaps,
                g_arr.snaps == 1 ? "" : "s");
        g_arr.armed = false;
        if (g_arr.check_at <= 0 && a == R::ArrivalSnap::done && g_arr.snaps == 0) g_arr.check_at = now + 1000.0;  // the check line once
        return;
    }
    char m[200] = {};
    g_arr.next_try = now + 1000.0;
    g_arr.why[0] = 0;
    if (a == R::ArrivalSnap::to_host) {
        const double p3[3] = {hp[0], hp[1], hp[2]};
        double at[3];
        R::ArrivalPlace(p3, yaw, riding, g_cfg.tp_beside, at);  // r16 fixer (review): at his side with follow_tp_beside=1
        movefade::Cover("the arrival beside the host");  // GitHub issue #27 (move_fade=1)
        if (game::TeleportLocalPlayer(at[0], at[1], at[2] + 0.5, game::TeleportMode::place, m, sizeof(m))) {
            ++g_arr.snaps;
            g_arr.placed_host = true;   // once: the next decision is done
            g_arr.ground_fixed = true;  // the placement's own ground probe
            g_arr.check_at = now + R::kArrivalCheckMs;
            Log("[scene] arrival: placed %s (%.2f, %.2f, %.2f), %.0f m from where she was, %.1f s after the landing (%s): %s",
                riding ? "beside the host's vehicle" : g_cfg.tp_beside ? "at the host's side" : "at the host's position", at[0], at[1], at[2], in.gap_m, after, why, m);
        } else {
            Log("[scene] arrival: the placement beside the host failed (%s); tried again in 1 s", m);
        }
    } else if (a == R::ArrivalSnap::ground) {
        g_arr.ground_fixed = true;  // once, whatever the result
        if (game::TeleportLocalPlayer(pos[0], pos[1], g_arr.ground_z + 0.3, game::TeleportMode::place, m, sizeof(m))) {
            ++g_arr.snaps;
            g_arr.check_at = now + R::kArrivalCheckMs;
            Log("[scene] arrival: ground snap: she was at z %.2f, the ground under her at z %.2f: placed on it, %.1f s after the landing: %s", pos[2],
                g_arr.ground_z, after, m);
        } else {
            Log("[scene] arrival: ground snap failed (%s): left as she is", m);
        }
    }
}

// Round 34: the section intro's anchors (R::StepIntroTrack): the host's section start seen live, then this game's arrival
// in it out of its load. A guest of a host_save=1 session with section_intro_link=1.
void IntroTrackTick(double now, const Local& l, const R::AreaMsg& p, bool fresh, bool loading) {
    if (!g_cfg.intro_link) return;
    if (l.area_ok) g_intro.area = l.area;
    g_intro.loading = loading;
    R::IntroTrackIn in;
    in.now = now;
    in.fresh = fresh;
    in.host = p;
    in.local_ok = l.area_ok;
    in.local_area = l.area;
    in.local_loading = loading;
    const R::IntroTrackOut o = R::StepIntroTrack(g_intro.t, in);
    if (o.host_in) Log("[scene] section intro: the host arrived in %s (section #%u)", R::SectionName(g_intro.t.section), g_intro.t.live_no);
    if (o.local_in && g_intro.t.host_in_ms > 0)
        Log("[scene] section intro: this game arrived in %s (area %d, out of its load) %.1f s after the host", R::SectionName(g_intro.t.section),
            static_cast<int>(l.area), (now - g_intro.t.host_in_ms) / 1000.0);
    else if (o.local_in)
        Log("[scene] section intro: this game arrived in %s (area %d, out of its load) before the host's arrival was seen", R::SectionName(g_intro.t.section),
            static_cast<int>(l.area));
}

// ---------------------------------------------------------------- round 35 S0: the guest in a section (rescue_rules.hpp)
// A guest of a host_save=1 session with section follow and section_rescue=1, in a linear section (docs/coop-session.md "The
// guest down in a section"). Hidden run 20261129-110523: her goto left her hanging over no ground at Cliff's z, she fell for
// 8 s, went down (PlayerDied, then the Seam) and her section follow waited for her Sam forever.
//   the fall rescue   falling (rescue::rules::FallStep) long enough, or far below the host / over no ground: placed at the
//                     host's fresh position in her area (PlaceOn mode 1), else at the game's own safe position (Unstuck)
//   the death guard   while she falls (and 3 s after a rescue): a lethal write to her health is dropped (ride_together's
//                     byte-checked health setter hook; off when that hook is off). Combat outside a fall stays lethal.
//   the down timeout  down (KnotSpace / bit 42) 20 s in a section: the host's story-follow save loads in the Seam (coop), else
//                     her section follow is forced past its Sam gate when the host is in another area, else one wait line.
//   the open world    round 38 (G31, down_rejoin=1, also with section_rescue=0): down 3 s in an open region: the host's save
//                     waiting for her loads in the Seam, else she asks for his newest save (SCN1 DOWN); its story-follow load
//                     ends with the teleport to the host (coop_session StoryFollowLoaded).
namespace RR = rescue::rules;
constexpr std::uint64_t kGsPlayerDiedBit = 1ull << 42;  // the player's death state (0x1428FD570 sets it; bossrules::kGsPlayerDied)
constexpr double kRescueRayMs = 250;                    // the ground ray under her while she falls (4 Hz)
constexpr double kGuardAfterRescueMs = 3000;            // the death guard stays on this long after a rescue
struct GuestRescue {
    RR::FallTrack fall;
    double last_ms = -1;     // the newest rescue
    int rescues = 0;
    double ray_next = 0;
    bool no_ground = false;  // the newest ray while falling found nothing within kRayDownM
    char refused[160] = {};  // the newest refusal logged (each logged once)
    RR::DownTrack down;
    int section = -1;        // her linear section (kept while she is down: the Seam's area read is not hers)
    int open = -1;           // round 38 (G31): her open region (kept while she is down, like the section)
    int guard = -3;          // the death guard's newest state (ride::SectionGuard; -3 never asked)
    bool down_force = false;
    double story_cut_ms = -1;  // round 24 (r24): the last tick of a story cutscene of hers linked to the host's (-1 none)
    bool story_told = false;
    double fall_x = 0, fall_y = 0;  // where the fall started (the log)
    double refused_ms = -1;  // review fix: the newest refused try in this fall (RescueIn::refused_ms)
    int host_refusals = 0;   // review fix: tries to the host refused in this fall
} g_rs;

void RescueRefused(const char* what, const char* why) {
    char line[160];
    std::snprintf(line, sizeof(line), "%s: %s", what, why && why[0] ? why : "refused");
    if (std::strcmp(line, g_rs.refused) == 0) return;
    std::snprintf(g_rs.refused, sizeof(g_rs.refused), "%s", line);
    Log("[rescue] %s", line);
}

void RescueGuard(std::uintptr_t sam) {
    const int st = ride::SectionGuard(sam);
    const int was = g_rs.guard;
    g_rs.guard = st;
    if (st == was || st == -2) return;
    if (st == 1) Log("[rescue] death guard on: she falls in %s (a lethal health write is dropped)", R::AreaLabel(g_rs.section));
    else if (st == 0 && was == 1) Log("[rescue] death guard off");
    else if (st == -1 && sam) Log("[rescue] death guard unavailable: the health setter hook is off (ride_together=0 or its byte check)");
}

// Round 38 (G31): the guest's DOWN to a host whose HELLO has kCapDown (on a change, every 1 s while down, every 5 s up).
void DownSend(double now, const R::DownMsg& m) {
    if (!PeerCan(R::kCapDown)) return;
    if (g_dn.sent_any && !R::DownChanged(m, g_dn.sent) && now < g_dn.next_ms) return;
    std::uint8_t b[R::kScnDownSize];
    if (!Send(b, R::EncodeDown(g_ln.seq, m, b, sizeof(b)))) return;
    ++g_dn.tx;
    g_dn.sent = m;
    g_dn.sent_any = true;
    g_dn.next_ms = now + (m.code != R::kDownUp ? 1000 : 5000);
}

void RescueTick(double now, const Local& l, game::Entity* local) {
    if (!g_cfg.rescue && !g_cfg.down_rejoin) return;
    // Review fix: only as the guest of a live co-op session (GuestSectionTick's in.session); a dropped link or a leftover
    // role=guest ini plays alone: the guard and the down force off, nothing tracked.
    if (!(coop::Active() && coop::SessionRole() == 2)) {
        RescueGuard(0);
        if (g_rs.down_force) {
            g_rs.down_force = false;
            coop::SetStoryDownForce(false);
            Log("[rescue] down: she is up again (or out of the section)");
        }
        g_rs.fall = RR::FallTrack{}, g_rs.down = RR::DownTrack{};
        g_dn.ask = 0;
        g_rs.refused_ms = -1, g_rs.host_refusals = 0;
        return;
    }
    const std::uintptr_t sam = reinterpret_cast<std::uintptr_t>(local);
    const bool down = l.gs_ok && ((l.cur | l.req) & (R::kGsKnotSpace | kGsPlayerDiedBit)) != 0;
    if (l.area_ok && R::LinearArea(l.area)) g_rs.section = l.area;
    else if (l.area_ok && !down) g_rs.section = -1;
    if (l.area_ok && R::OpenArea(l.area)) g_rs.open = l.area;  // round 38 (G31)
    else if (l.area_ok && !down) g_rs.open = -1;
    const bool in_section = g_cfg.rescue && g_rs.section >= 0;  // round 38: down_rejoin alone runs this tick for the open world
    // Review fix: a cutscene, her Sam bound to a sequence (a scripted move), a load or an area change: no fall is tracked, no
    // guard, no rescue (a scripted drop is the scene's); a goto placing her: its own tracker owns her falls.
    const bool scene = l.kind != 0 || (l.seq_ok && l.bound) || LocalLoading(l) || dev::GotoMoving();
    // ---- the fall
    double pos[3] = {};
    const bool have_pos = sam && !down && mem::Read(sam + game::entity_off::kPosition, pos, sizeof(pos)) && std::isfinite(pos[2]);
    double fall_ms = 0;
    if (in_section && have_pos && !scene) fall_ms = RR::FallStep(g_rs.fall, pos[2], now);
    else g_rs.fall = RR::FallTrack{};
    if (fall_ms <= 0) {
        g_rs.no_ground = false, g_rs.ray_next = 0;
        g_rs.refused_ms = -1, g_rs.host_refusals = 0;
        if (have_pos) g_rs.fall_x = pos[0], g_rs.fall_y = pos[1];
    } else if (now >= g_rs.ray_next) {
        g_rs.ray_next = now + kRescueRayMs;
        double gz = 0;
        g_rs.no_ground = dev::GroundUnder(pos[0], pos[1], pos[2] + RR::kRayUpM, pos[2] - RR::kRayDownM, &gz) == 0;
    }
    const bool guard_on = in_section && sam && !down && !scene && (fall_ms > 0 || (g_rs.last_ms >= 0 && now - g_rs.last_ms < kGuardAfterRescueMs));
    RescueGuard(guard_on ? sam : 0);
    if (fall_ms > 0) {
        double hp[3] = {};
        float yaw = 0;
        bool riding = false;
        double rx = 0;
        const bool have = sync::PartnerNewestPose(hp, &yaw, &riding, &rx);
        RR::RescueIn in;
        in.on = true;
        in.in_section = in_section;
        in.riding = ride::Carried();
        in.fall_ms = fall_ms;
        in.z = pos[2];
        in.host_ok = have && now - rx <= RR::kHostFreshMs && g_pa.since_area == g_rs.section && R::HostPoseInArea(rx, g_pa.area_since);
        in.host_riding = riding;
        in.host_z = hp[2];
        in.no_ground = g_rs.no_ground;
        in.now = now;
        in.last_ms = g_rs.last_ms;
        in.refused_ms = g_rs.refused_ms;
        in.host_refusals = g_rs.host_refusals;
        const RR::Rescue r = RR::RescueDecide(in);
        if (r != RR::Rescue::none) {
            char m[200] = {};
            // review fix: the placement gate first (a vehicle, carried, a ladder, a sequence, a save, a scene's wait): a refusal
            // is retried after kRescueRetryMs, and after kHostRefusalsMax to the host the safe position is tried instead
            const bool gate_ok = game::PlacementGate(m, sizeof(m)) == 0;
            const bool ok = gate_ok && (r == RR::Rescue::to_host ? game::TeleportLocalPlayer(hp[0], hp[1], hp[2] + 0.5, game::TeleportMode::place, m, sizeof(m))
                                                                 : game::Unstuck(m, sizeof(m)));
            const double drop = RR::FallDrop(g_rs.fall);
            if (ok) {
                g_rs.last_ms = now, ++g_rs.rescues, g_rs.refused[0] = 0;
                g_rs.refused_ms = -1, g_rs.host_refusals = 0;
                g_rs.fall = RR::FallTrack{};
                dev::EndGotoWatch("the fall rescue placed her");  // review fix: never sent back to a goto's start after it
                if (r == RR::Rescue::to_host)
                    Log("[rescue] fall rescue #%d: she fell %.0f m in %.1f s in %s (from (%.1f, %.1f), now z %.1f, the host at z %.1f%s): placed at the host's "
                        "position (%.2f, %.2f, %.2f): %s",
                        g_rs.rescues, drop, fall_ms / 1000.0, R::AreaLabel(g_rs.section), g_rs.fall_x, g_rs.fall_y, pos[2], hp[2],
                        g_rs.no_ground ? ", no ground under her" : "", hp[0], hp[1], hp[2], m);
                else
                    Log("[rescue] fall rescue #%d: she fell %.0f m in %.1f s in %s (from (%.1f, %.1f), now z %.1f%s; no fresh host position on foot in her "
                        "area): placed at the game's safe position: %s",
                        g_rs.rescues, drop, fall_ms / 1000.0, R::AreaLabel(g_rs.section), g_rs.fall_x, g_rs.fall_y, pos[2],
                        g_rs.no_ground ? ", no ground under her" : "", m);
            } else {
                g_rs.refused_ms = now;
                if (r == RR::Rescue::to_host) ++g_rs.host_refusals;
                RescueRefused(r == RR::Rescue::to_host ? "fall rescue to the host refused" : "fall rescue to the safe position refused", m);
            }
        }
    }
    // ---- down in a section (round 38: or in the open world)
    RR::DownIn di;
    di.on = g_cfg.host_save;
    di.in_section = in_section;
    di.open = g_cfg.down_rejoin && g_rs.open >= 0;
    di.down = down;
    di.follow_busy = storyjump::FollowBusy();
    const bool fresh = g_pa.have && now - g_pa.rx_ms <= R::kAreaStaleMs;
    const int target = fresh ? static_cast<int>(g_pa.msg.area) : -1;
    di.follow_due = fresh && target != g_rs.section && R::FollowableArea(target);
    di.save_here = coop::HostSaveIncoming() != nullptr;
    di.now = now;
    if (g_cfg.story_seam) {  // round 24 (r24): the story's own Seam after a cutscene both play
        const int root = g_ep.linked && g_lc.kind ? storycat::FindRoot(g_lc.last_guid) : -1;
        if (root >= 0 && storycat::RootClassShared(storycat::RootClassOf(storycat::kRoots[root]))) g_rs.story_cut_ms = now;
        di.after_cut = g_rs.story_cut_ms >= 0 && now - g_rs.story_cut_ms <= RR::kStorySeamCutMs;
        di.host_too = (fresh && (g_pa.msg.gs & R::kGsKnotSpace) != 0) || (g_ep.on && g_ep.linked);
    }
    const RR::DownAct act = RR::DownStep(g_rs.down, di);
    const double down_ms = RR::DownFor(g_rs.down, now);
    if (g_rs.down.story != g_rs.story_told) {
        g_rs.story_told = g_rs.down.story;
        if (g_rs.down.story)
            Log("[rescue] down: the story's own Seam (right after a cutscene shared with the host, who is in it too): no ask for his newest save for "
                "%.0f s",
                RR::kDownStoryMs / 1000.0);
    }
    const bool open_down = di.open && !in_section;
    const std::uint8_t code = down ? R::DownCodeOf(l.cur | l.req) : R::kDownUp;
    char where[64];
    if (open_down) std::snprintf(where, sizeof(where), "the open world (%s)", R::AreaLabel(g_rs.open));
    else std::snprintf(where, sizeof(where), "%s", R::AreaLabel(g_rs.section));
    if (g_rs.down.since < 0) g_dn.ask = 0;  // up again (or neither a section nor an open region): the next episode asks afresh
    const bool force = g_rs.down.since >= 0 && down_ms >= RR::DownForceAfter(open_down);
    if (force != g_rs.down_force) {
        g_rs.down_force = force;
        coop::SetStoryDownForce(force, open_down);
        if (force && open_down)
            Log("[rescue] down: she is down (%s) in %s for %.0f s: her game is moved on (the host's save here, else %s; then to him)",
                R::DownCodeName(code), where, down_ms / 1000.0, g_rs.down.story ? "her own way out of the story's Seam" : "his newest save");
        else if (force)
            Log("[rescue] down: she is down (KnotSpace|bit42) in %s for 20 s: her game is moved on (the host's save, else the forced follow)",
                R::AreaLabel(g_rs.section));
        else
            Log("[rescue] down: she is up again (or out of the section)");
    }
    const double secs = down_ms / 1000.0;
    if (act == RR::DownAct::follow) {
        double hp[3] = {};
        float yaw = 0;
        bool riding = false;
        double rx = 0;
        const bool have = sync::PartnerNewestPose(hp, &yaw, &riding, &rx);
        const bool at_host = have && !riding && g_pa.since_area == target && R::HostPoseInArea(rx, g_pa.area_since);
        char m[200] = {};
        const bool ok = storyjump::FollowAreaForced(target, at_host ? hp : nullptr, yaw, m, sizeof(m));
        if (ok) R::FollowRequested(g_af.st, now, static_cast<std::uint16_t>(target));
        Log("[rescue] down: she is down (KnotSpace|bit42) in %s for %.0f s: forcing the follow to %s (area %d, %s, try %d): %s%s", R::AreaLabel(g_rs.section),
            secs, R::AreaLabel(target), target, at_host ? "the host's position" : "the area's arrival point", g_rs.down.forces, ok ? "" : "REFUSED: ",
            m[0] ? m : "refused");
    } else if (act == RR::DownAct::request) {
        g_dn.ask = ++g_dn.asks;
        const bool can = PeerCan(R::kCapDown);
        Log("[rescue] down: she is down (%s) in %s for %.0f s: asking the host for his newest save (ask #%u, try %d)%s", R::DownCodeName(code), where, secs,
            g_dn.ask, g_rs.down.requests, can ? "" : ": NOT sent: the host's game takes no DOWN (down_rejoin=0, cutscene_sync=0 or an older build)");
    } else if (act == RR::DownAct::load_save && !g_rs.down.told_wait) {
        g_rs.down.told_wait = true;
        Log("[rescue] down: she is down in %s for %.0f s: the host's story-follow save loads in the Seam", where, secs);
    } else if (act == RR::DownAct::wait_host && !g_rs.down.told_wait) {
        g_rs.down.told_wait = true;
        Log("[rescue] down: she is down in %s for %.0f s and the host is in her section: nothing to follow (she waits for his next save "
            "or her own input)",
            R::AreaLabel(g_rs.section), secs);
    }
    // Round 38 (G31): her down state to the host (its banner; her ask). Round 38 (G35): else her faint, to a host that takes it.
    // Review fix (issue #2): an up DOWN carries her last readable area too (DownChanged sends it at once when it changes), so
    // the host's pull at her cut's begin is refused while she is in another area (cut_follow PullGateTick). An older host
    // ignores the area of an up DOWN (DownMsgOk takes it; OnGuestDown logs nothing for it).
    static std::uint16_t s_area = R::kNoArea;
    if (l.area_ok) s_area = l.area;
    if (g_cfg.down_rejoin) {
        R::DownMsg dm;
        dm.area = s_area;
        const bool fainted = g_cfg.faint_regroup && l.gs_ok && ((l.cur | l.req) & R::kGsFaint) != 0;
        const std::uint8_t send = R::DownCodeFor(code, fainted, PeerCan(R::kCapFaint));
        if (send != R::kDownUp) {
            const double ms = send == R::kDownFaint ? (g_ft.self.on && g_ft.self.since >= 0 ? now - g_ft.self.since : 0.0) : down_ms;
            dm.code = send;
            dm.down_ms = ms <= 0 ? 0u : ms > 3600000.0 ? 3600000u : static_cast<std::uint32_t>(ms);
            dm.area = static_cast<std::uint16_t>(in_section ? g_rs.section : g_rs.open >= 0 ? g_rs.open : R::kNoArea);
            if (g_dn.ask && send != R::kDownFaint) dm.flags = R::kDownWantsSave, dm.request_no = g_dn.ask;
        }
        DownSend(now, dm);
    }
}

// The guest: the host's section / moment, this game's own area, the hold and the banner.
void GuestSectionTick(double now, const Local& l) {
    if (g_cfg.role != 2 || !g_cfg.section) return;
    const R::SectionHoldOut prev = g_gx.out;
    const bool fresh = g_pa.have && now - g_pa.rx_ms <= R::kAreaStaleMs;
    const R::AreaMsg& p = g_pa.msg;
    const bool loading = LocalLoading(l);
    AreaFollowTick(now, l, p, fresh, loading);
    IntroTrackTick(now, l, p, fresh, loading);
    // The host's section end first (review fix): this tick's SectionHold already sees it, so a hold through the section goes
    // on into the countdown without a free tick between. An entry that did not come (entering, then open) holds nothing.
    const bool sec_end = g_gx.p_in && fresh && p.phase == R::kSecOpen;
    const bool sec_cancel = sec_end && g_gx.p_phase == R::kSecEntering;
    if (sec_end) {
        g_gx.end_ms = now;
        g_gx.held_at_end = !sec_cancel && prev.what == R::Hold::hold && prev.text == R::SecText::in_section;  // held through it: no save inside
    }
    R::SectionHoldIn in;
    in.follow_on = true;
    in.hold_on = g_cfg.section_hold;
    in.local_guest = true;
    in.host_save = g_cfg.host_save;
    in.session = coop::Active() && coop::SessionRole() == 2;
    in.in_world = in.session && coop::WorldReady(nullptr);
    in.link_up = g_ln.up;
    in.fresh = fresh;
    in.partner = p;
    in.local_ok = l.area_ok;
    in.local_area = l.area;
    in.now = now;
    in.end_ms = g_gx.end_ms;
    in.held_at_end = g_gx.held_at_end;
    in.held_ms = prev.text != R::SecText::none && g_gx.hold_since > 0 ? now - g_gx.hold_since : 0;
    in.follow = g_af.stage;  // round 33 S2: the area follow runs / waits (AreaFollowTick above, this tick)
    in.frange_stay = !g_cfg.frange_follow;  // round 41 (G58): Frange not followed: a banner only ("you stay here")
    const R::SectionHoldOut o = R::SectionHold(in);
    if (o.text == R::SecText::none) g_gx.hold_since = 0;
    else if (prev.text == R::SecText::none || !g_gx.hold_since) g_gx.hold_since = now;
    const double held_s = prev.what == R::Hold::hold && g_gx.held_from > 0 ? (now - g_gx.held_from) / 1000.0 : 0.0;
    const bool p_in = fresh && p.phase != R::kSecOpen && p.section != 0;
    const bool p_new = p_in && (!g_gx.p_in || p.section_no != g_gx.p_no);
    const std::uint8_t mom = fresh ? R::MomentOf(p.gs) : static_cast<std::uint8_t>(R::kMomNone);
    const bool entering = p.phase == R::kSecEntering;
    const int from = entering ? Ar(p.area) : Ar(p.prev), to = entering ? static_cast<int>(p.section) : Ar(p.area);
    bool told = false;  // a line below already says what the hold is
    // the host's section: its start, and its end
    if (p_new) {
        g_gx.followed = false;
        if (o.what == R::Hold::hold)
            Log("[scene] host area %d -> %d: guest held (%s, section #%u)", from, to, R::SectionName(p.section), p.section_no);
        else if (o.what == R::Hold::banner)
            Log("[scene] host area %d -> %d: banner only (%s, section #%u: %s)", from, to, R::SectionName(p.section), p.section_no, o.why);
        else
            Log("[scene] host area %d -> %d: not held (%s, section #%u: %s)", from, to, R::SectionName(p.section), p.section_no, o.why);
        told = true;
    }
    if (sec_end) {
        // the end's own hold was decided above (end_ms set before SectionHold): say what comes
        const bool by_change = g_cfg.host_save && (g_cfg.follow_area || (l.area_ok && R::NoSaveArea(l.area)));  // AreaFollowTick
        const char* what = l.area_ok && R::LinearArea(l.area) ? (by_change ? "this game follows by the same area change" : "this game follows at the host's next save")
                           : sec_cancel                       ? "the host's entry did not come: nothing held"
                           : g_gx.held_at_end && g_cfg.host_save ? "the guest goes on in 10 s (no save inside; the host's exit save follows)"
                                                                  : "nothing held";
        Log("[scene] host area %d -> %d: section over (%s): %s", Ar(p.prev), Ar(p.area), R::SectionName(g_gx.p_section), what);
        told = true;
    }
    // this game in the host's section (by the host's save there, or its own area change), out of its load (round 34)
    if (p_in && !g_gx.followed && l.area_ok && !loading && l.area == p.section) {
        g_gx.followed = true;
        if (prev.what == R::Hold::hold)
            Log("[scene] section: this game is in area %d with the host (%s): released after %.1f s", static_cast<int>(l.area),
                R::SectionName(p.section), held_s);
        else
            Log("[scene] section: this game is in area %d with the host (%s)", static_cast<int>(l.area), R::SectionName(p.section));
        told = true;
    }
    // the countdown, and this game back in the open world
    if (prev.text == R::SecText::countdown && o.text != R::SecText::countdown && o.text != R::SecText::moment) {
        Log("[scene] section countdown over: guest released after %.1f s (the host's exit save follows)", held_s);
        g_gx.held_at_end = false;
        told = true;
    }
    if (o.text == R::SecText::left && !g_gx.left_since) g_gx.left_since = now;
    if (g_gx.left_since && l.area_ok && R::OpenArea(l.area)) {  // after this game's load of the host's save (no hold during it)
        Log("[scene] section: this game is back in the open world (area %d): released after %.1f s", static_cast<int>(l.area),
            (now - g_gx.left_since) / 1000.0);
        g_gx.left_since = 0;
        g_gx.held_at_end = false;
        told = true;
    }
    // the host's moments
    if (mom != g_gx.p_mom) {
        if (g_gx.p_mom) Log("[scene] host %s over", R::MomentName(g_gx.p_mom));
        if (mom && o.text != R::SecText::moment && o.text != R::SecText::none)   // a moment that does not hold, inside a section's hold or banner
            Log("[scene] host %s: the section's %s stays (%s)", R::MomentName(mom), o.what == R::Hold::hold ? "hold" : "banner", o.why);
        else if (mom && o.what == R::Hold::hold) Log("[scene] host %s: guest held", R::MomentName(mom));
        else if (mom) Log("[scene] host %s: banner only (%s)", R::MomentName(mom), o.why);
        g_gx.p_mom = mom;
        told = true;
    }
    if (g_gx.fresh && !fresh && g_pa.have) {
        Log("[scene] section: no AREA from the host for 10 s%s", prev.what == R::Hold::hold ? ": guest released" : "");
        told = true;
    }
    if (!told && o.what != prev.what && (o.what == R::Hold::hold || prev.what == R::Hold::hold))
        Log("[scene] section hold %s (%s)", o.what == R::Hold::hold ? "on" : "off", o.why);
    if (o.what == R::Hold::hold && prev.what != R::Hold::hold) g_gx.held_from = now;
    if (o.what != R::Hold::hold) g_gx.held_from = 0;
    g_gx.fresh = fresh;
    g_gx.p_in = p_in;
    if (p_in) g_gx.p_no = p.section_no, g_gx.p_section = p.section, g_gx.p_phase = p.phase;
    g_gx.out = o;
    char name[64];
    PeerName(name, sizeof(name));
    R::SectionText(name, o, g_gx.banner, sizeof(g_gx.banner));
    R::SectionEventText(name, o, g_gx.event, sizeof(g_gx.event));  // round 40: the info log's (a life line below keeps it)
    // Round 35: the host's boss battle with her in the same synced fight (the shared Cliff, the puppet Higgs fed) shows no
    // banner: she is in it. The puppet's life line, when boss_puppet_life_line=1, takes the slot instead.
    // Held 2 s past the last synced tick (review fix: a short SBS1 gap would flash the banner and log a pair of lines).
    bool quiet = false;
    const bool boss_moment = o.text == R::SecText::moment && o.moment == R::kMomBoss;
    if (boss_moment && bosssync::GuestInSyncedFight(now)) g_gx.synced_ms = now;
    const bool synced = g_gx.synced_ms > 0 && now - g_gx.synced_ms < 2000.0;
    const bool life = boss_moment && bpuppet::LifeText(now, g_gx.banner, sizeof(g_gx.banner));
    if (boss_moment && !life && !R::MomentBannerShows(o.moment, synced)) {
        g_gx.banner[0] = 0;
        g_gx.event[0] = 0;
        quiet = true;
    }
    if (quiet != g_gx.boss_quiet) {
        // review fix: "back" only when the boss-battle text really shows again; else the hide just ended (the battle over, the
        // life line in the slot)
        if (quiet) Log("[scene] host boss battle banner hidden: this game is in the same synced fight");
        else if (boss_moment && !life) Log("[scene] host boss battle banner back: no synced fight here any more");
        else Log("[scene] host boss battle banner hide over (%s)", boss_moment ? "the life line shows" : "the battle is over");
        g_gx.boss_quiet = quiet;
    }
}

// ---- Round 38 (M4 G35, docs/coop-session.md "A faint"): each game logs its own Sam's faint (gs bit 14) and the jump the game's
// Faint flow gave him (its wake point, often km away). The guest also tracks the host's faint (his AREA's kGsFaint, his newest
// pose). A host_save=1 guest regroups after one that moved a player more than 200 m and left her more than 30 m from the
// host: her own faint takes her back to him at once; his opens a one-time offer for 60 s (hold F or the pad's X 0.8 s;
// scene 10 in hidden runs). The teleport goes through the placement gate (retried for 15 s) and is checked 3 s later.
constexpr double kFaintPoseFreshMs = 3000, kRegroupRetryMs = 1000, kRegroupTryMs = 15000, kRegroupCheckMs = 3000, kFaintBannerMs = 8000;
bool HostPose(double now, double (&hp)[3]) {
    float yaw = 0;
    bool riding = false;
    double rx = 0;
    return sync::PartnerNewestPose(hp, &yaw, &riding, &rx) && now - rx <= kFaintPoseFreshMs && std::isfinite(hp[0]) && std::isfinite(hp[1]);
}
bool SamPos(game::Entity* local, double (&p)[3]) {
    const std::uintptr_t sam = reinterpret_cast<std::uintptr_t>(local);
    return sam && mem::Read(sam + game::entity_off::kPosition, p, sizeof(p)) && std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
}
void RegroupBack(double now, const char* what, const double (&from)[3]) {
    g_ft.back_at = now, g_ft.back_until = now + kRegroupTryMs, g_ft.back_what = what;
    for (int i = 0; i < 3; ++i) g_ft.back_from[i] = from[i];
}
// "his Sam" / "her Fragile" in the logs: the pronoun follows the role (the host is "he", the guest
// "she", as everywhere in the logs), the character word follows this player's pick (either role may
// be Sam or Fragile). A solo game says just the character.
void OwnWho(char* out, std::size_t cap) {
    const char* word = sync::OwnCharacterWord();
    if (g_cfg.role == 2) std::snprintf(out, cap, "her %s", word);
    else if (g_cfg.role == 1) std::snprintf(out, cap, "his %s", word);
    else std::snprintf(out, cap, "%s", word);
}
bool LocalPassage() {
    return g_lc.kind != 0 && storycat::RootRoomPassage(g_lc.guid);
}
bool PartnerPassage(double now) {
    return g_pc.have && g_pc.cut.kind != 0 && now - g_pc.rx_ms <= R::kPartnerStaleMs && storycat::RootRoomPassage(g_pc.cut.guid);
}
void MoveGuardTick(double now, const Local& l) {
    const bool in = roomrules::InRoom(l.gs_ok, l.cur, l.req);
    if (in != g_mg.local_in) {
        ++g_mg.local_edges;
        if (!in) g_mg.local_left_ms = now;
        g_mg.local_in = in;
    }
    const bool passage = LocalPassage() || PartnerPassage(now);
    if (g_mg.passage && !passage) g_mg.passage_end_ms = now;
    g_mg.passage = passage;
    R::MoveGuardIn gi;
    gi.on = g_cfg.move_room_guard;
    gi.local_room = in;
    gi.local_left_ago_ms = g_mg.local_left_ms >= 0 ? now - g_mg.local_left_ms : -1;
    bool pin = false;
    const bool visits = sync::PartnerRoomVisit(&pin, nullptr, nullptr);
    const bool cut_room = g_pc.have && g_pc.cut.kind != 0 && now - g_pc.rx_ms <= R::kPartnerStaleMs && (g_pc.cut.flags & R::kFlagInRoom) != 0;
    gi.partner_room = (visits && pin) || cut_room;
    const double pleft = sync::PartnerRoomLeftMs();
    gi.partner_left_ago_ms = visits && !pin && pleft > 0 ? now - pleft : -1;
    gi.passage = passage;
    gi.passage_ago_ms = g_mg.passage_end_ms >= 0 ? now - g_mg.passage_end_ms : -1;
    const char* why = R::MoveGuardWhy(gi);
    g_mg.partner_room = R::MoveGuardPartnerRoom(gi);
    g_mg.partner_in = gi.on && gi.partner_room;
    if (why != g_mg.last) {
        if (why) Log("[scene] move guard: automatic moves refused: %s", why);
        else if (g_mg.last) Log("[scene] move guard: automatic moves allowed again");
        g_mg.last = why;
    }
    g_mg_why.store(why);
}

void FaintTick(double now, const Local& l, game::Entity* local) {
    g_faint_peer.store(g_cfg.faint_regroup && PeerCan(R::kCapFaint));
    g_ft.text[0] = 0;
    g_ft.event[0] = 0;
    if (!g_cfg.faint_regroup) return;
    const bool guest = g_cfg.role == 2;
    char me[32];
    OwnWho(me, sizeof(me));
    double pos[3] = {};
    const bool pos_ok = SamPos(local, pos);
    // this game's own faint
    R::FaintIn in;
    in.faint = l.gs_ok && ((l.cur | l.req) & R::kGsFaint) != 0;
    in.pos_ok = pos_ok && !in.faint;
    for (int i = 0; i < 3; ++i) in.pos[i] = pos[i];
    in.now = now;
    const R::FaintOut o = R::FaintStep(g_ft.self, in);
    double hp[3] = {};
    const bool host_ok = guest && HostPose(now, hp);
    const bool session = guest && g_cfg.host_save && coop::Active() && coop::SessionRole() == 2;
    // review fix (G35): a regroup only within one open region (the host's fresh AREA, this game's area)
    const bool fresh = g_pa.have && now - g_pa.rx_ms <= R::kAreaStaleMs;
    const R::RegroupWhere where = R::RegroupPlace(fresh, g_pa.msg, l.area_ok, l.area);
    if (o.edge == R::FaintEdge::start) {
        if (g_ft.self.have_from)
            Log("[scene] faint #%u: this game's Sam (%s) fainted (gs bit 14) at (%.1f, %.1f, %.1f)%s", g_ft.self.count, me, g_ft.self.from[0],
                g_ft.self.from[1], g_ft.self.from[2], PeerCan(R::kCapFaint) ? ": the partner's banner says so" : "");
        else
            Log("[scene] faint #%u: this game's Sam (%s) fainted (gs bit 14), his position before it unknown", g_ft.self.count, me);
    } else if (o.edge == R::FaintEdge::moved || o.edge == R::FaintEdge::stayed) {
        const double gap = host_ok && pos_ok ? R::FlatDistM(pos, hp) : -1.0;
        R::Regroup r = R::RegroupAfter(session, true, o.edge, gap);
        // (her area unread: the teleport's retry checks it again)
        const bool elsewhere = r == R::Regroup::teleport && where != R::RegroupWhere::ok && !(where == R::RegroupWhere::local_area && !l.area_ok);
        if (elsewhere) r = R::Regroup::none;
        char why[96];
        if (!guest) std::snprintf(why, sizeof(why), "the host: the guest's offer follows on her game");
        else if (elsewhere) std::snprintf(why, sizeof(why), "no regroup (%s)", R::RegroupWhereText(where));
        else if (r == R::Regroup::teleport) std::snprintf(why, sizeof(why), "%.0f m from the host: she is taken back to him", gap);
        else if (!session) std::snprintf(why, sizeof(why), "no regroup (not a host_save=1 guest in a live session)");
        else if (o.edge == R::FaintEdge::stayed) std::snprintf(why, sizeof(why), "no regroup (a jump of %.0f m or less)", R::kFaintJumpM);
        else if (gap < 0) std::snprintf(why, sizeof(why), "no regroup (no fresh host position)");
        else std::snprintf(why, sizeof(why), "no regroup (%.0f m from the host)", gap);
        Log("[scene] faint #%u over: this game's Sam woke %.0f m from where he fainted (%s; %.1f s fainted; now (%.1f, %.1f, %.1f)): %s", g_ft.self.count,
            o.jump_m, R::FaintEdgeName(o.edge), o.faint_ms / 1000.0, pos[0], pos[1], pos[2], why);
        if (r == R::Regroup::teleport) {
            RegroupBack(now, "her faint", pos);
            char name[64];
            PeerName(name, sizeof(name));
            R::FaintBackText(name, o.jump_m, g_ft.banner, sizeof(g_ft.banner));
            g_ft.banner_until = now + kFaintBannerMs;
            if (g_ft.offer.open) g_ft.offer.open = false;  // one regroup at a time
        }
    } else if (o.edge == R::FaintEdge::lost) {
        Log("[scene] faint #%u over: no position of this game's Sam within %.0f s after it: no regroup", g_ft.self.count, R::kFaintEndWaitMs / 1000.0);
    }
    if (!guest) return;
    // the host's faint (his AREA and his pose)
    R::FaintIn hi;
    hi.faint = fresh && (g_pa.msg.gs & R::kGsFaint) != 0;
    hi.pos_ok = host_ok && !hi.faint;
    for (int i = 0; i < 3; ++i) hi.pos[i] = hp[i];
    hi.now = now;
    const R::FaintOut ho = R::FaintStep(g_ft.host, hi);
    if (ho.edge == R::FaintEdge::start) {
        if (g_ft.host.have_from)
            Log("[scene] faint: the host fainted (his AREA, gs bit 14) at (%.1f, %.1f, %.1f)", g_ft.host.from[0], g_ft.host.from[1], g_ft.host.from[2]);
        else
            Log("[scene] faint: the host fainted (his AREA, gs bit 14), his position before it unknown");
    } else if (ho.edge == R::FaintEdge::moved || ho.edge == R::FaintEdge::stayed) {
        const double gap = pos_ok ? R::FlatDistM(pos, hp) : -1.0;
        const R::Regroup r = R::RegroupAfter(session, false, ho.edge, gap);
        const bool busy = g_ft.back_at > 0;
        Log("[scene] faint over: the host woke %.0f m from where he fainted (%s; %.1f s; now (%.1f, %.1f, %.1f), %.0f m from her): %s", ho.jump_m,
            R::FaintEdgeName(ho.edge), ho.faint_ms / 1000.0, hp[0], hp[1], hp[2], gap,
            r == R::Regroup::offer && !busy ? "the regroup offer opens"
            : r == R::Regroup::offer        ? "no offer (her own regroup runs)"
            : !session                      ? "no regroup (not a host_save=1 guest in a live session)"
            : ho.edge == R::FaintEdge::stayed ? "no regroup (a short jump)"
            : gap < 0                       ? "no regroup (her position unknown)"
                                            : "no regroup (she is near him)");
        if (r == R::Regroup::offer && !busy) {
            R::OfferOpen(g_ft.offer, now, ho.jump_m);
            g_faint_accept.store(false);
            char name[64], t[200];
            PeerName(name, sizeof(name));
            R::RegroupText(name, ho.jump_m, R::kRegroupOfferMs, t, sizeof(t));
            Log("[scene] regroup offer #%u: '%s' (%.0f s; F / the pad's X held %.1f s; scene 10)", g_ft.offer.no, t, R::kRegroupOfferMs / 1000.0,
                R::kRegroupHoldMs / 1000.0);
        }
    } else if (ho.edge == R::FaintEdge::lost) {
        Log("[scene] faint over: no position of the host within %.0f s after it: no regroup offer", R::kFaintEndWaitMs / 1000.0);
    }
    // the offer
    if (g_ft.offer.open) {
        const bool loading = LocalLoading(l);
        R::OfferIn oi;
        oi.gone = !g_ln.up || !session || (fresh && g_pa.msg.phase != R::kSecOpen);
        oi.can = host_ok && pos_ok && !loading && l.area_ok && R::OpenArea(l.area) && !ride::Carried() && coop::WorldReady(nullptr) && g_ft.back_at <= 0;
        oi.gap_m = host_ok && pos_ok ? R::FlatDistM(pos, hp) : -1.0;
        oi.now = now;
        const char* how = "";
        static char hbuf[48];
        if (g_faint_accept.exchange(false)) {
            how = "scene 10";
            g_ft.offer.held_since = now - R::kRegroupHoldMs;  // as held long enough
            oi.pressed = true;
        } else if (overlay::input::GetLocalMode() != overlay::input::LocalMode::host) {
            int idx = -1;
            if (overlay::input::RidePadButtons(500, &idx) & 0x4000u) {  // XINPUT_GAMEPAD_X
                std::snprintf(hbuf, sizeof(hbuf), "the pad's X (XInput #%d)", idx);
                how = hbuf, oi.pressed = true;
            }
        }
        if (!oi.pressed && overlay::input::RideKeyDown()) how = "key F", oi.pressed = true;
        const std::uint32_t no = g_ft.offer.no;
        const double opened = g_ft.offer.since;
        const R::OfferAct a = R::OfferStep(g_ft.offer, oi);
        if (a == R::OfferAct::accept) {
            Log("[scene] regroup offer #%u accepted (%s held, after %.1f s; %.0f m from the host): teleport to the host", no, how, (now - opened) / 1000.0, oi.gap_m);
            RegroupBack(now, "the regroup offer", pos);
        } else if (a != R::OfferAct::none) {
            Log("[scene] regroup offer #%u %s (after %.1f s%s)", no, R::OfferActName(a), (now - opened) / 1000.0,
                a == R::OfferAct::cancel ? (!g_ln.up ? ": no link" : !session ? ": the session is off" : ": the host is in a section") : "");
        }
    }
    // the teleport to the host (her faint, or the accepted offer)
    if (g_ft.back_at > 0 && now >= g_ft.back_at) {
        char m[200] = {};
        if (where == R::RegroupWhere::local_area && !l.area_ok) {
            std::snprintf(m, sizeof(m), "her area unknown");  // a read gap (a load): tried again
        } else if (where != R::RegroupWhere::ok) {
            // review fix (G35): his position is another map's (a section, another region) or she left the open world meanwhile
            Log("[scene] regroup (%s): no regroup (%s): not placed", g_ft.back_what, R::RegroupWhereText(where));
            g_ft.back_at = 0;
            g_ft.told_no_pos = false;
        } else if (!host_ok) {
            std::snprintf(m, sizeof(m), "no fresh host position");
        } else if (const char* gw = g_mg_why.load()) {
            std::snprintf(m, sizeof(m), "%s", gw);  // GitHub issue #27: the move guard (tried again until kRegroupTryMs, then not placed)
        } else if (game::PlacementGate(m, sizeof(m)) == 0 && !LocalLoading(l)) {
            movefade::Cover("the regroup");  // GitHub issue #27 (move_fade=1)
            const bool ok = game::TeleportLocalPlayer(hp[0], hp[1], hp[2] + 0.5, game::TeleportMode::place, m, sizeof(m));
            if (ok) {
                ++g_ft.regroups;
                Log("[scene] regroup #%u (%s): placed at the host's position (%.2f, %.2f, %.2f), %.0f m from where she was: %s", g_ft.regroups, g_ft.back_what,
                    hp[0], hp[1], hp[2], R::FlatDistM(g_ft.back_from, hp), m);
                g_ft.back_at = 0;
                g_ft.check_at = now + kRegroupCheckMs;
            }
        } else if (!m[0]) {
            std::snprintf(m, sizeof(m), "her game is loading");
        }
        if (g_ft.back_at > 0) {
            if (now >= g_ft.back_until) {
                Log("[scene] regroup (%s): NOT placed within %.0f s: %s", g_ft.back_what, kRegroupTryMs / 1000.0, m);
                g_ft.back_at = 0;
            } else {
                if (!g_ft.told_no_pos) Log("[scene] regroup (%s): waiting (%s); tried again every %.0f s", g_ft.back_what, m, kRegroupRetryMs / 1000.0);
                g_ft.told_no_pos = true;
                g_ft.back_at = now + kRegroupRetryMs;
            }
        } else {
            g_ft.told_no_pos = false;
        }
    }
    if (g_ft.check_at > 0 && now >= g_ft.check_at) {
        g_ft.check_at = 0;
        if (host_ok && pos_ok) {
            const double dz = pos[2] - hp[2];
            Log("[scene] regroup #%u check: she is %.1f m from the host (%.1f m flat, dz %.1f)", g_ft.regroups,
                std::sqrt(R::FlatDistM(pos, hp) * R::FlatDistM(pos, hp) + dz * dz), R::FlatDistM(pos, hp), dz);
        } else {
            Log("[scene] regroup #%u check: %s", g_ft.regroups, !host_ok ? "no fresh host position" : "her position unknown");
        }
    }
    // the banner
    char name[64];
    PeerName(name, sizeof(name));
    if (g_ft.offer.open) {
        R::RegroupText(name, g_ft.offer.jump_m, R::OfferLeftMs(g_ft.offer, now), g_ft.text, sizeof(g_ft.text), g_ft.offer.repat, g_ft.offer.fast);
        R::RegroupText(name, g_ft.offer.jump_m, -1, g_ft.event, sizeof(g_ft.event), g_ft.offer.repat, g_ft.offer.fast);  // round 40: no seconds
    } else if (now < g_ft.banner_until) {
        std::snprintf(g_ft.text, sizeof(g_ft.text), "%s", g_ft.banner);
        std::snprintf(g_ft.event, sizeof(g_ft.event), "%s", g_ft.banner);
    }
}

// ---- Round 41 (M7 G57, docs/coop-session.md "Fast travel"): each game tracks its own fast travel (gs bit 12, its Sam's
// position: R::FaintStep with kFastJumpM) and sends FAST start / end to a partner with kCapFast. The guest follows the host's
// (one that moved him more than 500 m): one info-log line, then she is placed at his position (the regroup's teleport, its
// ground probe) once his pose is a live one from after the travel, he is on foot and both are in one open region; after 90 s
// without that the hold-F / pad X offer (FaintTick's). Her own fast travel is never refused: the host's info log says so.
constexpr double kFastRetryMs = 1000, kFastCheckMs = 3000, kFastBannerMs = 8000;
const char* const kFastTeleportFailed = "the teleport failed";
bool SendFast(std::uint8_t phase, std::uint8_t flags, const double* from, const double* to, double jump_m, const Local& l) {
    R::FastMsg m;
    m.phase = phase, m.flags = flags, m.no = g_fast.self.count;
    m.area = l.area_ok ? l.area : R::kNoArea;
    for (int i = 0; i < 3; ++i) {
        m.from[i] = from ? static_cast<float>(from[i]) : 0.0f;
        m.to[i] = to ? static_cast<float>(to[i]) : 0.0f;
    }
    m.jump_m = jump_m >= 0 ? static_cast<float>(jump_m) : -1.0f;
    std::uint8_t b[R::kScnFastSize];
    if (!Send(b, R::EncodeFast(g_ln.seq, m, b, sizeof(b)))) return false;
    ++g_fast.tx;
    return true;
}
void OnPartnerFast(const R::FastMsg& m, double now) {
    const bool guest = g_cfg.role == 2;
    const char* who = guest ? "host" : "guest";
    g_fast.peer_no = m.no;
    g_fast_partner_no.store(m.no);
    if (m.phase == R::kFastStart) {
        g_fast.hold.start_ms = now;
        g_fast.hold.end_ms = -1;
        Log("[scene] fast travel: the %s began a fast travel (FAST #%u, gs bit 12, from (%.1f, %.1f, %.1f)): the partner body hides meanwhile, enemy "
            "mirrors are not released as 'host far' until it ends (60 s at most)", who, m.no, m.from[0], m.from[1], m.from[2]);
        return;
    }
    g_fast.hold.end_ms = now;
    const bool moved = (m.flags & R::kFastFlagMoved) != 0;
    Log("[scene] fast travel: the %s's fast travel #%u over: %.0f m (%s; now (%.1f, %.1f, %.1f), %s)", who, m.no, m.jump_m,
        moved ? "moved" : m.jump_m < 0 ? "position unknown" : "a short one", m.to[0], m.to[1], m.to[2], m.area == R::kNoArea ? "area unknown" : R::AreaLabel(m.area));
    if (!moved) return;
    char name[64];
    PeerName(name, sizeof(name));
    const bool session = guest && g_cfg.host_save && coop::Active() && coop::SessionRole() == 2;
    if (guest && session) {
        R::FastFollowText(name, m.jump_m, g_fast.banner, sizeof(g_fast.banner));
        g_fast.follow = true;
        g_fast.follow_since = now;
        g_fast.follow_room_edges = g_mg.local_edges;
        g_fast.follow_host_room = false;
        g_fast.peer = m;
        g_fast.wait_why = nullptr;
        g_fast.next_try = 0;
        Log("[scene] fast travel follow: '%s' on her info log; she is placed at the host once his pose is fresh and he is on foot (%.0f s, then "
            "the hold-F / pad X offer)", g_fast.banner, R::kFastAutoMs / 1000.0);
    } else {
        R::FastAwayText(name, m.jump_m, g_fast.banner, sizeof(g_fast.banner));
        Log("[scene] fast travel: '%s' on your info log (%s)", g_fast.banner,
            guest ? "no follow: not a host_save=1 guest in a live session"
                  : "the guest's own fast travel: never refused (ft_follow); she rejoins you by walking, the late-join teleport or Teleport to partner");
    }
    g_fast.banner_until = now + kFastBannerMs;
}
void FastTick(double now, const Local& l, game::Entity* local) {
    g_fast.text[0] = 0;
    if (!g_cfg.ft_follow) {
        g_fast_local.store(false);
        g_fast_partner.store(false);
        return;
    }
    const bool guest = g_cfg.role == 2;
    char me[32];
    OwnWho(me, sizeof(me));
    double pos[3] = {};
    const bool pos_ok = SamPos(local, pos);
    const bool travel = l.gs_ok && ((l.cur | l.req) & R::kGsFastTravel) != 0;
    g_fast_local.store(travel);
    g_fast_partner.store(g_ln.up && R::TravelHeld(g_fast.hold, now));
    // this game's own fast travel
    R::FaintIn in;
    in.faint = travel;
    in.pos_ok = pos_ok && !travel;
    for (int i = 0; i < 3; ++i) in.pos[i] = pos[i];
    in.now = now;
    const R::FaintOut o = R::FaintStep(g_fast.self, in, R::kFastJumpM);
    const bool peer = AnyCan(R::kCapFast);
    const std::uint8_t mine = guest ? R::kFastFlagGuest : 0;
    if (o.edge == R::FaintEdge::start) {
        const bool sent = peer && SendFast(R::kFastStart, mine, g_fast.self.have_from ? g_fast.self.from : nullptr, nullptr, -1, l);
        if (g_fast.self.have_from)
            Log("[scene] fast travel #%u: this game's Sam (%s) began a fast travel (gs bit 12) at (%.1f, %.1f, %.1f)%s", g_fast.self.count, me,
                g_fast.self.from[0], g_fast.self.from[1], g_fast.self.from[2], sent ? ": FAST start sent" : peer ? ": FAST start NOT sent" : "");
        else
            Log("[scene] fast travel #%u: this game's Sam (%s) began a fast travel (gs bit 12), his position before it unknown%s", g_fast.self.count, me,
                sent ? ": FAST start sent" : "");
    } else if (o.edge == R::FaintEdge::moved || o.edge == R::FaintEdge::stayed || o.edge == R::FaintEdge::lost) {
        const bool moved = o.edge == R::FaintEdge::moved;
        const bool sent = peer && SendFast(R::kFastEnd, static_cast<std::uint8_t>(mine | (moved ? R::kFastFlagMoved : 0)),
                                           g_fast.self.have_from ? g_fast.self.from : nullptr, o.edge == R::FaintEdge::lost ? nullptr : pos, o.jump_m, l);
        const char* what = !moved           ? (o.edge == R::FaintEdge::lost ? "no position after it: not followed" : "a short one: not followed")
                           : !peer          ? "no partner takes FAST (kCapFast)"
                           : !sent          ? "FAST end NOT sent"
                           : guest          ? "her own fast travel: never refused (ft_follow), the host's info log says so; she rejoins him by walking, "
                                              "the late-join teleport or Teleport to partner"
                                            : "FAST end sent: the guest is taken to him";
        if (o.edge == R::FaintEdge::lost)
            Log("[scene] fast travel #%u over: no position of this game's Sam within %.0f s after it: %s", g_fast.self.count, R::kFaintEndWaitMs / 1000.0, what);
        else
            Log("[scene] fast travel #%u over: this game's Sam moved %.0f m (%s; %.1f s travelling; now (%.1f, %.1f, %.1f)): %s", g_fast.self.count, o.jump_m,
                moved ? "moved" : "stayed", o.faint_ms / 1000.0, pos[0], pos[1], pos[2], what);
        // her own fast travel ends a follow of the host's she had not taken yet (she chose where to be)
        if (guest && g_fast.follow) {
            Log("[scene] fast travel follow: dropped (her own fast travel)");
            g_fast.follow = false;
        }
    }
    // GitHub issue #27 (move_room_guard): a pending follow is dropped when she is in her private room or entered / left one since
    // his FAST (her own trip, a safe house): it never fires minutes later when she comes out
    if (guest && g_fast.follow && R::FastFollowRoomDrop(g_cfg.move_room_guard, g_mg.local_in, g_fast.follow_room_edges, g_mg.local_edges)) {
        Log("[scene] fast travel follow: dropped (%s since his FAST, %.1f s ago: move_room_guard)",
            g_mg.local_in ? "she is in her private room" : "she entered or left her private room", (now - g_fast.follow_since) / 1000.0);
        g_fast.follow = false;
    }
    // the guest: the host's fast travel followed
    if (guest && g_fast.follow) {
        double hp[3] = {};
        float yaw = 0;
        bool riding = false;
        double rx = 0;
        const bool have = sync::PartnerNewestPose(hp, &yaw, &riding, &rx);
        const bool host_fresh = have && now - rx <= kFaintPoseFreshMs && std::isfinite(hp[0]) && std::isfinite(hp[1]) && std::isfinite(hp[2]);
        const bool session = g_cfg.host_save && coop::Active() && coop::SessionRole() == 2 && g_ln.up;
        const bool fresh = g_pa.have && now - g_pa.rx_ms <= R::kAreaStaleMs;
        const R::RegroupWhere where = R::RegroupPlace(fresh, g_pa.msg, l.area_ok, l.area);
        R::FastFollowIn fi;
        fi.on = session;
        fi.where = where;
        fi.where_known = !(where == R::RegroupWhere::local_area && !l.area_ok);
        fi.host_fresh = host_fresh;
        fi.host_riding = riding;
        const double to[3] = {g_fast.peer.to[0], g_fast.peer.to[1], g_fast.peer.to[2]};
        fi.host_to_dest_m = host_fresh ? R::FlatDistM(hp, to) : -1.0;
        fi.gap_m = host_fresh && pos_ok ? R::FlatDistM(pos, hp) : -1.0;
        fi.since_ms = now - g_fast.follow_since;
        char gm[200] = {};
        fi.can = pos_ok && !travel && !LocalLoading(l) && !ride::Carried() && coop::WorldReady(nullptr) && g_ft.back_at <= 0;
        // GitHub issue #27: the move guard (the host in his room after his trip, or out of it under 10 s): she waits (90 s, then the
        // hold-F offer as before)
        const char* gw = g_mg_why.load();
        if (fi.can && gw) {
            fi.can = false;
            std::snprintf(gm, sizeof(gm), "%s", gw);
        }
        // GitHub issue #27 follow-up (ft_room_offer=1): a follow the guard held for the host's room becomes the offer once he is out
        if (g_cfg.ft_room_offer) {
            if (!g_fast.follow_host_room && R::FastRoomSat(g_mg.partner_in, fi.since_ms)) {
                g_fast.follow_host_room = true;
                Log("[scene] fast travel follow: the host sits in his private room %.0f s after his FAST: no automatic teleport later; the "
                    "hold-F / pad X offer once he is out (%.0f s at most; ft_room_offer=1)", fi.since_ms / 1000.0, R::kFastRoomHoldMaxMs / 1000.0);
            }
            fi.host_room = g_fast.follow_host_room && gw && g_mg.partner_room;
            fi.host_room_held = g_fast.follow_host_room && !gw;
        }
        if (fi.can && now >= g_fast.next_try) fi.can = game::PlacementGate(gm, sizeof(gm)) == 0;
        else if (fi.can) fi.can = false;  // the 1 s retry pace
        const R::FastAct a = R::FastFollow(fi);
        const double after = fi.since_ms / 1000.0;
        if (a == R::FastAct::teleport) {
            char m[200] = {};
            g_fast.next_try = now + kFastRetryMs;
            movefade::Cover("the fast travel follow");  // GitHub issue #27: the game's own screen fade (move_fade=1)
            if (game::TeleportLocalPlayer(hp[0], hp[1], hp[2] + 0.5, game::TeleportMode::place, m, sizeof(m))) {
                ++g_fast.follows;
                for (int i = 0; i < 3; ++i) g_fast.follow_from[i] = pos[i];
                Log("[scene] fast travel follow #%u: placed at the host's position (%.2f, %.2f, %.2f), %.0f m from where she was, %.1f s after his FAST: %s",
                    g_fast.follows, hp[0], hp[1], hp[2], fi.gap_m, after, m);
                g_fast.follow = false;
                g_fast.check_at = now + kFastCheckMs;
            } else if (g_fast.wait_why != kFastTeleportFailed) {
                Log("[scene] fast travel follow: the teleport failed (%s); tried again every %.0f s", m, kFastRetryMs / 1000.0);
                g_fast.wait_why = kFastTeleportFailed;
            }
        } else if (a == R::FastAct::nearby) {
            Log("[scene] fast travel follow: not needed (she is %.0f m from the host, %.1f s after his FAST)", fi.gap_m, after);
            g_fast.follow = false;
        } else if (a == R::FastAct::elsewhere) {
            Log("[scene] fast travel follow: not here (%s): the area follow takes her there", R::RegroupWhereText(where));
            g_fast.follow = false;
        } else if (a == R::FastAct::off) {
            Log("[scene] fast travel follow: dropped (%s)", !g_ln.up ? "no link" : "the session is off");
            g_fast.follow = false;
        } else if (a == R::FastAct::room_drop) {
            Log("[scene] fast travel follow: dropped (the host stayed in his private room %.0f s after his FAST: ft_room_offer=1)", after);
            g_fast.follow = false;
        } else if (a == R::FastAct::offer && fi.host_room_held) {
            // ft_room_offer=1: he is out of his room: the offer, never the automatic teleport
            g_fast.follow = false;
            if (!g_cfg.faint_regroup || g_ft.offer.open || g_ft.back_at > 0) {
                Log("[scene] fast travel follow: the host is out of his private room (%.1f s after his FAST): no offer (%s)", after,
                    !g_cfg.faint_regroup ? "faint_regroup=0" : "another regroup runs");
            } else {
                R::OfferOpen(g_ft.offer, now, g_fast.peer.jump_m, false, true);
                g_faint_accept.store(false);
                char name[64], t[200];
                PeerName(name, sizeof(name));
                R::RegroupText(name, g_fast.peer.jump_m, -1, t, sizeof(t), false, true);
                Log("[scene] fast travel follow: the host is out of his private room (%.1f s after his FAST; ft_room_offer=1): regroup offer #%u: "
                    "'%s' (%.0f s; F / the pad's X held %.1f s; scene 10)", after, g_ft.offer.no, t, R::kRegroupOfferMs / 1000.0, R::kRegroupHoldMs / 1000.0);
            }
        } else if (a == R::FastAct::offer) {
            g_fast.follow = false;
            if (!g_cfg.faint_regroup || g_ft.offer.open || g_ft.back_at > 0) {
                Log("[scene] fast travel follow: not placed within %.0f s (%s): no offer (%s)", R::kFastAutoMs / 1000.0, R::FastWaitText(fi),
                    !g_cfg.faint_regroup ? "faint_regroup=0" : "another regroup runs");
            } else {
                R::OfferOpen(g_ft.offer, now, g_fast.peer.jump_m, false, true);
                g_faint_accept.store(false);
                char name[64], t[200];
                PeerName(name, sizeof(name));
                R::RegroupText(name, g_fast.peer.jump_m, -1, t, sizeof(t), false, true);
                Log("[scene] fast travel follow: not placed within %.0f s (%s): regroup offer #%u: '%s' (%.0f s; F / the pad's X held %.1f s; scene 10)",
                    R::kFastAutoMs / 1000.0, R::FastWaitText(fi), g_ft.offer.no, t, R::kRegroupOfferMs / 1000.0, R::kRegroupHoldMs / 1000.0);
            }
        } else {
            const char* why = R::FastWaitText(fi);
            if (std::strcmp(why, "she cannot be placed now") == 0 && gm[0]) why = "the placement gate";
            if (why != g_fast.wait_why) {
                Log("[scene] fast travel follow: waiting (%s%s%s)", why, gm[0] ? ": " : "", gm[0] ? gm : "");
                g_fast.wait_why = why;
            }
        }
    }
    if (g_fast.check_at > 0 && now >= g_fast.check_at) {
        g_fast.check_at = 0;
        double hp[3] = {};
        if (HostPose(now, hp) && pos_ok) {
            const double dz = pos[2] - hp[2], flat = R::FlatDistM(pos, hp);
            Log("[scene] fast travel follow #%u check: she is %.1f m from the host (%.1f m flat, dz %.1f)", g_fast.follows, std::sqrt(flat * flat + dz * dz), flat, dz);
        } else {
            Log("[scene] fast travel follow #%u check: %s", g_fast.follows, pos_ok ? "no fresh host position" : "her position unknown");
        }
    }
    if (now < g_fast.banner_until) std::snprintf(g_fast.text, sizeof(g_fast.text), "%s", g_fast.banner);
}

// ---------------------------------------------------------------- Round 38 (M4 G34): what a real death does (log only)
// Each game's own down (gs bit 42 PlayerDied, KnotSpace bit 9, GameOver bit 13) and, on the guest, the host's (his AREA's
// KnotSpace / GameOver bits, his newest pose), from where it began to where it ended (R::FaintStep's tracker: the last
// position before it, the position 2 s after the bits clear), with whether this game loaded meanwhile (a load or setup, or a
// new local player entity). The measurement of the host's death: a repatriation in place, a Retry (coop_session's
// "repatriation" lines) or a Game Over. Nothing is changed in either game.
struct DownWatch {
    R::FaintTrack self, host;
    std::uint64_t self_bits = 0, host_bits = 0;  // every down bit seen while it lasted
    bool self_load = false, host_load = false;   // this game loaded meanwhile
    std::uintptr_t self_player = 0, host_player = 0;  // the local player entity at its start
} g_dw;
constexpr std::uint64_t kDownWatchBits = R::kGsKnotSpace | R::kGsGameOver | kGsPlayerDiedBit;
void DownBitsText(std::uint64_t bits, char* out, std::size_t cap) {
    std::snprintf(out, cap, "%s%s%s%s", (bits & kGsPlayerDiedBit) ? "died (bit 42) " : "", (bits & R::kGsKnotSpace) ? "Knot Space (bit 9) " : "",
                  (bits & R::kGsGameOver) ? "Game Over (bit 13) " : "", bits ? "" : "none ");
    const std::size_t n = std::strlen(out);
    if (n && out[n - 1] == ' ') out[n - 1] = 0;
}
void DownWatchTick(double now, const Local& l, game::Entity* local) {
    if (g_cfg.role != 1 && g_cfg.role != 2) return;
    const std::uintptr_t player = reinterpret_cast<std::uintptr_t>(local);
    const bool loading = LocalLoading(l);
    double pos[3] = {};
    const bool pos_ok = SamPos(local, pos);
    const std::uint64_t bits = l.gs_ok ? ((l.cur | l.req) & kDownWatchBits) : 0;
    char me[32];
    OwnWho(me, sizeof(me));
    char t[96];
    {
        R::FaintIn in;
        in.faint = bits != 0;
        in.pos_ok = pos_ok && !in.faint && !loading;
        for (int i = 0; i < 3; ++i) in.pos[i] = pos[i];
        in.now = now;
        const R::FaintOut o = R::FaintStep(g_dw.self, in);
        if (g_dw.self.on) {
            g_dw.self_bits |= bits;
            if (loading || (g_dw.self_player && player != g_dw.self_player)) g_dw.self_load = true;
        }
        if (o.edge == R::FaintEdge::start) {
            g_dw.self_bits = bits, g_dw.self_load = false, g_dw.self_player = player;
            DownBitsText(bits, t, sizeof(t));
            if (g_dw.self.have_from)
                Log("[scene] down #%u: this game's Sam (%s) is down (%s) at (%.1f, %.1f, %.1f)", g_dw.self.count, me, t, g_dw.self.from[0], g_dw.self.from[1],
                    g_dw.self.from[2]);
            else
                Log("[scene] down #%u: this game's Sam (%s) is down (%s), his position before it unknown", g_dw.self.count, me, t);
        } else if (o.edge == R::FaintEdge::moved || o.edge == R::FaintEdge::stayed) {
            DownBitsText(g_dw.self_bits, t, sizeof(t));
            Log("[scene] down #%u over after %.1f s: this game's Sam is back %.0f m from where he went down (%s; now (%.1f, %.1f, %.1f)); seen: %s; %s",
                g_dw.self.count, o.faint_ms / 1000.0, o.jump_m, o.edge == R::FaintEdge::moved ? "moved" : "in place", pos[0], pos[1], pos[2], t,
                g_dw.self_load ? "this game loaded meanwhile (a Retry or a load)" : "no load here (a repatriation in place)");
        } else if (o.edge == R::FaintEdge::lost) {
            Log("[scene] down #%u over: no position of this game's Sam within %.0f s after it", g_dw.self.count, R::kFaintEndWaitMs / 1000.0);
        }
    }
    if (g_cfg.role != 2) return;
    const bool fresh = g_pa.have && now - g_pa.rx_ms <= R::kAreaStaleMs;
    double hp[3] = {};
    const bool host_ok = HostPose(now, hp);
    const std::uint64_t hb = fresh ? (g_pa.msg.gs & (R::kGsKnotSpace | R::kGsGameOver)) : 0;
    R::FaintIn hi;
    hi.faint = hb != 0;
    hi.pos_ok = host_ok && !hi.faint;
    for (int i = 0; i < 3; ++i) hi.pos[i] = hp[i];
    hi.now = now;
    const R::FaintOut ho = R::FaintStep(g_dw.host, hi);
    g_host_down = g_dw.host.on;  // review fix (G33): Presence's banner-only rule for his cutscenes meanwhile
    if (g_dw.host.on) {
        g_dw.host_bits |= hb;
        if (loading || (g_dw.host_player && player != g_dw.host_player)) g_dw.host_load = true;
    }
    if (ho.edge == R::FaintEdge::start) {
        g_dw.host_bits = hb, g_dw.host_load = false, g_dw.host_player = player;
        DownBitsText(hb, t, sizeof(t));
        Log("[scene] down: the host is down (his AREA: %s)%s", t, g_dw.host.have_from ? "" : ", his position before it unknown");
    } else if (ho.edge == R::FaintEdge::moved || ho.edge == R::FaintEdge::stayed) {
        DownBitsText(g_dw.host_bits, t, sizeof(t));
        const double gap = pos_ok ? R::FlatDistM(pos, hp) : -1.0;
        // Round 38 (G34): a death without a checkpoint brings him back at his last save's place with no load request (run
        // 20261204-025829: 3.0 km away, the same world): G35's one-time regroup offer, with its own text. Not after a load of
        // hers (his Retry: the repatriation teleport) nor while her own regroup runs.
        const bool session = g_cfg.host_save && coop::Active() && coop::SessionRole() == 2;
        const R::Regroup r = R::RegroupAfter(g_cfg.faint_regroup && session, false, ho.edge, gap);
        const bool offer = r == R::Regroup::offer && !g_dw.host_load && !g_ft.offer.open && g_ft.back_at <= 0;
        Log("[scene] down over: the host is back after %.1f s, %.0f m from where he went down (%s; now (%.1f, %.1f, %.1f), %.0f m from her); seen: %s; %s; %s",
            ho.faint_ms / 1000.0, ho.jump_m, ho.edge == R::FaintEdge::moved ? "moved" : "in place", hp[0], hp[1], hp[2], gap, t,
            g_dw.host_load ? "her game loaded meanwhile" : "no load here",
            offer                                   ? "the regroup offer opens (his repatriation)"
            : r != R::Regroup::offer && !g_cfg.faint_regroup ? "no regroup (faint_regroup=0)"
            : r != R::Regroup::offer && !session    ? "no regroup (not a host_save=1 guest in a live session)"
            : r != R::Regroup::offer && ho.edge == R::FaintEdge::stayed ? "no regroup (a short jump)"
            : r != R::Regroup::offer && gap < 0     ? "no regroup (her position unknown)"
            : r != R::Regroup::offer                ? "no regroup (she is near him)"
            : g_dw.host_load                        ? "no offer (her game loaded: the repatriation teleport's)"
                                                    : "no offer (another regroup runs)");
        if (offer) {
            R::OfferOpen(g_ft.offer, now, ho.jump_m, true);
            g_faint_accept.store(false);
            char name[64], rt[200];
            PeerName(name, sizeof(name));
            R::RegroupText(name, ho.jump_m, R::kRegroupOfferMs, rt, sizeof(rt), true);
            Log("[scene] regroup offer #%u: '%s' (%.0f s; F / the pad's X held %.1f s; scene 10)", g_ft.offer.no, rt, R::kRegroupOfferMs / 1000.0,
                R::kRegroupHoldMs / 1000.0);
        }
    } else if (ho.edge == R::FaintEdge::lost) {
        Log("[scene] down over: no position of the host within %.0f s after it", R::kFaintEndWaitMs / 1000.0);
    }
}

}  // namespace

void Install(const Config& cfg) noexcept {
    if (g_installed) return;
    g_installed = true;
    g_cfg.sync = cfg.cutscene_sync;
    g_cfg.hold = cfg.cutscene_hold;
    g_cfg.hold_max_s = cfg.cutscene_hold_max_s;
    g_cfg.terminal_free = cfg.cutscene_terminal_free;
    g_cfg.host_save = cfg.host_save;
    g_cfg.role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_cfg.probes = automation::Enabled() || cfg.dev_tools;
    g_cfg.pause_sync = cfg.cutscene_pause_sync;
    g_cfg.guest_skip = cfg.cutscene_guest_skip == 0 ? 0 : 1;
    g_cfg.stage_c = (g_cfg.role == 1 || g_cfg.role == 2) && g_cfg.host_save && g_cfg.sync;
    g_cfg.story_warn = (g_cfg.role == 1 || g_cfg.role == 2) && !g_cfg.host_save && g_cfg.sync && cfg.story_warn;
    g_cfg.section = (g_cfg.role == 1 || g_cfg.role == 2) && g_cfg.sync && cfg.section_follow;
    g_cfg.section_hold = cfg.section_hold;
    g_cfg.follow_area = cfg.section_follow_area;
    g_cfg.cut_follow = (g_cfg.role == 1 || g_cfg.role == 2) && g_cfg.host_save && g_cfg.sync && cfg.cut_follow;
    g_cfg.resync = g_cfg.cut_follow && cfg.cut_resync;   // GitHub issue #2 r5 stage 3
    g_cfg.force = g_cfg.cut_follow && cfg.cut_force;     // GitHub issue #2 r5 stage 5
    // GitHub issue #2 r5 stage 6; review fix (r5 finding 7): its own key, cut_follow_area_early (default 0)
    g_cfg.area_early = g_cfg.role == 2 && g_cfg.cut_follow && cfg.cut_follow_area_s > 0 && cfg.cut_follow_area_early;
    g_cfg.skip_relay_test = g_cfg.role == 1 && g_cfg.stage_c && cfg.cut_skip_relay_test && automation::Enabled();
    if (cfg.cut_skip_relay_test && g_cfg.role == 1)
        Log("[scene] cut_skip_relay_test=1: %s", g_cfg.skip_relay_test ? "your skip is NOT sent to the guest (a hidden-run test)" : "ignored (not a hidden run)");
    g_cfg.intro_link = g_cfg.role == 2 && g_cfg.host_save && g_cfg.section && cfg.section_intro_link;
    g_cfg.rescue = g_cfg.role == 2 && g_cfg.host_save && g_cfg.section && cfg.section_rescue;
    g_cfg.down_rejoin = (g_cfg.role == 1 || g_cfg.role == 2) && g_cfg.host_save && g_cfg.sync && cfg.down_rejoin;
    g_cfg.story_seam = g_cfg.down_rejoin && g_cfg.role == 2 && cfg.down_story_seam;
    g_cfg.faint_regroup = (g_cfg.role == 1 || g_cfg.role == 2) && g_cfg.sync && cfg.faint_regroup;
    g_cfg.orders = (g_cfg.role == 1 || g_cfg.role == 2) && g_cfg.sync && cfg.order_relay;
    g_cfg.mission = (g_cfg.role == 1 || g_cfg.role == 2) && g_cfg.host_save && g_cfg.sync && cfg.mission_watch;
    g_cfg.sub = (g_cfg.role == 1 || g_cfg.role == 2) && g_cfg.sync && cfg.sub_relay;
    g_cfg.ft_follow = (g_cfg.role == 1 || g_cfg.role == 2) && g_cfg.sync && cfg.ft_follow;
    g_cfg.ft_room_offer = cfg.ft_room_offer;
    g_cfg.frange_follow = cfg.frange_follow;
    g_cfg.move_room_guard = cfg.move_room_guard;
    g_cfg.room_own = cfg.cut_room_own;
    g_cfg.tp_beside = cfg.follow_tp_beside;
    g_cfg.split = cfg.split.player;
    Log("[scene] move guard %s", g_cfg.move_room_guard ? "on (move_room_guard=1: no automatic move while either player is in a private room, under 10 s after one was left, or in a room passage cutscene)" : "off (move_room_guard=0)");
    InstallChecks();
    if (g_cfg.probes || g_cfg.stage_c) InstallHooks();
    Log("[scene] cutscene presence %s (role %s, cutscene_hold=%d, host_save=%d)", g_cfg.sync ? "on" : "off (cutscene_sync=0)", RoleText(g_cfg.role),
        g_cfg.hold ? 1 : 0, g_cfg.host_save ? 1 : 0);
    if (g_cfg.role == 2 && g_cfg.host_save && g_cfg.sync && g_cfg.hold) {
        if (g_cfg.hold_max_s > 0)
            Log("[scene] cutscene hold: at most %d s behind a host cutscene this game cannot follow, then Keep playing (cutscene_hold_max_s; "
                "the F9 menu's Keep playing earlier); the host's Game Over / Knot Space in the open world: a banner only",
                g_cfg.hold_max_s);
        else
            Log("[scene] cutscene hold: until the host's cutscene ends (cutscene_hold_max_s=0: the 10 min cap only; the F9 menu's Keep "
                "playing); the host's Game Over / Knot Space in the open world: a banner only");
    }
    // Stage C (section 45): host_save=1 only.
    const char* off = g_cfg.role != 1 && g_cfg.role != 2 ? "solo"
                      : !g_cfg.host_save                 ? "host_save=0"
                      : !g_cfg.sync                      ? "cutscene_sync=0"
                                                         : nullptr;
    g_mirror_ok = !off && g_cfg.pause_sync && g_hook_open && g_hook_close && g_open_ok && g_continue_ok;
    g_skipctl_ok = !off && g_hook_skip;
    if (g_mirror_ok) Log("[scene] pause mirror on (cutscene_pause_sync=1; a held guest's START pauses / resumes the host's cutscene)");
    else
        Log("[scene] pause mirror off (%s)", off                      ? off
                                             : !g_cfg.pause_sync      ? "cutscene_pause_sync=0"
                                             : !g_hook_open || !g_hook_close ? "the OnOpen / OnClose detour is off"
                                                                       : "the open request / OnContinue byte check");
    if (g_skipctl_ok) Log("[scene] skip: the host's alone (cutscene_guest_skip=%s)", R::GuestSkipName(g_cfg.guest_skip));
    else Log("[scene] skip control off (%s)", off ? off : "the OnSkip detour is off");
    // Stage E (section 46): the linear sections.
    if (g_cfg.section)
        Log("[scene] section follow on (role %s, section_hold=%d, host_save=%d%s; pending area %s)", RoleText(g_cfg.role), g_cfg.section_hold ? 1 : 0,
            g_cfg.host_save ? 1 : 0, g_cfg.host_save ? "" : ": a banner only", g_pending_ok ? "ok" : "off");
    else
        Log("[scene] section follow off (%s)", g_cfg.role != 1 && g_cfg.role != 2 ? "solo" : !g_cfg.sync ? "cutscene_sync=0" : "section_follow=0");
    // Round 33 S2: the guest's own area change after the host's (AreaFollowTick).
    if (g_cfg.section && g_cfg.role == 2)
        Log("[scene] section area follow %s (section_follow_area=%d)",
            !g_cfg.host_save       ? "off: host_save=0"
            : g_cfg.follow_area    ? "on: every section and open region"
                                   : "on: the flashbacks only",
            g_cfg.follow_area ? 1 : 0);
    // Round 34: the guest's section intro link (IntroLinked, the kept SKIP).
    if (g_cfg.role == 2)
        Log("[scene] section intro link %s (section_intro_link=%d)",
            g_cfg.intro_link          ? "on: the host's skip of a section's intro also ends this game's copy"
            : !g_cfg.host_save        ? "off: host_save=0"
            : !g_cfg.section          ? "off: section follow is off"
                                      : "off",
            cfg.section_intro_link ? 1 : 0);
    // Round 35 S0: the guest's fall rescue, death guard and down timeout in the linear sections (RescueTick).
    if (g_cfg.role == 2)
        Log("[scene] section rescue %s (section_rescue=%d)",
            g_cfg.rescue              ? "on: a fall out of a section is caught, and 20 s down there moves her game on"
            : !g_cfg.host_save        ? "off: host_save=0"
            : !g_cfg.section          ? "off: section follow is off"
                                      : "off",
            cfg.section_rescue ? 1 : 0);
    // Round 38 (G31): the guest down in the open world (RescueTick, SCN1 DOWN, coop_session's offer of the host's newest save).
    if (g_cfg.role == 1 || g_cfg.role == 2)
        Log("[scene] down rejoin %s (down_rejoin=%d)",
            g_cfg.down_rejoin ? (g_cfg.role == 2 ? "on: down 3 s in the open world she loads the host's save waiting for her, else asks for his newest "
                                                   "save, then goes to him"
                                                 : "on: the guest's DOWN shows '<guest> is down' and her ask offers your newest save")
            : !g_cfg.host_save ? "off: host_save=0"
            : !g_cfg.sync      ? "off: cutscene_sync=0"
                               : "off",
            cfg.down_rejoin ? 1 : 0);
    // Round 38 (G35): the faint's banner and the regroup after it (FaintTick; the AREA's Faint bit, DOWN kDownFaint, the beacon).
    if (g_cfg.role == 1 || g_cfg.role == 2)
        Log("[scene] faint regroup %s (faint_regroup=%d)",
            !g_cfg.faint_regroup ? (!g_cfg.sync ? "off: cutscene_sync=0" : "off")
            : !g_cfg.host_save   ? "on: the faint's banner only (host_save=0: no regroup)"
            : g_cfg.role == 2    ? "on: her faint that moves her over 200 m takes her back to the host; his opens a one-time offer (hold F or the pad's X)"
                                 : "on: his faint is a banner and a regroup offer on the guest's screen; hers a banner here",
            cfg.faint_regroup ? 1 : 0);
    // Round 41 (G57): fast travel (FastTick; SCN1 FAST). The decision for the guest's own fast travel: never refused, announced.
    if (g_cfg.role == 1 || g_cfg.role == 2)
        Log("[scene] fast travel follow %s (ft_follow=%d)",
            !g_cfg.ft_follow   ? (!g_cfg.sync ? "off: cutscene_sync=0" : "off")
            : !g_cfg.host_save ? "on: a fast travel over 500 m is a line in the partner's info log only (host_save=0: no follow)"
            : g_cfg.role == 2  ? "on: the host's fast travel over 500 m takes her to him once his pose is fresh and he is on foot (90 s, then "
                                 "hold F or the pad's X); her own is never refused, the host's info log says so"
                               : "on: his fast travel over 500 m takes the guest to him; hers is never refused, a line in his info log",
            cfg.ft_follow ? 1 : 0);
    // Round 41 (G58): the region follow's landing (AreaFollowTick, ArrivalTick) and Frange.
    if (g_cfg.role == 2 && g_cfg.section && g_cfg.host_save && g_cfg.follow_area)
        Log("[scene] arrival points on: no fresh on-foot host position: beside his vehicle (%.0f m, he drives), the facility nearest his last position "
            "in that region (%d facilities), the region's default facility; then a %.0f m snap to him or to the ground for %.0f s. Frange follow %s "
            "(frange_follow=%d)",
            R::kVehicleSideM, storyrules::kFacilityCount, R::kArrivalNearM, R::kArrivalSnapMs / 1000.0,
            g_cfg.frange_follow ? "on: at the game's firing_entrance_start (not proven stuck-free)" : "off, the safe default: a banner only, she stays",
            g_cfg.frange_follow ? 1 : 0);
}

// GitHub issue #2 stage 1 (log only, both roles): every local cut's begin with Sam's place, then each new root it runs named
// from the root table, with how long after the begin it showed (the root is often zero for a tick at a kind 1 begin, and
// churns inside one cut). A root that is a demo row's with a Scene GUID logs that Scene's fields once (story_jump's guarded
// read). The partner's CUT roots are named the same way, once each. Nothing here changes what the cut sync does.
struct CutRootLog {
    std::uint32_t cut_no = 0;
    std::uint8_t seen[8][16] = {};
    int n = 0;
    int head = 0;
    std::uint32_t partner_cut_no = 0;
    std::uint8_t partner_seen[8][16] = {};
    int partner_n = 0;
    int partner_head = 0;
} g_crl;
// true when `guid` was not in `seen` yet (and now is). The list is a ring of the last 8 roots, so a ninth distinct root
// is stored too and logs exactly once while it stays current; returning true for an unstored root would log (and read
// the Scene fields) on every tick for as long as it ran.
bool FirstRoot(std::uint8_t (&seen)[8][16], int& n, int& head, const std::uint8_t* guid) {
    for (int i = 0; i < n; ++i)
        if (std::memcmp(seen[i], guid, 16) == 0) return false;
    std::memcpy(seen[head], guid, 16);
    head = (head + 1) % 8;
    if (n < 8) ++n;
    return true;
}
void CutRootTick(game::Entity* local, double now) {
    if (g_lc.kind && g_lc.cut_no != g_crl.cut_no) {
        g_crl.cut_no = g_lc.cut_no;
        g_crl.n = 0;
        g_crl.head = 0;
        double p[3];
        if (SamPos(local, p))
            Log("[scene] cut begin #%u at %.1f %.1f %.1f (kind %d; area %d)", g_lc.cut_no, p[0], p[1], p[2], g_lc.kind,
                g_lc.area == 0xFFFF ? -1 : static_cast<int>(g_lc.area));
        else Log("[scene] cut begin #%u at an unknown place (kind %d; area %d)", g_lc.cut_no, g_lc.kind, g_lc.area == 0xFFFF ? -1 : static_cast<int>(g_lc.area));
    }
    if (g_lc.kind && !R::GuidZero(g_lc.guid) && FirstRoot(g_crl.seen, g_crl.n, g_crl.head, g_lc.guid)) {
        char gt[40], rt[160];
        R::GuidText(g_lc.guid, gt, sizeof(gt));
        storycat::RootText(g_lc.guid, rt, sizeof(rt));
        Log("[scene] cut #%u root %s: %s (%.0f ms after its begin; kind %d)", g_lc.cut_no, gt, rt, g_lc.kind_since > 0 ? now - g_lc.kind_since : 0.0, g_lc.kind);
        const storycat::RootRow* r = storycat::Root(storycat::FindRoot(g_lc.guid));
        const storycat::DemoRow* d = r ? storycat::Demo(r->row) : nullptr;
        if (d && !storycat::GuidZero(d->guid)) {
            char who[32];
            std::snprintf(who, sizeof(who), "cut #%u", g_lc.cut_no);
            storyjump::LogSceneFields(r->row, who);
        }
    }
    if (g_pc.have && g_pc.cut.kind && !R::GuidZero(g_pc.cut.guid)) {
        if (g_pc.cut.cut_no != g_crl.partner_cut_no) {
            g_crl.partner_cut_no = g_pc.cut.cut_no;
            g_crl.partner_n = 0;
            g_crl.partner_head = 0;
        }
        if (FirstRoot(g_crl.partner_seen, g_crl.partner_n, g_crl.partner_head, g_pc.cut.guid)) {
            char gt[40], rt[160];
            R::GuidText(g_pc.cut.guid, gt, sizeof(gt));
            storycat::RootText(g_pc.cut.guid, rt, sizeof(rt));
            Log("[scene] partner cut #%u root %s: %s (kind %d)", g_pc.cut.cut_no, gt, rt, g_pc.cut.kind);
        }
    }
}

// ---- split screen: one word about this player's moment for the other game on this PC (split_rules.hpp "one screen")
namespace {
constexpr std::uint32_t kSplitTickMs = 1500;      // no game tick for this long: the game loads
std::atomic<std::uint64_t> g_split_word{0};       // the word << 32 | GetTickCount of that tick
struct SplitCutClass {
    std::uint32_t cut_no = 0;
    int cls = -1;  // the running cutscene's last known root class (-1 none): a root is zero for moments inside one cutscene
} g_split_cls;

void SplitTick(const Local& l, bool have_player) noexcept {
    const std::uint64_t gs = l.gs_ok ? (l.cur | l.req) : 0;
    const CutSync cs = GetCutSync();
    const cutfollow::SplitCut cf = cutfollow::SplitState(cs.cut_no);
    std::uint32_t w = split::kSceneKnown;
    if (cs.link_up) w |= split::kSceneLink;
    if (cs.kind != 0) {
        w |= split::kSceneIn;
        if (g_split_cls.cut_no != cs.cut_no) g_split_cls = {cs.cut_no, -1};
        if (const storycat::RootRow* r = R::GuidZero(cs.guid) ? nullptr : storycat::Root(storycat::FindRoot(cs.guid))) g_split_cls.cls = storycat::RootClassOf(*r);
        const int c = g_split_cls.cls;
        constexpr std::uint64_t kAtTerminal = 0x3;  // TerminalOperation, TerminalOperationSimple
        const bool in_room = (gs & game::kGameStatePrivateRoom) != 0;
        if (c == storycat::kRootCutin || c == storycat::kRootBB || (c < 0 && (gs & kAtTerminal))) w |= split::kSceneOwn;
        else if (c == storycat::kRootDeath) w |= split::kSceneDeath;
        else if (c == storycat::kRootRoom || c == storycat::kRootSpecial || (c != storycat::kRootStory && in_room)) w |= split::kSceneRoom;
        else if (c == storycat::kRootStory || (c < 0 && cs.kind == R::kMovie)) w |= split::kSceneStory;
        if (cs.linked || cf.shared) w |= split::kSceneShared;
    } else if (cf.shared) {
        w |= split::kSceneShared;  // her copy of the host's cutscene is started and not on the screen yet
    }
    constexpr std::uint64_t kDown = (1ull << 13) | (1ull << 14) | (1ull << 17);  // GameOver, Faint, Annihilation
    if (gs & kDown) w |= split::kSceneDeath;
    if (cf.coming) w |= split::kSceneComing;
    if (g_ep.held) w |= split::kSceneHeld;
    if (LocalLoading(l) || !have_player) w |= split::kSceneLoading;
    const int fade = movefade::FadeState();
    if (fade == 1 || fade == 2) w |= split::kSceneBlack;
    if (cs.guest_down || cs.host_down) w |= split::kScenePartnerDown;
    // Player 1 bound to a sequence without a cutscene state: an entry or an exit the game plays, he has no control yet (it counts for a
    // second at most). Player 2's counts as play: she may sit and rest, and her half is hers.
    const bool bound = g_cfg.split == 1 && l.seq_ok && l.bound;
    if (cs.kind == 0 && !bound && !(w & (split::kSceneDeath | split::kSceneComing | split::kSceneHeld | split::kSceneLoading | split::kSceneBlack)))
        w |= split::kScenePlaying;
    g_split_word.store((static_cast<std::uint64_t>(w) << 32) | GetTickCount(), std::memory_order_release);
}
}  // namespace

void Tick(double now_ms, game::Entity* local) noexcept {
    if (!g_installed) return;
    const bool want_local = g_cfg.sync || g_probe.on;
    Local l;
    if (want_local) {
        l = ReadLocal(local);
        UpdateLocal(l, now_ms);
        MoveGuardTick(now_ms, l);    // GitHub issue #27: the move guard (private rooms, their passages)
        CutRootTick(local, now_ms);  // GitHub issue #2 stage 1: "[scene] cut begin #N" and the named roots (log only)
        ProbeTick(l, now_ms);
        HostSectionTick(now_ms, l);  // Stage E: the host's area tracker (section_follow=1 needs cutscene_sync=1)
    }
    LinkTick(now_ms);
    g_orders_peer.store(g_cfg.orders && AnyCan(R::kCapOrders));  // round 39 (G40)
    g_cargo_peer.store(g_cfg.orders && PeerCan(R::kCapOrders) && PeerCan(R::kCapCargo));  // round 40 (M6 G51-G53)
    g_nodes_peer.store(g_cfg.mission && AnyCan(R::kCapNode));     // round 39 (G45)
    g_sub_peer.store(g_cfg.sub && AnyCan(R::kCapSub));            // round 39 (G48)
    g_ping_peer.store(ping::Takes() && AnyCan(R::kCapPing));     // round 41 (G60)
    g_ledger_peer.store(ledger::Takes() && PeerCan(R::kCapLedger));  // round 42 (G63)
    g_bb_peer.store(bbstate::Takes() && PeerCan(R::kCapBb));         // round 42 (G64)
    g_hey_peer.store(hey::Takes() && AnyCan2(R::kCap2Hey));  // round 42 (the Hey relay)
    g_wcargo_peer.store(wcargo::Takes() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                        (g_ln.peer_caps2 & R::kCap2WorldCargo) != 0);  // round 43 (G68)
    g_hand_peer.store(handover::Takes() && g_wcargo_peer.load() && (g_ln.peer_caps2 & R::kCap2Handover) != 0);  // round 43 (G69)
    g_dlv_peer.store(delivery::Takes() && g_hand_peer.load() && (g_ln.peer_caps2 & R::kCap2Delivery) != 0);     // round 43 (G67)
    g_vcar_peer.store(vcargo::Takes() && g_wcargo_peer.load() && (g_ln.peer_caps2 & R::kCap2VehicleCargo) != 0);  // round 43 (G71)
    g_mtheft_peer.store(mtheft::Takes() && g_hand_peer.load() && (g_ln.peer_caps2 & R::kCap2MuleTheft) != 0);    // round 43 (G73)
    g_bots_peer.store(botshare::Takes() && AnyCan2(R::kCap2Bots));  // round 44 (G75)
    g_carriers_peer.store(carshare::Takes() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                          (g_ln.peer_caps2 & R::kCap2Carriers) != 0);  // round 44 (G76)
    g_vbat_peer.store(vbattery::Takes() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                      (g_ln.peer_caps2 & R::kCap2VehicleBattery) != 0);  // round 44 (G83)
    g_garage_peer.store(garage::Takes() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                        (g_ln.peer_caps2 & R::kCap2Garage) != 0);  // round 44 (G82)
    g_online_peer.store(g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps && (g_ln.peer_caps2 & R::kCap2OnlineVehicles) != 0);  // round 44 (G85)
    g_pods_peer.store(g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps && (g_ln.peer_caps2 & R::kCap2WorldPods) != 0);  // round 44 (G77)
    g_roads_peer.store(ledger::TakesRoads() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                       (g_ln.peer_caps2 & R::kCap2Roads) != 0);  // round 45 (G80 phase B)
    g_idtab_peer.store(esync::TakesIdtab() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                       (g_ln.peer_caps2 & R::kCap2EnemyIdtab) != 0);  // round 45 (M11 G87)
    g_corpse_peer.store(esync::TakesCorpses() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                        (g_ln.peer_caps2 & R::kCap2EnemyCorpse) != 0);  // round 45 (M11 G90)
    g_carry_peer.store(esync::TakesCarry() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                       (g_ln.peer_caps2 & R::kCap2EnemyCarry) != 0);  // round 45 (M11 G100)
    g_melee_peer.store(ephit::TakesMore() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                       (g_ln.peer_caps2 & R::kCap2EnemyMelee) != 0);  // round 45 (M11 G93)
    g_alert_peer.store(esync::TakesAlert() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                       (g_ln.peer_caps2 & R::kCap2EnemyAlert) != 0);  // round 45 (M11 G95)
    g_ram_peer.store(vhit::TakesRams() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                     (g_ln.peer_caps2 & R::kCap2TruckRam) != 0);  // round 45 (M11 G99)
    g_throw_peer.store(throws::Takes() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                       (g_ln.peer_caps2 & R::kCap2Throw) != 0);  // round 46 (M12 G101)
    g_btsense_peer.store(bt::sense::Takes() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                         (g_ln.peer_caps2 & R::kCap2BtSense) != 0);  // round 46 (M12 G103 / G104)
    g_catlink_peer.store(bt::catlink::Takes() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                         (g_ln.peer_caps2 & R::kCap2CatcherLink) != 0);  // round 46 (M12 G105)
    g_lcensus_peer.store(bosssync::TakesLinkCensus() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                         (g_ln.peer_caps2 & R::kCap2LinkCensus) != 0);  // round 47 (M13 G106)
    g_titan_peer.store(bt::catlink::TakesTitan() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                       (g_ln.peer_caps2 & R::kCap2TitanLink) != 0);  // round 47 (M13 G108)
    g_warshell_peer.store(war::TakesShells() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                          (g_ln.peer_caps2 & R::kCap2WarShells) != 0);  // round 47 (M13 G111)
    g_bthunt_peer.store(bt::sense::TakesHunt() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                        (g_ln.peer_caps2 & R::kCap2BtHunt) != 0);  // round 47 (M13 D3)
    g_time_peer.store(bt::clock::Takes() && AnyCan2(R::kCap2Time));  // round 48 (M14 G115)
    // round 48 (M14 G123): the host shows the guest's likes (it says kCap2Like); the guest sends them only to a host that says it. On
    // the host: the guest is linked (her likes can come).
    g_like_peer.store(likes::On() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                      (g_cfg.role != 2 || (g_ln.peer_caps2 & R::kCap2Like) != 0));
    // round 48 (M14 G120 / G128): either game sends its look only to a partner that says kCap2Look
    g_look_peer.store(plook::Takes() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                      (g_ln.peer_caps2 & R::kCap2Look) != 0);
    // round 48 (M14 G126): either game sends its difficulty only to a partner that says kCap2Settings
    g_sets_peer.store(setmatch::Takes() && AnyCan2(R::kCap2Settings));
    // GitHub issue #3: the host invites the guest to a New Game together only when she says kCap2NewGameTogether (and we take it)
    g_ngt_peer.store(ngt::Takes() && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps &&
                     (g_ln.peer_caps2 & R::kCap2NewGameTogether) != 0);
    g_hello_known.store(g_ln.up && g_ln.peer_hello && g_ln.hello_sent);
    if (g_cfg.role == 1 && g_cfg.down_rejoin) DownHostTick(now_ms);  // round 38 (G31): her DOWN goes stale
    if (want_local) {
        AreaSendTick(now_ms);
        GuestSectionTick(now_ms, l);
        RescueTick(now_ms, l, local);  // round 35 S0: the guest's fall rescue and down timeout in a section; round 38: the open world
        FaintTick(now_ms, l, local);   // round 38 (G35): the faint's log and the regroup after it
        FastTick(now_ms, l, local);    // round 41 (G57): the fast travel's FAST and the guest's follow of the host's
        ArrivalTick(now_ms, l, local); // round 41 (G58): the arrival snap after a vehicle / facility / last-position landing
        DownWatchTick(now_ms, l, local);  // round 38 (G34): what a real death does (log only)
    }
    StoryTagTick(now_ms);  // Stage D: the story warning (host_save=0, story_warn=1)
    MirrorTick(now_ms);  // Stage C: the detours' events, the held guest's START, the skip mirror and its 3 s check
    if (g_cfg.role == 1 || g_cfg.role == 2) Presence(now_ms);
    SkipRuleTick();
    FollowTick(now_ms);
    cutmirror::MirrorTick(now_ms);  // GitHub issue #2 r5 stage 4: the fact mirror (before the guest's follow start reads her Scenes)
    if (g_cfg.cut_follow) cutfollow::Tick(now_ms);  // round 33 S3: the host's plan, the guest's start and its drift line
    if (g_cfg.split && want_local) SplitTick(l, local != nullptr);
}

std::uint32_t SplitWord() noexcept {
    const std::uint64_t v = g_split_word.load(std::memory_order_acquire);
    const auto word = static_cast<std::uint32_t>(v >> 32);
    if (!(word & split::kSceneKnown)) return 0;
    if (GetTickCount() - static_cast<std::uint32_t>(v) <= kSplitTickMs) return word;
    return (word & ~split::kScenePlaying) | split::kSceneLoading;
}

const char* MoveGuard() noexcept { return g_mg_why.load(); }

LocalCutView GetLocalCut() noexcept {
    LocalCutView v;
    v.kind = g_lc.kind;
    v.cut_no = g_lc.cut_no;
    v.frame = g_lc.frame;
    v.stop = g_lc.stop;
    std::memcpy(v.guid, g_lc.guid, 16);
    return v;
}

CutSync GetCutSync() noexcept {
    CutSync c;
    const double now = link::NowMsPrecise();
    c.kind = g_lc.kind;
    c.cut_no = g_lc.cut_no;
    c.begin_ms = g_lc.kind ? g_lc.kind_since : 0;
    std::memcpy(c.guid, g_lc.guid, 16);
    c.bound = g_lc.bound;
    c.root = g_lc.root;
    c.frame = g_lc.frame;
    c.stop = g_lc.stop;
    c.root_frame_ok = g_lc.root_frame_ok;
    c.root_frame = g_lc.root_frame;
    c.area = g_lc.area;
    c.pause_open = g_pause_open.load();
    c.link_up = g_ln.up;
    c.peer_plan = AnyCan(R::kCapCutPlan);
    c.partner_cut = g_ln.up && g_ln.peer_hello && g_pc.have && g_pc.cut.kind != 0 && now - g_pc.rx_ms <= R::kPartnerStaleMs;
    c.partner_kind = g_pc.cut.kind;
    c.partner_flags = g_pc.cut.flags;
    c.partner_cut_no = g_pc.cut.cut_no;
    c.partner_frame = g_pc.cut.frame;
    c.partner_rx_ms = g_pc.rx_ms;
    std::memcpy(c.partner_guid, g_pc.cut.guid, 16);
    c.linked = g_ep.on && g_ep.linked && g_lc.kind != 0;
    c.linked_ms = c.linked ? g_link_ms : 0;
    c.seg_no = g_lc.seg_no;
    c.seg_ms = g_lc.seg_ms;
    c.peer_relay = g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps && (g_ln.peer_caps2 & R::kCap2CutRelay) != 0;
    c.host_down = g_cfg.role == 2 && g_host_down;
    c.host_area = g_cfg.role == 2 && g_pa.have && now - g_pa.rx_ms <= R::kAreaStaleMs ? g_pa.msg.area : R::kNoArea;
    c.partner_since_ms = c.partner_cut ? g_pc.since : 0;
    c.host_gs = g_cfg.role == 2 && g_pa.have && now - g_pa.rx_ms <= R::kAreaStaleMs ? g_pa.msg.gs : 0;
    c.guest_down = g_cfg.role == 1 && g_dn.have && g_dn.peer.code != R::kDownUp;
    c.guest_area = g_cfg.role == 1 && g_dn.have ? g_dn.peer.area : R::kNoArea;
    return c;
}

bool SendCutPlan(const scenerules::CutPlanMsg& m, const char** why) noexcept {
    const char* w = !g_cfg.cut_follow             ? "cut follow is off here"
                    : AnyCan(R::kCapCutPlan)      ? nullptr
                    : !g_ln.up                    ? "no link"
                    : !g_ln.peer_hello            ? "no partner SCN1 hello yet"
                                                  : "the partner does not take CUTPLAN (an older build, or its cut_follow / host_save is off)";
    if (!w) {
        std::uint8_t b[R::kScnCutPlanSize];
        const std::size_t n = R::EncodeCutPlan(g_ln.seq, m, b, sizeof(b));
        if (!n) w = "the plan does not encode";
        else if (!Send(b, n)) w = "the link refused the send";
        else ++g_ln.tx_plan;
    }
    if (why) *why = w;
    return w == nullptr;
}

// GitHub issue #2: the guest's held trigger (CUTASK) and the host's answer (CUTANS), only to a partner whose CAPS say kCap2CutRelay.
namespace {
const char* CutRelaySendGate() {
    return !g_cfg.cut_follow  ? "cut follow is off here"
           : !g_ln.up         ? "no link"
           : !g_ln.peer_hello ? "no partner SCN1 hello yet"
           : !(g_ln.peer_caps && (g_ln.peer_caps2 & R::kCap2CutRelay) != 0)
               ? "the partner does not take CUTASK / CUTANS (an older build, or its cut_relay is off)"
               : nullptr;
}
}  // namespace
bool SendCutAsk(const scenerules::CutAskMsg& m, const char** why) noexcept {
    const char* w = CutRelaySendGate();
    if (!w) {
        std::uint8_t b[R::kScnCutAskSize];
        const std::size_t n = R::EncodeCutAsk(g_ln.seq, m, b, sizeof(b));
        if (!n) w = "the ask does not encode";
        else if (!Send(b, n)) w = "the link refused the send";
    }
    if (why) *why = w;
    return w == nullptr;
}
bool SendCutAns(const scenerules::CutAnsMsg& m, const char** why) noexcept {
    const char* w = CutRelaySendGate();
    if (!w) {
        std::uint8_t b[R::kScnCutAnsSize];
        const std::size_t n = R::EncodeCutAns(g_ln.seq, m, b, sizeof(b));
        if (!n) w = "the answer does not encode";
        else if (!Send(b, n)) w = "the link refused the send";
    }
    if (why) *why = w;
    return w == nullptr;
}

// GitHub issue #2 r5 stage 3: the guest's RESYNC (only to a host whose CAPS3 say kCap3Resync) and the stuck-copy escape's skip.
bool PeerTakesResync() noexcept {
    return g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps3_seen && (g_ln.peer_caps3 & R::kCap3Resync) != 0;
}
bool SendResync(const scenerules::ResyncMsg& m, const char** why) noexcept {
    const char* w = !g_cfg.cut_follow  ? "cut follow is off here"
                    : !g_cfg.resync    ? "cut_resync=0 here"
                    : !g_ln.up         ? "no link"
                    : !g_ln.peer_hello ? "no partner SCN1 hello yet"
                    : !PeerTakesResync() ? "the host does not take RESYNC (an older build, or its cut_resync is off)"
                                         : nullptr;
    if (!w) {
        std::uint8_t b[R::kScnResyncSize];
        const std::size_t n = R::EncodeResync(g_ln.seq, m, b, sizeof(b));
        if (!n) w = "the ask does not encode";
        else if (!Send(b, n)) w = "the link refused the send";
        else ++g_ln.tx_resync;
    }
    if (why) *why = w;
    return w == nullptr;
}
// GitHub issue #2 r5 stage 4: FACTS / FACTREQ, only to a partner whose CAPS3 say kCap3FactMirror (cut_mirror.cpp sends them).
bool PeerTakesFacts() noexcept { return AnyCan3(R::kCap3FactMirror); }
bool SendFacts(const scenerules::FactsMsg& m, const char** why) noexcept {
    const char* w = !cutmirror::MirrorTakes() ? "the fact mirror is off here" : !PeerTakesFacts() ? "the partner does not take FACTS" : nullptr;
    if (!w) {
        std::uint8_t b[R::kScnFactsSize];
        const std::size_t n = R::EncodeFacts(g_ln.seq, m, b, sizeof(b));
        if (!n) w = "the facts do not encode";
        else if (!Send(b, n)) w = "the link refused the send";
        else ++g_ln.tx_facts;
    }
    if (why) *why = w;
    return w == nullptr;
}
bool SendFactReq(std::uint32_t crc, const char** why) noexcept {
    const char* w = !cutmirror::MirrorTakes() ? "the fact mirror is off here" : !PeerTakesFacts() ? "the partner does not take FACTREQ" : nullptr;
    if (!w) {
        std::uint8_t b[R::kScnFactReqSize];
        const std::size_t n = R::EncodeFactReq(g_ln.seq, crc, b, sizeof(b));
        if (!n) w = "the ask does not encode";
        else if (!Send(b, n)) w = "the link refused the send";
    }
    if (why) *why = w;
    return w == nullptr;
}
// Friendly fire: FHIT, only to a partner whose CAPS3 say kCap3FriendlyFireRule (friendly_fire.cpp sends it).
bool PeerTakesFhit() noexcept {
    return g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps3_seen && (g_ln.peer_caps3 & R::kCap3FriendlyFireRule) != 0;
}
bool SendFhit(const ffrules::FhitMsg& m, const char** why) noexcept {
    const char* w = !PeerTakesFhit() ? "the partner does not take FHIT (no link, or its CAPS3 lack the friendly-fire rule)" : nullptr;
    if (!w) {
        std::uint8_t b[R::kScnFhitSize];
        const std::size_t n = ffrules::EncodeFhit(g_ln.seq, m, b, sizeof(b));
        if (!n) w = "the message does not encode";
        else if (!Send(b, n)) w = "the link refused the send";
        else ++g_ln.tx_fhit;
    }
    if (why) *why = w;
    return w == nullptr;
}
// Fun modes: FUN. No CAPS bit: two builds that differ never connect (HELLO's build check).
bool PeerTakesFun() noexcept { return g_cfg.role == 1 && ((g_ln.up && g_ln.peer_hello && g_ln.hello_sent) || LaterCan(0)); }
bool SendFunRule(const fun::Rule& r, const char** why) noexcept {
    const char* w = !PeerTakesFun() ? "no guest on the link" : nullptr;
    if (!w) {
        std::uint8_t b[R::kScnFunSize];
        const std::size_t n = fun::EncodeRule(g_ln.seq, r, b, sizeof(b));
        if (!n) w = "the rule does not encode";
        else if (!Send(b, n)) w = "the link refused the send";
    }
    if (why) *why = w;
    return w == nullptr;
}
// GitHub issue #2 extra D3: MOVIE, only to a guest whose CAPS3 say kCap3MovieFollow (movie_follow.cpp sends it).
bool PeerTakesMovie() noexcept { return AnyCan3(R::kCap3MovieFollow); }
bool SendMovie(const moviefollow::MovieMsg& m, const char** why) noexcept {
    const char* w = !moviefollow::Takes() ? "the flashback follow is off here" : !PeerTakesMovie() ? "the guest does not take MOVIE" : nullptr;
    if (!w) {
        std::uint8_t b[R::kScnMovieSize];
        const std::size_t n = moviefollow::EncodeMovie(g_ln.seq, m, b, sizeof(b));
        if (!n) w = "the message does not encode";
        else if (!Send(b, n)) w = "the link refused the send";
        else ++g_ln.tx_movie;
    }
    if (why) *why = w;
    return w == nullptr;
}
const char* LocalSkip(double now) noexcept {
    if (!g_skipctl_ok) return "the OnSkip detour is off";
    if (g_lc.kind == 0) return "no cutscene here";
    if (g_mx.skip_phase) return "a skip is already under way here";
    bool open = false;
    if (const char* why = StartSkipMirror(now, &open, "stuck-copy escape")) return why;
    Log("[scene] stuck-copy escape: skipping here (cut #%u; %s)", g_lc.cut_no, open ? "the pause is open" : "opening the pause first");
    return nullptr;
}

SectionEvents GetSectionEvents() noexcept { return g_sev; }
std::uint32_t GuestDownAsk() noexcept { return g_dn_ask.load(); }
void GuestDownAskTaken(std::uint32_t ask) noexcept {
    std::uint32_t want = ask;
    if (ask) g_dn_ask.compare_exchange_strong(want, 0);
}
const char* SectionLabel(std::uint16_t area) noexcept { return R::SectionName(area); }
bool PeerTakesFaint() noexcept { return g_faint_peer.load(); }
bool LocalFastTravel() noexcept { return g_fast_local.load(); }
bool PartnerTravelling(std::uint32_t* no) noexcept {
    if (no) *no = g_fast_partner_no.load();
    return g_fast_partner.load();
}
// Round 41 (M7 G59, partner_map.cpp; game thread): the host's newest AREA as this guest holds it.
bool HostArea(double now_ms, scenerules::AreaMsg* msg, double* area_since_ms) noexcept {
    if (!g_pa.have || now_ms - g_pa.rx_ms > R::kAreaStaleMs) return false;
    if (msg) *msg = g_pa.msg;
    if (area_since_ms) *area_since_ms = g_pa.since_area == g_pa.msg.area ? g_pa.area_since : 0;
    return true;
}
bool PeerTakesOrders() noexcept { return g_orders_peer.load(); }
bool PeerTakesCargo() noexcept { return g_cargo_peer.load(); }
bool PeerTakesNodes() noexcept { return g_nodes_peer.load(); }
bool PeerTakesSub() noexcept { return g_sub_peer.load(); }
bool PeerTakesPing() noexcept { return g_ping_peer.load(); }
bool PeerTakesLedger() noexcept { return g_ledger_peer.load(); }
bool PeerTakesBb() noexcept { return g_bb_peer.load(); }
bool PeerTakesHey() noexcept { return g_hey_peer.load(); }
bool PeerTakesWorldCargo() noexcept { return g_wcargo_peer.load(); }
bool PeerTakesHandover() noexcept { return g_hand_peer.load(); }
bool PeerTakesDelivery() noexcept { return g_dlv_peer.load(); }
bool PeerTakesVehicleCargo() noexcept { return g_vcar_peer.load(); }
bool PeerTakesMuleTheft() noexcept { return g_mtheft_peer.load(); }
bool PeerTakesBots() noexcept { return g_bots_peer.load(); }
bool PeerTakesCarriers() noexcept { return g_carriers_peer.load(); }
// Carrier ride: CAR1 SEAT and the ranked holds, only with a partner whose CAPS3 say kCap3CarrierRide (carrier_share.cpp).
bool PeerTakesCarrierRide() noexcept {
    return g_carriers_peer.load() && g_ln.peer_caps3_seen && (g_ln.peer_caps3 & R::kCap3CarrierRide) != 0;
}
// Round 50 (r14): CAR1 GONE only to a partner whose CAPS3 say kCap3CarrierGuard (carrier_share.cpp).
bool PeerTakesCarrierGuard() noexcept {
    return g_carriers_peer.load() && g_ln.peer_caps3_seen && (g_ln.peer_caps3 & R::kCap3CarrierGuard) != 0;
}
// Round 49 (r12-health): VITALS / BTHP only to a partner whose CAPS3 say kCap3EnemyVitals / kCap3BtHealth (game thread).
bool PeerTakesEnemyVitals() noexcept {
    return g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps3_seen && (g_ln.peer_caps3 & R::kCap3EnemyVitals) != 0;
}
bool PeerTakesBtHealth() noexcept {
    return g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps3_seen && (g_ln.peer_caps3 & R::kCap3BtHealth) != 0;
}
bool PeerTakesVehicleBattery() noexcept { return g_vbat_peer.load(); }
bool PeerTakesGarage() noexcept { return g_garage_peer.load(); }
bool PeerTakesOnlineVehicles() noexcept { return g_online_peer.load(); }
bool PeerTakesWorldPods() noexcept { return g_pods_peer.load(); }
bool PeerTakesRoads() noexcept { return g_roads_peer.load(); }
bool PeerTakesEnemyIdtab() noexcept { return g_idtab_peer.load(); }
bool PeerTakesEnemyCorpses() noexcept { return g_corpse_peer.load(); }
bool PeerTakesEnemyCarry() noexcept { return g_carry_peer.load(); }
bool PeerTakesEnemyMelee() noexcept { return g_melee_peer.load(); }
bool PeerTakesEnemyAlert() noexcept { return g_alert_peer.load(); }
bool PeerTakesTruckRams() noexcept { return g_ram_peer.load(); }
bool PeerTakesThrows() noexcept { return g_throw_peer.load(); }
bool PeerTakesBtSense() noexcept { return g_btsense_peer.load(); }
bool PeerTakesCatcherLink() noexcept { return g_catlink_peer.load(); }
bool PeerTakesLinkCensus() noexcept { return g_lcensus_peer.load(); }
bool PeerTakesTitanLink() noexcept { return g_titan_peer.load(); }
bool PeerTakesWarShells() noexcept { return g_warshell_peer.load(); }
bool PeerTakesBtHunt() noexcept { return g_bthunt_peer.load(); }
bool PeerTakesTime() noexcept { return g_time_peer.load(); }
bool PeerTakesLike() noexcept { return g_like_peer.load(); }
bool SendLike(const scenerules::LikeMsg& m) noexcept {
    if (!g_like_peer.load() || g_cfg.role != 2) return false;
    std::uint8_t b[R::kScnLikeSize];
    return Send(b, R::EncodeLike(g_ln.seq, m, b, sizeof(b)));
}
// Friendly visits: the host's thank-you LIKE, only to a visitor whose CAPS3 say kCap3VisitLike (like_relay.cpp SendVisitThanks).
bool PeerTakesVisitLike() noexcept {
    return g_cfg.role == 1 && g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps3_seen && (g_ln.peer_caps3 & R::kCap3VisitLike) != 0;
}
bool SendVisitLike(const scenerules::LikeMsg& m) noexcept {
    if (!PeerTakesVisitLike()) return false;
    std::uint8_t b[R::kScnLikeSize];
    return Send(b, R::EncodeLike(g_ln.seq, m, b, sizeof(b)));
}
// Round 50 (r14): the partner's CAPS3 carry `bit` on this link session (game thread).
bool PeerCaps3(std::uint32_t bit) noexcept {
    return g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps3_seen && (g_ln.peer_caps3 & bit) != 0;
}
// Round 50 (r14): the host's count for her delivery, only to a guest whose CAPS3 say kCap3DeliveryLikes (like_relay.cpp).
bool PeerTakesDeliveryLike() noexcept { return g_cfg.role == 1 && PeerCaps3(R::kCap3DeliveryLikes); }
bool PeerTakesDeliveryGroup() noexcept { return PeerTakesDelivery() && PeerCaps3(R::kCap3DeliveryGroup); }  // r15 (B3)
bool SendDeliveryLike(const scenerules::LikeMsg& m) noexcept {
    if (!PeerTakesDeliveryLike()) return false;
    std::uint8_t b[R::kScnLikeSize];
    return Send(b, R::EncodeLike(g_ln.seq, m, b, sizeof(b)));
}
bool PeerTakesLook() noexcept { return g_look_peer.load(); }
bool SendLook(const scenerules::LookMsg& m) noexcept {
    if (!g_look_peer.load()) return false;
    std::uint8_t b[R::kScnLookSize];
    return Send(b, R::EncodeLook(g_ln.seq, m, b, sizeof(b)));
}
bool PeerTakesSettings() noexcept { return g_sets_peer.load(); }
bool PeerTakesNewGameTogether() noexcept { return g_ngt_peer.load(); }
bool SendSettings(const scenerules::SetsMsg& m) noexcept {
    if (!g_sets_peer.load()) return false;
    std::uint8_t b[R::kScnSetsSize];
    return Send(b, R::EncodeSets(g_ln.seq, m, b, sizeof(b)));
}
bool PeerCapsKnown() noexcept { return g_ln.up && g_ln.peer_hello && g_ln.hello_sent && g_ln.peer_caps; }
bool PeerHelloKnown() noexcept { return g_hello_known.load(); }
bool LaterListens() noexcept { return LaterCan(0); }
bool AnyGuestTakesEnemyIdtab() noexcept { return PeerTakesEnemyIdtab() || LaterCan(0, R::kCap2EnemyIdtab); }
bool AnyGuestTakesEnemyCorpses() noexcept { return PeerTakesEnemyCorpses() || LaterCan(0, R::kCap2EnemyCorpse); }
bool GuestTakesWorldPods(unsigned slot) noexcept { return slot && slot < link::Slots() && g_lp[slot].ready && (g_lp[slot].caps2 & R::kCap2WorldPods) != 0; }
std::uint32_t StateEpoch() noexcept { return g_state_epoch; }
bool SendNode(const scenerules::NodeMsg& m) noexcept {
    if (!g_nodes_peer.load()) return false;
    std::uint8_t b[R::kScnNodeSize];
    return Send(b, R::EncodeNode(g_ln.seq, m, b, sizeof(b)));
}

View GetView() noexcept {
    AcquireSRWLockShared(&g_view_lock);
    View v = g_view;
    ReleaseSRWLockShared(&g_view_lock);
    return v;
}

void KeepPlaying(const char* src) noexcept {
    g_keep_src.store(src ? src : "");
    g_keep_req.store(true);
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    const double now = link::NowMsPrecise();
    if (!g_installed) return std::snprintf(msg, cap, "scene: not installed"), false;
    switch (op) {
        case 0: {
            char gl[40], gp[40];
            R::GuidText(g_lc.guid, gl, sizeof(gl));
            R::GuidText(g_pc.cut.guid, gp, sizeof(gp));
            Log("[scene] state: local kind %d (%s) flags %u cut #%u guid %s frame %u / %u; partner %s kind %d cut #%u guid %s (%.1f s ago); episode %s%s%s; "
                "sequence reads %s; link %s gen %u hello %s/%s; tx hello %llu cut %llu, rx hello %llu cut %llu reserved %llu bad %llu stale %llu, unsent %llu",
                g_lc.kind, R::KindName(g_lc.kind), g_lc.flags, g_lc.cut_no, gl, g_lc.frame, g_lc.stop, g_pc.have ? "seen" : "none", g_pc.cut.kind,
                g_pc.cut.cut_no, gp, g_pc.have ? (now - g_pc.rx_ms) / 1000.0 : 0.0, g_ep.on ? "on" : "off", g_ep.held ? ", held" : "",
                g_ep.linked ? ", linked" : "", g_detect_ok ? "ok" : g_detect_off, g_ln.up ? "up" : "down", g_ln.gen, g_ln.hello_sent ? "sent" : "-",
                g_ln.peer_hello ? "got" : "-", static_cast<unsigned long long>(g_ln.tx_hello), static_cast<unsigned long long>(g_ln.tx_cut),
                static_cast<unsigned long long>(g_ln.rx_hello), static_cast<unsigned long long>(g_ln.rx_cut), static_cast<unsigned long long>(g_ln.rx_reserved),
                static_cast<unsigned long long>(g_ln.rx_bad), static_cast<unsigned long long>(g_ln.rx_stale), static_cast<unsigned long long>(g_ln.unsent));
            if (g_probe.on) LogLocal("state (probe)", g_probe.last, now);
            {
                const char* refuse = g_skip_refuse.load();
                Log("[scene] state: pause mirror %s, skip control %s (cutscene_guest_skip=%s%s%s); pause %s%s; partner flags %u, caps 0x%X; tx pause %llu resume %llu "
                    "skip %llu, rx pause %llu resume %llu skip %llu; guest skips refused %ld",
                    g_mirror_ok ? "on" : "off", g_skipctl_ok ? "on" : "off", R::GuestSkipName(g_cfg.guest_skip), refuse ? "; refused now: " : "", refuse ? refuse : "",
                    g_pause_open.load() ? "open" : "closed", g_mx.by_partner ? " (by the partner)" : "", g_pc.cut.flags, g_ln.peer.caps,
                    static_cast<unsigned long long>(g_mx.tx_pause), static_cast<unsigned long long>(g_mx.tx_resume), static_cast<unsigned long long>(g_mx.tx_skip),
                    static_cast<unsigned long long>(g_mx.rx_pause), static_cast<unsigned long long>(g_mx.rx_resume), static_cast<unsigned long long>(g_mx.rx_skip),
                    static_cast<long>(g_refused_n));
            }
            std::snprintf(msg, cap, "scene: kind %d, partner kind %d, %s", g_lc.kind, g_pc.cut.kind, g_ep.held ? "held" : g_ep.on ? "banner" : "idle");
            return true;
        }
        case 1: {
            const bool on = v[1] != 0;
            if (on && !g_probe.on) {
                g_probe = Probe{};
                g_probe.on = true;
                g_probe.t0 = now;
                Log("[scene] probe on (every change logged; frame progress at 2 Hz; a frame stall of 300 ms once)");
            } else if (!on && g_probe.on) {
                g_probe.on = false;
                Log("[scene] probe off after %.1f s", (now - g_probe.t0) / 1000.0);
            }
            std::snprintf(msg, cap, "scene probe %s", on ? "on" : "off");
            return true;
        }
        case 2: {
            if (!OpsAllowed()) return std::snprintf(msg, cap, "scene 2: hidden runs or dev_tools only"), false;
            if (!g_ui_ok || !g_open_ok) return std::snprintf(msg, cap, "scene 2: off (%s)", g_ui_ok ? "the open request's byte check" : g_pause_off), false;
            const int mode = v[1] == 0 ? 3 : static_cast<int>(v[1]);
            if (mode < 1 || mode > 4) return std::snprintf(msg, cap, "scene 2: mode %d is not 1..4", mode), false;
            const std::uintptr_t dp = DemoPause();
            if (!dp) return std::snprintf(msg, cap, "scene 2: no DemoPause object (the UI is not up)"), false;
            if (mem::Q(dp) != A(kDemoPauseVt)) return std::snprintf(msg, cap, "scene 2: UIG +0x298 is not a DemoPause (vtable)"), false;
            char before[300], after[300];
            PauseBytes(before, sizeof(before));
            const bool ok = CallOpen(dp, static_cast<std::uint8_t>(mode));
            PauseBytes(after, sizeof(after));
            Log("[scene] pause open (mode %d) %s: before %s; after %s", mode, ok ? "called" : "FAULTED", before, after);
            g_follow = {now + 500, "the pause open"};
            std::snprintf(msg, cap, "scene pause open (mode %d) %s", mode, ok ? "called" : "faulted");
            return ok;
        }
        case 3: {
            if (!OpsAllowed()) return std::snprintf(msg, cap, "scene 3: hidden runs or dev_tools only"), false;
            if (!g_ui_ok) return std::snprintf(msg, cap, "scene 3: off (%s)", g_pause_off), false;
            char before[300], after[300];
            PauseBytes(before, sizeof(before));
            bool ok = false;
            const char* how = "";
            if (g_continue_ok) {
                ok = CallVoid(kOnContinue);
                how = "OnContinue";
            } else if (g_page_ok) {
                // The research's other resume (title_wait's PageFinished(menu system)); 630A is NOT set here: that byte is the skip
                // confirm (r-pause-skip.md section 4), so a close must never write it.
                const std::uintptr_t ms = mem::Q(A(kMenuSysGlobal));
                ok = ms && CallPage(ms);
                how = "PageFinished";
            } else {
                return std::snprintf(msg, cap, "scene 3: OnContinue and PageFinished are both off (byte checks)"), false;
            }
            PauseBytes(after, sizeof(after));
            Log("[scene] pause close (%s) %s: before %s; after %s", how, ok ? "called" : "FAULTED", before, after);
            g_follow = {now + 500, "the pause close"};
            std::snprintf(msg, cap, "scene pause close (%s) %s", how, ok ? "called" : "faulted");
            return ok;
        }
        case 4: {
            if (!OpsAllowed()) return std::snprintf(msg, cap, "scene 4: hidden runs or dev_tools only"), false;
            if (!g_ui_ok || !g_skip_ok) return std::snprintf(msg, cap, "scene 4: off (%s)", g_ui_ok ? "OnSkip's byte check" : g_pause_off), false;
            const std::uintptr_t dp = DemoPause();
            // open: the OnOpen detour's state (Stage C), else DemoPause +0x18
            if (!g_pause_open.load() && (!dp || B(dp + 0x18) <= 0))
                return std::snprintf(msg, cap, "scene 4: the cutscene pause is not open (OnOpen / DemoPause +0x18)"), false;
            char before[300], after[300];
            PauseBytes(before, sizeof(before));
            const LONG refused = g_refused_n;
            const bool ok = CallVoid(kOnSkip);  // through the OnSkip detour when it is in: a guest's refusal applies
            PauseBytes(after, sizeof(after));
            const bool was_refused = g_refused_n != refused;
            Log("[scene] pause skip (OnSkip) %s: before %s; after %s", !ok ? "FAULTED" : was_refused ? "refused" : "called", before, after);
            if (ok && !g_hook_skip && dp) ArmSkipFinish(dp, now);  // through the detour, its skip event arms it
            g_follow = {now + 500, "the skip"};
            std::snprintf(msg, cap, "scene skip %s", !ok ? "faulted" : was_refused ? "refused (the guest's skip rule)" : "called");
            return ok;
        }
        case 5:
        case 6: {
            // Stage C: what the player's Options / Resume does, for a test: 5 pause, 6 resume. In a cutscene of our own: our pause
            // opened (the scene 2 call) / closed (OnContinue), and the OnOpen / OnClose detours tell the partner; a guest held
            // behind the host's cutscene (no cutscene of its own): PAUSE / RESUME to the host, as its START does.
            if (!OpsAllowed()) return std::snprintf(msg, cap, "scene %d: hidden runs or dev_tools only", op), false;
            if (!g_mirror_ok) return std::snprintf(msg, cap, "scene %d: the pause mirror is off (the log's [scene] pause mirror line)", op), false;
            const bool pause = op == 5;
            const bool open = g_pause_open.load();
            if (g_lc.kind != 0) {
                if (pause == open) return std::snprintf(msg, cap, "scene %d: the pause is already %s", op, open ? "open" : "closed"), false;
                bool ok = false;
                if (pause) {
                    const char* why = "";
                    const std::uintptr_t dp = PauseTarget(&why);
                    if (!dp) return std::snprintf(msg, cap, "scene 5: %s", why), false;
                    ok = CallOpen(dp, 3);
                } else {
                    ok = CallVoid(kOnContinue);
                }
                Log("[scene] %s (scene %d, cut #%u) %s", pause ? "pause open (kind 3)" : "pause close (OnContinue)", op, g_lc.cut_no, ok ? "called" : "FAULTED");
                std::snprintf(msg, cap, "scene %s %s", pause ? "pause" : "resume", ok ? "called" : "faulted");
                return ok;
            }
            if (!SendHeld(pause ? R::Press::pause : R::Press::resume, pause ? "scene 5" : "scene 6", now))
                return std::snprintf(msg, cap, "scene %d: no cutscene here and not held behind the host's", op), false;
            std::snprintf(msg, cap, "scene %s sent to the host", pause ? "PAUSE" : "RESUME");
            return true;
        }
        case 7: {
            // Stage E: the linear section state, any mode.
            const R::AreaMsg& p = g_pa.msg;
            Log("[scene] section state: follow %s (section_hold=%d, pending area %s); host tracker %s area %d prev %d %s %s (#%u), pending %d; "
                "edges %u (last %s %d -> %d, story %d); AREA tx %llu rx %llu; partner %s area %d %s %s (#%u, gs 0x%llX, %.1f s ago); guest %s (%s)%s%s",
                g_cfg.section ? "on" : "off", g_cfg.section_hold ? 1 : 0, g_pending_ok ? "ok" : "off", g_hs.have ? "read" : "none", Ar(g_hs.area),
                Ar(g_hs.prev), R::PhaseName(g_hs.phase), g_hs.section ? R::SectionName(g_hs.section) : "-", g_hs.no, Ar(g_pending_now), g_sev.edges,
                R::EdgeName(static_cast<R::SectionEdge>(g_sev.edge)), Ar(g_sev.from), Ar(g_sev.to), g_sev.story ? 1 : 0,
                static_cast<unsigned long long>(g_al.tx), static_cast<unsigned long long>(g_al.rx), g_pa.have ? "seen" : "none", Ar(p.area),
                R::PhaseName(p.phase), p.section ? R::SectionName(p.section) : "-", p.section_no, static_cast<unsigned long long>(p.gs),
                g_pa.have ? (now - g_pa.rx_ms) / 1000.0 : 0.0, g_gx.out.what == R::Hold::hold ? "held" : g_gx.out.what == R::Hold::banner ? "banner" : "free",
                g_gx.out.why, g_gx.banner[0] ? ": " : "", g_gx.banner);
            std::snprintf(msg, cap, "scene section: host %s, guest %s", g_hs.have ? R::PhaseName(g_hs.phase) : "-",
                          g_gx.out.what == R::Hold::hold ? "held" : g_gx.out.what == R::Hold::banner ? "banner" : "free");
            return true;
        }
        case 8: {
            // Round 38 (G33), hidden runs only: the host's AREA carries a fake moment for N s (1 Game Over, 2 Knot Space; 0 clears
            // it). Only what the guest is told changes: the host's own game, saves and state are untouched.
            if (!automation::Enabled()) return std::snprintf(msg, cap, "scene 8: hidden runs only"), false;
            if (g_cfg.role != 1 || !g_cfg.section) return std::snprintf(msg, cap, "scene 8: the host with section follow on only"), false;
            const int kind = static_cast<int>(v[1]);
            if (kind == 0) {
                g_fake_mom.until = now;  // AreaSendTick ends it (logged) and sends the real state at once
                return std::snprintf(msg, cap, "scene fake moment cleared"), true;
            }
            if (kind != 1 && kind != 2) return std::snprintf(msg, cap, "scene 8: moment %d is not 0 (clear), 1 (Game Over) or 2 (Knot Space)", kind), false;
            const double secs = v[2] == 0 ? 20.0 : v[2];
            if (secs < 1 || secs > 120) return std::snprintf(msg, cap, "scene 8: %.0f s is not 1..120", secs), false;
            g_fake_mom.gs = kind == 1 ? R::kGsGameOver : R::kGsKnotSpace;
            g_fake_mom.until = now + secs * 1000.0;
            Log("[scene] fake host moment: %s for %.0f s (the AREA's state bits only; scene 8, hidden runs)", kind == 1 ? "Game Over" : "Knot Space", secs);
            std::snprintf(msg, cap, "scene fake moment %s for %.0f s", kind == 1 ? "Game Over" : "Knot Space", secs);
            return true;
        }
        case 9: {
            // Round 38 (G33): the guest's Keep playing, as the F9 menu's button (any mode: it only frees her own input).
            if (g_cfg.role != 2) return std::snprintf(msg, cap, "scene 9: the guest only"), false;
            if (!g_ep.on || !g_ep.held) return std::snprintf(msg, cap, "scene 9: not held behind the host's cutscene"), false;
            KeepPlaying("scene 9");
            std::snprintf(msg, cap, "scene Keep playing requested");
            return true;
        }
        case 10: {
            // Round 38 (G35), hidden runs only: the guest accepts the open regroup offer as the key / pad would (FaintTick takes it).
            if (!automation::Enabled()) return std::snprintf(msg, cap, "scene 10: hidden runs only"), false;
            if (g_cfg.role != 2) return std::snprintf(msg, cap, "scene 10: the guest only"), false;
            if (!g_ft.offer.open) return std::snprintf(msg, cap, "scene 10: no regroup offer open"), false;
            g_faint_accept.store(true);
            std::snprintf(msg, cap, "scene regroup offer #%u accepted (taken by the next tick)", g_ft.offer.no);
            return true;
        }
        case 11: {
            // Round 41 (G58), hidden runs only, the guest: her area follow waits s seconds (0 releases it; the stage stays
            // settling, no hold), so the host can change area and drive off first; a 1 after s: the next follow takes the host's
            // pose as not fresh (the facility nearest his last position instead of his position).
            if (!automation::Enabled()) return std::snprintf(msg, cap, "scene 11: hidden runs only"), false;
            if (g_cfg.role != 2 || !g_cfg.section) return std::snprintf(msg, cap, "scene 11: the guest with section follow on only"), false;
            const double secs = v[1];
            if (!std::isfinite(secs) || secs < 0 || secs > 600) return std::snprintf(msg, cap, "scene 11: %.0f s is not 0..600", secs), false;
            g_af.test_hold_until = secs > 0 ? now + secs * 1000.0 : 0;
            if (secs > 0) g_af.test_stale = v[2] != 0;
            Log("[scene] test follow hold: %s%s (scene 11, hidden runs)", secs > 0 ? "on" : "released", secs > 0 && g_af.test_stale ? ", the next follow takes the host's pose as not fresh" : "");
            std::snprintf(msg, cap, "scene follow hold %.0f s%s", secs, g_af.test_stale ? " (stale host pose)" : "");
            return true;
        }
    }
    std::snprintf(msg, cap, "scene: op %d is not 0..11", op);
    return false;
}

}  // namespace st::scene
