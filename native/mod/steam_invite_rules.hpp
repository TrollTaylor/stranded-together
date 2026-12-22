// Round 48 (M14 G25): Steam invites, the pure part (steam_invite.cpp runs it; tests/link_security_tests.cpp checks it).
//
// The host's rich presence (Steam transport, session.ini steam_invite=1):
//   * 'status' = a short line Steam friends see ("Stranded Together: hosting" / "... in co-op"; never a name or a code);
//   * 'connect' = "+stranded_join <DST1 code>" only while the host waits for its FIRST guest (no guest pinned yet, link not
//     connected): a friend's Join Game then starts that friend's game with the code on its command line (or posts 337 to a
//     running one). The code is the link's credential, and rich presence is visible to every Steam friend: so it is taken
//     down as soon as a guest is pinned (G24 pin_guest: no other account is taken after that anyway) or connected.
//     A host of more than two players (max_players above 2) keeps it up while any place is free (not connected, not pinned):
//     the third player joins the same way as the second.
// A guest shows 'status' only.
//
// The join request (her side):
//   * Steam started ds.exe with "+stranded_join <code>" (the game was not running): the mod hands the code to the launcher
//     (join-request.txt, read once by the launcher's Join tab) and starts the launcher; then that game closes, because a
//     co-op guest needs the launcher's set-up (the sandbox save folder, session.ini) before the game starts;
//   * a running co-op game gets 337 GameRichPresenceJoinRequested: a guest already joined to that same host ignores it; any
//     other case goes to the launcher the same way (that game keeps running; one native info-log line says to quit it).
//
// join-request.txt (mod -> launcher, in <game>\stranded_together):
//   +stranded_join <code>\r\n
//   utc_ms=<UTC milliseconds since 1970 when written>\r\n
// The launcher takes it once (deletes it) and only when it is at most kJoinRequestMaxAgeMs old (core_text.hpp
// ParseJoinRequestFile). The file holds the link secret like session.ini; it is never logged.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace st::invite {

inline constexpr char kJoinRequestFile[] = "join-request.txt";
inline constexpr std::int64_t kJoinRequestMaxAgeMs = 5 * 60 * 1000;
inline constexpr std::uint64_t kRelayMinGapMs = 10000;  // a running game hands at most one join request per 10 s to the launcher

inline constexpr char kStatusHosting[] = "Stranded Together: hosting co-op";
inline constexpr char kStatusHostPlaying[] = "Stranded Together: in co-op (host)";
inline constexpr char kStatusGuest[] = "Stranded Together: in co-op (partner)";

struct PresenceIn {
    bool enabled = false;      // session.ini steam_invite
    bool steam = false;        // the Steam transport
    bool steam_ready = false;  // steam_owner ready (rich presence can be set)
    bool host = false;         // role host (else a guest)
    bool have_code = false;    // link::BuildJoinCode gave the code
    bool connected = false;    // the link is connected (star: any guest)
    bool pinned = false;       // the host's first guest is pinned
    bool star = false;         // a host of more than two players: free_slot decides
    bool free_slot = false;    // star: a guest place is not connected and not pinned
    bool stopped = false;      // co-op stopped (emergency stop, link failed): nothing advertised
};
struct Presence {
    const char* status = nullptr;  // nullptr: no 'status' key
    bool connect = false;          // set 'connect' to the invite string
};

inline Presence DesiredPresence(const PresenceIn& in) noexcept {
    Presence p;
    if (!in.enabled || !in.steam || !in.steam_ready || in.stopped) return p;
    if (!in.host) {
        p.status = kStatusGuest;
        return p;
    }
    p.status = in.connected ? kStatusHostPlaying : kStatusHosting;
    p.connect = in.have_code && (in.star ? in.free_slot : !in.connected && !in.pinned);
    return p;
}

inline bool SamePresence(const Presence& a, const Presence& b) noexcept {
    const bool status_same = (a.status == nullptr) == (b.status == nullptr) && (!a.status || std::strcmp(a.status, b.status) == 0);
    return status_same && a.connect == b.connect;
}

// What a running co-op game does with a parsed 337 join request (parse_ok: steam_code::ParseJoinRequest gave ok).
enum class JoinAction : std::uint8_t { refuse, already_joined, own_code, relay };
inline const char* JoinActionName(JoinAction a) noexcept {
    switch (a) {
    case JoinAction::refuse: return "refused";
    case JoinAction::already_joined: return "already_joined";
    case JoinAction::own_code: return "own_code";
    case JoinAction::relay: return "relay";
    }
    return "?";
}
inline JoinAction DecideJoin(bool parse_ok, bool guest, std::uint64_t our_host, std::uint64_t self, std::uint64_t code_host) noexcept {
    if (!parse_ok || !code_host) return JoinAction::refuse;
    if (self && code_host == self) return JoinAction::own_code;
    if (guest && our_host && code_host == our_host) return JoinAction::already_joined;
    return JoinAction::relay;
}

// The join-request.txt text for an invite string ("+stranded_join <code>"); false when it does not fit or is not one.
inline bool FormatJoinRequest(const char* invite, std::int64_t utc_ms, char* out, std::size_t cap) noexcept {
    if (!invite || !out || !cap) return false;
    if (std::strncmp(invite, "+stranded_join ", 15) != 0) return false;
    for (const char* c = invite; *c; ++c)
        if (*c < 0x20 || *c > 0x7e) return false;
    const int n = std::snprintf(out, cap, "%s\r\nutc_ms=%lld\r\n", invite, static_cast<long long>(utc_ms));
    return n > 0 && static_cast<std::size_t>(n) < cap;
}

// What the start-up relay does for a command-line join (steam_code::CommandLineStatus ok / none / anything else).
enum class StartupAction : std::uint8_t { none, ignore_bad, relay_and_exit, relay_failed_keep_running };
inline StartupAction DecideStartup(bool command_line_join, bool code_ok, bool launcher_started) noexcept {
    if (!command_line_join) return StartupAction::none;
    if (!code_ok) return StartupAction::ignore_bad;
    return launcher_started ? StartupAction::relay_and_exit : StartupAction::relay_failed_keep_running;
}

}  // namespace st::invite
