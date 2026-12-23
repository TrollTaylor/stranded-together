// Split screen's window (split_window.hpp).
#include "split_window.hpp"

#include <dxgi1_2.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "log.hpp"
#include "overlay_input.hpp"

namespace st::overlay::splitwin {
namespace {

using split::Input;
using split::Live;
using split::Rect;

// On each split screen game's window: the player, and whether the keyboard is his. The other game finds it by this.
constexpr wchar_t kProp[] = L"StrandedTogether.Split";
constexpr std::uintptr_t kPropKeyboard = 0x100;

// What our message asks of the window's thread (wParam).
enum Ask : WPARAM { kPlace = 0, kActivation = 1, kHandOver = 2, kNotTopmost = 3, kMove = 4, kAbovePeer = 5 };

split::SplitConfig g_cfg;  // written once, before the overlay's threads
Parts g_parts;
std::atomic<bool> g_on{false};
std::atomic<HWND> g_hwnd{nullptr};
std::atomic<bool> g_never{false};    // a click must not make this window the active one
std::atomic<bool> g_placed{false};   // our style and rect were set once: from then on they are kept
std::atomic<bool> g_scaled{false}, g_scaling_known{false};
std::atomic<unsigned long> g_kept{0}, g_eaten_clicks{0}, g_handovers{0}, g_asserts{0};

SRWLOCK g_live_lock = SRWLOCK_INIT;
Live g_live;
// Where the window belongs now: split_rect, or while one screen shows a cutscene the larger place (split_rules.hpp "one screen").
SRWLOCK g_want_lock = SRWLOCK_INIT;
Rect g_want;
std::atomic<bool> g_one{false};      // one screen now
std::atomic<bool> g_covered{false};  // ... and this is player 2's window behind it
std::atomic<HWND> g_other{nullptr};  // the other player's window (its report)
std::atomic<split::SplitBlock*> g_shared{nullptr};  // g_block, for the window's thread
std::atomic<unsigned long> g_ones{0}, g_dropped_clicks{0};

// Render thread only
split::SplitBlock* g_block = nullptr;
bool g_block_logged = false, g_block_bad = false;
Live g_last_cmd;               // the launcher's last word (a debug action in between stays until the next one)
bool g_have_cmd = false;
std::uint32_t g_seq = 0;
bool g_other_keyboard = false;  // the launcher says so (that game may not be there yet); g_peer is the window that says it itself
HANDLE g_launcher = nullptr;
std::uint32_t g_launcher_pid = 0;
HWND g_peer = nullptr;
ULONGLONG g_next_cmd = 0, g_next_report = 0, g_next_slow = 0, g_next_place = 0;
int g_place_tries = 0;
IDXGISwapChain* g_chain_seen = nullptr;
split::OneState g_one_state;     // player 1's game
ULONGLONG g_moved_at = 0, g_next_above = 0;
std::uint32_t g_word_own = 0, g_word_other = 0;

Rect Want() noexcept {
    AcquireSRWLockShared(&g_want_lock);
    const Rect r = g_want;
    ReleaseSRWLockShared(&g_want_lock);
    return r;
}
UINT Message() noexcept {
    static const UINT msg = RegisterWindowMessageW(L"StrandedTogether.SplitPlace");
    return msg;
}
bool Ask_(WPARAM what) noexcept {
    const HWND hwnd = g_hwnd.load();
    return hwnd && Message() && PostMessageW(hwnd, Message(), what, 0);
}

bool Iconic(HWND hwnd) noexcept { return IsIconic(hwnd) != FALSE; }
bool AtPlace(HWND hwnd, RECT* now) noexcept {
    const Rect r = Want();
    return GetWindowRect(hwnd, now) && now->left == r.x && now->top == r.y && now->right - now->left == r.w && now->bottom - now->top == r.h &&
           (GetWindowLongPtrW(hwnd, GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME)) == 0;
}

DWORD StyleFor(DWORD now) noexcept {
    return (now & static_cast<DWORD>(WS_DISABLED | WS_MINIMIZE | WS_MINIMIZEBOX | WS_VISIBLE)) | static_cast<DWORD>(WS_POPUP | WS_CLIPSIBLINGS);
}
DWORD ExStyleFor(DWORD now) noexcept {
    now &= ~static_cast<DWORD>(WS_EX_NOACTIVATE | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME);
    return g_never.load(std::memory_order_relaxed) ? now | static_cast<DWORD>(WS_EX_NOACTIVATE) : now;
}
void SetProp_(HWND hwnd) noexcept {
    const std::uintptr_t v = static_cast<std::uintptr_t>(g_cfg.player) | (CurrentLive().input == Input::kbm ? kPropKeyboard : 0);
    SetPropW(hwnd, kProp, reinterpret_cast<HANDLE>(v));
}

// Window thread.
void PlaceNow(HWND hwnd) noexcept {
    const Rect r = Want();
    const DPI_AWARENESS_CONTEXT before = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE)), ex = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
    RECT was{}, now{};
    GetWindowRect(hwnd, &was);
    g_placed.store(true);
    if (Iconic(hwnd)) ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    SetWindowLongPtrW(hwnd, GWL_STYLE, static_cast<LONG_PTR>(StyleFor(style)));
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, static_cast<LONG_PTR>(ExStyleFor(ex)));
    SetProp_(hwnd);
    const BOOL ok = SetWindowPos(hwnd, nullptr, r.x, r.y, r.w, r.h, SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW);
    const DWORD error = ok ? 0 : GetLastError();
    const bool at = AtPlace(hwnd, &now);
    RECT client{};
    GetClientRect(hwnd, &client);
    static std::atomic<unsigned> logged{0};
    static Rect logged_for;  // this thread's: a new place is always worth a line, the same one again a few times
    const bool other_place = !(logged_for == r);
    logged_for = r;
    if (logged.fetch_add(1) < 6 || other_place)
        Log("[split] window: player %d at %ld,%ld %ldx%ld, client %ldx%ld%s (was %ld,%ld %ldx%ld; window DPI %u, awareness %d)%s", g_cfg.player, now.left, now.top,
            now.right - now.left, now.bottom - now.top, client.right, client.bottom, at ? "" : ": NOT where it belongs (NOT where split_rect asks)", was.left, was.top, was.right - was.left,
            was.bottom - was.top, GetDpiForWindow(hwnd), static_cast<int>(GetAwarenessFromDpiAwarenessContext(GetWindowDpiAwarenessContext(hwnd))),
            ok ? "" : ", SetWindowPos failed");
    if (!ok) Log("[split] window: SetWindowPos error %lu", error);
    if (before) SetThreadDpiAwarenessContext(before);
}

