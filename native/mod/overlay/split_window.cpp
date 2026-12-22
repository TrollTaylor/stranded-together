// Split screen's window (split_window.hpp).
#include "split_window.hpp"

#include <dxgi1_2.h>

#include <atomic>
#include <cstdint>
#include <cstdio>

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
enum Ask : WPARAM { kPlace = 0, kActivation = 1, kHandOver = 2, kNotTopmost = 3 };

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
    const Rect& r = g_cfg.rect;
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
    const Rect& r = g_cfg.rect;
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
    if (logged.fetch_add(1) < 6)
        Log("[split] window: player %d at %ld,%ld %ldx%ld, client %ldx%ld%s (was %ld,%ld %ldx%ld; window DPI %u, awareness %d)%s", g_cfg.player, now.left, now.top,
            now.right - now.left, now.bottom - now.top, client.right, client.bottom, at ? "" : ": NOT where split_rect asks", was.left, was.top, was.right - was.left,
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

// ---- the control block (render thread)
void OpenBlock() noexcept {
    if (g_block || !g_cfg.control[0]) return;
    const std::string name = split::ControlName(g_cfg.control);
    HANDLE map = OpenFileMappingA(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name.c_str());
    if (!map) {
        if (!g_block_logged) Log("[split] control: the launcher's block is not there (error %lu): the start values stay until it is", GetLastError());
        g_block_logged = true;
        return;
    }
    g_block = static_cast<split::SplitBlock*>(MapViewOfFile(map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(split::SplitBlock)));
    const DWORD error = GetLastError();
    CloseHandle(map);  // the view keeps the memory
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
    else if (g_placed.load() && !Iconic(hwnd)) r.errors |= split::kErrWindow;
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

// The picture is rendered at the game's own size and Windows stretches it to the window; without that it would be cut off.
void LookAtChain(IDXGISwapChain* chain) noexcept {
    if (!chain || chain == g_chain_seen) return;
    g_chain_seen = chain;
    IDXGISwapChain1* c1 = nullptr;
    DXGI_SWAP_CHAIN_DESC1 d{};
    if (FAILED(chain->QueryInterface(IID_PPV_ARGS(&c1))) || !c1) return;
    const HRESULT hr = c1->GetDesc1(&d);
    c1->Release();
    if (FAILED(hr)) return;
    g_scaled.store(d.Scaling == DXGI_SCALING_STRETCH);
    g_scaling_known.store(true);
    Log("[split] window: the picture is %ux%u, scaling %s", d.Width, d.Height,
        d.Scaling == DXGI_SCALING_STRETCH ? "stretch (it fills the window)" : d.Scaling == DXGI_SCALING_NONE ? "NONE (it does not follow the window)" : "aspect ratio stretch");
}

}  // namespace

void Configure(const split::SplitConfig& cfg, const Parts& parts) noexcept {
    if (!cfg.player || g_on.load()) return;
    g_cfg = cfg;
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
            return false;
        case WM_MOUSEACTIVATE:
            if (!g_never.load(std::memory_order_relaxed)) return false;
            g_eaten_clicks.fetch_add(1, std::memory_order_relaxed);
            *out = MA_NOACTIVATEANDEAT;
            return true;
        default: break;
    }
    if (!g_placed.load(std::memory_order_relaxed)) return false;
    switch (msg) {
        case WM_WINDOWPOSCHANGING: {
            // The game's own handler raises every size to at least its render size and does nothing else, so it is left out here.
            auto* p = reinterpret_cast<WINDOWPOS*>(lp);
            if (!p) return false;
            const bool minimise = p->x <= -32000 && p->y <= -32000;
            if (minimise) return true;
            const Rect& r = g_cfg.rect;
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
}

}  // namespace st::overlay::splitwin
