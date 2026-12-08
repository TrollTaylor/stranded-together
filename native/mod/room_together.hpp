// GitHub issue #2 extra D1: the private room together (docs/coop-session.md "Private room together (D1)"; the rules:
// room_together_rules.hpp). The guest of a co-op save session (cut_room_together=1) enters her OWN private room when the host
// enters his and a story room row is pending in her world: the game's own story command WakeupPrivateRoomStateById
// (0x1433CA730, byte-checked with its four RIP targets) on her game thread, her world only. The room rows then play in both
// rooms and link by their root GUID. A watch follows the entry (her room playable, or a stall: the feature off for the session
// and a resync of the host's newest save asked). cut_room_return=1: her Sam back where she stood once she left the room.
// dev_room (dev tools, sandboxed saves only): the same entry on demand (the solo proof of the command from the open world).
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"

namespace st::roomtogether {

// Bootstrap thread: the keys and the byte checks (always made: dev_room uses them too).
void Install(const Config& cfg) noexcept;
// Game thread, every tick: the entry's watch, the guest's entry decision, the way back.
void Tick(double now_ms) noexcept;
// Debug action "Dev room" (game thread; dev tools on a sandboxed save): v0 = a construction point id (0: the room point of this
// area nearest Sam); -1: the status (the byte checks, the room flow, the nearest room point) to the log.
bool DevCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// scene_sync.cpp (game thread): the link window for a cut whose root GUID is `guid` (roomtogether::LinkWindowMs: a story room
// row while either player is or was lately in a room visit, cut_room_together on here); 0 when the rule does not apply.
double LinkWindowMs(const std::uint8_t (&guid)[16], double now_ms) noexcept;
// cut_mirror.cpp (game thread): the fact mirror holds demo row `row`'s own facts now (a story room row while her D1 entry is
// pending or her room visit of it runs).
bool OwnerHeld(int row, double now_ms) noexcept;

}  // namespace st::roomtogether