// The other split screen game's window that has the keyboard, on this desktop.
HWND FindKeyboardWindow() noexcept {
    HWND found = nullptr;
    EnumWindows([](HWND w, LPARAM lp) -> BOOL {
        const auto v = reinterpret_cast<std::uintptr_t>(GetPropW(w, kProp));
        if (!(v & kPropKeyboard) || !IsWindowVisible(w)) return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (pid == GetCurrentProcessId()) return TRUE;
        *reinterpret_cast<HWND*>(lp) = w;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}
bool AnySplitWindowInFront() noexcept {
    const HWND fg = input::RealForegroundWindow();
    return fg && GetPropW(fg, kProp) != nullptr;
}

// Window thread: this window opened in front and took the keyboard from the player who plays with it. Only the program in front may
// give the front away, and that is us.
void HandOver() noexcept {
    const HWND own = g_hwnd.load(), peer = FindKeyboardWindow();
    if (!own || !peer || !g_never.load() || input::RealForegroundWindow() != own) return;
    const BOOL ok = SetForegroundWindow(peer);
    if (g_handovers.fetch_add(1) < 10) Log("[split] window: the keyboard goes back to the other player's window%s", ok ? "" : " (Windows refused)");
}

void Reactivation() noexcept {
    const bool never = split::NeverActivate(CurrentLive().input, g_other_keyboard || g_peer != nullptr);
    if (g_never.exchange(never) == never) return;
    Log("[split] window: %s", never ? "a click does not make this window the active one (the keyboard is the other player's)" : "a plain window: a click makes it the active one");
    Ask_(kActivation);
}

// ---- the order of the two windows (one screen)
bool Topmost(HWND w) noexcept { return (GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; }
bool IsAbove(HWND a, HWND b) noexcept {
    HWND w = b;
    for (int i = 0; i < 2000 && w; ++i) {
        w = GetWindow(w, GW_HWNDPREV);
        if (w == a) return true;
    }
    return false;
}
// Window thread: this window right above the other player's, and no higher: when another program is in front, both stay behind it.
void AbovePeer(HWND hwnd) noexcept {
    const HWND other = g_other.load();
    if (!other || !IsWindow(other) || !IsAbove(other, hwnd)) return;
    const HWND before = GetWindow(other, GW_HWNDPREV);
    const HWND after = Topmost(other) && !Topmost(hwnd) ? HWND_TOPMOST : before && Topmost(before) == Topmost(other) ? before : HWND_TOP;
    SetWindowPos(hwnd, after, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

// ---- the control block (render thread)
// Hidden runs have no launcher: player 1's game makes the block with the scenario's own values, so what the games say to each other
// through it runs there too. Never outside a hidden run.
HANDLE CreateForHiddenRun(const std::string& name) noexcept {
    if (!input::Automation() || g_cfg.player != 1) return nullptr;
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(split::SplitBlock), name.c_str());
    if (!map || GetLastError() == ERROR_ALREADY_EXISTS) return map;
    if (auto* b = static_cast<split::SplitBlock*>(MapViewOfFile(map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(split::SplitBlock)))) {
        // Player 2: a controller, and player 1's volume (player 1 does not know her keys: a scenario with split_control uses these).
        Live two;
        two.input = Input::pad;
        two.pad.kind = split::PadKind::xinput;
        two.pad.index = g_cfg.pad.kind == split::PadKind::xinput && g_cfg.pad.index == 0 ? 1 : 0;
        two.volume = g_cfg.volume;
        const split::SplitPlayerCmd cmd[2] = {split::ToCmd(CurrentLive()), split::ToCmd(two)};
        split::InitBlock(b, GetCurrentProcessId(), 2, nullptr, cmd);
        UnmapViewOfFile(b);
        Log("[split] control: hidden run: this game made the control block itself");
    }
    return map;
}
void OpenBlock() noexcept {
    if (g_block || !g_cfg.control[0]) return;
    const std::string name = split::ControlName(g_cfg.control);
    HANDLE map = OpenFileMappingA(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name.c_str());
    bool made = false;
    if (!map) map = CreateForHiddenRun(name), made = map != nullptr;
    if (!map) {
        if (!g_block_logged) Log("[split] control: the launcher's block is not there (error %lu): the start values stay until it is", GetLastError());
        g_block_logged = true;
        return;
    }
    g_block = static_cast<split::SplitBlock*>(MapViewOfFile(map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(split::SplitBlock)));
    const DWORD error = GetLastError();
    if (!made) CloseHandle(map);  // the view keeps the memory (a block of our own needs the handle: its name goes with it)
    g_shared.store(g_block);
    if (g_block) Log("[split] control: connected to the launcher (player %d)", g_cfg.player);
    else if (!g_block_logged) Log("[split] control: the launcher's block could not be opened (error %lu): the start values stay", error);
    g_block_logged = true;
}

void PollCommands() noexcept {
    if (!g_block) return;
    split::SplitPlayerCmd cmd[split::kSplitSlots];
    std::uint32_t players = 0, seq = 0;
    const split::ReadCmds r = split::ReadAllCmds(g_block, cmd, &players, &seq);
    if (r == split::ReadCmds::busy) return;
    if (r == split::ReadCmds::invalid || static_cast<std::uint32_t>(g_cfg.player) > players) {
        if (!g_block_bad) Log("[split] control: the launcher's block says something no game should follow: ignored");
        g_block_bad = true;
        return;
    }
    g_block_bad = false;
    if (g_have_cmd && seq == g_seq) return;
    g_seq = seq;
    bool other = false;
    for (std::uint32_t i = 0; i < players; ++i)
        if (static_cast<int>(i) + 1 != g_cfg.player && cmd[i].input == 0) other = true;
    g_other_keyboard = other;
    const Live live = split::FromCmd(cmd[g_cfg.player - 1]);
    if (!g_have_cmd || !(live == g_last_cmd)) ApplyLive(live, "the launcher");
    g_last_cmd = live;
    g_have_cmd = true;
    Reactivation();
}

void Report(HWND hwnd) noexcept {
    if (!g_block) return;
    split::SplitReport r{};
    RECT now{};
    const bool at = AtPlace(hwnd, &now);
    r.pid = GetCurrentProcessId();
    r.hwnd = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(hwnd));
    r.beat_ms = GetTickCount();
    if (at) r.state |= split::kRepPlaced;
    else if (g_placed.load() && !Iconic(hwnd) && GetTickCount64() - g_moved_at > 1000) r.errors |= split::kErrWindow;
    if (g_scaling_known.load()) {
        if (g_scaled.load()) r.state |= split::kRepStretch;
        else r.errors |= split::kErrScaling;
    }
    r.rect[0] = now.left, r.rect[1] = now.top, r.rect[2] = now.right - now.left, r.rect[3] = now.bottom - now.top;
    if (g_parts.report) g_parts.report(&r);
    split::WriteReport(g_block, g_cfg.player, r);
}

// The launcher keeps both games above the other windows while one of them is in front, and takes that back. One that crashed cannot.
void WatchLauncher(HWND hwnd) noexcept {
    if (!g_block) return;
    const std::uint32_t pid = *const_cast<const volatile std::uint32_t*>(&g_block->launcher_pid);
    if (pid != g_launcher_pid) {
        if (g_launcher) CloseHandle(g_launcher);
        g_launcher = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
        g_launcher_pid = pid;
    }
    const bool alive = g_launcher && WaitForSingleObject(g_launcher, 0) == WAIT_TIMEOUT;
    if (alive || !(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) || AnySplitWindowInFront()) return;
    Ask_(kNotTopmost);
}

bool ChainDesc(IDXGISwapChain* chain, DXGI_SWAP_CHAIN_DESC1* d) noexcept {
    IDXGISwapChain1* c1 = nullptr;
    if (!chain || FAILED(chain->QueryInterface(IID_PPV_ARGS(&c1))) || !c1) return false;
    const HRESULT hr = c1->GetDesc1(d);
    c1->Release();
    return SUCCEEDED(hr);
}
// The picture is rendered at the game's own size and Windows stretches it to the window; without that it would be cut off.
void LookAtChain(IDXGISwapChain* chain) noexcept {
    if (!chain || chain == g_chain_seen) return;
    g_chain_seen = chain;
    DXGI_SWAP_CHAIN_DESC1 d{};
    if (!ChainDesc(chain, &d)) return;
    g_scaled.store(d.Scaling == DXGI_SCALING_STRETCH);
    g_scaling_known.store(true);
    Log("[split] window: the picture is %ux%u, scaling %s", d.Width, d.Height,
        d.Scaling == DXGI_SCALING_STRETCH ? "stretch (it fills the window)" : d.Scaling == DXGI_SCALING_NONE ? "NONE (it does not follow the window)" : "aspect ratio stretch");
}

// ---- one screen (render thread; split_rules.hpp "one screen")
void GoTo(const Rect& r) noexcept {
    if (Want() == r) return;
    AcquireSRWLockExclusive(&g_want_lock);
    g_want = r;
    ReleaseSRWLockExclusive(&g_want_lock);
    g_moved_at = GetTickCount64();
    g_place_tries = 0;
    Ask_(kMove);
}
HMONITOR MonitorOf(const Rect& r) noexcept {
    const RECT w{r.x, r.y, r.x + r.w, r.y + r.h};
    return MonitorFromRect(&w, MONITOR_DEFAULTTONEAREST);
}
void SetOne(bool on, const char* why, const split::SplitReport& peer, IDXGISwapChain* chain) noexcept {
    const bool first = g_cfg.player == 1;
    g_one.store(on);
    if (!on) {
        g_covered.store(false);
        if (!first) {
            // Her half again: right above his window, which may still be large (a game that hangs cannot move it).
            Ask_(kAbovePeer);
            if (g_parts.cover) g_parts.cover(false);
        }
        GoTo(g_cfg.rect);
        const Rect& r = g_cfg.rect;
        Log("[split] one screen: off (%s): player %d back at %d,%d %dx%d; words 0x%X 0x%X", why, g_cfg.player, r.x, r.y, r.w, r.h, g_word_own, g_word_other);
        return;
    }
    g_ones.fetch_add(1);
    // Two monitors: each game fills its own, and only the sound is doubled.
    const HMONITOR monitor = MonitorOf(g_cfg.rect);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    DXGI_SWAP_CHAIN_DESC1 d{};
    const bool together = monitor == MonitorOf({peer.rect[0], peer.rect[1], peer.rect[2], peer.rect[3]}) && GetMonitorInfoW(monitor, &mi) && ChainDesc(chain, &d);
    Rect place = g_cfg.rect;
    if (together) {
        const RECT& m = mi.rcMonitor;
        const Rect full = split::OneRect(g_cfg.rect, {m.left, m.top, m.right - m.left, m.bottom - m.top}, {static_cast<int>(d.Width), static_cast<int>(d.Height)});
        place = first ? full : split::UnderRect(g_cfg.rect, full);
        if (!first) g_covered.store(true);
    }
    GoTo(place);
    if (first && together) Ask_(kAbovePeer);
    if (!first && g_parts.cover) g_parts.cover(true);
    Log("[split] one screen: on (%s): player %d %s %d,%d %dx%d%s; words 0x%X 0x%X", why, g_cfg.player,
        !together ? "keeps his own monitor at" : first ? "fills" : "is behind it at", place.x, place.y, place.w, place.h, first ? "" : ", silent", g_word_own, g_word_other);
}
void OneTick(HWND hwnd, IDXGISwapChain* chain) noexcept {
    if (!g_block || g_cfg.player > 2 || !g_parts.scene) return;
    const split::OneTimes times;
    const int other = 3 - g_cfg.player;
    split::SplitReport peer{};
    const bool block = split::BlockOk(g_block) && g_block->players == 2;
    const bool there = block && split::ReadReport(g_block, other, &peer);
    const HWND window = there ? reinterpret_cast<HWND>(static_cast<std::uintptr_t>(peer.hwnd)) : nullptr;
    // A program that ended takes its window with it: no need to wait for its report to grow old. (The two clocks are one; a report
    // written after we asked for the time is not an old one.)
    const bool fresh = window && IsWindow(window) && static_cast<std::int32_t>(GetTickCount() - peer.beat_ms) <= static_cast<std::int32_t>(times.stale);
    g_other.store(window);
    const std::uint32_t word = g_parts.scene() & ~split::kSceneOne, theirs = block ? split::ReadScene(g_block, other) : 0;
    g_word_own = word, g_word_other = theirs;
    if (g_cfg.player == 1) {
        split::OneIn in;
        in.now = GetTickCount64();
        in.block = block, in.peer = fresh, in.p1 = word, in.p2 = theirs;
        const bool changed = split::OneStep(&g_one_state, in, times);
        split::WriteScene(g_block, 1, word | (g_one_state.on ? split::kSceneOne : 0u));
        if (changed) SetOne(g_one_state.on, g_one_state.why, peer, chain);
    } else {
        split::WriteScene(g_block, g_cfg.player, word);
        const bool on = fresh && (theirs & split::kSceneOne) != 0;
        if (on != g_one.load())
            SetOne(on, on ? "player 1's game says so" : !block ? "the control block is gone" : !fresh ? "player 1's game is gone or does not answer" : "player 1's game says so", peer, chain);
    }
    // The launcher puts player 2's window above player 1's whenever one of the games comes to the front.
    if (g_cfg.player != 1 || !g_one.load() || Want() == g_cfg.rect) return;
    const ULONGLONG now = GetTickCount64();
    if (now < g_next_above) return;
    g_next_above = now + 100;
    if (window && IsAbove(window, hwnd)) Ask_(kAbovePeer);
}

// Window thread: a mouse button pressed or a wheel turned, which player 2's covered window must not hand to its game (nobody sees what
// it would hit). Releases, the keyboard and the controllers pass: they pause and skip as ever.
bool ClickMessage(UINT msg, LPARAM lp) noexcept {
    switch (msg) {
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN:
        case WM_LBUTTONDBLCLK: case WM_RBUTTONDBLCLK: case WM_MBUTTONDBLCLK: case WM_XBUTTONDBLCLK:
        case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: return true;
        case WM_INPUT: {
            RAWINPUT ri;
            UINT size = sizeof(ri);
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) return false;
            constexpr USHORT kPress = RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_DOWN | RI_MOUSE_MIDDLE_BUTTON_DOWN | RI_MOUSE_BUTTON_4_DOWN | RI_MOUSE_BUTTON_5_DOWN |
                                      RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL;
            return ri.header.dwType == RIM_TYPEMOUSE && (ri.data.mouse.usButtonFlags & kPress) != 0;
        }
        default: return false;
    }
}

}  // namespace

bool Covered() noexcept { return g_covered.load(std::memory_order_relaxed); }

void Configure(const split::SplitConfig& cfg, const Parts& parts) noexcept {
    if (!cfg.player || g_on.load()) return;
    g_cfg = cfg;
    g_want = cfg.rect;
    g_parts = parts;
    g_live.input = cfg.input;
    g_live.pad = cfg.pad;
    g_live.volume = cfg.volume;
    g_on.store(true);
}
bool Active() noexcept { return g_on.load(std::memory_order_relaxed); }

Live CurrentLive() noexcept {
    AcquireSRWLockShared(&g_live_lock);
    const Live l = g_live;
    ReleaseSRWLockShared(&g_live_lock);
    return l;
}

void ApplyLive(const Live& live, const char* who) noexcept {
    if (!Active()) return;
    AcquireSRWLockExclusive(&g_live_lock);
    const Live before = g_live;
    g_live = live;
    ReleaseSRWLockExclusive(&g_live_lock);
    if (before == live) return;
    Log("[split] control: %s: input %s, controller %s, volume %d%%%s", who, split::InputName(live.input), split::PadName(live.pad).c_str(), live.volume, live.mute ? ", muted" : "");
    if (!(before.pad == live.pad) && g_parts.assign) g_parts.assign(live.pad);
    if (before.input != live.input) {
        // As at the start (dllmain): the keyboard player's game takes no pad, the others' take no keyboard and leave the cursor alone.
        input::SetLocalMode(live.input == Input::pad ? input::LocalMode::guest : input::LocalMode::host);
        Ask_(kActivation);
    }
    if ((before.volume != live.volume || before.mute != live.mute) && g_parts.volume) g_parts.volume(live.volume, live.mute);
}

void Attach(HWND hwnd) noexcept {
    if (!Active() || !hwnd) return;
    g_hwnd.store(hwnd);
    if (!Ask_(kPlace)) Log("[split] window: could not ask the game window to move (error %lu)", GetLastError());
}

bool OnMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT* out) noexcept {
    if (!Active()) return false;
    *out = 0;
    if (msg != 0 && msg == Message()) {
        if (wp == kPlace) PlaceNow(hwnd);
        else if (wp == kMove) {
            if (!Iconic(hwnd)) PlaceNow(hwnd);  // one that a player minimised stays so; WM_WINDOWPOSCHANGING gives it the place later
        } else if (wp == kAbovePeer) AbovePeer(hwnd);
        else if (wp == kActivation) {
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, static_cast<LONG_PTR>(ExStyleFor(static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE)))));
            SetProp_(hwnd);
        } else if (wp == kHandOver) HandOver();
        else if (wp == kNotTopmost) {
            Log("[split] window: the launcher is gone: this window no longer stays above the others");
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        return true;
    }
    switch (msg) {
        case WM_NCDESTROY:
            RemovePropW(hwnd, kProp);
            g_hwnd.store(nullptr);
            if (split::SplitBlock* const b = g_shared.load()) split::WriteScene(b, g_cfg.player, 0);  // the other game has its half back at once
            return false;
        case WM_MOUSEACTIVATE:
            if (!g_never.load(std::memory_order_relaxed)) return false;
            g_eaten_clicks.fetch_add(1, std::memory_order_relaxed);
            *out = MA_NOACTIVATEANDEAT;
            return true;
        default: break;
    }
    if (g_covered.load(std::memory_order_relaxed) && ClickMessage(msg, lp)) {
        g_dropped_clicks.fetch_add(1, std::memory_order_relaxed);
        *out = DefWindowProcW(hwnd, msg, wp, lp);  // it also frees a raw input packet
        return true;
    }
    if (!g_placed.load(std::memory_order_relaxed)) return false;
    switch (msg) {
        case WM_WINDOWPOSCHANGING: {
            // The game's own handler raises every size to at least its render size and does nothing else, so it is left out here.
            auto* p = reinterpret_cast<WINDOWPOS*>(lp);
            if (!p) return false;
            const bool minimise = p->x <= -32000 && p->y <= -32000;
            if (minimise) return true;
            const Rect r = Want();
            const bool other = (!(p->flags & SWP_NOMOVE) && (p->x != r.x || p->y != r.y)) || (!(p->flags & SWP_NOSIZE) && (p->cx != r.w || p->cy != r.h));
            if (!(p->flags & SWP_NOMOVE)) p->x = r.x, p->y = r.y;
            if (!(p->flags & SWP_NOSIZE)) p->cx = r.w, p->cy = r.h;
            if (other && g_kept.fetch_add(1, std::memory_order_relaxed) < 4) Log("[split] window: kept at %d,%d %dx%d (the game or Windows asked for another place)", r.x, r.y, r.w, r.h);
            return true;
        }
        case WM_STYLECHANGING: {
            auto* s = reinterpret_cast<STYLESTRUCT*>(lp);
            if (!s) return false;
            if (wp == static_cast<WPARAM>(GWL_STYLE)) s->styleNew = StyleFor(s->styleNew);
            else if (wp == static_cast<WPARAM>(GWL_EXSTYLE)) s->styleNew = ExStyleFor(s->styleNew);
            return true;
        }
        case WM_SYSCOMMAND:
            return (wp & 0xFFF0) == SC_MAXIMIZE || (wp & 0xFFF0) == SC_MOVE || (wp & 0xFFF0) == SC_SIZE;  // it has one place
        case WM_DPICHANGED: return true;  // Windows' idea of a better size
        default: return false;
    }
}

