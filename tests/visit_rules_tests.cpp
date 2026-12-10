// Friendly visits, the pure part (native/mod/visit_rules.hpp): the lobby keys and the visitor's checks, the spoiler filter,
// the block list, the host's and the visitor's state machines, the end reasons, the visit ruleset, VIS1, the chat code line and
// the test broker's lines. No game, no Steam.
#include <cstdio>
#include <cstring>

#include "visit_rules.hpp"

using namespace st::visit;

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

constexpr std::uint64_t kHostId = 76561198000000001ull, kOther = 76561198000000002ull, kSelf = 76561198000000009ull;

void TestLobbyData() {
    for (const char* k : kLobbyKeys) CHECK(IsLobbyKey(k));
    CHECK(!IsLobbyKey("secret") && !IsLobbyKey("st_code") && !IsLobbyKey(nullptr));
    CHECK(LobbyValueSafe("1") && LobbyValueSafe("0.52.0+3f0a51-87") && LobbyValueSafe("15"));
    CHECK(!LobbyValueSafe("") && !LobbyValueSafe(nullptr));
    CHECK(!LobbyValueSafe("DST1-ABCDE-FGHJK-MNPQR-STVWX-YZ@76561198000000001"));  // a code never goes into the lobby data
    CHECK(!LobbyValueSafe("xxDST1yy"));
    CHECK(!LobbyValueSafe("ABCDEFGHJKMNPQRSTVWX"));                               // a bare secret neither
    CHECK(LobbyValueSafe("ABCDEFGHJKMNPQRSTVWx"));                                // not all upper Crockford: a word
    CHECK(!LobbyValueSafe("a b") && !LobbyValueSafe("name\xC3\xA9"));
    char longv[kLobbyValueMax + 2];
    std::memset(longv, 'a', sizeof(longv) - 1);
    longv[sizeof(longv) - 1] = 0;
    CHECK(!LobbyValueSafe(longv));
    CHECK(ParseEpisode("7") == 7 && ParseEpisode("15") == 15 && ParseEpisode("0") == 0 && ParseEpisode("x") == 0 && ParseEpisode(nullptr) == 0 &&
          ParseEpisode("") == 0 && ParseEpisode("100") == 0);
    static_assert(kCmpEqualOrLess == -2 && kCmpEqual == 0 && kDistanceClose == 0 && kDistanceWorldwide == 3, "ELobbyComparison / ELobbyDistanceFilter");
}

void TestSpoilers() {
    CHECK(EpisodeAllowed(3, 3) && EpisodeAllowed(1, 15) && EpisodeAllowed(2, 3));
    CHECK(!EpisodeAllowed(4, 3));    // a later episode: a spoiler
    CHECK(!EpisodeAllowed(3, 0));    // no limit given: nothing (never a guess)
    CHECK(!EpisodeAllowed(0, 15));   // the host's episode unknown
    CHECK(!EpisodeAllowed(16, 15) && !EpisodeAllowed(-1, 15));
}

void TestBlockList() {
    std::uint64_t ids[kBlockMax];
    unsigned bad = 0;
    unsigned n = ParseBlockList("76561198000000001, 76561198000000002;76561198000000001  bogus 123 76561197960265728", ids, kBlockMax, &bad);
    CHECK(n == 2 && ids[0] == kHostId && ids[1] == kOther);
    CHECK(bad == 3);  // "bogus", "123", and 76561197960265728 (account id 0)
    CHECK(IsBlocked(ids, n, kOther) && !IsBlocked(ids, n, kSelf) && !IsBlocked(nullptr, 0, kOther));
    CHECK(ParseBlockList("", ids, kBlockMax) == 0 && ParseBlockList(nullptr, ids, kBlockMax) == 0);
    CHECK(ParseBlockList("103582791429521412", ids, kBlockMax, &bad) == 0 && bad == 1);  // a group id: not an individual
    std::uint64_t two[2];
    CHECK(ParseBlockList("76561198000000001 76561198000000002 76561198000000003", two, 2, &bad) == 2 && bad == 1);
    CHECK(IndividualId(kHostId) && !IndividualId(0) && !IndividualId(76561197960265728ull));
}

