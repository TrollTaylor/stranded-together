// Round 48 (M14 G126): the game difficulty compared between the two games. See settings_match.hpp; the pure part is settings_rules.hpp,
// unit-tested in tests/settings_rules_tests.cpp.
#include "settings_match.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "dev_tools.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "settings_rules.hpp"

namespace st::setmatch {
namespace {
namespace mem = partner::mem;
namespace R = setrules;
namespace S = scenerules;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- ds.exe (DC, Ghidra 2026-12-06; byte-checked at Install)
// The profile getter 0x142DD4170: mov rax, [0x147BE6A48]; add rax, 0x260; ret (DSPlayerProfile, RTTI size 0x410).
// The byte read 0x142DC8EC0 (profile, type): [profile + 0xA0][type]. GameDifficulty is EDSPlayerProfileValueType 6.
// The game's difficulty getter 0x142E1EF10: [0x147BF83C0] + 0x614 set -> + 0x615, else the profile's byte 6 (0..4, else 2).
// The profile difficulty getter 0x142E1EFC0: the profile's byte 6 only (the same mapping), a second witness of type 6.
constexpr std::uintptr_t kProfileGetter = 0x142DD4170, kProfileGlobal = 0x147BE6A48, kProfileOff = 0x260, kProfileBytes = 0xA0;
constexpr std::uintptr_t kByteRead = 0x142DC8EC0;
constexpr std::uintptr_t kDiffGetter = 0x142E1EF10, kForcedLoad = 0x142E1EF14, kForcedGlobal = 0x147BF83C0;
constexpr std::uintptr_t kDiffCallProfile = 0x142E1EF3A, kDiffType = 0x142E1EF3F, kDiffCallRead = 0x142E1EF46;
constexpr std::uintptr_t kForcedFlag = 0x614, kForcedValue = 0x615;
constexpr std::uintptr_t kProfileDiffGetter = 0x142E1EFC0;

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kProfileGetter, "48 8B 05 ?? ?? ?? ?? 48 05 60 02 00 00 C3", "the profile getter 0x142DD4170 ([0x147BE6A48] + 0x260)"},
    {kByteRead, "48 8B 81 A0 00 00 00 0F B6 D2 0F B6 04 02 C3", "the profile byte read 0x142DC8EC0 ([+0xA0][type])"},
    {kDiffGetter, "48 83 EC 28 48 8B 05 ?? ?? ?? ?? 48 85 C0 74 15 80 B8 14 06 00 00 00 74 0C 0F B6 80 15 06 00 00",
     "the difficulty getter 0x142E1EF10 (forced +0x614 / +0x615)"},
    {kDiffType, "B2 06 48 8B C8 B3 02 E8", "the difficulty getter's profile type 6 (0x142E1EF3F)"},
    {kProfileDiffGetter, "48 83 EC 28 E8 ?? ?? ?? ?? B2 06 48 8B C8 E8", "the profile difficulty getter 0x142E1EFC0 (type 6)"},
};
// clang-format on

int g_role = 0;  // 0 solo / echo, 1 host, 2 guest
bool g_key = true, g_follow_key = false, g_sandboxed_guest = false;
bool g_sub_lang = true;  // round 18 (B3b): sub_lang (the language rides SETS, the guest's note)
int g_lang_test = 0;   // ... sub_lang_test in a hidden run (the language this game reports)
bool g_read_ok = false;
char g_read_off[160] = "";
std::atomic<bool> g_on{false};

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }

const char* TestRefusal() {
    if (automation::Enabled()) return nullptr;
    if (!dev::Enabled()) return "dev tools are off (dev_tools=1 or a hidden run)";
    if (dev::RealSaveRefusal()) return "this game's saves are not redirected (never on a real save)";
    return nullptr;
}

bool CheckSites(const char** why) {
    for (const Site& s : kSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) return *why = s.name, false;
    if (mem::RipTarget(A(kProfileGetter), 3, 7) != A(kProfileGlobal)) return *why = "the profile global 0x147BE6A48", false;
    if (mem::RipTarget(A(kForcedLoad), 3, 7) != A(kForcedGlobal)) return *why = "the forced difficulty's global 0x147BF83C0", false;
    if (mem::RipTarget(A(kDiffCallProfile), 1, 5) != A(kProfileGetter) || mem::RipTarget(A(kDiffCallRead), 1, 5) != A(kByteRead))
        return *why = "the difficulty getter's calls to 0x142DD4170 / 0x142DC8EC0", false;
    if (mem::RipTarget(A(kProfileDiffGetter + 4), 1, 5) != A(kProfileGetter)) return *why = "the profile difficulty getter's call", false;
    return true;
}

