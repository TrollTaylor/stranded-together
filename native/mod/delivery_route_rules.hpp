// r23: the game's route recorder (Sam's travelled route per order), the pure part of the guard (delivery_route.cpp;
// docs/coop-session.md "A lost job's leftovers (r23)"). No game.
//
// The recorder keeps one entry per order: a range [begin, end) of its nodes. An order opened and closed on the spot leaves an
// empty closed entry. When another order's entry is erased, the game's compaction 0x143409F20 renumbers the ranges and gives such an
// entry the mark of a node nothing uses: -1. The next compaction reads nodes[-1] for it (a stray number), a later one reads
// far outside the array (ds.exe+0x3409FEB). begin and end are saved and loaded without a check.
#pragma once
#include <cstddef>
#include <cstdint>

namespace st::routerules {

struct Entry {  // the game's layout, 0x18 bytes
    std::uint64_t key = 0;
    std::int32_t begin = 0, end = 0;
    std::uint8_t closed = 0;
    std::uint8_t pad[7] = {};
};
static_assert(sizeof(Entry) == 0x18 && offsetof(Entry, begin) == 8 && offsetof(Entry, end) == 0xC && offsetof(Entry, closed) == 0x10);

inline constexpr std::int32_t kMaxEntries = 4096, kMaxNodes = 1000000;
// The two counts as the game has them: outside these nothing is touched (another layout, or a worse fault: the game's code decides).
inline bool CountsOk(std::int32_t entries, std::int32_t nodes) noexcept { return entries > 0 && entries <= kMaxEntries && nodes >= 0 && nodes <= kMaxNodes; }

struct Heal {
    std::int32_t kept = 0;      // entries left (always <= the entries given)
    unsigned dropped = 0;       // empty closed entries left out
    unsigned out_of_range = 0;  // entries whose range did not lie in 0..nodes (left out or cut)
    bool changed = false;
    Entry first;                // the first entry changed, as it was
};
// Every range made one the compaction can take, in place: cut to 0..nodes; an empty closed one is left out (it holds no route: the
// game's reader answers the same for "no entry"); an empty open one starts at the end, where the next node goes. A range with
// nodes is never left out, the order of the entries stays.
inline Heal HealRanges(Entry* e, std::int32_t n, std::int32_t nodes) noexcept {
    Heal h;
    for (std::int32_t i = 0; i < n; ++i) {
        const Entry was = e[i];
        Entry x = was;
        const auto cut = [nodes](std::int32_t v) { return v < 0 ? 0 : v > nodes ? nodes : v; };
        x.begin = cut(x.begin), x.end = cut(x.end);
        const bool bad = x.begin != was.begin || x.end != was.end, empty = x.begin >= x.end;
        if (empty && !x.closed) x.begin = x.end = nodes;
        const bool drop = empty && x.closed;
        if (bad) ++h.out_of_range;
        if (drop) ++h.dropped;
        if ((drop || x.begin != was.begin || x.end != was.end) && !h.changed) h.changed = true, h.first = was;
        if (!drop) e[h.kept++] = x;
    }
    return h;
}

}  // namespace st::routerules
