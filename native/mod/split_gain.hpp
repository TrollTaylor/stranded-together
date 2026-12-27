// Split screen's volume, the pure part: which sample formats it can change and the gain itself, with a ramp over one buffer so that a
// change does not click. No Windows, no game code; unit-tested in tests/split_rules_tests.cpp.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace st::splitaudio {

enum class Sample : std::uint8_t { unknown, f32, s16, s24, s32 };
struct Format {
    Sample sample = Sample::unknown;
    std::uint8_t channels = 0;
    std::uint16_t block = 0;  // bytes per frame
    bool operator==(const Format& o) const { return sample == o.sample && channels == o.channels && block == o.block; }
};
inline std::uint32_t PackFormat(Format f) noexcept {
    return static_cast<std::uint32_t>(f.sample) | static_cast<std::uint32_t>(f.channels) << 8 | static_cast<std::uint32_t>(f.block) << 16;
}
inline Format UnpackFormat(std::uint32_t v) noexcept {
    Format f;
    f.sample = static_cast<Sample>(v & 0xFF);
    f.channels = static_cast<std::uint8_t>(v >> 8 & 0xFF);
    f.block = static_cast<std::uint16_t>(v >> 16);
    return f;
}
// From a WAVEFORMATEX: `tag` 1 PCM, 3 float, 0xFFFE extensible, and then `sub`, the first word of its SubFormat (the same numbers).
// `bits` is the size of one sample's container (24 bits in 32 are 32 here: the low byte is only noise).
inline Format FormatOf(unsigned tag, std::uint32_t sub, unsigned bits, unsigned channels, unsigned block) noexcept {
    Format f;
    const std::uint32_t kind = tag == 0xFFFE ? sub : tag;
    if (channels == 0 || channels > 32 || block != channels * (bits / 8)) return f;
    if (kind == 3 && bits == 32) f.sample = Sample::f32;
    else if (kind == 1 && bits == 16) f.sample = Sample::s16;
    else if (kind == 1 && bits == 24) f.sample = Sample::s24;
    else if (kind == 1 && bits == 32) f.sample = Sample::s32;
    if (f.sample == Sample::unknown) return f;
    f.channels = static_cast<std::uint8_t>(channels);
    f.block = static_cast<std::uint16_t>(block);
    return f;
}
inline float GainOf(int percent, bool mute) noexcept {
    if (mute || percent <= 0) return 0.0f;
    return percent >= 100 ? 1.0f : static_cast<float>(percent) / 100.0f;
}
// The gain in use: player 2 (`covered`: one screen shows player 1's cutscene) is silent only when both games play on one device;
// on two devices (`separate`) each player hears his own.
inline float GainNow(int percent, bool mute, bool covered, bool separate) noexcept { return covered && !separate ? 0.0f : GainOf(percent, mute); }

// `frames` frames at `p` times a gain that goes from `from` to `to` over the buffer. False: a format it cannot change (untouched).
inline bool Scale(std::uint8_t* p, std::uint32_t frames, Format f, float from, float to) noexcept {
    if (!p || f.sample == Sample::unknown || !f.channels) return false;
    if (from == 1.0f && to == 1.0f) return true;
    const float step = frames ? (to - from) / static_cast<float>(frames) : 0.0f;
    const std::size_t size = f.block / f.channels;
    for (std::uint32_t i = 0; i < frames; ++i) {
        const float g = from + step * static_cast<float>(i + 1);
        std::uint8_t* s = p + static_cast<std::size_t>(i) * f.block;
        for (unsigned c = 0; c < f.channels; ++c, s += size) {
            switch (f.sample) {
                case Sample::f32: {
                    float v;
                    std::memcpy(&v, s, 4);
                    v *= g;
                    std::memcpy(s, &v, 4);
                    break;
                }
                case Sample::s16: {
                    std::int16_t v;
                    std::memcpy(&v, s, 2);
                    v = static_cast<std::int16_t>(static_cast<float>(v) * g);
                    std::memcpy(s, &v, 2);
                    break;
                }
                case Sample::s24: {
                    std::int32_t v = static_cast<std::int32_t>(static_cast<std::uint32_t>(s[0]) << 8 | static_cast<std::uint32_t>(s[1]) << 16 | static_cast<std::uint32_t>(s[2]) << 24) >> 8;
                    v = static_cast<std::int32_t>(static_cast<double>(v) * static_cast<double>(g));
                    s[0] = static_cast<std::uint8_t>(v), s[1] = static_cast<std::uint8_t>(v >> 8), s[2] = static_cast<std::uint8_t>(v >> 16);
                    break;
                }
                case Sample::s32: {
                    std::int32_t v;
                    std::memcpy(&v, s, 4);
                    v = static_cast<std::int32_t>(static_cast<double>(v) * static_cast<double>(g));
                    std::memcpy(s, &v, 4);
                    break;
                }
                case Sample::unknown: break;
            }
        }
    }
    return true;
}

}  // namespace st::splitaudio
