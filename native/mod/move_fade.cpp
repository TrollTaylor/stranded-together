// GitHub issue #27: the game's own screen fade over an automatic move. See move_fade.hpp.
#include "move_fade.hpp"

#include <windows.h>

#include <cstdint>
#include <cstdio>

#include "automation.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_source.hpp"

namespace st::movefade {
namespace {
namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- game addresses (ds.exe DC; Ghidra, 2026-12-09)
// The DSUI node graph bindings' registration 0x143014830 pairs each binding name with its function: "FadeOutScreen" (0x143E419C0,
// class DSUINodeGraphBindings_sF) -> 0x1430549A0 (its LEA at 0x143015418), "FadeInScreen" (0x143E41978) -> 0x143054950
// (0x143015445). Both: (u8 color, u8 time, float custom) -> the fade object 0x143012450() = [0x147C00128] +0x3E8 (the getter
// asserts through 0x141A1B520 when the global is null, so the global is read here first and never left to the getter), then
// a jmp (0x142FFF250 / 0x142FFF0C0) to 0x142FFF260 (out: only when no fade is up; +0x10 color, +0x11 time, +0x14 custom; the
// HUD's hide bit 1) / 0x142FFF0F0 (in: only while one is up; the hide bit cleared). Both first look the UI layer 0 up in the
// list [0x147BC7568] (+0x40 entries, +0x38 count, entry +0x88 its id; 0x1423C60B0 dereferences the list unchecked) and need
// its +0xD0: that walk is made here first with mem::Read (an AV even under __try fires DS's own crash reporter).
// The state 0x142FFFCC0(obj): 0 none, 1 fading out, 2 out (black), 3 fading in
// (CheckDSUIFadeState 0x1430553E0 maps it to its four outputs). Enum values from their reflection tables 0x143E2E720 (Black,
// White, Auto) and 0x143E2E7A0 (Short, Middle, Long, SuperLong, Immediately, Custom).
constexpr std::uintptr_t kFadeOut = 0x1430549A0, kFadeIn = 0x143054950, kFadeObjGet = 0x143012450, kFadeState = 0x142FFFCC0;
constexpr std::uintptr_t kUiGlobal = 0x147C00128, kUiFadeObj = 0x3E8;
constexpr std::uintptr_t kLayers = 0x147BC7568, kLayerFind = 0x1423C60B0, kOutBody = 0x142FFF260, kInBody = 0x142FFF0F0;
constexpr std::uint8_t kBlack = 0, kTimeMiddle = 1, kTimeImmediately = 4;
constexpr double kHoldMs = 700;     // black this long after the move (the new place streams its first frames), then the fade in
constexpr double kWatchMs = 4000;   // a test cover's states are logged this long
constexpr double kGiveUpMs = 10000; // the fade in waits this long at most for the UI layer it draws on

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kFadeOut, "48 89 5C 24 20 57 48 83 EC 30 C5 F8 29 74 24 20 0F B6 FA C5 F8 28 F2 0F B6 D9 E8 ?? ?? ?? ?? C5 F8 28 DE 44 0F B6 C7 0F B6 D3 48 8B C8 "
               "48 8B 5C 24 58 C5 F8 28 74 24 20 48 83 C4 30 5F E9", "FadeOutScreen 0x1430549A0 (u8 color, u8 time, float)"},
    {kFadeIn, "48 89 5C 24 20 57 48 83 EC 30 C5 F8 29 74 24 20 0F B6 FA C5 F8 28 F2 0F B6 D9 E8 ?? ?? ?? ?? C5 F8 28 DE 44 0F B6 C7 0F B6 D3 48 8B C8 "
              "48 8B 5C 24 58 C5 F8 28 74 24 20 48 83 C4 30 5F E9", "FadeInScreen 0x143054950 (u8 color, u8 time, float)"},
    {kFadeObjGet, "48 81 EC E8 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 D0 00 00 00 48 8B 05 ?? ?? ?? ?? 48 85 C0 75 1F", "the fade object's getter 0x143012450"},
    {0x143012494, "48 8B 80 E8 03 00 00", "the fade object at the UI global's +0x3E8 (0x143012494)"},
    {kFadeState, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 0F B6 41 12 48 8B F9 3C 01 0F 85", "the fade state 0x142FFFCC0"},
    {kOutBody, "40 53 55 41 56 48 83 EC 30 0F B6 EA C5 F8 29 74 24 20 48 8B D9 33 D2 48 8B 0D ?? ?? ?? ?? 45 0F B6 F0 C5 F8 28 F3 E8 ?? ?? ?? ?? "
               "48 85 C0 0F 84 ?? ?? ?? ?? 48 89 74 24 58 48 8B B0 D0 00 00 00", "the fade out 0x142FFF260 (the layer 0 lookup, its +0xD0)"},
    {kInBody, "40 53 55 41 56 48 83 EC 30 0F B6 EA C5 F8 29 74 24 20 48 8B D9 33 D2 48 8B 0D ?? ?? ?? ?? 45 0F B6 F0 C5 F8 28 F3 E8 ?? ?? ?? ?? "
              "48 85 C0 0F 84 ?? ?? ?? ?? 48 89 74 24 58 48 8B B0 D0 00 00 00", "the fade in 0x142FFF0F0 (the layer 0 lookup, its +0xD0)"},
    {kLayerFind, "48 8B 41 40 48 63 49 38 4C 8D 04 C8 49 3B C0 74 14 48 8B 08 39 91 88 00 00 00", "the UI layer lookup 0x1423C60B0 (+0x40, +0x38, +0x88)"},
};
// clang-format on
struct Rip {
    std::uintptr_t insn;
    unsigned rel_off, len;
    std::uintptr_t want;
    const char* name;
};
constexpr Rip kRips[] = {
    {0x143015418, 3, 7, kFadeOut, "the bindings' registration names FadeOutScreen's function 0x1430549A0"},
    {0x143015439, 3, 7, 0x143E419C0, "... with the name FadeOutScreen (0x143E419C0)"},
    {0x143015445, 3, 7, kFadeIn, "the bindings' registration names FadeInScreen's function 0x143054950"},
    {0x143015466, 3, 7, 0x143E41978, "... with the name FadeInScreen (0x143E41978)"},
    {kFadeOut + 0x1A, 1, 5, kFadeObjGet, "FadeOutScreen gets the fade object by 0x143012450"},
    {kFadeIn + 0x1A, 1, 5, kFadeObjGet, "FadeInScreen gets the fade object by 0x143012450"},
    {0x143012469, 3, 7, kUiGlobal, "the getter reads the UI global 0x147C00128"},
    {kFadeOut + 0x3D, 1, 5, 0x142FFF250, "FadeOutScreen jumps to 0x142FFF250"},
    {0x142FFF250, 1, 5, kOutBody, "... which jumps to the fade out 0x142FFF260"},
    {kFadeIn + 0x3D, 1, 5, 0x142FFF0C0, "FadeInScreen jumps to 0x142FFF0C0"},
    {0x142FFF0C0, 1, 5, kInBody, "... which jumps to the fade in 0x142FFF0F0"},
    {kOutBody + 0x17, 3, 7, kLayers, "the fade out reads the UI layer list 0x147BC7568"},
    {kOutBody + 0x26, 1, 5, kLayerFind, "the fade out calls the layer lookup 0x1423C60B0"},
    {kInBody + 0x17, 3, 7, kLayers, "the fade in reads the UI layer list 0x147BC7568"},
    {kInBody + 0x26, 1, 5, kLayerFind, "the fade in calls the layer lookup 0x1423C60B0"},
};

bool g_key = false, g_dev = false, g_checked = false, g_ok = false;
struct CoverState {
    bool on = false;          // our fade out was made and is not faded in yet
    double out_ms = 0, in_at = 0;
    const char* why = "";
    bool test = false;        // the debug action's: its states are logged
    double watch_until = 0;
    int last_state = -2;
    unsigned n = 0;
} g_c;

bool CheckOnce() noexcept {
    if (g_checked) return g_ok;
    g_checked = true;
    int ok = 0, total = 0;
    for (const Site& s : kSites) {
        ++total;
        if (mem::CodeMatches(A(s.va), s.sig)) ++ok;
        else Log("[move] fade: byte check FAILED: %s", s.name);
    }
    for (const Rip& r : kRips) {
        ++total;
        if (mem::RipTarget(A(r.insn), r.rel_off, r.len) == A(r.want)) ++ok;
        else Log("[move] fade: byte check FAILED: %s (0x%llX)", r.name, static_cast<unsigned long long>(r.insn));
    }
    g_ok = ok == total;
    Log("[move] fade: %d/%d byte checks ok%s", ok, total, g_ok ? "" : ": the fade is OFF for this session (the moves go on without it)");
    return g_ok;
}

// The UI's fade object (0: not up; read with mem::Read only, the getter is never left to assert), and the UI layer 0 with its
// +0xD0 the fade calls need (the layer list walked as 0x1423C60B0 does, with mem::Read: false when any of it is not up).
std::uintptr_t FadeObj() noexcept {
    std::uintptr_t ui = 0, obj = 0;
    if (!mem::Read(A(kUiGlobal), &ui, sizeof(ui)) || !ui) return 0;
    if (!mem::Read(ui + kUiFadeObj, &obj, sizeof(obj))) return 0;
    return obj;
}
bool LayerUp() noexcept {
    std::uintptr_t list = 0, arr = 0;
    std::int32_t n = 0;
    if (!mem::Read(A(kLayers), &list, sizeof(list)) || !list) return false;
    if (!mem::Read(list + 0x40, &arr, sizeof(arr)) || !mem::Read(list + 0x38, &n, sizeof(n)) || !arr || n <= 0 || n > 256) return false;
    for (std::int32_t i = 0; i < n; ++i) {
        std::uintptr_t e = 0, d0 = 0;
        std::int32_t id = -1;
        if (!mem::Read(arr + 8ull * i, &e, sizeof(e)) || !e || !mem::Read(e + 0x88, &id, sizeof(id))) return false;
        if (id != 0) continue;
        return mem::Read(e + 0xD0, &d0, sizeof(d0)) && d0 != 0;
    }
    return false;
}
// The game's fade-state get reads the object's +0x12 / +0x1C and takes its +0x28 lock: the object is read with mem::Read first
// (review fix: BlackTick asks 4 times a second in every state; a stale slot never reaches the game's get): -1 when unreadable.
int CallState(std::uintptr_t obj) noexcept {
    std::uint8_t probe[0x30];
    if (!obj || !mem::Read(obj, probe, sizeof(probe))) return -1;
    __try {
        return reinterpret_cast<std::uint8_t (*)(std::uintptr_t)>(A(kFadeState))(obj);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
bool CallFade(std::uintptr_t fn, std::uint8_t color, std::uint8_t time) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uint8_t, std::uint8_t, float)>(A(fn))(color, time, 0.0f);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
const char* StateName(int s) noexcept {
    switch (s) {
        case 0: return "none";
        case 1: return "fading out";
        case 2: return "black";
        case 3: return "fading in";
    }
    return "unreadable";
}

bool CoverNow(const char* why, bool test, char* msg, std::size_t cap) noexcept {
    const double now = link::NowMsPrecise();
    if (!CheckOnce()) return std::snprintf(msg, cap, "a byte check failed"), false;
    if (g_c.on) {  // a cover that runs is extended, not stacked
        g_c.in_at = now + kHoldMs;
        return std::snprintf(msg, cap, "the cover of %s goes on (%s)", g_c.why, why), true;
    }
    const std::uintptr_t obj = FadeObj();
    if (!obj) return std::snprintf(msg, cap, "the UI's fade object is not up"), false;
    if (!LayerUp()) return std::snprintf(msg, cap, "the UI layer the fade draws on is not up"), false;
    const int st = CallState(obj);
    if (st != 0) return std::snprintf(msg, cap, "the game's own fade runs (state %d %s)", st, StateName(st)), false;
    if (!CallFade(kFadeOut, kBlack, kTimeImmediately)) return std::snprintf(msg, cap, "FadeOutScreen faulted"), false;
    const int after = CallState(obj);
    g_c.on = after == 1 || after == 2;
    g_c.out_ms = now;
    g_c.in_at = now + kHoldMs;
    g_c.why = why;
    g_c.test = test;
    g_c.watch_until = test ? now + kWatchMs : 0;
    g_c.last_state = after;
    ++g_c.n;
    return std::snprintf(msg, cap, "cover #%u (%s): FadeOutScreen(Black, Immediately): the state %d %s%s", g_c.n, why, after, StateName(after),
                         g_c.on ? "; faded in (Middle) after 0.7 s" : " (no fade came up)"),
           g_c.on;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_key = cfg.move_fade;
    g_dev = cfg.dev_tools;
    if (cfg.role != Role::host && cfg.role != Role::guest) return;
    if (g_key) CheckOnce();
    Log("[move] fade %s", g_key ? (g_ok ? "on (move_fade=1: the game's own FadeOutScreen / FadeInScreen over every automatic move of this game's Sam)"
                                        : "OFF (move_fade=1 but a byte check failed)")
                                : "off (move_fade=0: the automatic moves are made without a fade)");
}

void Cover(const char* why) noexcept {
    if (!g_key) return;
    char m[200] = {};
    const bool ok = CoverNow(why ? why : "a move", false, m, sizeof(m));
    Log("[move] fade: %s%s", ok ? "" : "no cover: ", m);
}

void Tick(double now_ms) noexcept {
    (void)now_ms;
    if (!g_c.on && g_c.watch_until <= 0) return;
    const double now = link::NowMsPrecise();
    const std::uintptr_t obj = FadeObj();
    const int st = obj ? CallState(obj) : -1;
    if (g_c.test && st != g_c.last_state) Log("[move] fade: test cover: the state %d %s at +%.2f s", st, StateName(st), (now - g_c.out_ms) / 1000.0);
    g_c.last_state = st;
    if (g_c.watch_until > 0 && now > g_c.watch_until) g_c.watch_until = 0;
    if (!g_c.on || now < g_c.in_at) return;
    if ((st == 1 || st == 2) && obj && !LayerUp() && now - g_c.out_ms < kGiveUpMs) return;  // the layer comes back: the fade in then
    g_c.on = false;
    if ((st == 1 || st == 2) && obj && LayerUp()) {
        const bool ok = CallFade(kFadeIn, kBlack, kTimeMiddle);
        Log("[move] fade: cover #%u (%s): FadeInScreen(Black, Middle) %.2f s after the move%s", g_c.n, g_c.why, (now - g_c.out_ms) / 1000.0,
            ok ? "" : ": FAULTED");
    } else if (st == 1 || st == 2) {
        Log("[move] fade: cover #%u (%s): NOT faded in: the UI layer stayed down %.1f s (the game's own next fade in ends it)", g_c.n, g_c.why,
            (now - g_c.out_ms) / 1000.0);
    } else {
        Log("[move] fade: cover #%u (%s): not faded in by us (the state %d %s: the game took the fade over)", g_c.n, g_c.why, st, StateName(st));
    }
}

int FadeState() noexcept {
    if (!CheckOnce()) return -1;
    const std::uintptr_t obj = FadeObj();
    return obj ? CallState(obj) : -1;
}

bool CoverRunning() noexcept { return g_c.on; }

bool Lift(const char* why) noexcept {
    const char* w = why ? why : "?";
    if (!CheckOnce()) return Log("[fade] not lifted (%s): a byte check failed", w), false;
    if (g_c.on) return Log("[fade] not lifted (%s): a cover of ours runs (it fades in itself)", w), false;
    const std::uintptr_t obj = FadeObj();
    const int st = obj ? CallState(obj) : -1;
    if (st != 1 && st != 2) return Log("[fade] not lifted (%s): the state %d %s", w, st, StateName(st)), false;
    if (!LayerUp()) return Log("[fade] not lifted (%s): the UI layer the fade draws on is not up (state %d %s)", w, st, StateName(st)), false;
    const bool ok = CallFade(kFadeIn, kBlack, kTimeMiddle);
    const int after = CallState(obj);
    Log("[fade] lifted (%s): state %d %s -> %s (now %d %s)", w, st, StateName(st), ok ? "fading in" : "FadeInScreen FAULTED", after, StateName(after));
    return ok;
}

bool TestBlack(const char* why) noexcept {
    const char* w = why ? why : "?";
    if (!automation::Enabled()) return Log("[fade] test black (%s): refused (not a hidden run)", w), false;
    if (!CheckOnce()) return Log("[fade] test black (%s): a byte check failed", w), false;
    const std::uintptr_t obj = FadeObj();
    if (!obj || !LayerUp()) return Log("[fade] test black (%s): the fade object or its UI layer is not up", w), false;
    const int st = CallState(obj);
    if (st != 0) return Log("[fade] test black (%s): the game's own fade runs (state %d %s)", w, st, StateName(st)), false;
    const bool ok = CallFade(kFadeOut, kBlack, kTimeImmediately);
    const int after = CallState(obj);
    Log("[fade] test black (%s): FadeOutScreen(Black, Immediately)%s: the state %d %s; no fade in of ours", w, ok ? "" : " FAULTED", after, StateName(after));
    return ok;
}

bool DevCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        CheckOnce();
        const std::uintptr_t obj = FadeObj();
        const int st = obj ? CallState(obj) : -1;
        std::snprintf(msg, cap, "move fade: move_fade=%d, byte checks %s, the fade object %s, its state %d %s, covers %u", g_key ? 1 : 0, g_ok ? "ok" : "FAILED",
                      obj ? "up" : "not up", st, StateName(st), g_c.n);
        Log("[move] %s", msg);
        return true;
    }
    if (op == 1) {
        if (!automation::Enabled() && !g_dev) return std::snprintf(msg, cap, "move_fade 1: hidden runs or dev tools only"), false;
        char m[200] = {};
        const bool ok = CoverNow("a test", true, m, sizeof(m));
        std::snprintf(msg, cap, "move fade: %s%s", ok ? "" : "no cover: ", m);
        Log("[move] fade: %s%s", ok ? "" : "no cover: ", m);
        return ok;
    }
    return std::snprintf(msg, cap, "move_fade: op 0 (status) or 1 (a test cover)"), false;
}

}  // namespace st::movefade
