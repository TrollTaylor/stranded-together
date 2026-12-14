// GitHub issue #29 "Loading into other player's game forcing cosmetics" (docs/coop-session.md "Her own cosmetics across loads"):
// the host_save=1 guest keeps her own cosmetics across every load of the host's save.
//
// Her world is a sandboxed copy of the host's save: each load (a story follow, her late join, a cut follow, a rejoin, her Game
// Over's reload) restores her Sam's inventory from the HOST's game state, so her glasses colours, cap colour, suit colour and
// the cosmetics she wore (glasses, the Bridges cap, the Santa hat, the headcrab, the hair ornament, the cyphead) became his. Now
// her look is snapshotted while her world is steady (every 2 s, 0.5 s after the wardrobe closes, right before coop_session's
// in-world load call) and kept in her own folder (guest_cosmetics.txt); 3 s into each new world (a new world serial or a new
// local player: the private room, a flashback, a respawn) the difference is written back into her Sam's inventory, one byte
// each (the same writer and rate cap as the suit colour alignment), checked 1.5 s later, at most 3 rounds. The game re-dresses
// her Sam from it, so her self view, her head items on the partner's screen and the STJ1 outfit she sends all follow.
// Fragile's suit colour pick (suit_colour.cpp, a Fragile guest) keeps owning the suit colour byte.
//
// Only on the host_save=1 guest whose saves are redirected (cosmetics::Gate): never the host, never a real save, nothing sent to
// the game server, no UI ('[cosmetics] ...' log lines only). Every site byte-checked once (a miss turns this feature off).
// session.ini guest_cosmetics: 1 restore (default since runs 20261209-154121-two-games-guest-cosmetics and
// 20261209-154246-two-games-guest-cosmetics-body), 2 logged only (the control), 0 off.
// Pure part: cosmetics_rules.hpp (tests/cosmetics_rules_tests.cpp).
#pragma once
#include <cstddef>
#include <string>

#include "config.hpp"
#include "cosmetics_rules.hpp"

namespace st::guestcos {

// Bootstrap thread (dllmain): the role and the switch, her remembered look (`mod_dir`\guest_cosmetics.txt; a hidden run's own
// output folder); one log line. The byte checks run on the first tick.
void Install(const Config& cfg, const std::wstring& mod_dir) noexcept;
// Game thread, every tick (player_sync.cpp, after guestkit::Tick).
void Tick(double now_ms) noexcept;
// Game thread: coop_session right before the guest's in-world load call (the world is still hers): her look snapshotted now when
// this world's restore is over. `why`: the load's reason for the log.
void BeforeLoad(const char* why) noexcept;
// Debug action "Guest cosmetics" (debug_actions.cpp; game thread): 0 the status (her look now, read from memory, and the
// snapshot); dev tools or a hidden run, the host_save=1 guest: 1 snapshot now, 2 the restore now (against the snapshot).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// Round 50 (r14, guest_state.cpp; game thread): her look snapshot (false: off or none yet) and when it last changed (FILETIME:
// her file's write time or her last change; 0 unknown).
bool Current(cosmetics::Look* look, std::uint64_t* changed_ft) noexcept;
// Her Sam's look read now (fault-free reads; false outside a world or with the sites off).
bool ReadNow(cosmetics::Look* look) noexcept;
// Her saved state's look (newer than her own file's) becomes her snapshot, written to her file too; this world's restore
// puts it on (run again when it was over). `why` for the log.
void Seed(const cosmetics::Look& look, std::uint64_t changed_ft, const char* why) noexcept;
// This world (LocalWorldSerial now) leaves these cosmetics fields alone (bit f, cosmetics_rules.hpp): an earlier save that has not
// unlocked them. Her snapshot keeps her values for a later world.
void SkipThisWorld(std::uint32_t mask, const char* why) noexcept;

}  // namespace st::guestcos
