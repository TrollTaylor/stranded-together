// Friendly visits' matchmaking: Steam lobbies (steam_lobby.hpp). Every Steam call on our own threads, in __try thunks.
#include "steam_lobby.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "dev_tools.hpp"
#include "log.hpp"
#include "steam_owner.hpp"
#include "visit_rules.hpp"

namespace st::lobby {
namespace {

// ---------------------------------------------------------------- the flat exports (old flat API: `this` first)
using RequestLobbyListFn = std::uint64_t (*)(void* mm);
using AddStringFilterFn = void (*)(void* mm, const char* key, const char* value, int cmp);
using AddNumericalFilterFn = void (*)(void* mm, const char* key, int value, int cmp);
using AddIntFilterFn = void (*)(void* mm, int value);
using GetLobbyByIndexFn = std::uint64_t (*)(void* mm, int index);
using CreateLobbyFn = std::uint64_t (*)(void* mm, int type, int max_members);
using JoinLobbyFn = std::uint64_t (*)(void* mm, std::uint64_t lobby);
using LeaveLobbyFn = void (*)(void* mm, std::uint64_t lobby);
using GetNumMembersFn = int (*)(void* mm, std::uint64_t lobby);
using GetMemberFn = std::uint64_t (*)(void* mm, std::uint64_t lobby, int index);
using GetLobbyDataFn = const char* (*)(void* mm, std::uint64_t lobby, const char* key);
using SetLobbyDataFn = bool (*)(void* mm, std::uint64_t lobby, const char* key, const char* value);
using SendChatFn = bool (*)(void* mm, std::uint64_t lobby, const void* body, int size);
using GetChatEntryFn = int (*)(void* mm, std::uint64_t lobby, int id, std::uint64_t* user, void* data, int cap, int* type);
using SetJoinableFn = bool (*)(void* mm, std::uint64_t lobby, bool joinable);
using GetOwnerFn = std::uint64_t (*)(void* mm, std::uint64_t lobby);
using IsCompletedFn = bool (*)(void* utils, std::uint64_t call, bool* failed);
using GetResultFn = bool (*)(void* utils, std::uint64_t call, void* out, int size, int expected, bool* failed);
using GetHSteamUserFn = std::int32_t (*)();
using FindOrCreateUserInterfaceFn = void* (*)(std::int32_t user, const char* version);

constexpr char kMatchmakingVersion[] = "SteamMatchMaking009";
constexpr char kUtilsVersion[] = "SteamUtils009";

// The exports' first bytes as read from the game folder's steam_api64.dll on 2026-12-10 (steam_lobby.hpp). '??' = any.
struct Export {
    const char* name;
    const char* sig;
    void** slot;
};
struct Fns {
    RequestLobbyListFn request_list = nullptr;
    AddStringFilterFn string_filter = nullptr;
    AddNumericalFilterFn numerical_filter = nullptr;
    AddIntFilterFn slots_filter = nullptr;
    AddIntFilterFn distance_filter = nullptr;
    AddIntFilterFn count_filter = nullptr;
    GetLobbyByIndexFn by_index = nullptr;
    CreateLobbyFn create = nullptr;
    JoinLobbyFn join = nullptr;
    LeaveLobbyFn leave = nullptr;
    GetNumMembersFn num_members = nullptr;
    GetMemberFn member = nullptr;
    GetLobbyDataFn get_data = nullptr;
    SetLobbyDataFn set_data = nullptr;
    SendChatFn send_chat = nullptr;
    GetChatEntryFn chat_entry = nullptr;
    SetJoinableFn set_joinable = nullptr;
    GetOwnerFn owner = nullptr;
    IsCompletedFn completed = nullptr;
    GetResultFn result = nullptr;
};
Fns g_f;
void* g_mm = nullptr;
void* g_utils = nullptr;

Export g_exports[] = {
    {"SteamAPI_ISteamMatchmaking_RequestLobbyList", "48 8B 01 48 FF 60 20", reinterpret_cast<void**>(&g_f.request_list)},
    {"SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter", "48 8B 01 48 FF 60 28", reinterpret_cast<void**>(&g_f.string_filter)},
    {"SteamAPI_ISteamMatchmaking_AddRequestLobbyListNumericalFilter", "48 8B 01 48 FF 60 30", reinterpret_cast<void**>(&g_f.numerical_filter)},
    {"SteamAPI_ISteamMatchmaking_AddRequestLobbyListFilterSlotsAvailable", "48 8B 01 48 FF 60 40", reinterpret_cast<void**>(&g_f.slots_filter)},
    {"SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter", "48 8B 01 48 FF 60 48", reinterpret_cast<void**>(&g_f.distance_filter)},
    {"SteamAPI_ISteamMatchmaking_AddRequestLobbyListResultCountFilter", "48 8B 01 48 FF 60 50", reinterpret_cast<void**>(&g_f.count_filter)},
    {"SteamAPI_ISteamMatchmaking_GetLobbyByIndex", "48 83 EC 28 48 8B 01 44 8B C2 48 8D 54 24 30 FF 50 60", reinterpret_cast<void**>(&g_f.by_index)},
    {"SteamAPI_ISteamMatchmaking_CreateLobby", "48 8B 01 48 FF 60 68", reinterpret_cast<void**>(&g_f.create)},
    {"SteamAPI_ISteamMatchmaking_JoinLobby", "48 8B 01 48 FF 60 70", reinterpret_cast<void**>(&g_f.join)},
    {"SteamAPI_ISteamMatchmaking_LeaveLobby", "48 8B 01 48 FF 60 78", reinterpret_cast<void**>(&g_f.leave)},
    {"SteamAPI_ISteamMatchmaking_GetNumLobbyMembers", "48 8B 01 48 FF A0 88 00 00 00", reinterpret_cast<void**>(&g_f.num_members)},
    {"SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex", "48 83 EC 28 48 8B 01 45 8B C8 4C 8B C2 48 8D 54 24 30 FF 90 90 00 00 00",
     reinterpret_cast<void**>(&g_f.member)},
    {"SteamAPI_ISteamMatchmaking_GetLobbyData", "48 8B 01 48 FF A0 98 00 00 00", reinterpret_cast<void**>(&g_f.get_data)},
    {"SteamAPI_ISteamMatchmaking_SetLobbyData", "48 8B 01 48 FF A0 A0 00 00 00", reinterpret_cast<void**>(&g_f.set_data)},
    {"SteamAPI_ISteamMatchmaking_SendLobbyChatMsg", "48 8B 01 48 FF A0 D0 00 00 00", reinterpret_cast<void**>(&g_f.send_chat)},
    {"SteamAPI_ISteamMatchmaking_GetLobbyChatEntry", "4C 8B 11 49 FF A2 D8 00 00 00", reinterpret_cast<void**>(&g_f.chat_entry)},
    {"SteamAPI_ISteamMatchmaking_SetLobbyJoinable", "48 8B 01 48 FF A0 10 01 00 00", reinterpret_cast<void**>(&g_f.set_joinable)},
    {"SteamAPI_ISteamMatchmaking_GetLobbyOwner", "48 83 EC 28 48 8B 01 4C 8B C2 48 8D 54 24 30 FF 90 18 01 00 00", reinterpret_cast<void**>(&g_f.owner)},
    {"SteamAPI_ISteamUtils_IsAPICallCompleted", "48 8B 01 48 FF 60 58", reinterpret_cast<void**>(&g_f.completed)},
    {"SteamAPI_ISteamUtils_GetAPICallResult", "4C 8B 11 49 FF 62 68", reinterpret_cast<void**>(&g_f.result)},
};

// The social part (friendly visits' second half): names through FilterText, Steam's own block list, "recent players". Optional:
// their exports are checked on their own; a miss turns only them off (the lobbies go on; names show as "A porter", the
// launcher's block list still applies). Bytes read from the game folder's steam_api64.dll on 2026-12-10: InitFilterText +0xF8 and
// FilterText +0x100 (its fifth argument a bool: (this, out, size, in, legal_only), SteamUtils009), GetFriendRelationship +0x28
// and SetPlayedWith +0x100 (SteamFriends017).
using InitFilterFn = bool (*)(void* utils, std::uint32_t options);
using FilterTextFn = int (*)(void* utils, char* out, std::uint32_t out_size, const char* in, bool legal_only);
using RelationshipFn = int (*)(void* friends, std::uint64_t id);
using PlayedWithFn = void (*)(void* friends, std::uint64_t id);
constexpr char kFriendsVersion[] = "SteamFriends017";
struct SocialFns {
    InitFilterFn init_filter = nullptr;
    FilterTextFn filter = nullptr;
    RelationshipFn relationship = nullptr;
    PlayedWithFn played_with = nullptr;
};
SocialFns g_sf;
void* g_friends = nullptr;
bool g_social = false;
bool g_filter_ready = false;
Export g_social_exports[] = {
    {"SteamAPI_ISteamUtils_InitFilterText", "48 8B 01 48 FF A0 F8 00 00 00", reinterpret_cast<void**>(&g_sf.init_filter)},
    {"SteamAPI_ISteamUtils_FilterText", "0F B6 44 24 28 4C 8B 11 88 44 24 28 49 FF A2 00 01 00 00", reinterpret_cast<void**>(&g_sf.filter)},
    {"SteamAPI_ISteamFriends_GetFriendRelationship", "48 8B 01 48 FF 60 28", reinterpret_cast<void**>(&g_sf.relationship)},
    {"SteamAPI_ISteamFriends_SetPlayedWith", "48 8B 01 48 FF A0 00 01 00 00", reinterpret_cast<void**>(&g_sf.played_with)},
};

// Steam callback ids and sizes (Windows: callbacks packed to 8).
constexpr int kLobbyEnter = 504, kLobbyMatchList = 510, kLobbyCreated = 513;
struct LobbyCreatedT {
    std::int32_t result;
    std::uint32_t pad;
    std::uint64_t lobby;
};
static_assert(sizeof(LobbyCreatedT) == 16, "LobbyCreated_t");
struct LobbyEnterT {
    std::uint64_t lobby;
    std::uint32_t permissions;
    std::uint8_t locked;
    std::uint8_t pad[3];
    std::uint32_t response;  // EChatRoomEnterResponse: 1 success
    std::uint32_t pad2;
};
static_assert(sizeof(LobbyEnterT) == 24, "LobbyEnter_t");
constexpr int kLobbyPublic = 2;
constexpr int kChatMsg = 1;  // EChatEntryType

volatile long g_fault = 0;
SRWLOCK g_acq_lock = SRWLOCK_INIT;
std::atomic<int> g_state{static_cast<int>(Ready::off)};
const char* g_reason = "";
char g_build[64] = {};

// ---------------------------------------------------------------- SEH thunks (no C++ objects with destructors in these frames)
void Faulted(const char* where) noexcept {
    if (InterlockedExchange(&g_fault, 1) == 0) Log("[lobby] fault inside steamclient at %s: Steam lobbies off for this run", where);
    g_reason = "fault";
    g_state.store(static_cast<int>(Ready::failed));
}
bool TryFind(FindOrCreateUserInterfaceFn find, std::int32_t user, const char* version, void** out) noexcept {
    __try {
        *out = find(user, version);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool TryUser(GetHSteamUserFn get, std::int32_t* out) noexcept {
    __try {
        *out = get();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
std::uint64_t TCreate(int max_members) noexcept {
    if (g_fault) return 0;
    __try {
        return g_f.create(g_mm, kLobbyPublic, max_members);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("CreateLobby");
        return 0;
    }
}
std::uint64_t TJoin(std::uint64_t lobby) noexcept {
    if (g_fault) return 0;
    __try {
        return g_f.join(g_mm, lobby);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("JoinLobby");
        return 0;
    }
}
void TLeave(std::uint64_t lobby) noexcept {
    if (g_fault) return;
    __try {
        g_f.leave(g_mm, lobby);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("LeaveLobby");
    }
}
bool TSetData(std::uint64_t lobby, const char* key, const char* value) noexcept {
    if (g_fault) return false;
    // visit_rules.hpp: only our keys, and values that are short words or numbers (never a code, a secret or a name)
    if (!visit::IsLobbyKey(key) || !visit::LobbyValueSafe(value)) {
        Log("[lobby] SetLobbyData refused: '%s' is not a lobby key of ours or its value is not safe to publish", key ? key : "?");
        return false;
    }
    __try {
        return g_f.set_data(g_mm, lobby, key, value);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("SetLobbyData");
        return false;
    }
}
// Copies the value (Steam's buffer is only valid until the next call).
bool TGetData(std::uint64_t lobby, const char* key, char* out, std::size_t cap) noexcept {
    out[0] = 0;
    if (g_fault) return false;
    __try {
        const char* v = g_f.get_data(g_mm, lobby, key);
        if (!v) return false;
        std::size_t i = 0;
        for (; v[i] && i + 1 < cap; ++i) out[i] = v[i];
        out[i] = 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("GetLobbyData");
        out[0] = 0;
        return false;
    }
}
bool TSetJoinable(std::uint64_t lobby, bool on) noexcept {
    if (g_fault) return false;
    __try {
        return g_f.set_joinable(g_mm, lobby, on);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("SetLobbyJoinable");
        return false;
    }
}
int TNumMembers(std::uint64_t lobby) noexcept {
    if (g_fault) return -1;
    __try {
        return g_f.num_members(g_mm, lobby);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("GetNumLobbyMembers");
        return -1;
    }
}
std::uint64_t TMember(std::uint64_t lobby, int i) noexcept {
    if (g_fault) return 0;
    __try {
        return g_f.member(g_mm, lobby, i);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("GetLobbyMemberByIndex");
        return 0;
    }
}
std::uint64_t TOwner(std::uint64_t lobby) noexcept {
    if (g_fault) return 0;
    __try {
        return g_f.owner(g_mm, lobby);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("GetLobbyOwner");
        return 0;
    }
}
bool TSendChat(std::uint64_t lobby, const void* body, int size) noexcept {
    if (g_fault) return false;
    __try {
        return g_f.send_chat(g_mm, lobby, body, size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("SendLobbyChatMsg");
        return false;
    }
}
int TChatEntry(std::uint64_t lobby, int id, std::uint64_t* user, void* data, int cap, int* type) noexcept {
    if (g_fault) return 0;
    __try {
        return g_f.chat_entry(g_mm, lobby, id, user, data, cap, type);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("GetLobbyChatEntry");
        return 0;
    }
}
std::uint64_t TRequestList(const char* build, int ep_limit, bool selftest, int distance) noexcept {
    if (g_fault) return 0;
    __try {
        g_f.string_filter(g_mm, visit::kKeyMark, "1", visit::kCmpEqual);
        g_f.string_filter(g_mm, visit::kKeyBuild, build, visit::kCmpEqual);
        if (selftest) {
            g_f.string_filter(g_mm, visit::kKeySelftest, "1", visit::kCmpEqual);
        } else {
            g_f.string_filter(g_mm, visit::kKeyOpen, "1", visit::kCmpEqual);
            g_f.numerical_filter(g_mm, visit::kKeyEpisode, ep_limit, visit::kCmpEqualOrLess);
            g_f.slots_filter(g_mm, 1);
        }
        g_f.distance_filter(g_mm, distance);
        g_f.count_filter(g_mm, visit::kResultCount);
        return g_f.request_list(g_mm);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("RequestLobbyList");
        return 0;
    }
}
std::uint64_t TByIndex(int i) noexcept {
    if (g_fault) return 0;
    __try {
        return g_f.by_index(g_mm, i);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("GetLobbyByIndex");
        return 0;
    }
}
// 1 completed (result copied, ok), -1 completed and failed (or the size / id did not match), 0 pending.
int TPoll(std::uint64_t call, void* out, int size, int expected) noexcept {
    if (g_fault || !call) return -1;
    __try {
        bool failed = false;
        if (!g_f.completed(g_utils, call, &failed)) return 0;
        bool failed2 = false;
        const bool got = g_f.result(g_utils, call, out, size, expected, &failed2);
        return got && !failed && !failed2 ? 1 : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("GetAPICallResult");
        return -1;
    }
}

bool TInitFilter() noexcept {
    if (g_fault || !g_sf.init_filter) return false;
    __try {
        return g_sf.init_filter(g_utils, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("InitFilterText");
        return false;
    }
}
int TFilter(char* out, std::uint32_t cap, const char* in) noexcept {
    if (g_fault || !g_sf.filter) return -1;
    __try {
        return g_sf.filter(g_utils, out, cap, in, false);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("FilterText");
        return -1;
    }
}
int TRelationship(std::uint64_t id) noexcept {
    if (g_fault || !g_sf.relationship || !g_friends || !id) return -1;
    __try {
        return g_sf.relationship(g_friends, id);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("GetFriendRelationship");
        return -1;
    }
}
bool TPlayedWith(std::uint64_t id) noexcept {
    if (g_fault || !g_sf.played_with || !g_friends || !id) return false;
    __try {
        g_sf.played_with(g_friends, id);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Faulted("SetPlayedWith");
        return false;
    }
}

// ---------------------------------------------------------------- acquisition (our threads only)
bool CodeMatches(const void* p, const char* sig) noexcept {
    const auto* b = static_cast<const std::uint8_t*>(p);
    unsigned i = 0;
    for (const char* s = sig; *s;) {
        while (*s == ' ') ++s;
        if (!*s) break;
        if (s[0] == '?' && s[1] == '?') {
            s += 2;
            ++i;
            continue;
        }
        auto nib = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
        const std::uint8_t want = static_cast<std::uint8_t>(nib(s[0]) << 4 | nib(s[1]));
        std::uint8_t have = 0;
        SIZE_T got = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), b + i, &have, 1, &got) || got != 1 || have != want) return false;
        s += 2;
        ++i;
    }
    return true;
}

// Ready or failed afterwards. Under g_acq_lock.
Ready AcquireLocked() noexcept {
    const Ready now = static_cast<Ready>(g_state.load());
    if (now == Ready::ready || now == Ready::failed) return now;
    if (steam::GetPhase() == steam::Phase::failed) {
        g_reason = "steam_not_ready";
        g_state.store(static_cast<int>(Ready::failed));
        return Ready::failed;
    }
    if (steam::GetPhase() != steam::Phase::ready) return Ready::pending;
    HMODULE mod = GetModuleHandleW(L"steam_api64.dll");
    auto fail = [](const char* why) {
        g_reason = why;
        g_state.store(static_cast<int>(Ready::failed));
        Log("[lobby] Steam lobbies off: %s", why);
        return Ready::failed;
    };
    if (!mod) return fail("no steam_api64.dll");
    unsigned checked = 0;
    for (Export& e : g_exports) {
        void* p = reinterpret_cast<void*>(GetProcAddress(mod, e.name));
        if (!p) {
            Log("[lobby] export %s missing", e.name);
            return fail("a matchmaking export is missing");
        }
        if (!CodeMatches(p, e.sig)) {
            Log("[lobby] export %s: its first bytes are not the ones read on 2026-12-10 (%s)", e.name, e.sig);
            return fail("a matchmaking export's bytes differ (another steam_api64.dll)");
        }
        *e.slot = p;
        ++checked;
    }
    const auto get_user = reinterpret_cast<GetHSteamUserFn>(GetProcAddress(mod, "SteamAPI_GetHSteamUser"));
    const auto find = reinterpret_cast<FindOrCreateUserInterfaceFn>(GetProcAddress(mod, "SteamInternal_FindOrCreateUserInterface"));
    if (!get_user || !find) return fail("no SteamInternal_FindOrCreateUserInterface");
    std::int32_t user = 0;
    void* mm = nullptr;
    void* utils = nullptr;
    if (!TryUser(get_user, &user) || !TryFind(find, user, kMatchmakingVersion, &mm) || !TryFind(find, 0, kUtilsVersion, &utils)) {
        InterlockedExchange(&g_fault, 1);
        return fail("SteamInternal_FindOrCreateUserInterface faulted");
    }
    Log("[lobby] interfaces: %s = %p (user %d), %s = %p; %u flat exports byte-checked", kMatchmakingVersion, mm, user, kUtilsVersion, utils, checked);
    if (!mm) return fail("steamclient did not give SteamMatchMaking009");
    if (!utils) return fail("steamclient did not give SteamUtils009");
    g_mm = mm;
    g_utils = utils;
    // the social part: optional (a miss turns only it off)
    {
        const char* miss = nullptr;
        unsigned sc = 0;
        for (Export& e : g_social_exports) {
            void* p = reinterpret_cast<void*>(GetProcAddress(mod, e.name));
            if (!p || !CodeMatches(p, e.sig)) {
                miss = e.name;
                break;
            }
            *e.slot = p;
            ++sc;
        }
        void* fr = nullptr;
        if (!miss && (!TryFind(find, user, kFriendsVersion, &fr) || !fr)) miss = kFriendsVersion;
        if (miss) {
            g_sf = SocialFns{};
            Log("[lobby] names / Steam blocks / recent players off: %s %s (the launcher's block list still applies; names show as \"%s\")", miss,
                std::strcmp(miss, kFriendsVersion) == 0 ? "not given" : "missing or its bytes differ", visit::kNoName);
        } else {
            g_friends = fr;
            g_social = true;
            g_filter_ready = TInitFilter();
            Log("[lobby] social: %s = %p; %u exports byte-checked (FilterText, GetFriendRelationship, SetPlayedWith); InitFilterText %s", kFriendsVersion, fr,
                sc, g_filter_ready ? "ok" : "said no (FilterText is still asked)");
        }
    }
    g_reason = "";
    g_state.store(static_cast<int>(Ready::ready));
    return Ready::ready;
}
Ready Acquire() noexcept {
    AcquireSRWLockExclusive(&g_acq_lock);
    const Ready r = AcquireLocked();
    ReleaseSRWLockExclusive(&g_acq_lock);
    return r;
}

void FormatLobby(std::uint64_t id, char* out, std::size_t cap) noexcept {
    std::snprintf(out, cap, "lobby ...%04u", static_cast<unsigned>(id % 10000));
}

// ---------------------------------------------------------------- the worker (visits)
SRWLOCK g_lock = SRWLOCK_INIT;  // the requests and results below
struct Shared {
    // host
    bool want_open = false;
    int episode = 0;
    bool leave = false;
    char chat[visit::kChatMax] = {};
    std::size_t chat_size = 0;
    bool chat_pending = false;
    bool have_lobby = false;
    bool joiner_new = false;
    std::uint64_t joiner = 0;
    // visitor
    bool search = false;
    int ep_limit = 0;
    bool worldwide = false;
    bool found_ready = false;
    Found found[kMaxFound];
    unsigned found_n = 0;
    bool join = false;
    std::uint64_t join_lobby = 0;
    int join_state = 0;
    std::uint64_t join_owner = 0;
    bool visitor_leave = false;
    int joiner_rel = -1;     // the joiner's / the owner's EFriendRelationship (-1 not known)
    int owner_rel = -1;
    // names, recent players (either role)
    bool name_req = false;
    char name_in[64] = {};
    int name_state = 0;      // 0 none / pending, 1 done, -1 failed
    char name_out[64] = {};
    std::uint64_t played_with = 0;
    bool chat_new = false;
    char chat_in[visit::kChatMax] = {};
    std::size_t chat_in_size = 0;
} g_sh;
volatile long g_worker = 0;

struct WorkerState {
    // host
    std::uint64_t lobby = 0;
    std::uint64_t create_call = 0;
    bool open_applied = false, joinable_applied = false;
    int episode_applied = -1;
    std::uint64_t seen[4] = {};
    unsigned seen_n = 0;
    // visitor
    std::uint64_t list_call = 0;
    std::uint64_t join_call = 0;
    std::uint64_t joined = 0;
    std::uint64_t owner = 0;
    int next_chat = 0;
};

void HostStep(WorkerState& w, std::uint64_t self) noexcept {
    bool want_open, leave, chat_pending;
    int episode;
    char chat[visit::kChatMax];
    std::size_t chat_size = 0;
    AcquireSRWLockExclusive(&g_lock);
    want_open = g_sh.want_open;
    leave = g_sh.leave;
    g_sh.leave = false;
    episode = g_sh.episode;
    chat_pending = g_sh.chat_pending;
    if (chat_pending) {
        std::memcpy(chat, g_sh.chat, sizeof(chat));
        chat_size = g_sh.chat_size;
        g_sh.chat_pending = false;
    }
    ReleaseSRWLockExclusive(&g_lock);
    char lname[24];
    if (leave && w.lobby) {
        FormatLobby(w.lobby, lname, sizeof(lname));
        TLeave(w.lobby);
        Log("[lobby] host: left %s", lname);
        w.lobby = 0;
        w.seen_n = 0;
        w.open_applied = w.joinable_applied = false;
        w.episode_applied = -1;
    }
    if (w.create_call) {
        LobbyCreatedT r{};
        const int p = TPoll(w.create_call, &r, sizeof(r), kLobbyCreated);
        if (p != 0) {
            w.create_call = 0;
            if (p > 0 && r.result == 1 && r.lobby) {
                w.lobby = r.lobby;
                w.seen_n = 0;
                w.open_applied = w.joinable_applied = false;
                w.episode_applied = -1;
                FormatLobby(w.lobby, lname, sizeof(lname));
                const bool ok = TSetData(w.lobby, visit::kKeyMark, "1") && TSetData(w.lobby, visit::kKeyBuild, g_build);
                Log("[lobby] host: %s created (public, 2 members)%s", lname, ok ? "" : "; its data did not set");
            } else {
                Log("[lobby] host: CreateLobby failed (call result %d, EResult %d): tried again in a while", p, r.result);
            }
        }
    }
    if (want_open && !w.lobby && !w.create_call && !leave) {
        w.create_call = TCreate(2);
        Log("[lobby] host: CreateLobby asked%s", w.create_call ? "" : " (no call handle)");
    }
    if (w.lobby) {
        if (episode != w.episode_applied) {
            char ep[8];
            std::snprintf(ep, sizeof(ep), "%d", episode);
            if (TSetData(w.lobby, visit::kKeyEpisode, ep)) w.episode_applied = episode;
        }
        if (want_open != w.open_applied || !w.joinable_applied) {
            const bool a = TSetData(w.lobby, visit::kKeyOpen, want_open ? "1" : "0");
            const bool b = TSetJoinable(w.lobby, want_open);
            w.open_applied = want_open;
            w.joinable_applied = a && b;
            FormatLobby(w.lobby, lname, sizeof(lname));
            Log("[lobby] host: %s %s (st_open %d, joinable %d)", lname, want_open ? "open" : "closed", a ? 1 : 0, b ? 1 : 0);
        }
        const int n = TNumMembers(w.lobby);
        for (int i = 0; i < n && i < 8; ++i) {
            const std::uint64_t m = TMember(w.lobby, i);
            if (!m || m == self) continue;
            bool seen = false;
            for (unsigned k = 0; k < w.seen_n; ++k) seen = seen || w.seen[k] == m;
            if (seen) continue;
            if (w.seen_n < 4) w.seen[w.seen_n++] = m;
            const int rel = TRelationship(m);  // Steam's own block list (visit_rules.hpp SteamBlocked)
            AcquireSRWLockExclusive(&g_lock);
            g_sh.joiner = m;
            g_sh.joiner_rel = rel;
            g_sh.joiner_new = true;
            ReleaseSRWLockExclusive(&g_lock);
        }
        if (chat_pending && chat_size) {
            const bool sent = TSendChat(w.lobby, chat, static_cast<int>(chat_size));
            Log("[lobby] host: the code line to the members-only chat: %s", sent ? "sent" : "NOT sent");
        }
    }
    SecureZeroMemory(chat, sizeof(chat));
    AcquireSRWLockExclusive(&g_lock);
    g_sh.have_lobby = w.lobby != 0;
    ReleaseSRWLockExclusive(&g_lock);
}

void VisitorStep(WorkerState& w) noexcept {
    bool search, join, leave;
    int ep_limit;
    bool worldwide;
    std::uint64_t join_lobby;
    AcquireSRWLockExclusive(&g_lock);
    search = g_sh.search;
    g_sh.search = false;
    ep_limit = g_sh.ep_limit;
    worldwide = g_sh.worldwide;
    join = g_sh.join;
    g_sh.join = false;
    join_lobby = g_sh.join_lobby;
    leave = g_sh.visitor_leave;
    g_sh.visitor_leave = false;
    ReleaseSRWLockExclusive(&g_lock);
    char lname[24];
    if (leave && w.joined) {
        FormatLobby(w.joined, lname, sizeof(lname));
        TLeave(w.joined);
        Log("[lobby] visitor: left %s", lname);
        w.joined = w.owner = 0;
        w.next_chat = 0;
    }
    if (search && !w.list_call) {
        w.list_call = TRequestList(g_build, ep_limit, false, worldwide ? visit::kDistanceWorldwide : visit::kDistanceClose);
        Log("[lobby] visitor: RequestLobbyList (st_build ours, st_open 1, st_ep <= %d, %s)%s", ep_limit, worldwide ? "worldwide" : "close region",
            w.list_call ? "" : " (no call handle)");
    }
    if (w.list_call) {
        std::uint32_t count = 0;
        const int p = TPoll(w.list_call, &count, sizeof(count), kLobbyMatchList);
        if (p != 0) {
            w.list_call = 0;
            Found found[kMaxFound];
            unsigned n = 0;
            for (std::uint32_t i = 0; p > 0 && i < count && n < kMaxFound; ++i) {
                Found& f = found[n];
                f = Found{};
                f.lobby = TByIndex(static_cast<int>(i));
                if (!f.lobby) continue;
                TGetData(f.lobby, visit::kKeyMark, f.mark, sizeof(f.mark));
                TGetData(f.lobby, visit::kKeyBuild, f.build, sizeof(f.build));
                TGetData(f.lobby, visit::kKeyOpen, f.open, sizeof(f.open));
                TGetData(f.lobby, visit::kKeySelftest, f.selftest, sizeof(f.selftest));
                TGetData(f.lobby, visit::kKeyEpisode, f.episode, sizeof(f.episode));
                ++n;
            }
            Log("[lobby] visitor: the lobby list: %u lobby(ies)%s", p > 0 ? count : 0u, p > 0 ? "" : " (the call failed)");
            AcquireSRWLockExclusive(&g_lock);
            std::memcpy(g_sh.found, found, sizeof(found));
            g_sh.found_n = n;
            g_sh.found_ready = true;
            ReleaseSRWLockExclusive(&g_lock);
        }
    }
    if (join && !w.join_call && !w.joined) {
        w.join_call = TJoin(join_lobby);
        FormatLobby(join_lobby, lname, sizeof(lname));
        Log("[lobby] visitor: JoinLobby %s%s", lname, w.join_call ? "" : " (no call handle)");
        if (!w.join_call) {
            AcquireSRWLockExclusive(&g_lock);
            g_sh.join_state = -1;
            ReleaseSRWLockExclusive(&g_lock);
        }
    }
    if (w.join_call) {
        LobbyEnterT r{};
        const int p = TPoll(w.join_call, &r, sizeof(r), kLobbyEnter);
        if (p != 0) {
            w.join_call = 0;
            const bool ok = p > 0 && r.response == 1 && r.lobby;
            if (ok) {
                w.joined = r.lobby;
                w.owner = TOwner(r.lobby);
                w.next_chat = 0;
            }
            Log("[lobby] visitor: the join %s (response %u)", ok ? "succeeded" : "was refused", r.response);
            const int rel = ok ? TRelationship(w.owner) : -1;
            AcquireSRWLockExclusive(&g_lock);
            g_sh.join_state = ok ? 1 : -1;
            g_sh.join_owner = ok ? w.owner : 0;
            g_sh.owner_rel = rel;
            ReleaseSRWLockExclusive(&g_lock);
        }
    }
    if (w.joined) {
        for (int k = 0; k < 16; ++k) {
            std::uint64_t user = 0;
            int type = 0;
            char buf[visit::kChatMax + 1] = {};
            const int n = TChatEntry(w.joined, w.next_chat, &user, buf, static_cast<int>(visit::kChatMax), &type);
            if (n <= 0) break;
            ++w.next_chat;
            if (type != kChatMsg || user != w.owner || w.owner == 0) continue;  // only the owner's lines
            AcquireSRWLockExclusive(&g_lock);
            std::memcpy(g_sh.chat_in, buf, visit::kChatMax);
            g_sh.chat_in_size = static_cast<std::size_t>(n);
            g_sh.chat_new = true;
            ReleaseSRWLockExclusive(&g_lock);
            SecureZeroMemory(buf, sizeof(buf));
        }
    }
}

void SocialStep() noexcept {
    bool name_req;
    char in[64];
    std::uint64_t pw;
    AcquireSRWLockExclusive(&g_lock);
    name_req = g_sh.name_req;
    g_sh.name_req = false;
    std::memcpy(in, g_sh.name_in, sizeof(in));
    pw = g_sh.played_with;
    g_sh.played_with = 0;
    ReleaseSRWLockExclusive(&g_lock);
    if (name_req) {
        char out[64] = {};
        const int n = g_social ? TFilter(out, sizeof(out), in) : -1;
        AcquireSRWLockExclusive(&g_lock);
        g_sh.name_state = n >= 0 && out[0] ? 1 : -1;
        std::memcpy(g_sh.name_out, out, sizeof(out));
        ReleaseSRWLockExclusive(&g_lock);
        Log("[lobby] FilterText on the other player's name: %s", !g_social ? "off (no social exports)" : n < 0 ? "FAILED" : out[0] ? "done" : "empty");
    }
    if (pw) {
        const bool ok = TPlayedWith(pw);
        Log("[lobby] SetPlayedWith (...%04u): %s", static_cast<unsigned>(pw % 10000), ok ? "done (Steam's recent players)" : g_social ? "FAILED" : "off");
    }
}

DWORD WINAPI Worker(void*) {
    WorkerState w;
    bool told = false;
    for (;;) {
        Sleep(100);
        const Ready r = Acquire();
        if (r == Ready::failed) {
            if (!told) Log("[lobby] the worker stops: %s", g_reason);
            return 0;
        }
        if (r != Ready::ready) continue;
        if (!told) {
            told = true;
            Log("[lobby] the worker runs (every Steam call on this thread, never the game thread)");
        }
        HostStep(w, steam::SelfId());
        VisitorStep(w);
        SocialStep();
        if (g_fault) return 0;
    }
}

// ---------------------------------------------------------------- the selftest
std::atomic<bool> g_test_running{false};
char g_last[200] = "not run";

template <class T>
int Wait(std::uint64_t call, T& out, int expected, std::uint64_t ms) noexcept {
    const ULONGLONG start = GetTickCount64();
    for (;;) {
        const int p = TPoll(call, &out, sizeof(T), expected);
        if (p != 0) return p;
        if (GetTickCount64() - start > ms) return 0;
        Sleep(50);
    }
}

const char* RunSelftest(std::uint64_t self, char* facts, std::size_t cap) noexcept {
    char lname[24];
    // S1 create
    const std::uint64_t call = TCreate(2);
    LobbyCreatedT created{};
    const int p = call ? Wait(call, created, kLobbyCreated, 20000) : -1;
    if (p <= 0 || created.result != 1 || !created.lobby) {
        Log("[lobby] S1: CreateLobby (public, 2): call %s, result %d, EResult %d", call ? "made" : "none", p, created.result);
        return g_fault ? "fault" : "create_failed";
    }
    const std::uint64_t lobby = created.lobby;
    FormatLobby(lobby, lname, sizeof(lname));
    Log("[lobby] S1: CreateLobby (public, 2): %s created (EResult 1)", lname);
    // S2 data (never a real visitor's match: st_selftest=1, st_open=0)
    const bool set = TSetData(lobby, visit::kKeyMark, "1") && TSetData(lobby, visit::kKeyBuild, g_build) && TSetData(lobby, visit::kKeySelftest, "1") &&
                     TSetData(lobby, visit::kKeyOpen, "0") && TSetJoinable(lobby, true);
    char back[64] = {}, back2[8] = {};
    TGetData(lobby, visit::kKeyBuild, back, sizeof(back));
    TGetData(lobby, visit::kKeySelftest, back2, sizeof(back2));
    const bool data_ok = set && std::strcmp(back, g_build) == 0 && std::strcmp(back2, "1") == 0;
    Log("[lobby] S2: SetLobbyData st=1 st_build st_selftest=1 st_open=0 + joinable: %s; read back: build %s, selftest %s", set ? "ok" : "FAILED",
        std::strcmp(back, g_build) == 0 ? "equal" : "DIFFERENT", back2);
    // S3 members and owner
    const int members = TNumMembers(lobby);
    const std::uint64_t m0 = members > 0 ? TMember(lobby, 0) : 0;
    const std::uint64_t owner = TOwner(lobby);
    const bool member_ok = members == 1 && m0 == self && owner == self;
    Log("[lobby] S3: members %d, member 0 is us %d, the owner is us %d", members, m0 == self ? 1 : 0, owner == self ? 1 : 0);
    // S4 a chat line to ourselves, read back (the code's path; this line is no code)
    static const char kLine[] = "STV1 selftest";
    const bool chat_sent = TSendChat(lobby, kLine, static_cast<int>(sizeof(kLine)));
    bool chat_back = false;
    int entries = 0;
    for (int t = 0; t < 100 && !chat_back && !g_fault; ++t) {
        for (int id = 0; id < 8; ++id) {
            std::uint64_t user = 0;
            int type = 0;
            char buf[visit::kChatMax] = {};
            const int n = TChatEntry(lobby, id, &user, buf, static_cast<int>(sizeof(buf)), &type);
            if (n <= 0) continue;
            ++entries;
            if (user == self && type == kChatMsg && n == static_cast<int>(sizeof(kLine)) && std::memcmp(buf, kLine, sizeof(kLine)) == 0) chat_back = true;
        }
        if (!chat_back) Sleep(50);
    }
    Log("[lobby] S4: SendLobbyChatMsg to our own lobby %s; read back with GetLobbyChatEntry: %s (%d entry reads)", chat_sent ? "ok" : "FAILED",
        chat_back ? "yes, the same bytes from us" : "no", entries);
    // S5 the lobby list with the selftest filter
    const std::uint64_t list = TRequestList(g_build, 0, true, visit::kDistanceWorldwide);
    std::uint32_t count = 0;
    const int lp = list ? Wait(list, count, kLobbyMatchList, 20000) : -1;
    bool listed = false;
    for (std::uint32_t i = 0; lp > 0 && i < count && i < 50; ++i) listed = listed || TByIndex(static_cast<int>(i)) == lobby;
    Log("[lobby] S5: RequestLobbyList (st=1, st_build ours, st_selftest=1, worldwide): %s, %u lobby(ies); our own lobby listed: %s",
        lp > 0 ? "completed" : lp == 0 ? "NO ANSWER in 20 s" : "FAILED", lp > 0 ? count : 0u, listed ? "yes" : "no");
    // S6 leave
    TLeave(lobby);
    Log("[lobby] S6: LeaveLobby %s%s", lname, g_fault ? " FAULTED" : "");
    std::snprintf(facts, cap, "create ok; data %s; members %s; chat to self %s; list %s (%u, own %s)", data_ok ? "ok" : "bad",
                  member_ok ? "ok" : "bad", chat_back ? "read back" : "not read back", lp > 0 ? "ok" : "failed", lp > 0 ? count : 0u, listed ? "listed" : "not listed");
    if (g_fault) return "fault";
    if (!data_ok) return "data_failed";
    if (!member_ok) return "members_failed";
    if (lp <= 0) return "list_failed";
    return nullptr;
}

DWORD WINAPI SelftestThread(void*) {
    const ULONGLONG deadline = GetTickCount64() + 45000;
    Log("[lobby] selftest start: one PC, one account: a public lobby of our own that no visitor matches (st_selftest=1, st_open=0), "
        "left at the end; no game-server call");
    steam::WantPump(true);
    if (steam::GetPhase() == steam::Phase::failed) steam::RetryAfterFailure(false);
    while (steam::GetPhase() == steam::Phase::waiting_for_steam && GetTickCount64() < deadline) Sleep(50);
    const char* why = nullptr;
    char facts[160] = "-";
    Ready r = Ready::pending;
    while ((r = Acquire()) == Ready::pending && GetTickCount64() < deadline) Sleep(50);
    if (r != Ready::ready) why = r == Ready::failed ? g_reason : "steam_not_ready";
    else why = RunSelftest(steam::SelfId(), facts, sizeof(facts));
    std::snprintf(g_last, sizeof(g_last), "verdict %s%s%s; %s", why ? "fail" : "pass", why ? ", reason " : "", why ? why : "", facts);
    Log("[lobby] verdict %s%s%s: %s", why ? "fail" : "pass", why ? " (" : "", why ? why : "", facts);
    g_test_running.store(false);
    return 0;
}

}  // namespace

void Install(const Config&) noexcept { std::snprintf(g_build, sizeof(g_build), "%s", ST_BUILD_ID); }

void Want() noexcept {
    if (InterlockedCompareExchange(&g_worker, 1, 0) != 0) return;
    if (g_state.load() == static_cast<int>(Ready::off)) g_state.store(static_cast<int>(Ready::pending));
    steam::WantPump(true);
    HANDLE t = CreateThread(nullptr, 0, &Worker, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
    else {
        g_reason = "no worker thread";
        g_state.store(static_cast<int>(Ready::failed));
        Log("[lobby] the worker thread did not start (error %lu)", GetLastError());
    }
}

Ready State() noexcept { return static_cast<Ready>(g_state.load()); }
const char* FailReason() noexcept { return g_reason; }

void HostAdvertise(bool open, int episode) noexcept {
    AcquireSRWLockExclusive(&g_lock);
    g_sh.want_open = open;
    g_sh.episode = episode;
    if (!open) g_sh.joiner_new = false;  // a member who came in while it closes is never announced to a later open
    ReleaseSRWLockExclusive(&g_lock);
}
void HostLeave() noexcept {
    AcquireSRWLockExclusive(&g_lock);
    g_sh.want_open = false;
    g_sh.leave = true;
    g_sh.joiner_new = false;
    ReleaseSRWLockExclusive(&g_lock);
}
bool HostTakeJoiner(std::uint64_t* member, int* relationship) noexcept {
    AcquireSRWLockExclusive(&g_lock);
    const bool got = g_sh.joiner_new;
    if (got && member) *member = g_sh.joiner;
    if (got && relationship) *relationship = g_sh.joiner_rel;
    g_sh.joiner_new = false;
    ReleaseSRWLockExclusive(&g_lock);
    return got;
}
void HostSendChat(const char* bytes, std::size_t size) noexcept {
    if (!bytes || !size || size > visit::kChatMax) return;
    AcquireSRWLockExclusive(&g_lock);
    std::memcpy(g_sh.chat, bytes, size);
    g_sh.chat_size = size;
    g_sh.chat_pending = true;
    ReleaseSRWLockExclusive(&g_lock);
}
bool HostHasLobby() noexcept {
    AcquireSRWLockShared(&g_lock);
    const bool h = g_sh.have_lobby;
    ReleaseSRWLockShared(&g_lock);
    return h;
}

void VisitorSearch(int episode_limit, bool worldwide) noexcept {
    AcquireSRWLockExclusive(&g_lock);
    g_sh.search = true;
    g_sh.ep_limit = episode_limit;
    g_sh.worldwide = worldwide;
    ReleaseSRWLockExclusive(&g_lock);
}
bool VisitorTakeFound(Found* out, unsigned cap, unsigned* n) noexcept {
    AcquireSRWLockExclusive(&g_lock);
    const bool ready = g_sh.found_ready;
    if (ready) {
        const unsigned k = g_sh.found_n < cap ? g_sh.found_n : cap;
        for (unsigned i = 0; i < k && out; ++i) out[i] = g_sh.found[i];
        if (n) *n = k;
        g_sh.found_ready = false;
    }
    ReleaseSRWLockExclusive(&g_lock);
    return ready;
}
void VisitorJoin(std::uint64_t lobby) noexcept {
    AcquireSRWLockExclusive(&g_lock);
    g_sh.join = true;
    g_sh.join_lobby = lobby;
    g_sh.join_state = 0;
    g_sh.join_owner = 0;
    ReleaseSRWLockExclusive(&g_lock);
}
int VisitorJoinState(std::uint64_t* owner, int* relationship) noexcept {
    AcquireSRWLockShared(&g_lock);
    const int s = g_sh.join_state;
    if (owner) *owner = g_sh.join_owner;
    if (relationship) *relationship = g_sh.owner_rel;
    ReleaseSRWLockShared(&g_lock);
    return s;
}
bool VisitorTakeChat(char* out, std::size_t cap, std::size_t* size) noexcept {
    AcquireSRWLockExclusive(&g_lock);
    const bool got = g_sh.chat_new && out && cap >= g_sh.chat_in_size;
    if (got) {
        std::memcpy(out, g_sh.chat_in, g_sh.chat_in_size);
        if (size) *size = g_sh.chat_in_size;
        SecureZeroMemory(g_sh.chat_in, sizeof(g_sh.chat_in));
    }
    g_sh.chat_new = false;
    ReleaseSRWLockExclusive(&g_lock);
    return got;
}
void VisitorLeave() noexcept {
    AcquireSRWLockExclusive(&g_lock);
    g_sh.visitor_leave = true;
    g_sh.join_state = 0;
    ReleaseSRWLockExclusive(&g_lock);
}

void FilterName(const char* name) noexcept {
    AcquireSRWLockExclusive(&g_lock);
    std::snprintf(g_sh.name_in, sizeof(g_sh.name_in), "%s", name ? name : "");
    g_sh.name_req = true;
    g_sh.name_state = 0;
    g_sh.name_out[0] = 0;
    ReleaseSRWLockExclusive(&g_lock);
}
int FilteredName(char* out, std::size_t cap) noexcept {
    if (State() == Ready::failed) return -1;
    AcquireSRWLockShared(&g_lock);
    const int s = g_sh.name_state;
    if (s == 1 && out && cap) std::snprintf(out, cap, "%s", g_sh.name_out);
    ReleaseSRWLockShared(&g_lock);
    return s;
}
void PlayedWith(std::uint64_t id) noexcept {
    AcquireSRWLockExclusive(&g_lock);
    g_sh.played_with = id;
    ReleaseSRWLockExclusive(&g_lock);
}

bool Command(int op, char* msg, std::size_t cap) noexcept {
    if (op == 0) return std::snprintf(msg, cap, "visit selftest: %s%s", g_test_running.load() ? "running; last " : "", g_last), true;
    if (op != 1) return std::snprintf(msg, cap, "visit selftest: 0 status, 1 run"), false;
    const bool gate = automation::Enabled() || (dev::Enabled() && dev::RealSaveRefusal() == nullptr);
    if (!gate) return std::snprintf(msg, cap, "visit selftest: hidden runs, or dev tools on a sandboxed save only"), false;
    if (g_worker) return std::snprintf(msg, cap, "visit selftest: a visit uses the lobbies in this game: not run"), false;
    if (g_test_running.exchange(true)) return std::snprintf(msg, cap, "visit selftest: already running"), false;
    HANDLE t = CreateThread(nullptr, 0, &SelftestThread, nullptr, 0, nullptr);
    if (!t) {
        g_test_running.store(false);
        Log("[lobby] the selftest thread did not start (error %lu)", GetLastError());
        return std::snprintf(msg, cap, "visit selftest: no thread"), false;
    }
    CloseHandle(t);
    return std::snprintf(msg, cap, "visit selftest: started ('[lobby] ...' lines, the verdict last)"), true;
}

}  // namespace st::lobby