// The address of the profile's difficulty byte (0: unreadable).
std::uintptr_t DifficultyByte() {
    const std::uintptr_t g = mem::Q(A(kProfileGlobal));
    if (!g) return 0;
    const std::uintptr_t bytes = mem::Q(g + kProfileOff + kProfileBytes);
    return bytes ? bytes + R::kProfileDifficulty : 0;
}

// ---------------------------------------------------------------- state
bool g_test_flag = false;   // our value was set by the test op (until our next change by other means)
int g_before_test = -1;     // the value before the first test write
// our side
R::Reading g_rd;
bool g_have_rd = false;
std::uint8_t g_last_raw = 0;
unsigned g_changes = 0, g_reads_failed = 0;
double g_next_read_ms = 0;
// sending
S::SetsMsg g_last_sent;
bool g_sent_before = false, g_told_not_taken = false;
double g_last_send_ms = 0;
std::uint32_t g_send_gen = 0;
unsigned g_sent = 0, g_unsent = 0;
// the partner's
S::SetsMsg g_rx;
bool g_have_rx = false;
std::uint32_t g_rx_gen = 0;
unsigned g_rx_n = 0;
// the compare
R::Match g_match = R::Match::unknown;
int g_match_ours = -1, g_match_theirs = -1;
unsigned g_mismatches = 0;
R::Notice g_notice;
unsigned g_lines_queued = 0, g_lines_unqueued = 0;
// the follow (a sandboxed guest)
double g_follow_last_ms = -1e18;
unsigned g_follow_writes = 0, g_follow_fails = 0;
int g_follow_own = -1;  // her own value before the first follow write (put back when the following stops)
const char* g_follow_why_logged = nullptr;

std::uint32_t Gen() { return link::Generation(); }

void PartnerName(char (&name)[64]) {
    std::uint32_t gen = 0;
    if (!link::PeerName(name, sizeof(name), &gen, nullptr)) name[0] = 0;
}

bool WriteByte(std::uintptr_t at, std::uint8_t v) {
    SIZE_T done = 0;
    if (!WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(at), &v, sizeof(v), &done) || done != sizeof(v)) return false;
    std::uint8_t back = 0xFF;
    return mem::Rd(at, back) && back == v;
}

// Round 18 (B3b): this game's written language (sub_lang_test in a hidden run, else the game's; 0 unknown).
int OurLanguage() {
    if (g_lang_test > 0) return g_lang_test;
    const int l = nativeui::GameLanguage();
    return l > 0 ? l : 0;
}
// ... sent only to a partner whose CAPS3 say kCap3SetsLang (an older DecodeSets refuses the flag and byte 3).
bool LangPeer() { return g_sub_lang && scene::PeerCaps3(S::kCap3SetsLang); }
S::SetsMsg Ours() { return R::BuildSets(g_rd, g_changes, LangPeer() ? OurLanguage() : 0); }
// the language compare and the guest's note
R::LangMatch g_lang_match = R::LangMatch::unknown;
int g_lang_ours_logged = -1, g_lang_theirs_logged = -1;
R::LangNote g_lang_note;
bool g_lang_peer_told = false;