void TestCheckLobby() {
    std::uint64_t blocked[1] = {kOther};
    std::uint64_t tried[1] = {0x0186000000000123ull};  // a lobby id
    VisitorSide me;
    me.build = "0.52.0+abc";
    me.episode_limit = 5;
    me.self = kSelf;
    me.blocked = blocked;
    me.blocked_n = 1;
    me.tried = tried;
    me.tried_n = 1;
    LobbyView v;
    v.lobby = 0x0186000000000777ull;
    v.owner = kHostId;
    v.mark = "1";
    v.build = "0.52.0+abc";
    v.open = "1";
    v.episode = 3;
    CHECK(CheckLobby(v, me) == Skip::none);
    LobbyView w = v;
    w.mark = nullptr;
    CHECK(CheckLobby(w, me) == Skip::not_ours);
    w = v;
    w.build = "0.51.0+zzz";
    CHECK(CheckLobby(w, me) == Skip::other_build);
    w = v;
    w.open = "0";
    CHECK(CheckLobby(w, me) == Skip::closed);
    w = v;
    w.selftest = "1";
    CHECK(CheckLobby(w, me) == Skip::selftest);
    w = v;
    w.episode = 6;
    CHECK(CheckLobby(w, me) == Skip::spoiler);
    w = v;
    w.owner = kOther;
    CHECK(CheckLobby(w, me) == Skip::blocked);
    w = v;
    w.owner = kSelf;
    CHECK(CheckLobby(w, me) == Skip::self);
    w = v;
    w.lobby = tried[0];
    CHECK(CheckLobby(w, me) == Skip::tried);
    w = v;
    w.owner = 0;  // before the join: the owner is not known, its checks wait for CheckOwner
    CHECK(CheckLobby(w, me) == Skip::none);
    CHECK(CheckOwner(kHostId, me) == Skip::none && CheckOwner(kSelf, me) == Skip::self && CheckOwner(kOther, me) == Skip::blocked &&
          CheckOwner(0, me) == Skip::no_owner);
    CHECK(std::strcmp(SkipName(Skip::spoiler), "a later episode (spoiler)") == 0);
    CHECK(PickIndex(0, 7) == 0 && PickIndex(3, 7) == 1 && PickIndex(1, 99) == 0);
}

HostIn OpenIn() {
    HostIn in;
    in.visits = true;
    in.in_world = true;
    return in;
}

