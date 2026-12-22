// Round 48 (M14 G25): Steam invites and rich presence (steam_invite.hpp, steam_invite_rules.hpp).
#include "steam_invite.hpp"

#include <windows.h>

#include <cstdio>
#include <cstring>

#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "redact_rules.hpp"
#include "steam_invite_rules.hpp"
#include "steam_owner.hpp"
#include "stcoop/link_crypto.hpp"
#include "stcoop/steam_join_code.hpp"
#include "stcoop/steam_net_callbacks.hpp"

namespace st::invite {
namespace {

namespace sc = stcoop::steam_code;

bool g_init = false;
bool g_enabled = false;
bool g_steam = false;
bool g_host = false;
bool g_guest = false;
std::uint64_t g_our_host = 0;  // a guest: the host of its session
std::wstring g_game_dir;
Presence g_applied{};
bool g_applied_once = false;
std::uint64_t g_next_ms = 0;  // presence and join requests: once a second
std::uint64_t g_last_relay_ms = 0;
bool g_have_relay = false;
bool g_dead = false;  // EmergencyStop ran: nothing advertised again

std::int64_t UtcMs() noexcept {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return static_cast<std::int64_t>((u.QuadPart - 116444736000000000ull) / 10000ull);
}

// Writes join-request.txt (a temporary file renamed over the old one) and starts the launcher. `invite` holds the code:
// never logged. True when the launcher process was started.
bool HandToLauncher(const std::wstring& game_dir, const char* invite, const char* why) noexcept {
    char text[160];
    if (!FormatJoinRequest(invite, UtcMs(), text, sizeof(text))) {
        Log("[invite] %s: the join request does not fit the file: not handed over", why);
        return false;
    }
    const std::wstring folder = game_dir + L"\\stranded_together";
    CreateDirectoryW(folder.c_str(), nullptr);
    const std::wstring path = folder + L"\\join-request.txt";
    const std::wstring tmp = path + L".tmp";
    bool written = false;
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD done = 0;
        const DWORD n = static_cast<DWORD>(std::strlen(text));
        written = WriteFile(f, text, n, &done, nullptr) && done == n;
        CloseHandle(f);
    }
    SecureZeroMemory(text, sizeof(text));
    if (!written || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        Log("[invite] %s: could not write stranded_together\\join-request.txt (error %lu): not handed over", why, GetLastError());
        return false;
    }
    const std::wstring exe = game_dir + L"\\StrandedTogether.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        Log("[invite] %s: StrandedTogether.exe is not in the game folder: the join request waits in join-request.txt for the "
            "launcher (5 min)", why);
        return false;
    }
    std::wstring cmd = L"\"" + exe + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, game_dir.c_str(), &si, &pi)) {
        Log("[invite] %s: the launcher did not start (error %lu): the join request waits in join-request.txt (5 min)", why, GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    Log("[invite] %s: the code went to the launcher (join-request.txt, launcher pid %lu): its Join tab takes it", why, pi.dwProcessId);
    return true;
}

bool InviteOf(const sc::Code& code, char (&out)[sc::kInviteBuffer]) noexcept {
    char secret[stcoop::link::kSecretChars];
    std::memcpy(secret, code.secret, sizeof(secret));
    // Round 49 (M15 G130): the host's version ("#x.y.z", "" for an older host) goes along: the launcher's Join tab names both
    // versions when they differ.
    const bool ok = sc::FormatInvite(secret, code.host, code.version[0] ? code.version : nullptr, out, sizeof(out));
    SecureZeroMemory(secret, sizeof(secret));
    return ok;
}

void ApplyPresence(const Presence& want) noexcept {
    if (g_applied_once && SamePresence(want, g_applied)) return;
    char invite[sc::kInviteBuffer] = {};
    if (want.connect) {
        char code[sc::kCodeBuffer] = {};
        if (!link::BuildJoinCode(code, sizeof(code))) return;  // not yet: retried next frame
        std::snprintf(invite, sizeof(invite), "%s%s", sc::kInvitePrefix, code);
        SecureZeroMemory(code, sizeof(code));
    }
    steam::SetRichPresence("status", want.status ? want.status : "");
    steam::SetRichPresence("connect", want.connect ? invite : "");
    SecureZeroMemory(invite, sizeof(invite));
    const bool had_connect = g_applied_once && g_applied.connect, star = g_host && link::Players() > 2;
    g_applied = want;
    g_applied_once = true;
    Log("[invite] rich presence: status '%s', connect %s", want.status ? want.status : "(none)",
        want.connect ? (star ? "set (Join Game for Steam friends until every place is taken)" : "set (Join Game for Steam friends until the first guest joins)")
                     : had_connect ? (star ? "removed (every place is taken)" : "removed (the first guest is pinned or connected)") : "none");
}

void TakeJoinRequests() noexcept {
    stcoop::steam_net::JoinRequested req{};
    if (!stcoop::steam_cb::TakeJoinRequest(req)) return;
    sc::Code code{};
    const sc::JoinResult parsed = sc::ParseJoinRequest(req.friend_id, req.connect, sizeof(req.connect), code);
    SecureZeroMemory(req.connect, sizeof(req.connect));
    char who[24];
    redact::FormatSteam(req.friend_id, who, sizeof(who));
    const JoinAction act = DecideJoin(parsed.status == sc::JoinStatus::ok, g_guest, g_our_host, steam::SelfId(), code.host);
    if (act == JoinAction::refuse) {
        Log("[invite] a Steam join request from %s was refused: %s", who, sc::JoinReason(parsed));
    } else if (act == JoinAction::already_joined) {
        Log("[invite] a Steam join request for %s: this game is already that host's partner: nothing to do", who);
    } else if (act == JoinAction::own_code) {
        Log("[invite] a Steam join request with this player's own code: ignored");
    } else {
        const std::uint64_t now = GetTickCount64();
        if (g_have_relay && now - g_last_relay_ms < kRelayMinGapMs) {
            Log("[invite] a Steam join request for %s within %llu s of the last one: ignored", who,
                static_cast<unsigned long long>(kRelayMinGapMs / 1000));
        } else {
            g_have_relay = true;
            g_last_relay_ms = now;
            char invite[sc::kInviteBuffer] = {};
            char why[64];
            std::snprintf(why, sizeof(why), "Steam join request for %s", who);
            if (InviteOf(code, invite) && HandToLauncher(g_game_dir, invite, why))
                nativeui::Post("Steam Join: the code is in the Stranded Together launcher. Quit the game, then press Join there.");
            SecureZeroMemory(invite, sizeof(invite));
        }
    }
    SecureZeroMemory(&code, sizeof(code));
}

}  // namespace