void ReadTick(double now) {
    if (now < g_next_read_ms) return;
    g_next_read_ms = now + R::kReadEveryMs;
    R::Reading r;
    const std::uintptr_t at = DifficultyByte();
    std::uint8_t raw = 0;
    r.ok = at && mem::Rd(at, raw);
    r.raw = raw;
    if (const std::uintptr_t f = mem::Q(A(kForcedGlobal))) {
        std::uint8_t flag = 0, val = 0;
        if (mem::Rd(f + kForcedFlag, flag) && mem::Rd(f + kForcedValue, val)) r.forced = flag != 0, r.forced_value = val;
    }
    r.follow = g_follow_key && g_sandboxed_guest;
    if (!r.ok) {
        if (g_reads_failed++ == 0) Log("[settings] %s: our difficulty is unreadable (no profile yet?)", RoleName());
        g_rd.ok = false;
        return;
    }
    if (!g_have_rd) {
        g_have_rd = true;
        g_last_raw = raw;
        r.test = false;
        g_rd = r;
        char t[96];
        R::SetsText(Ours(), t, sizeof(t));
        Log("[settings] %s: our difficulty: %s (profile byte %u)", RoleName(), t, raw);
        return;
    }
    const bool forced_changed = r.forced != g_rd.forced || (r.forced && r.forced_value != g_rd.forced_value);
    r.test = g_test_flag;
    if (raw != g_last_raw) {
        ++g_changes;
        Log("[settings] %s: our difficulty changed #%u: %s -> %s%s", RoleName(), g_changes, R::DifficultyName(R::GameReads(g_last_raw)),
            R::DifficultyName(R::GameReads(raw)), g_test_flag ? " (test)" : "");
        g_last_raw = raw;
    }
    if (forced_changed)
        Log("[settings] %s: the game's forced difficulty: %s", RoleName(),
            r.forced ? R::DifficultyName(R::GameReads(r.forced_value)) : "off (the profile's is played)");
    g_rd = r;
}

void SendTick(double now) {
    if (g_send_gen != Gen()) {  // a new link: the first SETS again at once, the compare from scratch
        g_send_gen = Gen();
        g_sent_before = false;
        g_told_not_taken = false;
    }
    if (static std::uint32_t s_epoch = 0; s_epoch != scene::StateEpoch()) {  // more than two players: a guest begins to listen
        s_epoch = scene::StateEpoch();
        g_sent_before = false;
    }
    if (!scene::PeerTakesSettings()) {
        if (scene::PeerCapsKnown() && !g_told_not_taken) {
            g_told_not_taken = true;
            Log("[settings] %s: the partner does not take SETS (no kCap2Settings: an older build or settings_match=0 there): our difficulty "
                "is not sent",
                RoleName());
        }
        return;
    }
    if (!g_have_rd) return;
    const S::SetsMsg m = Ours();
    if (!R::SendDue(g_sent_before, g_last_sent, m, now, g_last_send_ms)) return;
    const bool significant = !g_sent_before || R::Differs(g_last_sent, m);
    if (!scene::SendSettings(m)) {
        ++g_unsent;
        return;
    }
    ++g_sent;
    if (significant) {
        char t[96];
        R::SetsText(m, t, sizeof(t));
        const int lang = R::LanguageOf(m);
        Log("[settings] %s: SETS sent #%u: %s%s%s%s", RoleName(), g_sent, t, lang ? "; language " : "", lang ? loc::LangName(lang) : "",
            lang && g_lang_test > 0 ? " (sub_lang_test)" : "");
    }
    g_last_sent = m;
    g_sent_before = true;
    g_last_send_ms = now;
}

void FollowStop(const char* why) {
    if (g_follow_own < 0) return;
    const std::uintptr_t at = DifficultyByte();
    std::uint8_t now_raw = 0xFF;
    const bool ok = at && mem::Rd(at, now_raw);
    // put her own back only when the value is still the one the follow wrote (she did not change it since)
    if (ok && g_have_rx && now_raw == g_rx.difficulty && now_raw != g_follow_own) {
        const bool w = WriteByte(at, static_cast<std::uint8_t>(g_follow_own));
        Log("[settings] guest: difficulty follow stopped (%s): her own %s back%s", why, R::DifficultyName(g_follow_own), w ? "" : ": the write FAILED");
    } else {
        Log("[settings] guest: difficulty follow stopped (%s): her difficulty left as it is", why);
    }
    g_follow_own = -1;
}