void TestHostMachine() {
    const double len = 20 * 60000.0, cool = 600000.0;
    HostMachine m;
    HostIn in = OpenIn();
    double t = 1000;
    CHECK(HostTick(m, in, t, len, cool) == HostAction::none && m.state == HostState::closed);
    CHECK(HostTick(m, in, t += 1000, len, cool) == HostAction::none);  // settling
    CHECK(HostTick(m, in, t += kOpenSettleMs, len, cool) == HostAction::open && m.state == HostState::open);
    // unsafe: closed again (no lobby while in a cutscene, a menu, ...)
    in.unsafe = "Cutscene";
    CHECK(HostTick(m, in, t += 100, len, cool) == HostAction::close && m.state == HostState::closed);
    in.unsafe = nullptr;
    CHECK(HostTick(m, in, t += 100, len, cool) == HostAction::none);
    CHECK(HostTick(m, in, t += kOpenSettleMs, len, cool) == HostAction::open);
    // a friend links: never open
    in.friend_linked = true;
    CHECK(HostTick(m, in, t += 100, len, cool) == HostAction::close);
    CHECK(HostTick(m, in, t += 2 * kOpenSettleMs, len, cool) == HostAction::none && m.state == HostState::closed);
    in.friend_linked = false;
    CHECK(HostTick(m, in, t += 100, len, cool) == HostAction::none);
    CHECK(HostTick(m, in, t += kOpenSettleMs, len, cool) == HostAction::open);
    // a blocked visitor joins: refused, closed
    in.joined = in.joined_blocked = true;
    CHECK(HostTick(m, in, t += 100, len, cool) == HostAction::refuse && m.state == HostState::closed);
    in.joined = in.joined_blocked = false;
    HostTick(m, in, t += 100, len, cool);
    CHECK(HostTick(m, in, t += kOpenSettleMs, len, cool) == HostAction::open);
    // a visitor joins: accepted (auto-accept, no prompt)
    in.joined = true;
    CHECK(HostTick(m, in, t += 100, len, cool) == HostAction::accept && m.state == HostState::matched);
    in.joined = false;
    CHECK(HostTick(m, in, t += 1000, len, cool) == HostAction::none);
    in.link_connected = true;
    CHECK(HostTick(m, in, t += 1000, len, cool) == HostAction::connected && m.state == HostState::visiting && m.visits == 1);
    // the timer waits for her arrival in the world
    CHECK(HostTick(m, in, t += 30000, len, cool) == HostAction::none && m.timer_start_ms == 0);
    CHECK(TimeLeftMs(m, t, len) == len);
    in.visitor_in_world = true;
    CHECK(HostTick(m, in, t += 1000, len, cool) == HostAction::timer && m.timer_start_ms == t);
    const double start = t;
    CHECK(HostTick(m, in, t = start + len - kWarnLeftMs - 1, len, cool) == HostAction::none);
    CHECK(HostTick(m, in, t = start + len - kWarnLeftMs, len, cool) == HostAction::warn);
    CHECK(HostTick(m, in, t += 1000, len, cool) == HostAction::none);
    CHECK(TimeLeftMs(m, t, len) > 0);
    CHECK(HostTick(m, in, t = start + len, len, cool) == HostAction::end && m.reason == EndReason::timer && m.state == HostState::ending);
    CHECK(HostTick(m, in, t += 1000, len, cool) == HostAction::none);  // waiting for her link to close
    in.link_connected = false;
    CHECK(HostTick(m, in, t += 1000, len, cool) == HostAction::finish && m.state == HostState::cooldown);
    CHECK(HostTick(m, in, t += cool - 1, len, cool) == HostAction::none);
    CHECK(HostTick(m, in, t += 1, len, cool) == HostAction::reopen && m.state == HostState::closed);
    // ending: cut after kEndCloseMs even if her link never closes
    HostTick(m, in, t += 100, len, cool);
    CHECK(HostTick(m, in, t += kOpenSettleMs, len, cool) == HostAction::open);
    in.joined = true;
    CHECK(HostTick(m, in, t += 100, len, cool) == HostAction::accept);
    in.joined = false;
    // never connected: no_show
    CHECK(HostTick(m, in, t += kMatchConnectMs, len, cool) == HostAction::end && m.reason == EndReason::no_show);
    CHECK(HostTick(m, in, t += kEndCloseMs, len, cool) == HostAction::finish);
}

