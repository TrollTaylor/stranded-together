// Friendly visits ("friendly invasions", docs/coop-session.md "Friendly visits"): the pure part. The Steam lobby's keys and
// the visitor's filter, the host's and the visitor's state machines, why a visit ends, the visit ruleset (the keys a visit
// forces), the block list, the VIS1 message (channel 6) and the code line of the members-only lobby chat. No game memory, no
// Steam, no Windows: unit-tested in tests/visit_rules_tests.cpp; visit.cpp and steam_lobby.cpp drive it.
//
// Decisions (the user's, 2026-12-10): a host who ticks "Allow friendly visitors" (session.ini visits=1) gets random Stranded
// Together visitors with NO prompt (auto-accept); a visitor uses a "Visit someone" launch (visit=1): role guest on the
// coop-guest sandbox, the link held back at boot until a host is found. One visitor at a time (two players only: a host with
// max_players 3 is never open), one visit per visitor game run, 20 minutes by default. A host is open only in the open world,
// in a safe state (the follow save's safety test) and while no friend is linked. The per-visit secret goes over the lobby's
// members-only chat once, never in the lobby data. Spoilers: a visitor matches only hosts at the same or an earlier episode
// than its own furthest one. Friendly fire is forced off for a visit (the ruleset below).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace st::visit {

// ---------------------------------------------------------------- the lobby data (public: no secret, no code, no name)
// Every key a lobby of ours may carry. Their values are short ASCII words or numbers (LobbyValueSafe); a DST1 code or the
// 20-character secret never goes into the lobby data (anyone who lists the lobby can read it), only into the members-only chat.
inline constexpr const char kKeyMark[] = "st";            // "1": a Stranded Together lobby
inline constexpr const char kKeyBuild[] = "st_build";     // ST_BUILD_ID: the HELLO refuses any other build, so the filter is exact
inline constexpr const char kKeyEpisode[] = "st_ep";      // the host's episode (1..15), story_state::ReadNow
inline constexpr const char kKeyOpen[] = "st_open";       // "1" while the host takes a visitor
inline constexpr const char kKeySelftest[] = "st_selftest";  // "1": the visit_selftest op's own lobby (st_open is never 1 there)
inline constexpr const char* const kLobbyKeys[] = {kKeyMark, kKeyBuild, kKeyEpisode, kKeyOpen, kKeySelftest};
inline constexpr std::size_t kLobbyValueMax = 48;

inline bool IsLobbyKey(const char* key) noexcept {
    if (!key) return false;
    for (const char* k : kLobbyKeys)
        if (std::strcmp(k, key) == 0) return true;
    return false;
}

// A lobby value we put out: 1..kLobbyValueMax characters of [0-9A-Za-z.+-_], and never anything that looks like a code
// ("DST1" anywhere) or a bare 20-character Crockford word (a secret).
inline bool LobbyValueSafe(const char* v) noexcept {
    if (!v) return false;
    const std::size_t n = std::strlen(v);
    if (n == 0 || n > kLobbyValueMax) return false;
    bool all_crockford = true;
    for (std::size_t i = 0; i < n; ++i) {
        const char c = v[i];
        const bool alnum = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        if (!alnum && c != '.' && c != '+' && c != '-' && c != '_') return false;
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z'))) all_crockford = false;
        if (i + 3 < n && v[i] == 'D' && v[i + 1] == 'S' && v[i + 2] == 'T' && v[i + 3] == '1') return false;
    }
    if (n == 20 && all_crockford) return false;
    return true;
}

// The Steam lobby list filter the visitor asks for (ISteamMatchmaking AddRequestLobbyList*): string st == "1", st_build ==
// ours, st_open == "1"; numerical st_ep <= its episode limit; slots available 1; at most kResultCount results; first the close
// region (ELobbyDistanceFilter 0), then worldwide (3) when the close one lists nothing.
inline constexpr int kResultCount = 20;
inline constexpr int kDistanceClose = 0, kDistanceWorldwide = 3;
inline constexpr int kCmpEqualOrLess = -2, kCmpEqual = 0;  // ELobbyComparison

// ---------------------------------------------------------------- the spoiler filter
// The visitor's episode limit: its own furthest episode (the launcher reads it from the visitor's real save, read only, or the
// visitor picks it; session.ini visit_ep_max). 0 = not given: no host matches (never a guess that could spoil). A host's
// episode < 1 (its story could not be read): never matched either.
inline constexpr int kEpisodeMax = 15;
inline bool EpisodeAllowed(int host_episode, int visitor_limit) noexcept {
    if (visitor_limit < 1 || host_episode < 1 || host_episode > kEpisodeMax) return false;
    return host_episode <= visitor_limit;
}

