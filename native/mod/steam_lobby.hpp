// Friendly visits' matchmaking (docs/coop-session.md "Friendly visits"): Steam lobbies through the game's own steam_api64.dll.
// ds.exe itself never uses Steam matchmaking (its Steam interfaces are SteamFriends017, SteamInput006, SteamUser021 and
// SteamUtils010 only), so our lobbies cannot clash with the game's own online features.
//
// The interfaces are asked for by version string (SteamInternal_FindOrCreateUserInterface, as steam_owner.cpp does) and called
// through the dll's flat exports (SteamAPI_ISteamMatchmaking_* / SteamAPI_ISteamUtils_*). The dll is the old flat API
// (SteamAPI_ISteamClient_GetISteamMatchmaking exists): its exports were byte-read on 2026-12-10 (vtable slots: RequestLobbyList
// +0x20, AddRequestLobbyListStringFilter +0x28, ...NumericalFilter +0x30, ...FilterSlotsAvailable +0x40, ...DistanceFilter +0x48,
// ...ResultCountFilter +0x50, GetLobbyByIndex +0x60, CreateLobby +0x68, JoinLobby +0x70, LeaveLobby +0x78, GetNumLobbyMembers
// +0x88, GetLobbyMemberByIndex +0x90, GetLobbyData +0x98, SetLobbyData +0xA0, SendLobbyChatMsg +0xD0, GetLobbyChatEntry +0xD8,
// SetLobbyJoinable +0x110, GetLobbyOwner +0x118: ISteamMatchmaking "SteamMatchMaking009"; ISteamUtils IsAPICallCompleted +0x58,
// GetAPICallResult +0x68, FilterText +0x100 with a bool fifth argument: "SteamUtils009"). Each export's first bytes are checked
// at acquisition against what was read (kExportBytes in steam_lobby.cpp); a mismatch turns the lobbies off with one line.
//
// Threads: every Steam call runs on this module's own worker thread (or the selftest's thread), never the game thread, each in
// a __try thunk; a fault latches everything off for the run. Async results (LobbyCreated 513, LobbyMatchList 510, LobbyEnter
// 504) are polled with IsAPICallCompleted / GetAPICallResult; members and chat are polled (GetNumLobbyMembers,
// GetLobbyChatEntry), no callback is registered. The game thread posts what it wants and reads results under a lock.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"

namespace st::lobby {

void Install(const Config& cfg) noexcept;     // remembers the build; nothing runs until Want()
// Start the acquisition and the worker (idempotent). Any thread.
void Want() noexcept;
enum class Ready : std::uint8_t { off, pending, ready, failed };
Ready State() noexcept;
const char* FailReason() noexcept;

// ---- host (visit.cpp's host machine). Game thread.
// Advertise: open = a joinable public lobby (created if none) with st=1, st_build, st_ep=episode, st_open=1; false = st_open=0 and
// not joinable (the lobby is kept for a later reopen). Leave: the lobby is left (a fresh one is made next time).
void HostAdvertise(bool open, int episode) noexcept;
void HostLeave() noexcept;
// A member other than us joined the current lobby (each id once per lobby). True with its SteamID.
// relationship: its EFriendRelationship (-1 not known; visit_rules.hpp SteamBlocked).
bool HostTakeJoiner(std::uint64_t* member, int* relationship = nullptr) noexcept;
// The code line to the lobby's members-only chat (visit_rules.hpp FormatChat); queued, sent by the worker.
void HostSendChat(const char* bytes, std::size_t size) noexcept;
bool HostHasLobby() noexcept;

// ---- visitor. Game thread.
struct Found {
    std::uint64_t lobby = 0;
    char mark[8] = {};
    char build[64] = {};
    char open[8] = {};
    char selftest[8] = {};
    char episode[8] = {};
};
inline constexpr unsigned kMaxFound = 20;
// One lobby list with the visitor's filter (worldwide = false: the close region first); the result comes through TakeFound.
void VisitorSearch(int episode_limit, bool worldwide) noexcept;
// The newest search's results: true once it completed (n may be 0), then cleared.
bool VisitorTakeFound(Found* out, unsigned cap, unsigned* n) noexcept;
void VisitorJoin(std::uint64_t lobby) noexcept;
// 0 pending, 1 in the lobby (owner known), -1 refused or failed.
// relationship: the owner's EFriendRelationship (-1 not known).
int VisitorJoinState(std::uint64_t* owner, int* relationship = nullptr) noexcept;
// The newest chat entry of the lobby's owner (bytes as sent; at most cap). True once per entry.
bool VisitorTakeChat(char* out, std::size_t cap, std::size_t* size) noexcept;
void VisitorLeave() noexcept;

// ---- the social part (either role; the second half). Any thread; the worker makes the Steam calls.
// The other player's name through ISteamUtils::FilterText (SteamUtils009); FilteredName: 1 done (out filled), 0 pending, -1 failed or
// off (then the caller shows visit_rules.hpp kNoName, never the raw name).
void FilterName(const char* name) noexcept;
int FilteredName(char* out, std::size_t cap) noexcept;
// ISteamFriends::SetPlayedWith (SteamFriends017): the other player goes into Steam's "recent players" (its own report and block tools).
void PlayedWith(std::uint64_t id) noexcept;

// Debug action "Visit selftest" (debug_actions.cpp; hidden runs, or dev tools on a sandboxed save): op 0 the last verdict; 1 run
// the one-PC lobby proof on its own thread ('[lobby] ...' lines, the verdict last): the interfaces (their version strings and
// pointers logged), CreateLobby (public, 2), SetLobbyData (st=1, st_build, st_selftest=1, st_open=0: never a real visitor's
// match), the data read back, our own membership and ownership, a chat line to ourselves read back, RequestLobbyList with the
// selftest filter (whether Steam lists the account's own lobby is logged as it is), LeaveLobby. Refused while a visit uses the
// lobbies.
bool Command(int op, char* msg, std::size_t cap) noexcept;

}  // namespace st::lobby
