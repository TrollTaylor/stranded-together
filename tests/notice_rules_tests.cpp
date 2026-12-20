// Round 40 (native UI): the co-op notices as info-log events (native/mod/notice_rules.hpp): the event channel (one post a
// situation, the repost window, the end line), the stable texts, the boss health steps and the hold-to-accept gate.
#include <cstdio>
#include <cstring>

#include "notice_rules.hpp"
#include "scene_rules.hpp"

using namespace st::notice::rules;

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

bool Eq(const char* a, const char* b) { return a && b && std::strcmp(a, b) == 0; }
bool HasDigit(const char* s) {
    for (; s && *s; ++s)
        if (*s >= '0' && *s <= '9') return true;
    return false;
}

void ChannelBasics() {
    Channel c;
    char s[kTextCap];
    // nothing: nothing
    StepOut o = Step(c, "", "", 0, s);
    CHECK(o.act == Act::none && !o.ended);
    o = Step(c, nullptr, nullptr, 10, s);
    CHECK(o.act == Act::none);
    // a situation starts: one post with its text
    o = Step(c, "Connection to Alice lost: reconnecting", "Connection to Alice is back", 100, s);
    CHECK(o.act == Act::start && Eq(o.post, "Connection to Alice lost: reconnecting") && !o.ended);
    // it lasts (each tick the same text): never again
    for (int i = 1; i < 50; ++i) {
        o = Step(c, "Connection to Alice lost: reconnecting", "Connection to Alice is back", 100 + i * 100.0, s);
        CHECK(o.act == Act::none);
    }
    // it ends (the channel goes quiet): its end line
    o = Step(c, "", "", 6000, s);
    CHECK(o.act == Act::end && Eq(o.post, "Connection to Alice is back") && o.ended);
    // quiet stays quiet
    o = Step(c, "", "", 6100, s);
    CHECK(o.act == Act::none);
}

void ChannelFlapAndRepost() {
    Channel c;
    char s[kTextCap];
    StepOut o = Step(c, "Alice is in a cutscene", "", 0, s);
    CHECK(o.act == Act::start);
    o = Step(c, "", "", 500, s);  // off for a moment (no end text)
    CHECK(o.act == Act::none && o.ended);
    o = Step(c, "Alice is in a cutscene", "", 700, s);  // back within the repost window: not posted again
    CHECK(o.act == Act::start_quiet && o.post == nullptr);
    o = Step(c, "", "", 900, s);
    o = Step(c, "Alice is in a cutscene", "", 900 + kRepostMs + 1, s);  // a new one later: posted
    CHECK(o.act == Act::start && Eq(o.post, "Alice is in a cutscene"));
}

void ChannelReplace() {
    Channel c;
    char s[kTextCap];
    // a held cutscene, then Keep playing: the new text posts, the held one's end line does not (not quiet)
    StepOut o = Step(c, "Alice is in a cutscene: you wait until it ends (at most 60 s)", "Alice's cutscene is over: you go on", 0, s);
    CHECK(o.act == Act::start);
    o = Step(c, "Alice is in a cutscene: you keep playing", "", 60000, s);
    CHECK(o.act == Act::start && Eq(o.post, "Alice is in a cutscene: you keep playing") && o.ended);
    o = Step(c, "", "", 70000, s);  // the kept one has no end line
    CHECK(o.act == Act::none && o.ended);
    // a held one that ends goes quiet: its end line
    o = Step(c, "Bob is in a cutscene: you wait until it ends", "Bob's cutscene is over: you go on", 100000, s);
    CHECK(o.act == Act::start);
    o = Step(c, "", "", 130000, s);
    CHECK(o.act == Act::end && Eq(o.post, "Bob's cutscene is over: you go on"));
    // an end within kEndMinMs of the start: no end line (a blip)
    o = Step(c, "Bob is down (dead): she rejoins you soon", "Bob is up", 200000, s);
    CHECK(o.act == Act::start);
    o = Step(c, "", "", 200000 + kEndMinMs - 1, s);
    CHECK(o.act == Act::none && o.ended);
}

void ChannelManyKeys() {
    // the recent ring forgets the oldest after kRecent other posts
    Channel c;
    char s[kTextCap];
    char t[32];
    for (int i = 0; i < Channel::kRecent + 1; ++i) {
        std::snprintf(t, sizeof(t), "situation %c", 'A' + i);
        StepOut o = Step(c, t, "", i * 10.0, s);
        CHECK(o.act == Act::start);
    }
    StepOut o = Step(c, "situation A", "", 200, s);  // pushed out of the ring: posts again
    CHECK(o.act == Act::start);
    o = Step(c, "situation C", "", 210, s);  // still remembered
    CHECK(o.act == Act::start_quiet);
}