// ---------------------------------------------------------------- the block list
// session.ini visit_blocked: SteamID64s (decimal) separated by commas, semicolons or blanks; only individual accounts count
// (universe 1, type 1, instance 1: the top 32 bits 0x01100001). The host never takes, and the visitor never joins, a listed id.
inline constexpr unsigned kBlockMax = 64;
inline bool IndividualId(std::uint64_t id) noexcept { return (id >> 32) == 0x01100001ull && (id & 0xFFFFFFFFull) != 0; }
// Fills out[] (up to cap) and returns how many ids were taken; bad words are skipped and counted in *bad.
inline unsigned ParseBlockList(const char* text, std::uint64_t* out, unsigned cap, unsigned* bad = nullptr) noexcept {
    unsigned n = 0, b = 0;
    if (!text) return 0;
    const char* p = text;
    while (*p) {
        while (*p == ',' || *p == ';' || *p == ' ' || *p == '\t') ++p;
        if (!*p) break;
        std::uint64_t v = 0;
        unsigned digits = 0;
        bool ok = true;
        while (*p && *p != ',' && *p != ';' && *p != ' ' && *p != '\t') {
            if (*p < '0' || *p > '9' || digits >= 20) ok = false;
            else v = v * 10 + static_cast<std::uint64_t>(*p - '0');
            ++digits;
            ++p;
        }
        if (!ok || digits != 17 || !IndividualId(v)) {
            ++b;
            continue;
        }
        bool dup = false;
        for (unsigned i = 0; i < n; ++i) dup = dup || out[i] == v;
        if (!dup && n < cap) out[n++] = v;
        else if (!dup) ++b;
    }
    if (bad) *bad = b;
    return n;
}
inline bool IsBlocked(const std::uint64_t* list, unsigned n, std::uint64_t id) noexcept {
    for (unsigned i = 0; i < n; ++i)
        if (list[i] == id) return true;
    return false;
}

// ---------------------------------------------------------------- the visitor's check of one listed lobby
// Steam's filter is a hint, never the authority: the visitor reads each listed lobby's data again and decides here.
// Steam tells a lobby's owner only to its members (GetLobbyOwner), so the owner checks run twice: before the join with the owner
// unknown (0: skipped) and after it (CheckOwner). `tried` holds lobby ids (a join that failed or timed out is not tried again).
struct LobbyView {
    std::uint64_t lobby = 0;
    std::uint64_t owner = 0;        // 0: not known (not a member yet)
    const char* mark = nullptr;     // st
    const char* build = nullptr;    // st_build
    const char* open = nullptr;     // st_open
    const char* selftest = nullptr; // st_selftest
    int episode = 0;                // st_ep (0: missing or not a number)
};
struct VisitorSide {
    const char* build = "";
    int episode_limit = 0;
    std::uint64_t self = 0;
    const std::uint64_t* blocked = nullptr;
    unsigned blocked_n = 0;
    const std::uint64_t* tried = nullptr;   // lobbies (or broker hosts) already tried in this run (a failed join, a timeout)
    unsigned tried_n = 0;
};
enum class Skip : std::uint8_t { none, not_ours, other_build, closed, selftest, spoiler, blocked, self, tried, no_owner };
inline const char* SkipName(Skip s) noexcept {
    switch (s) {
        case Skip::none: return "none";
        case Skip::not_ours: return "not ours";
        case Skip::other_build: return "another build";
        case Skip::closed: return "closed";
        case Skip::selftest: return "a selftest lobby";
        case Skip::spoiler: return "a later episode (spoiler)";
        case Skip::blocked: return "blocked";
        case Skip::self: return "our own";
        case Skip::tried: return "tried already";
        case Skip::no_owner: return "no owner";
    }
    return "?";
}
inline Skip CheckLobby(const LobbyView& v, const VisitorSide& me) noexcept {
    if (!v.mark || std::strcmp(v.mark, "1") != 0) return Skip::not_ours;
    if (!v.build || !me.build || std::strcmp(v.build, me.build) != 0) return Skip::other_build;
    if (v.selftest && std::strcmp(v.selftest, "1") == 0) return Skip::selftest;
    if (!v.open || std::strcmp(v.open, "1") != 0) return Skip::closed;
    if (v.lobby && IsBlocked(me.tried, me.tried_n, v.lobby)) return Skip::tried;
    if (v.owner) {
        if (v.owner == me.self) return Skip::self;
        if (IsBlocked(me.blocked, me.blocked_n, v.owner)) return Skip::blocked;
    }
    if (!EpisodeAllowed(v.episode, me.episode_limit)) return Skip::spoiler;
    return Skip::none;
}
// After the join (the owner is known now): never our own lobby, never a blocked host, never a lobby without an owner.
inline Skip CheckOwner(std::uint64_t owner, const VisitorSide& me) noexcept {
    if (!IndividualId(owner)) return Skip::no_owner;
    if (owner == me.self) return Skip::self;
    if (IsBlocked(me.blocked, me.blocked_n, owner)) return Skip::blocked;
    return Skip::none;
}
// A number of lobby data ("7"): 0 when missing or not 1..99.
inline int ParseEpisode(const char* s) noexcept {
    if (!s || !*s) return 0;
    int v = 0;
    for (const char* p = s; *p; ++p) {
        if (*p < '0' || *p > '9' || v > 99) return 0;
        v = v * 10 + (*p - '0');
    }
    return v >= 1 && v <= 99 ? v : 0;
}
// Which of n candidates to take: a random pick (r: any random number).
inline unsigned PickIndex(unsigned n, std::uint32_t r) noexcept { return n ? r % n : 0; }

