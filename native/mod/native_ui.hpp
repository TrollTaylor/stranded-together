// Round 40 (native UI, docs/coop-session.md "Native UI"): the mod's notices through the game's own info log, the small
// text lines at the side of the screen whose history the cuff keeps. The user's rule (2026-12-04): native game UI wherever
// possible, nothing drawn by the mod in the player's face (the partner's name tag is the one exception).
//
// The game's call (verified in Ghidra, docs/debug-actions.md "Dev infolog"): 0x1430929F0(mgr, u32 item hash, FmtArg* a0..a3),
// mgr = *(UISystem + 0x48), UISystem = the global 0x147C00128 (read directly; its getter 0x1430125A0 raises the game's fatal
// error when it is null). The call looks the hash up in the info-log table (mgr + 0x20: {+0x20 i32 n, +0x28 item**}, item +0x20
// the hash), formats its localized text with the arguments, takes the manager's lock (mgr + 0xFD0) and pushes the line into
// the 100-entry ring (0x143084D10; the count at mgr + 0xFC8). Arbitrary text goes through the item 0x3F549218, whose text is
// "{0}", exactly as the game's own caller 0x142DDF06B does: a0 a string argument (type 6, a WString made with 0x14191CA20 from
// UTF-16 and copied in with 0x14191CAF0), a1..a3 empty (type 0, 0x14191CAA0), each WString released after with 0x14191CAD0.
// The HUD holds lines back by a reason (computed each frame by 0x14308EF90: the mask at mgr + 0xFD8, the first reason at
// mgr + 0xFE0; bit 1 the Continue's episode-title hold set by 0x1430917C0, bit 5 mission flags, bit 6 area 600, bits 13-15
// other states): an item shows under reason n only when its show byte n (item + 0x38 + n) is set ("{0}": mask 0x8001). Tick
// keeps such a line in the mod's queue ("[nativeui] held: ...") until the reason clears or the line is 15 s old. Which states
// a cutscene, the private room or Game Over set is not measured.
//
// Threads: Post / PostLocalized from any thread (a queue); Tick drains it on the game thread (player_sync's tick, the game's
// WString allocator is per thread). Every call target is byte-checked at Install; a mismatch, an unreadable manager or a fault
// turns the notices off with one "[nativeui] ..." line, never a crash.
#pragma once

#include <cstddef>
#include <cstdint>

#include "native_ui_rules.hpp"

namespace st {
struct Config;
}

namespace st::nativeui {

// Bootstrap thread, once (dllmain): session.ini native_notices (default 1) and the byte checks.
void Install(const Config& cfg) noexcept;
// The notices can be posted (the switch on and every byte check passed).
bool Enabled() noexcept;
// Round 48 (M14 G124): the game's written language (loc::Lang; -1 not read yet or its byte checks failed). Game thread.
int GameLanguage() noexcept;

// Any thread: queue one line of text (UTF-8; the "{0}" item). false: off, empty or the queue is full. The same line within
// 10 s is dropped, at most 3 lines in 2 s are shown, the rest wait their turn (a line queued 15 s ago is dropped).
bool Post(const char* utf8) noexcept;
// Any thread: one of the game's own localized items (rules::kItems, each with one string argument, e.g.
// rules::kItemOrderUndertaken 'Order undertaken: "{0}."'). false: off, not a known item, or the queue is full.
bool PostLocalized(std::uint32_t item_hash, const char* arg_utf8) noexcept;
// Round 50 (r14), the shared rate limit for the newer composed lines: one line of text as Post, but at most one per `source`
// (a short fixed name, e.g. "ride-cargo") per 10 s whatever its text (native_ui_rules.hpp SourceLimiter). Any thread.
enum class PostVerdict : std::uint8_t { queued = 0, limited, full, off };
PostVerdict PostFrom(const char* source, const char* utf8) noexcept;
const char* PostVerdictText(PostVerdict v) noexcept;

// Game thread, every tick (player_sync.cpp): drains the queue through the limiter.
void Tick(double now_ms) noexcept;

// The debug action dev_infolog (dev tools: dev_tools=1 or a hidden run, sandboxed saves only for posts): 0 the status line
// (the manager, the table, the ring count); 1 [n] post the test line "Stranded Together: native info log test #n"; 2 [item]
// post a localized line (0 order undertaken, 1 order completed, 2 delivered, 3 completed, 4 connection) with a test argument;
// 3 post the test line twice in a row (the second must be dropped as a duplicate).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

struct Stats {
    bool enabled = false;
    std::uint32_t queued = 0, posted = 0, duplicates = 0, stale = 0, refused = 0, faults = 0;
};
Stats GetStats() noexcept;

}  // namespace st::nativeui
