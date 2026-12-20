// Round 39 (M5 G48): the subtitle relay's pure part (native/mod/sub_rules.hpp): the SUB1 codec (strict), the text cut, the
// guest's decision, the host's relay rule and rate, the duplicate book, the fake text slot pick, the lines on her screen and the
// host's sent keys. No game.
#include <cstdio>
#include <cstring>

#include "sub_rules.hpp"

using namespace st::subrules;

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

ShowMsg Sample() {
    ShowMsg m;
    m.seq = 0x1234;
    m.line_no = 77;
    m.kind = 1;
    m.ctx = kCtxRadio;
    m.mode = kModeDefault;
    m.p5 = 0x40A00000u;  // 5.0f
    m.p6 = 0;
    for (int i = 0; i < 16; ++i) m.key[i] = static_cast<std::uint8_t>(0xA0 + i), m.text_guid[i] = static_cast<std::uint8_t>(i), m.speaker_guid[i] = static_cast<std::uint8_t>(0x30 + i);
    const char* t = "Sam, you have to get moving.";
    m.text_len = static_cast<std::uint16_t>(std::strlen(t));
    std::memcpy(m.text, t, m.text_len);
    const std::uint8_t wide[] = {'D', 'H', 1, 0x42, 0x30};  // a character beyond a byte: 0x01 + U+3042 lo, hi
    m.speaker_len = sizeof(wide);
    std::memcpy(m.speaker, wide, sizeof(wide));
    return m;
}

void TestShowRoundTrip() {
    const ShowMsg m = Sample();
    std::uint8_t b[kMaxSize];
    const std::size_t n = EncodeShow(m, b, sizeof(b));
    CHECK(n == kShowHead + m.text_len + m.speaker_len);
    CHECK(TypeOf(b, n) == kTypeShow);
    ShowMsg d;
    CHECK(DecodeShow(b, n, d));
    CHECK(d.seq == 0x1234 && d.line_no == 77 && d.kind == 1 && d.ctx == kCtxRadio && d.mode == 0 && d.p5 == 0x40A00000u && d.p6 == 0);
    CHECK(std::memcmp(d.key, m.key, 16) == 0 && std::memcmp(d.text_guid, m.text_guid, 16) == 0 && std::memcmp(d.speaker_guid, m.speaker_guid, 16) == 0);
    CHECK(d.text_len == m.text_len && std::memcmp(d.text, m.text, m.text_len) == 0);
    CHECK(d.speaker_len == m.speaker_len && std::memcmp(d.speaker, m.speaker, m.speaker_len) == 0);
    // the largest one fits the link's queue bound
    ShowMsg big = m;
    big.text_len = kMaxText;
    big.speaker_len = kMaxSpeaker;
    CHECK(EncodeShow(big, b, sizeof(b)) == kMaxSize);
    CHECK(DecodeShow(b, kMaxSize, d) && d.text_len == kMaxText && d.speaker_len == kMaxSpeaker);
    static_assert(kMaxSize == 460, "SUB1's largest message");
    // no text, no speaker: the header alone
    ShowMsg empty;
    CHECK(EncodeShow(empty, b, sizeof(b)) == kShowHead);
    CHECK(DecodeShow(b, kShowHead, d) && d.text_len == 0);
}

void TestShowStrict() {
    const ShowMsg m = Sample();
    std::uint8_t b[kMaxSize + 8];
    const std::size_t n = EncodeShow(m, b, sizeof(b));
    ShowMsg d;
    CHECK(!DecodeShow(b, n - 1, d));  // short
    CHECK(!DecodeShow(b, n + 1, d));  // trailing byte
    CHECK(!DecodeShow(nullptr, n, d));
    std::uint8_t c[kMaxSize + 8];
    auto mutate = [&](std::size_t at, std::uint8_t v) {
        std::memcpy(c, b, n);
        c[at] = v;
        return DecodeShow(c, n, d);
    };
    CHECK(!mutate(0, 'X'));          // magic
    CHECK(!mutate(4, 2));            // version
    CHECK(!mutate(5, kTypeRemove));  // type
    CHECK(!mutate(12, 4));           // kind > 3
    CHECK(!mutate(13, 0x80));        // unknown ctx bit
    CHECK(!mutate(13, kCtxHostHeld));
    CHECK(!mutate(15, 1));           // pad
    CHECK(!mutate(75, 1));           // pad
    CHECK(!mutate(72, static_cast<std::uint8_t>(m.text_len + 1)));  // text length off by one: the size no longer matches
    CHECK(mutate(14, kModeNever));   // the mode is data
    // the encoder refuses what the decoder would
    ShowMsg bad = m;
    bad.text_len = kMaxText + 1;
    CHECK(EncodeShow(bad, b, sizeof(b)) == 0);
    bad = m;
    bad.kind = 9;
    CHECK(EncodeShow(bad, b, sizeof(b)) == 0);
    bad = m;
    bad.ctx = 0x40;
    CHECK(EncodeShow(bad, b, sizeof(b)) == 0);
    CHECK(EncodeShow(m, b, n - 1) == 0);  // no room
    // a SUB1 of another type, or not SUB1
    CHECK(TypeOf(reinterpret_cast<const std::uint8_t*>("ORD1xxxxxxxxxxxx"), 16) == 0);
}

