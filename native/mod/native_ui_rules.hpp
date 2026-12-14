// Round 40 (native UI, docs/coop-session.md "Native UI"): the pure part of native_ui.cpp. The game's info log (the small
// text lines at the side of the screen, their history in the cuff) takes an item hash from its localized info-log table
// and up to four format arguments; this header holds the items the mod may post, the text conversion (UTF-8 in, the
// game's UTF-16 WString out, made safe for a "{0}" argument), the line key and the limiter (no repeat of the same line
// within dedup_ms, at most `burst` lines a window, a gap between lines) and the queue's staleness rule. No game call here.
#pragma once

#include <cstddef>
#include <cstdint>

namespace st::nativeui::rules {

// ---- the info-log items (ds.exe's info log table; the hash is the item's +0x20, its localized text the item's +0x28)
constexpr std::uint32_t kItemText = 0x3F549218;            // "{0}": the game's own passthrough (its caller 0x142DDF06B)
constexpr std::uint32_t kItemOrderUndertaken = 0x2E4BD2BB; // Order undertaken: "{0}."
constexpr std::uint32_t kItemOrderCompleted = 0x3D1B214F;  // Order completed: "{0}."
constexpr std::uint32_t kItemDelivered = 0x67FE6160;       // {0} has delivered your cargo.
constexpr std::uint32_t kItemCompleted = 0x5975A4C8;       // {0} completed.
constexpr std::uint32_t kItemConnection = 0x1482BA31;      // Connection with {0} has strengthened.

struct Item {
    std::uint32_t hash;
    const char* name;  // for the log
    const char* text;  // the English text (the game shows its own, localized)
};
constexpr Item kItems[] = {
    {kItemText, "text", "{0}"},
    {kItemOrderUndertaken, "order undertaken", "Order undertaken: \"{0}.\""},
    {kItemOrderCompleted, "order completed", "Order completed: \"{0}.\""},
    {kItemDelivered, "delivered", "{0} has delivered your cargo."},
    {kItemCompleted, "completed", "{0} completed."},
    {kItemConnection, "connection", "Connection with {0} has strengthened."},
};
constexpr std::size_t kItemCount = sizeof(kItems) / sizeof(kItems[0]);

// The item the mod may post for this hash (each takes one string argument), or nullptr.
inline const Item* FindItem(std::uint32_t hash) noexcept {
    for (const Item& i : kItems)
        if (i.hash == hash) return &i;
    return nullptr;
}

// ---- the game's format argument (0x18 bytes; verified in 0x142DDF06B and in 0x1430929F0's "Not found" path)
constexpr std::size_t kFmtArgSize = 0x18;
constexpr std::size_t kFmtArgType = 0x08;  // u8: 0 none, 2 int (+0), 6 string (+0x10)
constexpr std::size_t kFmtArgStr = 0x10;   // the WString (one pointer)
constexpr std::uint8_t kArgNone = 0, kArgInt = 2, kArgString = 6;

// ---- the info log's ring (0x143084D10 on mgr + 0x28): 100 entries of 0x28, the total count after them (mgr + 0xFC8)
constexpr std::uintptr_t kRingBase = 0x28;
constexpr unsigned kRingEntries = 100;
constexpr std::uintptr_t kRingEntrySize = 0x28;
constexpr std::uintptr_t kRingCount = kRingBase + kRingEntries * kRingEntrySize;  // 0xFC8
constexpr std::uintptr_t kRingEntryHash = 0x08;  // u32 item hash; +0 the formatted WString
constexpr std::uintptr_t kLock = 0xFD0;          // the manager's SRW lock (0x1430929F0 takes it itself)
// an entry's flags (u32 at +0x20): bit 0 in use, bit 1 handed to the HUD (its display number at +0x18 from mgr + 0xFCC),
// bit 2 done (shown or flushed); +0x24 the item's 16 per-reason "may show" bits (bit 0 = no suppression)
constexpr std::uintptr_t kRingEntryFlags = 0x20, kRingEntryShowMask = 0x24;
constexpr std::uint32_t kEntryInUse = 1, kEntryHanded = 2, kEntryDone = 4;
// the HUD's suppression (0x14308EF90 each frame): mgr + 0xFD8 a reason mask (bit 1 a timed hold 0x1430917C0, 5 the
// mission flags 0x267 / 0x5087, 6 area 600, 13..15 other states), mgr + 0xFE0 the first set reason (0 none)
constexpr std::uintptr_t kSuppressMask = 0xFD8, kSuppressReason = 0xFE0;
constexpr std::uintptr_t kItemShowBytes = 0x38;  // an info-log table item's 16 "may show under reason n" bytes (0x1430929F0)

// The item's show mask as 0x1430929F0 builds it for the entry (+0x24): bit n from byte n, bit 0 always set.
inline std::uint32_t ShowMaskOf(const std::uint8_t (&bytes)[16]) noexcept {
    std::uint32_t m = 0;
    for (int i = 0; i < 16; ++i)
        if (bytes[i]) m |= 1u << i;
    return m | 1u;
}
// Whether the HUD shows an item with this mask now (its suppression reason: 0 none, 1..15 the first set reason bit). A line
// that may not show now waits in the mod's queue (the HUD would hold it and its show time would run out meanwhile).
inline bool MayShowNow(std::uint32_t show_mask, std::uint32_t reason) noexcept {
    if (reason == 0) return true;
    if (reason > 15) return false;
    return ((show_mask >> reason) & 1u) != 0;
}
static_assert(kRingCount == 0xFC8, "the ring count follows the 100 entries");

// The ring slot the newest entry went to, for a total count after the push (the game moves an entry back only when an older
// one shows longer; the mod's entries use the item's own time, so the newest is normally at count - 1).
inline unsigned RingSlot(std::uint32_t count_after) noexcept { return count_after ? (count_after - 1) % kRingEntries : 0; }

// ---- the text
constexpr std::size_t kMaxUnits = 120;  // UTF-16 units of one line (the info log is a narrow column)

// UTF-8 to the UTF-16 a "{0}" argument takes. Control characters become spaces, '{' / '}' become '(' / ')' (the argument
// never reaches a format string, but a brace is never needed), runs of spaces collapse, leading / trailing spaces go,
// invalid bytes become U+FFFD, and a line longer than max_units ends in "..." without splitting a surrogate pair.
// `out` has room for cap units including the terminating 0. Returns the units written (0: nothing to show).
inline std::size_t ToUtf16(const char* s, char16_t* out, std::size_t cap, std::size_t max_units = kMaxUnits) noexcept {
    if (!out || cap == 0) return 0;
    out[0] = 0;
    if (!s) return 0;
    std::size_t limit = cap - 1;
    if (max_units < limit) limit = max_units;
    if (limit < 4) return 0;
    std::size_t n = 0;
    bool truncated = false;
    bool space = false;  // a space is pending (written before the next visible character)
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
    while (*p) {
        std::uint32_t cp = 0xFFFD;
        const unsigned char c = *p;
        int len = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0) {
            len = 2;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            len = 3;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            len = 4;
            cp = c & 0x07;
        } else {
            len = 0;  // a stray continuation or 0xF8..0xFF
        }
        if (len == 0) {
            cp = 0xFFFD;
            ++p;
        } else if (len == 1) {
            ++p;
        } else {
            bool ok = true;
            for (int i = 1; i < len; ++i) {
                if ((p[i] & 0xC0) != 0x80) {
                    ok = false;
                    break;
                }
                cp = (cp << 6) | (p[i] & 0x3F);
            }
            const bool overlong = (len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000);
            if (!ok || overlong || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
                cp = 0xFFFD;
                ++p;  // resync on the next byte
            } else {
                p += len;
            }
        }
        if (cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp < 0xA0) || cp == ' ' || cp == 0x2028 || cp == 0x2029) {
            if (n > 0) space = true;
            continue;
        }
        if (cp == '{') cp = '(';
        if (cp == '}') cp = ')';
        const std::size_t need = (space ? 1u : 0u) + (cp >= 0x10000 ? 2u : 1u);
        if (n + need > limit) {
            truncated = true;
            break;
        }
        if (space) out[n++] = u' ';
        space = false;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out[n++] = static_cast<char16_t>(0xD800 + (cp >> 10));
            out[n++] = static_cast<char16_t>(0xDC00 + (cp & 0x3FF));
        } else {
            out[n++] = static_cast<char16_t>(cp);
        }
    }
    if (truncated) {
        while (n > limit - 3) {
            --n;
            if (n > 0 && out[n] >= 0xDC00 && out[n] <= 0xDFFF && out[n - 1] >= 0xD800 && out[n - 1] <= 0xDBFF) --n;
        }
        while (n > 0 && out[n - 1] == u' ') --n;
        out[n++] = u'.';
        out[n++] = u'.';
        out[n++] = u'.';
    }
    out[n] = 0;
    return n;
}