// ---------------------------------------------------------------- why a visit ends
enum class EndReason : std::uint8_t {
    none = 0,
    timer = 1,          // the visit length is over
    host_left = 2,      // the host quit to the title, loaded another save, a New Game, a Retry: changed world
    visitor_left = 3,   // the visitor's link ended (its Quit Game)
    link_lost = 4,      // the link stayed lost
    no_show = 5,        // matched, but the visitor's link never came
    unsafe = 6,         // the host stayed in a state a visit cannot follow (a section, a boss, ...) too long
    stopped = 7,        // the mod stopped (EmergencyStop) or the game shuts down
};
inline const char* EndReasonName(EndReason r) noexcept {
    switch (r) {
        case EndReason::none: return "none";
        case EndReason::timer: return "the visit's time is up";
        case EndReason::host_left: return "the host changed world";
        case EndReason::visitor_left: return "the visitor went home";
        case EndReason::link_lost: return "the link was lost";
        case EndReason::no_show: return "the visitor never connected";
        case EndReason::unsafe: return "the host stayed where a visit cannot follow";
        case EndReason::stopped: return "the mod stopped";
    }
    return "?";
}

// ---------------------------------------------------------------- the host's state machine
// closed -> open (advertising: the lobby is joinable / the test broker's open file) -> matched (a visitor joined: the per-visit
// secret is made, sent over the members-only chat, the host's link takes it, the host's game is asked for a fresh autosave)
// -> visiting (the visitor's link is up; the timer runs once the visitor is in the world) -> ending (VISIT END sent; waiting for
// the visitor's link to close) -> cooldown -> closed. Times in ms on one clock.
enum class HostState : std::uint8_t { off, closed, open, matched, visiting, ending, cooldown };
inline const char* HostStateName(HostState s) noexcept {
    switch (s) {
        case HostState::off: return "off";
        case HostState::closed: return "closed";
        case HostState::open: return "open";
        case HostState::matched: return "matched";
        case HostState::visiting: return "visiting";
        case HostState::ending: return "ending";
        case HostState::cooldown: return "cooldown";
    }
    return "?";
}
inline constexpr double kMatchConnectMs = 90000;   // matched: the visitor's link must come within this (its game finds the code, starts the link)
inline constexpr double kLostEndMs = 60000;        // visiting: a link lost this long ends the visit
inline constexpr double kHostAwayMs = 10000;       // visiting: the host out of the world this long (a load, the title) ends it
inline constexpr double kUnsafeEndMs = 300000;     // visiting: in a state a visit cannot follow this long ends it
inline constexpr double kEndCloseMs = 10000;       // ending: the visitor's link is cut after this even if it never closed
inline constexpr double kWarnLeftMs = 120000;      // one info-log line this long before the end
inline constexpr double kOpenSettleMs = 5000;      // the open conditions held this long before the lobby opens (no flicker)

struct HostIn {
    bool visits = false;          // session.ini visits=1 (and a host, and the matchmaker usable)
    bool star = false;            // max_players > 2: never open
    bool friend_linked = false;   // a friend's link is up or held (connected, or pinned to a friend): never open
    bool in_world = false;        // the host plays in the world (not the title, not a load)
    const char* unsafe = nullptr; // the follow save's safety test (FollowSaveBlock): a reason, or nullptr when safe
    bool joined = false;          // open: a visitor joined the lobby / the broker
    bool joined_blocked = false;  // that visitor is on the block list
    bool link_connected = false;  // the visitor's link session is up
    bool visitor_in_world = false;// the visitor's GSTATE says she is in the world
};
struct HostMachine {
    HostState state = HostState::off;
    double since_ms = 0;          // in this state since
    double ok_since_ms = 0;       // closed: the open conditions held since (0: not now)
    double timer_start_ms = 0;    // visiting: the timer runs from here (0: not yet)
    double lost_since_ms = 0;     // visiting: the link not connected since (0: connected)
    double away_since_ms = 0;     // visiting: the host out of the world since
    double unsafe_since_ms = 0;   // visiting: unsafe since
    double cooldown_until_ms = 0;
    bool warned = false;
    bool ever_connected = false;  // matched / visiting: the visitor's link was up once
    EndReason reason = EndReason::none;
    unsigned visits = 0;          // visits that reached `visiting` in this run
};
enum class HostAction : std::uint8_t {
    none,
    open,        // advertise (CreateLobby / SetLobbyJoinable(true) / the broker's open file)
    close,       // stop advertising (SetLobbyJoinable(false) or LeaveLobby / the broker's file gone)
    refuse,      // a blocked visitor joined: close this lobby (and open a fresh one later)
    accept,      // a visitor joined: the per-visit secret, the code to the chat, the link's per-visit key and pin, a fresh autosave
    connected,   // the visitor's link came up: the info-log line, the visit INFO message
    timer,       // the visitor is in the world: the timer starts now
    warn,        // kWarnLeftMs before the end: one info-log line on both games
    end,         // send VISIT END (m.reason); the lobby stays closed
    finish,      // cut the visitor's link, unpin, the friend key back; cooldown starts
    reopen,      // the cooldown is over: closed again (the open rules decide)
};

inline bool HostMayOpen(const HostIn& in) noexcept {
    return in.visits && !in.star && !in.friend_linked && in.in_world && !in.unsafe;
}

