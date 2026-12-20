// The difficulty between the two games, the pure part (native/mod/settings_rules.hpp; round 48 M14 G126): SETS (SCN1 type 14), the
// reading's message, the send pacing, the compare, the one info-log line per mismatch, the opt-in follow, the test op's targets. No game.
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "settings_rules.hpp"

using namespace st::setrules;
namespace S = st::scenerules;

namespace {
int g_checks = 0, g_fail = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        ++g_checks;                                                  \
        if (!(c)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                \
        }                                                            \
    } while (0)

Reading Rd(std::uint8_t raw) {
    Reading r;
    r.ok = true, r.raw = raw;
    return r;
}
SetsMsg Sets(std::uint8_t d) { return BuildSets(Rd(d), 0); }

void TestWire() {
    std::uint8_t b[S::kScnMax];
    SetsMsg m = BuildSets(Rd(4), 7);
    const std::size_t n = S::EncodeSets(9, m, b, sizeof(b));
    CHECK(n == S::kScnSetsSize && n == 16 && S::ScnSizeOf(S::kScnSets) == 16 && S::kScnSets == 14);
    SetsMsg d;
    CHECK(S::DecodeSets(b, n, d) && d == m && d.difficulty == 4 && d.effective == 4 && d.changes == 7 && Known(d));
    // strict: the pad, an unknown flag, a value above 4, effective != difficulty without kSetsForced
    {
        std::uint8_t c[S::kScnMax];
        std::memcpy(c, b, n);
        c[11] = 1;
        CHECK(!S::DecodeSets(c, n, d));
    }
    {
        std::uint8_t c[S::kScnMax];
        std::memcpy(c, b, n);
        c[8] |= 0x10;
        CHECK(!S::DecodeSets(c, n, d));
        std::memcpy(c, b, n);
        c[9] = 5, c[10] = 5;
        CHECK(!S::DecodeSets(c, n, d));
        std::memcpy(c, b, n);
        c[10] = 2;  // effective 2, difficulty 4, not forced
        CHECK(!S::DecodeSets(c, n, d));
        c[8] |= S::kSetsForced;
        CHECK(S::DecodeSets(c, n, d) && d.effective == 2 && d.difficulty == 4);
    }
    CHECK(!S::DecodeSets(b, n - 1, d));
    CHECK(S::EncodeSets(1, m, b, S::kScnSetsSize - 1) == 0);
    SetsMsg bad;
    bad.difficulty = 3;  // a value without kSetsDifficulty
    CHECK(S::EncodeSets(1, bad, b, sizeof(b)) == 0);
    SetsMsg none;  // unknown: valid, both 0
    CHECK(S::EncodeSets(1, none, b, sizeof(b)) == 16 && S::DecodeSets(b, 16, d) && !Known(d));
    // a LOOK or CAPS is not a SETS
    CHECK(S::EncodeCaps(1, S::kCap2Settings, b, sizeof(b)) == 16 && !S::DecodeSets(b, 16, d));
    static_assert((S::kCap2Known & S::kCap2Settings) != 0 && S::kCap2Settings == 0x20000000u && (S::kCap2Settings & S::kCap2Look) == 0,
                  "kCap2Settings is known and its own");
}