// UTF-16 back to printable ASCII for the log ('?' for anything else), cap includes the 0.
inline std::size_t ToAsciiLog(const char16_t* s, std::size_t units, char* out, std::size_t cap) noexcept {
    if (!out || cap == 0) return 0;
    std::size_t n = 0;
    for (std::size_t i = 0; s && i < units && n + 1 < cap; ++i) {
        const char16_t c = s[i];
        if (c == 0) break;
        out[n++] = (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '?';
    }
    out[n] = 0;
    return n;
}

// ---- the line key (FNV-1a 64 over the item hash and the argument's text)
inline std::uint64_t KeyOf(std::uint32_t hash, const char* text) noexcept {
    std::uint64_t h = 0xCBF29CE484222325ull;
    for (int i = 0; i < 4; ++i) {
        h ^= (hash >> (8 * i)) & 0xFF;
        h *= 0x100000001B3ull;
    }
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text ? text : ""); *p; ++p) {
        h ^= *p;
        h *= 0x100000001B3ull;
    }
    return h;
}

// ---- the limiter
struct Limits {
    double dedup_ms = 10000;  // the same line is not posted again within this
    int burst = 3;            // at most this many lines ...
    double window_ms = 2000;  // ... in this window
    double gap_ms = 300;      // and this long between two lines
    double stale_ms = 15000;  // a queued line older than this is dropped, not posted late
};

