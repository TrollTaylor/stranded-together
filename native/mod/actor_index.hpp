// Round 17 (R3, one tester's stutter while hosting; docs/enemy-sync.md "The actor index"): one shared index of the game's actor
// registry, read a slice per frame (key actor_index). The pure part: perf_rules.hpp (the budget, the period, the age).
//
// Five modules walked the whole registry (about 12,100 actors in every world) in one frame each: the MULE table's registration
// (enemy_target, 1 Hz on the host), enemy sync's two walks (2 Hz, linked), the boss census (every 30 s, 5 s in a linear area), the
// carriers' census (every 2-10 s) and the bots' (linked). A walk is 12,000+ ReadProcessMemory calls: 5-10 ms on the test PC, 13-27 ms
// on the tester's, a hitch each time. The index reads the same thing once, spread over the frames of one period (500 ms with a
// partner, 2 s alone): the registry's groups' slot arrays in slices and one 0x28-byte header per actor (vtable +0, id +0x08, in use
// +0x20: what every walker reads), in registry order (group, slot) as every walker walks. Each consumer filters a finished pass as
// it filtered its own walk; with the index off or not fresh it walks as before (a broken index costs time, not behaviour).
//
// The crash rule: an entry is only ever READ through (mem::Read / mem::Rd); a consumer re-reads the actor's header (and its entity
// reference) on the same tick before any game call on it. Only reads, on the game thread (the actor arrays are reused and freed by
// the game thread: never another thread).
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

#include "config.hpp"

namespace st::actidx {

struct Entry {
    std::uintptr_t o = 0;    // the actor object
    std::uintptr_t grp = 0;  // its registry group object (as read in the pass)
    std::uintptr_t vt = 0;   // +0 at the pass
    std::uint32_t id = 0;    // +0x08
    std::int32_t slot = 0;   // its slot in the group
    std::uint16_t gi = 0;    // the group's index
    std::uint8_t in_use = 0; // +0x20
};

// The consumers (each counts its uses and its fallbacks to its own walk; each logs once that it walks from the index).
enum class Use : std::uint8_t { etarget, esync, esync_ids, census, carshare, botshare, count };

void Init(const Config& config) noexcept;
bool On() noexcept;  // actor_index
// Every tick (player_sync, before the first consumer): `in_world` = a local player and no load / post-load setup; `partner` = the
// partner's HELLO on the link (the period).
void Tick(double now_ms, bool in_world, bool partner) noexcept;
// A finished pass at most max_age_ms old.
bool Fresh(double max_age_ms) noexcept;
double MaxAgeMs() noexcept;      // the period + the last pass's overrun + 500 ms
double CallMaxAgeMs() noexcept;  // for a consumer that makes game calls on listed actors: at most 1 s with a partner
// For a consumer: the index is on and a pass at most `max_age_ms` old is in (counted as a use or a fallback; the once-line logged
// under `tag` at the first use, e.g. "[enemy] tgt:").
bool Take(Use who, double max_age_ms, const char* tag) noexcept;
const std::vector<Entry>& Current() noexcept;
std::uint32_t Generation() noexcept;
double CurrentAt() noexcept;
// One line: generations, actors, reads per tick, the pass time, the consumers' uses / fallbacks (the `perf` action, the minute line).
void Status(char* out, std::size_t cap) noexcept;
// The minute line ('[actidx] ...'), from perf_cost's window; the window's counters reset.
void WindowLine(double window_s) noexcept;

}  // namespace st::actidx
