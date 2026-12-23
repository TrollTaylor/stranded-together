// Split screen's controllers (split_pads.hpp).
#include "split_pads.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "log.hpp"
#include "overlay/overlay_input.hpp"
#include "overlay/split_window.hpp"
#include "partner_source.hpp"
#include "split_audio.hpp"
#include "split_pad_rules.hpp"

namespace st::splitpads {
namespace {

namespace mem = partner::mem;
namespace input = overlay::input;

std::uintptr_t A(std::uintptr_t va) { return mem::Base() + (va - 0x140000000ull); }

// clang-format off
struct Site { std::uintptr_t va; const char* sig; const char* name; };
// The pad reader: (controller, state, last stamp, stamp out). Callers 0x142DD07A6, 0x14358C18B and the wrapper 0x1419B3070.
constexpr std::uintptr_t kReader = 0x1419B3090;
constexpr std::uintptr_t kInputMgr = 0x147BE6330, kSlotPad0 = 0x30;     // the input manager; +0x30 the controller of its first slot
constexpr std::uintptr_t kInputMgrLoad = 0x1418E9E60;                   // lea rcx, [kInputMgr]
constexpr std::uintptr_t kPlatformLoad = 0x1419B30BB;                   // mov rax, [the platform object]; cmp byte [rax+0x68], 0
constexpr Site kSites[] = {
    {kReader,     "40 53 56 57 41 56 48 83 EC 48 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 38 83 79 68 01 4D 8B F1", "the pad reader"},
    {0x1419B30F5, "8B 41 28", "the reader's device (+0x28)"},
    {0x1419B3294, "8B 51 6C", "the reader's pad index (+0x6C)"},
    {0x1419B32CB, "80 7B 66 00", "the reader's 'try the others' (+0x66)"},
    {0x1419B33C9, "83 BF A4 00 00 00 00", "the state's 'what was read' (+0xA4)"},
    {0x1419B21CC, "B8 00 40 00 00", "XInput X (0x4000) to the state"},
    {0x1419B21EC, "41 88 49 13", "XInput X to the state's +0x13"},
    {0x1419B8850, "41 88 4E 13", "PlayStation Square to the state's +0x13"},
    {kPlatformLoad, "48 8B 05 ?? ?? ?? ?? 80 78 68 00", "the reader's 'active program' (+0x68)"},
    {kInputMgrLoad, "48 8D 0D ?? ?? ?? ??", "the input manager"},
};
// Which PlayStation pads there are, and on which one a button is down (the launcher's "press a button"): the game's own library.
constexpr std::uintptr_t kPsConnected = 0x1419B8000, kPsRead = 0x143905A70;
constexpr Site kPsSites[] = {
    {kPsConnected, "48 83 EC 58 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 40 48 63 C2 48 8D 54 24 20 8B 8C 81 18 00", "PlayStation pad connected"},
    {kPsRead,      "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 80 3D ?? ?? ?? ?? 00 41 8B F8 48 8B DA 8B F1", "PlayStation pad read"},
};
// A PlayStation pad's motors: (pads, index, large, small), as the game's vibration 0x1419B36A0 calls it.
constexpr std::uintptr_t kPsMotors = 0x1419B91D0;
constexpr Site kMotorSites[] = {
    {kPsMotors, "48 83 EC 38 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 28 48 63 C2 48 8D 54 24 20 44 88 44 24 21 44 88 4C 24 20 8B 8C 81 18 00 01 00", "PlayStation pad motors"},
};
// clang-format on
constexpr std::size_t kCtlPs = 0x08, kCtlDevice = 0x28, kCtlOthers = 0x66, kCtlIndex = 0x6C;
constexpr std::size_t kPsHandles = 0x10018, kPsEntry = 0x78;
constexpr int kPsEntries = 64;                        // the most one read gives
constexpr std::uint32_t kPsIntercepted = 0x80000000;  // the system has the pad: not a button

using FnReader = std::uint8_t (*)(void* ctrl, void* state, std::uint64_t last, std::uint64_t* stamp);
using FnPsConnected = std::uint8_t (*)(void* pads, int index);
using FnPsRead = int (*)(int handle, void* out, int count);
using FnPsMotors = void (*)(void* pads, int index, std::uint8_t large, std::uint8_t small_);
FnReader o_reader = nullptr;

std::atomic<bool> g_on{false};       // Install ran for a split game
std::atomic<bool> g_hooked{false};
std::atomic<bool> g_ps_ok{false};    // kPsSites checked
std::atomic<bool> g_motors_ok{false};  // kMotorSites checked
std::atomic<std::uint32_t> g_choice{0};  // kind << 8 | index
std::atomic<std::uint32_t> g_xinput_mask{0}, g_ps_mask{0}, g_ps_active{0};
std::atomic<int> g_read{-1};         // the player's own controller, as last read: 1 a pad, 2 not the active program, 0 none, -1 never
std::atomic<unsigned long> g_reads{0}, g_none{0}, g_others{0}, g_masked{0};
std::atomic<std::uint16_t> g_buttons{0};

std::atomic<std::uintptr_t> g_platform{0};  // the variable that points at the platform object

std::uint32_t Pack(const split::Pad& p) noexcept { return static_cast<std::uint32_t>(p.kind) << 8 | (p.kind == split::PadKind::none ? 0u : p.index); }
split::Pad Unpack(std::uint32_t v) noexcept {
    split::Pad p;
    p.kind = static_cast<split::PadKind>(v >> 8 & 0xFF);
    p.index = static_cast<std::uint8_t>(v & 3);
    return p;
}

// The other PlayStation pads, a few times a second, on the game's own reading thread (visible games only). The game's library fails
// calls with a bad handle by itself; the guard is for a pad object that is not what the byte checks promised.
bool SamplePs(void* pads, const split::Pad& own, std::uint16_t own_buttons, std::uint32_t* mask, std::uint32_t* active) noexcept {
    static std::uint8_t buf[kPsEntries * kPsEntry];
    __try {
        const auto connected = reinterpret_cast<FnPsConnected>(A(kPsConnected));
        const auto read = reinterpret_cast<FnPsRead>(A(kPsRead));
        for (int i = 0; i < 4; ++i) {
            if (!connected(pads, i)) continue;
            *mask |= 1u << i;
            if (own.kind == split::PadKind::ps && own.index == i) {  // the reader has just taken this pad's samples
                if (own_buttons) *active |= 1u << i;
                continue;
            }
            const int handle = *reinterpret_cast<const int*>(static_cast<const std::uint8_t*>(pads) + kPsHandles + static_cast<std::size_t>(i) * 4);
            const int n = read(handle, buf, kPsEntries);
            std::uint32_t down = 0;
            for (int k = 0; k < n && k < kPsEntries; ++k) {
                std::uint32_t b = 0;
                std::memcpy(&b, buf + static_cast<std::size_t>(k) * kPsEntry, sizeof(b));
                if (!(b & kPsIntercepted)) down |= b;
            }
            if (down) *active |= 1u << i;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void Sample(const std::uint8_t* ctrl, const split::Pad& own, std::uint16_t own_buttons) noexcept {
    if (automation::Enabled()) return;  // a hidden run never looks at a real controller
    static ULONGLONG next = 0;
    static int turn = 0;
    const ULONGLONG now = GetTickCount64();
    if (now < next) return;
    next = now + 250;
    // one XInput index a time: asking for an empty one is slow
    const int x = turn++ & 3;
    const std::uint32_t bit = 1u << x;
    if (input::RealXInputConnected(x)) g_xinput_mask.fetch_or(bit, std::memory_order_relaxed);
    else g_xinput_mask.fetch_and(~bit, std::memory_order_relaxed);
    if (!g_ps_ok.load(std::memory_order_relaxed)) return;
    void* pads = nullptr;
    std::memcpy(&pads, ctrl + kCtlPs, sizeof(pads));
    if (!pads) return;
    std::uint32_t mask = 0, active = 0;
    if (!SamplePs(pads, own, own_buttons, &mask, &active)) {
        g_ps_ok.store(false);
        Log("[split] pads: asking for the PlayStation controllers faulted: not asked again (the assigned controller still works)");
        mask = active = 0;
    }
    g_ps_mask.store(mask, std::memory_order_relaxed);
    g_ps_active.store(active, std::memory_order_relaxed);
}

// A PlayStation pad that is no longer ours: the game sends its "stop" to the pad it has now, and this one would shake on in the other
// player's hands. On the game's own reading thread; the game's library fails a call for a pad that is gone by itself.
bool StopPs(const std::uint8_t* ctrl, int index) noexcept {
    void* pads = nullptr;
    std::memcpy(&pads, ctrl + kCtlPs, sizeof(pads));
    if (!pads) return true;
    __try {
        reinterpret_cast<FnPsMotors>(A(kPsMotors))(pads, index, 0, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::uint8_t HookReader(void* ctrl, void* state, std::uint64_t last, std::uint64_t* stamp) {
    auto* c = static_cast<std::uint8_t*>(ctrl);
    auto* s = static_cast<std::uint8_t*>(state);
    // The game has a controller object per player slot. Ours is the first one's; the others would find a second pad and a second player.
    void* first = nullptr;
    std::memcpy(&first, reinterpret_cast<const void*>(A(kInputMgr) + kSlotPad0), sizeof(first));
    const bool own = ctrl == first;
    const split::Pad pad = Unpack(g_choice.load(std::memory_order_relaxed));
    const bool hidden_ps = pad.kind == split::PadKind::ps && automation::Enabled();
    const bool use = own && pad.kind != split::PadKind::none && !hidden_ps;
    const std::int32_t device = use ? static_cast<std::int32_t>(pad.kind) : 0, index = pad.index;
    if (own) {
        static int had = -1;
        const int has = use && pad.kind == split::PadKind::ps ? pad.index : -1;
        const int left = LeftPsPad(had, has);
        had = has;
        if (left >= 0 && g_motors_ok.load(std::memory_order_relaxed)) {
            const bool ok = StopPs(c, left);
            if (!ok) g_motors_ok.store(false);
            Log("[split] pads: PlayStation controller %d is not this game's any more: its motors %s", left + 1, ok ? "stopped" : "could not be stopped (a fault): not tried again");
        }
    }
    // "No device" also keeps the game's rumble and its button pictures off a controller that is the other player's.
    std::memcpy(c + kCtlDevice, &device, sizeof(device));
    c[kCtlOthers] = 0;
    if (!use) {
        if (own) {
            g_none.fetch_add(1, std::memory_order_relaxed);
            g_read.store(0, std::memory_order_relaxed);
            g_buttons.store(0, std::memory_order_relaxed);
            Sample(c, pad, 0);
        } else {
            g_others.fetch_add(1, std::memory_order_relaxed);
        }
        return SayNoPad(s);
    }
    std::memcpy(c + kCtlIndex, &index, sizeof(index));
    std::uint8_t r = o_reader(ctrl, state, last, stamp);
    // The game's XInput reader 0x1419B1D30 takes the answer of the packet before when the packet number did not change: an index that
    // never had a pad reads as a pad with nothing new (its history is all zeros). XInput's own answer decides.
    if (pad.kind == split::PadKind::xinput && input::XInputSaidNoPad(pad.index)) r = SayNoPad(s);
    // Nothing new: the reader left the rest of the state unwritten, and the game keeps the one it has.
    const std::int32_t read = r ? PadRead(s) : g_read.load(std::memory_order_relaxed);
    std::uint16_t buttons = r ? std::uint16_t{0} : g_buttons.load(std::memory_order_relaxed);
    if (r && read == 1) {
        buttons = PadButtonsOf(s);
        const PadVerdict v = input::SplitPadSeen(pad.index, buttons);
        if (v.keep != PadKeep::all) g_masked.fetch_add(1, std::memory_order_relaxed);
        ApplyVerdict(s, v);
    }
    g_reads.fetch_add(1, std::memory_order_relaxed);
    g_buttons.store(buttons, std::memory_order_relaxed);
    if (g_read.exchange(read, std::memory_order_relaxed) != read) {
        static std::atomic<unsigned> logged{0};
        if (logged.fetch_add(1, std::memory_order_relaxed) < 40)
            Log("[split] pads: %s %s", split::PadName(pad).c_str(), read == 1 ? "answers: this game's controller" : read == 2 ? "waits (the game is not the active program)" : "is not connected");
    }
    Sample(c, pad, buttons);
    return r;
}

bool Check(const Site* sites, std::size_t n, const char* then) noexcept {
    for (std::size_t i = 0; i < n; ++i)
        if (!mem::CodeMatches(A(sites[i].va), sites[i].sig)) {
            Log("[split] pads: byte check FAILED: %s at 0x%llX: %s", sites[i].name, static_cast<unsigned long long>(sites[i].va), then);
            return false;
        }
    return true;
}

void Tell() noexcept {
    const split::Pad p = Unpack(g_choice.load());
    input::SetSplitPad(true, p.kind == split::PadKind::xinput, p.index, g_hooked.load());
}

bool HookIt() noexcept {
    constexpr const char* kThen = "this game reads XInput controllers only, and PlayStation controllers are not kept apart";
    if (!Check(kSites, sizeof(kSites) / sizeof(kSites[0]), kThen)) return false;
    if (mem::RipTarget(A(kInputMgrLoad), 3, 7) != A(kInputMgr)) {
        Log("[split] pads: byte check FAILED: the input manager is not at 0x%llX: %s", static_cast<unsigned long long>(kInputMgr), kThen);
        return false;
    }
    g_platform.store(mem::RipTarget(A(kPlatformLoad), 3, 7));
    void* const target = reinterpret_cast<void*>(A(kReader));
    MH_STATUS s = MH_Initialize();
    if (s == MH_ERROR_ALREADY_INITIALIZED) s = MH_OK;
    if (s == MH_OK) s = MH_CreateHook(target, reinterpret_cast<void*>(&HookReader), reinterpret_cast<void**>(&o_reader));
    if (s == MH_OK) {
        g_hooked.store(true);  // before the bytes change: ReaderHooked() answers for them
        Tell();
        s = MH_EnableHook(target);
        if (s != MH_OK) MH_RemoveHook(target);
    }
    if (s != MH_OK) {
        g_hooked.store(false);
        Log("[split] pads: the pad reader's hook failed (%s): %s", MH_StatusToString(s), kThen);
        return false;
    }
    return true;
}

}  // namespace

void Install(const split::SplitConfig& cfg) noexcept {
    if (!cfg.player || g_on.exchange(true)) return;
    g_choice.store(Pack(cfg.pad));
    const bool ok = HookIt();
    Tell();
    if (!ok) return;
    g_ps_ok.store(Check(kPsSites, sizeof(kPsSites) / sizeof(kPsSites[0]), "the launcher is not told which PlayStation controllers there are"));
    g_motors_ok.store(Check(kMotorSites, sizeof(kMotorSites) / sizeof(kMotorSites[0]), "a PlayStation controller that shakes while it is swapped may shake on"));
    Log("[split] pads: this game takes %s only (pad reader 0x%llX)", cfg.pad.kind == split::PadKind::none ? "no controller (keyboard and mouse)" : split::PadName(cfg.pad).c_str(),
        static_cast<unsigned long long>(kReader));
}

void Assign(const split::Pad& pad) noexcept {
    if (!g_on.load()) return;
    const std::uint32_t before = g_choice.exchange(Pack(pad));
    if (before == Pack(pad)) return;
    g_read.store(-1, std::memory_order_relaxed);
    Tell();
    const split::Pad old = Unpack(before);
    if (old.kind == split::PadKind::xinput) input::StopRumble(old.index);  // whatever shook last would go on in the other player's hands (a PlayStation pad: HookReader)
    Log("[split] pads: this game takes %s from now on (%s before)", pad.kind == split::PadKind::none ? "no controller" : split::PadName(pad).c_str(), split::PadName(old).c_str());
}

bool ReaderHooked() noexcept { return g_hooked.load(); }

int AppActive() noexcept {
    const std::uintptr_t at = g_platform.load(std::memory_order_relaxed);
    std::uint8_t active = 0;
    const std::uintptr_t platform = at ? mem::Q(at) : 0;
    if (!platform || !mem::Rd(platform + 0x68, active)) return -1;
    return active ? 1 : 0;
}

void FillReport(split::SplitReport* r) noexcept {
    if (AppActive() == 1) r->state |= split::kRepAppActive;
    if (g_hooked.load()) r->state |= split::kRepPadHook;
    else r->errors |= split::kErrPad;
    if (g_read.load(std::memory_order_relaxed) == 1) r->state |= split::kRepPadAnswers;
    r->xinput_mask = g_xinput_mask.load(std::memory_order_relaxed);
    r->ps_mask = g_ps_mask.load(std::memory_order_relaxed);
    r->ps_active = g_ps_active.load(std::memory_order_relaxed);
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    if (!g_on.load()) return std::snprintf(msg, cap, "split: this is not a split screen game"), false;
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        const split::Pad p = Unpack(g_choice.load());
        const int read = g_read.load();
        char window[360], sound[240];
        overlay::splitwin::Describe(window, sizeof(window));
        splitaudio::Describe(sound, sizeof(sound));
        Log("[split] status: pad %s, reader %s, %s; reads %lu, without a controller %lu, other slots %lu, kept from the game %lu; buttons 0x%04X", split::PadName(p).c_str(),
            g_hooked.load() ? "hooked" : "NOT hooked", read == 1 ? "answers" : read == 2 ? "waits" : read == 0 ? "no pad" : "never read", g_reads.load(), g_none.load(),
            g_others.load(), g_masked.load(), g_buttons.load());
        Log("[split] status: %s", window);
        Log("[split] status: %s", sound);
        return std::snprintf(msg, cap, "split: status in the log"), true;
    }
    split::Live live = overlay::splitwin::CurrentLive();
    if (op == 1) {
        const int kind = static_cast<int>(v[1]), index = static_cast<int>(v[2]);
        if ((kind != 0 && kind != 1 && kind != 3) || index < 0 || index > 3) return std::snprintf(msg, cap, "split 1: <kind 0|1|3> <index 0..3>"), false;
        live.input = kind ? split::Input::pad : split::Input::kbm;
        live.pad.kind = static_cast<split::PadKind>(kind);
        live.pad.index = static_cast<std::uint8_t>(kind ? index : 0);
    } else if (op == 2) {
        if (!(v[1] >= 0 && v[1] <= 100)) return std::snprintf(msg, cap, "split 2: <percent 0..100> <mute 0|1>"), false;
        live.volume = static_cast<int>(v[1]);
        live.mute = v[2] != 0;
    } else {
        return std::snprintf(msg, cap, "split: unknown op %d", op), false;
    }
    overlay::splitwin::ApplyLive(live, "the debug action");
    return std::snprintf(msg, cap, "split: done"), true;
}

}  // namespace st::splitpads