enum class Verdict : std::uint8_t { post, duplicate, wait };
inline const char* VerdictName(Verdict v) noexcept {
    return v == Verdict::post ? "post" : v == Verdict::duplicate ? "duplicate" : "wait";
}

// Game thread only (native_ui.cpp's tick); one instance.
struct Limiter {
    static constexpr int kRecent = 32;  // the lines remembered for dedup_ms
    static constexpr int kPosts = 16;   // the post times remembered for the window (burst <= kPosts)
    std::uint64_t key[kRecent] = {};
    double key_at[kRecent] = {};
    int key_n = 0, key_head = 0;
    double post_at[kPosts] = {};
    int post_n = 0, post_head = 0;

    Verdict Check(std::uint64_t k, double now, const Limits& lim) const noexcept {
        for (int i = 0; i < key_n; ++i)
            if (key[i] == k && now - key_at[i] < lim.dedup_ms) return Verdict::duplicate;
        int in_window = 0;
        double last = -1e300;
        for (int i = 0; i < post_n; ++i) {
            if (now - post_at[i] < lim.window_ms) ++in_window;
            if (post_at[i] > last) last = post_at[i];
        }
        const int burst = lim.burst < 1 ? 1 : (lim.burst > kPosts ? kPosts : lim.burst);
        if (in_window >= burst) return Verdict::wait;
        if (post_n > 0 && now - last < lim.gap_ms) return Verdict::wait;
        return Verdict::post;
    }
    void Note(std::uint64_t k, double now) noexcept {
        int slot = -1;
        for (int i = 0; i < key_n; ++i)
            if (key[i] == k) slot = i;
        if (slot < 0) {
            if (key_n < kRecent) {
                slot = key_n++;
            } else {
                slot = key_head;
                key_head = (key_head + 1) % kRecent;
            }
        }
        key[slot] = k;
        key_at[slot] = now;
        if (post_n < kPosts) {
            post_at[post_n++] = now;
        } else {
            post_at[post_head] = now;
            post_head = (post_head + 1) % kPosts;
        }
    }
};

inline bool Stale(double queued_at, double now, const Limits& lim) noexcept { return now - queued_at > lim.stale_ms; }

// ---- round 50 (r14): one shared rate limit for the newer composed lines (PostFrom): at most one line per source per
// kSourceGapMs, whatever its text (a refusal that repeats with a different piece count, a prepper notice, a likes line ...),
// so one action never posts several lines in a row. Sources are short fixed names ("ride-cargo", ...). Any thread (the caller
// holds native_ui.cpp's lock); kSources remembered, the oldest forgotten when full.
inline constexpr double kSourceGapMs = 10000;
struct SourceLimiter {
    static constexpr int kSources = 16;
    std::uint64_t src[kSources] = {};
    double at[kSources] = {};
    int n = 0, head = 0;
    static std::uint64_t KeyOfSource(const char* s) noexcept {
        std::uint64_t h = 0xCBF29CE484222325ull;
        for (; s && *s; ++s) {
            h ^= static_cast<unsigned char>(*s);
            h *= 0x100000001B3ull;
        }
        return h ? h : 1;
    }
    // true: this source may post now (and it is noted); false: it posted within gap_ms
    bool Allow(const char* source, double now, double gap_ms = kSourceGapMs) noexcept {
        const std::uint64_t k = KeyOfSource(source);
        for (int i = 0; i < n; ++i)
            if (src[i] == k) {
                if (now >= at[i] && now - at[i] < gap_ms) return false;
                at[i] = now;
                return true;
            }
        int slot;
        if (n < kSources) {
            slot = n++;
        } else {
            slot = head;
            head = (head + 1) % kSources;
        }
        src[slot] = k, at[slot] = now;
        return true;
    }
};

}  // namespace st::nativeui::rules
