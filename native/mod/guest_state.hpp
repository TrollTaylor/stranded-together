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
// Debug action "Guest state": 0 status, 1 the guest: compose and send now, 2 the pack customization block logged (read only).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::gstate
