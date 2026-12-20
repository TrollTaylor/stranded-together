// Round 39 (M5 G48, docs/coop-session.md "The host's subtitles on the guest"): the pure part of the subtitle relay (sub_relay.cpp).
//
// SUB1 (link channel 6, its own queue; little-endian; strict decoders: the exact size, version 1, pads zero):
//   "SUB1" u8 version 1, u8 type (1 show, 2 remove), u16 seq, u32 line_no                                        (12 bytes)
//   show:   u8 kind (the host's cutscene kind: 0 none, 1 cutscene, 2 in-game cutscene, 3 movie), u8 ctx (kCtx*), u8 mode (the
//           text's subtitle mode, LocalizedTextResource +0x2A), u8 0, u32 p5, u32 p6 (the request's two floats, as bits), u8 key[16]
//           (the request's 16-byte key: the HUD's line id, MsgRemoveSubtitle names it), u8 text_guid[16], u8 speaker_guid[16],
//           u16 text_len (<= kMaxText), u8 speaker_len (<= kMaxSpeaker), u8 0, then the text bytes and the speaker's bytes (the
//           game's own text form, as the host's LocalizedTextResource holds it: his language)                     (76 + n)
//   remove: u8 key[16]                                                                                              (28 bytes)
// The guest's decision (Decide), the duplicate book (her own game asked for the same text lately), the pool slot pick and the
// fallback removal are here too; nothing here touches the game.
// Round 18 (B3b): the log's text as UTF-8 (TextForLog). The design's font check (skip a host line whose script her game's language
// has no font for) was dropped: run 20261219-204028-two-games-sub-relay-language showed a Kana + Han line drawn as glyphs in an
// English guest game's own subtitles (critique C11: a wrongly hidden line is worse than one drawn with boxes, and none are boxes).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "loc_rules.hpp"

