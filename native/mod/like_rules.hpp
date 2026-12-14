// Round 48 (M14 G123, docs/coop-session.md "Likes from the guest"): the guest's likes shown on the host, the pure part.
//
// Her world is a copy of the host's save, so the online gate drops her game's likes (the likes manager's sendLike sender
// 0x142E14820, W2: they would go out with her account for his world). like_relay.cpp reads, in that drop, how many likes the
// dropped record carried (the likes manager's queue entry, as the sender's own lookup 0x142E0BEB0 reads it) and sends them to the
// host as LIKE (SCN1 type 12, scene_rules.hpp; only to a host whose scene CAPS say kCap2Like). The host shows them as a
// presentation-only like: the game's own like-counter pop (the HUD record the game's like add 0x142E07580 queues with
// 0x143092810: the counter from its value, +n) and Sam's own ReceivedLike line (the game's voice path), with one native info-log
// line once a session. Nothing is added to his likes manager (its counters, his save) and nothing goes to the game server.
// Unit-tested in tests/like_rules_tests.cpp. No game.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "scene_rules.hpp"

namespace st::likerules {

using scenerules::LikeMsg;
using scenerules::kLikeMax;
using scenerules::kLikeFlagGame;
using scenerules::kLikeFlagTest;

// ---------------------------------------------------------------- the gate
// The host shows (receiver), the guest sends (sender); like_relay=0 or solo: off.
enum class Gate : std::uint8_t { off_solo = 0, off_config, sender, receiver };
inline Gate GateOf(int role, bool like_relay) {
    if (role != 1 && role != 2) return Gate::off_solo;
    if (!like_relay) return Gate::off_config;
    return role == 1 ? Gate::receiver : Gate::sender;
}
inline const char* GateText(Gate g) {
    switch (g) {
        case Gate::off_solo: return "off (not a co-op game)";
        case Gate::off_config: return "off (like_relay=0)";
        case Gate::sender: return "on (the guest: her game's likes go to the host)";
        case Gate::receiver: return "on (the host: the guest's likes are shown here, never counted)";
    }
    return "?";
}

// ---------------------------------------------------------------- her game's like record (the guest)
// The likes manager's queue entry the sender looks up (0x142E0BEB0: {i32 n at +0, entry* at +8}, entries 0x70 bytes, +0 the key the
// queued item's first u32 names): +0x10 the likes given, +0x14 the likes already sent, +0x18 the likes in flight. The sender sends
// only when given - sent > 0, and then given - in flight - sent (0x142E14820 stores it at mgr + 0x1258). The same count here:
// 0 when the game would send nothing, at most kLikeMax.
inline constexpr std::uint32_t kEntryStride = 0x70, kEntryGiven = 0x10, kEntrySent = 0x14, kEntryFlight = 0x18;
inline constexpr std::int32_t kEntryScanMax = 512;  // entries looked at (a larger count is not a queue: refused)
inline unsigned EntryLikes(std::int32_t given, std::int32_t sent, std::int32_t in_flight) {
    const std::int64_t open = static_cast<std::int64_t>(given) - sent;
    const std::int64_t n = open - in_flight;
    if (open <= 0 || n <= 0) return 0;
    return n > kLikeMax ? kLikeMax : static_cast<unsigned>(n);
}

// ---------------------------------------------------------------- what was already reported (the guest)
// The gate drops sendLike, so the game never advances the entry's sent / in-flight fields and the entry keeps its cumulative
// count: a later push of the same key (its automatic-like path 0x142E0722D adds to +0x10 and +0x18 and queues the key again)
// would re-report every earlier like. So the sender remembers, per key, the open count (given - sent - in flight, uncapped) it
// already reported and sends only the growth. kReportedSlots keys, the least recently used one replaced. Kept for the whole
// game (a load re-reads the same entries: nothing is reported twice); a count that went down is stored, so later growth counts.
inline constexpr unsigned kReportedSlots = 64;
struct Reported {
    std::uint32_t key[kReportedSlots] = {};
    std::int64_t open[kReportedSlots] = {};
    std::uint32_t used[kReportedSlots] = {};  // 0: free; else the last use's stamp
    std::uint32_t stamp = 0;
};
inline std::int64_t EntryOpen(std::int32_t given, std::int32_t sent, std::int32_t in_flight) {
    const std::int64_t open = static_cast<std::int64_t>(given) - sent;
    const std::int64_t n = open - in_flight;
    return (open <= 0 || n <= 0) ? 0 : n;
}
// The likes to report now for this entry (at most kLikeMax), remembering its open count.
inline unsigned NewLikes(Reported& r, std::uint32_t key, std::int32_t given, std::int32_t sent, std::int32_t in_flight) {
    const std::int64_t now = EntryOpen(given, sent, in_flight);
    if (++r.stamp == 0) {  // wrapped: restart the order (all slots kept)
        for (unsigned i = 0; i < kReportedSlots; ++i)
            if (r.used[i]) r.used[i] = 1;
        r.stamp = 2;
    }
    unsigned slot = kReportedSlots, oldest = 0;
    for (unsigned i = 0; i < kReportedSlots; ++i) {
        if (r.used[i] && r.key[i] == key) {
            slot = i;
            break;
        }
        if (r.used[i] < r.used[oldest]) oldest = i;
    }
    std::int64_t before = 0;
    if (slot == kReportedSlots) slot = oldest;  // a free slot (used 0) or the least recently used key
    else before = r.open[slot];
    r.key[slot] = key;
    r.open[slot] = now;
    r.used[slot] = r.stamp;
    const std::int64_t d = now - before;
    if (d <= 0) return 0;
    return d > kLikeMax ? kLikeMax : static_cast<unsigned>(d);
}

// ---------------------------------------------------------------- the guest's outbox
// Her likes wait here until the host takes LIKE; one message at most every kSendGapMs (the likes summed, at most kLikeMax each).
inline constexpr double kSendGapMs = 1000.0;
inline constexpr unsigned kOutboxMax = 999;  // likes kept waiting (more are counted as dropped)
struct Outbox {
    unsigned pending = 0, dropped = 0;
    std::uint8_t flags = 0;
    std::uint32_t salt = 0, seq = 0;
    double last_ms = -1e18;
};
// A session-unique id: 12 bits of salt (the guest's start time) and a 20-bit sequence; never 0.
inline std::uint32_t IdOf(std::uint32_t salt, std::uint32_t seq) {
    const std::uint32_t id = ((salt & 0xFFFu) << 20) | (seq & 0xFFFFFu);
    return id ? id : 1u;
}
inline void OutAdd(Outbox& o, unsigned likes, std::uint8_t flag) {
    if (!likes) return;
    const unsigned room = o.pending >= kOutboxMax ? 0u : kOutboxMax - o.pending;
    if (likes > room) o.dropped += likes - room, likes = room;
    if (!likes) return;
    o.pending += likes;
    o.flags = static_cast<std::uint8_t>(o.flags | flag);
}
// The next LIKE to send (false: nothing waits, or the last went less than kSendGapMs ago).
inline bool OutTake(Outbox& o, double now, LikeMsg* m) {
    if (!o.pending || now - o.last_ms < kSendGapMs || !m) return false;
    const unsigned n = o.pending > kLikeMax ? kLikeMax : o.pending;
    LikeMsg r;
    r.id = IdOf(o.salt, ++o.seq);
    r.likes = static_cast<std::uint16_t>(n);
    r.flags = o.flags ? o.flags : kLikeFlagGame;
    o.pending -= n;
    if (!o.pending) o.flags = 0;
    o.last_ms = now;
    *m = r;
    return true;
}
// The host cannot take them (no link, an older build, like_relay=0 there): the waiting likes are dropped (returned).
inline unsigned OutDrop(Outbox& o) {
    const unsigned n = o.pending;
    o.dropped += n;
    o.pending = 0;
    o.flags = 0;
    return n;
}

// ---------------------------------------------------------------- the host's receiver
// Each LIKE is taken once per link session (its id); the likes are summed and shown at most every kPopGapMs, only while his world
// is played (no menu, cutscene, load); waiting more than kWaitMaxMs drops them. Sam's ReceivedLike line at most every kLineGapMs;
// the info-log line once a session.
inline constexpr double kPopGapMs = 2000.0, kWaitMaxMs = 60000.0, kLineGapMs = 30000.0;
inline constexpr unsigned kSeen = 32, kRxMax = 999;
struct Rx {
    std::uint32_t seen[kSeen] = {};
    unsigned seen_n = 0, seen_at = 0;
    std::uint32_t gen = 0;
    unsigned pending = 0;
    unsigned max = kRxMax;  // round 50: the delivery receipt's Rx takes more (scenerules::kDeliveryLikeMax)
    std::uint8_t flags = 0;
    double first_ms = -1;
    double last_pop_ms = -1e18, last_line_ms = -1e18;
    bool explained = false;
};
enum class Verdict : std::uint8_t { take = 0, dup, other_link };
inline const char* VerdictText(Verdict v) {
    switch (v) {
        case Verdict::take: return "taken";
        case Verdict::dup: return "a duplicate (already taken)";
        case Verdict::other_link: return "taken (a new link session)";
    }
    return "?";
}
// A new link session (gen): the ids seen so far no longer count; waiting likes stay.
inline Verdict Accept(Rx& r, const LikeMsg& m, std::uint32_t gen, double now) {
    Verdict v = Verdict::take;
    if (gen != r.gen) {
        if (r.seen_n) v = Verdict::other_link;
        r.gen = gen;
        r.seen_n = r.seen_at = 0;
    }
    for (unsigned i = 0; i < r.seen_n; ++i)
        if (r.seen[i] == m.id) return Verdict::dup;
    r.seen[r.seen_at] = m.id;
    r.seen_at = (r.seen_at + 1) % kSeen;
    if (r.seen_n < kSeen) ++r.seen_n;
    const unsigned room = r.pending >= r.max ? 0u : r.max - r.pending;
    r.pending += m.likes > room ? room : m.likes;
    r.flags = static_cast<std::uint8_t>(r.flags | m.flags);
    if (r.first_ms < 0) r.first_ms = now;
    return v;
}
enum class PopAct : std::uint8_t { none = 0, wait, show, drop };
struct Pop {
    PopAct act = PopAct::none;
    unsigned likes = 0;
    std::uint8_t flags = 0;
    bool line = false, explain = false;
};
inline Pop PopStep(Rx& r, double now, bool world_played) {
    Pop p;
    if (!r.pending) return p;
    const bool old = r.first_ms >= 0 && now - r.first_ms > kWaitMaxMs;
    if (!world_played || now - r.last_pop_ms < kPopGapMs) {
        if (!old) {
            p.act = PopAct::wait;
            return p;
        }
        p.act = PopAct::drop;
    } else {
        p.act = PopAct::show;
        p.line = now - r.last_line_ms >= kLineGapMs;
        p.explain = !r.explained;
        r.last_pop_ms = now;
        if (p.line) r.last_line_ms = now;
        r.explained = true;
    }
    p.likes = r.pending;
    p.flags = r.flags;
    r.pending = 0;
    r.flags = 0;
    r.first_ms = -1;
    return p;
}
// The link dropped or the guest is gone: the waiting likes are dropped (returned); the ids stay until a new link session.
inline unsigned RxDrop(Rx& r) {
    const unsigned n = r.pending;
    r.pending = 0;
    r.flags = 0;
    r.first_ms = -1;
    return n;
}

// ---------------------------------------------------------------- the like counter pop (the host's HUD)
// The record 0x142E07580 builds for 0x143092810 (the HUD's queue at [UISystem + 0x68] + 0x420, at most 0x20): the counter before,
// the likes added, a merge key (-1: the game's; a waiting record with the same key takes the likes), the settings' value
// ([likes manager + 0x1480] + 0x38), an info-log item hash for the show reasons (-1: none, as the ReceiveLike command passes), and
// three bytes (0, the like type's "from a member" flag 0x142E1F150, type 6). Only displayed: the likes manager is not touched.
struct PopRecord {
    std::int64_t before = 0;
    std::int64_t delta = 0;
    std::int32_t merge = -1;
    std::uint32_t shown = 0;
    std::int32_t item = -1;
    std::uint8_t b1c = 0, member = 0, type6 = 0, pad = 0;
};
static_assert(sizeof(PopRecord) == 0x20, "the HUD record is 0x20 bytes");
static_assert(offsetof(PopRecord, delta) == 0x08 && offsetof(PopRecord, merge) == 0x10 && offsetof(PopRecord, shown) == 0x14 &&
                  offsetof(PopRecord, item) == 0x18 && offsetof(PopRecord, b1c) == 0x1C && offsetof(PopRecord, member) == 0x1D &&
                  offsetof(PopRecord, type6) == 0x1E,
              "the HUD record's layout (0x142E07769..0x142E0779D)");
inline constexpr std::uint32_t kHudQueueMax = 0x20;  // 0x143092810 drops a record when +0x420 is at 0x20
// The counter the HUD shows: the likes manager's +0x18 and +0x20 (0x142E07580 adds the two).
inline std::int64_t CounterOf(std::int64_t a18, std::int64_t a20) { return a18 + a20; }
// Round 50 (r14): her receipt for a delivery the host's game completed (one native info-log line, the shared PostFrom limit).
inline void DeliveryReceiptLine(const char* host, unsigned likes, char* out, std::size_t cap) {
    if (!out || !cap) return;
    std::snprintf(out, cap, "%s's game counted %u Like%s for your delivery", host && host[0] ? host : "The host", likes, likes == 1 ? "" : "s");
}
inline PopRecord MakePop(std::int64_t counter, unsigned likes, std::uint32_t shown) {
    PopRecord r;
    r.before = counter < 0 ? 0 : counter;
    r.delta = likes;
    r.shown = shown;
    return r;
}

}  // namespace st::likerules