// One step a tick. `len_ms` the visit length, `cooldown_ms` the pause after a visit.
inline HostAction HostTick(HostMachine& m, const HostIn& in, double now, double len_ms, double cooldown_ms) noexcept {
    auto go = [&](HostState s) {
        m.state = s;
        m.since_ms = now;
    };
    if (!in.visits || in.star) {
        const bool advertising = m.state == HostState::open;
        if (m.state == HostState::off) return HostAction::none;
        if (m.state == HostState::matched || m.state == HostState::visiting) {
            m.reason = EndReason::stopped;
            go(HostState::ending);
            return HostAction::end;
        }
        if (m.state == HostState::ending) {
            if (!in.link_connected || now - m.since_ms >= kEndCloseMs) {
                m.cooldown_until_ms = now + cooldown_ms;
                go(HostState::off);
                return HostAction::finish;
            }
            return HostAction::none;
        }
        go(HostState::off);
        return advertising ? HostAction::close : HostAction::none;
    }
    switch (m.state) {
        case HostState::off:
            go(HostState::closed);
            m.ok_since_ms = 0;
            return HostAction::none;
        case HostState::closed:
            if (!HostMayOpen(in)) {
                m.ok_since_ms = 0;
                return HostAction::none;
            }
            if (!m.ok_since_ms) m.ok_since_ms = now;
            if (now - m.ok_since_ms < kOpenSettleMs) return HostAction::none;
            go(HostState::open);
            return HostAction::open;
        case HostState::open:
            if (!HostMayOpen(in)) {
                m.ok_since_ms = 0;
                go(HostState::closed);
                return HostAction::close;
            }
            if (in.joined) {
                if (in.joined_blocked) {
                    m.ok_since_ms = 0;
                    go(HostState::closed);
                    return HostAction::refuse;
                }
                m.ever_connected = false;
                m.timer_start_ms = m.lost_since_ms = m.away_since_ms = m.unsafe_since_ms = 0;
                m.warned = false;
                m.reason = EndReason::none;
                go(HostState::matched);
                return HostAction::accept;
            }
            return HostAction::none;
        case HostState::matched:
            if (in.link_connected) {
                m.ever_connected = true;
                ++m.visits;
                go(HostState::visiting);
                return HostAction::connected;
            }
            if (!in.in_world && now - m.since_ms >= kHostAwayMs) {
                m.reason = EndReason::host_left;
                go(HostState::ending);
                return HostAction::end;
            }
            if (now - m.since_ms >= kMatchConnectMs) {
                m.reason = EndReason::no_show;
                go(HostState::ending);
                return HostAction::end;
            }
            return HostAction::none;
        case HostState::visiting: {
            // the link
            if (!in.link_connected) {
                if (!m.lost_since_ms) m.lost_since_ms = now;
                if (now - m.lost_since_ms >= kLostEndMs) {
                    m.reason = EndReason::link_lost;
                    go(HostState::ending);
                    return HostAction::end;
                }
            } else {
                m.lost_since_ms = 0;
            }
            // the host's world
            if (!in.in_world) {
                if (!m.away_since_ms) m.away_since_ms = now;
                if (now - m.away_since_ms >= kHostAwayMs) {
                    m.reason = EndReason::host_left;
                    go(HostState::ending);
                    return HostAction::end;
                }
            } else {
                m.away_since_ms = 0;
            }
            if (in.in_world && in.unsafe) {
                if (!m.unsafe_since_ms) m.unsafe_since_ms = now;
                if (now - m.unsafe_since_ms >= kUnsafeEndMs) {
                    m.reason = EndReason::unsafe;
                    go(HostState::ending);
                    return HostAction::end;
                }
            } else {
                m.unsafe_since_ms = 0;
            }
            // the timer: from the visitor's arrival in the world
            if (!m.timer_start_ms) {
                if (in.visitor_in_world && in.link_connected) {
                    m.timer_start_ms = now;
                    return HostAction::timer;
                }
                return HostAction::none;
            }
            const double left = len_ms - (now - m.timer_start_ms);
            if (left <= 0) {
                m.reason = EndReason::timer;
                go(HostState::ending);
                return HostAction::end;
            }
            if (!m.warned && left <= kWarnLeftMs && len_ms > 2 * kWarnLeftMs) {
                m.warned = true;
                return HostAction::warn;
            }
            return HostAction::none;
        }
        case HostState::ending:
            if (!in.link_connected || now - m.since_ms >= kEndCloseMs) {
                m.cooldown_until_ms = now + cooldown_ms;
                go(HostState::cooldown);
                return HostAction::finish;
            }
            return HostAction::none;
        case HostState::cooldown:
            if (now >= m.cooldown_until_ms) {
                m.ok_since_ms = 0;
                go(HostState::closed);
                return HostAction::reopen;
            }
            return HostAction::none;
    }
    return HostAction::none;
}
// Milliseconds left of a running visit's timer (the length while it has not started; 0 when not visiting).
inline double TimeLeftMs(const HostMachine& m, double now, double len_ms) noexcept {
    if (m.state != HostState::visiting) return 0;
    if (!m.timer_start_ms) return len_ms;
    const double left = len_ms - (now - m.timer_start_ms);
    return left > 0 ? left : 0;
}

