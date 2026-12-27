// Split screen, the pure part: the split_* keys of session.ini (one game per player, both on this PC) parsed and checked, for the
// mod's config and for the values the launcher changes while the games run (stcoop/split_control.hpp), which picture sizes ds.exe
// takes at start-up, which window may have the keyboard, and when a shared cutscene makes the two halves one screen. No Windows, no game code: used by the mod and by the launcher,
// unit-tested in tests/split_rules_tests.cpp.
//
//   split_player=1..4            this game belongs to a split session, and to that player. Absent: every split branch is off
//   split_rect=x,y,w,h           the window's exact place in physical pixels of the virtual desktop (x and y may be negative)
//   split_input=kbm|pad          what this player uses
//   split_pad=none|xinput:0..3|ps:0..3   the controller at the start (kbm goes with none only)
//   split_volume=0..100          this game's sound in percent
//   split_audio={0.0.0.00000000}.{guid}   the output device this game plays on (absent: the Windows default)
//   split_audio_peer=...         the same for player 1's game, in player 2's file only as information: on one device the shared cutscene
//                                is heard once (player 2 silent), on two devices each player hears his own
//   split_control=<8 lower-case hex>     the name of the launcher's shared control block
//   split_settings=1             player 1 on the real save only: the game's settings.cfg alone is redirected
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

#include "stcoop/split_control.hpp"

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
    char audio[56] = {};       // output device id; empty: the Windows default
    char audio_peer[56] = {};  // the other game's (player 1's, for player 2); empty: the Windows default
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

// A Windows output device's id as IMMDevice::GetId gives it: {0.0.0.00000000}.{8-4-4-4-12 hex digits}, 55 characters.
inline bool AudioIdOk(std::string_view s) noexcept {
    constexpr std::string_view shape = "{0.0.0.00000000}.{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}";
    if (s.size() != shape.size()) return false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (shape[i] == 'x' ? !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) : c != shape[i]) return false;
    }
    return true;
}

// The session.ini values of one game (as text, empty when the key is absent) and what else its file says.
struct Raw {
    int player = 0;
    std::string_view rect, input, pad, control, audio, audio_peer;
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
    else if ((!r.audio.empty() && !AudioIdOk(r.audio)) || (!r.audio_peer.empty() && !AudioIdOk(r.audio_peer))) w = "split_audio and split_audio_peer must be a Windows output device id";
    if (w) {
        *out = SplitConfig{};
        *why = w;
        return false;
    }
    c.player = r.player;
    c.volume = r.volume;
    for (std::size_t i = 0; i < r.control.size() && i < 8; ++i) c.control[i] = r.control[i];
    for (std::size_t i = 0; i < r.audio.size() && i < 55; ++i) c.audio[i] = r.audio[i];
    for (std::size_t i = 0; i < r.audio_peer.size() && i < 55; ++i) c.audio_peer[i] = r.audio_peer[i];
    if (r.settings) {
        if (r.player == 1 && r.host && !r.sandbox && !r.second_instance) c.settings = true;
        else w = "split_settings is only for player 1 on the real save (role=host, no sandbox_saves, no second_instance)";
    }
    *out = c;
    *why = w;
    return true;
}

// ---- the picture sizes ds.exe takes (its boot check 0x14262E760 of <game>\settings.cfg, and the size rule 0x1419A7020)
struct Size {
    int w = 0, h = 0;
    bool operator==(const Size& o) const { return w == o.w && h == o.h; }
};
// 0x1419A7020, with its own single-precision arithmetic: 16:9 up to 21:9, and one of six heights.
inline bool RenderSizeOk(Size r) noexcept {
    if (r.w <= 0 || r.h <= 0) return false;
    const float aspect = static_cast<float>(r.w) / static_cast<float>(r.h);
    if (!(1.7777778f <= aspect && aspect <= 2.3333333f)) return false;
    for (int h : {720, 900, 1080, 1440, 2160, 4320})
        if (h == r.h && static_cast<int>(static_cast<float>(h) * aspect) == r.w) return true;
    return false;
}
// The whole boot check for a windowed game (window_mode 1). `window` is what settings.cfg says (window_left, window_top and the
// size up to window_right / window_bottom); `desktop` is the size of the whole virtual desktop (SM_CXVIRTUALSCREEN and
// SM_CYVIRTUALSCREEN). When this says no, the game shows "Invalid Graphics Configration. Window Setting Ignore" for ten seconds
// and starts with its own defaults, in fullscreen, over the other player's window.
// So the window in the file must not be smaller than the picture: a pane of 960x540 with a 1280x720 picture must not be written
// there (SettingsWindow; the mod shrinks the window to split_rect once it runs).
inline bool BootAccepts(Size render, const Rect& window, Size desktop) noexcept {
    if (!RenderSizeOk(render)) return false;
    // -1 is the game's own "not set": one such edge and it ignores all four
    if (window.x == -1 || window.y == -1 || window.x + window.w == -1 || window.y + window.h == -1) return false;
    if (render.w > desktop.w || render.h > desktop.h || window.w > desktop.w || window.h > desktop.h) return false;
    if (render.w > window.w || render.h > window.h) return false;
    return !(render == desktop);
}
// The window for settings.cfg: the pane's place with the picture's size, moved back inside the virtual desktop when it would hang
// over the edge. BootAccepts still has the last word (a picture as large as the whole desktop fits nowhere).
inline Rect SettingsWindow(const Rect& pane, Size render, const Rect& desktop) noexcept {
    const auto fit = [](int at, int len, int lo, int span) {
        if (at + len > lo + span) at = lo + span - len;
        if (at < lo) at = lo;
        // off the -1 that means "not set" (BootAccepts); a pixel does not matter, the mod places the window at split_rect
        for (int i = 0; i < 2 && (at == -1 || at + len == -1); ++i) ++at;
        return at;
    };
    return {fit(pane.x, render.w, desktop.x, desktop.w), fit(pane.y, render.h, desktop.y, desktop.h), render.w, render.h};
}

