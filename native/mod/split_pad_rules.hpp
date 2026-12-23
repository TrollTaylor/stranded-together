// Split screen's controllers, the pure part: the game's own pad state as its pad reader 0x1419B3090 leaves it (0xB0 bytes, the same
// layout for every kind of controller) turned into XInput button bits, and what is taken out of it while the mod keeps the pad from
// the game. No Windows, no game code; unit-tested in tests/split_rules_tests.cpp.
//
//   +0x00 floats: left stick x, y, right stick x, y
//   +0x10 one byte per button, 0xFF while held: Y B A X, LT RT (their travel), LB RB, Start Back, L3 R3, up right down left
//   +0x25 a second copy of Back (the touch pad's click)      +0xA0 fingers on the touch pad
//   +0xA4 what was read: 1 a pad, 2 the game is not the active program, 0 no pad (the reader then clears everything)
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace st::splitpads {

inline constexpr std::size_t kPadStateSize = 0xB0;
inline constexpr std::size_t kPsY = 0x10, kPsB = 0x11, kPsA = 0x12, kPsX = 0x13, kPsLT = 0x14, kPsRT = 0x15, kPsLB = 0x16, kPsRB = 0x17, kPsStart = 0x18,
                             kPsBack = 0x19, kPsL3 = 0x1A, kPsR3 = 0x1B, kPsUp = 0x1C, kPsRight = 0x1D, kPsDown = 0x1E, kPsLeft = 0x1F, kPsBack2 = 0x25,
                             kPsButtonsEnd = 0x26, kPsTouches = 0xA0, kPsRead = 0xA4;

inline constexpr std::uint16_t kBtnStart = 0x0010, kBtnA = 0x1000;  // XInput's bits

struct PadButton {
    std::size_t at;
    std::uint16_t bit;  // XINPUT_GAMEPAD_*
};
inline constexpr PadButton kPadButtons[] = {{kPsY, 0x8000},    {kPsB, 0x2000},    {kPsA, 0x1000},    {kPsX, 0x4000},  {kPsLB, 0x0100},
                                            {kPsRB, 0x0200},   {kPsStart, 0x0010}, {kPsBack, 0x0020}, {kPsL3, 0x0040}, {kPsR3, 0x0080},
                                            {kPsUp, 0x0001},   {kPsRight, 0x0008}, {kPsDown, 0x0002}, {kPsLeft, 0x0004}};

inline std::int32_t PadRead(const std::uint8_t* s) noexcept {
    std::int32_t v = 0;
    std::memcpy(&v, s + kPsRead, sizeof(v));
    return v;
}
// "No pad here", as the reader itself says it: everything clear and 1 ("take this state"). With 0 ("nothing new") the game would keep
// the slot's last state, a held stick for instance (its slot reader 0x1426240E0).
inline std::uint8_t SayNoPad(std::uint8_t* s) noexcept {
    std::memset(s, 0, kPadStateSize);
    return 1;
}
// The PlayStation pad (its index, -1 none) this game had and has no more: its motors go on until somebody stops them. -1: none.
inline int LeftPsPad(int had, int has) noexcept { return had != has ? had : -1; }
inline std::uint16_t PadButtonsOf(const std::uint8_t* s) noexcept {
    std::uint16_t b = 0;
    for (const PadButton& p : kPadButtons)
        if (s[p.at]) b = static_cast<std::uint16_t>(b | p.bit);
    return b;
}

// What the game may have of its pad now: the same rules as for an XInput pad outside split screen (overlay_input.cpp AnswerXInput).
enum class PadKeep : std::uint8_t {
    all,      // everything
    nothing,  // the menu or the waiting screen: connected and idle, but for `buttons`
    look,     // carried as a passenger: the right stick, and `buttons`
};
struct PadVerdict {
    PadKeep keep = PadKeep::all;
    std::uint16_t buttons = 0;  // XInput bits that stay (nothing, look)
};
inline void ApplyVerdict(std::uint8_t* s, PadVerdict v) noexcept {
    if (v.keep == PadKeep::all) return;
    float right[2];
    std::memcpy(right, s + 0x08, sizeof(right));
    std::uint8_t kept[sizeof(kPadButtons) / sizeof(kPadButtons[0])] = {};
    std::size_t i = 0;
    for (const PadButton& p : kPadButtons) kept[i++] = (v.buttons & p.bit) ? s[p.at] : std::uint8_t{0};
    const std::uint8_t back2 = (v.buttons & 0x0020) ? s[kPsBack2] : std::uint8_t{0};
    // Everything up to "what was read" goes: the reader itself gives the game an all-zero state while it is not the active program.
    std::memset(s, 0, kPsRead);
    i = 0;
    for (const PadButton& p : kPadButtons) s[p.at] = kept[i++];
    s[kPsBack2] = back2;
    if (v.keep == PadKeep::look) std::memcpy(s + 0x08, right, sizeof(right));
}

}  // namespace st::splitpads