// ---------------------------------------------------------------- the visitor's state machine
// searching (a lobby list every kSearchEveryMs; the test broker's open file) -> joining (JoinLobby; waiting for the code line
// in the lobby chat) -> connecting (link::Retarget with the host and the per-visit secret) -> loading (the host's save: the
// existing late join) -> visiting (in the world: the automatic teleport next to the host) -> over (VISIT END, a lost link, or a
// failure: Quit Game to the title, "Visit over"; one visit per game run).
enum class VisitorState : std::uint8_t { off, searching, joining, connecting, loading, visiting, over };
inline const char* VisitorStateName(VisitorState s) noexcept {
    switch (s) {
        case VisitorState::off: return "off";
        case VisitorState::searching: return "searching";
        case VisitorState::joining: return "joining";
        case VisitorState::connecting: return "connecting";
        case VisitorState::loading: return "loading";
        case VisitorState::visiting: return "visiting";
        case VisitorState::over: return "over";
    }
    return "?";
}
inline constexpr double kSearchEveryMs = 15000;   // a new lobby list
inline constexpr double kJoinCodeMs = 30000;      // joining: the code must come within this, else back to searching (the host marked tried)
inline constexpr double kConnectMs = 90000;       // connecting: the link must come up within this, else over
inline constexpr double kLoadMs = 240000;         // loading: in the world within this, else over
inline constexpr double kVisitorLostMs = 60000;   // visiting: the link lost this long: over
inline constexpr double kNoHostNoteMs = 300000;   // searching this long: one "No porters need help right now" line (and again every 5 min)

struct VisitorIn {
    bool visit = false;           // session.ini visit=1 on a guest
    bool matchmaker_ready = false;// Steam lobbies ready (or the test broker on)
    bool found = false;           // searching: a lobby passed CheckLobby this tick
    bool code = false;            // joining: the code line came (and matched the lobby owner)
    bool link_connected = false;
    bool in_world = false;        // the host's save is loaded and she is in the world
    bool end_received = false;    // VISIT END from the host
    bool failed = false;          // a hard failure (the join refused, the code bad, Retarget refused)
};
struct VisitorMachine {
    VisitorState state = VisitorState::off;
    double since_ms = 0;
    double last_search_ms = -1e18;
    double lost_since_ms = 0;
    double note_ms = 0;
    EndReason reason = EndReason::none;
};
enum class VisitorAction : std::uint8_t {
    none,
    search,      // ask for a lobby list (or read the broker)
    join,        // join the lobby found (or write the broker's join file)
    give_up_join,// the code never came: leave the lobby, mark the host tried, search again
    retarget,    // start the held link with the host and the code's secret
    loading,     // the link is up: the host's save comes (the existing late join)
    arrived,     // in the world: the automatic teleport next to the host, the info-log line
    no_host_note,// searching long: "No porters need help right now" (the title label says it)
    quit,        // over: Quit Game to the title, the title says "Visit over", the link parks
};
inline VisitorAction VisitorTick(VisitorMachine& m, const VisitorIn& in, double now) noexcept {
    auto go = [&](VisitorState s) {
        m.state = s;
        m.since_ms = now;
    };
    auto over = [&](EndReason r) {
        m.reason = r;
        go(VisitorState::over);
        return VisitorAction::quit;
    };
    if (m.state == VisitorState::over) return VisitorAction::none;
    if (!in.visit) {
        if (m.state != VisitorState::off) go(VisitorState::off);
        return VisitorAction::none;
    }
    switch (m.state) {
        case VisitorState::off:
            go(VisitorState::searching);
            m.note_ms = now + kNoHostNoteMs;
            return VisitorAction::none;
        case VisitorState::searching:
            if (in.found) {
                go(VisitorState::joining);
                return VisitorAction::join;
            }
            if (!in.matchmaker_ready) return VisitorAction::none;
            if (now >= m.note_ms) {
                m.note_ms = now + kNoHostNoteMs;
                return VisitorAction::no_host_note;
            }
            if (now - m.last_search_ms >= kSearchEveryMs) {
                m.last_search_ms = now;
                return VisitorAction::search;
            }
            return VisitorAction::none;
        case VisitorState::joining:
            if (in.failed) {
                go(VisitorState::searching);
                return VisitorAction::give_up_join;
            }
            if (in.code) {
                go(VisitorState::connecting);
                return VisitorAction::retarget;
            }
            if (now - m.since_ms >= kJoinCodeMs) {
                go(VisitorState::searching);
                return VisitorAction::give_up_join;
            }
            return VisitorAction::none;
        case VisitorState::connecting:
            if (in.end_received) return over(EndReason::host_left);
            if (in.link_connected) {
                go(VisitorState::loading);
                return VisitorAction::loading;
            }
            if (in.failed || now - m.since_ms >= kConnectMs) return over(EndReason::no_show);
            return VisitorAction::none;
        case VisitorState::loading:
            if (in.end_received) return over(EndReason::host_left);
            if (in.in_world) {
                m.lost_since_ms = 0;
                go(VisitorState::visiting);
                return VisitorAction::arrived;
            }
            if (now - m.since_ms >= kLoadMs) return over(EndReason::link_lost);
            return VisitorAction::none;
        case VisitorState::visiting:
            if (in.end_received) return over(EndReason::timer);  // the host's VIS1 END names the real reason (logged by the caller)
            if (!in.link_connected) {
                if (!m.lost_since_ms) m.lost_since_ms = now;
                if (now - m.lost_since_ms >= kVisitorLostMs) return over(EndReason::link_lost);
            } else {
                m.lost_since_ms = 0;
            }
            return VisitorAction::none;
        case VisitorState::over: return VisitorAction::none;
    }
    return VisitorAction::none;
}

