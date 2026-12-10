// GitHub issue #1 ("Guest not showing as Fragile in a New Game"): the self view's load rules, the pure part. No game memory,
// no Windows: unit-tested in tests/self_load_rules_tests.cpp. The game side is real_body.cpp (SelfTick, BeginSlot, PollSlot);
// docs/real-partner-body.md section 8.3 has the evidence.
//
// The failure: while the host's save loads, the guest's local player entity changes A -> null -> B within 0.2 s. The self
// slot was torn down on that change while its spawner was still loading (or loaded but not yet realized: SelfTick returns
// early while there is no player), which realizes and removes the loaded entity, and the respawn in the same tick starts on
// the still-resident resource. The game never finishes that spawner (285 of 285 in our runs); a third player change used to
// rescue it, a New Game first save has none, so the 20 s load timeout refused the body for the whole process and the
// guest saw Sam. The rules below: keep a loading spawner across a player change, detect a stalled resident load early,
// and count load failures (a refusal after body_load_tries, forgotten when a new world loads) instead of refusing on one.
#pragma once
#include <cstdint>

namespace st::selfload {

// ---------------------------------------------------------------- session.ini keys
inline constexpr bool kDefaultKeepLoad = true;      // self_keep_load
inline constexpr unsigned kDefaultLoadTries = 3;    // body_load_tries (1..10)
inline constexpr int kDefaultStallMs = 4000;        // body_stall_ms (0 = off; at most kMaxStallMs)
inline constexpr int kMaxStallMs = 20000;           // the plain load timeout: a stall check past it never fires
inline unsigned ClampTries(long v) noexcept { return v < 1 ? 1u : v > 10 ? 10u : static_cast<unsigned>(v); }
inline int ClampStallMs(long v) noexcept { return v <= 0 ? 0 : v > kMaxStallMs ? kMaxStallMs : static_cast<int>(v); }

// ---------------------------------------------------------------- the local player changed (SelfTick)
// What happens to the self slot when the local player entity is another one than the spawn was made for. `loading`: a spawner
// in flight (loading, or loaded and not yet realized); `live`: a realized body; `pending_spawner`: an idle slot that still
// holds a spawner reference. A live body belongs to the old player or world and goes; a load is kept (self_keep_load=1) and
// realized for the new player by the next poll, the same realize the teardown would have done at that moment.
enum class OnChange : std::uint8_t { none, teardown, keep };
inline OnChange PlayerChanged(bool loading, bool live, bool pending_spawner, bool keep_load) noexcept {
    if (loading) return keep_load ? OnChange::keep : OnChange::teardown;
    if (live || pending_spawner) return OnChange::teardown;
    return OnChange::none;
}

// ---------------------------------------------------------------- the stall detector (BeginSlot / PollSlot)
// The spawner's resource was resident when it started (its StreamingRef box priority negative, the object set). Unreadable
// counts as not resident: a fresh load keeps the plain 20 s timeout.
inline bool ResidentAtStart(bool ref_read, int prio, std::uintptr_t obj) noexcept { return ref_read && prio < 0 && obj != 0; }
// A resident load normally finishes in 2.02 s or less (338 + 27 samples); one still loading after stall_ms is stuck.
inline bool StallDue(bool resident_at_start, int stall_ms, double elapsed_ms) noexcept {
    return resident_at_start && stall_ms > 0 && elapsed_ms > static_cast<double>(stall_ms);
}
// After a failed load the self view waits before it spawns again: a stall respawns at once (a cancel plus a fresh spawner loaded
// fast 284 of 284 times), every other failure waits 10 s as before.
inline constexpr double kRetryAfterStallMs = 250;
inline constexpr double kRetryAfterFailMs = 10000;
inline double RetryDelayMs(bool stalled) noexcept { return stalled ? kRetryAfterStallMs : kRetryAfterFailMs; }

// ---------------------------------------------------------------- load failures (timeout, game cancel, stall)
// Counted per body: a failure of another body starts the count anew. True when the body is refused now (the count reached
// `tries`); the caller then refuses it until a new world loads.
struct FailCount {
    std::uint8_t n = 0;
    int body = -1;  // the body id the count is for
};
inline bool CountFailure(FailCount& c, int body, unsigned tries) noexcept {
    if (c.body != body) c.n = 0, c.body = body;
    if (c.n < 255) ++c.n;
    return c.n >= (tries < 1 ? 1u : tries);
}
inline void Forget(FailCount& c) noexcept { c = FailCount{}; }

// ---------------------------------------------------------------- a new world
// No local player for this long, then one: a new world (a save load, the title and back). The A -> null -> B swaps inside one
// load last under 0.2 s and the same-pointer blips about 60 ms, so they are not new worlds.
inline constexpr double kNewWorldGapMs = 1000;
inline bool NewWorld(double no_player_since_ms, double now_ms) noexcept {
    return no_player_since_ms > 0 && now_ms - no_player_since_ms >= kNewWorldGapMs;
}
// The refusals a new world forgets: the ones load failures made (timeout, cancel, stall). Validate's refusals ('refused: ...',
// 'no entity') are real incompatibilities and stay.
inline std::uint32_t RefusedAfterNewWorld(std::uint32_t refused, std::uint32_t transient) noexcept { return refused & ~transient; }

// One bit per body id (0..255): the refusals of a slot. 2026-12-08: the table grew past 32 ids (body_table.cpp 17-86), so the
// slot's 32-bit masks became this.
struct BodyBits {
    std::uint64_t w[4] = {};
    bool Has(std::uint8_t id) const noexcept { return (w[id >> 6] >> (id & 63)) & 1u; }
    void Set(std::uint8_t id) noexcept { w[id >> 6] |= 1ull << (id & 63); }
    void Clear(std::uint8_t id) noexcept { w[id >> 6] &= ~(1ull << (id & 63)); }
    bool Any() const noexcept { return (w[0] | w[1] | w[2] | w[3]) != 0; }
};
inline BodyBits RefusedAfterNewWorld(const BodyBits& refused, const BodyBits& transient) noexcept {
    BodyBits out;
    for (int i = 0; i < 4; ++i) out.w[i] = refused.w[i] & ~transient.w[i];
    return out;
}

}  // namespace st::selfload
