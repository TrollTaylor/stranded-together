#include "seq_null_clip.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "MinHook.h"
#include "log.hpp"
#include "partner_source.hpp"
#include "seq_null_rules.hpp"

namespace st::seqnull {
namespace {

namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

constexpr std::uintptr_t kSample = 0x141D8A060, kSetTime = 0x141D913F0, kAdvance = 0x141D93C10, kEvents = 0x141D902E0;
constexpr std::uintptr_t kPush = 0x141D90730, kLevel = 0x141A20260;

int (*g_sample)(void*, void*) = nullptr;
float (*g_set_time)(void*, float) = nullptr;
void (*g_advance)(void*, float) = nullptr;
void (*g_events)(void*, void*, void*) = nullptr;

// Any thread: counts only, the game thread logs.
std::atomic<std::uint64_t> g_samples{0}, g_times{0};
std::atomic<bool> g_in{false};

int H_Sample(void* track, void* pose) {
    if (!NoClip(track)) return g_sample(track, pose);
    g_samples.fetch_add(1, std::memory_order_relaxed);
    return SampleNoClip(pose, reinterpret_cast<PushFn>(A(kPush)), reinterpret_cast<LevelFn>(A(kLevel)));
}
float H_SetTime(void* track, float t) {
    if (!NoClip(track)) return g_set_time(track, t);
    g_times.fetch_add(1, std::memory_order_relaxed);
    return AtSpeedZero(track, [&] { return g_set_time(track, t); });
}
void H_Advance(void* track, float dt) {
    if (!NoClip(track)) return g_advance(track, dt);
    AtSpeedZero(track, [&] { g_advance(track, dt); });
}
void H_Events(void* track, void* a, void* b) {
    if (!NoClip(track)) g_events(track, a, b);  // no clip: no events in it
}

template <std::size_t N>
bool Is(std::uintptr_t va, const unsigned char (&want)[N]) noexcept {
    unsigned char got[N];
    return mem::Read(A(va), got, N) && std::memcmp(got, want, N) == 0;
}

const char* BadBytes() noexcept {
    // the prologue, and the instruction that reads the clip where it lies past it
    static constexpr unsigned char sample[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x70, 0x48, 0x8B, 0x05};
    static constexpr unsigned char sample2[] = {0x83, 0x7A, 0x20, 0x00, 0x48, 0x8B, 0x01, 0xC5, 0xFA, 0x10, 0x41, 0x10};
    static constexpr unsigned char sample3[] = {0x48, 0x8B, 0x78, 0x48};
    static constexpr unsigned char set[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x70, 0xC5, 0xF8, 0x29, 0x74, 0x24, 0x60, 0x48, 0x8B, 0xD9};
    static constexpr unsigned char set2[] = {0x48, 0x8B, 0x01, 0xC5, 0xFA, 0x10, 0x40, 0x54};
    static constexpr unsigned char adv[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x50, 0x83, 0x79, 0x08, 0x01, 0x48, 0x8B,
                                            0xD9, 0x0F, 0x85, 0x02, 0x01, 0x00, 0x00, 0xC5, 0xFA, 0x10, 0x51, 0x10};
    static constexpr unsigned char ev[] = {0x41, 0x54, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x78, 0x48, 0x8B, 0x01, 0x4C, 0x8B,
                                           0xE2, 0x33, 0xD2, 0x4D, 0x8B, 0xF8, 0x39, 0x90, 0x88, 0x00, 0x00, 0x00};
    static constexpr unsigned char push[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x83, 0x79, 0x20, 0x00,
                                             0x48, 0x8B, 0xD9, 0x75, 0x10, 0x48, 0x8B, 0x51, 0x10, 0xE8};
    static constexpr unsigned char level[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x44, 0x8B, 0x51, 0x1C, 0x48, 0x8B, 0xDA,
                                              0x44, 0x8B, 0x49, 0x24, 0x45, 0x2B, 0xD0, 0x44, 0x8B, 0x41, 0x28};
    if (!Is(kSample, sample) || !Is(kSample + 0x37, sample2) || !Is(kSample + 0x51, sample3)) return "sample 0x141D8A060";
    if (!Is(kSetTime, set) || !Is(kSetTime + 0x42, set2)) return "set time 0x141D913F0";
    if (!Is(kAdvance, adv)) return "advance 0x141D93C10";
    if (!Is(kEvents, ev)) return "events 0x141D902E0";
    if (!Is(kPush, push)) return "push 0x141D90730";
    if (!Is(kLevel, level)) return "level 0x141A20260";
    return nullptr;
}

}  // namespace

void Install(bool on) noexcept {
    if (g_in.load()) return;
    if (!on) {
        Log("[seqnull] guard off (seq_null_guard=0)");
        return;
    }
    if (const char* bad = BadBytes()) {
        Log("[seqnull] OFF: byte check failed (%s); a sequence animation without its clip still ends the game", bad);
        return;
    }
    struct Hook {
        std::uintptr_t va;
        void* detour;
        void** orig;
    } hooks[] = {{kSample, reinterpret_cast<void*>(&H_Sample), reinterpret_cast<void**>(&g_sample)},
                 {kSetTime, reinterpret_cast<void*>(&H_SetTime), reinterpret_cast<void**>(&g_set_time)},
                 {kAdvance, reinterpret_cast<void*>(&H_Advance), reinterpret_cast<void**>(&g_advance)},
                 {kEvents, reinterpret_cast<void*>(&H_Events), reinterpret_cast<void**>(&g_events)}};
    MH_STATUS s = MH_OK;
    int made = 0;
    for (; made < 4 && s == MH_OK; ++made) s = MH_CreateHook(reinterpret_cast<void*>(A(hooks[made].va)), hooks[made].detour, hooks[made].orig);
    if (s != MH_OK) --made;  // the last one was not created
    for (int i = 0; i < 4 && s == MH_OK; ++i) s = MH_EnableHook(reinterpret_cast<void*>(A(hooks[i].va)));
    if (s != MH_OK) {
        // disabled, not removed: a worker may be inside a trampoline
        for (int i = 0; i < made; ++i) MH_DisableHook(reinterpret_cast<void*>(A(hooks[i].va)));
        Log("[seqnull] OFF: a detour failed (%s); a sequence animation without its clip still ends the game", MH_StatusToString(s));
        return;
    }
    g_in.store(true);
    Log("[seqnull] guard on: a sequence animation without its clip shows the reference pose (ds.exe+0x1D8A0B1, +0x1D91435)");
}

void LogIfChanged() noexcept {
    static std::uint64_t logged = 0;
    static ULONGLONG last = 0;
    const std::uint64_t n = g_samples.load(std::memory_order_relaxed), t = g_times.load(std::memory_order_relaxed);
    if (n + t == logged) return;
    const ULONGLONG now = GetTickCount64();
    if (last && now - last < 5000) return;
    last = now;
    logged = n + t;
    Log("[seqnull] a sequence animation runs without its clip: %llu sample(s), %llu time set(s) guarded this session (without the guard the "
        "game ends here)",
        static_cast<unsigned long long>(n), static_cast<unsigned long long>(t));
}

}  // namespace st::seqnull