void TestRemove() {
    RemoveMsg r;
    r.seq = 9;
    r.line_no = 78;
    for (int i = 0; i < 16; ++i) r.key[i] = static_cast<std::uint8_t>(0xA0 + i);
    std::uint8_t b[64];
    const std::size_t n = EncodeRemove(r, b, sizeof(b));
    CHECK(n == kRemoveSize);
    CHECK(TypeOf(b, n) == kTypeRemove);
    RemoveMsg d;
    CHECK(DecodeRemove(b, n, d) && d.seq == 9 && d.line_no == 78 && std::memcmp(d.key, r.key, 16) == 0);
    CHECK(!DecodeRemove(b, n - 1, d) && !DecodeRemove(b, n + 1, d));
    ShowMsg s;
    CHECK(!DecodeShow(b, n, s));  // a remove is not a show
    b[5] = kTypeShow;
    CHECK(!DecodeRemove(b, n, d));
    CHECK(EncodeRemove(r, b, kRemoveSize - 1) == 0);
}

void TestCutText() {
    const std::uint8_t a[] = {'a', 'b', 1, 0x42, 0x30, 'c'};
    CHECK(CutText(a, sizeof(a), 100) == 6);
    CHECK(CutText(a, sizeof(a), 4) == 2);  // never inside the 0x01 triple
    CHECK(CutText(a, sizeof(a), 5) == 5);
    const std::uint8_t u[] = {'x', 0xE3, 0x81, 0x82, 'y'};  // UTF-8 kept whole
    CHECK(CutText(u, sizeof(u), 3) == 1);
    CHECK(CutText(u, sizeof(u), 4) == 4);
    const std::uint8_t z[] = {'a', 0, 'b'};
    CHECK(CutText(z, sizeof(z), 10) == 1);  // a 0 byte ends it
    const std::uint8_t t[] = {'a', 1, 0x42};  // a truncated triple at the end
    CHECK(CutText(t, sizeof(t), 10) == 1);
    CHECK(CutText(nullptr, 5, 5) == 0);
}

void TestDecide() {
    ShowIn in;
    in.text_len = 10;
    in.host_kind = 1;
    in.ui = true;
    CHECK(Decide(in) == Why::shown);
    ShowIn t = in;
    t.text_len = 0;
    CHECK(Decide(t) == Why::empty);
    t = in, t.mode = kModeNever;
    CHECK(Decide(t) == Why::never);
    t = in, t.mode = kModeAlways;
    CHECK(Decide(t) == Why::shown);
    t = in, t.her_kind = 1;
    CHECK(Decide(t) == Why::her_cut);
    t = in, t.dup = true;
    CHECK(Decide(t) == Why::dup);
    t = in, t.host_kind = 0;
    CHECK(Decide(t) == Why::field);
    t.radio = true;
    CHECK(Decide(t) == Why::shown);  // the host's radio call
    t.radio = false, t.held = true;
    CHECK(Decide(t) == Why::shown);  // she is held behind him
    t = in, t.loading = true;
    CHECK(Decide(t) == Why::loading);
    t = in, t.ui = false;
    CHECK(Decide(t) == Why::no_ui);
    t = in, t.slot = false;
    CHECK(Decide(t) == Why::pool_busy);
    t = in, t.host_kind = 3;
    CHECK(Decide(t) == Why::shown);  // a movie
    // her own cutscene wins over everything but an empty / never text
    t = in, t.her_kind = 2, t.held = true, t.radio = true;
    CHECK(Decide(t) == Why::her_cut);
    for (int w = 0; w <= static_cast<int>(Why::pool_busy); ++w) CHECK(std::strcmp(WhyText(static_cast<Why>(w)), "?") != 0);
}