namespace st::subrules {

inline constexpr std::uint8_t kVersion = 1;
inline constexpr std::uint8_t kTypeShow = 1, kTypeRemove = 2;
inline constexpr std::size_t kHead = 12, kShowHead = 76, kRemoveSize = 28;
inline constexpr std::size_t kMaxText = 320, kMaxSpeaker = 64;
inline constexpr std::size_t kMaxSize = kShowHead + kMaxText + kMaxSpeaker;  // 460
// ctx bits
inline constexpr std::uint8_t kCtxRadio = 1;      // the host's DSGameState had CallingRadio (bit 27), current or requested
inline constexpr std::uint8_t kCtxCut = 2;        // the text was cut to kMaxText (at a character boundary)
inline constexpr std::uint8_t kCtxHostHeld = 4;   // reserved: never set by this build (decoders refuse it)
inline constexpr std::uint8_t kCtxKnown = kCtxRadio | kCtxCut;
inline constexpr std::uint64_t kGsCallingRadio = 1ull << 27;
// The text's subtitle mode (LocalizedTextResource +0x2A, read by 0x141DEBC10): 1 always shown, 2 never, else the player's option.
inline constexpr std::uint8_t kModeDefault = 0, kModeAlways = 1, kModeNever = 2;

struct ShowMsg {
    std::uint16_t seq = 0;
    std::uint32_t line_no = 0;
    std::uint8_t kind = 0, ctx = 0, mode = 0;
    std::uint32_t p5 = 0, p6 = 0;
    std::uint8_t key[16] = {}, text_guid[16] = {}, speaker_guid[16] = {};
    std::uint16_t text_len = 0;
    std::uint8_t speaker_len = 0;
    std::uint8_t text[kMaxText] = {};
    std::uint8_t speaker[kMaxSpeaker] = {};
};
struct RemoveMsg {
    std::uint16_t seq = 0;
    std::uint32_t line_no = 0;
    std::uint8_t key[16] = {};
};

namespace detail {
inline void P8(std::uint8_t* b, std::size_t& o, std::uint8_t v) noexcept { b[o++] = v; }
inline void P16(std::uint8_t* b, std::size_t& o, std::uint16_t v) noexcept {
    b[o++] = static_cast<std::uint8_t>(v), b[o++] = static_cast<std::uint8_t>(v >> 8);
}
inline void P32(std::uint8_t* b, std::size_t& o, std::uint32_t v) noexcept {
    for (int i = 0; i < 4; ++i) b[o++] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline void PB(std::uint8_t* b, std::size_t& o, const std::uint8_t* s, std::size_t n) noexcept {
    if (n) std::memcpy(b + o, s, n);
    o += n;
}
inline std::uint8_t G8(const std::uint8_t* b, std::size_t& o) noexcept { return b[o++]; }
inline std::uint16_t G16(const std::uint8_t* b, std::size_t& o) noexcept {
    const std::uint16_t v = static_cast<std::uint16_t>(b[o] | (b[o + 1] << 8));
    o += 2;
    return v;
}
inline std::uint32_t G32(const std::uint8_t* b, std::size_t& o) noexcept {
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(b[o + i]) << (8 * i);
    o += 4;
    return v;
}
inline void GB(const std::uint8_t* b, std::size_t& o, std::uint8_t* d, std::size_t n) noexcept {
    if (n) std::memcpy(d, b + o, n);
    o += n;
}
inline void Head(std::uint8_t* b, std::size_t& o, std::uint8_t type, std::uint16_t seq, std::uint32_t line_no) noexcept {
    std::memcpy(b, "SUB1", 4);
    o = 4;
    P8(b, o, kVersion);
    P8(b, o, type);
    P16(b, o, seq);
    P32(b, o, line_no);
}
// The header; false when it is not a SUB1 version 1 of `type`.
inline bool ReadHead(const std::uint8_t* b, std::size_t n, std::uint8_t type, std::uint16_t& seq, std::uint32_t& line_no) noexcept {
    if (!b || n < kHead || std::memcmp(b, "SUB1", 4) != 0 || b[4] != kVersion || b[5] != type) return false;
    std::size_t o = 6;
    seq = G16(b, o);
    line_no = G32(b, o);
    return true;
}
}  // namespace detail

// The message's type (kTypeShow / kTypeRemove), 0 when it is not a SUB1 version 1 header.
inline std::uint8_t TypeOf(const std::uint8_t* b, std::size_t n) noexcept {
    if (!b || n < kHead || std::memcmp(b, "SUB1", 4) != 0 || b[4] != kVersion) return 0;
    return b[5] == kTypeShow || b[5] == kTypeRemove ? b[5] : 0;
}

inline std::size_t EncodeShow(const ShowMsg& m, std::uint8_t* b, std::size_t cap) noexcept {
    if (m.text_len > kMaxText || m.speaker_len > kMaxSpeaker || m.kind > 3 || (m.ctx & ~kCtxKnown)) return 0;
    const std::size_t n = kShowHead + m.text_len + m.speaker_len;
    if (!b || cap < n) return 0;
    std::size_t o = 0;
    detail::Head(b, o, kTypeShow, m.seq, m.line_no);
    detail::P8(b, o, m.kind);
    detail::P8(b, o, m.ctx);
    detail::P8(b, o, m.mode);
    detail::P8(b, o, 0);
    detail::P32(b, o, m.p5);
    detail::P32(b, o, m.p6);
    detail::PB(b, o, m.key, 16);
    detail::PB(b, o, m.text_guid, 16);
    detail::PB(b, o, m.speaker_guid, 16);
    detail::P16(b, o, m.text_len);
    detail::P8(b, o, m.speaker_len);
    detail::P8(b, o, 0);
    detail::PB(b, o, m.text, m.text_len);
    detail::PB(b, o, m.speaker, m.speaker_len);
    return o;
}

inline bool DecodeShow(const std::uint8_t* b, std::size_t n, ShowMsg& m) noexcept {
    ShowMsg t;
    if (n < kShowHead || n > kMaxSize || !detail::ReadHead(b, n, kTypeShow, t.seq, t.line_no)) return false;
    std::size_t o = kHead;
    t.kind = detail::G8(b, o);
    t.ctx = detail::G8(b, o);
    t.mode = detail::G8(b, o);
    if (detail::G8(b, o) != 0 || t.kind > 3 || (t.ctx & ~kCtxKnown)) return false;
    t.p5 = detail::G32(b, o);
    t.p6 = detail::G32(b, o);
    detail::GB(b, o, t.key, 16);
    detail::GB(b, o, t.text_guid, 16);
    detail::GB(b, o, t.speaker_guid, 16);
    t.text_len = detail::G16(b, o);
    t.speaker_len = detail::G8(b, o);
    if (detail::G8(b, o) != 0 || t.text_len > kMaxText || t.speaker_len > kMaxSpeaker) return false;
    if (n != kShowHead + t.text_len + t.speaker_len) return false;
    detail::GB(b, o, t.text, t.text_len);
    detail::GB(b, o, t.speaker, t.speaker_len);
    m = t;
    return true;
}

inline std::size_t EncodeRemove(const RemoveMsg& m, std::uint8_t* b, std::size_t cap) noexcept {
    if (!b || cap < kRemoveSize) return 0;
    std::size_t o = 0;
    detail::Head(b, o, kTypeRemove, m.seq, m.line_no);
    detail::PB(b, o, m.key, 16);
    return o;
}

inline bool DecodeRemove(const std::uint8_t* b, std::size_t n, RemoveMsg& m) noexcept {
    RemoveMsg t;
    if (n != kRemoveSize || !detail::ReadHead(b, n, kTypeRemove, t.seq, t.line_no)) return false;
    std::size_t o = kHead;
    detail::GB(b, o, t.key, 16);
    m = t;
    return true;
}

// The longest prefix of the game's text bytes (a byte per character; 0x01 + two bytes for one beyond a byte; a UTF-8 lead byte
// and its continuation bytes kept whole) that fits `cap` without cutting a character; stops at a 0 byte.
inline std::size_t CutText(const std::uint8_t* b, std::size_t n, std::size_t cap) noexcept {
    std::size_t i = 0;
    while (b && i < n && b[i]) {
        std::size_t k = 1;
        const std::uint8_t c = b[i];
        if (c == 1) k = 3;
        else if (c >= 0xF0) k = 4;
        else if (c >= 0xE0) k = 3;
        else if (c >= 0xC0) k = 2;
        if (i + k > n || i + k > cap) break;
        i += k;
    }
    return i;
}

// ---------------------------------------------------------------- the guest's decision
enum class Why : std::uint8_t {
    shown = 0,
    empty,       // no text
    never,       // the text's mode says never shown (2)
    her_cut,     // her own game is in a cutscene or movie (it shows its own lines)
    dup,         // her own game asked for the same text in the last kDupWindowMs (she has it already)
    field,       // the host is in the field (no cutscene, no radio call) and she is not held behind him: his field lines are his
    loading,     // her game is loading
    no_ui,       // no usable subtitle owner in her game (the player's +0xD0 object, its vtable checked) or the native path is off
    pool_busy,   // every fake text resource was used in the last kSlotMinAgeMs
};
inline const char* WhyText(Why w) noexcept {
    switch (w) {
        case Why::shown: return "shown";
        case Why::empty: return "no text";
        case Why::never: return "the text's mode is 'never shown'";
        case Why::her_cut: return "her own game is in a cutscene (it shows its own lines)";
        case Why::dup: return "her own game showed the same text just now";
        case Why::field: return "a field line of the host's (no cutscene, no radio call) while she is not held";
        case Why::loading: return "her game is loading";
        case Why::no_ui: return "no native subtitle path in her game";
        case Why::pool_busy: return "every text slot is still in use";
    }
    return "?";
}

struct ShowIn {
    std::uint16_t text_len = 0;
    std::uint8_t mode = 0;
    std::uint8_t host_kind = 0;  // the host's cutscene kind (0 none)
    bool radio = false;          // the host's radio call
    bool held = false;           // she is held behind the host's cutscene / section (scene::GetView().hold)
    int her_kind = 0;            // her own cutscene kind (0 none)
    // Round 19 (B3, sub_stall_show): her cutscene state really plays something of her own (HerLive below). false: a stalled,
    // rootless cutscene state that draws nothing (the r19 tester's black): her_kind no longer refuses the line. Default true:
    // the v1.0.14 rule (any non-zero her_kind refuses).
    bool her_live = true;
    bool dup = false;
    bool loading = false;
    bool ui = false;
    bool slot = true;
};
inline Why Decide(const ShowIn& in) noexcept {
    if (!in.text_len) return Why::empty;
    if (in.mode == kModeNever) return Why::never;
    if (in.her_kind != 0 && in.her_live) return Why::her_cut;
    if (in.dup) return Why::dup;
    if (in.host_kind == 0 && !in.radio && !in.held) return Why::field;
    if (in.loading) return Why::loading;
    if (!in.ui) return Why::no_ui;
    if (!in.slot) return Why::pool_busy;
    return Why::shown;
}

// Round 19 (B3, sub_stall_show; docs/coop-session.md "The host's subtitles on the guest"): whether her game's cutscene state
// really plays something of her own, so its own subtitles run and the host's relayed line must not go on top. Her cutscene
// kind is 1 for ANY Cutscene state, including a stalled rootless one that draws nothing (the r19 tester's 150 s black: all 14
// of the host's lines refused "her own game is in a cutscene" while her game showed none of its own). Live when any of:
//   the rule off (v1.0.14), no cutscene state at all (kind 0: her_cut does not apply anyway), a movie or an in-game cutscene
//   (kind 3 / 2: they need no root GUID on Sam and may be silent for long: critique K17), a root sequence GUID here, Sam bound
//   to a sequence, her own subtitle request in the last kOwnLiveMs, her followed copy started under kCopyStreamMs ago (a copy
//   streaming in), the rootless state younger than kRootlessLiveMs or of unknown age, or the presence linked while the rootless
//   state is younger than kLinkedLiveMs (the 4-6 s rootless gap between two of her own chained networks, the host ~1 s ahead).
// Else (a rootless, unbound Cutscene state, no line of hers for 4 s, 3 s old, or 8 s old while linked): not live.
// Review fix (r19): "linked" alone is no longer live: the presence's episode stays linked for as long as both games' cutscene
// kinds are non-zero (scene_sync's Presence), so in the tester's real stall (cut_follow=1: her copy linked at 686.5 s, her kind
// non-zero to 966 s) it was true through the whole black and every host line was still refused.
inline constexpr double kOwnLiveMs = 4000, kCopyStreamMs = 6000, kRootlessLiveMs = 3000, kLinkedLiveMs = 8000;
struct LiveIn {
    bool rule_on = true;           // sub_stall_show=1
    int kind = 0;                  // her cutscene kind (scene_rules Kind: 0 none, 1 cutscene, 2 in-game cutscene, 3 movie)
    bool root = false;             // a non-zero root sequence GUID read from her Sam
    bool bound = false;            // her Sam bound to a sequence
    bool linked = false;           // the presence's episode linked (live only while the rootless state is under kLinkedLiveMs)
    double now = 0;
    double own_ms = -1;            // her game's last own subtitle request (local clock; < 0 none)
    double copy_ms = -1;           // her running followed copy's start (local clock; < 0 none running)
    double rootless_since = -1;    // this rootless cutscene state began (local clock; < 0 unknown)
};
enum class Live : std::uint8_t { off, none, movie, ingame, root, bound, linked, own_line, copy_streams, rootless_young, stalled };
inline Live HerLiveWhy(const LiveIn& in) noexcept {
    if (!in.rule_on) return Live::off;
    if (in.kind == 0) return Live::none;
    if (in.kind == 3) return Live::movie;
    if (in.kind == 2) return Live::ingame;
    if (in.root) return Live::root;
    if (in.bound) return Live::bound;
    if (in.own_ms >= 0 && in.now - in.own_ms < kOwnLiveMs) return Live::own_line;
    if (in.copy_ms >= 0 && in.now - in.copy_ms < kCopyStreamMs) return Live::copy_streams;
    if (in.rootless_since < 0 || in.now - in.rootless_since < kRootlessLiveMs) return Live::rootless_young;
    if (in.linked && in.now - in.rootless_since < kLinkedLiveMs) return Live::linked;
    return Live::stalled;
}
inline bool HerLive(const LiveIn& in) noexcept { return HerLiveWhy(in) != Live::stalled; }
inline const char* LiveText(Live l) noexcept {
    switch (l) {
        case Live::off: return "the stall rule off";
        case Live::none: return "no cutscene state";
        case Live::movie: return "a movie plays";
        case Live::ingame: return "an in-game cutscene plays";
        case Live::root: return "a root sequence plays";
        case Live::bound: return "her Sam is bound to a sequence";
        case Live::linked: return "linked with the host's, rootless under 8 s";
        case Live::own_line: return "a line of her own game's under 4 s ago";
        case Live::copy_streams: return "her followed copy started under 6 s ago";
        case Live::rootless_young: return "rootless under 3 s";
        case Live::stalled: return "nothing of hers plays";
    }
    return "?";
}

// Round 18 (B3b): the code points of the game's text bytes (UTF-8; the older 0x01 lo hi form for one beyond a byte; a byte that
// is neither counts as itself). Calls f(cp) for each; stops at a 0 byte.
template <class F>
inline void ForEachCodePoint(const std::uint8_t* b, std::size_t n, F&& f) noexcept {
    std::size_t i = 0;
    while (b && i < n && b[i]) {
        std::uint32_t cp = 0;
        std::size_t len = 0;
        if (b[i] == 1 && i + 2 < n) {
            cp = static_cast<std::uint32_t>(b[i + 1] | (b[i + 2] << 8));
            len = 3;
        } else if (!loc::NextUtf8(b + i, n - i, &cp, &len)) {
            cp = b[i];
            len = 1;
        }
        f(cp);
        i += len;
    }
}
// Round 18: the text bytes for the log as UTF-8 (orders' DecodeLocText reads a byte as a character, which turned the r18 tester's
// Russian lines into mojibake): code points as UTF-8, a newline as " / ", other controls as a space, '|' and CR dropped.
inline std::size_t TextForLog(const std::uint8_t* b, std::size_t n, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    std::size_t o = 0;
    bool full = false;
    ForEachCodePoint(b, n, [&](std::uint32_t c) {
        if (full) return;
        char u[4];
        std::size_t k = 0;
        if (c == '\n') {
            if (o + 4 > cap) { full = true; return; }
            std::memcpy(out + o, " / ", 3);
            o += 3;
            return;
        }
        if (c == '\r' || c == '|') return;
        if (c < 0x20) c = ' ';
        if (c >= 0xD800 && c <= 0xDFFF) c = '?';
        if (c > 0x10FFFF) c = '?';
        if (c < 0x80) u[k++] = static_cast<char>(c);
        else if (c < 0x800) u[k++] = static_cast<char>(0xC0 | (c >> 6)), u[k++] = static_cast<char>(0x80 | (c & 0x3F));
        else if (c < 0x10000)
            u[k++] = static_cast<char>(0xE0 | (c >> 12)), u[k++] = static_cast<char>(0x80 | ((c >> 6) & 0x3F)), u[k++] = static_cast<char>(0x80 | (c & 0x3F));
        else
            u[k++] = static_cast<char>(0xF0 | (c >> 18)), u[k++] = static_cast<char>(0x80 | ((c >> 12) & 0x3F)),
            u[k++] = static_cast<char>(0x80 | ((c >> 6) & 0x3F)), u[k++] = static_cast<char>(0x80 | (c & 0x3F));
        if (o + k + 1 > cap) { full = true; return; }
        std::memcpy(out + o, u, k);
        o += k;
    });
    out[o] = 0;
    return o;
}

// The host's side: which requests go out. Only one his game showed (the partner voice's filter did not drop it), with a text,
// not 'never shown'; at most kMaxPerSecond a second (the rest counted, not sent).
inline constexpr int kMaxPerSecond = 4;
inline bool HostRelays(bool filtered, std::uint16_t text_len, std::uint8_t mode) noexcept { return !filtered && text_len > 0 && mode != kModeNever; }
struct RateGate {
    double window_ms = -1e300;
    int n = 0;
    bool Take(double now_ms) noexcept {
        if (now_ms - window_ms >= 1000.0 || now_ms < window_ms) window_ms = now_ms, n = 0;
        if (n >= kMaxPerSecond) return false;
        ++n;
        return true;
    }
};

// ---------------------------------------------------------------- her own requests (the duplicate test)
inline constexpr double kDupWindowMs = 4000.0;
struct SeenBook {
    static constexpr int kN = 16;
    std::uint8_t guid[kN][16] = {};
    double at[kN] = {};
    int next = 0, used = 0;
    void Add(const std::uint8_t (&g)[16], double now_ms) noexcept {
        std::memcpy(guid[next], g, 16);
        at[next] = now_ms;
        next = (next + 1) % kN;
        if (used < kN) ++used;
    }
    bool Recent(const std::uint8_t (&g)[16], double now_ms) const noexcept {
        static const std::uint8_t zero[16] = {};
        if (std::memcmp(g, zero, 16) == 0) return false;
        for (int i = 0; i < used; ++i)
            if (now_ms - at[i] <= kDupWindowMs && now_ms >= at[i] && std::memcmp(guid[i], g, 16) == 0) return true;
        return false;
    }
};

// ---------------------------------------------------------------- the fake text resources and the lines on her screen
inline constexpr double kSlotMinAgeMs = 20000.0;  // a fake text resource is reused only this long after its last line
// The slot for the next line: one never used, else the one used longest ago when that is at least kSlotMinAgeMs ago; -1 none.
// last_ms[i] < 0: never used.
inline int PickSlot(const double* last_ms, int n, double now_ms) noexcept {
    int best = -1;
    for (int i = 0; i < n; ++i) {
        if (last_ms[i] < 0) return i;
        if (best < 0 || last_ms[i] < last_ms[best]) best = i;
    }
    return best >= 0 && now_ms - last_ms[best] >= kSlotMinAgeMs ? best : -1;
}

inline constexpr double kShowMaxMs = 15000.0;  // a shown line the host never removed is removed here after this long
struct OnScreen {
    static constexpr int kN = 16;
    std::uint8_t key[kN][16] = {};
    double at[kN] = {};
    std::uint32_t line[kN] = {};
    bool live[kN] = {};
    // Remembers a shown line (the oldest one is forgotten when full: its own removal still comes from the host or the cap).
    void Add(const std::uint8_t (&k)[16], std::uint32_t line_no, double now_ms) noexcept {
        int at_i = -1;
        for (int i = 0; i < kN; ++i)
            if (live[i] && std::memcmp(key[i], k, 16) == 0) at_i = i;  // the same key again: refreshed
        if (at_i < 0)
            for (int i = 0; i < kN && at_i < 0; ++i)
                if (!live[i]) at_i = i;
        if (at_i < 0) {
            at_i = 0;
            for (int i = 1; i < kN; ++i)
                if (at[i] < at[at_i]) at_i = i;
        }
        std::memcpy(key[at_i], k, 16);
        at[at_i] = now_ms;
        line[at_i] = line_no;
        live[at_i] = true;
    }
    // The host removed `k`: true (and *line_no) when it is one shown here (forgotten now).
    bool Take(const std::uint8_t (&k)[16], std::uint32_t* line_no) noexcept {
        for (int i = 0; i < kN; ++i)
            if (live[i] && std::memcmp(key[i], k, 16) == 0) {
                live[i] = false;
                if (line_no) *line_no = line[i];
                return true;
            }
        return false;
    }
    // One line shown at least kShowMaxMs ago (forgotten now), or -1.
    int Expired(double now_ms, std::uint8_t (&k)[16], std::uint32_t* line_no) noexcept {
        for (int i = 0; i < kN; ++i)
            if (live[i] && now_ms - at[i] >= kShowMaxMs) {
                live[i] = false;
                std::memcpy(k, key[i], 16);
                if (line_no) *line_no = line[i];
                return i;
            }
        return -1;
    }
    int Count() const noexcept {
        int n = 0;
        for (bool l : live) n += l ? 1 : 0;
        return n;
    }
};

// The host's keys he relayed (only those get a remove relayed).
struct SentKeys {
    static constexpr int kN = 32;
    std::uint8_t key[kN][16] = {};
    std::uint32_t line[kN] = {};
    bool live[kN] = {};
    int next = 0;
    void Add(const std::uint8_t (&k)[16], std::uint32_t line_no) noexcept {
        for (int i = 0; i < kN; ++i)
            if (live[i] && std::memcmp(key[i], k, 16) == 0) {
                line[i] = line_no;
                return;
            }
        std::memcpy(key[next], k, 16);
        line[next] = line_no;
        live[next] = true;
        next = (next + 1) % kN;
    }
    bool Take(const std::uint8_t (&k)[16], std::uint32_t* line_no) noexcept {
        for (int i = 0; i < kN; ++i)
            if (live[i] && std::memcmp(key[i], k, 16) == 0) {
                live[i] = false;
                if (line_no) *line_no = line[i];
                return true;
            }
        return false;
    }
};

inline const char* KindText(std::uint8_t kind, std::uint8_t ctx) noexcept {
    if (kind == 1) return "cutscene";
    if (kind == 2) return "in-game cutscene";
    if (kind == 3) return "movie";
    return (ctx & kCtxRadio) ? "radio call" : "field";
}

}  // namespace st::subrules
