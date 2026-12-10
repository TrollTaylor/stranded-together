// The guest's title screen in the game's own menu. See title_wait.hpp and docs/coop-session.md "The guest's title screen".
#include "title_wait.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "coop_rules.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "settings_rules.hpp"

namespace st::title_wait {
namespace {
namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- game addresses (ds.exe, Director's Cut)
constexpr std::uintptr_t kDsUpdate = 0x143273060;    // DSUITitleMenuDataSource::Update(this) (vt[5])
constexpr std::uintptr_t kTmfUpdate = 0x143278AB0;   // DSUITitleMenuFunction::Update(this, float dt) (vt[14])
constexpr std::uintptr_t kTmfInit = 0x143278430;     // DSUITitleMenuFunction::Init(this) (vt[13]): the field map below
constexpr std::uintptr_t kTmfInitMenuSys = 0x143278469;  // in Init: mov rcx, [menu system] (names the global)
constexpr std::uintptr_t kMapFind = 0x141B257D0;     // data-source map find-or-create (ds+0x20, ds+0x28, const u32* key, 0) -> entry
constexpr std::uintptr_t kStrAssignC = 0x14191CBC0;  // Decima String assign from a C string (String*, const char*)
constexpr std::uintptr_t kSetVisible = 0x141B56850;  // Tag SetVisible (tag, u8): tag+0xB0, the layout marked dirty
constexpr std::uintptr_t kFindTag = 0x141B1DE10;     // FindTagByResource (menu system, element resource, 0) -> tag
constexpr std::uintptr_t kOnContinue = 0x1432778F0;  // DSUITitleMenuFunction::OnContinueGame(this)
constexpr std::uintptr_t kOnNewGame = 0x1432799F0;   // DSUITitleMenuFunction::OnNewGame(this): the "start a new game?" dialog
constexpr std::uintptr_t kOnLoadSlot = 0x14327B010;  // DSUITitleMenuFunction::OnSelectLoadSlot(this): the load page
constexpr std::uintptr_t kOnExit = 0x143277AD0;      // DSUITitleMenuFunction::OnExitGame: left alone (checked: EXIT GAME quits)
constexpr std::uintptr_t kDsVtable = 0x143E94C98;    // DSUITitleMenuDataSource
constexpr std::uintptr_t kTmfVtable = 0x143E94BE8;   // DSUITitleMenuFunction
constexpr std::uintptr_t kMenuSysGlobal = 0x1457965F8;
constexpr std::uintptr_t kUiGlobalsRead = 0x1430125B9;  // in GetUIGlobals: mov rax, [UI globals] (names the global)
constexpr std::uintptr_t kUiGlobals = 0x147C00128;      // *(u64*): UI globals; +0x2D0 = the title menu's state
constexpr std::uintptr_t kUiTitleState = 0x2D0, kTitleLabelsDirty = 0x81;   // state+0x81: DS::Update rewrites the 8 labels
// GitHub issue #3 (New Game together): the game's own "start a new game?" dialog. 0x14327B4A0(this, kind) is what OnNewGame calls
// (kind 3 with a save, else 1; the OK handler 0x14327A370 treats both alike, only the wording differs): it shows the dialog panel
// this+0xC0. Its OK branch 0x14327B0D0 hides the menu panel this+0xA8 and shows the difficulty panel this+0xB0, so "the plain
// title" is +0xA8 visible with +0xB0 and +0xC0 hidden (each tag's visible byte at +0xB0).
constexpr std::uintptr_t kOpenDialog = 0x14327B4A0;
constexpr std::uintptr_t kDialogOkBranch = 0x14327B0D0;
constexpr std::uintptr_t kTmfMenuPanel = 0xA8, kTmfDifficultyPanel = 0xB0, kTmfDialogPanel = 0xC0;
// GitHub issue #5 (docs/coop-session.md "New Game together"): the rest of the New Game pages, all panels of this one title menu.
// The dialog's OK 0x14327A370: kind 1|3 -> 0x14327B0D0 (the difficulty list +0xE8, selected at profile byte 6); kind 2 (the
// difficulty's confirm) -> the text-size panel +0xB8 and its list +0xF0. The difficulty accept 0x143279DA0 opens confirm kind 2 and
// keeps the list index (= the difficulty 0..4) at +0x131. The text-size accept 0x143279DD0 is the New Game start: a cue
// 0x143284870(this, [this+0x110]), the root fade 0x141B56940([this+0xA0], [[this+0x50]+0xD0], 1), start type +0x130 = 1, the
// UI input lock 0x14300E240(UI, 0x63ED7512), profile byte 6 = +0x131 (0x142DCF930), the text size (profile byte 0x23), then a
// tail jump to the settings save 0x142DCDAB0. The fade's end calls OnStartGameFlowImpl (coop_session H_flow): the lock released,
// _l000_area00 / ds_world with +0x130 == 1. The dialog kind is in the title state +0x83 (0x14327B4A0's write).
constexpr std::uintptr_t kOnDialogOk = 0x14327A370;
constexpr std::uintptr_t kOnAcceptDifficulty = 0x143279DA0;
constexpr std::uintptr_t kOnAcceptFontSize = 0x143279DD0;
constexpr std::uintptr_t kStartCue = 0x143284870, kRootFade = 0x141B56940, kGetUi = 0x1430125A0, kInputLock = 0x14300E240;
constexpr std::uintptr_t kProfileGetter = 0x142DD4170, kProfileSet = 0x142DCF930, kSettingsSave = 0x142DCDAB0;
constexpr std::uintptr_t kProfileGlobal = 0x147BE6A48, kProfileOff = 0x260, kProfileBytes = 0xA0;
constexpr std::uint32_t kStartLockId = 0x63ED7512;
constexpr std::uint8_t kProfileDifficulty = 6, kProfileTextSize = 0x23;
constexpr std::uintptr_t kTmfTextPanel = 0xB8, kTmfStartType = 0x130, kTmfChosenDifficulty = 0x131;
constexpr std::uintptr_t kTmfStartCueArg = 0x110, kTmfRoot = 0xA0, kResFadeArg = 0xD0;
constexpr std::uintptr_t kStateDialogKind = 0x83;

// The boot logos (DSUISplashScreenMenuFunction, the page before the title page; docs/coop-session.md "The guest's title
// screen"): its Update's state 0 holds the game's own "skip the whole splash" branch (0x1432787CC: a platform check that
// is always false on PC, then SetFocus(this+0xA8) and "page finished" to the menu system, which opens the title page).
// The guest takes that branch on the splash's first update; everything else is the game's own code.
constexpr std::uintptr_t kSplashUpdate = 0x143278770;     // DSUISplashScreenMenuFunction::Update(this, float dt) (vt[14])
constexpr std::uintptr_t kSplashSkipAll = 0x1432787CC;    // its skip-all branch (state 0)
constexpr std::uintptr_t kSplashSkipMenuSys = 0x1432787F2;  // in it: mov rcx, [menu system]
constexpr std::uintptr_t kSplashPlatform = 0x14577D3F0;   // the platform object its check asks (named by the branch)
constexpr std::uintptr_t kSplashDialogRead = 0x14327887B; // state 1: cmp byte [settings-reset dialog flag], 0
constexpr std::uintptr_t kSplashDialogFlag = 0x145558F78; // set when the graphics init reset the display mode: a dialog
constexpr std::uintptr_t kSplashOnDecima = 0x143277BC0;   // OnFinishDecimaLogo: the same end call (reference)
constexpr std::uintptr_t kPageFinished = 0x141B1EB60;     // (menu system): the current page finished -> the next page
constexpr std::uintptr_t kSetFocus = 0x141B4E7D0;         // (tag, tag, u8)
constexpr std::uintptr_t kSplashVtable = 0x143E94988;
constexpr std::uintptr_t kSplashState = 0xA0, kSplashNext = 0xA1, kSplashEndTag = 0xA8;

// Data-source keys (crc32c of the binding's name) and layout (DS::Update's own writes, docs/coop-session.md).
constexpr std::uint32_t kKeyHasSave = 0x7339FA72;    // bool: CONTINUE and LOAD GAME visible (HasSlot(app, 0xF, 0xFF))
constexpr std::uint32_t kKeyPs4 = 0x1A8722BC;        // bool: the PS4->PS5 item visible (DS::Refresh sets it)
constexpr std::uint32_t kKeyNewGame = 0x06F2B2AF;    // string: NEW GAME's label (txt_new_game, txt_new_game_bg)
constexpr std::uintptr_t kDsMapHdr = 0x20, kDsMap = 0x28, kDsDirty = 0x60, kDsReevalBools = 0x88;
constexpr std::uintptr_t kEntBool = 0x20, kEntStr = 0x28, kEntValid = 0x30;
// DSUITitleMenuFunction fields (Init): +0x50 its resource; +0xE0 lst_title_menu_list's tag. The resource's +0x70 =
// lst_title_menu_list's MenuListResource; its ChildElements array {u32 count, u32 cap, Ref* data} at +0x180; every
// element resource's name (a Decima String: char*) at +0x20. Tags: +0xB0 visible; a list's children at +0x20 (count)
// and +0x28 (Tag**).
constexpr std::uintptr_t kTmfRes = 0x50, kTmfList = 0xE0, kResList = 0x70, kListChildren = 0x180, kResName = 0x20;
constexpr std::uintptr_t kTagVisible = 0xB0, kTagCount = 0x20, kTagChildren = 0x28;

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kDsUpdate,       "48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 41 54 41 55 41 56 41 57 48 8D AC 24 A0 FC FF FF", "title data source Update"},
    {kTmfUpdate,      "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 40 C5 F8 29 74 24 30", "title menu Update"},
    {kTmfInit,        "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 20 48 8B D9 E8 54 A1 D9 FF", "title menu Init"},
    {kTmfInitMenuSys, "48 8B 0D 88 E1 51 02 48 8B 55 30 E8", "title menu Init (menu system)"},
    {kMapFind,        "48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 49 8B F0 48 8B FA 48 8B E9", "data source find-or-create"},
    {kStrAssignC,     "40 53 48 83 EC 20 48 8B D9 49 C7 C0 FF FF FF FF 49 FF C0 42 80 3C 02 00", "string assign"},
    {kSetVisible,     "3A 91 B0 00 00 00 74 1F 48 8B 05 99 FD C3 03 4C 8B 80 B8 00 00 00", "tag SetVisible"},
    {kFindTag,        "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B E9 49", "find tag by resource"},
    {kOnContinue,     "40 53 48 83 EC 20 48 8B 91 08 01 00 00 48 8B D9 E8 6B CF 00 00", "OnContinueGame"},
    {kOnNewGame,      "40 53 48 83 EC 20 48 8B D9 E8 A2 8B D9 FF BA 03 00 00 00 B9 01 00 00 00", "OnNewGame"},
    {kOnLoadSlot,     "48 83 EC 28 48 8B 91 18 01 00 00 E8 50 98 00 00 E8 3B 05 FD FF C6 40 30", "OnSelectLoadSlot"},
    {kOnExit,         "48 83 EC 28 66 C7 05 7B E8 96 04 01 01 E8 BE AA D9 FF", "OnExitGame"},
    {kUiGlobalsRead,  "48 8B 05 68 DB BE 04 48 85 C0 75 1B", "UI globals (title menu state)"},
};
// The boot-logo skip's own checks: a mismatch leaves only the skip off (the logos play).
constexpr Site kSkipSites[] = {
    {kSplashUpdate,     "48 89 5C 24 10 57 48 83 EC 30 C5 F8 29 74 24 20 48 8B D9 C5 F8 28 F1 E8 14 9E D9 FF C5 CA 58 83", "splash Update"},
    {kSplashSkipAll,    "48 8B 0D 1D 4C 50 02 48 8B 01 FF 90 58 01 00 00 84 C0 74 28 48 8B 8B A8 00 00 00 45 33 C0 48 8B D1 E8 DE 5F 8D FE "
                        "48 8B 0D FF DD 51 02 48 8B 5C 24 48 48 83 C4 30 5F E9 58 63 8A FE", "splash skip-all branch"},
    {kSplashDialogRead, "80 3D F6 06 2E 02 00", "splash settings-dialog flag"},
    {kSplashOnDecima,   "C7 81 F8 00 00 00 00 00 00 00 48 8B 0D 27 EA 51 02 E9 8A 6F 8A FE", "splash OnFinishDecimaLogo"},
    {kPageFinished,     "48 89 5C 24 08 57 48 83 EC 30 48 8B F9 48 8D 0D 4C F8 D6 02 E8 77 27 ED", "menu page finished"},
    {kSetFocus,         "48 8B 0D 21 7E C4 03 45 0F B6 C8 45 33 C0 48 8B 89 B8 00 00 00 E9 16 27", "menu SetFocus"},
};
// GitHub issue #3: the invite's dialog (a mismatch leaves only the automatic dialog off: pressing the label still opens it).
constexpr Site kInviteSites[] = {
    {kOpenDialog,     "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 0F B6 F2 48 8B D9", "open the title dialog"},
    {kDialogOkBranch, "40 53 48 83 EC 20 48 8B D9 33 D2 48 8B 89 A8 00 00 00 E8 69 B7 8D FE 48 8B 8B B0 00 00 00 B2 01", "the dialog's OK branch (panel offsets)"},
};
// GitHub issue #5, the host's watch of his own New Game pages (read only): the panel offsets, the dialog kind's field, +0x130 / +0x131.
// A mismatch leaves only the HOST_TITLE progress off.
constexpr Site kHostSites[] = {
    {kOpenDialog,         "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 0F B6 F2 48 8B D9 E8 DB 70 D9 FF B2 01 "
                          "4C 8B 80 D0 02 00 00 41 88 B0 83 00 00 00 41 C6 80 82 00 00 00 01 48 8B 8B C0 00 00 00", "open the title dialog (kind -> state +0x83)"},
    {kOnDialogOk,         "48 89 5C 24 08 57 48 83 EC 20 48 8B F9 E8 1E 82 D9 FF 48 8B 98 D0 02 00 00 0F B6 93 83 00 00 00 8D 42 FF A8 FD "
                          "0F 84 8F 01 00 00 80 FA 02 75 6B 48 8B 8F B0 00 00 00 33 D2 E8 A2 C4 8D FE 48 8B 8F B8 00 00 00 B2 01", "the dialog's OK (kinds, panels)"},
    {kOnAcceptDifficulty, "40 53 48 83 EC 20 B2 02 48 8B D9 E8 F0 16 00 00 48 8B 8B E8 00 00 00 E8 34 CF 8C FE 88 83 31 01 00 00 48 83 C4 20 5B C3",
                          "the difficulty accept (+0x131)"},
    {kOnAcceptFontSize,   "48 89 5C 24 10 57 48 83 EC 20 48 8B 91 10 01 00 00 48 8B F9 E8 87 AA 00 00 48 8B 57 50 41 B0 01 48 8B 8F A0 00 00 00 "
                          "48 8B 92 D0 00 00 00 E8 3D CB 8D FE C6 87 30 01 00 00 01 E8 91 87 D9 FF BA 12 75 ED 63 48 8B C8 E8 24 44 D9 FF "
                          "E8 4F A3 B5 FF 44 0F B6 87 31 01 00 00", "the text-size accept (+0x130 / +0x131)"},
    {kUiGlobalsRead,      "48 8B 05 68 DB BE 04 48 85 C0 75 1B", "UI globals (title menu state)"},
};
// GitHub issue #5, the guest's start with the host's difficulty: the text-size accept's own start without its text-size lines. Every
// call target is taken from these checked bytes (RipTarget below). A mismatch leaves the v1.0.2 dialog path.
constexpr Site kAutoSites[] = {
    {kOnAcceptFontSize, "48 89 5C 24 10 57 48 83 EC 20 48 8B 91 10 01 00 00 48 8B F9 E8 87 AA 00 00 48 8B 57 50 41 B0 01 48 8B 8F A0 00 00 00 "
                        "48 8B 92 D0 00 00 00 E8 3D CB 8D FE C6 87 30 01 00 00 01 E8 91 87 D9 FF BA 12 75 ED 63 48 8B C8 E8 24 44 D9 FF "
                        "E8 4F A3 B5 FF 44 0F B6 87 31 01 00 00 B2 06 48 8B C8 48 8B D8 E8 FA 5A B5 FF 48 8B 8F F0 00 00 00 E8 AE CE 8C FE "
                        "44 0F B6 C0 B2 23 48 8B CB E8 E0 5A B5 FF B2 23 48 8B CB E8 A6 15 B5 FF 48 8B CB 48 8B 5C 24 38 48 83 C4 20 5F "
                        "E9 44 3C B5 FF", "the text-size accept 0x143279DD0 (the New Game start)"},
    {kStartCue,         "48 8B 05 81 1D 51 02 48 8B 88 E0 00 00 00 48 89 51 40 C6 41 48 01 C3", "the start cue 0x143284870"},
    {kRootFade,         "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 30 48 8B", "the root fade 0x141B56940"},
    {kInputLock,        "48 89 5C 24 08 57 48 83 EC 20 8B DA 48 8B F9 E8", "the UI input lock 0x14300E240"},
    {kProfileGetter,    "48 8B 05 ?? ?? ?? ?? 48 05 60 02 00 00 C3", "the profile getter 0x142DD4170"},
    {kProfileSet,       "48 8B 81 A0 00 00 00 0F B6 D2 44 38 04 10 74 12 44 88 04 10 48 8B 05 FD 70 E1 04 C6 80 9D 06 00 00 01 C3",
                        "the profile byte set 0x142DCF930"},
    {kSettingsSave,     "48 83 EC 28 48 8B 0D 8D 8F E1 04 E8 60 A2 7B 00 48 8B 0D 81 8F E1 04", "the settings save 0x142DCDAB0"},
    {kUiGlobalsRead,    "48 8B 05 68 DB BE 04 48 85 C0 75 1B", "UI globals"},
};
// clang-format on

// ---------------------------------------------------------------- function types and state
using FnDsUpdate = void (*)(std::uintptr_t);
using FnTmfUpdate = void (*)(std::uintptr_t, float);
using FnHandler = void (*)(std::uintptr_t);
using FnMapFind = std::uintptr_t (*)(std::uintptr_t, std::uintptr_t, const std::uint32_t*, int);
using FnStrAssign = std::uintptr_t (*)(std::uintptr_t, const char*);
using FnSetVisible = void (*)(std::uintptr_t, std::uint8_t);
using FnFindTag = std::uintptr_t (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t);

using FnSplashUpdate = void (*)(std::uintptr_t, float);
using FnSetFocus = void (*)(std::uintptr_t, std::uintptr_t, std::uint8_t);
using FnPageFinished = void (*)(std::uintptr_t);

FnDsUpdate o_ds = nullptr;
FnTmfUpdate o_tmf = nullptr;
FnHandler o_continue = nullptr, o_newgame = nullptr, o_loadslot = nullptr;
FnSplashUpdate o_splash = nullptr;
bool g_installed = false;
bool g_observing = false;                  // InstallObserver: the title menu's Update hook only watches (hidden runs' quickstart)
bool g_tmf_hooked = false;                 // the title menu's Update hook is in (Install, InstallObserver or InstallHostWatch: one hook)
bool g_skip_tried = false;                 // InstallSkip ran (once per game, whoever asked first)
bool g_host_watch = false;                 // GitHub issue #5: the host's own New Game pages are watched (InstallHostWatch)
std::atomic<int> g_host_step{0};           // ... the step (stx::NgtTitleStep) and the chosen difficulty (-1 none): menu -> game thread
std::atomic<int> g_host_diff{-1};
int g_host_logged_step = -1, g_host_logged_diff = -2;   // menu thread: the last step logged
std::atomic<double> g_page_since_ms{0};    // the current title page's first update (link::NowMsPrecise; 0 = none yet)
std::atomic<bool> g_skip_armed{false};     // the boot-logo skip is in and not used yet
std::atomic<int> g_skip_result{0};         // 0 not tried, 1 skipped, -1 faulted, -2 not taken (the splash not in its first state)
std::atomic<double> g_skip_ms{0};          // when the logos were skipped (link::NowMsPrecise)
std::atomic<double> g_first_page_ms{0};    // the first title page's first update (link::NowMsPrecise)

constexpr std::size_t kLabelCap = 96;
SRWLOCK g_mx = SRWLOCK_INIT;  // g_label (game thread -> the menu's thread)
char g_label[kLabelCap] = {};
std::atomic<bool> g_want{false};
char g_logged_label[kLabelCap] = {};  // game thread: the last label logged

// Menu thread only (the two Update hooks run on the game's menu update; the handlers on its input dispatch, the same
// thread as the menu's update: they are called from the menu's event processing).
struct Saved {
    bool have = false;
    std::uint8_t b = 0, valid = 0;
    char text[160] = {};
};
struct DsState {
    std::uintptr_t ds = 0;  // the data source these belong to
    Saved has_save, ps4, label;
    bool applied = false;
    bool first_told = false;  // GitHub issue #35: this data source's first update logged (what the page showed from its start)
};
DsState g_ds;
constexpr int kMaxItems = 16;
struct TmfState {
    std::uintptr_t self = 0, list = 0;
    bool resolved = false, resolve_failed = false;
    int n_hide = 0;
    std::uintptr_t hide[kMaxItems] = {};  // tags to hide (verified children of `list`)
    char hide_names[kMaxItems][40] = {};
    bool hidden[kMaxItems] = {};          // hidden by us (restored when the session wants the game's menu back)
    bool told = false;
    unsigned page = 0;                    // the how-manieth title page this game showed (logs)
};
TmfState g_tmf;
unsigned g_pages = 0;

std::atomic<double> g_tmf_seen_ms{-1e18};
double g_ds_seen_ms = -1e18;              // menu thread: the data source's last update
// No update of the title menu for this long: the page may have been destroyed and a new one built at the same addresses
// (the allocator reuses same-size blocks), so nothing cached by address alone is trusted (H_tmf, H_ds).
constexpr double kPageGapMs = 1000;
std::atomic<bool> g_label_on{false};      // the label is in the current data source
std::atomic<unsigned> g_ignored{0};       // presses on the label ignored
std::atomic<unsigned> g_hidden_count{0};
std::atomic<unsigned> g_faults{0};
// GitHub issue #3 (New Game together). g_invite: game thread -> menu thread; g_inv_events: menu thread -> game thread (bits).
// GitHub issue #5: g_invite packs the id (low 32 bits), the host's difficulty + 1 (bits 32..39, 0 = none) and newgame_together_auto
// (bit 40), so the menu thread never sees an id with another invite's difficulty.
std::atomic<std::uint64_t> g_invite{0};
std::atomic<unsigned> g_inv_events{0};
bool g_dialog_ok = false;            // kInviteSites passed (Install)
bool g_auto_ok = false;              // GitHub issue #5: kAutoSites passed (Install)
struct Invite {
    std::uint32_t id = 0;
    int diff = -1;
    bool key = false;
};
Invite LoadInvite() noexcept {
    const std::uint64_t v = g_invite.load();
    Invite i;
    i.id = static_cast<std::uint32_t>(v);
    i.diff = static_cast<int>((v >> 32) & 0xFF) - 1;
    i.key = ((v >> 40) & 1) != 0;
    return i;
}
// Menu thread only:
std::uint32_t g_dialog_for = 0;      // the invite our dialog was opened (or the auto-start ran) for (once per invite)
std::uint32_t g_auto_for = 0;        // GitHub issue #5: the invite her auto-start ran for (a later NEW GAME press is ignored)
bool g_inv_open = false;             // the dialog (or the pages after it) is up for the invite, not back on the plain title yet
double g_plain_since = 0;            // since when the plain title has been on screen again (0: not now)

bool Want() noexcept { return g_installed && g_want.load(); }

void SnapshotLabel(char (&out)[kLabelCap]) noexcept {
    AcquireSRWLockShared(&g_mx);
    std::memcpy(out, g_label, kLabelCap);
    ReleaseSRWLockShared(&g_mx);
    out[kLabelCap - 1] = 0;
}

// A C string at `p` read fault-free (ReadProcessMemory per byte; names are short and read once per page).
void ReadName(std::uintptr_t p, char* out, std::size_t cap) noexcept {
    std::size_t i = 0;
    for (; p && i + 1 < cap; ++i) {
        char c = 0;
        if (!mem::Rd(p + i, c) || !c) break;
        out[i] = c;
    }
    out[i] = 0;
}

// ---------------------------------------------------------------- the data source (SEH: only PODs here)
std::uintptr_t Entry(std::uintptr_t ds, std::uint32_t key) noexcept {
    const std::uint32_t k = key;
    return reinterpret_cast<FnMapFind>(A(kMapFind))(ds + kDsMapHdr, ds + kDsMap, &k, 0);
}
void Save(std::uintptr_t e, Saved& s) noexcept {
    if (s.have) return;
    s.have = true;
    s.b = *reinterpret_cast<std::uint8_t*>(e + kEntBool);
    s.valid = *reinterpret_cast<std::uint8_t*>(e + kEntValid);
    s.text[0] = 0;
    const char* p = *reinterpret_cast<const char* const*>(e + kEntStr);
    if (p && s.valid) {
        std::size_t i = 0;
        for (; p[i] && i + 1 < sizeof(s.text); ++i) s.text[i] = p[i];
        s.text[i] = 0;
    }
}
// The game's own write pattern: compare, then assign, valid = 1, the data source dirty.
void WriteBool(std::uintptr_t ds, std::uint32_t key, bool v, Saved& s) noexcept {
    const std::uintptr_t e = Entry(ds, key);
    if (!e) return;
    Save(e, s);
    std::uint8_t& b = *reinterpret_cast<std::uint8_t*>(e + kEntBool);
    std::uint8_t& valid = *reinterpret_cast<std::uint8_t*>(e + kEntValid);
    if (valid && (b != 0) == v) return;
    b = v ? 1 : 0;
    reinterpret_cast<FnStrAssign>(A(kStrAssignC))(e + kEntStr, v ? "true" : "false");
    valid = 1;
    *reinterpret_cast<std::uint8_t*>(ds + kDsDirty) = 1;
}
bool WriteText(std::uintptr_t ds, std::uint32_t key, const char* text, Saved& s) noexcept {
    const std::uintptr_t e = Entry(ds, key);
    if (!e) return false;
    Save(e, s);
    std::uint8_t& valid = *reinterpret_cast<std::uint8_t*>(e + kEntValid);
    const char* p = *reinterpret_cast<const char* const*>(e + kEntStr);
    if (valid && p && std::strcmp(p, text) == 0) return true;
    reinterpret_cast<FnStrAssign>(A(kStrAssignC))(e + kEntStr, text);
    valid = 1;
    *reinterpret_cast<std::uint8_t*>(ds + kDsDirty) = 1;
    return true;
}
void Restore(std::uintptr_t ds, std::uint32_t key, const Saved& s, bool is_bool) noexcept {
    if (!s.have) return;
    const std::uintptr_t e = Entry(ds, key);
    if (!e) return;
    if (is_bool) *reinterpret_cast<std::uint8_t*>(e + kEntBool) = s.b;
    reinterpret_cast<FnStrAssign>(A(kStrAssignC))(e + kEntStr, s.text);
    *reinterpret_cast<std::uint8_t*>(e + kEntValid) = s.valid ? 1 : 0;
    *reinterpret_cast<std::uint8_t*>(ds + kDsDirty) = 1;
}

// 1 applied, 2 restored, 0 nothing, -1 fault.
int DsPostSeh(std::uintptr_t ds, bool want, const char* label) noexcept {
    __try {
        if (want) {
            WriteBool(ds, kKeyHasSave, false, g_ds.has_save);
            WriteBool(ds, kKeyPs4, false, g_ds.ps4);
            if (!WriteText(ds, kKeyNewGame, label, g_ds.label)) return 0;
            g_ds.applied = true;
            return 1;
        }
        if (!g_ds.applied) return 0;
        Restore(ds, kKeyHasSave, g_ds.has_save, true);
        Restore(ds, kKeyPs4, g_ds.ps4, true);
        Restore(ds, kKeyNewGame, g_ds.label, false);
        *reinterpret_cast<std::uint8_t*>(ds + kDsReevalBools) = 1;   // the game's own flag: "has a save" asked again
        // The game's own flag: its next DS::Update writes all 8 labels from the localized texts again (the label may have
        // been ours from the first frame of the page, before the game wrote its own).
        const std::uintptr_t ui = mem::Q(A(kUiGlobals));
        const std::uintptr_t state = ui ? mem::Q(ui + kUiTitleState) : 0;
        if (state) *reinterpret_cast<std::uint8_t*>(state + kTitleLabelsDirty) = 1;
        g_ds = DsState{};
        g_ds.ds = ds;
        return 2;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

void H_ds(std::uintptr_t ds) {
    o_ds(ds);
    std::uintptr_t vt = 0;
    if (!g_installed || !mem::Rd(ds, vt) || vt != A(kDsVtable)) return;
    const double now = link::NowMsPrecise();
    const bool gap = now - g_ds_seen_ms > kPageGapMs;
    g_ds_seen_ms = now;
    // Another data source (a new title page): nothing of ours is in it. After a gap the same address may be a new page
    // too; the entries are looked up by key on every write, so only what we applied is kept (the restore needs it).
    if (g_ds.ds != ds || (gap && !g_ds.applied)) {
        g_ds = DsState{};
        g_ds.ds = ds;
        g_label_on.store(false);
    }
    const bool want = Want();
    // GitHub issue #35: one line per title page's data source, from its first update: the waiting label or the game's own menu.
    const bool first = !g_ds.first_told;
    g_ds.first_told = true;
    if (!want && !g_ds.applied) {
        if (first) Log("[title] a title page's data source, its first update: the game's own menu (no waiting title wanted)");
        return;
    }
    char label[kLabelCap];
    SnapshotLabel(label);
    if (want && !label[0]) return;
    const int r = DsPostSeh(ds, want, label);
    if (first && want)
        Log("[title] a title page's data source, its first update: %s (\"%s\")",
            r == 1 ? "the waiting label in, CONTINUE / LOAD GAME / PS4->PS5 off" : "the waiting label NOT in", label);
    if (r == 1) g_label_on.store(true);
    else if (r == 2) {
        g_label_on.store(false);
        Log("[title] the game's own title menu is back (labels and items restored)");
    } else if (r < 0) {
        g_label_on.store(false);
        const unsigned n = g_faults.fetch_add(1) + 1;
        if (n <= 3) Log("[title] FAULT in the title data source write #%u", n);
    }
}

// ---------------------------------------------------------------- the menu list (items hidden by name)
bool IsChild(std::uintptr_t list, std::uintptr_t tag) noexcept {
    std::int32_t count = 0;
    std::uintptr_t data = 0;
    if (!mem::Rd(list + kTagCount, count) || !mem::Rd(list + kTagChildren, data) || count <= 0 || count > 64 || !data) return false;
    for (std::int32_t i = 0; i < count; ++i)
        if (mem::Q(data + static_cast<std::uintptr_t>(i) * 8) == tag) return true;
    return false;
}

std::uintptr_t CallFindTag(std::uintptr_t menu_sys, std::uintptr_t res) noexcept {
    __try {
        return reinterpret_cast<FnFindTag>(A(kFindTag))(menu_sys, res, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
bool CallSetVisible(std::uintptr_t tag, bool v) noexcept {
    __try {
        reinterpret_cast<FnSetVisible>(A(kSetVisible))(tag, v ? 1 : 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The items to hide, by element name: lst_title_menu_list's resource children -> FindTagByResource (as the game's own
// Init does) -> kept only when the tag is a child of the list's tag. Reads are fault-free; a layout that does not
// match (another build) leaves the items alone (the label still works).
void Resolve(std::uintptr_t self, std::uintptr_t list, TmfState& s) noexcept {
    s.resolved = true;
    char why[120] = "";
    char all[400] = "";
    const std::uintptr_t res = mem::Q(self + kTmfRes);
    const std::uintptr_t lres = res ? mem::Q(res + kResList) : 0;
    const std::uintptr_t menu_sys = mem::Q(A(kMenuSysGlobal));
    char lname[48] = "";
    if (lres) ReadName(mem::Q(lres + kResName), lname, sizeof(lname));
    std::uint32_t count = 0;
    const std::uintptr_t data = lres ? mem::Q(lres + kListChildren + 8) : 0;
    if (!res || !lres || !menu_sys) std::snprintf(why, sizeof(why), "the menu's resource or menu system is not there");
    else if (std::strcmp(lname, "lst_title_menu_list") != 0) std::snprintf(why, sizeof(why), "the list resource is '%s', not lst_title_menu_list", lname);
    else if (!mem::Rd(lres + kListChildren, count) || count == 0 || count > kMaxItems || !data)
        std::snprintf(why, sizeof(why), "the list has %u children", count);
    if (why[0]) {
        s.resolve_failed = true;
        Log("[title] the menu items cannot be resolved (title page #%u: %s): only the label is changed", s.page, why);
        return;
    }
    std::size_t at = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uintptr_t item = mem::Q(data + i * 8ull);
        char name[40] = "";
        if (item) ReadName(mem::Q(item + kResName), name, sizeof(name));
        at += static_cast<std::size_t>(std::snprintf(all + at, at < sizeof(all) ? sizeof(all) - at : 0, "%s%s", i ? "," : "", name[0] ? name : "?"));
        if (at >= sizeof(all)) at = sizeof(all) - 1;
        if (!item || !coop::rules::TitleItemHidden(name)) continue;
        const std::uintptr_t tag = CallFindTag(menu_sys, item);
        if (!tag || !IsChild(list, tag)) {
            Log("[title] %s: no tag in the list (%s): left alone", name, tag ? "not a child of lst_title_menu_list" : "not found");
            continue;
        }
        bool known = false;   // kept from before a gap (Revalidate): still hidden by us
        for (int k = 0; k < s.n_hide; ++k) known = known || s.hide[k] == tag;
        if (!known && s.n_hide < kMaxItems) {
            std::snprintf(s.hide_names[s.n_hide], sizeof(s.hide_names[0]), "%s", name);
            s.hide[s.n_hide++] = tag;
        }
    }
    Log("[title] lst_title_menu_list (title page #%u): %u items (%s); %d to hide", s.page, count, all, s.n_hide);
}

// The menu had no update for a while but sits at the same addresses: perhaps a new page in the old one's memory. Only the
// tags still children of the current list (read fresh from the vtable-checked menu) are kept, with their hidden flag (so
// the game's menu still gets them back); the rest is resolved again from the page's own resources.
void Revalidate(std::uintptr_t self, std::uintptr_t list, TmfState& s, double gap_ms) noexcept {
    const TmfState old = s;
    s = TmfState{};
    s.self = self;
    s.list = list;
    s.page = old.page;
    for (int i = 0; i < old.n_hide; ++i) {
        if (!old.hidden[i] || !IsChild(list, old.hide[i])) continue;
        std::snprintf(s.hide_names[s.n_hide], sizeof(s.hide_names[0]), "%s", old.hide_names[i]);
        s.hidden[s.n_hide] = true;
        s.hide[s.n_hide++] = old.hide[i];
    }
    s.told = old.told && s.n_hide > 0;
    Log("[title] the title menu had no update for %.1f s at the same address: its items are resolved again (%d of %d kept, still in "
        "the list)",
        gap_ms / 1000.0, s.n_hide, old.n_hide);
}

void InviteStep(std::uintptr_t self, double now) noexcept;   // GitHub issue #3 (below)
void HostWatchStep(std::uintptr_t self) noexcept;            // GitHub issue #5 (below)

void H_tmf(std::uintptr_t self, float dt) {
    o_tmf(self, dt);
    std::uintptr_t vt = 0;
    if (!(g_installed || g_observing || g_host_watch) || !mem::Rd(self, vt) || vt != A(kTmfVtable)) return;
    const std::uintptr_t list = mem::Q(self + kTmfList);
    if (!list) return;
    const double now = link::NowMsPrecise();
    const double gap = now - g_tmf_seen_ms.exchange(now);
    TmfState& s = g_tmf;
    bool first_update = false;                 // GitHub issue #35: this page's first update (logged below: what it showed)
    if (s.self != self || s.list != list) {   // a new title page: its tags are new (and visible)
        first_update = true;
        s = TmfState{};
        s.self = self;
        s.list = list;
        s.page = ++g_pages;
        g_page_since_ms.store(now);
        if (s.page == 1) {
            g_first_page_ms.store(now);
            const double skipped = g_skip_ms.load();
            if (skipped > 0) Log("[title] the first title page is up %.1f s after the boot logos were skipped", (now - skipped) / 1000.0);
        }
    } else if (gap > kPageGapMs && (s.resolved || s.n_hide)) {
        Revalidate(self, list, s, gap);
    }
    if (gap > kPageGapMs) g_page_since_ms.store(now);  // the page came back (another menu was in front): its time starts again
    if (g_host_watch) HostWatchStep(self);               // GitHub issue #5: the host's pages, read only
    if (!g_installed) return;  // InstallObserver / InstallHostWatch: watching only
    const bool want = Want();
    if (want) {
        InviteStep(self, now);   // GitHub issue #3
        if (!s.resolved) Resolve(self, list, s);
        int now_hidden = 0;
        for (int i = 0; i < s.n_hide; ++i) {
            // only a tag that is still a child of this page's list (never a cached address alone: a freed page's tag)
            if (!IsChild(list, s.hide[i])) continue;
            std::uint8_t vis = 0;
            if (!mem::Rd(s.hide[i] + kTagVisible, vis)) continue;
            if (vis && CallSetVisible(s.hide[i], false)) {
                if (!s.hidden[i]) g_hidden_count.fetch_add(1);
                s.hidden[i] = true;
            }
            if (s.hidden[i]) ++now_hidden;
        }
        if (!s.told && now_hidden) {
            s.told = true;
            char names[200] = "";
            std::size_t at = 0;
            for (int i = 0; i < s.n_hide; ++i)
                if (s.hidden[i] && at < sizeof(names))
                    at += static_cast<std::size_t>(std::snprintf(names + at, sizeof(names) - at, "%s%s", at ? ", " : "", s.hide_names[i]));
            Log("[title] native waiting title ON (title page #%u): NEW GAME carries the label; CONTINUE / LOAD GAME / PS4->PS5 hidden by "
                "the data source; hidden: %s; EXIT GAME stays",
                s.page, names);
        }
        if (first_update)
            Log("[title] title page #%u, its first update: the waiting title (%d of %d items hidden by SetVisible%s; label in the data "
                "source: %s)",
                s.page, now_hidden, s.n_hide, s.resolve_failed ? ", the items could not be resolved" : "", g_label_on.load() ? "yes" : "not yet");
        return;
    }
    if (first_update) Log("[title] title page #%u, its first update: the game's own menu (no waiting title wanted)", s.page);
    // The game's menu back: the items this page hid, still children of its list.
    bool any = false;
    for (int i = 0; i < s.n_hide; ++i) {
        if (!s.hidden[i]) continue;
        s.hidden[i] = false;
        if (IsChild(list, s.hide[i]) && CallSetVisible(s.hide[i], true)) any = true;
    }
    if (any) Log("[title] the hidden title menu items are visible again");
    s.told = false;
}

// ---------------------------------------------------------------- GitHub issue #3: the New Game together invite
// 1 the plain title (the menu panel visible, the dialog and the difficulty panels hidden), 0 not, -1 unreadable.
int PlainTitle(std::uintptr_t self) noexcept {
    std::uint8_t v[3] = {};
    const std::uintptr_t offs[3] = {kTmfMenuPanel, kTmfDifficultyPanel, kTmfDialogPanel};
    for (int i = 0; i < 3; ++i) {
        std::uintptr_t tag = 0;
        if (!mem::Rd(self + offs[i], tag) || !tag || !mem::Rd(tag + kTagVisible, v[i])) return -1;
    }
    return v[0] && !v[1] && !v[2] ? 1 : 0;
}
bool CallOpenDialog(std::uintptr_t self) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, std::uint32_t)>(A(kOpenDialog))(self, 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---------------------------------------------------------------- GitHub issue #5: the guest's start with the host's difficulty
// A profile byte read structurally ([0x147BE6A48] + 0x260, its bytes at +0xA0): -1 unreadable.
int ProfileByte(std::uint8_t type) noexcept {
    const std::uintptr_t g = mem::Q(A(kProfileGlobal));
    const std::uintptr_t bytes = g ? mem::Q(g + kProfileOff + kProfileBytes) : 0;
    std::uint8_t v = 0;
    return bytes && mem::Rd(bytes + type, v) ? v : -1;
}
// What the text-size accept 0x143279DD0 does, in its order, without its two text-size lines (her text size stays hers) and with the
// host's difficulty d in place of her list's +0x131. Every pointer it passes is read structurally first: a null one calls nothing.
// Returns how far it got: 0 nothing called, 1 the cue, 2 the fade queued and +0x130 = 1 (the start is under way from here: the
// fade's end runs OnStartGameFlowImpl), 3 the input lock, 4 the difficulty, 5 the settings save. *fault: an exception stopped it.
int AutoStartSeh(std::uintptr_t self, std::uint8_t d, std::uintptr_t cue_arg, std::uintptr_t root, std::uintptr_t fade_arg, bool* fault) noexcept {
    int reached = 0;
    *fault = false;
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t)>(mem::RipTarget(A(kOnAcceptFontSize) + 0x14, 1, 5))(self, cue_arg);
        reached = 1;
        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t, std::uint8_t)>(mem::RipTarget(A(kOnAcceptFontSize) + 0x2E, 1, 5))(root, fade_arg, 1);
        *reinterpret_cast<volatile std::uint8_t*>(self + kTmfStartType) = 1;
        reached = 2;
        const std::uintptr_t ui = reinterpret_cast<std::uintptr_t (*)()>(mem::RipTarget(A(kOnAcceptFontSize) + 0x3A, 1, 5))();
        reinterpret_cast<void (*)(std::uintptr_t, std::uint32_t)>(mem::RipTarget(A(kOnAcceptFontSize) + 0x47, 1, 5))(ui, kStartLockId);
        reached = 3;
        const std::uintptr_t profile = reinterpret_cast<std::uintptr_t (*)()>(mem::RipTarget(A(kOnAcceptFontSize) + 0x4C, 1, 5))();
        reinterpret_cast<void (*)(std::uintptr_t, std::uint8_t, std::uint8_t)>(mem::RipTarget(A(kOnAcceptFontSize) + 0x61, 1, 5))(profile, kProfileDifficulty, d);
        reached = 4;
        reinterpret_cast<void (*)()>(mem::RipTarget(A(kOnAcceptFontSize) + 0x97, 1, 5))();
        reached = 5;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *fault = true;
    }
    return reached;
}
// 1 started, 0 not started (nothing called: the caller may open the dialog instead), -1 started but a later step faulted.
int TryAutoStart(std::uintptr_t self, const Invite& iv) noexcept {
    std::uintptr_t cue_arg = 0, root = 0, res = 0, fade_arg = 0;
    if (!mem::Rd(self + kTmfStartCueArg, cue_arg) || !mem::Rd(self + kTmfRoot, root) || !root || !mem::Rd(self + kTmfRes, res) || !res ||
        !mem::Rd(res + kResFadeArg, fade_arg)) {
        Log("[title] New Game together #%u: the title menu's start fields are unreadable: no auto-start, the game's own dialog instead", iv.id);
        return 0;
    }
    const int was = ProfileByte(kProfileDifficulty), text = ProfileByte(kProfileTextSize);
    bool fault = false;
    const int reached = AutoStartSeh(self, static_cast<std::uint8_t>(iv.diff), cue_arg, root, fade_arg, &fault);
    if (reached < 2) {
        Log("[title] FAULT in the New Game together #%u auto-start before the start (step %d): the game's own dialog instead", iv.id, reached);
        return 0;
    }
    if (fault) {
        Log("[title] FAULT in the New Game together #%u auto-start after the start was under way (step %d of 5): the fade runs; the "
            "difficulty may be her own",
            iv.id, reached);
        return -1;
    }
    Log("[title] New Game together #%u: started with the host's difficulty %s (was %s; text size kept %d): the text-size accept's own "
        "start, no pages",
        iv.id, setrules::DifficultyName(iv.diff), was >= 0 ? setrules::DifficultyName(was) : "unknown", text);
    return 1;
}
bool AutoCapable(const Invite& iv) noexcept { return g_auto_ok && iv.key && iv.diff >= 0 && iv.diff <= 4; }

// The title menu's Update post-hook (menu thread), the label in the page: the dialog once per invite on the plain title; back on
// the plain title for 1.5 s after it (her Cancel on the dialog or the difficulty page): declined. GitHub issue #5: an invite with the
// host's difficulty starts her new world at once instead (no dialog, no pages; the decline rule never arms: g_inv_open stays false).
void InviteStep(std::uintptr_t self, double now) noexcept {
    const Invite iv = LoadInvite();
    const std::uint32_t inv = iv.id;
    if (!inv) {
        g_inv_open = false;
        g_plain_since = 0;
        return;
    }
    const int plain = PlainTitle(self);
    if (g_inv_open) {
        if (plain != 1) {
            g_plain_since = 0;
        } else if (!g_plain_since) {
            g_plain_since = now;
        } else if (now - g_plain_since >= 1500) {
            g_inv_open = false;
            g_plain_since = 0;
            g_inv_events.fetch_or(kInviteDeclined);
            Log("[title] New Game together #%u: back on the plain title (the dialog or the difficulty page cancelled): declined; NEW GAME "
                "opens it again",
                inv);
        }
        return;
    }
    coop::rules::ngt::AutoStartIn a;
    a.invite_has_diff = iv.diff >= 0;
    a.diff = iv.diff;
    a.key = iv.key;
    a.sites_ok = g_auto_ok;
    a.plain_title = plain;
    a.label_on = g_label_on.load();
    a.done_for_id = g_dialog_for == inv;
    if (coop::rules::ngt::AutoStart(a)) {
        g_dialog_for = inv;
        const int r = TryAutoStart(self, iv);
        if (r != 0) {
            g_auto_for = inv;
            g_inv_events.fetch_or(kInviteAutoStarted);
            return;
        }
        // nothing was started: the v1.0.2 dialog below. Review fix: without the dialog's byte checks nothing opens it, so the
        // invite stays marked (no new try, no new log line, every frame); NEW GAME still tries once per press.
        if (g_dialog_ok) g_dialog_for = 0;
    }
    if (g_dialog_for == inv || !g_dialog_ok || plain != 1 || !g_label_on.load()) return;
    g_dialog_for = inv;
    if (!CallOpenDialog(self)) {
        Log("[title] FAULT opening the game's own New Game dialog for the invite #%u: pressing NEW GAME opens it", inv);
        return;
    }
    g_inv_open = true;
    g_plain_since = 0;
    g_inv_events.fetch_or(kInviteOpened);
    Log("[title] New Game together #%u: the game's own \"start a new game?\" dialog is open (0x14327B4A0, kind 1)", inv);
}

// GitHub issue #5, the host (menu thread, after the title menu's own update): where he is in the New Game pages, read only (the
// panels' visible bytes, the dialog kind, +0x130 / +0x131). An unreadable field leaves the last step.
void HostWatchStep(std::uintptr_t self) noexcept {
    const std::uintptr_t offs[4] = {kTmfMenuPanel, kTmfDifficultyPanel, kTmfTextPanel, kTmfDialogPanel};
    std::uint8_t vis[4] = {};
    for (int i = 0; i < 4; ++i) {
        std::uintptr_t tag = 0;
        if (!mem::Rd(self + offs[i], tag) || !tag || !mem::Rd(tag + kTagVisible, vis[i])) return;
    }
    const std::uintptr_t ui = mem::Q(A(kUiGlobals));
    const std::uintptr_t state = ui ? mem::Q(ui + kUiTitleState) : 0;
    std::uint8_t kind = 0, start = 0xFF, chosen = 0xFF;
    if (!state || !mem::Rd(state + kStateDialogKind, kind) || !mem::Rd(self + kTmfStartType, start) || !mem::Rd(self + kTmfChosenDifficulty, chosen))
        return;
    const auto step = coop::rules::ngt::TitleStep(vis[0] != 0, vis[1] != 0, vis[2] != 0, vis[3] != 0, kind, start);
    const int s = static_cast<int>(step);
    const int d = s >= static_cast<int>(stx::NgtTitleStep::confirm) && chosen <= 4 ? chosen : -1;
    g_host_diff.store(d);
    g_host_step.store(s);
    if (s != g_host_logged_step || d != g_host_logged_diff) {
        g_host_logged_step = s;
        g_host_logged_diff = d;
        Log("[title] host: New Game step %s (difficulty %s)", stx::NgtTitleStepName(static_cast<std::uint8_t>(s)),
            d >= 0 ? setrules::DifficultyName(d) : "not chosen");
    }
}

// ---------------------------------------------------------------- the boot logos: the splash's own skip-all branch
int SplashSkipSeh(std::uintptr_t tag, std::uintptr_t menu_sys) noexcept {
    __try {
        reinterpret_cast<FnSetFocus>(A(kSetFocus))(tag, tag, 0);
        reinterpret_cast<FnPageFinished>(A(kPageFinished))(menu_sys);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// Pre-hook on the splash page's Update (the game's menu thread). Only its very first update after OnPageOn (state 0, next
// state 1: before the settings dialog and the first logo), no settings-reset dialog pending (that flow stays the
// game's), once per game: what the game's own branch does, then return without the original. Anything else: the original.
void H_splash(std::uintptr_t self, float dt) {
    if (g_skip_armed.load()) {
        std::uintptr_t vt = 0, tag = 0, menu_sys = 0;
        std::uint8_t state = 0xFF, next = 0xFF, dialog = 1;
        if (mem::Rd(self, vt) && vt == A(kSplashVtable) && mem::Rd(self + kSplashState, state) && mem::Rd(self + kSplashNext, next)) {
            g_skip_armed.store(false);   // decided at the splash's first update, whatever the outcome
            const bool first = state == 0 && next == 1;
            const bool ok = first && mem::Rd(A(kSplashDialogFlag), dialog) && dialog == 0 && mem::Rd(self + kSplashEndTag, tag) && tag &&
                            mem::Rd(A(kMenuSysGlobal), menu_sys) && menu_sys;
            if (ok) {
                const int r = SplashSkipSeh(tag, menu_sys);
                g_skip_result.store(r);
                if (r == 1) {
                    g_skip_ms.store(link::NowMsPrecise());
                    Log("[title] boot logos skipped (the splash page's own skip-all path): the title page comes next");
                    return;
                }
                Log("[title] FAULT in the boot-logo skip: the logos play");
            } else {
                g_skip_result.store(-2);
                Log("[title] boot logos not skipped (splash state %u, next %u, settings dialog %u, end tag %s): the logos play",
                    state, next, dialog, tag ? "set" : "missing");
            }
        }
    }
    o_splash(self, dt);
}

// ---------------------------------------------------------------- the start handlers: nothing while the guest waits
void Ignored(const char* what) noexcept {
    const unsigned n = g_ignored.fetch_add(1) + 1;
    if (n <= 20 || n % 50 == 0) Log("[title] %s pressed on the waiting title: ignored #%u (the guest waits for the host)", what, n);
}
void H_newgame(std::uintptr_t self) {
    const Invite iv = LoadInvite();
    if (Want() && iv.id) {
        // GitHub issue #5: her start already runs for this invite (the fade): nothing more
        if (g_auto_for == iv.id) return Ignored("NEW GAME (her New Game together start runs)");
        // GitHub issue #5: an invite with the host's difficulty starts her new world from the press too (she was not on the plain
        // title when it came)
        if (AutoCapable(iv)) {
            Log("[title] NEW GAME pressed while the host's New Game together #%u invite is open: started with the host's difficulty", iv.id);
            g_dialog_for = iv.id;
            const int r = TryAutoStart(self, iv);
            if (r != 0) {
                g_auto_for = iv.id;
                g_inv_events.fetch_or(kInviteAutoStarted);
                return;
            }
        }
        // GitHub issue #3: the host's New Game together invite is open: the game's own dialog (the start flow passes the gate once)
        Log("[title] NEW GAME pressed while the host's New Game together #%u invite is open: the game's own dialog", iv.id);
        o_newgame(self);
        g_inv_open = true;
        g_plain_since = 0;
        g_inv_events.fetch_or(kInviteOpened);
        return;
    }
    if (Want()) return Ignored("the label (NEW GAME)");
    o_newgame(self);
}
void H_continue(std::uintptr_t self) {
    if (Want()) return Ignored("CONTINUE");
    o_continue(self);
}
void H_loadslot(std::uintptr_t self) {
    if (Want()) return Ignored("LOAD GAME");
    o_loadslot(self);
}

bool Hook(std::uintptr_t va, void* detour, void** orig, const char* name, char* why, std::size_t cap) noexcept {
    void* target = reinterpret_cast<void*>(A(va));
    MH_STATUS st = MH_CreateHook(target, detour, orig);
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) {
        std::snprintf(why, cap, "the %s hook failed (%s)", name, MH_StatusToString(st));
        return false;
    }
    return true;
}

// The boot-logo skip (Install, after the title's own hooks): its own byte checks; a mismatch leaves only the skip off.
void InstallSkip() noexcept {
    if (g_skip_tried) return;
    g_skip_tried = true;
    const char* bad = nullptr;
    for (const Site& s : kSkipSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) {
            bad = s.name;
            break;
        }
    if (!bad && mem::RipTarget(A(kSplashSkipAll), 3, 7) != A(kSplashPlatform)) bad = "splash skip-all branch (the platform object)";
    if (!bad && mem::RipTarget(A(kSplashSkipMenuSys), 3, 7) != A(kMenuSysGlobal)) bad = "splash skip-all branch (the menu system)";
    if (!bad && mem::RipTarget(A(kSplashDialogRead), 2, 7) != A(kSplashDialogFlag)) bad = "splash settings-dialog flag (its address)";
    if (!bad && mem::Q(A(kSplashVtable) + 14 * 8) != A(kSplashUpdate)) bad = "the splash page's vtable";
    if (bad) {
        Log("[title] boot-logo skip OFF: this game build differs (%s byte check failed); the logos play", bad);
        return;
    }
    char why[120] = "";
    if (!Hook(kSplashUpdate, reinterpret_cast<void*>(&H_splash), reinterpret_cast<void**>(&o_splash), "splash Update", why, sizeof(why))) {
        Log("[title] boot-logo skip OFF: %s; the logos play", why);
        return;
    }
    g_skip_armed.store(true);
    Log("[title] boot-logo skip armed: %u byte checks ok (the splash page's own skip-all path at its first update)",
        static_cast<unsigned>(sizeof(kSkipSites) / sizeof(kSkipSites[0])));
}

// The title menu's Update hook, once per game whoever needs it first (Install, InstallObserver, InstallHostWatch): its byte check and
// vtable slot, then the hook.
bool HookTmfOnce(char* why, std::size_t cap) noexcept {
    if (g_tmf_hooked) return true;
    if (!mem::CodeMatches(A(kTmfUpdate), "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 40 C5 F8 29 74 24 30")) {
        std::snprintf(why, cap, "this game build differs (title menu Update byte check failed)");
        return false;
    }
    if (mem::Q(A(kTmfVtable) + 14 * 8) != A(kTmfUpdate)) {
        std::snprintf(why, cap, "this game build differs (the title menu's vtable)");
        return false;
    }
    if (!Hook(kTmfUpdate, reinterpret_cast<void*>(&H_tmf), reinterpret_cast<void**>(&o_tmf), "title menu Update", why, cap)) return false;
    g_tmf_hooked = true;
    return true;
}

const char* CheckAutoSites() noexcept {
    for (const Site& s : kAutoSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) return s.name;
    const std::uintptr_t f = A(kOnAcceptFontSize);
    struct Call {
        std::uintptr_t at, to;
    };
    const Call calls[] = {{0x14, kStartCue}, {0x2E, kRootFade}, {0x3A, kGetUi}, {0x47, kInputLock}, {0x4C, kProfileGetter}, {0x61, kProfileSet}, {0x97, kSettingsSave}};
    for (const Call& c : calls)
        if (mem::RipTarget(f + c.at, 1, 5) != A(c.to)) return "a call target of the text-size accept";
    if (mem::RipTarget(A(kStartCue), 3, 7) != A(kMenuSysGlobal)) return "the start cue's menu system";
    if (mem::RipTarget(A(kProfileGetter), 3, 7) != A(kProfileGlobal)) return "the profile getter's global";
    if (mem::RipTarget(A(kSettingsSave) + 4, 3, 7) != A(kProfileGlobal)) return "the settings save's global";
    if (mem::RipTarget(A(kUiGlobalsRead), 3, 7) != A(kUiGlobals)) return "the UI globals";
    return nullptr;
}

}  // namespace

bool Install(char* why, std::size_t cap, bool skip_logos) noexcept {
    why[0] = 0;
    for (const Site& s : kSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) {
            std::snprintf(why, cap, "this game build differs (%s byte check failed)", s.name);
            Log("[title] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
            break;
        }
    if (!why[0] && mem::RipTarget(A(kTmfInitMenuSys), 3, 7) != A(kMenuSysGlobal)) {
        std::snprintf(why, cap, "this game build differs (the menu system global)");
        Log("[title] byte check FAILED: title menu Init does not name the menu system 0x%llX", static_cast<unsigned long long>(kMenuSysGlobal));
    }
    if (!why[0] && mem::RipTarget(A(kUiGlobalsRead), 3, 7) != A(kUiGlobals)) {
        std::snprintf(why, cap, "this game build differs (the UI globals)");
        Log("[title] byte check FAILED: GetUIGlobals does not name 0x%llX", static_cast<unsigned long long>(kUiGlobals));
    }
    if (!why[0] && (mem::Q(A(kDsVtable) + 5 * 8) != A(kDsUpdate) || mem::Q(A(kTmfVtable) + 13 * 8) != A(kTmfInit) ||
                    mem::Q(A(kTmfVtable) + 14 * 8) != A(kTmfUpdate))) {
        std::snprintf(why, cap, "this game build differs (the title menu's vtables)");
        Log("[title] byte check FAILED: the title menu vtables (DS 0x%llX vt[5], TMF 0x%llX vt[13]/vt[14])",
            static_cast<unsigned long long>(kDsVtable), static_cast<unsigned long long>(kTmfVtable));
    }
    if (why[0]) {
        Log("[title] the guest's title in the game's own menu is OFF (%s): the full-screen waiting panel is used", why);
        return false;
    }
    // The handlers first: once the label is shown, pressing it must do nothing.
    if (!Hook(kOnNewGame, reinterpret_cast<void*>(&H_newgame), reinterpret_cast<void**>(&o_newgame), "OnNewGame", why, cap) ||
        !Hook(kOnContinue, reinterpret_cast<void*>(&H_continue), reinterpret_cast<void**>(&o_continue), "OnContinueGame", why, cap) ||
        !Hook(kOnLoadSlot, reinterpret_cast<void*>(&H_loadslot), reinterpret_cast<void**>(&o_loadslot), "OnSelectLoadSlot", why, cap) ||
        !Hook(kDsUpdate, reinterpret_cast<void*>(&H_ds), reinterpret_cast<void**>(&o_ds), "title data source Update", why, cap) ||
        !HookTmfOnce(why, cap)) {
        // A hook that is in stays harmless: g_installed is false, every detour passes through.
        Log("[title] the guest's title in the game's own menu is OFF (%s): the full-screen waiting panel is used", why);
        return false;
    }
    g_installed = true;
    Log("[title] the guest's title in the game's own menu: %u byte checks ok, hooks in (title data source / menu Update, "
        "OnNewGame / OnContinueGame / OnSelectLoadSlot); EXIT GAME untouched",
        static_cast<unsigned>(sizeof(kSites) / sizeof(kSites[0])));
    {
        const char* bad = nullptr;
        for (const Site& s : kInviteSites)
            if (!mem::CodeMatches(A(s.va), s.sig)) bad = s.name;
        g_dialog_ok = !bad;
        if (bad) Log("[title] New Game together: the automatic dialog is OFF (%s byte check failed): NEW GAME opens it when pressed", bad);
        const char* abad = CheckAutoSites();   // GitHub issue #5
        g_auto_ok = !abad;
        if (abad) Log("[title] New Game together: the start with the host's difficulty is OFF (%s byte check failed): the game's own dialog and pages", abad);
        else Log("[title] New Game together: the start with the host's difficulty is armed (%u byte checks ok, every call target checked)",
                 static_cast<unsigned>(sizeof(kAutoSites) / sizeof(kAutoSites[0])));
    }
    if (skip_logos) InstallSkip();
    else Log("[title] boot-logo skip off (guest_skip_logos=0): the logos play");
    return true;
}

bool Installed() noexcept { return g_installed; }

bool InstallObserver(bool skip_logos, char* why, std::size_t cap) noexcept {
    why[0] = 0;
    if (g_installed) return true;
    // The hook may be in already (the host's New Game watch goes in first, from coop::Install): the skip is still armed here.
    if (!HookTmfOnce(why, cap)) return false;
    if (!g_observing) {
        g_observing = true;
        Log("[title] title page watch on (the title menu's Update, observe only: hidden runs' quickstart)");
    }
    if (skip_logos) InstallSkip();
    return true;
}

bool InstallHostWatch(char* why, std::size_t cap) noexcept {
    why[0] = 0;
    if (g_host_watch) return true;
    for (const Site& s : kHostSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) {
            std::snprintf(why, cap, "this game build differs (%s byte check failed)", s.name);
            return false;
        }
    if (mem::RipTarget(A(kOpenDialog) + 0x20, 1, 5) != A(kGetUi) || mem::RipTarget(A(kUiGlobalsRead), 3, 7) != A(kUiGlobals)) {
        std::snprintf(why, cap, "this game build differs (the UI globals)");
        return false;
    }
    if (!HookTmfOnce(why, cap)) return false;
    g_host_watch = true;
    Log("[title] host: New Game watch on (%u byte checks ok; the title menu's Update reads the New Game panels, read only): the partner's "
        "title shows your progress",
        static_cast<unsigned>(sizeof(kHostSites) / sizeof(kHostSites[0])));
    return true;
}

void HostStep(int* step, int* diff) noexcept {
    // Only while the title menu updates: a page gone (the new world, another menu in front) has no step.
    const bool live = g_host_watch && link::NowMsPrecise() - g_tmf_seen_ms.load() < 2000;
    *step = live ? g_host_step.load() : 0;
    *diff = live ? g_host_diff.load() : -1;
}

double TitlePageUpMs(double now_ms) noexcept {
    const double since = g_page_since_ms.load();
    if (!(g_installed || g_observing) || since <= 0 || now_ms - g_tmf_seen_ms.load() > 500) return -1;
    return now_ms - since;
}

bool PageSeen() noexcept { return g_first_page_ms.load() > 0; }

void Set(bool want, const char* label) noexcept {
    if (!g_installed) return;
    char next[kLabelCap] = {};
    std::snprintf(next, sizeof(next), "%s", label ? label : "");
    if (want && next[0]) {
        AcquireSRWLockExclusive(&g_mx);
        std::memcpy(g_label, next, kLabelCap);
        ReleaseSRWLockExclusive(&g_mx);
    }
    const bool was = g_want.exchange(want && next[0]);
    if (want && next[0] && std::strcmp(next, g_logged_label) != 0) {
        // The transfer's percentage at most once a second in the log (the menu shows every step).
        static double last_ms = -1e18;
        const double now = link::NowMsPrecise();
        const bool progress = std::strncmp(next, "Receiving", 9) == 0 && std::strncmp(g_logged_label, "Receiving", 9) == 0;
        if (!progress || now - last_ms >= 1000) {
            last_ms = now;
            std::memcpy(g_logged_label, next, kLabelCap);
            Log("[title] label: %s", next);
        }
    }
    if (was && !(want && next[0])) {
        g_logged_label[0] = 0;
        Log("[title] the session wants the game's own title menu back (restored at its next update)");
    }
}

bool Showing(double now_ms) noexcept {
    return Want() && g_label_on.load() && now_ms - g_tmf_seen_ms.load() < 1500;
}

bool LabelMissing(double now_ms) noexcept {
    return g_installed && Want() && !g_label_on.load() && now_ms - g_tmf_seen_ms.load() < 1500;
}

unsigned Faults() noexcept { return g_faults.load(); }

void SetInvite(std::uint32_t ng_id, int diff, bool auto_key) noexcept {
    if (!g_installed || !ng_id) return g_invite.store(0);
    const std::uint64_t d = diff >= 0 && diff <= 4 ? static_cast<std::uint64_t>(diff + 1) : 0;
    g_invite.store(static_cast<std::uint64_t>(ng_id) | (d << 32) | (static_cast<std::uint64_t>(auto_key ? 1 : 0) << 40));
}
bool AutoStartOk() noexcept { return g_installed && g_auto_ok; }
unsigned TakeInviteEvents() noexcept { return g_inv_events.exchange(0); }

void Describe(char* out, std::size_t cap) noexcept {
    const double now = link::NowMsPrecise();
    const int sk = g_skip_result.load();
    std::snprintf(out, cap, "native title %s; wanted %d, label in the menu %d, menu update %.1f s ago, items hidden %u, presses ignored %u, faults %u; "
                  "boot logos %s",
                  g_installed ? "installed" : "OFF", g_want.load() ? 1 : 0, g_label_on.load() ? 1 : 0, (now - g_tmf_seen_ms.load()) / 1000.0,
                  g_hidden_count.load(), g_ignored.load(), g_faults.load(),
                  sk == 1 ? "skipped" : sk == -1 ? "skip faulted" : sk == -2 ? "not skipped" : g_skip_armed.load() ? "skip armed" : "played");
}

}  // namespace st::title_wait
