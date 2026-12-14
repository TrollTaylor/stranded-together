// Round 50 (r14, the user's request and the Discord "Backpack Customization Persistence"; docs/coop-session.md "The guest's saved
// state"): the guest's state kept on the HOST's machine, the game side. The pure part (the file text, the save's play time, which
// part applies, unlock filtering, the vitals, the position rule, GST1) is guest_state_rules.hpp, unit-tested in
// tests/guest_state_rules_tests.cpp.
//
// The host (guest_state=1, host_save=1): answers the guest's GST1 ASK with her stored state (STORED) or NONE and writes her PUTs
// (guest-state\<host>\<guest>.txt in the mod's folder; a temp file + rename; at most one write per 10 s, at once when the link
// drops). Never the save tree, never a save, never the server.
// The guest (guest_state=1, host_save=1, redirected saves): asks once per game process (her key: a hash of her Steam account),
// puts it back after her first world's kit pass (guestkit / guestcos seeded, then her suit battery, health, stamina, BB stress
// and boots; guest_state_pos=1: her safe spot), and sends her state while her world is steady (at most every 10 s, and right
// before each load). Her world part only in a save not earlier than the one it was taken in; otherwise it stays in the file.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

#include "config.hpp"

namespace st::gstate {

// Bootstrap: reads the keys (both roles); nothing hooked, the byte checks run at the first guest tick.
void Install(const Config& cfg, const std::wstring& mod_dir) noexcept;
// guest_state=1 on a host_save=1 host or guest (its CAPS3 kCap3GuestState).
bool On() noexcept;
// Game thread, every tick (player_sync.cpp, after guestcos::Tick): the guest's ask, put-back and compose.
void Tick(double now_ms) noexcept;
// Game thread (coop_session.cpp, right before the guest's in-world load): her state composed and sent now (when her world is live).
void BeforeLoad(const char* why) noexcept;
// coop_session's worker thread: a save-channel message is GST1 (handled here, never STX1).
bool IsWire(const std::uint8_t* b, std::size_t n) noexcept;
// coop_session's worker thread: a GST1 message from link slot `slot` (the host: 0 guest 1, 1 guest 2; the guest: 0 the host).
void OnWire(unsigned slot, const std::uint8_t* b, std::size_t n, double now_ms) noexcept;
// coop_session's worker thread, each loop: the host's writes (debounced; at once on a link drop) and every queued GST1 send.
void WorkerTick(double now_ms, bool connected) noexcept;
// Debug action "Guest state": 0 status, 1 the guest: compose and send now, 2 the pack customization block logged (read only);
// r15 (B4) 3 <op> <a> <b> (dev tools or a hidden run; `x0` is <b>, the request's 4th number): her pack's customization: 0 dump,
// 1 colour <a>, 2 figure <a>, 3 move a 1x1 patch [to cell a], 4 remove a grenade pouch, 5 / 6 test layouts (the guest), 7 unlocks.
bool Command(const double (&v)[3], double x0, char* msg, std::size_t cap) noexcept;

// r15 (B4, guest_state_backpack=1; docs/coop-session.md "The guest's saved state"): the guest's pack customization (the colour,
// the patches, the pack's pouches / chargers / balancers, the figure and the rain cover) kept on the host's machine with the
// rest of her state and put back on her pack after every load of the host's save, filtered to what that world has unlocked.
// guest_state_backpack=1 with guest_state=1 here (both roles: the host stores her pack lines; CAPS3 kCap3GuestPack).
bool PackOnHere() noexcept;
// Game thread (guest_kit.cpp, before its after-load pass): this world's (`serial`) pack apply has not reported done or failed yet
// (it waits for the world, her stored layout, or its verify). guest_kit waits for it, 10 s at most (gstaterules::bp::KitWaits):
// the apply's capacity recompute would move or delete the grenades the pass just put back.
bool PackBusy(std::uint32_t serial) noexcept;
// Game thread: from the pack's commit until 3 s after its verify (the game's capacity recompute may move pieces off her Sam into
// a locker's slot 0x13, or delete them with no locker near: her own storage move, never a drop or a loss; logged here).
bool PackApplyWindow() noexcept;
// r15 (B2, world_cargo.cpp guest_pack_clean): her stored pack from the host: -1 not known yet (guest_state on, the host takes GST1
// and has not answered her ASK), 0 none (no stored state, no pack in it, or guest_state off / not taken), 1 a stored pack.
int StoredPack() noexcept;

}  // namespace st::gstate
