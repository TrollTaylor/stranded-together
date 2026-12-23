// r23: the game's route recorder (Sam's travelled route per order) and what a lost job of the mod leaves in it
// (docs/coop-session.md "A lost job's leftovers (r23)"; the pure part: delivery_route_rules.hpp).
//
//  * The guard: a detour on the recorder's compaction 0x143409F20 (byte-checked; it runs in the recorder's job on a Worker thread)
//    puts the ranges in order before the game's own code reads through them. It also cleans saves that hold a bad entry already.
//  * The source: a lost-cargo order the mod completed is freed by the game at once, so its results screen never asks for the
//    erase of its route: Erase asks for it through the game's own 0x14340A3C0.
#pragma once
#include <cstddef>
#include <cstdint>

namespace st::route {

// Bootstrap thread: the guard, for every role (a bad entry is in the save, whoever plays it) and with no partner. Logged.
void Install() noexcept;
// Game thread, every tick: one line for what the guard did since (it never logs on the Worker).
void Tick() noexcept;
// Game thread: the route of order `key` erased by the game (its next job). False: byte check, no recorder, or a fault (caught).
bool Erase(std::uint64_t key) noexcept;
// Read only: the recorder's entries in the log ("[route] ..."). The numbers can change while a job runs.
void Dump(const char* who) noexcept;
// Dev ops (the caller checks dev tools and redirected saves). Plant: two made-up routes, one given `bad` as its range and closed,
// the other erased, all in one of the game's own jobs: the compaction then meets the bad one. SetGuard / SetErase: a control run.
bool Plant(std::int32_t bad) noexcept;
void SetGuard(bool on) noexcept;
void SetErase(bool on) noexcept;

}  // namespace st::route
