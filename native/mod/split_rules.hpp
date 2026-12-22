// Split screen, the pure part: the split_* keys of session.ini (one game per player, both on this PC) parsed and checked, for the
// mod's config and for the values the launcher changes while the games run. No Windows, no game code: unit-tested in
// tests/split_rules_tests.cpp.
//
//   split_player=1..4            this game belongs to a split session, and to that player. Absent: every split branch is off
//   split_rect=x,y,w,h           the window's exact place in physical pixels of the virtual desktop (x and y may be negative)
//   split_input=kbm|pad          what this player uses
//   split_pad=none|xinput:0..3|ps:0..3   the controller at the start (kbm goes with none only)
//   split_volume=0..100          this game's sound in percent
//   split_control=<8 lower-case hex>     the name of the launcher's shared control block
//   split_settings=1             player 1 on the real save only: the game's settings.cfg alone is redirected
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace st::split {

inline constexpr int kMaxPlayers = 4;
inline constexpr int kMinW = 640, kMaxW = 16384, kMinH = 360, kMaxH = 8640;
inline constexpr int kMaxOffset = 65535;  // a virtual desktop is 16-bit signed in many Windows messages; this is far outside any real one

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool operator==(const Rect& o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
};
enum class Input : std::uint8_t { kbm, pad };
// ds.exe's own device numbers (its pad reader): 0 none, 1 PlayStation, 3 XInput
enum class PadKind : std::uint8_t { none = 0, ps = 1, xinput = 3 };
struct Pad {
    PadKind kind = PadKind::none;
    std::uint8_t index = 0;
    bool operator==(const Pad& o) const { return kind == o.kind && (kind == PadKind::none || index == o.index); }
};
struct SplitConfig {
    int player = 0;  // 0: no split session
    Rect rect;
    Input input = Input::kbm;
    Pad pad;
    int volume = 100;
    char control[9] = {};  // empty: no control block
    bool settings = false;
};

// A whole decimal number with an optional '-', no other character. False: not one, or outside lo..hi.
inline bool ParseInt(std::string_view s, int lo, int hi, int* out) noexcept {
    bool neg = false;
    if (!s.empty() && s.front() == '-') neg = true, s.remove_prefix(1);
    if (s.empty() || s.size() > 7) return false;
    int v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
    }
    if (neg) v = -v;
    if (v < lo || v > hi) return false;
    if (out) *out = v;
    return true;
}
inline bool RectOk(const Rect& r) noexcept {
    return r.w >= kMinW && r.w <= kMaxW && r.h >= kMinH && r.h <= kMaxH && r.x >= -kMaxOffset && r.x <= kMaxOffset && r.y >= -kMaxOffset && r.y <= kMaxOffset;
}
inline bool ParseRect(std::string_view s, Rect* out) noexcept {
    int v[4] = {};
    for (int i = 0; i < 4; ++i) {
        const std::size_t c = s.find(',');
        if ((i < 3) != (c != std::string_view::npos)) return false;  // exactly three commas
        if (!ParseInt(s.substr(0, c), -kMaxOffset, kMaxOffset, &v[i])) return false;
        if (i < 3) s.remove_prefix(c + 1);
    }
    const Rect r{v[0], v[1], v[2], v[3]};
    if (!RectOk(r)) return false;
    if (out) *out = r;
    return true;
}
inline bool ParseInput(std::string_view s, Input* out) noexcept {
    if (s != "kbm" && s != "pad") return false;
    if (out) *out = s == "pad" ? Input::pad : Input::kbm;
    return true;
}
inline const char* InputName(Input i) noexcept { return i == Input::pad ? "pad" : "kbm"; }
inline bool ParsePad(std::string_view s, Pad* out) noexcept {
    Pad p;
    if (s != "none") {
        const std::size_t c = s.find(':');
        if (c == std::string_view::npos) return false;
        const std::string_view kind = s.substr(0, c), index = s.substr(c + 1);
        if (kind == "xinput") p.kind = PadKind::xinput;
        else if (kind == "ps") p.kind = PadKind::ps;
        else return false;
        if (index.size() != 1 || index[0] < '0' || index[0] > '3') return false;
        p.index = static_cast<std::uint8_t>(index[0] - '0');
    }
    if (out) *out = p;
    return true;
}
inline std::string PadName(const Pad& p) {
    if (p.kind == PadKind::none) return "none";
    return std::string(p.kind == PadKind::ps ? "ps:" : "xinput:") + static_cast<char>('0' + (p.index & 3));
}
inline bool ControlOk(std::string_view s) noexcept {
    if (s.size() != 8) return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

// The session.ini values of one game (as text, empty when the key is absent) and what else its file says.
struct Raw {
    int player = 0;
    std::string_view rect, input, pad, control;
    int volume = 100;
    bool settings = false;
    bool host = false, guest = false;          // role
    bool sandbox = false, second_instance = false;  // sandbox_saves= set, second_instance=1
};
// The checked values. On a problem out->player is 0 (every split branch off) and *why says what is wrong; the one exception is
// split_settings on a game it is not for, which only drops itself (*why set, the result true): a redirected settings.cfg must
// never reach a guest or a redirected game.
inline bool Check(const Raw& r, SplitConfig* out, const char** why) noexcept {
    SplitConfig c;
    const char* w = nullptr;
    if (r.player == 0) {
        *out = c;
        *why = nullptr;
        return true;
    }
    if (r.player < 1 || r.player > kMaxPlayers) w = "split_player must be 1 to 4";
    else if (!r.host && !r.guest) w = "split screen needs role=host or role=guest";
    else if (!ParseRect(r.rect, &c.rect)) w = "split_rect must be x,y,w,h with w 640 to 16384 and h 360 to 8640";
    else if (!ParseInput(r.input, &c.input)) w = "split_input must be kbm or pad";
    else if (!ParsePad(r.pad.empty() ? std::string_view("none") : r.pad, &c.pad)) w = "split_pad must be none, xinput:0 to xinput:3 or ps:0 to ps:3";
    else if (c.input == Input::kbm && c.pad.kind != PadKind::none) w = "split_input=kbm needs split_pad=none";
    else if (r.volume < 0 || r.volume > 100) w = "split_volume must be 0 to 100";
    else if (!r.control.empty() && !ControlOk(r.control)) w = "split_control must be 8 lower-case hex digits";
    if (w) {
        *out = SplitConfig{};
        *why = w;
        return false;
    }
    c.player = r.player;
    c.volume = r.volume;
    for (std::size_t i = 0; i < r.control.size() && i < 8; ++i) c.control[i] = r.control[i];
    if (r.settings) {
        if (r.player == 1 && r.host && !r.sandbox && !r.second_instance) c.settings = true;
        else w = "split_settings is only for player 1 on the real save (role=host, no sandbox_saves, no second_instance)";
    }
    *out = c;
    *why = w;
    return true;
}

}  // namespace st::split
