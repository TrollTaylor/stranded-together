// Round 48 (M14 G126, docs/coop-session.md "Difficulty between the two games"): the game difficulty compared between the two games,
// the pure part of settings_match.cpp. No game, no Windows: unit-tested in tests/settings_rules_tests.cpp.
//
// Where the game keeps it (ds.exe DC, Ghidra 2026-12-06): the player profile DSPlayerProfile ([0x147BE6A48] + 0x260, the getter
// 0x142DD4170) holds its byte settings in an array at +0xA0, indexed by EDSPlayerProfileValueType (enum descriptor 0x144C66A40);
// GameDifficulty is value 6 (the key "GameDifficulty" of profile\game_settings.cfg), read by 0x142DC8EC0 (profile, type). Its values
// are EDSDifficulty (enum descriptor 0x144C73E20): 0 VeryEasy, 1 Easy, 2 Normal, 3 Hard, 4 VeryHard. The game's own difficulty
// getter 0x142E1EF10 (65 callers: damage, the BT hunters, enemies) returns a forced value first when [0x147BF83C0] + 0x614 is set
// (the value at +0x615), else the profile's (anything above 4 reads Normal). Each game's difficulty is its own player's: the host
// plays his, the guest (a sandbox copy of his save) plays her profile's, so shared fights use different damage rules.
//
// * SETS (SCN1 type 14, scene_rules.hpp): each game sends its difficulty to a partner whose scene CAPS say kCap2Settings, at once on a
//   new link and on a change, then every 10 s.
// * The compare: what each game plays by (the effective value); one native info-log line on each game when the two differ (a
//   new pair that has lasted 3 s, at most one line per 20 s; none again while the same pair lasts).
// * difficulty_follow (session.ini, default 0: the user's choice is open): a sandboxed guest (host_save=1) sets her profile's
//   difficulty to the host's (and back to his when she changes it): her sandbox profile only. Never the host, never a real save.
// * Round 18 (B3b, sub_lang; docs/coop-session.md "The host's subtitles on the guest"): SETS also carries the sender's written
//   language (kSetsLanguage) to a partner whose CAPS3 say kCap3SetsLang. The guest compares it with hers (LangCompare): the
//   host's relayed subtitles are his game's own text bytes, so they reach her in his language; one native line per session says
//   so (LangNoteText), the host logs the mirror line only.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "loc_rules.hpp"
#include "scene_rules.hpp"