void TestHostEnds() {
    const double len = 60000, cool = 1000;
    auto visiting = [&](HostMachine& m, HostIn& in, double& t) {
        m = HostMachine{};
        in = OpenIn();
        HostTick(m, in, t, len, cool);
        HostTick(m, in, t += 10, len, cool);
        HostTick(m, in, t += kOpenSettleMs, len, cool);
        in.joined = true;
        HostTick(m, in, t += 10, len, cool);
        in.joined = false;
        in.link_connected = true;
        HostTick(m, in, t += 10, len, cool);
        in.visitor_in_world = true;
        HostTick(m, in, t += 10, len, cool);
        return m.state == HostState::visiting && m.timer_start_ms > 0;
    };
    HostMachine m;
    HostIn in;
    double t = 1;
    // the host changes world (a load, the title)
    CHECK(visiting(m, in, t));
    in.in_world = false;
    CHECK(HostTick(m, in, t += 1000, len, cool) == HostAction::none);
    CHECK(HostTick(m, in, t += kHostAwayMs, len, cool) == HostAction::end && m.reason == EndReason::host_left);
    // a short dip (a fade) does not
    CHECK(visiting(m, in, t));
    in.in_world = false;
    HostTick(m, in, t += 1000, len, cool);
    in.in_world = true;
    CHECK(HostTick(m, in, t += kHostAwayMs, len, cool) == HostAction::none && m.state == HostState::visiting);
    // the link lost
    CHECK(visiting(m, in, t));
    in.link_connected = false;
    HostTick(m, in, t += 1000, len, cool);
    CHECK(HostTick(m, in, t += kLostEndMs, len, cool) == HostAction::end && m.reason == EndReason::link_lost);
    // unsafe too long (a section the visit cannot follow)
    CHECK(visiting(m, in, t));
    in.unsafe = "BossBattle";
    CHECK(HostTick(m, in, t += 1000, 1e9, cool) == HostAction::none);
    CHECK(HostTick(m, in, t += kUnsafeEndMs, 1e9, cool) == HostAction::end && m.reason == EndReason::unsafe);
    // visits turned off (EmergencyStop): ending
    CHECK(visiting(m, in, t));
    in.visits = false;
    CHECK(HostTick(m, in, t += 10, len, cool) == HostAction::end && m.reason == EndReason::stopped);
    in.link_connected = false;
    CHECK(HostTick(m, in, t += 10, len, cool) == HostAction::finish && m.state == HostState::off);
    // a star host is never open
    m = HostMachine{};
    in = OpenIn();
    in.star = true;
    for (int i = 0; i < 5; ++i) CHECK(HostTick(m, in, t += kOpenSettleMs, len, cool) == HostAction::none);
    CHECK(m.state == HostState::off);
    CHECK(!HostMayOpen(in));
    // no warning line for a visit shorter than twice the warning time
    CHECK(visiting(m, in, t));
    bool warned = false;
    for (int i = 0; i < 70; ++i) warned = warned || HostTick(m, in, t += 1000, len, cool) == HostAction::warn;
    CHECK(!warned && m.reason == EndReason::timer);
    CHECK(std::strcmp(EndReasonName(EndReason::timer), "the visit's time is up") == 0);
    CHECK(std::strcmp(HostStateName(HostState::cooldown), "cooldown") == 0);
}