void Keys() {
    CHECK(TextKey("") == 0 && TextKey(nullptr) == 0);
    CHECK(TextKey("a") != 0 && TextKey("a") != TextKey("b"));
    CHECK(TextKey("Alice is in a cutscene") == TextKey("Alice is in a cutscene"));
}

void StableTexts() {
    char out[kTextCap];
    // the guest's: no live counters (no digits but the countdown's fixed length)
    const GuestEv evs[] = {GuestEv::link_lost, GuestEv::host_title, GuestEv::story_wait, GuestEv::follow_wait,
                           GuestEv::retry, GuestEv::other_save, GuestEv::late_join};
    for (GuestEv e : evs) {
        GuestEventText(e, "Alice", 0, out, sizeof(out));
        CHECK(out[0] && !HasDigit(out) && std::strstr(out, "Alice"));
    }
    GuestEventText(GuestEv::link_lost, "Alice", 0, out, sizeof(out));
    CHECK(Eq(out, "Connection to Alice lost: reconnecting"));
    GuestEventText(GuestEv::story_countdown, "Alice", 10, out, sizeof(out));
    CHECK(Eq(out, "Syncing story with Alice: their save loads in 10 s"));
    GuestEventText(GuestEv::late_join, "Alice", 0, out, sizeof(out));
    CHECK(Eq(out, "You joined while Alice was playing: hold F or the pad's X to teleport to them"));
    GuestEventText(GuestEv::retry, "", 0, out, sizeof(out));
    CHECK(Eq(out, "The host retried from a checkpoint: you rejoin them"));
    GuestEventText(GuestEv::link_lost, nullptr, 0, out, sizeof(out));
    CHECK(Eq(out, "Connection to the host lost: reconnecting"));
    GuestEventText(GuestEv::none, "Alice", 0, out, sizeof(out));
    CHECK(out[0] == 0);
    LinkBackText("Alice", out, sizeof(out));
    CHECK(Eq(out, "Connection to Alice is back"));
    // the host's
    const HostEv hevs[] = {HostEv::joining, HostEv::first_save, HostEv::follow_save, HostEv::follow_next, HostEv::in_world, HostEv::connected};
    for (HostEv e : hevs) {
        HostEventText(e, "Bob", nullptr, out, sizeof(out));
        CHECK(out[0] && !HasDigit(out));
    }
    HostEventText(HostEv::joining, "Bob", nullptr, out, sizeof(out));
    CHECK(Eq(out, "Bob is joining: sending your save"));
    HostEventText(HostEv::send_failed, "Bob", "too big", out, sizeof(out));
    CHECK(Eq(out, "Your save could not be sent to Bob: too big"));
    HostEventText(HostEv::in_world, "", nullptr, out, sizeof(out));
    CHECK(Eq(out, "Your partner is in your world"));
    // both
    VersionText("v0.51.0", "v0.50.0", out, sizeof(out));
    CHECK(Eq(out, "Game versions differ: v0.51.0 vs v0.50.0. Update both games."));
    SessionOffText("stopped: a fault in the save hook", out, sizeof(out));
    CHECK(Eq(out, "Co-op save session stopped: a fault in the save hook"));
    SessionOffText("this game build differs (session byte check failed)", out, sizeof(out));
    CHECK(Eq(out, "Co-op save session off: this game build differs (session byte check failed)"));
    SessionOffText("", out, sizeof(out));
    CHECK(out[0] == 0);
    // the cutscene
    CutEventText("Alice", true, false, 60, out, sizeof(out));
    CHECK(Eq(out, "Alice is in a cutscene: you wait until it ends (at most 60 s)"));
    CutEventText("Alice", true, false, 0, out, sizeof(out));
    CHECK(Eq(out, "Alice is in a cutscene: you wait until it ends"));
    CutEventText("Alice", false, true, 60, out, sizeof(out));
    CHECK(Eq(out, "Alice is in a cutscene: you keep playing"));
    CutEventText("", false, false, 60, out, sizeof(out));
    CHECK(Eq(out, "Your partner is in a cutscene"));
    CutEndText("Alice", out, sizeof(out));
    CHECK(Eq(out, "Alice's cutscene is over: you go on"));
    // round 18 (B1): the dead-copy escape's lines
    CutDeadText("Alice", false, out, sizeof(out));
    CHECK(Eq(out, "Your copy of Alice's cutscene could not play here: you wait until it ends"));
    CutDeadText("", true, out, sizeof(out));
    CHECK(Eq(out, "Your copy of the host's cutscene could not play here: you went back to the title and joined again"));
}