// ---- the values the launcher changes while the games run
struct Live {
    Input input = Input::kbm;
    Pad pad;
    int volume = 100;
    bool mute = false;
    bool operator==(const Live& o) const { return input == o.input && pad == o.pad && volume == o.volume && mute == o.mute; }
};
inline Live FromCmd(const SplitPlayerCmd& c) noexcept {
    Live l;
    l.input = c.input == 1 ? Input::pad : Input::kbm;
    l.pad.kind = c.pad_kind == 1 ? PadKind::ps : c.pad_kind == 3 ? PadKind::xinput : PadKind::none;
    l.pad.index = static_cast<std::uint8_t>(c.pad_index & 3);
    l.volume = static_cast<int>(c.volume);
    l.mute = (c.flags & kCmdMute) != 0;
    return l;
}
inline SplitPlayerCmd ToCmd(const Live& l) noexcept {
    SplitPlayerCmd c{};
    c.input = l.input == Input::pad ? 1u : 0u;
    c.pad_kind = static_cast<std::uint32_t>(l.pad.kind);
    c.pad_index = l.pad.kind == PadKind::none ? 0u : l.pad.index;
    c.volume = static_cast<std::uint32_t>(l.volume);
    c.flags = l.mute ? kCmdMute : 0u;
    return c;
}

// ---- the keyboard's window. Only one window has the keyboard at a time. With one player on keyboard and mouse it must be hers:
// a pad player's window then never becomes the active one, not by a click and not by opening. With pads only, both are plain windows.
inline bool NeverActivate(Input mine, bool other_has_kbm) noexcept { return mine == Input::pad && other_has_kbm; }