void TestVisitorMachine() {
    VisitorMachine m;
    VisitorIn in;
    double t = 0;
    CHECK(VisitorTick(m, in, t) == VisitorAction::none && m.state == VisitorState::off);
    in.visit = true;
    CHECK(VisitorTick(m, in, t += 10) == VisitorAction::none && m.state == VisitorState::searching);
    CHECK(VisitorTick(m, in, t += 10) == VisitorAction::none);  // the matchmaker not ready
    in.matchmaker_ready = true;
    CHECK(VisitorTick(m, in, t += 10) == VisitorAction::search);
    CHECK(VisitorTick(m, in, t += 1000) == VisitorAction::none);
    CHECK(VisitorTick(m, in, t += kSearchEveryMs) == VisitorAction::search);
    in.found = true;
    CHECK(VisitorTick(m, in, t += 10) == VisitorAction::join && m.state == VisitorState::joining);
    in.found = false;
    CHECK(VisitorTick(m, in, t += kJoinCodeMs) == VisitorAction::give_up_join && m.state == VisitorState::searching);
    in.found = true;
    CHECK(VisitorTick(m, in, t += 10) == VisitorAction::join);
    in.found = false;
    in.code = true;
    CHECK(VisitorTick(m, in, t += 10) == VisitorAction::retarget && m.state == VisitorState::connecting);
    in.code = false;
    in.link_connected = true;
    CHECK(VisitorTick(m, in, t += 10) == VisitorAction::loading && m.state == VisitorState::loading);
    in.in_world = true;
    CHECK(VisitorTick(m, in, t += 10) == VisitorAction::arrived && m.state == VisitorState::visiting);
    in.link_connected = false;
    CHECK(VisitorTick(m, in, t += 1000) == VisitorAction::none);
    in.link_connected = true;
    CHECK(VisitorTick(m, in, t += kVisitorLostMs) == VisitorAction::none);  // back in time: no end
    in.end_received = true;
    CHECK(VisitorTick(m, in, t += 10) == VisitorAction::quit && m.state == VisitorState::over);
    CHECK(VisitorTick(m, in, t += 10) == VisitorAction::none);  // one visit per game run
    in.end_received = false;
    CHECK(VisitorTick(m, in, t += 100000) == VisitorAction::none && m.state == VisitorState::over);

    // the link never comes: over
    VisitorMachine c;
    VisitorIn ci;
    ci.visit = ci.matchmaker_ready = true;
    VisitorTick(c, ci, 0);
    ci.found = true;
    VisitorTick(c, ci, 1);
    ci.found = false;
    ci.code = true;
    VisitorTick(c, ci, 2);
    ci.code = false;
    CHECK(VisitorTick(c, ci, 2 + kConnectMs) == VisitorAction::quit && c.reason == EndReason::no_show);
    // the link lost while visiting
    VisitorMachine l;
    VisitorIn li;
    li.visit = li.matchmaker_ready = li.found = true;
    VisitorTick(l, li, 0);
    VisitorTick(l, li, 1);
    li.found = false;
    li.code = true;
    VisitorTick(l, li, 2);
    li.link_connected = li.in_world = true;
    VisitorTick(l, li, 3);
    VisitorTick(l, li, 4);
    CHECK(l.state == VisitorState::visiting);
    li.link_connected = false;
    VisitorTick(l, li, 5);
    CHECK(VisitorTick(l, li, 5 + kVisitorLostMs) == VisitorAction::quit && l.reason == EndReason::link_lost);
    // a long search: the note every 5 min
    VisitorMachine s;
    VisitorIn si;
    si.visit = si.matchmaker_ready = true;
    VisitorTick(s, si, 0);
    bool noted = false;
    for (double tt = 1; tt < kNoHostNoteMs + 2000; tt += 1000) noted = noted || VisitorTick(s, si, tt) == VisitorAction::no_host_note;
    CHECK(noted);
    CHECK(std::strcmp(VisitorStateName(VisitorState::connecting), "connecting") == 0);
}

void TestRuleset() {
    const Override* ff = FindRule("friendly_fire");
    CHECK(ff && std::strcmp(ff->value, "0") == 0 && ff->host_side);
    CHECK(std::strcmp(EffectiveValue("friendly_fire", "1"), "0") == 0);
    CHECK(std::strcmp(EffectiveValue("enemy_hits_lethal", "1"), "0") == 0);
    CHECK(std::strcmp(EffectiveValue("partner_vehicle_damage", "1"), "0") == 0);
    CHECK(std::strcmp(EffectiveValue("store_guard", "0"), "1") == 0);
    CHECK(std::strcmp(EffectiveValue("name_tags", "1"), "1") == 0);  // not in the ruleset: as configured
    CHECK(!FindRule("name_tags") && !FindRule(nullptr));
    CHECK(FriendlyFireAllowed(true, false) && !FriendlyFireAllowed(true, true) && !FriendlyFireAllowed(false, false));
    for (const Override& o : kVisitRules) CHECK(o.key && o.value && o.why && std::strlen(o.why) > 10);
    static_assert(kVisitRuleCount >= 8, "the visit ruleset");
}

