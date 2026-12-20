// Round 40 (native UI, docs/coop-session.md "Notices as native info-log lines"): the pure part of the co-op notices. The
// custom banner box (overlay.cpp DrawCoopBanner) is a developer view now (session.ini overlay_banners=1); a player sees each
// situation the banner used to show as ONE line in the game's own info log (native_ui.hpp) when it starts, and where useful
// one when it ends. This header holds the event channel (a situation is its stable text: no live counters, so it never
// posts again while it lasts; a flapping situation posts once in kRepostMs), the stable texts of the situations whose banner
// text counts (the guest's / the host's session notices, the partner's cutscene), the boss health steps (75 / 50 / 25 %
// and defeated instead of every 20 s) and the hold-to-accept gate of the late-join offer. No game call here.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "loc_rules.hpp"  // round 48 (M14 G124): the formats by the game's language

namespace st::notice::rules {

// ---------------------------------------------------------------- the event channel
// One source of notices (the guest's / the host's session chain, the partner's scene, ...): one situation at a time, named
// by its stable text ("" none). A new text posts it; the same text never again while it lasts, nor within kRepostMs of its
// last post (a situation that flaps off for a moment and back); the situation's end text posts when the channel goes quiet
// (no new situation in its place) after it lasted at least kEndMinMs.
inline constexpr double kRepostMs = 30000;
inline constexpr double kEndMinMs = 1000;
inline constexpr std::size_t kTextCap = 200;

inline std::uint64_t TextKey(const char* s) noexcept {
    if (!s || !*s) return 0;
    std::uint64_t h = 1469598103934665603ull;  // FNV-1a
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p; ++p) h = (h ^ *p) * 1099511628211ull;
    return h ? h : 1;
}

struct Channel {
    std::uint64_t key = 0;     // the situation now (0 none)
    double since = 0;          // when it began
    char end[kTextCap] = {};   // its end text ("" none)
    static constexpr int kRecent = 8;
    std::uint64_t recent[kRecent] = {};  // the texts posted lately and when
    double recent_ms[kRecent] = {};
    int next = 0;
};

enum class Act : std::uint8_t { none, start, start_quiet, end };
struct StepOut {
    Act act = Act::none;          // start: post `post`; start_quiet: a new situation not posted (posted < kRepostMs ago); end: post `post`
    const char* post = nullptr;   // the line to post (points into the call's text or the channel's end buffer: use before the next Step)
    bool ended = false;           // the previous situation is over (whatever is posted)
};

// One step of a channel: the situation now (`text`, "" / nullptr none) and what to post when it ends (`end`, "" none).
// `scratch` receives the end text when the channel posts one (kTextCap bytes).
inline StepOut Step(Channel& c, const char* text, const char* end, double now, char (&scratch)[kTextCap]) noexcept {
    StepOut o;
    const std::uint64_t k = TextKey(text);
    if (k == c.key) return o;
    o.ended = c.key != 0;
    if (k == 0) {
        if (c.key && c.end[0] && now - c.since >= kEndMinMs) {
            std::snprintf(scratch, kTextCap, "%s", c.end);
            o.act = Act::end, o.post = scratch;
        }
        c.key = 0, c.end[0] = 0, c.since = now;
        return o;
    }
    c.key = k, c.since = now;
    std::snprintf(c.end, sizeof(c.end), "%s", end ? end : "");
    for (int i = 0; i < Channel::kRecent; ++i)
        if (c.recent[i] == k && now - c.recent_ms[i] < kRepostMs) {
            o.act = Act::start_quiet;
            return o;
        }
    c.recent[c.next] = k, c.recent_ms[c.next] = now;
    c.next = (c.next + 1) % Channel::kRecent;
    o.act = Act::start, o.post = text;
    return o;
}

// ---------------------------------------------------------------- the stable texts
inline const char* Name(const char* n, const char* fallback) noexcept { return n && n[0] ? n : fallback; }

