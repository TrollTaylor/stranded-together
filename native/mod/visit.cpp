// Friendly visits: the host's and the visitor's controllers (visit.hpp; the pure machines in visit_rules.hpp).
#include "visit.hpp"

#include <windows.h>
#include <bcrypt.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

#include "automation.hpp"
#include "coop_session.hpp"
#include "cut_follow.hpp"
#include "enemy_combat.hpp"
#include "like_relay.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "res_ledger.hpp"
#include "save_guard.hpp"
#include "steam_lobby.hpp"
#include "steam_owner.hpp"
#include "stcoop/link_crypto.hpp"
#include "stcoop/steam_join_code.hpp"
#include "story_state.hpp"
#include "vehicle_drive.hpp"
#include "visit_rules.hpp"

namespace st::visit {
namespace {

namespace lk = stcoop::link;

enum class Mode : std::uint8_t { off, host, visitor };
enum class Matcher : std::uint8_t { none, broker, lobby };

Mode g_mode = Mode::off;
Matcher g_matcher = Matcher::none;
bool g_star = false;
double g_len_ms = 1200000, g_cool_ms = 600000;
int g_ep_max = 0;
std::uint64_t g_blocked[32] = {};
unsigned g_blocked_n = 0;
std::atomic<bool> g_ff_off{false};
std::atomic<bool> g_visitor_active{false};
// (review) the ruleset held after the finish until the link's next session (visit_rules.hpp HoldEnds): g_hold_generation is the
// link generation of the visit's end (game thread only)
std::atomic<bool> g_rules_hold{false};
std::uint32_t g_hold_generation = 0;
char g_build[64] = {};
wchar_t g_broker_dir[MAX_PATH] = {};
double g_next_tick = 0;

// ---------------------------------------------------------------- the ruleset's host-side state (the second half)
SRWLOCK g_built_lock = SRWLOCK_INIT;
BuiltSet g_built;                       // the visitor's structures of this visit (world_share NoteBuilt)
std::atomic<unsigned> g_refused[kRuleCount] = {};
std::atomic<unsigned> g_hits{0};        // her hits the host applied during this visit
bool g_names = false;                   // FilterText reachable (the lobby worker runs: Steam lobbies, or the broker with Steam up)

// The launcher's tally (stranded_together\visit-tally.txt; launcher visit_tally): one line per finished visit that reached the
// world: "helper <minutes>" on the host (a visitor helped), "helped <minutes>" on the visitor. No names, no IDs.
void AppendTally(const char* kind, unsigned minutes) noexcept {
    const wchar_t* dir = automation::BaseModDir();
    if (!dir || !dir[0]) return;
    wchar_t path[MAX_PATH];
    if (std::swprintf(path, MAX_PATH, L"%s\\visit-tally.txt", dir) <= 0) return;
    const HANDLE h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        Log("[visit] the tally line NOT written (error %lu)", GetLastError());
        return;
    }
    char line[48];
    const int n = std::snprintf(line, sizeof(line), "%s %u\r\n", kind, minutes);
    DWORD wrote = 0;
    const BOOL ok = n > 0 && WriteFile(h, line, static_cast<DWORD>(n), &wrote, nullptr);
    CloseHandle(h);
    Log("[visit] the launcher's tally: \"%s %u\" %s", kind, minutes, ok ? "added" : "NOT added");
}

// The other player's name for an info-log line: asked of FilterText once it is known (the partner's HELLO may come a moment
// after the link), then shown filtered, or kNoName (never the raw name) when it is not known or not filtered in time.
struct NameJob {
    bool on = false;
    double since = 0;
    char line_kind = 0;  // 'a' the host's arrival line, 'h' the visitor's helping line
    unsigned minutes = 0;
};
NameJob g_name;

void StartName(char kind, double now, unsigned minutes) noexcept {
    g_name = NameJob{};
    g_name.on = true;
    g_name.since = now;
    g_name.line_kind = kind;
    g_name.minutes = minutes;
}
// (review) The other player's name everywhere it is shown during a visit (the name tag over her porter, every info-log line
// that names the partner): link::SetShownName gives kNoName until FilterText answers, then its answer; never the raw name.
// The host: while the visit's rules are on; a visitor: her whole run (every host she meets is a stranger).
struct ShownName {
    bool set = false;       // link::SetShownName(true) in force
    bool asked = false;     // FilterText asked for the name of session `gen`
    bool done = false;      // its answer came (filtered or not)
    bool filtered = false;  // `name` is FilterText's answer
    std::uint32_t gen = 0;
    char name[64] = {};
};
ShownName g_sn;

void ShownNameTick() noexcept {
    const bool on = (g_mode == Mode::host && RulesOn()) || (g_mode == Mode::visitor && g_visitor_active.load());
    if (!on) {
        if (g_sn.set) {
            link::SetShownName(false, nullptr);
            Log("[visit] %s: the other player's name is no longer replaced (no visit)", g_mode == Mode::host ? "host" : "visitor");
        }
        g_sn = ShownName{};
        return;
    }
    if (!g_sn.set) {
        link::SetShownName(true, kNoName);
        g_sn.set = true;
        Log("[visit] %s: the other player's name is shown as \"%s\" (name tag and info log) until FilterText answers",
            g_mode == Mode::host ? "host" : "visitor", kNoName);
    }
    char raw[64] = {};
    std::uint32_t gen = 0;
    const bool have = link::PeerNameRaw(raw, sizeof(raw), &gen) && raw[0];
    if (have && g_sn.asked && gen != g_sn.gen) {  // another session's name: shown as the plain word until it is filtered
        g_sn.asked = g_sn.done = g_sn.filtered = false;
        link::SetShownName(true, kNoName);
    }
    if (have && !g_sn.asked && g_names) {
        lobby::FilterName(raw);
        g_sn.asked = true;
        g_sn.gen = gen;
    }
    SecureZeroMemory(raw, sizeof(raw));
    if (g_sn.asked && !g_sn.done) {
        char name[64] = {};
        const int s = lobby::FilteredName(name, sizeof(name));
        if (s != 0) {
            g_sn.done = true;
            g_sn.filtered = s == 1 && name[0];
            if (g_sn.filtered) {
                std::snprintf(g_sn.name, sizeof(g_sn.name), "%s", name);
                link::SetShownName(true, name);
            }
            Log("[visit] %s: the other player's name %s (name tag and info log)", g_mode == Mode::host ? "host" : "visitor",
                g_sn.filtered ? "through FilterText" : "not filterable: the plain word");
        }
        SecureZeroMemory(name, sizeof(name));
    }
}

void NameTick(double now) noexcept {
    ShownNameTick();
    if (!g_name.on) return;
    if (g_names && !g_sn.done && now - g_name.since < kNameWaitMs) return;
    const bool filtered = g_sn.filtered && g_sn.name[0];
    char line[160];
    if (g_name.line_kind == 'a') FormatArrived(line, sizeof(line), filtered ? g_sn.name : nullptr);
    else FormatHelping(line, sizeof(line), filtered ? g_sn.name : nullptr, g_name.minutes);
    const bool posted = nativeui::Post(line);
    Log("[visit] %s: the info-log line \"%s\" %s (the name %s)", g_mode == Mode::host ? "host" : "visitor",
        g_name.line_kind == 'a' ? "<visitor> has come to help you" : "You are helping <host>: <n> minutes", posted ? "posted" : "NOT posted",
        filtered ? "through FilterText" : !g_names ? "not filterable here: the plain word" : !g_sn.asked ? "not known in time: the plain word"
                 : !g_sn.done ? "not filtered in time: the plain word" : "not filterable: the plain word");
    g_name.on = false;
}

// ---------------------------------------------------------------- the test broker's files (hidden runs only)
std::wstring BrokerPath(const wchar_t* name) { return std::wstring(g_broker_dir) + L"\\" + name; }
bool BrokerWrite(const wchar_t* name, const char* line) noexcept {
    try {
        CreateDirectoryW(g_broker_dir, nullptr);
        const std::wstring p = BrokerPath(name), tmp = p + L".tmp";
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD put = 0;
        const DWORD n = static_cast<DWORD>(std::strlen(line));
        const bool ok = WriteFile(h, line, n, &put, nullptr) && put == n;
        CloseHandle(h);
        return ok && MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING);
    } catch (...) {
        return false;
    }
}
bool BrokerRead(const wchar_t* name, char* out, std::size_t cap) noexcept {
    out[0] = 0;
    try {
        const std::wstring p = BrokerPath(name);
        HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD got = 0;
        const bool ok = ReadFile(h, out, static_cast<DWORD>(cap - 1), &got, nullptr) != 0;
        CloseHandle(h);
        out[ok ? got : 0] = 0;
        return ok && got > 0;
    } catch (...) {
        return false;
    }
}
void BrokerRemove(const wchar_t* name) noexcept {
    try {
        DeleteFileW(BrokerPath(name).c_str());
    } catch (...) {
    }
}