void TestVis() {
    std::uint8_t b[kVisSize + 4];
    VisMsg m;
    m.type = kVisEnd;
    m.reason = EndReason::timer;
    CHECK(EncodeVis(m, b, sizeof(b)) == kVisSize && std::memcmp(b, "VIS1", 4) == 0);
    VisMsg o;
    CHECK(DecodeVis(b, kVisSize, o) && o.type == kVisEnd && o.reason == EndReason::timer);
    m.type = kVisInfo;
    m.reason = EndReason::none;
    m.minutes = 20;
    CHECK(EncodeVis(m, b, sizeof(b)) == kVisSize && DecodeVis(b, kVisSize, o) && o.type == kVisInfo && o.minutes == 20);
    CHECK(!DecodeVis(b, kVisSize - 1, o) && !DecodeVis(nullptr, kVisSize, o));
    std::uint8_t bad[kVisSize];
    std::memcpy(bad, b, kVisSize);
    bad[6] = 99;
    CHECK(!DecodeVis(bad, kVisSize, o));
    std::memcpy(bad, b, kVisSize);
    bad[5] = 3;
    CHECK(!DecodeVis(bad, kVisSize, o));
    std::memcpy(bad, b, kVisSize);
    bad[4] = 2;
    CHECK(!DecodeVis(bad, kVisSize, o));
    m.type = 9;
    CHECK(EncodeVis(m, b, sizeof(b)) == 0);
    m.type = kVisEnd;
    CHECK(EncodeVis(m, b, kVisSize - 1) == 0);
}

void TestChat() {
    const char* code = "DST1-ABCDE-FGHJK-MNPQR-STVWX-YZ@76561198000000001";
    char line[kChatMax];
    const std::size_t n = FormatChat(code, line, sizeof(line));
    CHECK(n == kChatPrefixSize + std::strlen(code) + 1);
    const char* got = ChatCode(line, n);
    CHECK(got && std::strcmp(got, code) == 0);
    CHECK(!ChatCode("hello there", 12));
    CHECK(!ChatCode(line, n - 1));                // no NUL within the entry
    char evil[64];
    std::snprintf(evil, sizeof(evil), "STV1 DST1 with space");
    CHECK(!ChatCode(evil, std::strlen(evil) + 1));
    CHECK(!ChatCode("STV1 ", 6));
    CHECK(FormatChat("", line, sizeof(line)) == 0 && FormatChat(code, line, 10) == 0);
    CHECK(CodeFromOwner(kHostId, kHostId) && !CodeFromOwner(kHostId, kOther) && !CodeFromOwner(0, 0));
}

void TestBroker() {
    int ep = 0;
    char build[64];
    CHECK(ParseBrokerOpen("open 3 0.52.0+abc\r\n", &ep, build, sizeof(build)) && ep == 3 && std::strcmp(build, "0.52.0+abc") == 0);
    CHECK(!ParseBrokerOpen("open x 0.52", &ep, build, sizeof(build)));
    CHECK(!ParseBrokerOpen("open 3", &ep, build, sizeof(build)));
    CHECK(!ParseBrokerOpen("opened 3 x", &ep, build, sizeof(build)));
    CHECK(!ParseBrokerOpen("open 3 DST1-ABC", &ep, build, sizeof(build)));
    char secret[21];
    CHECK(ParseBrokerCode("code ABCDEFGHJKMNPQRSTVWX\n", secret) && std::strcmp(secret, "ABCDEFGHJKMNPQRSTVWX") == 0);
    CHECK(!ParseBrokerCode("code ABCDEFGHJKMNPQRSTVW", secret) && secret[0] == 0);
    CHECK(!ParseBrokerCode("code ABCDEFGHJKMNPQRSTVWXY", secret));
    CHECK(!ParseBrokerCode("code abcdefghjkmnpqrstvwx", secret));
    CHECK(!ParseBrokerCode("join", secret));
}

// (review) the rules held after the finish until the link's next session; the pin bound to the joiner the host checked
void TestReviewRules() {
    CHECK(!HoldEnds(7, 7));      // the visit's own session: the queued messages are still refused
    CHECK(HoldEnds(7, 8));       // the next session (its queues start empty): lifted
    CHECK(HoldEnds(0xFFFFFFFFu, 0));
    CHECK(VisitPeerOk(0, 0) && VisitPeerOk(0, 76561198000000001ull));   // the test broker: no SteamID to compare
    CHECK(VisitPeerOk(76561198000000001ull, 76561198000000001ull));
    CHECK(!VisitPeerOk(76561198000000001ull, 76561198000000002ull));   // another account with the per-visit code: cut
    CHECK(!VisitPeerOk(76561198000000001ull, 0));
    CHECK(std::strcmp(kNoName, "A porter") == 0);
}