// Round 19 (B3, sub_stall_show): a stalled rootless cutscene state of hers no longer refuses the host's lines (the r19 tester's
// black: 14 of 14 lines refused "her own game is in a cutscene" while her game drew nothing).
void TestStallShow() {
    ShowIn in;
    in.text_len = 10;
    in.host_kind = 1;
    in.ui = true;
    in.her_kind = 1;
    in.her_live = false;
    CHECK(Decide(in) == Why::shown);  // a host cutscene line over her stalled state
    ShowIn t = in;
    t.host_kind = 3;
    CHECK(Decide(t) == Why::shown);  // a host movie line
    t = in, t.host_kind = 0;
    CHECK(Decide(t) == Why::field);  // a host field line still needs her held
    t.held = true;
    CHECK(Decide(t) == Why::shown);
    t = in, t.her_live = true;
    CHECK(Decide(t) == Why::her_cut);  // unchanged when something of hers plays
    t = in, t.loading = true;
    CHECK(Decide(t) == Why::loading);  // loading still refuses
    t = in, t.dup = true;
    CHECK(Decide(t) == Why::dup);
    t = in, t.mode = kModeNever;
    CHECK(Decide(t) == Why::never);
    t = in, t.her_kind = 0;
    CHECK(Decide(t) == Why::shown);  // her_live means nothing without a cutscene state
    ShowIn d;  // the default stays the v1.0.14 rule
    d.text_len = 10, d.host_kind = 1, d.ui = true, d.her_kind = 1;
    CHECK(d.her_live);
    CHECK(Decide(d) == Why::her_cut);

    // HerLive: the stall itself (rootless 4 s, unbound, unlinked, no line of hers, no copy streaming) -> not live
    LiveIn s;
    s.kind = 1;
    s.now = 100000;
    s.rootless_since = 96000;
    CHECK(!HerLive(s));
    CHECK(HerLiveWhy(s) == Live::stalled);
    LiveIn l = s;
    l.rule_on = false;
    CHECK(HerLive(l) && HerLiveWhy(l) == Live::off);  // sub_stall_show=0: v1.0.14
    l = s, l.kind = 0;
    CHECK(HerLive(l) && HerLiveWhy(l) == Live::none);
    l = s, l.kind = 2;
    CHECK(HerLive(l) && HerLiveWhy(l) == Live::ingame);  // K17: an in-game cutscene with no root, silent > 4 s
    l = s, l.kind = 3;
    CHECK(HerLive(l) && HerLiveWhy(l) == Live::movie);
    l = s, l.root = true;
    CHECK(HerLive(l) && HerLiveWhy(l) == Live::root);
    l = s, l.bound = true;
    CHECK(HerLive(l) && HerLiveWhy(l) == Live::bound);
    // review fix (r19): linked alone is not live: the presence stays linked as long as both kinds are non-zero (the tester's real
    // stall with cut_follow=1: linked through the whole black). Live only while the rootless state is under 8 s.
    l = s, l.linked = true;  // rootless 4 s, linked
    CHECK(HerLive(l) && HerLiveWhy(l) == Live::linked);
    l.now = s.rootless_since + kLinkedLiveMs - 1;
    CHECK(HerLive(l));
    l.now = s.rootless_since + kLinkedLiveMs;
    CHECK(!HerLive(l) && HerLiveWhy(l) == Live::stalled);
    l.now = s.rootless_since + 150000;  // 150 s linked and rootless: stalled
    CHECK(!HerLive(l));
    l.rootless_since = -1;  // unknown age (never while linked now: the Tick stamps it whatever the presence says)
    CHECK(HerLive(l) && HerLiveWhy(l) == Live::rootless_young);
    l = s, l.own_ms = 97000;
    CHECK(HerLive(l) && HerLiveWhy(l) == Live::own_line);  // her own line 3 s ago
    l = s, l.own_ms = 95999;
    CHECK(!HerLive(l));  // 4.001 s ago: no longer
    l = s, l.own_ms = 96001;
    CHECK(HerLive(l));
    l = s, l.copy_ms = 95000;
    CHECK(HerLive(l) && HerLiveWhy(l) == Live::copy_streams);  // her copy started 5 s ago (streaming in)
    l = s, l.copy_ms = 94000;
    CHECK(!HerLive(l));  // 6 s: no longer
    l = s, l.rootless_since = 98000;
    CHECK(HerLive(l) && HerLiveWhy(l) == Live::rootless_young);  // K17: rootless 2 s (the gap between two of her networks)
    l = s, l.rootless_since = 97000;
    CHECK(!HerLive(l));  // exactly 3 s: stalled
    l = s, l.rootless_since = 97001;
    CHECK(HerLive(l));
    l = s, l.rootless_since = -1;
    CHECK(HerLive(l));  // unknown age: live (never show over something unknown)
    // the tester's timeline (host cut #2): her stall from 816.53 s, her own subtitle requests stopped at 791.5, the host's
    // first line in the black at ~820 s: shown from 819.53 on
    LiveIn tt;
    tt.kind = 1;
    tt.own_ms = 791500;
    tt.copy_ms = 686470;
    tt.rootless_since = 816530;
    tt.now = 819000;
    CHECK(HerLive(tt));
    tt.now = 820000;
    CHECK(!HerLive(tt));
    // ... and as it really was (her copy linked at 686.484, the presence linked through the black): shown from 824.53 on
    tt.linked = true;
    tt.now = 820000;
    CHECK(HerLive(tt));
    tt.now = 824529;
    CHECK(HerLive(tt));
    tt.now = 824530;
    CHECK(!HerLive(tt));
    tt.now = 900000;  // rx 30-43 in the 816-948 s black: shown
    CHECK(!HerLive(tt));
    for (int w = 0; w <= static_cast<int>(Live::stalled); ++w) CHECK(std::strcmp(LiveText(static_cast<Live>(w)), "?") != 0);
}