// ---------------------------------------------------------------- the visit ruleset
// What a visit forces in both games (whatever the launcher or the host's own settings say): the visitor is a stranger. Applied
// by the second half of the build (docs/open-work.md "Friendly visits"); listed here so both halves read one table. `value` is
// the forced session.ini value. Every protection is also enforced on the host's side (a modified visitor client can ignore its
// own config): `host_side` says the host refuses the visitor's message for it.
struct Override {
    const char* key;
    const char* value;
    bool host_side;
    const char* why;
};
inline constexpr Override kVisitRules[] = {
    {"friendly_fire", "0", true, "no friendly fire during a visit (forced off, whatever the host's toggle says)"},
    {"ff_melee", "0", true, "no friendly fire during a visit"},
    {"shots_friendly_fire", "0", true, "no friendly fire during a visit"},
    {"partner_vehicle_damage", "0", true, "a visitor's vehicle never hurts the host's Sam"},
    {"enemy_hits_lethal", "0", true, "a visitor's hits on the host's MULEs are not lethal (no corpses in his world)"},
    {"resource_ledger", "0", true, "the host does not pay for what a visitor spends (a gift)"},
    {"cut_pull", "0", true, "a visitor never pulls the host into her cutscene beats"},
    {"cut_relay", "0", true, "a visitor's cutscene relay is off"},
    {"store_guard", "1", false, "lockers, posts and recycling stay refused in the visitor's sandbox"},
    {"story_guest_order_mirror", "0", false, "the visitor does not start the host's main orders"},
    {"newgame_together", "0", true, "a visit never starts a New Game"},
};
inline constexpr unsigned kVisitRuleCount = sizeof(kVisitRules) / sizeof(kVisitRules[0]);
inline const Override* FindRule(const char* key) noexcept {
    if (!key) return nullptr;
    for (const Override& o : kVisitRules)
        if (std::strcmp(o.key, key) == 0) return &o;
    return nullptr;
}
// The value a key has during a visit: the forced one when the ruleset names it, else `configured`.
inline const char* EffectiveValue(const char* key, const char* configured) noexcept {
    const Override* o = FindRule(key);
    return o ? o->value : configured;
}
// Friendly fire during a visit: always off (the user's decision: FF stays the host's toggle, forced off for visits).
inline bool FriendlyFireAllowed(bool host_toggle, bool visiting) noexcept { return host_toggle && !visiting; }

// ---------------------------------------------------------------- the host-side refusals (the second half, 2026-12-10)
// The visitor's own game forces kVisitRules in its config (config.cpp, role guest + visit=1). The HOST never trusts that: while
// a visit is set up or runs (visit.cpp RulesOn: from the accept to the finish), each of its modules refuses the visitor's message
// for these, whatever the visitor's game sent (a modified client gets nothing more). One counter and one log line per refusal.
enum class Rule : std::uint8_t {
    remreq = 0,   // world_share: a REMREQ (dismantle / pick-up) of a structure the visitor did not build during this visit
    ledger,       // res_ledger: an LDG1 spend (the host does not pay for a visitor; her spending is free in her sandbox only)
    lethal,       // enemy_combat: a HIT with a lethal round (her hits on his MULEs are never lethal)
    claim,        // vehicle_drive: a VOWN CLAIM (the visitor never drives his vehicles: passenger only)
    cutask,       // cut_follow: a CUTASK (her cutscene trigger never holds or pulls the host)
    pull,         // cut_follow: a cutscene pull (neither game moves its Sam to the other's cutscene)
    vehicle_hit,  // partner_tackle: the visitor's vehicle hitting the host's Sam (partner_vehicle_damage forced off)
    blocked,      // visit.cpp: a joiner on the block list or blocked / ignored on Steam
    count
};
inline constexpr unsigned kRuleCount = static_cast<unsigned>(Rule::count);
inline const char* RuleName(Rule r) noexcept {
    switch (r) {
        case Rule::remreq: return "remreq";
        case Rule::ledger: return "ledger";
        case Rule::lethal: return "lethal";
        case Rule::claim: return "claim";
        case Rule::cutask: return "cutask";
        case Rule::pull: return "pull";
        case Rule::vehicle_hit: return "vehicle_hit";
        case Rule::blocked: return "blocked";
        case Rule::count: break;
    }
    return "?";
}
// What the host's log says for each refusal (after "[visit] host: refused (<name>): ").
inline const char* RuleWhy(Rule r) noexcept {
    switch (r) {
        case Rule::remreq: return "a visitor dismantles only what she built during this visit";
        case Rule::ledger: return "the host does not pay for a visitor (her spending stays in her sandbox)";
        case Rule::lethal: return "a visitor's hits are never lethal";
        case Rule::claim: return "a visitor rides as a passenger only";
        case Rule::cutask: return "no cutscene pulls during a visit";
        case Rule::pull: return "no cutscene pulls during a visit";
        case Rule::vehicle_hit: return "a visitor's vehicle never hurts the host's Sam";
        case Rule::blocked: return "on the block list or blocked on Steam";
        case Rule::count: break;
    }
    return "?";
}