void FollowTick(double now) {
    R::FollowIn in;
    in.key = g_follow_key;
    in.sandboxed_guest = g_sandboxed_guest;
    in.own_ok = g_rd.ok;
    in.own_raw = g_rd.raw;
    in.own_forced = g_rd.forced;
    in.have_host = g_have_rx;
    in.host = g_rx;
    in.fails = g_follow_fails;
    in.now = now;
    in.last_write_ms = g_follow_last_ms;
    const R::FollowOut o = R::FollowDecide(in);
    if (!o.write) {
        if (g_follow_key && g_sandboxed_guest && o.why != g_follow_why_logged && std::strcmp(o.why, "set less than 2 s ago") != 0 &&
            std::strcmp(o.why, "the same as the host's") != 0) {
            g_follow_why_logged = o.why;
            Log("[settings] guest: difficulty follow waits: %s", o.why);
        }
        return;
    }
    g_follow_why_logged = nullptr;
    const std::uintptr_t at = DifficultyByte();
    const std::uint8_t before = g_rd.raw;
    if (g_follow_own < 0) g_follow_own = before;
    const bool w = at && WriteByte(at, o.value);
    g_follow_last_ms = now;
    w ? ++g_follow_writes : ++g_follow_fails;
    Log("[settings] guest: difficulty follow #%u: %s -> %s (the host's)%s", g_follow_writes + g_follow_fails, R::DifficultyName(R::GameReads(before)),
        R::DifficultyName(o.value), w ? "; read back yes" : ": the write FAILED");
    if (w) g_test_flag = false;
    g_next_read_ms = 0;  // read again at once
}

void CompareTick(bool local_ok, double now) {
    const S::SetsMsg ours = Ours();
    const R::Match m = R::Compare(ours, g_have_rx, g_rx);
    const int o = R::Known(ours) ? ours.effective : -1, t = g_have_rx && R::Known(g_rx) ? g_rx.effective : -1;
    if (m != g_match || o != g_match_ours || t != g_match_theirs) {
        if (m == R::Match::differs) ++g_mismatches;
        if (m != R::Match::unknown || g_match != R::Match::unknown)
            Log("[settings] %s: difficulty compare: ours %s, the partner's %s: %s", RoleName(), o >= 0 ? R::DifficultyName(o) : "unknown",
                t >= 0 ? R::DifficultyName(t) : "unknown", R::MatchName(m));
        g_match = m, g_match_ours = o, g_match_theirs = t;
    }
    if (!local_ok) return;  // the line waits for a played world (the title's HUD has no info log)
    const R::NoticeAct act = R::NoticeStep(g_notice, m, ours, g_rx, now);
    if (act == R::NoticeAct::cleared) {
        Log("[settings] %s: the difficulties match again (no line posted)", RoleName());
        return;
    }
    if (act != R::NoticeAct::post) return;
    char name[64];
    PartnerName(name);
    char text[320];
    R::NoticeText(ours, g_rx, name, g_role == 2, loc::CurrentLang(), text, sizeof(text));
    const bool q = nativeui::Post(text);
    q ? ++g_lines_queued : ++g_lines_unqueued;
    Log("[settings] %s: mismatch line #%u %s: %s", RoleName(), g_notice.posts,
        q ? "queued for the info log" : nativeui::Enabled() ? "NOT queued (the queue is full)" : "log only (the native notices are off)", text);
}

// Round 18 (B3b): the two written languages. The guest: "[sub] host's language ..." when it differs (one native line per session);
// the host: the mirror line in his log only.
void LangTick(bool world, double now) {
    if (!g_sub_lang) return;
    if (scene::PeerCapsKnown() && !scene::PeerCaps3(S::kCap3SetsLang) && !g_lang_peer_told) {
        g_lang_peer_told = true;
        Log("[sub] the partner does not take the language in SETS (no kCap3SetsLang: an older build or sub_lang=0 there): no language compare");
    }
    const int ours = OurLanguage();
    const R::LangMatch m = R::LangCompare(ours, g_have_rx, g_rx);
    const int theirs = g_have_rx ? R::LanguageOf(g_rx) : 0;
    if (m != R::LangMatch::unknown && (m != g_lang_match || ours != g_lang_ours_logged || theirs != g_lang_theirs_logged)) {
        g_lang_ours_logged = ours, g_lang_theirs_logged = theirs;
        if (g_role == 2)
            Log("[sub] host's language %s (%d), ours %s (%d)%s", loc::LangName(theirs), theirs, loc::LangName(ours), ours,
                m == R::LangMatch::differs ? ": his relayed subtitles show in his language" : ": the same text language");
        else
            Log("[sub] the guest's language %s (%d), ours %s (%d)%s", loc::LangName(theirs), theirs, loc::LangName(ours), ours,
                m == R::LangMatch::differs ? ": our relayed subtitles reach her in our language (her game shows our text bytes)" : ": the same text language");
    }
    g_lang_match = m;
    // the guest's one line per session, in a played world with her game out of its cutscene (its HUD drops native lines then)
    const bool in_world = world && scene::GetCutSync().kind == 0;
    if (!R::LangNoteDue(g_lang_note, g_role == 2, m, in_world, now)) return;
    char name[64];
    PartnerName(name);
    char text[320];
    R::LangNoteText(name, theirs, loc::CurrentLang(), text, sizeof(text));
    const nativeui::PostVerdict v = nativeui::PostFrom("sub-lang", text);
    ++g_lang_note.tries;
    g_lang_note.next_ms = now + R::kLangRetryMs;
    if (v == nativeui::PostVerdict::queued || v == nativeui::PostVerdict::off) g_lang_note.posted = true;
    Log("[nativeui] the host's language line (try %u) %s: %s", g_lang_note.tries, nativeui::PostVerdictText(v), text);
}