void TestBuild() {
    CHECK(GameReads(0) == 0 && GameReads(4) == 4 && GameReads(5) == 2 && GameReads(0xFF) == 2);
    Reading r = Rd(9);  // the game reads Normal
    SetsMsg m = BuildSets(r, 0);
    CHECK(Known(m) && m.difficulty == 2 && m.effective == 2 && !(m.flags & S::kSetsForced));
    r = Rd(4);
    r.forced = true, r.forced_value = 1;
    m = BuildSets(r, 3);
    CHECK(m.difficulty == 4 && m.effective == 1 && (m.flags & S::kSetsForced) && m.changes == 3 && S::SetsValid(m));
    r.forced_value = 4;  // forced to the same value: not flagged
    m = BuildSets(r, 0);
    CHECK(m.effective == 4 && !(m.flags & S::kSetsForced));
    r = Rd(2);
    r.test = true, r.follow = true;
    m = BuildSets(r, 0);
    CHECK((m.flags & S::kSetsTest) && (m.flags & S::kSetsFollow) && S::SetsValid(m));
    Reading u;
    u.follow = true, u.test = true;
    m = BuildSets(u, 0);
    CHECK(!Known(m) && m.flags == S::kSetsFollow && S::SetsValid(m));  // no test flag without a value
    char t[96];
    SetsText(BuildSets(Rd(4), 0), t, sizeof(t));
    CHECK(std::strcmp(t, "Very Hard") == 0);
    r = Rd(4);
    r.forced = true, r.forced_value = 1;
    r.test = true;
    SetsText(BuildSets(r, 0), t, sizeof(t));
    CHECK(std::strcmp(t, "Very Hard (the game forces Easy) (test)") == 0);
    SetsText(SetsMsg{}, t, sizeof(t));
    CHECK(std::strcmp(t, "unknown") == 0);
    CHECK(std::strcmp(DifficultyName(0), "Very Easy") == 0 && std::strcmp(DifficultyName(5), "?") == 0);
}

void TestPacing() {
    const SetsMsg a = Sets(4), b = Sets(2);
    CHECK(SendDue(false, a, a, 0, 0));
    CHECK(!SendDue(true, a, a, 5000, 0));
    CHECK(SendDue(true, a, a, kSendEveryMs, 0));
    CHECK(SendDue(true, a, b, 100, 0));
    SetsMsg c = a;
    c.changes = 9;  // the counter alone does not force a send
    CHECK(!Differs(a, c) && !SendDue(true, a, c, 100, 0));
    c.flags |= S::kSetsFollow;
    CHECK(Differs(a, c));
    c = a;
    c.flags |= S::kSetsTest;  // a test op that leaves the value: sent at once (the partner's log shows it)
    CHECK(Differs(a, c));
}

void TestCompare() {
    const SetsMsg vh = Sets(4), n = Sets(2), unk;
    CHECK(Compare(vh, false, vh) == Match::unknown);
    CHECK(Compare(unk, true, vh) == Match::unknown && Compare(vh, true, unk) == Match::unknown);
    CHECK(Compare(vh, true, vh) == Match::same);
    CHECK(Compare(vh, true, n) == Match::differs);
    // the effective value is compared: a forced Normal on Very Hard matches a Normal
    Reading r = Rd(4);
    r.forced = true, r.forced_value = 2;
    CHECK(Compare(BuildSets(r, 0), true, n) == Match::same);
    CHECK(std::strcmp(MatchName(Match::differs), "MISMATCH") == 0);
}