// The partner's cutscene (scene_sync.cpp's banner without its seconds): held "<n> is in a cutscene: you wait until it ends
// (at most 60 s)" (hold_max_s > 0; 0: no "at most"), released by Keep playing / the cap "<n> is in a cutscene: you keep
// playing", else "<n> is in a cutscene". The end of a held one: "<n>'s cutscene is over: you go on".
inline void CutEventText(const char* name, bool held, bool kept, int hold_max_s, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    const char* n = Name(name, loc::Text(loc::Msg::Your_partner));
    if (held && hold_max_s > 0) std::snprintf(out, cap, loc::Text(loc::Msg::cut_held_max), n, hold_max_s);
    else if (held) std::snprintf(out, cap, loc::Text(loc::Msg::cut_held), n);
    else if (kept) std::snprintf(out, cap, loc::Text(loc::Msg::cut_kept), n);
    else std::snprintf(out, cap, loc::Text(loc::Msg::cut_plain), n);
}
inline void CutEndText(const char* name, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    std::snprintf(out, cap, loc::Text(loc::Msg::cut_end), Name(name, loc::Text(loc::Msg::Your_partner)));
}
// Round 18 (B1, the dead-copy escape): the guest's copy of the host's cutscene could not play: "... you wait until it ends" (the
// request dropped, held behind his cut) or, after the fallback (back to the title), "... you went back to the title and joined again".
inline void CutDeadText(const char* name, bool quit, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    std::snprintf(out, cap, loc::Text(quit ? loc::Msg::cut_dead_quit : loc::Msg::cut_dead_wait), Name(name, loc::Text(loc::Msg::the_host)));
}

// The guest's session notices (coop_session.cpp BuildView), each without its live part.
enum class GuestEv : std::uint8_t {
    none,
    link_lost,        // "Connection to <host> lost: reconnecting" (end: "Connection to <host> is back")
    host_title,       // "<Host> is at the title screen"
    story_wait,       // "Syncing story with <host>: their save loads when you are clear" (the gate's wait and its load)
    story_countdown,  // "Syncing story with <host>: their save loads in <n> s" (n: the countdown's whole length)
    follow_wait,      // "Waiting for <host> to save: you follow their story then"
    retry,            // "<Host> retried from a checkpoint: you rejoin them"
    other_save,       // "<Host> loaded another save: you follow them"
    late_join,        // "You joined while <host> was playing: hold F or the pad's X to teleport to them"
};
inline void GuestEventText(GuestEv e, const char* host, int secs, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    out[0] = 0;
    const char* h = Name(host, loc::Text(loc::Msg::the_host));
    const char* H = Name(host, loc::Text(loc::Msg::The_host));
    switch (e) {
        case GuestEv::none: return;
        case GuestEv::link_lost: std::snprintf(out, cap, loc::Text(loc::Msg::g_link_lost), h); return;
        case GuestEv::host_title: std::snprintf(out, cap, loc::Text(loc::Msg::g_host_title), H); return;
        case GuestEv::story_wait: std::snprintf(out, cap, loc::Text(loc::Msg::g_story_wait), h); return;
        case GuestEv::story_countdown: std::snprintf(out, cap, loc::Text(loc::Msg::g_story_countdown), h, secs > 0 ? secs : 0); return;
        case GuestEv::follow_wait: std::snprintf(out, cap, loc::Text(loc::Msg::g_follow_wait), h); return;
        case GuestEv::retry: std::snprintf(out, cap, loc::Text(loc::Msg::g_retry), H); return;
        case GuestEv::other_save: std::snprintf(out, cap, loc::Text(loc::Msg::g_other_save), H); return;
        case GuestEv::late_join: std::snprintf(out, cap, loc::Text(loc::Msg::g_late_join), h); return;
    }
}
inline void LinkBackText(const char* host, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    std::snprintf(out, cap, loc::Text(loc::Msg::link_back), Name(host, loc::Text(loc::Msg::the_host)));
}

// The host's session notices.
enum class HostEv : std::uint8_t {
    none,
    send_failed,      // "Your save could not be sent to <partner>: <why>"
    joining,          // "<Partner> is joining: sending your save" (the offer, its stream and her load)
    first_save,       // "Your partner joins at your first save"
    follow_save,      // "Saving so <partner> follows your story"
    follow_next,      // "<Partner> follows your story at your next save"
    in_world,         // "<Partner> is in your world"
    connected,        // "<Partner> connected: they join when you start the game"
};
inline void HostEventText(HostEv e, const char* partner, const char* why, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    out[0] = 0;
    const char* p = Name(partner, loc::Text(loc::Msg::your_partner));
    const char* P = Name(partner, loc::Text(loc::Msg::Your_partner));
    switch (e) {
        case HostEv::none: return;
        case HostEv::send_failed: std::snprintf(out, cap, loc::Text(loc::Msg::h_send_failed), p, why && why[0] ? why : "?"); return;
        case HostEv::joining: std::snprintf(out, cap, loc::Text(loc::Msg::h_joining), P); return;
        case HostEv::first_save: std::snprintf(out, cap, "%s", loc::Text(loc::Msg::h_first_save)); return;
        case HostEv::follow_save: std::snprintf(out, cap, loc::Text(loc::Msg::h_follow_save), p); return;
        case HostEv::follow_next: std::snprintf(out, cap, loc::Text(loc::Msg::h_follow_next), P); return;
        case HostEv::in_world: std::snprintf(out, cap, loc::Text(loc::Msg::h_in_world), P); return;
        case HostEv::connected: std::snprintf(out, cap, loc::Text(loc::Msg::h_connected), P); return;
    }
}