bool NewSecret(char (&out)[lk::kSecretChars]) noexcept {
    std::uint8_t r[lk::kSecretChars] = {};
    if (BCryptGenRandom(nullptr, r, sizeof(r), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return false;
    for (std::size_t i = 0; i < lk::kSecretChars; ++i) out[i] = lk::kCrockford[r[i] & 31];
    SecureZeroMemory(r, sizeof(r));
    return true;
}

int HostEpisode() noexcept {
    storyrules::Summary s;
    if (!story::ReadNow(&s) || !s.valid) return -1;
    // The episode facts are not set yet at the very start of the story (story-pack manualsave15, Order 1: "episode unknown",
    // main done 0/60, run 20261210-021322): with no main order done yet that is episode 1 (nothing later can show).
    if (s.episode < 0) return s.main_done == 0 ? 1 : -1;
    return s.episode < 1 ? 1 : s.episode;  // the prologue counts as episode 1 (nothing of a later one shows)
}

// ---------------------------------------------------------------- the host
struct Host {
    HostMachine m;
    int episode = -1;
    double episode_ms = -1e18;
    // the fresh autosave of an accepted visit (the late join waits for it, at most kFreshMs)
    bool fresh = false;
    double fresh_since = 0, fresh_next_post = 0;
    unsigned fresh_seen = 0;
    int fresh_posts = 0;
    bool lobby_wanted = false;
    std::uint64_t visitor = 0;  // the visitor's SteamID (0: the test broker)
    bool thanks_arrived = false;  // the visitor reached the world in this visit (the timer ran)
    double thanks_ms = 0;         // how long she stayed (from the timer's start to the end)
} g_h;
constexpr double kFreshMs = 60000;

void FreshDone(const char* how) noexcept {
    if (!g_h.fresh) return;
    g_h.fresh = false;
    coop::HoldLateJoin(false);
    Log("[visit] host: the fresh autosave: %s; the late join goes on (the newest save goes to the visitor)", how);
}

void FreshTick(double now) noexcept {
    if (!g_h.fresh) return;
    int type = 0, index = 0;
    bool ok = false;
    while (saveguard::TakeFinished(&g_h.fresh_seen, &type, &index, &ok)) {
        if (ok) {
            char how[64];
            if (index >= 0) std::snprintf(how, sizeof(how), "%s%d written", type == 4 ? "autosave" : "manualsave", index);
            else std::snprintf(how, sizeof(how), "%s written", type == 4 ? "an autosave" : "a save");
            FreshDone(how);
            return;
        }
    }
    if (now - g_h.fresh_since >= kFreshMs) {
        FreshDone("none within 60 s (the newest existing save goes)");
        return;
    }
    if (now < g_h.fresh_next_post || saveguard::Busy()) return;
    const char* block = coop::HostSafeBlock();
    if (block) {
        g_h.fresh_next_post = now + 2000;
        return;
    }
    char msg[200] = {};
    const saveguard::FollowSaveResult r = saveguard::FollowSave(msg, sizeof(msg));
    ++g_h.fresh_posts;
    g_h.fresh_next_post = now + 10000;
    Log("[visit] host: the fresh autosave asked of the game (request %d): %s", g_h.fresh_posts, msg);
    if (r == saveguard::FollowSaveResult::off || r == saveguard::FollowSaveResult::fault) FreshDone("the game's autosave request is off");
}

void HostOpenAd(bool open) noexcept {
    if (g_matcher == Matcher::broker) {
        if (open) {
            char line[96];
            std::snprintf(line, sizeof(line), "open %d %s", g_h.episode, g_build);
            const bool ok = BrokerWrite(L"open.txt", line);
            Log("[visit] host: open for a visitor (test broker: open.txt %s; episode %d)", ok ? "written" : "NOT written", g_h.episode);
        } else {
            BrokerRemove(L"open.txt");
        }
    } else if (g_matcher == Matcher::lobby) {
        lobby::HostAdvertise(open, g_h.episode);
        if (open) Log("[visit] host: open for a visitor (a public Steam lobby, episode %d)", g_h.episode);
    }
}

bool HostAccept(std::uint64_t visitor) noexcept {
    char secret[lk::kSecretChars];
    if (!NewSecret(secret)) {
        Log("[visit] host: no random secret (BCryptGenRandom failed): the visitor is not taken");
        return false;
    }
    if (!link::VisitBegin(secret, visitor)) {
        SecureZeroMemory(secret, sizeof(secret));
        return false;
    }
    g_ff_off.store(true);
    g_rules_hold.store(false);
    AcquireSRWLockExclusive(&g_built_lock);
    g_built.Clear();
    ReleaseSRWLockExclusive(&g_built_lock);
    g_hits.store(0);
    for (auto& r : g_refused) r.store(0);
    g_h.visitor = visitor;
    g_h.thanks_arrived = false;
    g_h.thanks_ms = 0;
    bool handed = false;
    if (g_matcher == Matcher::broker) {
        char line[40] = "code ";
        std::memcpy(line + 5, secret, lk::kSecretChars);
        line[5 + lk::kSecretChars] = 0;
        BrokerRemove(L"open.txt");
        handed = BrokerWrite(L"code.txt", line);
        SecureZeroMemory(line, sizeof(line));
    } else {
        char code[stcoop::steam_code::kCodeBuffer] = {};
        char chat[kChatMax] = {};
        std::size_t n = 0;
        if (stcoop::steam_code::Format(secret, steam::SelfId(), code, sizeof(code)) && (n = FormatChat(code, chat, sizeof(chat))) != 0) {
            lobby::HostSendChat(chat, n);
            handed = true;
        }
        lobby::HostAdvertise(false, g_h.episode);  // not joinable any more: one visitor
        SecureZeroMemory(code, sizeof(code));
        SecureZeroMemory(chat, sizeof(chat));
    }
    SecureZeroMemory(secret, sizeof(secret));
    char who[24] = "(broker)";
    if (visitor) std::snprintf(who, sizeof(who), "...%04u", static_cast<unsigned>(visitor % 10000));
    Log("[visit] host: a visitor joined (%s): taken (no prompt); the per-visit code %s; the friends' code is refused until the visit ends",
        who, handed ? "handed over (never logged)" : "NOT handed over");
    // the visit's fresh autosave: the late join waits for it (coop::HoldLateJoin)
    g_h.fresh = true;
    g_h.fresh_since = link::NowMsPrecise();
    g_h.fresh_next_post = 0;
    g_h.fresh_posts = 0;
    g_h.fresh_seen = saveguard::FinishedCount();
    coop::HoldLateJoin(true);
    Log("[visit] host: a fresh autosave first (at the next safe point; 60 s at most): the visitor loads your world as it is now");
    return true;
}

void HostSendVis(std::uint8_t type, EndReason reason, double len_ms) noexcept {
    VisMsg v;
    v.type = type;
    v.reason = reason;
    v.minutes = static_cast<std::uint16_t>(type == kVisInfo ? (len_ms + 59999) / 60000 : 0);
    std::uint8_t b[kVisSize];
    const std::size_t n = EncodeVis(v, b, sizeof(b));
    const bool sent = n && link::SendVisit(b, n);
    Log("[visit] host: VIS1 %s%s%s sent: %s", type == kVisInfo ? "INFO" : "END", type == kVisEnd ? " " : "", type == kVisEnd ? EndReasonName(reason) : "",
        sent ? "yes" : "NO (no link)");
}

void HostStep(double now) noexcept {
    if (now - g_h.episode_ms >= 5000) {
        g_h.episode_ms = now;
        g_h.episode = HostEpisode();
    }
    const link::Info li = link::GetInfo();
    HostIn in;
    in.visits = g_matcher != Matcher::none && !(g_matcher == Matcher::lobby && lobby::State() == lobby::Ready::failed);
    in.star = g_star;
    in.link_connected = li.connected;
    in.friend_linked = !link::VisitActive() && (li.connected || li.pinned);
    std::uint32_t counter = 0;
    in.in_world = coop::WorldReady(&counter);
    in.unsafe = g_h.episode < 1 ? "the episode is not known" : coop::HostSafeBlock();
    in.visitor_in_world = coop::PartnerInWorld();
    std::uint64_t joiner = 0;
    if (g_h.m.state != HostState::open && g_matcher == Matcher::lobby && lobby::HostTakeJoiner(nullptr, nullptr))
        Log("[visit] host: a lobby member came in while not open: dropped (never taken at a later open)");
    if (g_h.m.state == HostState::open) {
        if (g_matcher == Matcher::broker) {
            char line[32];
            in.joined = BrokerRead(L"join.txt", line, sizeof(line)) && std::strncmp(line, "join", 4) == 0;
        } else if (g_matcher == Matcher::lobby) {
            int rel = -1;
            in.joined = lobby::HostTakeJoiner(&joiner, &rel);
            in.joined_blocked = in.joined && (IsBlocked(g_blocked, g_blocked_n, joiner) || SteamBlocked(rel));
            if (in.joined_blocked)
                Refused(Rule::blocked, IsBlocked(g_blocked, g_blocked_n, joiner) ? "a joiner on the launcher's block list" : "a joiner blocked or ignored on Steam");
        }
    }
    const HostState before = g_h.m.state;
    if (before == HostState::closed && !HostMayOpen(in)) {  // why not open: one line when the reason changes (at most every 15 s)
        const char* why = !in.visits ? "no matchmaking" : in.star ? "max_players 3" : in.friend_linked ? "a friend is linked" : !in.in_world ? "not in the world"
                          : in.unsafe ? in.unsafe : "?";
        static const char* told = nullptr;
        static double told_ms = -1e18;
        if ((why != told || now - told_ms >= 60000) && now - told_ms >= 15000) {
            told = why;
            told_ms = now;
            Log("[visit] host: closed: %s", why);
        }
    }
    HostAction a = visit::HostTick(g_h.m, in, now, g_len_ms, g_cool_ms);
    if (g_h.m.state == HostState::visiting && g_h.m.timer_start_ms) g_h.thanks_ms = now - g_h.m.timer_start_ms;
    if (a == HostAction::accept && !HostAccept(joiner)) {
        // VisitBegin refused (a friend came in) or no secret: closed again, the visitor's join is dropped
        g_h.m.state = HostState::closed;
        g_h.m.ok_since_ms = 0;
        if (g_matcher == Matcher::broker) BrokerRemove(L"join.txt");
        else lobby::HostLeave();
        Log("[visit] host: the visitor was not taken (see above): closed");
        a = HostAction::none;
    }
    switch (a) {
        case HostAction::none: break;
        case HostAction::open: HostOpenAd(true); break;
        case HostAction::close:
            HostOpenAd(false);
            Log("[visit] host: closed (%s)", in.friend_linked ? "a friend is linked" : !in.in_world ? "not in the world" : in.unsafe ? in.unsafe : "visits off");
            break;
        case HostAction::refuse:
            Log("[visit] host: a blocked player joined: refused; a fresh lobby later");
            lobby::HostLeave();
            break;
        case HostAction::accept: break;  // HostAccept above
        case HostAction::connected:
            Log("[visit] host: the visitor's link is up (visit %u of this run): visiting; the timer starts when the visitor is in the world (%.0f s)",
                g_h.m.visits, g_len_ms / 1000.0);
            HostSendVis(kVisInfo, EndReason::none, g_len_ms);
            StartName('a', now, 0);  // "<visitor> has come to help you" (the name through FilterText)
            if (g_h.visitor && g_names) lobby::PlayedWith(g_h.visitor);
            else Log("[visit] host: SetPlayedWith skipped (%s)", g_h.visitor ? "no Steam social calls here" : "the test broker: no SteamID");
            break;
        case HostAction::timer:
            Log("[visit] host: the visitor is in the world: the timer runs (%.0f s)", g_len_ms / 1000.0);
            g_h.thanks_arrived = true;
            break;
        case HostAction::warn:
            Log("[visit] host: the visit ends in %.0f s", kWarnLeftMs / 1000.0);
            nativeui::Post("The visit ends in 2 minutes");
            break;
        case HostAction::end: {
            Log("[visit] host: the visit ends (%s, from %s)", EndReasonName(g_h.m.reason), HostStateName(before));
            // the thank-you (visit_rules.hpp ThanksLikes): host -> visitor LIKE, shown on her HUD only (presentation)
            Deeds d;
            d.arrived = g_h.thanks_arrived;
            d.minutes = static_cast<unsigned>(g_h.thanks_ms / 60000.0);
            AcquireSRWLockShared(&g_built_lock);
            d.builds = g_built.n;
            ReleaseSRWLockShared(&g_built_lock);
            d.hits = g_hits.load();
            const unsigned likes = ThanksLikes(d);
            const char* why = nullptr;
            const bool sent = likes && likes::SendVisitThanks(likes, &why);
            Log("[visit] host: the thank-you: %u like(s) to the visitor (arrived %d, %u min, %u build(s), %u hit(s)): %s%s", likes, d.arrived ? 1 : 0, d.minutes,
                d.builds, d.hits, !likes ? "none (she never arrived)" : sent ? "sent" : "NOT sent: ", likes && !sent ? (why ? why : "?") : "");
            HostSendVis(kVisEnd, g_h.m.reason, 0);
            break;
        }
        case HostAction::finish: {
            FreshDone("not needed any more (the visit is over)");
            link::VisitEnd();
            // (review) the visitor's messages still queued in the link are drained after this: the rules hold until the link's
            // next session (HoldEnds), friendly fire is free again now (no partner)
            g_hold_generation = link::Generation();
            g_rules_hold.store(true);
            g_ff_off.store(false);
            Log("[visit] host: the visit's rules hold until the link's next session (what the visitor sent before the cut is still refused)");
            if (g_matcher == Matcher::broker) {
                BrokerRemove(L"code.txt");
                BrokerRemove(L"join.txt");
                BrokerRemove(L"open.txt");
            } else {
                lobby::HostLeave();
            }
            Log("[visit] host: visit over (%s): the visitor's link cut, unpinned, the friends' code back; open again in %.0f s at the earliest",
                EndReasonName(g_h.m.reason), g_cool_ms / 1000.0);
            {
                char t[200];
                int at = 0;
                for (unsigned i = 0; i < kRuleCount && at < static_cast<int>(sizeof(t)) - 24; ++i)
                    at += std::snprintf(t + at, sizeof(t) - at, "%s%s %u", i ? ", " : "", RuleName(static_cast<Rule>(i)), g_refused[i].load());
                Log("[visit] host: the visit's refusals: %s", t);
            }
            if (g_h.thanks_arrived) AppendTally("helper", static_cast<unsigned>(g_h.thanks_ms / 60000.0));
            nativeui::Post(kVisitOverLine);
            break;
        }
        case HostAction::reopen: Log("[visit] host: the pause after the visit is over: open again when safe"); break;
    }
    FreshTick(now);
}

// ---------------------------------------------------------------- the visitor
struct Visitor {
    VisitorMachine m;
    bool found = false;
    std::uint64_t found_lobby = 0;
    std::uint64_t host_id = 0;
    std::uint64_t tried[16] = {};
    unsigned tried_n = 0;
    unsigned searches = 0;
    bool code = false;
    char secret[lk::kSecretChars] = {};
    bool failed = false;
    bool end = false;
    EndReason end_reason = EndReason::none;
    double end_ms = 0;
    unsigned minutes = 0;
    bool lingered = false;
    double arrived_ms = 0;  // when she reached the host's world (0: never)
    char label[96] = {};
} g_v;

void VisitorFindBroker() noexcept {
    char line[128];
    if (!BrokerRead(L"open.txt", line, sizeof(line))) return;
    int ep = 0;
    char build[64];
    if (!ParseBrokerOpen(line, &ep, build, sizeof(build))) return;
    if (std::strcmp(build, g_build) != 0) return;
    if (!EpisodeAllowed(ep, g_ep_max)) {
        static double told = -1e18;
        const double now = link::NowMsPrecise();
        if (now - told > 60000) Log("[visit] visitor: a host at episode %d is past your limit (%d): skipped (spoilers)", ep, g_ep_max), told = now;
        return;
    }
    g_v.found = true;
    Log("[visit] visitor: a host is open (test broker; episode %d, the same build)", ep);
}

void VisitorFindLobby() noexcept {
    lobby::Found f[lobby::kMaxFound];
    unsigned n = 0;
    if (!lobby::VisitorTakeFound(f, lobby::kMaxFound, &n)) return;
    VisitorSide me;
    me.build = g_build;
    me.self = steam::SelfId();
    me.episode_limit = g_ep_max;
    me.blocked = g_blocked;
    me.blocked_n = g_blocked_n;
    me.tried = g_v.tried;
    me.tried_n = g_v.tried_n;
    std::uint64_t ok[lobby::kMaxFound];
    unsigned k = 0, skipped[16] = {};
    for (unsigned i = 0; i < n; ++i) {
        LobbyView v;
        v.lobby = f[i].lobby;
        v.mark = f[i].mark;
        v.build = f[i].build;
        v.open = f[i].open;
        v.selftest = f[i].selftest;
        v.episode = ParseEpisode(f[i].episode);
        const Skip s = CheckLobby(v, me);
        if (s == Skip::none) ok[k++] = f[i].lobby;
        else ++skipped[static_cast<unsigned>(s) & 15];
    }
    Log("[visit] visitor: %u lobby(ies) listed, %u usable (skipped: spoiler %u, tried %u, other build %u, closed %u)", n, k,
        skipped[static_cast<unsigned>(Skip::spoiler)], skipped[static_cast<unsigned>(Skip::tried)], skipped[static_cast<unsigned>(Skip::other_build)],
        skipped[static_cast<unsigned>(Skip::closed)]);
    if (!k) return;
    std::uint32_t r = 0;
    BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&r), sizeof(r), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    g_v.found_lobby = ok[PickIndex(k, r)];
    g_v.found = true;
}

void VisitorTried(std::uint64_t id) noexcept {
    if (id && g_v.tried_n < 16) g_v.tried[g_v.tried_n++] = id;
}

void VisitorJoinTick() noexcept {
    if (g_matcher == Matcher::broker) {
        char line[64];
        if (BrokerRead(L"code.txt", line, sizeof(line))) {
            char secret[21];
            if (ParseBrokerCode(line, secret)) {
                std::memcpy(g_v.secret, secret, lk::kSecretChars);
                g_v.host_id = 0;
                g_v.code = true;
                Log("[visit] visitor: the per-visit code came (test broker; never logged)");
            } else {
                g_v.failed = true;
                Log("[visit] visitor: the broker's code line is not a code");
            }
            SecureZeroMemory(secret, sizeof(secret));
            SecureZeroMemory(line, sizeof(line));
        }
        return;
    }
    std::uint64_t owner = 0;
    int rel = -1;
    const int js = lobby::VisitorJoinState(&owner, &rel);
    if (js < 0) {
        g_v.failed = true;
        return;
    }
    if (js == 0) return;
    VisitorSide me;
    me.self = steam::SelfId();
    me.blocked = g_blocked;
    me.blocked_n = g_blocked_n;
    const Skip s = SteamBlocked(rel) ? Skip::blocked : CheckOwner(owner, me);
    if (s != Skip::none) {
        Log("[visit] visitor: the lobby's owner is not taken (%s): left", SkipName(s));
        g_v.failed = true;
        return;
    }
    char chat[kChatMax];
    std::size_t n = 0;
    if (!lobby::VisitorTakeChat(chat, sizeof(chat), &n)) return;
    const char* text = ChatCode(chat, n);
    stcoop::steam_code::Code c{};
    const bool parsed = text && stcoop::steam_code::Parse(text, std::strlen(text), c) == stcoop::steam_code::Status::ok;
    if (parsed && CodeFromOwner(c.host, owner)) {
        std::memcpy(g_v.secret, c.secret, lk::kSecretChars);
        g_v.host_id = c.host;
        g_v.code = true;
        Log("[visit] visitor: the per-visit code came from the lobby's owner (never logged)");
    } else if (text) {
        Log("[visit] visitor: a chat line that is no code of the owner's: ignored");
    }
    SecureZeroMemory(&c, sizeof(c));
    SecureZeroMemory(chat, sizeof(chat));
}

void VisitorPopVis() noexcept {
    std::uint8_t b[link::kVisitMax];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    while (link::PopVisit(b, sizeof(b), n, gen)) {
        VisMsg v;
        if (!DecodeVis(b, n, v)) {
            Log("[visit] visitor: a VIS1 message that does not decode: dropped");
            continue;
        }
        if (v.type == kVisInfo) {
            Log("[visit] visitor: the host's visit INFO: %u min", static_cast<unsigned>(v.minutes));
            g_v.minutes = v.minutes;
        } else {
            if (!g_v.end) g_v.end_ms = link::NowMsPrecise();
            g_v.end = true;
            g_v.end_reason = v.reason;
            Log("[visit] visitor: the host's visit END (%s)", EndReasonName(v.reason));
        }
    }
}

void SetLabel(const char* text) noexcept { std::snprintf(g_v.label, sizeof(g_v.label), "%s", text ? text : ""); }

void VisitorStep(double now) noexcept {
    if (g_matcher == Matcher::lobby) lobby::Want();
    VisitorPopVis();
    const link::Info li = link::GetInfo();
    VisitorIn in;
    in.visit = g_matcher != Matcher::none;
    in.matchmaker_ready = g_matcher == Matcher::broker || lobby::State() == lobby::Ready::ready;
    if (g_v.m.state == VisitorState::searching) {
        if (g_matcher == Matcher::broker) VisitorFindBroker();
        else VisitorFindLobby();
    }
    if (g_v.m.state == VisitorState::joining && !g_v.code) VisitorJoinTick();
    in.found = g_v.found;
    in.code = g_v.code;
    in.link_connected = li.connected;
    in.in_world = coop::WorldReady(nullptr);
    // the host's thank-you LIKE shows on her HUD before she goes (visit_rules.hpp kEndLingerMs; only in the world, with the show path)
    const bool linger = g_v.end && g_v.m.state == VisitorState::visiting && likes::VisitShows() && now - g_v.end_ms < kEndLingerMs;
    if (linger && !g_v.lingered) {
        g_v.lingered = true;
        Log("[visit] visitor: the visit ends: %.0f s for the host's thank-you before Quit Game", kEndLingerMs / 1000.0);
    }
    in.end_received = g_v.end && !linger;
    in.failed = g_v.failed;
    const VisitorState before = g_v.m.state;
    const VisitorAction a = visit::VisitorTick(g_v.m, in, now);
    switch (a) {
        case VisitorAction::none: break;
        case VisitorAction::search:
            if (g_matcher == Matcher::lobby) {
                const bool worldwide = (g_v.searches++ % 2) == 1;
                lobby::VisitorSearch(g_ep_max, worldwide);
            }
            break;
        case VisitorAction::join:
            g_v.found = false;
            g_v.failed = false;
            g_v.code = false;
            if (g_matcher == Matcher::broker) {
                const bool ok = BrokerWrite(L"join.txt", "join");
                Log("[visit] visitor: joining (test broker: join.txt %s)", ok ? "written" : "NOT written");
            } else {
                lobby::VisitorJoin(g_v.found_lobby);
                Log("[visit] visitor: joining a lobby");
            }
            SetLabel("Joining a porter's world...");
            break;
        case VisitorAction::give_up_join:
            Log("[visit] visitor: %s: searching again", g_v.failed ? "the join failed" : "no code within 30 s");
            VisitorTried(g_v.found_lobby);
            if (g_matcher == Matcher::lobby) lobby::VisitorLeave();
            else BrokerRemove(L"join.txt");
            g_v.failed = false;
            SetLabel("Looking for someone to visit...");
            break;
        case VisitorAction::retarget: {
            char secret[lk::kSecretChars];
            std::memcpy(secret, g_v.secret, sizeof(secret));
            SecureZeroMemory(g_v.secret, sizeof(g_v.secret));
            const bool ok = link::Retarget(g_v.host_id, secret);
            SecureZeroMemory(secret, sizeof(secret));
            if (g_matcher == Matcher::lobby) lobby::VisitorLeave();  // the code is in hand: the lobby is not needed any more
            if (!ok) g_v.failed = true;
            Log("[visit] visitor: the link to the host %s", ok ? "starts" : "did NOT start");
            SetLabel("Connecting to the porter...");
            break;
        }
        case VisitorAction::loading:
            Log("[visit] visitor: the link is up: the host's world comes (the late join)");
            SetLabel("");  // the session's own label ("Loading ...")
            break;
        case VisitorAction::arrived:
            Log("[visit] visitor: in the host's world: visiting");
            g_v.arrived_ms = now;
            StartName('h', now, g_v.minutes ? g_v.minutes : static_cast<unsigned>((g_len_ms + 59999) / 60000));  // "You are helping <host>: <n> minutes"
            if (g_v.host_id && g_names) lobby::PlayedWith(g_v.host_id);
            else Log("[visit] visitor: SetPlayedWith skipped (%s)", g_v.host_id ? "no Steam social calls here" : "the test broker: no SteamID");
            break;
        case VisitorAction::no_host_note:
            Log("[visit] visitor: no host found for 5 min: still looking");
            SetLabel("No porters need help right now: still looking...");
            break;
        case VisitorAction::quit: {
            const EndReason r = g_v.end ? g_v.end_reason : g_v.m.reason;
            Log("[visit] visitor: the visit is over (%s; was %s): Quit Game to the title, the link parks; one visit per game run", EndReasonName(r),
                VisitorStateName(before));
            g_visitor_active.store(false);
            coop::GuestQuitToTitle(now, "the visit is over");
            link::Park();
            if (g_matcher == Matcher::lobby) lobby::VisitorLeave();
            else BrokerRemove(L"join.txt");
            if (g_v.arrived_ms > 0) AppendTally("helped", static_cast<unsigned>((now - g_v.arrived_ms) / 60000.0));
            SetLabel(kVisitOverLine);
            nativeui::Post(kVisitOverLine);
            break;
        }
    }
    if (before == VisitorState::off && g_v.m.state == VisitorState::searching) {
        SetLabel("Looking for someone to visit...");
        Log("[visit] visitor: searching (%s; your episode limit %d)", g_matcher == Matcher::broker ? "test broker" : "Steam lobbies", g_ep_max);
    }
}

}  // namespace