// The structures the visitor built during this visit (the host's ids of her GBUILDs): REMREQ is taken only for these. Cleared at
// every accept. Full (kBuiltMax): further builds are not remembered, so their dismantle is refused (the safe side).
inline constexpr unsigned kBuiltMax = 128;
struct BuiltSet {
    std::uint32_t hid[kBuiltMax] = {};
    unsigned n = 0;
    unsigned overflow = 0;
    void Clear() noexcept {
        n = 0;
        overflow = 0;
    }
    bool Has(std::uint32_t id) const noexcept {
        if (!id) return false;
        for (unsigned i = 0; i < n; ++i)
            if (hid[i] == id) return true;
        return false;
    }
    bool Add(std::uint32_t id) noexcept {
        if (!id || Has(id)) return id != 0;
        if (n >= kBuiltMax) {
            ++overflow;
            return false;
        }
        hid[n++] = id;
        return true;
    }
};
inline bool RemReqAllowed(bool visiting, bool built_by_visitor) noexcept { return !visiting || built_by_visitor; }

// Steam's EFriendRelationship: 1 blocked, 5 ignored, 6 an ignored friend. The host never takes such a joiner (and the visitor never
// joins such an owner); -1 = not known (the friends interface is off): the launcher's block list still applies.
inline bool SteamBlocked(int relationship) noexcept { return relationship == 1 || relationship == 5 || relationship == 6; }

// ---------------------------------------------------------------- the thank-you (host -> visitor LIKE at the visit's end)
// Only after she was in his world (the timer ran): 5 likes, +1 per 2 minutes she stayed, +3 per structure she built, +1 per hit of
// hers his game applied; at most kThanksMax (one LIKE message: scene_rules kLikeMax is larger). Presentation only on her HUD: her
// likes manager and her save are never touched (like_relay.cpp).
inline constexpr unsigned kThanksBase = 5, kThanksMax = 50;
struct Deeds {
    bool arrived = false;
    unsigned minutes = 0;
    unsigned builds = 0;
    unsigned hits = 0;
};
inline unsigned ThanksLikes(const Deeds& d) noexcept {
    if (!d.arrived) return 0;
    const std::uint64_t n = static_cast<std::uint64_t>(kThanksBase) + d.minutes / 2 + 3ull * d.builds + d.hits;
    return n > kThanksMax ? kThanksMax : static_cast<unsigned>(n);
}
// The visitor holds its Quit Game this long after VISIT END so the host's thank-you pop shows on her HUD first.
inline constexpr double kEndLingerMs = 6000;

// ---------------------------------------------------------------- names in the info-log lines
// The other player's name goes through ISteamUtils::FilterText (steam_lobby.cpp) before the info log shows it. Not filtered (no
// Steam, a fault, still pending after kNameWaitMs): the plain word, never the raw name.
// (review) The same for every place the other player's name is shown during a visit: the name tag and every info-log line
// that names the partner (link::SetShownName; visit.cpp ShownNameTick), not only the arrival and helping lines.
inline constexpr const char kNoName[] = "A porter";

// (review) The host's ruleset after the visit's finish: the visitor's messages already in the link's queues are drained after
// the cut, so the rules hold until the link's next session (a new generation; its queues start empty), never lifted at the cut.
inline bool HoldEnds(std::uint32_t hold_generation, std::uint32_t generation) noexcept { return generation != hold_generation; }
// (review) The account that completes the handshake with the per-visit code must be the joiner the host checked (the launcher's
// block list, Steam's own): any other one is cut and the pin left open for the right one. 0 = the test broker (no SteamID).
inline bool VisitPeerOk(std::uint64_t expected, std::uint64_t got) noexcept { return expected == 0 || got == expected; }
inline constexpr double kNameWaitMs = 3000;
// The info-log lines (native UI only; the user's wording, 2026-12-10).
inline int FormatArrived(char* out, std::size_t cap, const char* visitor) noexcept {  // the host's
    return out && cap ? std::snprintf(out, cap, "%s has come to help you", visitor && *visitor ? visitor : kNoName) : 0;
}
inline int FormatHelping(char* out, std::size_t cap, const char* host, unsigned minutes) noexcept {  // the visitor's
    return out && cap ? std::snprintf(out, cap, "You are helping %s: %u minutes", host && *host ? host : "another porter", minutes) : 0;
}
inline constexpr const char kVisitOverLine[] = "Visit over";