namespace st::setrules {

using scenerules::SetsMsg;
using scenerules::kSetsDifficultyMax;

inline constexpr int kDifficultyCount = 5;
inline constexpr std::uint8_t kProfileDifficulty = 6;  // EDSPlayerProfileValueType GameDifficulty
inline constexpr std::uint8_t kDifficultyDefault = 2;  // what the game reads for a value above 4 (Normal)

// The English names (the log); the notice uses loc's.
inline const char* DifficultyName(int d) noexcept {
    switch (d) {
        case 0: return "Very Easy";
        case 1: return "Easy";
        case 2: return "Normal";
        case 3: return "Hard";
        case 4: return "Very Hard";
    }
    return "?";
}
inline const char* DifficultyLocName(int d, int lang) noexcept {
    switch (d) {
        case 0: return loc::Text(loc::Msg::diff_very_easy, lang);
        case 1: return loc::Text(loc::Msg::diff_easy, lang);
        case 2: return loc::Text(loc::Msg::diff_normal, lang);
        case 3: return loc::Text(loc::Msg::diff_hard, lang);
        case 4: return loc::Text(loc::Msg::diff_very_hard, lang);
    }
    return "?";
}
// The getter's own mapping (0x142E1EF10 / 0x142E1EFC0): 0..4 as they are, anything else Normal.
inline constexpr std::uint8_t GameReads(std::uint8_t raw) noexcept { return raw <= kSetsDifficultyMax ? raw : kDifficultyDefault; }

// ---------------------------------------------------------------- one game's reading
struct Reading {
    bool ok = false;            // the profile's byte read
    std::uint8_t raw = 0;       // the profile's byte as stored
    bool forced = false;        // [0x147BF83C0] + 0x614 set
    std::uint8_t forced_value = 0;  // + 0x615
    bool test = false;          // set by our test op (settings_match 1)
    bool follow = false;        // this game follows the host's (difficulty_follow on a sandboxed guest)
};
// The SETS a reading makes (the effective value is what the game plays by). Round 18: `language` (1..255; 0 none: not known,
// sub_lang=0 or the partner's CAPS3 lack kCap3SetsLang) rides with kSetsLanguage.
inline SetsMsg BuildSets(const Reading& r, std::uint32_t changes, int language = 0) noexcept {
    SetsMsg m;
    m.changes = changes;
    if (r.follow) m.flags |= scenerules::kSetsFollow;
    if (language > 0 && language < 256) m.flags |= scenerules::kSetsLanguage, m.language = static_cast<std::uint8_t>(language);
    if (!r.ok) return m;
    m.flags |= scenerules::kSetsDifficulty;
    m.difficulty = GameReads(r.raw);
    m.effective = m.difficulty;
    if (r.forced) {
        const std::uint8_t f = GameReads(r.forced_value);
        if (f != m.difficulty) m.flags |= scenerules::kSetsForced, m.effective = f;
    }
    if (r.test) m.flags |= scenerules::kSetsTest;
    return m;
}
inline bool Known(const SetsMsg& m) noexcept { return (m.flags & scenerules::kSetsDifficulty) != 0; }
// "Very Hard", "Normal (forced: Hard)", "unknown"; a test / follow note when set.
inline void SetsText(const SetsMsg& m, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    int at = 0;
    if (!Known(m)) at = std::snprintf(out, cap, "unknown");
    else if (m.flags & scenerules::kSetsForced)
        at = std::snprintf(out, cap, "%s (the game forces %s)", DifficultyName(m.difficulty), DifficultyName(m.effective));
    else at = std::snprintf(out, cap, "%s", DifficultyName(m.difficulty));
    if (at > 0 && static_cast<std::size_t>(at) < cap && (m.flags & scenerules::kSetsTest)) at += std::snprintf(out + at, cap - at, " (test)");
    if (at > 0 && static_cast<std::size_t>(at) < cap && (m.flags & scenerules::kSetsFollow)) std::snprintf(out + at, cap - at, " (follows the host's)");
}

// ---------------------------------------------------------------- sending
inline constexpr double kSendEveryMs = 10000.0;
inline constexpr double kReadEveryMs = 500.0;
// A change worth sending at once (the changes counter alone is not: it rides with the next one).
inline bool Differs(const SetsMsg& a, const SetsMsg& b) noexcept {
    return a.difficulty != b.difficulty || a.effective != b.effective || a.flags != b.flags || a.language != b.language;
}
inline bool SendDue(bool sent_before, const SetsMsg& last, const SetsMsg& now_msg, double now, double last_send_ms) noexcept {
    if (!sent_before) return true;
    if (Differs(last, now_msg)) return true;
    return now - last_send_ms >= kSendEveryMs;
}

// ---------------------------------------------------------------- the compare
enum class Match : std::uint8_t { unknown = 0, same, differs };
inline const char* MatchName(Match m) noexcept {
    return m == Match::same ? "the same" : m == Match::differs ? "MISMATCH" : "unknown";
}
inline Match Compare(const SetsMsg& ours, bool have_partner, const SetsMsg& partner) noexcept {
    if (!have_partner || !Known(ours) || !Known(partner)) return Match::unknown;
    return ours.effective == partner.effective ? Match::same : Match::differs;
}

// The info-log line: one per mismatched pair (ours, theirs) that has lasted kNoticeHoldMs (a passing one, e.g. both players
// changing within a second or the opt-in follow's round trip, posts nothing), at most one per kNoticeGapMs; a pair posted stays
// quiet while it lasts; the same values again count as a new mismatch only after a match in between (Reset on a new link).
inline constexpr double kNoticeGapMs = 20000.0;
inline constexpr double kNoticeHoldMs = 3000.0;
struct Notice {
    int posted_ours = -1, posted_theirs = -1;  // the pair the last line named (-1: none since the last match / link)
    int seen_ours = -1, seen_theirs = -1;      // the mismatched pair now, and since when
    double seen_since_ms = 0;
    double last_post_ms = -1e18;
    unsigned posts = 0;
};
enum class NoticeAct : std::uint8_t { none = 0, post, wait_hold, wait_gap, cleared };
inline NoticeAct NoticeStep(Notice& n, Match m, const SetsMsg& ours, const SetsMsg& theirs, double now) noexcept {
    if (m != Match::differs) n.seen_ours = n.seen_theirs = -1;
    if (m == Match::unknown) return NoticeAct::none;
    if (m == Match::same) {
        if (n.posted_ours < 0) return NoticeAct::none;
        n.posted_ours = n.posted_theirs = -1;
        return NoticeAct::cleared;
    }
    if (n.seen_ours != ours.effective || n.seen_theirs != theirs.effective)
        n.seen_ours = ours.effective, n.seen_theirs = theirs.effective, n.seen_since_ms = now;
    if (n.posted_ours == ours.effective && n.posted_theirs == theirs.effective) return NoticeAct::none;
    if (now - n.seen_since_ms < kNoticeHoldMs) return NoticeAct::wait_hold;
    if (now - n.last_post_ms < kNoticeGapMs) return NoticeAct::wait_gap;
    n.posted_ours = ours.effective;
    n.posted_theirs = theirs.effective;
    n.last_post_ms = now;
    ++n.posts;
    return NoticeAct::post;
}
inline void NoticeReset(Notice& n) noexcept { n.posted_ours = n.posted_theirs = n.seen_ours = n.seen_theirs = -1; }
// The line (UTF-8; `partner` the partner's name, or nullptr / empty for "your partner" / "the host").
inline void NoticeText(const SetsMsg& ours, const SetsMsg& theirs, const char* partner, bool partner_is_host, int lang, char* out,
                       std::size_t cap) noexcept {
    if (!out || !cap) return;
    const char* who = partner && partner[0] ? partner : loc::Text(partner_is_host ? loc::Msg::the_host : loc::Msg::your_partner, lang);
    std::snprintf(out, cap, loc::Text(loc::Msg::diff_mismatch, lang), DifficultyLocName(ours.effective, lang), who,
                  DifficultyLocName(theirs.effective, lang));
}

// ---------------------------------------------------------------- round 18 (B3b): the written languages
// The partner's language in its SETS (0: none sent: an older build, sub_lang=0 there, or not read yet).
inline int LanguageOf(const SetsMsg& m) noexcept { return (m.flags & scenerules::kSetsLanguage) ? m.language : 0; }
// Two languages whose text reads the same to a player: the same value, or English / English (UK), Spanish / Spanish (Latin
// America), Portuguese / Portuguese (Brazil).
inline bool SameTextLanguage(int a, int b) noexcept {
    if (a == b) return true;
    const auto pair = [&](int x, int y) { return (a == x && b == y) || (a == y && b == x); };
    return pair(loc::kEnglish, loc::kEnglishUk) || pair(loc::kSpanish, loc::kLatamSpanish) || pair(loc::kPortuguese, loc::kLatamPortuguese);
}
enum class LangMatch : std::uint8_t { unknown = 0, same, differs };
inline LangMatch LangCompare(int ours, bool have_partner, const SetsMsg& partner) noexcept {
    const int theirs = have_partner ? LanguageOf(partner) : 0;
    if (ours <= 0 || theirs <= 0) return LangMatch::unknown;
    return SameTextLanguage(ours, theirs) ? LangMatch::same : LangMatch::differs;
}
// The guest's one native line per session: posted once when the languages differ in a played world (her game out of its
// cutscene: the HUD drops native lines then); a line the shared rate limit or a full queue refused is tried again every
// kLangRetryMs, at most kLangTries times. The host never posts it (his log has the mirror line).
inline constexpr double kLangRetryMs = 3000.0;
inline constexpr unsigned kLangTries = 5;
struct LangNote {
    bool posted = false;     // queued (or log only: the native notices are off), never again this session
    unsigned tries = 0;
    double next_ms = 0;
};
inline bool LangNoteDue(const LangNote& n, bool guest, LangMatch m, bool world, double now) noexcept {
    return guest && m == LangMatch::differs && world && !n.posted && n.tries < kLangTries && now >= n.next_ms;
}
// "<host>'s game is in Russian: the subtitles of their cutscenes reach you in their language" (UTF-8; the language's English name).
inline void LangNoteText(const char* host, int host_lang, int lang, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    const char* who = host && host[0] ? host : loc::Text(loc::Msg::The_host, lang);
    std::snprintf(out, cap, loc::Text(loc::Msg::sub_lang_note, lang), who, loc::LangName(host_lang));
}

// ---------------------------------------------------------------- difficulty_follow (opt-in; a sandboxed guest only)
inline constexpr double kFollowGapMs = 2000.0;
inline constexpr unsigned kFollowMaxFails = 3;
struct FollowIn {
    bool key = false;             // session.ini difficulty_follow=1 (or the test op's switch)
    bool sandboxed_guest = false; // role 2 with host_save=1
    bool own_ok = false;          // our profile byte read
    std::uint8_t own_raw = 0;     // as stored
    bool own_forced = false;      // the game forces a value here: not touched
    bool have_host = false;       // the host's SETS of this link
    SetsMsg host;
    unsigned fails = 0;           // failed writes this session
    double now = 0, last_write_ms = -1e18;
};
struct FollowOut {
    bool write = false;
    std::uint8_t value = 0;
    const char* why = "";
};
inline FollowOut FollowDecide(const FollowIn& in) noexcept {
    FollowOut o;
    if (!in.key) return o.why = "difficulty_follow=0", o;
    if (!in.sandboxed_guest) return o.why = "not a sandboxed guest (only her sandbox profile is ever set)", o;
    if (in.fails >= kFollowMaxFails) return o.why = "off for the session (the write failed 3 times)", o;
    if (!in.own_ok) return o.why = "our difficulty is unread", o;
    if (in.own_forced) return o.why = "the game forces a difficulty here", o;
    if (!in.have_host || !Known(in.host)) return o.why = "the host's difficulty is not known", o;
    if (in.own_raw == in.host.difficulty) return o.why = "the same as the host's", o;
    if (in.now - in.last_write_ms < kFollowGapMs) return o.why = "set less than 2 s ago", o;
    o.write = true;
    o.value = in.host.difficulty;
    o.why = "set to the host's";
    return o;
}

// ---------------------------------------------------------------- the test op (settings_match 1 <d>)
// d 0..4: that value; -1: one that differs from the partner's (Normal, or Hard when the partner plays Normal); -2: the
// partner's; -3: the value before the first test write. -9 / anything else: refused (-1).
inline int TestTarget(double d, bool have_partner, const SetsMsg& partner, int before_test) noexcept {
    if (d >= 0 && d <= kSetsDifficultyMax && static_cast<double>(static_cast<int>(d)) == d) return static_cast<int>(d);
    if (d == -1) return have_partner && Known(partner) && partner.difficulty == 2 ? 3 : 2;
    if (d == -2) return have_partner && Known(partner) ? partner.difficulty : -1;
    if (d == -3) return before_test >= 0 && before_test <= kSetsDifficultyMax ? before_test : -1;
    return -1;
}

}  // namespace st::setrules