bool RelayCommandLineJoin(const std::wstring& game_dir) noexcept {
    sc::Code code{};
    sc::Status status = sc::Status::empty;
    const sc::CommandLineStatus cl = sc::ExtractCommandLineJoin(GetCommandLineW(), code, status);
    if (cl == sc::CommandLineStatus::none) return false;
    bool started = false;
    char who[24];
    redact::FormatSteam(code.host, who, sizeof(who));
    if (cl == sc::CommandLineStatus::ok) {
        char invite[sc::kInviteBuffer] = {};
        char why[64];
        std::snprintf(why, sizeof(why), "Steam Join Game for %s", who);
        started = InviteOf(code, invite) && HandToLauncher(game_dir, invite, why);
        SecureZeroMemory(invite, sizeof(invite));
    }
    SecureZeroMemory(&code, sizeof(code));
    switch (DecideStartup(true, cl == sc::CommandLineStatus::ok, started)) {
    case StartupAction::ignore_bad:
        Log("[invite] the command line has a Steam join that is not a valid code (%s, %s): ignored", sc::CommandLineStatusName(cl),
            sc::StatusName(status));
        return false;
    case StartupAction::relay_failed_keep_running:
        Log("[invite] Steam Join Game: the launcher could not take it; this game goes on as a plain start");
        return false;
    case StartupAction::relay_and_exit:
        Log("[invite] Steam Join Game: this game closes now (a co-op guest starts from the launcher's Join, which sets up her sandbox)");
        return true;
    default:
        return false;
    }
}

void Init(const Config& cfg, const std::wstring& game_dir) noexcept {
    g_init = true;
    g_enabled = cfg.steam_invite;
    g_steam = cfg.transport == Transport::steam;
    g_host = cfg.role == Role::host;
    g_guest = cfg.role == Role::guest;
    g_our_host = g_guest ? cfg.peer_steam_id : 0;
    g_game_dir = game_dir;
    if ((g_host || g_guest) && g_steam && g_enabled) steam::WantJoinRequests(true);
    Log("[invite] steam_invite=%d (%s)", g_enabled ? 1 : 0,
        !g_steam ? "the UDP link: no rich presence" : g_enabled ? (g_host ? "host: status, and Join Game until the first guest joins" : "guest: status; join requests to the launcher")
                                                : "no rich presence");
}

void Tick() noexcept {
    LogFlushLater();  // the link's transport-thread lines (channel 4 seal) and other worker lines
    if (!g_init || g_dead || !g_steam || !(g_host || g_guest)) return;
    if (!g_enabled) return;
    const std::uint64_t now = GetTickCount64();
    if (now < g_next_ms) return;
    g_next_ms = now + 1000;
    if (steam::GetPhase() != steam::Phase::ready) return;
    PresenceIn in;
    in.enabled = g_enabled;
    in.steam = g_steam;
    in.steam_ready = true;
    in.host = g_host;
    char code[sc::kCodeBuffer] = {};
    in.have_code = g_host && link::BuildJoinCode(code, sizeof(code));
    SecureZeroMemory(code, sizeof(code));
    const link::Info li = link::GetInfo();
    in.connected = li.connected;
    in.pinned = g_host && li.pinned;
    in.star = g_host && link::Players() > 2;
    if (in.star) {  // more than two players: Join Game while a place is free, "in co-op" with any guest
        in.connected = link::AnyUp();
        in.free_slot = link::FreeSlot();
    }
    in.stopped = !link::Running();
    ApplyPresence(DesiredPresence(in));
    TakeJoinRequests();
}

void EmergencyStop() noexcept {
    if (!g_init || g_dead) return;
    g_dead = true;  // Tick (if it ever ran again) advertises nothing
    if (!g_steam || !g_enabled || !(g_host || g_guest)) return;
    if (steam::GetPhase() != steam::Phase::ready) return;
    steam::SetRichPresence("connect", "");  // the host's Join Game (the DST1 credential) comes down first
    steam::SetRichPresence("status", "");
    g_applied = Presence{};
    g_applied_once = true;
    Log("[invite] emergency stop: rich presence cleared (no Join Game, no status)");
}

}  // namespace st::invite