// Round 18 (B3b): the log's text as UTF-8 (the r18 tester's Russian lines were mojibake through a byte-per-character decoder).
void TestLogText() {
    const auto b = [](const char* s) { return reinterpret_cast<const std::uint8_t*>(s); };
    const char* cyr = "\xD0\x9C\xD1\x8B \xD0\xBF\xD0\xBE\xD1\x81";        // Cyrillic
    const char* kana = "\xE3\x82\xB5\xE3\x83\xA0\xE3\x81\xA7\xE3\x81\x99";  // Kana
    const std::size_t nc = std::strlen(cyr), nk = std::strlen(kana);
    const std::uint8_t old_form[] = {'A', 1, 0x42, 0x30};  // the 0x01 lo hi form: U+3042
    char out[64];
    CHECK(TextForLog(b(cyr), nc, out, sizeof(out)) == nc && std::strcmp(out, cyr) == 0);
    CHECK(TextForLog(b("a\nb|c\r"), 6, out, sizeof(out)) == 6 && std::strcmp(out, "a / bc") == 0);
    CHECK(TextForLog(old_form, sizeof(old_form), out, sizeof(out)) == 4 && std::strcmp(out, "A\xE3\x81\x82") == 0);
    CHECK(TextForLog(b(kana), nk, out, 8) == 6 && std::strncmp(out, kana, 6) == 0 && out[6] == 0);  // never cuts a character
    const std::uint8_t latin1[] = {'c', 0xE9};  // a byte that is not UTF-8: as itself (U+00E9)
    CHECK(TextForLog(latin1, 2, out, sizeof(out)) == 3 && std::strcmp(out, "c\xC3\xA9") == 0);
    const std::uint8_t ctl[] = {'x', 7, 0, 'y'};  // a control as a space; stops at a 0 byte
    CHECK(TextForLog(ctl, 4, out, sizeof(out)) == 2 && std::strcmp(out, "x ") == 0);
    CHECK(TextForLog(nullptr, 3, out, sizeof(out)) == 0 && out[0] == 0 && TextForLog(b("a"), 1, nullptr, 4) == 0);
    unsigned n = 0;
    ForEachCodePoint(b(kana), nk, [&](std::uint32_t cp) { n += cp >= 0x3040 && cp <= 0x30FF ? 1u : 0u; });
    CHECK(n == 4);
}