// Both: a game-version mismatch, the session off / stopped (g_off: "stopped: <reason>" after an emergency stop).
inline void VersionText(const char* a, const char* b, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    std::snprintf(out, cap, loc::Text(loc::Msg::version), a && a[0] ? a : "?", b && b[0] ? b : "?");
}
inline void SessionOffText(const char* off, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    out[0] = 0;
    if (!off || !off[0]) return;
    if (std::strncmp(off, "stopped: ", 9) == 0) std::snprintf(out, cap, loc::Text(loc::Msg::session_stopped), off + 9);
    else std::snprintf(out, cap, loc::Text(loc::Msg::session_off), off);
}

// ---------------------------------------------------------------- boss health steps
// The host's boss on the guest ("<host>'s Cliff"): a line when its health first falls to 75, 50 or 25 % or below, and one
// when it reaches 0 ("defeated"); the first known value is the baseline (a fight joined at 60 % says nothing until 50 %), a
// fall past several steps at once posts the lowest one, a rise (a phase's refill) posts nothing. Reset for each fight.
struct HealthSteps {
    int band = -1;  // the lowest step posted or the baseline's (100, 75, 50, 25, 0); -1 none yet
    void Reset() noexcept { band = -1; }
    static int BandOf(int pct) noexcept { return pct <= 0 ? 0 : pct <= 25 ? 25 : pct <= 50 ? 50 : pct <= 75 ? 75 : 100; }
    // The step to post now (75, 50, 25, 0) or -1.
    int Step(int pct) noexcept {
        if (pct < 0) return -1;
        const int b = BandOf(pct);
        if (band < 0) {
            band = b;
            return -1;
        }
        if (b >= band) return -1;
        band = b;
        return b;
    }
};
inline void HealthStepText(const char* host, const char* boss, int step, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    const char* h = Name(host, "Host");
    const char* b = boss && boss[0] ? boss : "boss";
    if (step <= 0) std::snprintf(out, cap, "%s's %s: defeated", h, b);
    else std::snprintf(out, cap, "%s's %s: %d%% health left", h, b, step);
}

// ---------------------------------------------------------------- hold to accept
// The late-join offer (and any like it): accepted once F / the pad's X has been held for hold_ms while it may be taken; a
// release (or a moment it may not be taken) starts the count again.
struct HoldAccept {
    double since = -1;
    void Reset() noexcept { since = -1; }
    bool Step(bool down, bool can, double now, double hold_ms) noexcept {
        if (!down || !can) {
            since = -1;
            return false;
        }
        if (since < 0) since = now;
        if (now - since >= hold_ms) {
            since = -1;
            return true;
        }
        return false;
    }
};

// ---------------------------------------------------------------- the ride prompt's line (ride_together.cpp)
// "Hold X / F to ride with <partner>" posts when the prompt opens: for a new vehicle / partner (key) at once; for the same
// one only on a new approach (the prompt was closed for more than kPromptAwayMs) and not within kPromptRepostMs of its last
// post. The prompt re-opening as Sam steps in and out of range posts nothing (native_ui's own 10 s dedupe was all before).
inline constexpr double kPromptRepostMs = 60000, kPromptAwayMs = 30000;
struct PromptLine {
    std::uint64_t key = 0;   // the vehicle and partner last posted for (0 none)
    double posted_ms = 0;
};
// `away_ms`: how long the prompt was closed before this opening (a large value for the first).
inline bool PromptPost(PromptLine& p, std::uint64_t key, double away_ms, double now) noexcept {
    const bool post = p.key == 0 || key != p.key || (away_ms > kPromptAwayMs && now - p.posted_ms >= kPromptRepostMs);
    if (post) {
        p.key = key;
        p.posted_ms = now;
    }
    return post;
}

}  // namespace st::notice::rules
