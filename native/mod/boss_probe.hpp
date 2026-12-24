// Round 34 P0a: the boss probe (docs/enemy-sync.md "Round 34 probes", docs/debug-actions.md "Boss probe"). Read only: it answers
// where each boss's damage comes from and what its health meters do, before any boss is synced or buffed.
//
// session.ini boss_probe=1 (default 0), with dev_tools=1 or in a hidden run (else one "[boss] probe OFF" line):
//   * two pass-through MinHook detours, installed at start-up: the damage amount FUN_14298C710 (DI, class, mode) and the stun amount
//     FUN_14298C3D0 (DI). Both prologues are byte-checked first (a mismatch: "[boss] byte check FAILED: <site>", that detour stays
//     out). The original runs first and its value is returned unchanged. Each new return address (the call site) is logged once,
//     up to 64 per function: "[boss] amount site 0x<ret> (ret), attack 0x<id>, class <c> mode <m>, result <r>, bit8 <0|1|-1>"
//     ("stun site" for the stun; its mode is -1), a known consumer named at the end (" (cliff)", " (catcher base)", ...). Every
//     10 s, for each site called in that window: "[boss] amount site 0x<ret>: <n> calls, sum <s>". The hooks only count (atomics
//     in a fixed table); the first sight of a site reads the DamageInfo's attack and its resource's bit 8 (ReadProcessMemory)
//     and formats the line into the deferred log ring (LogLater). A fault inside the hook's own work is caught (SEH), logged,
//     and the probe stops (the detours pass through).
//   * game thread, at 1 Hz: the boss-class actors within 300 m of our Sam (enemy::BossScan, the census's walk):
//     "[boss] vitals <class> actor <id>: <values>"; and every 100 ms the DSGameState bits 15 (BossBattle), 16 (BeatBoss), 32 (WW1),
//     34 (HiggsFight), 42 (the catcher no-damage bit, its name unproven), current | requested, logged on change:
//     "[boss] gs bits now <bits>".
//   * round 35 puppet probe 1 (docs/enemy-sync.md section 33), boss_probe_zero_amount=1 (default 0; hidden runs only, role
//     solo or host; else "[boss] boss_probe_zero_amount=1 ignored: <why>"): the amount detour returns 0 for a Higgs round on
//     our Sam (the return 0x14271C0A1 in Sam's damage receiver; his attacker id / entity in boss_sync's census, else attack 0x58
//     while the census has a Higgs): "[boss] zero amount: attack 0x<id> <amount> -> 0 (by <rule>; ...)" for the first 8, then
//     "[boss] zero amount: <n> amounts on our Sam zeroed in 10 s (<total> since the start; ...)". The only change this probe
//     makes to the game, and only in hidden runs. The site summaries count the amounts before the zero.
// Nothing calls a game function; nothing is written to the game (but the zero amount's return value above).
#pragma once

#include "config.hpp"
#include "game_api.hpp"

namespace st::bossprobe {

// Bootstrap thread, after MH_Initialize (dllmain). Nothing unless boss_probe=1 and the dev tools are on.
void Install(const Config& cfg) noexcept;
// Game thread, every frame (player_sync's tick): the 10 s site summaries, the 1 Hz vitals, the game state bits, the deferred lines.
void Tick(double now_ms, game::Entity* local) noexcept;

// Round 24 (r24), the debug action boss_state (docs/debug-actions.md "Boss state"), game thread; hidden runs only: the game's own
// NotifyBossBattle 0x1433CA0C0 / NotifyBeatBoss 0x1433CA050 (byte-checked), which only ask for the DSGameState bits 15 / 16 (and 58
// off): op 0 both off, 1 BossBattle on and AfterBeatBoss off, 2 both on. No boss, no order. Works without boss_probe=1.
bool StateCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::bossprobe