void TestNotice() {
    Notice nt;
    const SetsMsg vh = Sets(4), n = Sets(2), h = Sets(3);
    const double H = kNoticeHoldMs;
    double t = 1000;
    CHECK(NoticeStep(nt, Match::unknown, vh, n, t) == NoticeAct::none);
    CHECK(NoticeStep(nt, Match::same, vh, vh, t) == NoticeAct::none);  // nothing posted: nothing to clear
    CHECK(NoticeStep(nt, Match::differs, n, vh, t) == NoticeAct::wait_hold && nt.posts == 0);
    CHECK(NoticeStep(nt, Match::differs, n, vh, t + H - 1) == NoticeAct::wait_hold);
    CHECK(NoticeStep(nt, Match::differs, n, vh, t + H) == NoticeAct::post && nt.posts == 1);
    CHECK(NoticeStep(nt, Match::differs, n, vh, t + 60000) == NoticeAct::none);  // the same pair stays quiet
    CHECK(NoticeStep(nt, Match::differs, h, vh, t + 65000) == NoticeAct::wait_hold);  // a new pair: held first
    CHECK(NoticeStep(nt, Match::differs, h, vh, t + 65000 + H) == NoticeAct::post && nt.posts == 2);
    // a passing mismatch (shorter than the hold) posts nothing
    Notice np;
    CHECK(NoticeStep(np, Match::differs, n, vh, 0) == NoticeAct::wait_hold);
    CHECK(NoticeStep(np, Match::same, vh, vh, 200) == NoticeAct::none && np.posts == 0);
    CHECK(NoticeStep(np, Match::differs, n, vh, 300) == NoticeAct::wait_hold);  // the hold starts again
    CHECK(NoticeStep(np, Match::unknown, n, vh, 400) == NoticeAct::none);
    CHECK(NoticeStep(np, Match::differs, n, vh, 500) == NoticeAct::wait_hold);
    CHECK(NoticeStep(np, Match::differs, n, vh, 500 + H) == NoticeAct::post && np.posts == 1);
    // a new pair after the hold but within the gap waits, then posts
    Notice n2;
    CHECK(NoticeStep(n2, Match::differs, n, vh, 0) == NoticeAct::wait_hold);
    CHECK(NoticeStep(n2, Match::differs, n, vh, H) == NoticeAct::post);
    CHECK(NoticeStep(n2, Match::differs, h, vh, H + 1000) == NoticeAct::wait_hold);
    CHECK(NoticeStep(n2, Match::differs, h, vh, H + 1000 + H) == NoticeAct::wait_gap);
    CHECK(NoticeStep(n2, Match::differs, h, vh, H + kNoticeGapMs) == NoticeAct::post && n2.posts == 2);
    // a match clears; the same pair again (after hold and gap) is a new mismatch
    const double t2 = H + kNoticeGapMs;
    CHECK(NoticeStep(n2, Match::same, vh, vh, t2 + 1000) == NoticeAct::cleared);
    CHECK(NoticeStep(n2, Match::same, vh, vh, t2 + 1500) == NoticeAct::none);
    CHECK(NoticeStep(n2, Match::differs, h, vh, t2 + 2000) == NoticeAct::wait_hold);
    CHECK(NoticeStep(n2, Match::differs, h, vh, t2 + 2000 + H) == NoticeAct::wait_gap);
    CHECK(NoticeStep(n2, Match::differs, h, vh, t2 + kNoticeGapMs) == NoticeAct::post && n2.posts == 3);
    // a new link: Reset, the pair posts again (after the hold)
    NoticeReset(n2);
    const double t3 = t2 + 3 * kNoticeGapMs;
    CHECK(NoticeStep(n2, Match::differs, h, vh, t3) == NoticeAct::wait_hold);
    CHECK(NoticeStep(n2, Match::differs, h, vh, t3 + H) == NoticeAct::post);
    // the line
    char line[320];
    NoticeText(n, vh, "Host", true, st::loc::kEnglish, line, sizeof(line));
    CHECK(std::strcmp(line, "Difficulty differs: you play on Normal, Host on Very Hard. Shared fights use each game's own setting.") == 0);
    NoticeText(vh, n, "", false, st::loc::kEnglish, line, sizeof(line));
    CHECK(std::strcmp(line, "Difficulty differs: you play on Very Hard, your partner on Normal. Shared fights use each game's own setting.") == 0);
    NoticeText(vh, n, nullptr, true, st::loc::kEnglish, line, sizeof(line));
    CHECK(std::strstr(line, "the host on Normal") != nullptr);
    NoticeText(n, vh, "Host", true, st::loc::kJapanese, line, sizeof(line));
    CHECK(std::strstr(line, "ノーマル") != nullptr && std::strstr(line, "ベリーハード") != nullptr && std::strstr(line, "Host") != nullptr);
    CHECK(std::strcmp(DifficultyLocName(1, st::loc::kFrench), "Easy") == 0);
}