void Install(const Config& cfg) noexcept {
#ifdef ST_BUILD_ID
    std::snprintf(g_build, sizeof(g_build), "%s", ST_BUILD_ID);
#else
    std::snprintf(g_build, sizeof(g_build), "test-build");
#endif
    if (!cfg.visits && !cfg.visit) return;
    const bool host = cfg.role == Role::host, guest = cfg.role == Role::guest;
    const char* refuse = nullptr;
    if (!cfg.host_save) refuse = "host_save=0 (a visit is a host-held save session)";
    else if (host && !cfg.visits) refuse = "visit=1 on a host (visits=1 is the host's key)";
    else if (guest && !cfg.visit) refuse = "visits=1 on a guest (visit=1 is the visitor's key)";
    else if (!host && !guest) refuse = "neither host nor guest";
    if (refuse) {
        Log("[visit] off: %s", refuse);
        return;
    }
    g_star = host && cfg.max_players > 2;
    g_len_ms = cfg.visit_len_s * 1000.0;
    g_cool_ms = cfg.visit_cooldown_s * 1000.0;
    g_ep_max = cfg.visit_ep_max;
    unsigned bad = 0;
    g_blocked_n = ParseBlockList(cfg.visit_blocked.c_str(), g_blocked, 32, &bad);
    if (cfg.visit_test_broker && automation::Enabled()) {
        g_matcher = Matcher::broker;
        std::swprintf(g_broker_dir, MAX_PATH, L"%s\\automation\\visit-broker", automation::BaseModDir());
    } else if (cfg.visit_test_broker) {
        Log("[visit] visit_test_broker=1 outside a hidden run: ignored");
    }
    if (g_matcher == Matcher::none && cfg.visit_lobby) {
        if (cfg.transport == Transport::steam) {
            g_matcher = Matcher::lobby;
            lobby::Install(cfg);
        } else {
            Log("[visit] visit_lobby=1 needs transport=steam: no matchmaking");
        }
    }
    // names (FilterText), Steam's block list and recent players go through the lobby worker: with the lobbies, and with the test
    // broker too (the game's own Steam is up in a hidden run; if it is not, names show as the plain word)
    if (g_matcher != Matcher::none) {
        if (g_matcher == Matcher::broker) lobby::Install(cfg);
        lobby::Want();
        g_names = true;
    }
    g_mode = host ? Mode::host : Mode::visitor;
    if (g_mode == Mode::visitor) {
        g_ff_off.store(true);
        g_visitor_active.store(g_matcher != Matcher::none);
    }
    if (g_mode == Mode::host && g_matcher == Matcher::broker) {
        // a fresh start: nothing of an earlier game in this run
        BrokerRemove(L"open.txt");
        BrokerRemove(L"join.txt");
        BrokerRemove(L"code.txt");
    }
    Log("[visit] %s: %s; matchmaking %s; length %.0f s, pause %.0f s; episode limit %d; %u blocked%s%s; friendly fire forced off during a visit",
        host ? "host" : "visitor", host ? (g_star ? "visits=1 but max_players 3: never open" : "visits=1: open while safe in the world with no friend linked (no prompt)")
                                        : "visit=1: the link waits for a host's per-visit code",
        g_matcher == Matcher::broker ? "the test broker (hidden run, UDP loopback)" : g_matcher == Matcher::lobby ? "Steam lobbies" : "NONE (visit_lobby=0: idle)",
        g_len_ms / 1000.0, g_cool_ms / 1000.0, g_ep_max, g_blocked_n, bad ? " (some entries were not SteamIDs)" : "",
        g_mode == Mode::visitor && g_ep_max < 1 ? "; NO episode limit given: no host ever matches" : "");
}

