// Round 40 (native UI): the pure part of native_ui.cpp (native/mod/native_ui_rules.hpp): the items, the format argument and
// ring layout, the UTF-8 to UTF-16 text, the line key, the limiter (duplicates, burst, gap) and the queue's staleness.
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "native_ui_rules.hpp"

using namespace st::nativeui::rules;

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

bool Same(const char16_t* a, const char16_t* b) {
    for (;; ++a, ++b) {
        if (*a != *b) return false;
        if (!*a) return true;
    }
}
std::size_t Len(const char16_t* a) {
    std::size_t n = 0;
    while (a[n]) ++n;
    return n;
}

void TestItems() {
    CHECK(FindItem(0x3F549218) && std::strcmp(FindItem(0x3F549218)->text, "{0}") == 0);
    CHECK(FindItem(kItemOrderUndertaken) && FindItem(kItemOrderCompleted) && FindItem(kItemDelivered) && FindItem(kItemCompleted) &&
          FindItem(kItemConnection));
    CHECK(!FindItem(0) && !FindItem(0x12345678));
    static_assert(kItemCount == 6 && kItems[0].hash == kItemText, "the items");
    for (const Item& i : kItems) CHECK(std::strstr(i.text, "{0}") != nullptr);  // every item takes the one string argument
    // the layouts verified in Ghidra (0x142DDF06B, 0x1430929F0, 0x143084D10)
    static_assert(kFmtArgSize == 0x18 && kFmtArgType == 8 && kFmtArgStr == 0x10 && kArgString == 6 && kArgNone == 0 && kArgInt == 2, "FmtArg");
    static_assert(kRingCount == 0xFC8 && kLock == 0xFD0 && kRingEntrySize == 0x28 && kRingEntries == 100, "the ring");
    static_assert(kRingEntryFlags == 0x20 && kRingEntryShowMask == 0x24 && kSuppressMask == 0xFD8 && kSuppressReason == 0xFE0 &&
                      kItemShowBytes == 0x38,
                  "the entry flags and the HUD's suppression");
    // the show mask (bit 0 always) and the suppression reason (the run's "{0}" item: 0x8001; "Entering power grid": 0xE021)
    const std::uint8_t text_bytes[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    const std::uint8_t grid_bytes[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1};
    CHECK(ShowMaskOf(text_bytes) == 0x8001 && ShowMaskOf(grid_bytes) == 0xE021);
    const std::uint8_t none[16] = {};
    CHECK(ShowMaskOf(none) == 1);
    CHECK(MayShowNow(0x8001, 0) && !MayShowNow(0x8001, 1) && MayShowNow(0x8001, 15) && !MayShowNow(0x8001, 5));
    CHECK(MayShowNow(0xE021, 5) && MayShowNow(0xE021, 13) && !MayShowNow(0xE021, 1) && !MayShowNow(0xFFFF, 16));
    CHECK(RingSlot(0) == 0 && RingSlot(1) == 0 && RingSlot(2) == 1 && RingSlot(100) == 99 && RingSlot(101) == 0 && RingSlot(250) == 49);
}

void TestText() {
    char16_t b[200];
    CHECK(ToUtf16("Hello", b, 200) == 5 && Same(b, u"Hello"));
    CHECK(ToUtf16(nullptr, b, 200) == 0 && b[0] == 0);
    CHECK(ToUtf16("", b, 200) == 0 && b[0] == 0);
    CHECK(ToUtf16("   ", b, 200) == 0 && b[0] == 0);
    CHECK(ToUtf16(nullptr, nullptr, 0) == 0);
    // spaces and controls collapse and trim; braces never reach the game
    CHECK(ToUtf16("  a\t\tb \r\n c  ", b, 200) == 5 && Same(b, u"a b c"));
    CHECK(ToUtf16("{0} x {1}", b, 200) && Same(b, u"(0) x (1)"));
    // UTF-8: 2, 3 and 4 byte sequences (the last a surrogate pair)
    CHECK(ToUtf16("caf\xC3\xA9", b, 200) == 4 && Same(b, u"café"));
    CHECK(ToUtf16("\xE2\x82\xAC 5", b, 200) == 3 && Same(b, u"€ 5"));
    CHECK(ToUtf16("\xF0\x9F\x98\x80", b, 200) == 2 && b[0] == 0xD83D && b[1] == 0xDE00);
    // invalid bytes: U+FFFD, the next byte read again
    CHECK(ToUtf16("a\xFF" "b", b, 200) == 3 && b[1] == 0xFFFD && b[2] == u'b');
    CHECK(ToUtf16("a\xC3" "b", b, 200) == 3 && b[1] == 0xFFFD && b[2] == u'b');
    CHECK(ToUtf16("\xC0\xAF", b, 200) >= 1 && b[0] == 0xFFFD);  // overlong
    CHECK(ToUtf16("\xED\xA0\x80", b, 200) >= 1 && b[0] == 0xFFFD);  // an encoded surrogate
    CHECK(ToUtf16("x\xC2\x85y", b, 200) == 3 && Same(b, u"x y"));  // C1 control (NEL) is a space
    // the length: the cap and max_units, "..." at the end, never a split pair
    char longs[400];
    std::memset(longs, 'a', sizeof(longs) - 1);
    longs[sizeof(longs) - 1] = 0;
    CHECK(ToUtf16(longs, b, 200) == kMaxUnits && b[kMaxUnits - 1] == u'.' && b[kMaxUnits - 3] == u'.' && b[kMaxUnits - 4] == u'a');
    CHECK(ToUtf16(longs, b, 10) == 9 && Same(b, u"aaaaaa..."));
    CHECK(ToUtf16("abcdefghij", b, 200, 10) == 10 && Same(b, u"abcdefghij"));
    CHECK(ToUtf16("abcdefghijk", b, 200, 10) == 10 && Same(b, u"abcdefg..."));
    CHECK(ToUtf16("abcde fghijk", b, 200, 9) == 8 && Same(b, u"abcde..."));  // no space before the dots
    CHECK(ToUtf16("abcdef\xF0\x9F\x98\x80" "xyz", b, 200, 10) == 9 && Same(b, u"abcdef..."));  // the pair is not split
    CHECK(ToUtf16("abcdefg\xF0\x9F\x98\x80", b, 200, 9) == 9 && b[7] == 0xD83D && b[8] == 0xDE00);  // fits exactly
    CHECK(ToUtf16("abcdefg\xF0\x9F\x98\x80", b, 200, 8) == 8 && Same(b, u"abcde..."));
    CHECK(ToUtf16("abc", b, 5) == 3 && ToUtf16("abc", b, 4) == 0);  // too small for a line
    CHECK(Len(b) == 0);
    char a[32];
    const char16_t t[] = u"Order é x";
    CHECK(ToAsciiLog(t, 9, a, sizeof(a)) == 9 && std::strcmp(a, "Order ? x") == 0);
    CHECK(ToAsciiLog(t, 9, a, 4) == 3 && std::strcmp(a, "Ord") == 0);
    CHECK(ToAsciiLog(nullptr, 3, a, sizeof(a)) == 0 && a[0] == 0);
}

void TestKey() {
    CHECK(KeyOf(kItemText, "a") == KeyOf(kItemText, "a"));
    CHECK(KeyOf(kItemText, "a") != KeyOf(kItemText, "b"));
    CHECK(KeyOf(kItemText, "a") != KeyOf(kItemCompleted, "a"));
    CHECK(KeyOf(kItemText, nullptr) == KeyOf(kItemText, ""));
}

void TestLimiter() {
    const Limits lim{};
    CHECK(lim.dedup_ms == 10000 && lim.burst == 3 && lim.window_ms == 2000 && lim.gap_ms == 300 && lim.stale_ms == 15000);
    static Limiter l;
    const std::uint64_t a = KeyOf(kItemText, "a"), b = KeyOf(kItemText, "b"), c = KeyOf(kItemText, "c"), d = KeyOf(kItemText, "d");
    CHECK(l.Check(a, 0, lim) == Verdict::post);
    l.Note(a, 0);
    CHECK(l.Check(a, 100, lim) == Verdict::duplicate);   // the same line
    CHECK(l.Check(b, 100, lim) == Verdict::wait);        // the gap
    CHECK(l.Check(b, 300, lim) == Verdict::post);
    l.Note(b, 300);
    CHECK(l.Check(c, 600, lim) == Verdict::post);
    l.Note(c, 600);
    CHECK(l.Check(d, 1000, lim) == Verdict::wait);       // 3 lines in the 2 s window
    CHECK(l.Check(d, 1999, lim) == Verdict::wait);
    CHECK(l.Check(d, 2000, lim) == Verdict::post);       // the first left the window
    CHECK(l.Check(a, 9999, lim) == Verdict::duplicate);
    CHECK(l.Check(a, 10000, lim) == Verdict::post);      // dedup_ms later: again
    l.Note(a, 10000);
    CHECK(l.Check(a, 19999, lim) == Verdict::duplicate);  // the time refreshed on the repost
    CHECK(std::strcmp(VerdictName(Verdict::duplicate), "duplicate") == 0 && std::strcmp(VerdictName(Verdict::wait), "wait") == 0);
    // many lines: the recent keys and post times wrap without growing
    static Limiter m;
    for (int i = 0; i < 100; ++i) {
        const std::uint64_t k = KeyOf(kItemText, "") + static_cast<std::uint64_t>(i);
        CHECK(m.Check(k, 1000.0 * i, lim) == Verdict::post);
        m.Note(k, 1000.0 * i);
    }
    CHECK(m.key_n == Limiter::kRecent && m.post_n == Limiter::kPosts);
    CHECK(m.Check(KeyOf(kItemText, "") + 99, 99000 + 500, lim) == Verdict::duplicate);
    // burst 1, no gap: one a window
    Limits one{};
    one.burst = 1;
    one.gap_ms = 0;
    static Limiter o;
    o.Note(a, 0);
    CHECK(o.Check(b, 1999, one) == Verdict::wait && o.Check(b, 2000, one) == Verdict::post);
    // staleness
    CHECK(!Stale(0, 15000, lim) && Stale(0, 15001, lim));
}

}  // namespace