void Tick(IDXGISwapChain* chain) noexcept {
    if (!Active()) return;
    const HWND hwnd = g_hwnd.load();
    if (!hwnd) return;
    LookAtChain(chain);
    const ULONGLONG now = GetTickCount64();
    if (now >= g_next_cmd) {
        g_next_cmd = now + 100;
        PollCommands();
        // The game reads its pad only while it takes itself for the active program, and it knows that from one message, which may have
        // come before this window was ours.
        if (g_parts.app_active && g_parts.app_active() == 0) {
            static ULONGLONG next = 0;
            if (now >= next && input::AssertActive()) {
                next = now + 1000;
                if (g_asserts.fetch_add(1) < 6) Log("[split] window: the game did not take itself for the active program: told again (its controller waits for that)");
            }
        }
    }
    if (now >= g_next_report) {
        g_next_report = now + 250;
        Report(hwnd);
    }
    OneTick(hwnd, chain);
    if (now < g_next_slow) return;
    g_next_slow = now + 1000;
    OpenBlock();
    const HWND peer = FindKeyboardWindow();
    if (peer != g_peer) {
        g_peer = peer;
        if (peer) Log("[split] window: the other player's window %p has the keyboard", static_cast<void*>(peer));
    }
    Reactivation();
    WatchLauncher(hwnd);
    if (g_never.load() && peer && input::RealForegroundWindow() == hwnd) Ask_(kHandOver);
    RECT rect{};
    if (g_placed.load() && !Iconic(hwnd) && !AtPlace(hwnd, &rect) && now >= g_next_place && g_place_tries < 20) {
        g_next_place = now + 2000;
        ++g_place_tries;
        Ask_(kPlace);
    }
}

void Describe(char* out, std::size_t cap) noexcept {
    const HWND hwnd = g_hwnd.load();
    RECT r{};
    const bool at = hwnd && AtPlace(hwnd, &r);
    std::snprintf(out, cap, "window %ld,%ld %ldx%ld %s, scaling %s, %s, active %d, kept %lu, clicks eaten %lu, keyboard given back %lu", r.left, r.top, r.right - r.left,
                  r.bottom - r.top, at ? "in place" : "NOT in place", !g_scaling_known.load() ? "not known" : g_scaled.load() ? "stretch" : "NONE",
                  g_never.load() ? "never the active one" : "plain", g_parts.app_active ? g_parts.app_active() : -1, g_kept.load(), g_eaten_clicks.load(), g_handovers.load());
    const std::size_t n = std::strlen(out);
    std::snprintf(out + n, cap - n, "; one screen %s (%lu times, words 0x%X 0x%X, clicks dropped %lu)",
                  !g_one.load() ? "off" : g_covered.load() ? "on, behind it" : g_cfg.player == 1 && !(Want() == g_cfg.rect) ? "on, in front" : "on, own monitor", g_ones.load(), g_word_own,
                  g_word_other, g_dropped_clicks.load());
}

}  // namespace st::overlay::splitwin