// ---- one screen: while both players are in the same story cutscene (or a full-screen story movie), player 1's picture fills the
// split area in front of player 2's window and player 2's game is silent. Player 1's game decides, from the words both games write
// into the control block (stcoop/split_control.hpp kScene*); player 2's follows the kSceneOne bit of player 1's word.
//
//   in      player 1 is in it, it is the story's or known to be shared, and player 2 is not playing on: in it as well, late, on the
//           way, held, loading or dead. Player 2 alone in one: player 1 plays, so nothing happens until he is in it
//   not in  what is one player's own: a terminal or delivery cut-in, a death, the private room (unless both are linked in it)
//   out     at once when player 1 has control, the link, the block or the other game is gone; after a second when player 2 plays on
//   kept    a gap without control between two cutscenes: a second, a black fade a little longer, a load as long as loads take
struct OneTimes {
    std::uint64_t enter = 200;     // the way in must stand this long: a state of one frame moves no window
    std::uint64_t gap = 1000;      // no cutscene and no control, for no known reason
    std::uint64_t black = 4000;    // ... under a black fade
    std::uint64_t load = 45000;    // ... in a load or an area change (it ends with control or the next cutscene; this is the last
                                   // resort, and the most all of a gap may take)
    std::uint64_t leave = 1000;    // player 2 plays on, or player 1 is in a moment of his own now
    std::uint64_t again = 3000;    // after a lost link or a stale report: how long all must be well before one screen comes back
    std::uint64_t stale = 4000;    // a report older than this is a game that hangs or is gone (it writes four a second)
};
struct OneIn {
    std::uint64_t now = 0;   // ms, any clock that only goes up
    bool block = false;      // the control block is there and valid, with two players
    bool peer = false;       // player 2's game is there and its report is fresh
    std::uint32_t p1 = 0, p2 = 0;  // the two words
};
struct OneState {
    bool on = false;
    const char* why = "not yet";   // of the last change
    std::uint64_t cand = 0, gap = 0, part = 0, leave = 0, bad = 0;  // since when (0: not now); part: the gap's present cause
    std::uint64_t part_ms = 0;     // that cause's time
};
// Is there a reason to take player 1's cutscene for one both are in?
inline bool OneShared(std::uint32_t p1, std::uint32_t p2) noexcept { return (p1 & kSceneShared) || (p2 & (kSceneShared | kSceneComing)); }
inline bool OneIsOwn(std::uint32_t p1, std::uint32_t p2) noexcept {
    return (p1 & (kSceneOwn | kSceneDeath)) || ((p1 & kSceneRoom) && !OneShared(p1, p2));
}
// Player 2 needs his half: he has control, or has a moment of his own.
inline bool OnePeerBusy(std::uint32_t p1, std::uint32_t p2) noexcept {
    if (p1 & kScenePartnerDown) return false;
    if (p2 & (kSceneComing | kSceneHeld)) return false;
    if ((p2 & kSceneIn) && !(p2 & kSceneShared) && (p2 & (kSceneOwn | kSceneRoom))) return true;
    return (p2 & kScenePlaying) != 0;
}
// One step, as often as one likes. True: *s changed between split and one screen.
inline bool OneStep(OneState* s, const OneIn& in, const OneTimes& t = {}) noexcept {
    const auto set = [&](bool on, const char* why) {
        s->cand = s->gap = s->part = s->leave = 0;
        const bool changed = s->on != on;
        s->on = on;
        if (changed) s->why = why;
        return changed;
    };
    const auto lasted = [&](std::uint64_t* since, std::uint64_t ms) {
        if (!*since) *since = in.now ? in.now : 1;
        return in.now >= *since + ms;
    };
    const char* gone = !in.block                                                ? "the control block is gone"
                       : !in.peer                                               ? "the other game is gone or does not answer"
                       : !(in.p1 & kSceneKnown) || !(in.p2 & kSceneKnown)       ? "a game does not know its state"
                       : !(in.p1 & kSceneLink) || !(in.p2 & kSceneLink)         ? "the link is lost"
                                                                                : nullptr;
    if (gone) {
        s->bad = in.now ? in.now : 1;
        return set(false, gone);
    }
    const bool in_it = (in.p1 & kSceneIn) != 0, own = in_it && OneIsOwn(in.p1, in.p2), peer_busy = OnePeerBusy(in.p1, in.p2);
    if (!s->on) {
        const bool settled = !s->bad || in.now >= s->bad + t.again;
        if (!(settled && in_it && !own && !peer_busy && ((in.p1 & kSceneStory) || OneShared(in.p1, in.p2)))) {
            s->cand = 0;
            return false;
        }
        return lasted(&s->cand, t.enter) && set(true, "a shared cutscene");
    }
    if (!in_it && (in.p1 & kScenePlaying)) return set(false, "player 1 has control");
    if (own || peer_busy) {
        if (lasted(&s->leave, t.leave)) return set(false, peer_busy ? "player 2 plays on" : "a moment of player 1 alone");
    } else {
        s->leave = 0;
    }
    if (in_it) {
        s->gap = s->part = 0;
        return false;
    }
    // Each cause has its own time from where it began: the moment between the end of a load and the next cutscene is a new gap.
    const std::uint64_t hold = (in.p1 & kSceneLoading) ? t.load : (in.p1 & kSceneBlack) ? t.black : t.gap;
    if (hold != s->part_ms) s->part = 0, s->part_ms = hold;
    const bool part = lasted(&s->part, hold), all = lasted(&s->gap, t.load);
    return (part || all) && set(false, "the cutscene is over");
}

// The largest place in `area` with the picture's shape, in the middle: the picture is stretched to its window, so a window of
// another shape would show it squeezed. On a 16:9 monitor with a 16:9 picture that is the whole monitor; what is left over
// elsewhere shows the launcher's black window behind the games. Never smaller than the player's own half (then: the half).
inline Rect OneRect(const Rect& pane, const Rect& area, Size picture) noexcept {
    if (picture.w <= 0 || picture.h <= 0 || area.w <= 0 || area.h <= 0) return pane;
    const std::int64_t aw = area.w, ah = area.h, pw = picture.w, ph = picture.h;
    std::int64_t w = aw, h = (aw * ph + pw / 2) / pw;
    if (h > ah) h = ah, w = (ah * pw + ph / 2) / ph;
    if (w > aw) w = aw;
    // a rounded picture size (1366x768 is not quite 16:9) must not leave a line of a pixel or two at the edge
    if (aw - w <= 4) w = aw;
    if (ah - h <= 4) h = ah;
    if (w <= pane.w && h <= pane.h) return pane;
    return {area.x + static_cast<int>((aw - w) / 2), area.y + static_cast<int>((ah - h) / 2), static_cast<int>(w), static_cast<int>(h)};
}
// Player 2's window while it is covered: its own place, cut to what player 1's covers, so nothing of it stands out beside his
// picture. It keeps its place when there is nothing in common (nothing to cover) or when it is covered as it is.
inline Rect UnderRect(const Rect& pane, const Rect& over) noexcept {
    const int x0 = pane.x > over.x ? pane.x : over.x, y0 = pane.y > over.y ? pane.y : over.y;
    const int x1 = pane.x + pane.w < over.x + over.w ? pane.x + pane.w : over.x + over.w, y1 = pane.y + pane.h < over.y + over.h ? pane.y + pane.h : over.y + over.h;
    if (x1 - x0 < 64 || y1 - y0 < 64) return pane;
    return {x0, y0, x1 - x0, y1 - y0};
}

}  // namespace st::split