// ---------------------------------------------------------------- VIS1 (channel 6, host -> visitor)
// "VIS1", u8 version 1, u8 type, u8 reason (EndReason), u8 flags (0), u16 minutes (INFO: the visit length; END: 0), u16 0.
inline constexpr std::size_t kVisSize = 12;
inline constexpr std::uint8_t kVisInfo = 1, kVisEnd = 2;
struct VisMsg {
    std::uint8_t type = 0;
    EndReason reason = EndReason::none;
    std::uint16_t minutes = 0;
};
inline std::size_t EncodeVis(const VisMsg& m, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kVisSize || (m.type != kVisInfo && m.type != kVisEnd)) return 0;
    std::memcpy(out, "VIS1", 4);
    out[4] = 1;
    out[5] = m.type;
    out[6] = static_cast<std::uint8_t>(m.reason);
    out[7] = 0;
    out[8] = static_cast<std::uint8_t>(m.minutes & 0xFF);
    out[9] = static_cast<std::uint8_t>(m.minutes >> 8);
    out[10] = out[11] = 0;
    return kVisSize;
}
inline bool DecodeVis(const std::uint8_t* d, std::size_t n, VisMsg& out) noexcept {
    if (!d || n != kVisSize || std::memcmp(d, "VIS1", 4) != 0 || d[4] != 1) return false;
    if (d[5] != kVisInfo && d[5] != kVisEnd) return false;
    if (d[6] > static_cast<std::uint8_t>(EndReason::stopped) || d[7] != 0 || d[10] != 0 || d[11] != 0) return false;
    out.type = d[5];
    out.reason = static_cast<EndReason>(d[6]);
    out.minutes = static_cast<std::uint16_t>(d[8] | (d[9] << 8));
    return true;
}

// ---------------------------------------------------------------- the code line (members-only lobby chat, host -> visitor)
// "STV1 " + the DST1 code (the per-visit secret and the host's SteamID; steam_join_code.hpp). Sent once, only after the
// visitor joined; the visitor parses the code with the strict parser and takes it only when its host is the lobby owner.
inline constexpr const char kChatPrefix[] = "STV1 ";
inline constexpr std::size_t kChatPrefixSize = sizeof(kChatPrefix) - 1;
inline constexpr std::size_t kChatMax = 128;
inline std::size_t FormatChat(const char* code, char* out, std::size_t cap) noexcept {
    if (!code || !out) return 0;
    const std::size_t n = std::strlen(code);
    if (n == 0 || kChatPrefixSize + n + 1 > cap || kChatPrefixSize + n + 1 > kChatMax) return 0;
    std::memcpy(out, kChatPrefix, kChatPrefixSize);
    std::memcpy(out + kChatPrefixSize, code, n);
    out[kChatPrefixSize + n] = 0;
    return kChatPrefixSize + n + 1;  // the NUL goes too (Steam's chat is bytes)
}
// The code text of a chat entry (nullptr when the entry is not ours): printable ASCII after the prefix, NUL-terminated within n.
inline const char* ChatCode(const char* d, std::size_t n) noexcept {
    if (!d || n < kChatPrefixSize + 2 || n > kChatMax || std::memcmp(d, kChatPrefix, kChatPrefixSize) != 0) return nullptr;
    for (std::size_t i = kChatPrefixSize; i < n; ++i) {
        if (d[i] == 0) return i > kChatPrefixSize ? d + kChatPrefixSize : nullptr;
        if (d[i] < 0x21 || d[i] > 0x7E) return nullptr;
    }
    return nullptr;
}
// The code's host must be the lobby's owner (a member cannot hand out another host's code).
inline bool CodeFromOwner(std::uint64_t code_host, std::uint64_t lobby_owner) noexcept {
    return IndividualId(code_host) && code_host == lobby_owner;
}

// ---------------------------------------------------------------- the test broker (hidden runs, one PC, UDP loopback)
// visit_test_broker=1 (hidden runs only): instead of a Steam lobby, the host writes <mod>\automation\visit-broker\open.txt
// ("open <episode> <build>"), the visitor writes join.txt ("join"), the host answers code.txt ("code <secret>"). The run's
// automation folder is removed at the end of every run. Parsing is strict (one line, the exact words).
inline bool ParseBrokerOpen(const char* line, int* episode, char* build, std::size_t cap) noexcept {
    if (!line || std::strncmp(line, "open ", 5) != 0 || !build || cap < 2) return false;
    const char* p = line + 5;
    int ep = 0;
    unsigned digits = 0;
    while (*p >= '0' && *p <= '9' && digits < 3) ep = ep * 10 + (*p++ - '0'), ++digits;
    if (!digits || *p != ' ') return false;
    ++p;
    std::size_t n = 0;
    while (p[n] && p[n] != '\r' && p[n] != '\n') ++n;
    if (n == 0 || n >= cap) return false;
    std::memcpy(build, p, n);
    build[n] = 0;
    if (!LobbyValueSafe(build)) return false;
    if (episode) *episode = ep;
    return true;
}
inline bool ParseBrokerCode(const char* line, char (&secret)[21]) noexcept {
    secret[0] = 0;
    if (!line || std::strncmp(line, "code ", 5) != 0) return false;
    const char* p = line + 5;
    for (unsigned i = 0; i < 20; ++i) {
        const char c = p[i];
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z'))) return false;
    }
    if (p[20] != 0 && p[20] != '\r' && p[20] != '\n') return false;
    std::memcpy(secret, p, 20);
    secret[20] = 0;
    return true;
}

}  // namespace st::visit