void Tick(double now) noexcept {
    if (g_mode == Mode::off || now < g_next_tick) return;
    g_next_tick = now + 250;
    if (g_rules_hold.load() && HoldEnds(g_hold_generation, link::Generation())) {
        g_rules_hold.store(false);
        Log("[visit] host: the visit's rules are lifted: the link's next session began (its queues start empty)");
    }
    if (g_mode == Mode::host) {
        if (g_matcher == Matcher::lobby) lobby::Want();
        HostStep(now);
    } else {
        VisitorStep(now);
    }
    NameTick(now);
}

bool VisitorActive() noexcept { return g_mode == Mode::visitor && g_visitor_active.load(); }

const char* TitleLabel() noexcept {
    if (g_mode != Mode::visitor || g_matcher == Matcher::none || !g_v.label[0]) return nullptr;
    return g_v.label;
}

bool ForceFfOff() noexcept { return g_ff_off.load(std::memory_order_relaxed); }

bool RulesOn() noexcept { return g_ff_off.load(std::memory_order_relaxed) || g_rules_hold.load(std::memory_order_relaxed); }

void Refused(Rule rule, const char* detail) noexcept {
    const unsigned i = static_cast<unsigned>(rule);
    if (i >= kRuleCount) return;
    const unsigned n = g_refused[i].fetch_add(1) + 1;
    if (n <= 20 || n % 50 == 0)
        Log("[visit] %s: refused (%s): %s: %s (%u this visit)", g_mode == Mode::visitor ? "visitor" : "host", RuleName(rule), RuleWhy(rule), detail ? detail : "-", n);
}