// The second half: the host-side refusals' pure parts, the thank-you, the info-log lines.
void TestSecondHalf() {
    // every rule has a name and a reason
    for (unsigned i = 0; i < kRuleCount; ++i) {
        CHECK(std::strcmp(RuleName(static_cast<Rule>(i)), "?") != 0);
        CHECK(std::strcmp(RuleWhy(static_cast<Rule>(i)), "?") != 0);
    }
    CHECK(std::strcmp(RuleName(Rule::remreq), "remreq") == 0 && std::strcmp(RuleName(Rule::claim), "claim") == 0);
    // REMREQ: only hers of this visit; nothing refused outside a visit
    BuiltSet s;
    CHECK(!s.Has(7) && !s.Has(0));
    CHECK(s.Add(7) && s.Has(7) && s.n == 1);
    CHECK(s.Add(7) && s.n == 1);  // twice: once
    CHECK(!s.Add(0) && s.n == 1);
    CHECK(RemReqAllowed(false, false) && RemReqAllowed(true, true) && !RemReqAllowed(true, false));
    for (std::uint32_t i = 100; i < 100 + kBuiltMax; ++i) s.Add(i);
    CHECK(s.n == kBuiltMax && s.overflow == 1 && !s.Has(100 + kBuiltMax - 1));  // full: the last one not remembered (refused: the safe side)
    s.Clear();
    CHECK(s.n == 0 && !s.Has(7) && s.overflow == 0);
    // Steam's own block list
    CHECK(SteamBlocked(1) && SteamBlocked(5) && SteamBlocked(6));
    CHECK(!SteamBlocked(-1) && !SteamBlocked(0) && !SteamBlocked(3) && !SteamBlocked(2) && !SteamBlocked(4));
    // the thank-you
    Deeds d;
    CHECK(ThanksLikes(d) == 0);  // never arrived: none
    d.arrived = true;
    CHECK(ThanksLikes(d) == kThanksBase);
    d.minutes = 20, d.builds = 2, d.hits = 3;
    CHECK(ThanksLikes(d) == 5 + 10 + 6 + 3);
    d.builds = 1000;
    CHECK(ThanksLikes(d) == kThanksMax);
    // the info-log lines (the user's wording); a name that is not given never shows raw
    char line[96];
    FormatArrived(line, sizeof(line), "Lou");
    CHECK(std::strcmp(line, "Lou has come to help you") == 0);
    FormatArrived(line, sizeof(line), nullptr);
    CHECK(std::strcmp(line, "A porter has come to help you") == 0);
    FormatHelping(line, sizeof(line), "Sam", 20);
    CHECK(std::strcmp(line, "You are helping Sam: 20 minutes") == 0);
    FormatHelping(line, sizeof(line), "", 1);
    CHECK(std::strcmp(line, "You are helping another porter: 1 minutes") == 0);
    CHECK(std::strcmp(kVisitOverLine, "Visit over") == 0);
    // the ruleset table names what the visitor's game forces (config.cpp) and what the host refuses (host_side)
    CHECK(FindRule("partner_vehicle_damage") && FindRule("partner_vehicle_damage")->host_side);
    CHECK(FindRule("resource_ledger") && FindRule("enemy_hits_lethal") && FindRule("cut_pull") && FindRule("store_guard"));
}

}  // namespace

int main() {
    TestLobbyData();
    TestSpoilers();
    TestBlockList();
    TestCheckLobby();
    TestHostMachine();
    TestHostEnds();
    TestVisitorMachine();
    TestRuleset();
    TestVis();
    TestChat();
    TestBroker();
    TestSecondHalf();
    TestReviewRules();
    if (g_fail) {
        std::printf("%d of %d check(s) failed\n", g_fail, g_checks);
        return 1;
    }
    std::printf("visit rules tests: all %d checks passed\n", g_checks);
    return 0;
}