void TestFollow() {
    FollowIn in;
    in.key = true, in.sandboxed_guest = true, in.own_ok = true, in.own_raw = 2, in.have_host = true, in.host = Sets(4), in.now = 10000;
    FollowOut o = FollowDecide(in);
    CHECK(o.write && o.value == 4);
    FollowIn x = in;
    x.key = false;
    CHECK(!FollowDecide(x).write);
    x = in, x.sandboxed_guest = false;
    CHECK(!FollowDecide(x).write);  // never the host, never a real-save guest
    x = in, x.fails = kFollowMaxFails;
    CHECK(!FollowDecide(x).write);
    x = in, x.own_ok = false;
    CHECK(!FollowDecide(x).write);
    x = in, x.own_forced = true;
    CHECK(!FollowDecide(x).write);
    x = in, x.have_host = false;
    CHECK(!FollowDecide(x).write);
    x = in, x.host = SetsMsg{};
    CHECK(!FollowDecide(x).write);
    x = in, x.own_raw = 4;
    CHECK(!FollowDecide(x).write && std::strcmp(FollowDecide(x).why, "the same as the host's") == 0);
    x = in, x.last_write_ms = in.now - 1000;
    CHECK(!FollowDecide(x).write);
    x.last_write_ms = in.now - kFollowGapMs;
    CHECK(FollowDecide(x).write);
    // the host's profile value is followed, not his forced one
    Reading hr = Rd(3);
    hr.forced = true, hr.forced_value = 0;
    x = in, x.host = BuildSets(hr, 0);
    CHECK(FollowDecide(x).write && FollowDecide(x).value == 3);
}