void LinkTick() {
    // the partner's SETS belong to its link session; gone with the link or the partner (lesson: a feeder's 'up' is cleared when it stops)
    if (g_have_rx && (static_cast<std::int32_t>(g_rx_gen - Gen()) < 0 || !scene::PeerCapsKnown())) {
        Log("[settings] %s: the partner's difficulty dropped (%s)", RoleName(), scene::PeerCapsKnown() ? "a new link session" : "the partner is gone");
        if (g_sandboxed_guest) FollowStop("the host's difficulty is gone");  // before the drop: it compares with his last value
        g_have_rx = false;
        R::NoticeReset(g_notice);
    }
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_key = cfg.settings_match;
    g_follow_key = cfg.difficulty_follow;
    g_sandboxed_guest = g_role == 2 && cfg.host_save;
    g_sub_lang = cfg.sub_lang;
    g_lang_test = automation::Enabled() ? cfg.sub_lang_test : 0;
    if (cfg.sub_lang_test && !g_lang_test) Log("[settings] sub_lang_test=%d ignored (not a hidden run)", cfg.sub_lang_test);
    else if (g_lang_test) Log("[settings] sub_lang_test=%d: this game reports %s in SETS (a hidden-run test)", g_lang_test, loc::LangName(g_lang_test));
    const char* why = nullptr;
    g_read_ok = CheckSites(&why);
    if (!g_read_ok) std::snprintf(g_read_off, sizeof(g_read_off), "byte check FAILED: %s", why ? why : "?");
    Log("[settings] %s: settings_match=%d difficulty_follow=%d; byte checks: the difficulty reads %s%s", RoleName(), g_key ? 1 : 0,
        g_follow_key ? 1 : 0, g_read_ok ? "ok" : "OFF - ", g_read_ok ? "" : g_read_off);
    g_on.store(g_role != 0 && g_key && g_read_ok);
    if (!g_on.load()) return;
    Log("[settings] %s: the difficulty compare on (SETS to a partner that says kCap2Settings; one info-log line on a mismatch)%s", RoleName(),
        g_follow_key ? (g_sandboxed_guest ? "; difficulty follow ON (her sandbox profile follows the host's)"
                                          : "; difficulty_follow=1 ignored (only a sandboxed guest follows)")
                     : "");
}

bool Takes() noexcept { return g_on.load(); }
bool TakesLang() noexcept { return g_on.load() && g_sub_lang; }

int ProfileDifficulty() noexcept {
    if (!g_read_ok) return -1;
    const std::uintptr_t at = DifficultyByte();
    std::uint8_t raw = 0xFF;
    if (!at || !mem::Rd(at, raw) || raw > 4) return -1;
    return raw;
}

void OnPartnerSets(const scenerules::SetsMsg& m, std::uint32_t gen, double now_ms) noexcept {
    (void)now_ms;
    if (!g_on.load()) return;
    ++g_rx_n;
    if (!g_have_rx || gen != g_rx_gen || R::Differs(g_rx, m)) {
        char t[96];
        R::SetsText(m, t, sizeof(t));
        Log("[settings] %s: the partner's difficulty rx #%u: %s (its changes %u)", RoleName(), g_rx_n, t, m.changes);
    }
    g_rx = m;
    g_rx_gen = gen;
    g_have_rx = true;
}