void NoteBuilt(std::uint32_t hid) noexcept {
    if (g_mode != Mode::host || !RulesOn()) return;
    AcquireSRWLockExclusive(&g_built_lock);
    const bool ok = g_built.Add(hid);
    const unsigned n = g_built.n;
    ReleaseSRWLockExclusive(&g_built_lock);
    Log("[visit] host: the visitor built hid %u during this visit (%u so far)%s", hid, n, ok ? "" : ": NOT remembered (the list is full: its dismantle is refused)");
}

bool BuiltThisVisit(std::uint32_t hid) noexcept {
    AcquireSRWLockShared(&g_built_lock);
    const bool h = g_built.Has(hid);
    ReleaseSRWLockShared(&g_built_lock);
    return h;
}

void NoteHitApplied() noexcept { g_hits.fetch_add(1); }

bool Command(int op, char* msg, std::size_t cap) noexcept {
    if (op == 1) return lobby::Command(1, msg, cap);
    if (op == 2) {
        if (!automation::Enabled()) return std::snprintf(msg, cap, "visit probe: hidden runs only"), false;
        if (g_mode != Mode::visitor || g_v.m.state != VisitorState::visiting)
            return std::snprintf(msg, cap, "visit probe: a visitor during a visit only (%s)", g_mode == Mode::visitor ? VisitorStateName(g_v.m.state) : "not a visitor"), false;
        char m1[64] = {}, m2[64] = {}, m3[64] = {}, m4[64] = {};
        const bool a = ledger::VisitProbe(m1, sizeof(m1));
        const bool b2 = ecombat::VisitProbeLethal(m2, sizeof(m2));
        const bool c = vdrive::VisitProbeClaim(m3, sizeof(m3));
        const bool d = cutfollow::VisitProbeAsk(m4, sizeof(m4));
        std::snprintf(msg, cap, "visit probe: %s; %s; %s; %s", m1, m2, m3, m4);
        Log("[visit] visitor: the rule probe: %s", msg);
        return a || b2 || c || d;
    }
    if (op == 3) {
        char t[200];
        int at = 0;
        for (unsigned i = 0; i < kRuleCount && at < static_cast<int>(sizeof(t)) - 24; ++i)
            at += std::snprintf(t + at, sizeof(t) - at, "%s%s %u", i ? ", " : "", RuleName(static_cast<Rule>(i)), g_refused[i].load());
        std::snprintf(msg, cap, "visit refusals: %s (rules %s)", t, RulesOn() ? "on" : "off");
        Log("[visit] %s", msg);
        return true;
    }
    char last[220] = {};
    lobby::Command(0, last, sizeof(last));
    const char* state = g_mode == Mode::host ? HostStateName(g_h.m.state) : g_mode == Mode::visitor ? VisitorStateName(g_v.m.state) : "off";
    std::snprintf(msg, cap, "visit: %s, %s, matchmaking %s, link %s; %s", g_mode == Mode::host ? "host" : g_mode == Mode::visitor ? "visitor" : "off",
                  state, g_matcher == Matcher::broker ? "broker" : g_matcher == Matcher::lobby ? "lobbies" : "none", link::VisitActive() ? "per-visit" : "as configured",
                  last);
    Log("[visit] %s", msg);
    return true;
}

}  // namespace st::visit