// round 50 (r14): the shared per-source limit (one line per source per 10 s, any text)
void TestSourceLimiter() {
    SourceLimiter s;
    CHECK(s.Allow("ride-cargo", 1000));
    CHECK(!s.Allow("ride-cargo", 1001));        // the same source at once: refused
    CHECK(!s.Allow("ride-cargo", 10999));       // within 10 s
    CHECK(s.Allow("odra", 1002));               // another source: its own limit
    CHECK(s.Allow("ride-cargo", 11000));        // 10 s later: allowed again
    CHECK(!s.Allow("ride-cargo", 11500));
    CHECK(s.Allow("ride-cargo", 500));          // a clock that went back (a new session clock): allowed, noted
    CHECK(!s.Allow("ride-cargo", 600));
    SourceLimiter f;                            // full: the oldest source is forgotten, never a refusal of a new one
    char name[8] = "src00";
    for (int i = 0; i < SourceLimiter::kSources + 4; ++i) {
        name[3] = static_cast<char>('0' + i / 10), name[4] = static_cast<char>('0' + i % 10);
        CHECK(f.Allow(name, 100));
    }
    CHECK(!f.Allow("src19", 200));              // still remembered
    CHECK(f.Allow(nullptr, 300) && !f.Allow("", 400));  // null and empty name are the same source
}

int main() {
    TestItems();
    TestText();
    TestKey();
    TestLimiter();
    TestSourceLimiter();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