void Tick(game::Entity* local, bool local_ok, double now_ms) noexcept {
    (void)local;
    if (!g_on.load()) return;
    ReadTick(now_ms);
    LinkTick();
    SendTick(now_ms);
    if (g_sandboxed_guest && g_have_rd) FollowTick(now_ms);
    CompareTick(local_ok && local, now_ms);
    LangTick(local_ok && local, now_ms);
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 1) {
        if (const char* no = TestRefusal()) return std::snprintf(msg, cap, "settings_match 1: %s", no), false;
        if (!g_read_ok) return std::snprintf(msg, cap, "settings_match 1: the difficulty reads are off (%s)", g_read_off), false;
        const std::uintptr_t at = DifficultyByte();
        std::uint8_t before = 0;
        if (!at || !mem::Rd(at, before)) return std::snprintf(msg, cap, "settings_match 1: our difficulty is unreadable"), false;
        const int target = R::TestTarget(v[1], g_have_rx, g_rx, g_before_test);
        if (target < 0) return std::snprintf(msg, cap, "settings_match 1: no value for %g (0..4, -1 differs, -2 the partner's, -3 back)", v[1]), false;
        if (g_before_test < 0) g_before_test = before;
        g_test_flag = v[1] != -3;
        const bool w = WriteByte(at, static_cast<std::uint8_t>(target));
        Log("[settings] %s: test: our difficulty %s -> %s (settings_match 1 %g)%s", RoleName(), R::DifficultyName(R::GameReads(before)),
            R::DifficultyName(target), v[1], w ? "" : ": the write FAILED");
        g_next_read_ms = 0;
        return std::snprintf(msg, cap, "settings_match 1: %s -> %s", R::DifficultyName(R::GameReads(before)), R::DifficultyName(target)), w;
    }
    if (op == 2) {
        if (const char* no = TestRefusal()) return std::snprintf(msg, cap, "settings_match 2: %s", no), false;
        const bool on = v[1] != 0.0;
        if (!on && g_follow_key) FollowStop("settings_match 2 0");
        g_follow_key = on;
        g_follow_why_logged = nullptr;
        Log("[settings] %s: difficulty follow %s for this process (settings_match 2)%s", RoleName(), on ? "ON" : "off",
            on && !g_sandboxed_guest ? ": ignored here (only a sandboxed guest follows)" : "");
        return std::snprintf(msg, cap, "settings_match 2: follow %s", on ? "on" : "off"), true;
    }
    if (op != 0) return std::snprintf(msg, cap, "settings_match: 0 status, 1 <d|-1|-2|-3> test difficulty, 2 <0|1> follow (test)"), false;
    char ours[96] = "not read", theirs[96] = "none";
    if (g_have_rd) R::SetsText(Ours(), ours, sizeof(ours));
    if (g_have_rx) R::SetsText(g_rx, theirs, sizeof(theirs));
    Log("[settings] %s status: settings_match %d, reads %s, on %d, partner takes SETS %s; ours %s (changes %u), the partner's %s; compare %s "
        "(%u mismatch(es)); sent %u (%u not sent), rx %u; info-log lines %u queued, %u not; follow %s (%u write(s), %u failed); language (sub_lang %d) "
        "ours %d, the partner's %d, partner takes it %s, note %s",
        RoleName(), g_key ? 1 : 0, g_read_ok ? "ok" : "OFF", g_on.load() ? 1 : 0, scene::PeerTakesSettings() ? "yes" : "no", ours, g_changes,
        theirs, R::MatchName(g_match), g_mismatches, g_sent, g_unsent, g_rx_n, g_lines_queued, g_lines_unqueued,
        g_follow_key ? (g_sandboxed_guest ? "on" : "on (ignored: not a sandboxed guest)") : "off", g_follow_writes, g_follow_fails, g_sub_lang ? 1 : 0, OurLanguage(),
        g_have_rx ? R::LanguageOf(g_rx) : 0, LangPeer() ? "yes" : "no", g_lang_note.posted ? "posted" : g_lang_note.tries ? "tried" : "none");
    return std::snprintf(msg, cap, "settings_match: ours %s, the partner's %s: %s", ours, theirs, R::MatchName(g_match)), true;
}

}  // namespace st::setmatch