void TestTargets() {
    const SetsMsg n = Sets(2), vh = Sets(4);
    CHECK(::st::setrules::TestTarget(3, false, n, -1) == 3 && ::st::setrules::TestTarget(0, true, n, -1) == 0);
    CHECK(::st::setrules::TestTarget(5, true, n, -1) == -1 && ::st::setrules::TestTarget(2.5, true, n, -1) == -1);
    CHECK(::st::setrules::TestTarget(-1, true, n, -1) == 3 && ::st::setrules::TestTarget(-1, true, vh, -1) == 2 && ::st::setrules::TestTarget(-1, false, n, -1) == 2);
    CHECK(::st::setrules::TestTarget(-2, true, vh, -1) == 4 && ::st::setrules::TestTarget(-2, false, vh, -1) == -1 && ::st::setrules::TestTarget(-2, true, SetsMsg{}, -1) == -1);
    CHECK(::st::setrules::TestTarget(-3, true, vh, 1) == 1 && ::st::setrules::TestTarget(-3, true, vh, -1) == -1);
    CHECK(::st::setrules::TestTarget(-9, true, vh, 1) == -1);
}
// Round 18 (B3b, sub_lang): the written language in SETS (kSetsLanguage, byte 3), the compare, the guest's one note per session.
void TestLanguage() {
    static_assert(S::kSetsLanguage == 16 && S::kSetsFlagMask == 31 && S::kCap3SetsLang == 0x800000u && (S::kCap3Known & S::kCap3SetsLang) &&
                      (S::kCap3SetsLang & S::kCap3FirstGuestOnly) && S::Caps3ForSecondGuest(S::kCap3SetsLang) == 0,
                  "the language flag and its CAPS3 bit (first guest only)");
    std::uint8_t b[S::kScnMax];
    SetsMsg m = BuildSets(Rd(2), 3, st::loc::kRussian);
    CHECK((m.flags & S::kSetsLanguage) && m.language == 10 && LanguageOf(m) == 10 && Known(m));
    std::size_t n = S::EncodeSets(4, m, b, sizeof(b));
    SetsMsg d;
    CHECK(n == 16 && b[11] == 10 && S::DecodeSets(b, n, d) && d == m && LanguageOf(d) == 10 && d.difficulty == 2);
    // without the language: byte 3 stays 0 (what an older decoder requires)
    SetsMsg o = BuildSets(Rd(2), 3);
    CHECK(!(o.flags & S::kSetsLanguage) && LanguageOf(o) == 0 && S::EncodeSets(4, o, b, sizeof(b)) == 16 && b[11] == 0);
    CHECK(BuildSets(Rd(2), 3, 0) == o && BuildSets(Rd(2), 3, -1) == o && BuildSets(Rd(2), 3, 256) == o);
    // the language rides even before the difficulty is read
    Reading unread;
    SetsMsg u = BuildSets(unread, 0, st::loc::kJapanese);
    CHECK(!Known(u) && LanguageOf(u) == 16 && S::EncodeSets(1, u, b, sizeof(b)) == 16 && S::DecodeSets(b, 16, d) && LanguageOf(d) == 16);
    // strict: the flag without a byte, a byte without the flag
    SetsMsg bad = m;
    bad.language = 0;
    CHECK(S::EncodeSets(1, bad, b, sizeof(b)) == 0);
    bad = o, bad.language = 5;
    CHECK(S::EncodeSets(1, bad, b, sizeof(b)) == 0);
    // a language change is sent at once (Differs) and the equality sees it
    SetsMsg ja = BuildSets(Rd(2), 3, st::loc::kJapanese);
    CHECK(!(ja == m) && Differs(m, ja) && SendDue(true, m, ja, 1000, 900) && !SendDue(true, m, m, 1000, 900));
    // the compare: unknown on either side, the same text language, differs
    CHECK(LangCompare(1, false, m) == LangMatch::unknown && LangCompare(0, true, m) == LangMatch::unknown && LangCompare(1, true, o) == LangMatch::unknown);
    CHECK(LangCompare(st::loc::kEnglish, true, m) == LangMatch::differs && LangCompare(st::loc::kRussian, true, m) == LangMatch::same);
    CHECK(SameTextLanguage(st::loc::kEnglish, st::loc::kEnglishUk) && SameTextLanguage(st::loc::kLatamSpanish, st::loc::kSpanish) &&
          SameTextLanguage(st::loc::kPortuguese, st::loc::kLatamPortuguese) && !SameTextLanguage(st::loc::kEnglish, st::loc::kFrench) &&
          !SameTextLanguage(st::loc::kChineseSimplified, st::loc::kChineseTraditional));
    CHECK(LangCompare(st::loc::kEnglishUk, true, BuildSets(Rd(2), 0, st::loc::kEnglish)) == LangMatch::same);
    // the note: the guest only, in the world, once; a refused post tried again every 3 s, 5 tries at most
    LangNote note;
    CHECK(LangNoteDue(note, true, LangMatch::differs, true, 0) && !LangNoteDue(note, false, LangMatch::differs, true, 0) &&
          !LangNoteDue(note, true, LangMatch::same, true, 0) && !LangNoteDue(note, true, LangMatch::unknown, true, 0) &&
          !LangNoteDue(note, true, LangMatch::differs, false, 0));
    note.tries = 1, note.next_ms = kLangRetryMs;
    CHECK(!LangNoteDue(note, true, LangMatch::differs, true, kLangRetryMs - 1) && LangNoteDue(note, true, LangMatch::differs, true, kLangRetryMs));
    note.tries = kLangTries;
    CHECK(!LangNoteDue(note, true, LangMatch::differs, true, 1e9));
    note = LangNote{}, note.posted = true;
    CHECK(!LangNoteDue(note, true, LangMatch::differs, true, 1e9));
    char t[320];
    LangNoteText("Hideo", st::loc::kRussian, st::loc::kEnglish, t, sizeof(t));
    CHECK(std::strcmp(t, "Hideo's game is in Russian: the subtitles of their cutscenes reach you in their language") == 0);
    LangNoteText(nullptr, st::loc::kJapanese, st::loc::kEnglish, t, sizeof(t));
    CHECK(std::strncmp(t, "The host's game is in Japanese:", 31) == 0);
    LangNoteText("H", st::loc::kRussian, st::loc::kJapanese, t, sizeof(t));
    CHECK(std::strstr(t, "Russian") != nullptr && std::strncmp(t, "H", 1) == 0 && std::strstr(t, "their") == nullptr);
}
}  // namespace

int main() {
    TestWire();
    TestLanguage();
    TestBuild();
    TestPacing();
    TestCompare();
    TestNotice();
    TestFollow();
    TestTargets();
    std::printf("settings_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
