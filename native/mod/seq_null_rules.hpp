// The null-clip guard's pure part (seq_null_clip.hpp): the game's animation track and pose layouts, and what the four
// guarded functions do for a track without a clip. No game call of its own: they come in as pointers (tests/seq_null_tests.cpp).
//
// Track (ds.exe 0x141D8A060 / 0x141D913F0 / 0x141D93C10): +0 clip, +8 state, +0xC time, +0x10 speed, +0x14 loop mode, +0x18 last time.
// Pose (0x141D86C60): +8 skeleton, +0x10 its animation header (+0x10 u16 joints, +0x18 self-relative offset of the reference
// pose, 0x30 bytes a joint), +0x20 1 once its levels exist, +0x38 the levels.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace st::seqnull {

template <class T>
T& At(void* p, std::size_t off) noexcept {
    return *reinterpret_cast<T*>(static_cast<unsigned char*>(p) + off);
}

inline bool NoClip(void* track) noexcept { return track && !At<void*>(track, 0); }

// One pose level as 0x141A20260 returns it.
struct Level {
    void* joints;       // +0x00: 0x30 bytes a joint
    void* p8;           // +0x08
    void* channels;     // +0x10
    void* p18;          // +0x18
    std::uint32_t* flags;  // +0x20: 8 = the joints are set
    void* p28;          // +0x28
};
static_assert(sizeof(Level) == 0x30);

using PushFn = void (*)(void* pose);                          // 0x141D90730: makes the levels if needed, pushes a zeroed one
using LevelFn = void (*)(void* levels, Level* out, int down);  // 0x141A20260: the level `down` below the top

// 0x141D8A060 (sample the track into the pose) without a clip: the callers read the top level afterwards, so one is pushed as
// the original does, holding the skeleton's reference pose (which the original writes first and the clip then goes over).
inline int SampleNoClip(void* pose, PushFn push, LevelFn level) noexcept {
    if (!At<void*>(pose, 8)) return -1;  // the original's own answer for a pose without a skeleton
    push(pose);
    auto* head = At<unsigned char*>(pose, 0x10);
    void* levels = At<void*>(pose, 0x38);
    if (!head || !levels) return 1;
    const std::uint32_t rel = At<std::uint32_t>(head, 0x18);
    Level l{};
    level(levels, &l, 0);
    if (!rel || !l.joints || !l.flags) return 1;
    std::memcpy(l.joints, head + 0x18 + rel, static_cast<std::size_t>(At<std::uint16_t>(head, 0x10)) * 0x30);
    *l.flags |= 8u | (l.channels ? 0x10u : 0u);  // the channels are zero already (the push)
    return 1;
}

// 0x141D913F0 (set the time) and 0x141D93C10 (advance) read the clip only for a speed above 0 (its length / speed): at speed 0
// they run without one. The speed is put back.
template <class F>
auto AtSpeedZero(void* track, F&& original) noexcept {
    struct Restore {
        float& speed;
        float was;
        ~Restore() { speed = was; }
    } r{At<float>(track, 0x10), At<float>(track, 0x10)};
    r.speed = 0.0f;
    return original();
}

}  // namespace st::seqnull