void SceneStableTexts() {
    namespace R = st::scenerules;
    char out[200];
    // the regroup offer's info-log line: no seconds
    R::RegroupText("Alice", 2100, -1, out, sizeof(out));
    CHECK(Eq(out, "Alice fainted and woke up 2.1 km away: hold F or the pad's X to join them"));
    R::RegroupText("Alice", 3000, -1, out, sizeof(out), true);
    CHECK(Eq(out, "Alice died and was repatriated 3.0 km away: hold F or the pad's X to join them"));
    R::RegroupText("Alice", 2100, 51200, out, sizeof(out));  // the banner's keeps them
    CHECK(Eq(out, "Alice fainted and woke up 2.1 km away: hold F or the pad's X to join them (52 s)"));
    // the section countdown without its seconds; other section texts as the banner's
    R::SectionHoldOut o;
    o.text = R::SecText::countdown;
    o.left_ms = 6500;
    R::SectionEventText("Alice", o, out, sizeof(out));
    CHECK(Eq(out, "Alice is back in the open world: you go on shortly"));
    o.text = R::SecText::moment;
    o.moment = R::kMomBoss;
    char banner[200];
    R::SectionEventText("Alice", o, out, sizeof(out));
    R::SectionText("Alice", o, banner, sizeof(banner));
    CHECK(Eq(out, banner) && Eq(out, "Alice is in a boss battle"));
}

void Health() {
    HealthSteps h;
    CHECK(h.Step(-1) == -1);
    CHECK(h.Step(100) == -1);  // the baseline
    CHECK(h.Step(90) == -1);
    CHECK(h.Step(76) == -1);
    CHECK(h.Step(75) == 75);
    CHECK(h.Step(74) == -1);   // never twice
    CHECK(h.Step(80) == -1);   // a rise posts nothing
    CHECK(h.Step(70) == -1);   // back under 75: posted already
    CHECK(h.Step(30) == 50);   // a fall past one step
    CHECK(h.Step(5) == 25);
    CHECK(h.Step(1) == -1);
    CHECK(h.Step(0) == 0);     // defeated
    CHECK(h.Step(0) == -1);
    // joined mid-fight: the first value is the baseline
    h.Reset();
    CHECK(h.Step(60) == -1);
    CHECK(h.Step(51) == -1);
    CHECK(h.Step(50) == 50);
    // a big fall at once posts the lowest step only
    h.Reset();
    CHECK(h.Step(100) == -1);
    CHECK(h.Step(10) == 25);
    CHECK(h.Step(9) == -1);
    // a first reading of 0 says nothing (no fight seen)
    h.Reset();
    CHECK(h.Step(0) == -1);
    char out[160];
    HealthStepText("Alice", "Cliff", 75, out, sizeof(out));
    CHECK(Eq(out, "Alice's Cliff: 75% health left"));
    HealthStepText("Alice", "Cliff", 0, out, sizeof(out));
    CHECK(Eq(out, "Alice's Cliff: defeated"));
    HealthStepText("", nullptr, 25, out, sizeof(out));
    CHECK(Eq(out, "Host's boss: 25% health left"));
}

void Hold() {
    HoldAccept h;
    CHECK(!h.Step(false, true, 0, 800));
    CHECK(!h.Step(true, true, 100, 800));
    CHECK(!h.Step(true, true, 800, 800));
    CHECK(h.Step(true, true, 900, 800));    // held 800 ms
    CHECK(!h.Step(true, true, 950, 800));   // a new count after an accept
    // a release starts again
    h.Reset();
    CHECK(!h.Step(true, true, 0, 800));
    CHECK(!h.Step(false, true, 500, 800));
    CHECK(!h.Step(true, true, 600, 800));
    CHECK(!h.Step(true, true, 1300, 800));
    CHECK(h.Step(true, true, 1400, 800));
    // a moment it may not be taken (a cutscene, a load) starts again too
    h.Reset();
    CHECK(!h.Step(true, true, 0, 800));
    CHECK(!h.Step(true, false, 700, 800));
    CHECK(!h.Step(true, true, 900, 800));
    CHECK(h.Step(true, true, 1700, 800));
}

void Prompt() {
    PromptLine p;
    CHECK(PromptPost(p, 7, 1e9, 1000));             // the first opening
    CHECK(!PromptPost(p, 7, 2500, 5000));           // re-opened 2.5 s after it closed: nothing
    CHECK(!PromptPost(p, 7, 40000, 50000));         // away 40 s but posted 49 s ago: nothing
    CHECK(!PromptPost(p, 7, 20000, 70000));         // 69 s after the post but away only 20 s: nothing
    CHECK(PromptPost(p, 7, 31000, 72000));          // a new approach (away > 30 s, > 60 s since the post)
    CHECK(PromptPost(p, 9, 100, 72100));            // another vehicle / partner: at once
    CHECK(PromptPost(p, 7, 100, 72200));            // and back: the key changed
    CHECK(!PromptPost(p, 7, 100, 72300));
}
}  // namespace

int main() {
    ChannelBasics();
    ChannelFlapAndRepost();
    ChannelReplace();
    ChannelManyKeys();
    Keys();
    StableTexts();
    SceneStableTexts();
    Health();
    Hold();
    Prompt();
    std::printf("notice_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