void TestHostSide() {
    CHECK(HostRelays(false, 5, kModeDefault));
    CHECK(HostRelays(false, 5, kModeAlways));
    CHECK(!HostRelays(true, 5, kModeDefault));  // the partner voice dropped it on his game
    CHECK(!HostRelays(false, 0, kModeDefault));
    CHECK(!HostRelays(false, 5, kModeNever));
    RateGate g;
    int took = 0;
    for (int i = 0; i < 10; ++i) took += g.Take(1000.0 + i) ? 1 : 0;
    CHECK(took == kMaxPerSecond);
    CHECK(g.Take(2000.5));  // a new second
    SentKeys k;
    std::uint8_t a[16] = {1}, b[16] = {2};
    std::uint32_t line = 0;
    k.Add(a, 5);
    CHECK(k.Take(a, &line) && line == 5);
    CHECK(!k.Take(a, &line));  // once
    CHECK(!k.Take(b, &line));
    for (std::uint32_t i = 0; i < 40; ++i) {
        std::uint8_t x[16] = {};
        x[0] = static_cast<std::uint8_t>(i), x[1] = 0x55;
        k.Add(x, i);
    }
    std::uint8_t first[16] = {0, 0x55}, last[16] = {39, 0x55};
    CHECK(!k.Take(first, &line));  // the oldest went
    CHECK(k.Take(last, &line) && line == 39);
}

void TestSeen() {
    SeenBook s;
    std::uint8_t g[16] = {7, 7}, h[16] = {8}, zero[16] = {};
    CHECK(!s.Recent(g, 0));
    s.Add(g, 1000);
    CHECK(s.Recent(g, 1000 + kDupWindowMs - 1));
    CHECK(!s.Recent(g, 1000 + kDupWindowMs + 1));
    CHECK(!s.Recent(h, 1500));
    s.Add(zero, 1000);
    CHECK(!s.Recent(zero, 1000));  // a zero GUID never matches
    for (int i = 0; i < SeenBook::kN; ++i) s.Add(h, 2000);
    CHECK(!s.Recent(g, 2000));  // pushed out
}

void TestSlots() {
    double last[4] = {-1, -1, -1, -1};
    CHECK(PickSlot(last, 4, 0) == 0);
    last[0] = 100, last[1] = 200, last[2] = 300, last[3] = 400;
    CHECK(PickSlot(last, 4, 1000) == -1);  // all too fresh
    CHECK(PickSlot(last, 4, 100 + kSlotMinAgeMs) == 0);
    last[2] = -1;
    CHECK(PickSlot(last, 4, 500) == 2);
}

void TestOnScreen() {
    OnScreen o;
    std::uint8_t a[16] = {1}, b[16] = {2}, k[16] = {};
    std::uint32_t line = 0;
    o.Add(a, 1, 0);
    o.Add(b, 2, 1000);
    CHECK(o.Count() == 2);
    CHECK(o.Take(a, &line) && line == 1 && o.Count() == 1);
    CHECK(!o.Take(a, &line));
    CHECK(o.Expired(1000 + kShowMaxMs - 1, k, &line) < 0);
    CHECK(o.Expired(1000 + kShowMaxMs, k, &line) >= 0 && line == 2 && std::memcmp(k, b, 16) == 0);
    CHECK(o.Count() == 0);
    // the same key again refreshes, never two entries
    o.Add(a, 3, 0);
    o.Add(a, 4, 5000);
    CHECK(o.Count() == 1);
    CHECK(o.Expired(kShowMaxMs + 1, k, &line) < 0);  // refreshed at 5000
    // full: the oldest is forgotten
    OnScreen f;
    for (int i = 0; i < OnScreen::kN + 1; ++i) {
        std::uint8_t x[16] = {};
        x[0] = static_cast<std::uint8_t>(i + 1);
        f.Add(x, static_cast<std::uint32_t>(i), static_cast<double>(i));
    }
    CHECK(f.Count() == OnScreen::kN);
    std::uint8_t oldest[16] = {1};
    CHECK(!f.Take(oldest, &line));
}

void TestKindText() {
    CHECK(std::strcmp(KindText(1, 0), "cutscene") == 0);
    CHECK(std::strcmp(KindText(3, 0), "movie") == 0);
    CHECK(std::strcmp(KindText(0, kCtxRadio), "radio call") == 0);
    CHECK(std::strcmp(KindText(0, 0), "field") == 0);
    static_assert(kGsCallingRadio == 0x8000000ull, "CallingRadio is DSGameState bit 27");
}
}  // namespace

int main() {
    TestShowRoundTrip();
    TestShowStrict();
    TestRemove();
    TestCutText();
    TestDecide();
    TestStallShow();
    TestLogText();
    TestHostSide();
    TestSeen();
    TestSlots();
    TestOnScreen();
    TestKindText();
    std::printf("sub_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
