# Debug actions (game side)

The in-game menu's game actions and the "Game" readout on its Status tab. Code:
`native/mod/game_actions.{hpp,cpp}` (`st::game`), wired into the menu through
`native/mod/debug_actions.cpp` (action queue, registry, snapshot) and
`native/mod/overlay/overlay_menu.cpp` (layout). See [debug-menu.md](debug-menu.md) for the
menu itself.

**Status: nothing in this file has run inside ds.exe yet.** Every address comes from static
analysis of ds.exe DC (PE timestamp 1706443442, base `0x140000000`) with `tools/re/dsre.py`;
the Ghidra decompiler was not available for this round, so meanings marked *inferred* are
read from disassembly or from the earlier research notes. The first in-game run should go
through the checklist at the end.

## Safety model

DS's crash reporter fires on any access violation in the process, even one the mod
catches, so this code is written not to fault:

* **Game thread only.** Every action is a request the menu queues; `st::debug::OnTick`
  (called from `st::sync::Tick`, the game's main thread) runs `game::ActionsTick` and then
  the queued handlers. Game functions are only ever called from there.
* **Reads never fault.** Game memory is read with `ReadProcessMemory` on our own process
  (fails instead of raising), in the same style as `partner_source.cpp` (`Rd`/`Q`/
  `DecodeGetter`). Objects are validated by vtable or RTTI type before use.
* **Every address is byte-checked once.** On the first tick `game_actions` compares the
  exact ds.exe bytes at each known RVA (table `kChecks` in `game_actions.cpp`). Every global
  and field offset the code uses appears inside one of the checked byte ranges (the
  RIP-relative displacement that loads a global is part of the checked bytes). Then the
  data checks: `PlayerGame` vtable slot `+0xA8`, the `GameWorldTimeState`,
  `DSEchoComponent`, `DSEchoComponentResource` and `DSPlayerParamComponent` RTTI
  descriptors. A mismatch disables only the features that depend on it. The log says:

  ```
  [game] actions: 28/28 byte checks ok; enabled: teleport, unstuck, health, heal, time of day, area, game state, load mask, voice ping; DISABLED: none
  ```

  and, on a mismatch, one `[game] actions: <check> at ds.exe+0x...: bytes differ` line. The
  Status tab shows `Disabled: <feature>: <check>` in red. There is no signature-scan
  fallback: a different ds.exe build fails closed.
* **Per-object checks at call time.** Sam's vtable slots (`+0x78`, `+0x80`, `+0x98`,
  `+0xD8`) must point at the checked DSPlayerEntity functions before the matching action
  runs; the Player object must have the `PlayerGame` vtable; components are matched by RTTI.
* `__try` around each game call stays as a last resort only (a fault there would still
  trigger the crash reporter). A fault disables that feature for the run.

## Diagnostics (Status tab, "Game")

Read every snapshot (2 Hz, every frame while the menu is open), reads only.

| Row | Source | Notes |
|---|---|---|
| game state | `DSGameState` `[0x147BF6E88]`: `+8` current flags, `+0x10` requested by script | Bits named after `EDSGameStateForScript` (RTTI enum `0x144C66648`): 1 TerminalOperation ... 0x40 Cutscene ... 0x400000 Loading ... 0x4000000 Setup ... 0x40000000 DirectIntoPrivateRoom; higher bits are internal, shown as `bitN`. "(stopping event)" = `(+8 \| +0x10) & 0x184F407FEC7F7F` (the mask of `IsStoppingGameEvent` `0x142DD3760`). That the bits equal the enum is *inferred* (high confidence: the Setup bit matches the `+0x5E0 == 2` phase). |
| load phase | `DSGameState+0x5E0` (`0x142E0E950`: `== 2`) | 2 = the post-load "Setup" settle phase. |
| load mask | `GameModule` `[0x147BE6318]` `+0x44C` (u32), `+0x450` (load-reason byte) | Recomputed every frame by `0x142627640`; non-zero = loading/suspended. Bit names *inferred*: 0x2 loading/area change, 0x4/0x8 pending, 0x40 streaming not ready, 0x80 streaming settle, 0x100 scene wait (a used sequence waits for its scene: `0x142627640`; NOT a save, whose path never touches the mask: docs/real-partner-body.md 24.12). |
| area | `[0x147AE90E8]`: if byte `+0xA8` is set, `u16 +0x48` | The read-only fast path of `GetCurrentArea` (`0x14262A860`). Outside an area change the game computes the area through hash lookups, which the mod does not call, so the row says n/a. Values: EDSArea (Area00=0, Area01=100 ... Beach01=600, Frange01=700, Nm01=1100 ..., Empty=65535). |
| time of day | `GameWorldTimeState` = `[GameModule+0x58]` (vtable `0x143F19A00`, RTTI `0x144E6B540`): `+0x20` float hours, `+0x28` day counter (*inferred*), `+0x2C` bool EnableDayNightCycle | `+0x58` and `+0x2C` confirmed by the game's SetTimeOfDay event `0x1435720E0`. |
| health | `[[Sam+0x54C0]+0x2E0]` `+0xC0` health, `+0xC4` max (floats) | Same reads and clamp as DSPlayerEntity GetHealth/GetMaxHealth (`0x1427105E0`, `0x142710F60`, vtable `+0x78`/`+0x80`). |
| player system | `DSPlayerSystem` `[0x147BE7980]` `+0x206D0` bit 0 | Shown only when a pushed transform is pending. |
| teleport | all teleport preconditions except the sequence call | "ready" or the first reason it would be refused. |
| last teleport | the newest teleport and its +2 s verification | |

**Copy diagnostics** (Status tab button, action `copy_diagnostics`): builds a fresh
snapshot on the game thread, writes the text report to the log (`[debug] diag: ...` lines)
and to the clipboard (`CF_UNICODETEXT`). **Log status** (Settings) now also logs the game rows.

## Actions

Each action is one `st::debug::Action` value plus one row in `kRows`
(`debug_actions.cpp`); the handler runs on the game thread and writes one result line,
shown next to the button (result chip) and under Settings > Recent actions, and logged as
`[debug] action #N <label>: [FAILED: ]<text>`.

### Teleport (`teleport`, `teleport_to_partner`)

`game::TeleportLocalPlayer(x, y, z, mode, msg, cap)`; the old three-argument
`TeleportLocalPlayer(x, y, z)` still exists (mode 1, no message). The menu's coordinate
button, saved positions (button and double-click) and "Teleport to partner" use mode 1;
"Snap to ground (x, y)" uses mode 2 with z = 500.

Mechanism: **`PlayerGame::PlaceOn`** `0x142634F00(Player*, const WorldTransform*, int mode)`
(PlayerGame vtable `0x143D5C860` slot `+0xA8`), the function GameModule's own update calls
after every load (`0x14263FA90`: `player->vt[0xA8](player, &entity->xf, ...)`). It sends
MsgDismount to Sam, then `0x14235A010(e, wt, ground, 0)`, which writes the transform under
the entity lock and sends MsgEntityTeleported synchronously to the model and every
component. That message is what keeps the mover (`0x1426A4780`) from writing the old
physics position back, the reason a plain `Entity::SetWorldTransform` on Sam snaps back.

* **Mode 1** (`TeleportMode::place`): ground probe on: a ray from z+2 m to z-2 m (Humanoid
  vt+0x20 `0x143737930`), nearest hit + 0.001; keeps z when nothing is hit. Use when z is
  known.
* **Mode 2** (`TeleportMode::snap_to_ground`): as mode 1, plus `Player+0x16C = 1`; the next
  GameModule update (`0x14263FDD1`) sees it, casts one ray z+2000 .. z-2000 (`0x142644C20`)
  and puts Sam on the topmost surface, then clears the flag once `GameModule+0x44C == 0`.
  Checked in the disassembly: in normal play (suspend mask 0) the snap runs on the very
  next update. It can land on a roof or overhang.
* Sam keeps his current rotation.
* The Player is `[Sam+0x560]` (DSPlayerEntity vt+0xD8 `0x1427115B0`), and must satisfy
  `[Player+0x70] == Sam` (PlaceOn moves `[Player+0x70]`).

Preconditions, all checked right before the call (first failure is the result text):

1. teleport feature enabled (all byte checks above passed);
2. target finite and inside |x|,|y| < 50 km, |z| < 10 km;
3. at most one teleport per 500 ms;
4. a local player exists (`GetLocalDSPlayerEntity`), its vtable has DSPlayerEntity's
   GetPlayer at `+0xD8`;
5. Sam awake: `(Sam+0x88 & 0x100) == 0`;
6. `GameModule+0x44C == 0` (not loading or suspended);
7. `((DSGameState+8 | +0x10) & 0x184F407FEC7F7F) == 0` (no menu, cutscene, knot space,
   fast travel, game over, faint, loading, ...);
8. `DSGameState+0x5E0 != 2` (not in the post-load setup phase);
9. `Sam+0x70 == 0` (no parent entity; *inferred* to mean "not attached to a vehicle");
10. byte `Sam+0x678 == 0` (the game's own `PopWorldTransform` `0x1426E9940` refuses
    otherwise; meaning unknown);
11. Player present, vtable `0x143D5C860`, `[Player+0x70] == Sam`, `[Player+0x16C] != 1`
    (no ground snap pending);
12. `(DSPlayerSystem+0x206D0 & 1) == 0` (no pushed transform; the game's later Pop would
    warp Sam back);
13. `ControlledEntity_ExportedIsBoundToSequence(Sam)` (`0x1434FD620` -> `0x142381700`,
    SequenceComponent `+0x50` under the entity lock) is false. This is the only
    precondition that calls game code; it is skipped by the Status-tab readiness row.

Verification: the call logs where Sam is right after it, then
`[game] teleport check +0.5 s` and `+2 s` lines with Sam's position, horizontal distance to
the target, dz, his flags, the load mask, and whether the entity changed. "ok" means within
3 m horizontally (and 5 m in z for mode 1). The +2 s result is the Status tab's
"last teleport".

GitHub issue #2 (the pure rule `devrules::TeleportCheck`, dev_rules.hpp): a mode 2 snap aimed at the
ray's centre whose landing is still within 5 m of that centre has not found ground (Sam hangs in
the air): the result reads "NOT AT TARGET (in the air)" and logs `[game] teleport: Sam is in the
air ...`. The cutscene follow and the pull use mode 1 (place) for that reason.

Known risks: collision not streamed in at a far target (Sam may fall; mode 2 repeats its
snap while loading), carts left behind, leaving a mission area may fail the mission, an
autosave may follow, the partner sees a jump (the sync snaps beyond 25 m).

### Teleport to map marker (`teleport_to_map_marker`, Player tab and Dev tools page)

Sam on the ground at the player's newest map marker (the map screen's route pins, routes A..E, numbers 0..9), or at the one
picked in the menu's list (the action's v0 = its id + 1, 0 the newest: ids start at 0, run 183504 logged "marker A0: id 0").
"Newest" is the newest on the current map (the largest id among the markers not tagged with another area). Player-tab class: no dev tools needed, any session (host, guest, solo),
the local Sam only, as Teleport to coordinates (it moves only this game's Sam; the partner sees him where he lands).
Code: `dev_tools.cpp` `MarkerGo` / `MarkerTick`, the pure rules in `dev_rules.hpp` (`PickMarker`, `MarkerTargetZ`,
`MarkerAreaOk`, `MarkerWant`, `KnownArea`, `SameMarker`; `st_dev_rules_tests`).

* **Where the markers live** (research round 18, Ghidra): the marker manager global `0x147BFD940` (its accessor
  `0x142F40090` loads it at `0x142F400A9`); `+0x5EF8` the user-marker pool, 50 entries of `0x50` (slot = letter x 10 +
  number), `+0x5F00` the next id. Entry: `+0x10` float x, y, z (Sam's frame), `+0x20` u64 id (placement order: the newest is
  the largest), `+0x2C` bit 0 active, `+0x2D` type (6 = UserMarker), `+0x41` / `+0x42` the game's ground snap pending
  (raycast / heightmap), `+0x43` reached, `+0x4C` letter, `+0x4D` number. Reads only.
* **The ground**: once the game's heightmap query is done (`+0x42` back to 0) the marker's z is the terrain height: Sam is
  placed there (PlaceOn mode 1 at z + 0.5), and placed again if he falls through ground that was not streamed in yet (the
  tracker's fall rule needs a known z). Only while `+0x42` is pending: the topmost ground under x, y (mode 2: the same
  topmost-hit rule as the game's marker raycast). Run `20261124-183504-marker-teleport`: a new marker 175 m away got the
  terrain height (448.92) within 2 s but kept its raycast byte (`+0x41`) set (as did 5 of the save's 7 markers, 1-1.8 km
  away); the topmost ground (then used for it) put Sam at 448.13, within 0.8 m of that z; 1 km away: marker 690.32, Sam
  689.52. Round 18's fix stage switched such markers to their terrain z (mode 1); not run yet.
* **Far markers** go through the `dev_goto` tracker (the same settle / re-place / 25 s rule, `waitworld <s> goto`), so the
  ground streams in before the action reports `settled`. If it times out with Sam more than 5 m below the target (he fell
  through), he is put back where he started (`[dev] goto #n: NOT settled ...: returning Sam to where he started`, then
  `Sam is back where he started`; the goto still reports failed). The menu shows the goto's outcome under the button.
* **dev_goto: the ground and the fall watch** (round 35 S0; `rescue_rules.hpp`). When the tracker finds Sam still, one
  static-layer ray under him (2 m above his feet to 300 m below) decides before `settled`. Ground within 1.5 m below and 1 m
  above his feet: settled. Still at exactly the height PlaceOn was given (its +-2 m probe hit nothing) with the ground further
  below: placed again on it (`[dev] goto #n: no ground under (x, y) at z Z (...): the ground is D m below, placed again on it
  (#k)`). With no ground at all, or no placement left: `[dev] goto #n: no ground under (x, y): Sam hangs at z Z where PlaceOn
  put him after S s (...)`, and he goes back to his start (the goto fails). With no ray, or standing off the placement height
  on something the static ray does not see: settled, with `; the ground unchecked (no ray)` / `; the static ray sees no ground
  under his feet (a structure?)` at the end. For 10 s after `settled`, a fall of 1 s and 8 m puts him back at his start:
  `[dev] goto #n: Sam is falling S s after it settled at (x, y, z): D m in F s, now z Z; putting him back at his start`.
  Run `20261129-110523`: the guest hung at Cliff's z + 0.5 over no ground, was called settled, and fell about 1000 m.
* **dev_drop `<metres>`** (round 35 S0, the test of the guest's fall rescue). Lifts Sam straight up by 5..300 m from where he
  stands, through the raw placement `dev_goto` uses before its ground snap, with no ground snap and no goto tracker or fall
  watch: he falls. Dev tools on and a sandboxed save only (the gate `dev_goto` has); on the guest it runs in her own game
  (`@guest action dev_drop 80`). Refused while a goto runs, in a vehicle, carried, or in a menu / cutscene / load
  (`drop refused: ...`). Log `[dev] drop #n: Sam lifted D m to (x, y, z) (ground at G): he falls` (G the static ray's z under
  him before the lift, or `unknown`), or `[dev] drop #n: Sam NOT lifted D m from (...): <why>`. Scenario
  `two-games-section-fall-vietnam`: she is dropped 80 m, then 200 m, at Cliff's place in Vietnam and `[rescue] fall rescue #n:
  ... placed at the host's position` follows.
* **dev_kill** (round 38, roadmap G31, the test of the guest's open-world down). Sets Sam's health to 0 through the game's
  own health setter `0x1427400F0(status = Sam+0x54E0, 0, mode 0, flag 1)` (flag 1 skips the mission damage stat; at 0 the
  setter asks for PlayerDied, game state bit 42, and the game's own death and Seam follow). World class: dev tools on and a
  sandboxed save only (`RealSaveRefusal`, the gate `dev_goto` and `dev_drop` have), so never on a real save; on the guest it
  runs in her own game (`@guest action dev_kill`). Refused while a goto runs, carried, or in a menu / cutscene / load
  (`kill refused: ...`). Byte checks (feature `kill (test)`): the setter's entry (its first 5 bytes wildcarded: ride_together
  may hook it), its `+0xC0` health write `0x14274019B` and its PlayerDied request `0x1427401EF`, and RecoverFull's call of it
  (`0x14273898E` must reach `0x1427400F0`); a failed check greys the row. The call runs under `__try`; a fault turns the
  feature off for the run (`[dev] kill #n: the health setter faulted: kill off for this run`). Log `[dev] kill #n: Sam's
  health H -> 0.0 / M (the game's health setter 0x1427400F0): he dies`, or `... NOT dead (god mode, or a guard kept him)`
  (with `dev_god` or ride_together's death guard the write is kept from him). Scenario `two-games-guest-down-open`.
  **`dev_kill <h>`** (round 38, G36): with v0 > 0 his health goes to `h` instead, a damage below the current value (else
  `damage refused: ...`); he lives. Same gate, checks and setter (flag 1); log `[dev] damage #n:
  Sam's health 1000.0 -> 400.0 / 1000.0 (the game's health setter 0x1427400F0): he lives`; a fault turns the feature off as
  for the kill. (It was the partner status test, `two-games-partner-status`; that display was reverted at the user's request:
  native UI only; the nametag shows the name only. The scenario is retired.)
* **dev_gameover** `[reason]` (round 38, roadmap G32, the test of the guest's Game Over). Posts the game's own GameOver
  request through the script command DSMissionLogicCommand GameOver `0x1433C9A60(type 1, reason, mission 0, 1, 0)`, which
  hands it to the flow manager `0x14341F840([0x147C0D6C0], ...)`; the reason defaults to 13 (a voidout's: the Seam, the
  voidout cutscenes and the Game Over screen follow, about 90 s before its menu takes input). World class like `dev_kill`
  (dev tools on, a sandboxed save only, never a real save); refused during a goto, carried, out of play, without the flow
  manager, or within 20 s of the last one (`game over refused: ...`). Byte checks (feature `game over (test)`): the
  command's 63 bytes (its two RIP operands wildcarded) plus its `mov rcx` naming `0x147C0D6C0` and its call reaching
  `0x14341F840`. The call runs under `__try`; a fault turns it off for the run. Log `[dev] game over #n: the game's GameOver
  request (0x1433C9A60: type 1, reason R, no mission) posted: the Game Over screen follows`. Scenario
  `two-games-guest-gameover`.
* **dev_faint** `[x y [z]]` (round 38, roadmap G35, the test of a faint's banner and regroup). Posts the game's own Faint
  request, as when MULEs knock Sam out: the flow manager's `0x14341F3D0([0x147C0D6C0], WorldTransform* where he fainted,
  WorldTransform* wake point)`, which posts flow record 5, the Faint flow (gs bit 14, the fade, Sam moved to the wake point,
  the fade in; no knock-down animation, no cargo theft). The wake point is `x y [z]` (z 0: his own z), else the player
  system's own `0x14269B150([0x147BE7980], out, 1)` (its first valid candidate, as Sam's faint state takes it); the game's
  own point is always logged (in the hidden runs it was Sam's own position, 0 m, so the scenario gives one). The game skips
  the request in areas 500 / 510 / 520, in area 600 during a boss battle, during a Game Over flow and while a faint runs. A
  long move ends on the loading screen's "Resume Game" (gs Setup | SystemPause | WaitCloseLoadingScreen bit 41), which waits
  for the player's press: within 120 s of a dev faint, 2.5 s into that wait, the op presses it for the hidden player through
  story_jump's byte-checked OnPressAccept (`storyjump::PressLoadingAccept`; the screen shown, the load done, LoadBusy 0): `[dev]
  faint #n: the loading screen waited for Accept 2.5 s: OnPressAccept called for the hidden player (gs ...)` (or `... the
  Accept is off ...: press it by hand`). World class like `dev_kill` (dev tools on, a sandboxed save only, never a real
  save); refused during a goto, carried, out of play, without the flow manager, or within 30 s of the last one (`faint
  refused: ...`). Byte checks (feature `faint (test)`): the request's entry, its flow record id 5 `0x14341F6EF`, the Faint
  flow's gs bit 14 request `0x1433E5C1F`, the wake point's entry, and Sam's faint state's four operands (`0x1428566B9` the
  player system, `0x1428566C8` the wake point call, `0x14285672D` the flow manager, `0x14285673B` the request call). Both calls
  run under `__try`; a fault turns the feature off for the run. Log `[dev] faint #n: the game's Faint request (0x14341F3D0)
  posted at (x, y, z): wake at the explicit point | the game's wake point (x, y, z), D m away (the game's own wake point:
  (...), D m away | none here)`. Scenario `two-games-host-faint`.
* **dev_fasttravel** `[id] [1]` (round 41, roadmap G57, the test of the fast travel follow). Starts the game's own fast travel as a
  mission script does: `DSMissionLogicCommand FastTravel 0x1433C9A10(id)`, which asks `0x1426303B0` and tail-jumps to the flow
  manager's FastTravel request `0x14341F760([0x147C0D6C0], id)`: flow record 8, the FastTravel flow (its state `0x1433EA4D0`
  asks gs bit 12; the fade; Sam put at the construction point when its area (+0x38) is this one, else an area change through
  `0x14341F2E0`; the fade in). `id` is a construction point id (a delivery point's DeliveryPointLocatorId, `+0x70`); 0 or none:
  the nearest place of this area's place list (`dev_places`) more than 1 km away whose point checks. The flow looks the point
  up with `0x142C57350([0x147BF4960], id)` and uses the result unchecked, so the op makes that lookup first (under `__try`) and
  refuses an id with no point, a point of another area, or an unreadable position (`fast travel refused: point N: ...`). A
  loading screen's "Resume Game" (bit 41) is pressed for the hidden player as dev_faint's, within 120 s. World class (dev tools
  on, a sandboxed save only, never a real save); refused during a goto, carried, out of play, without the flow manager or the
  point manager, or within 30 s of the last one. Byte checks (feature `fast travel (test)`): the command, the request's entry,
  its flow record id 8 `0x14341F7F0`, the flow's gs bit 12 request `0x1433EA4D0`, the point lookup's entry, the command's
  `mov rcx` naming `0x147C0D6C0` and its jump reaching `0x14341F760`, and the flow's own lookup (`0x1433E6053` naming
  `0x147BF4960`, `0x1433E605A` calling `0x142C57350`). Log `[dev] fast travel #n: the game's FastTravel request (0x1433C9A10)
  posted: point <id> '<name>' (x, y, z), D m away (from (...), area A)`. Scenario `two-games-fasttravel-follow`. From the open world it does not complete: in runs `20261204-155036` (a terrorist camp's point, no room) and
  `20261204-160842` (the prepper shelter 'Evo-devo Biologist', point 216, with a room) the game went straight to
  `PrivateRoom|FastTravel|Loading|SystemPause|DirectIntoPrivateRoom`, then stayed black in `PrivateRoom|FastTravel|Setup|DirectIntoPrivateRoom`
  for 90 / 140 s (the flow travels through the destination's private room: its first state hands the point to `0x1426B99C0`,
  which keeps the point's `+0xC0` as the room, `0x1FFFFF` none). So the op refuses unless forced (`dev_fasttravel <id> 1`; the
  game must then be closed), takes only a point with a room (`+0xC0`), and its automatic pick takes delivery bases, prepper
  shelters and safe houses (place types 0..4).
  Without the `1`: `[dev] fast travel refused: from the open world the game's flow stays black in PrivateRoom|FastTravel|Setup ...`.
* **Refusals** (the result line; the button is greyed with the reason as its tooltip): `no map marker: place one on the map
  screen first`; `map marker C0 is on another map (the Eastern Region (Area01)); you are in the Central Region (Area02)` (the
  in-memory area is always 0xFFFF: the mod tags each pool slot's marker, its id and place, with the area it first saw it in,
  and tags it again when another marker sits in that slot (ids restart per save); a marker loaded from a save made in another
  area is not known as foreign: the fall-back above is the safety net); GetCurrentArea's 0xFFFF counts as unknown (allowed);
  the marker feature off when a byte check failed; the teleport's own refusals (on a vehicle, loading, a menu open: the
  placement gate; the Player tab's button greys with it).
* **Cost**: the 2 Hz marker list (a 4 KB pool read, GetCurrentArea, Sam's position) runs only while the menu shows the button
  (the overlay's GetMarkerView asks for it, 1.5 s); otherwise a light pass every 5 s reads the pool and calls GetCurrentArea
  only for a marker it has not tagged yet, so a marker placed while the menu is closed still gets its area.
* **The game's side effect**: reaching a one-marker route removes it ("Marker C removed", as when Sam walks there); a marker
  of a longer route is marked reached and stays. The mod copies the position before the teleport.
* **Byte checks** (`dev_tools.cpp kMkSites`, `[dev] map markers: 13/13 byte checks ok; teleport on, test add on, remove on`): the
  accessor and its RIP target `0x147BFD940`, the add body (`+0x5EF8`, letter x 10 + number) `0x142F22D00`, its id write
  (`+0x20` from `+0x5F00`, `+0x2C`) `0x142F22DBE` and field writes (`+0x10 +0x41 +0x42 +0x43 +0x4C +0x4D`) `0x142F22E02`, a
  pool walk's type test (`+0x2C` bit 0, `+0x2D` == 6, `+0x20` id) `0x142F36783` (teleport),
  GetCurrentArea `0x14262A860` (teleport and test add); the add wrapper `0x142F22C90` with its call to GetCurrentArea at
  `0x142F22CB7`, the new-route letter `0x142F29320`, the next number `0x142F29430` (test add only); round 41: the user marker
  remove `0x142F378B0` (`+0x2C` bit 0 cleared, vtable `+8`, `+0x5F08 |= 4`; its RIP target the manager global; the partner
  marker only, "Partner map" below). A mismatch turns off
  only the marker feature (`[dev] map markers: byte check FAILED: <site>`).
* **Hidden tests** cannot use the map screen (a "new ranked event" popup blocks it): `dev_marker 1 <m east> <m north>` adds a
  marker through the game's own add exactly as the map screen does (new route letter, next number, add with snap = 1,
  reached = 0; hidden runs on a sandboxed save only, it changes the seeded save's copy). The guest side (a two-games run)
  is not run: the code moves only the local Sam, as in solo. Scenario `tools/testenv/scenarios/marker-teleport.txt`.

### Unstuck (`unstuck`)

Teleports (mode 1, same preconditions) to the safe ground transform the game itself keeps in
`DSPlayerParamComponent` = `[Sam+0x54C0]` (RTTI `0x144BC89D0` checked): transform A at
`+0x81F0` (pos, rotation at `+0x8208`) valid when byte `+0x7F73 & 0x20`, transform B at
`+0x8230` (rotation `+0x8248`) valid when `& 0x40`. The choice mirrors the game's picker
`0x1427A4A40` (B, unless A is valid and nearer to Sam), which its "return to safe
position" warp `0x1426EA4B0` uses. Reads only; the picker is not called.

Not a "last safe ground" trail (research round 18, static only, not run): the only writer of A and B, `0x1428097C0` (per
update), clears both bits every update and sets them only while Sam is inside a game zone found by `0x142E35220` (zone kind
0x0F for A, 0x16 for B): B is the nearest designer locator of that zone, A Sam's current transform (or a near locator).
Outside those zones Unstuck says the game has no safe position; inside one it can return Sam's own spot. So it does not get
Sam out of a structure; the place teleport now lands beside it instead (`dev_place`, Dev tools below).

### Heal (`heal`, Player tab)

`Entity_ExportedHeal` `0x142361BD0(Sam, amount)` -> `0x14234C310`, which builds the heal
message and calls Sam's vt+0x98 = `0x142713AE0` -> `0x1427023C0(healthObject, amount, ...)`.
Checked: Sam's vt `+0x98`, `+0x78`, `+0x80`. Preconditions: steps 4-8 and 13 of the teleport
list, plus `DSPlayerSystem` `[0x147BE7980]` and `[0x147C0AFF8]` non-null: the gate
`0x1426A05F0` that `0x1427023C0` calls dereferences both (`+0x206D1`, `+0x8170C`) without a
null check. The button heals to max (`amount = max - health`); "already at full health" counts as
success. The result reads health before/after. The game itself may refuse (inside
`0x1427023C0`, DSPlayerSystem state `0x1426A05F0` and game-state bit 25); the result then
says "unchanged". Effect untested.

Round 42 (M8 G66): **off on the host's real save in a host_save session** (below, "The Player tab in a co-op
session"): the result says `heal off on the host's real save (a host_save session): ...` and the game is not called.

### Time of day (`set_time_of_day`, `set_day_night_cycle`, Player tab)

* Slider + **Apply**: `GameWorldTimeState::SetTimeOfDay` `0x143631F90(tod, hours, 0.0)`,
  transition 0 = instant (pure arithmetic on `+0x20/+0x28/+0x30/+0x34`; handles the day
  rollover). The game's SetTimeOfDay event `0x1435720E0` calls the same function. Hours
  must be in [0, 24); the result reads the new value back.
* **Freeze time**: writes byte `+0x2C` EnableDayNightCycle (0 = frozen) with
  `WriteProcessMemory` and reads it back. The game may set it again on its own (scripted
  events); the Status tab shows the live value. Whether a frozen cycle also stops weather
  or sky updates is unknown.
* Both are **refused when this game plays on its real save** (`dev::RealSaveRefusal`:
  `automation::SavesRedirected()`, the hidden-run real-save override counting as a real
  save): the world time may be kept by a save, so it follows the dev tools' real-save rule
  (dev_rules.hpp) from every tab, with or without the dev tools on. The result line says
  `time of day refused: this game plays on its real save ...`.
* Round 42 (M8 G66): also **off on the guest while weather sync applies the host's sky** (`bt_weather=2` with `bt_sync`
  2, the defaults): `time of day off on the guest while weather sync applies the host's sky (bt_weather=2): her time change
  would fight it` (`day/night cycle off ...` for Freeze time).
* Round 48 (M14 G115): also **off on the guest while time sync follows the host's clock** (`time_sync=1` with `bt_sync`, the
  defaults; bt_clock steps her clock to his within seconds): `time of day off on the guest while time sync follows the host's
  clock (time_sync=1): her time change would be undone`. With both on (the defaults) the weather reason above shows first.
  The host's own set (on a sandboxed save) reaches her through WXCLK (coop-session.md "The host's clock of day").

### The Player tab in a co-op session (round 42, M8 G66; `player_tab_rules.hpp`)

The debug menu is on by default in real sessions, so its Player rows reach the host's real save. One pure rule
(`ptabrules::Off`, unit-tested in `st_player_tab_rules_tests`) decides each row; `debug::PlayerRowOff` feeds it the session
(`debug::SetPlayerTabSession` at boot: the role, `host_save`, `bt_weather`, `bt_sync`, round 48 `time_sync`) and the live save state
(`dev::RealSaveRefusal`, the hidden-run override counting as a real save).

| Row | Off when | Reason (the row's text and the refused action's result) |
|---|---|---|
| Heal | a host_save session (role host or guest) on a real save: the host's own | `off on the host's real save (a host_save session): heal only on a sandboxed save (the guest's copy, the Local test)` |
| Time of day, Freeze time (Player tab; the Dev tools page's Dawn / Noon / Dusk / Night) | any real save | `refused: this game plays on its real save ...` (as before) |
| the same | the guest (role 2) with weather sync at level 2 (`bt_weather=2`, `bt_sync` 2) | `off on the guest while weather sync applies the host's sky (bt_weather=2): her time change would fight it` |
| the same (round 48, M14 G115) | the guest (role 2) with time sync on (`time_sync=1`, `bt_sync` >= 1) and weather sync below level 2 | `off on the guest while time sync follows the host's clock (time_sync=1): her time change would be undone` |
| Teleport to partner | never (both games, any session) | |

Outside a host_save session (solo, echo, an own-save pair) Heal stays as it was. The guest's sandbox copy keeps Heal; the
host keeps Heal and time on a sandboxed save (the Local test, a hidden run). The menu draws an off row disabled with the
reason in amber as its own text (the Player tab's Heal button, the Time of day block, the Dev tools page's time buttons);
`log_status` / Copy diagnostics add `health row (Heal): allowed | <reason>` and `time rows (time of day, Freeze time):
allowed | <reason>`, and `dev_status 0` logs `[dev] status: time of day: ...` and `[dev] status: heal: ...; teleport to
partner: allowed`. The weather rule reads session.ini, not the live link: a guest whose weather sync is not applying yet
(no host hello) still has the time rows off. Scenario: `two-games-player-rows` (hidden-testing.md "Round 42 G66").

### Body chain (`body_chain`, Partner tab; round 13)

The host's partner body chain (real, hologram, marker, echo; docs/real-partner-body.md section 53). `action body_chain 0` logs
`[sync] body chain: body '<body>' (pos n of m), present 0|1, state <s>; last fallback: <why>; starved 0|1; climb: tries n, next
in s, total n, <may climb | why not>; real refused n (transient n, failed loads n of '<id>'), test fails left n; holo rejected n
(timed out twice n), items with timeouts n, test fails left n; this game stopped 0|1; partner stopped 0|1 (activity <a>),
character known | not known; keys body_wait_stopped=.. body_pause_defer=.. body_recover=.. body_ui_hold=..` (`body_ui_hold` since round 17). Hidden runs or `dev_tools=1`
only (refused otherwise):

| Op | What it does |
|---|---|
| `1 <real n> [holo n]` | The next n first-partner real loads and holo n hologram loads (default 3 when real n is given) end as a load timeout at their first poll, through the same teardown and `LoadFailed` / timeout count as a real timeout (`[real] body '<key>' did not load (test: body_chain 1, n more)`). `1 0 0` clears both. The user's cascade without a pause. Since the round 13 review a failed load refuses the body at once (transient with body_recover=1), so `1 6 3` uses two real failures (her character, then 'sam'); the rest wait until `1 0 0`. |
| `2 <ms>` | This game's live poses say stopped (kPoseStopped, activity system pause) and carry no joint frame (STJ1) for ms: a long paused or loading partner, simulated, for the other game. `2 0` ends it. |
| `3` | The receiver forgets the partner's character as a new link session does (`g_peer_body`, the frame ring; the body removed); the chain position is kept. With `2` on the other game: the user's state of a late join whose character is not known yet. |
| `5 <ms>` | This game counts as stopped for the partner body only (body_pause_defer's gate, the load clocks, the climb's block) for ms; the game itself runs and nothing is sent. It does not prove that a real pause menu stalls the game's streaming. |
| `7` | Round 17 (R1, docs/real-partner-body.md section 56): the first partner's body removed and its load started at once (`[sync] body chain test: the next partner load is realized only once our Sam is asleep (body_chain 7, at most 10 s)`); realbody does not poll that load's spawner while our Sam is awake, until he is asleep (open a terminal UI right after) or 10 s have passed, then PollSlot runs as always (`[real] body_chain 7: realize of '<key>' processed with our Sam asleep`, or `the load was not done when our Sam fell asleep`). The race of a load started on a terminal UI's wake-up and realized after Sam fell asleep again, made deterministic against the real Validate. Refused when the chain is not at 'real'. |

Scenarios: `two-games-body-recover` and its keys-0 twin `two-games-body-recover-off` (hidden-testing.md "Round 13: the
hologram report"); `two-games-body-terminal` (op 7; hidden-testing.md "r17: B1").

### Perf (`perf`, Tools tab; round 17)

The mod's own cost on the game thread (perf_cost.hpp; R3, a tester's stutter while hosting). Log only, no UI; any game, no
partner needed. With `perf_log=1` (default) the same lines come by themselves: `[perf] machine: CPU '<brand>', <n> logical; mod
read <x> us per call (2000-call mem::Rd bench); timer <q> us per call (2000-call QPC bench)` once 5 s into the first world, and
every 60 s in the world `[perf] 60 s: mod tick mean <ms>, max <ms>; ticks over 2 ms: a, over 4 ms: b, over 8 ms: c; frames over
20 ms: d, over 33 ms: e (mean f ms, max g ms); slow modules: <module> (n calls over 2 ms, mean X us, max Y ms), ... | none`,
then `[actidx] 60 s: <n> generations; actor_index=..; generation ..; last pass .. ms (period .., overrun .., max age ..); reads
per tick mean .., max ..; its tick mean .. us, max .. us; resets ..; uses / fallbacks: etarget a / b, esync .., esync camps ..,
census .., carriers .., bots ..`. In hidden runs a third line names the ten modules with the largest max (`[perf] 60 s modules
by max (hidden runs): ...`), a fourth the spread (`[perf] 60 s spread (hidden runs): mod tick p50 .. p95 .. p99 .. ms; frame p50 ..`). A timer over 0.5 us per call turns the per-module timers off for the session (`slow modules: not
timed`).

| Op | What it does |
|---|---|
| `0` | The current window now: `[perf] now (<s> s): ...` (the same format, since the last minute line), the hidden-run module list, and `[actidx] now: ...`. |
| `1` | The machine benches again: `[perf] machine (the perf action): ...`. |
| `2` | A new window from now on (a scenario's next minute line then holds nothing older). |

Scenarios: `perf-host-alone`, `perf-two-games` (hidden-testing.md "r17: B2").

### Cut requests (`cut_req`, Tools tab; round 18)

The game's cutscene request maps (cut_follow.hpp `CutReqCommand`; coop-session.md "The dead copy (r18)"). Any game; op 0 reads
only.

| Op | What it does |
|---|---|
| `0` | `[scene] cut requests: Cutscene n (0x<id> ref r owner <network guid / none>, ...); InGameCutscene m (...); gs cur 0x.. req 0x..`: the mission system's Cutscene (`+0x70`) and InGameCutscene (`+0xB0`) request maps, each id's refcount and the network or entity that owns it (none: nothing alive raised it). `unread (a byte check)` when story_jump's dead copy feature is off. |
| `1` | Hidden runs or dev tools, the guest: the dead-copy escape's act now on her current followed copy (its leaked ids dropped, the fade lifted, the follow ended, the resync asked). Refused when `scenerules::CutDead` would not act (a root or binding here, a terminal / menu state, no copy of hers). |
| `2 [1]` | Round 19 (B2): hidden runs or dev tools, any game in a world: raise the stand-in Cutscene request 0x5354DEAD (DSNotifyStartSequence with a 0x28 stand-in object, as `cut_dead_test`): `[scene] cut requests: test request 0x5354DEAD raised (DSNotifyStartSequence with a stand-in; gs cur 0x.. req 0x..)`. Her game then stays in its cutscene state after her followed copy ends (the tester's stall after a refused order completion), for `scenarios/two-games-cutscene-next-plan.txt`. `2 1` also makes the test black fade, refused while a sequence plays here (`the test black refused: a sequence plays here`). Refused out of a world, in a load / setup / area change, with the request maps unread, or when it is raised already. |
| `3` | Round 19 (B2): hidden runs or dev tools: drop the stand-in 0x5354DEAD through the game's own DSNotifyEndSequence (refcount + 1 calls) and lift a black fade: `[scene] cut requests: test request 0x5354DEAD dropped | still held | NOT dropped (k call(s))[; the fade lifted]`. The way out of a `cut_req 2` by hand. |

Scenarios: `two-games-cutscene-dead-copy`, `two-games-cutscene-dead-skip`, `two-games-cutscene-dead-quit` (hidden-testing.md
"r18: B1 the dead copy"); round 19 B2 (ops 2 / 3, the stall rescue `cut_stall_rescue`; coop-session.md "The host's
chained sequence (r19)"): `two-games-cutscene-chain-knot`, `two-games-cutscene-next-plan` (hidden-testing.md "r19: B2").

Round 18 B2: every `story_cut` play (and every followed copy) also logs the read-only `[story] cut probe (row r, start|end): ...`
lines (coop-session.md "The cremation probe (r18)"), and with `cut_dead_escape=1` a `story_cut` copy that ended unbound with no
root and left a new request id has that id dropped and a black fade lifted 2 s later (`[story] cut play NAME (row R): the dev
copy died ...`, then `dev copy cleared ...` or `the dev copy NOT cleared ...`; no quit for a dev tool). Scenarios:
`two-games-cutscene-follow-cremation`, `two-games-cutscene-follow-cremation-bag` (hidden-testing.md "r18: B2").

### Voice ping (`voice_ping`, Partner tab)

`DSEchoComponent::Play` `0x142BBF3A0(comp, idx, tableSel=0, delay=0.05)` on the partner
entity's echo component: one voice line (with subtitle) from the partner's position. The
partner pointer is the live one from `sync::FillDebugSnapshot` (the Partner tab's entity; 0
when there is none). Before the call:

* the entity is readable, components `[e+0x90]` count 0..512, data `[e+0x98]`;
* a component with RTTI `DSEchoComponent` (`0x144C23EC0`) whose owner `+0x48` is the entity;
* its resource `+0x30` has RTTI `DSEchoComponentResource` (`0x144C23E00`);
  `EchoSentenceResources` count `i32 +0x20` in 1..4096 and the chosen entry of `+0x28`
  non-null. **The game's update reads `data[0]` with no check when the count is 0** (it
  would fault), hence this check;
* state `+0x64` in 0..3, `DSGameState` and `GameModule` non-null (Play dereferences both).

Play returns 0 (and changes nothing) when the game state blocks talking
(`G & 0x184F407FEC7F7F`, or the GameModule loading check, unless bit 25); the result then
names the blocking state flags. Line index: `Request.i` = line number from 1, 0 = next in
turn. A sleeping partner (flag 0x100) accepts the request, but its component update
probably does not run; the result says so. The partner may be a non-echo entity (for
example the welcome hologram): then it reports "no DSEchoComponent". With a hologram or
marker body and `partner_voice=1`, the echo that talks is player_sync's separate voice
entity, which this accessor does not expose, so the ping reports "no DSEchoComponent" there
too (needs a player_sync accessor for the voice entity).

### Hologram catalog and clip survey (`holo_catalog`, `clip_survey`; no buttons, scenarios only)

* `action holo_catalog <start> <count> [distance_m]`: spawns the collectors DB's Type 4 and Type 20 items one at a time in front of Sam. Each item is logged, screenshotted (`holo-<HashId>.png`) and removed (`native/mod/holo_catalog.cpp`).
* `action clip_survey`: logs every loaded animation clip that has root motion or a walk-like name, and marks the clips that fit Sam's skeleton.

Both use only the partner hologram's byte-checked spawner calls and ReadProcessMemory reads. What they found is in [character-catalog.md](character-catalog.md).

### Animated-body census and pose memory (`anim_census`, `pose_dump`, `pose_scan`, `look_at_body`, `snap_teleport`; scenarios only)

`native/mod/anim_census.cpp`. Reads only (ReadProcessMemory), except the byte-checked teleport.

* `action anim_census <radius_m> <tag> <scan>`: every world-list entity with an AnimationManager, a Humanoid type, AIEntityType Humanoid or a 77-joint skinned body (type, resource, components, skeleton, animation manager, flags, position), the akukan Sam resource, then optionally a worker-thread memory scan (bit 1: AnimationManagers/Humanoids outside the world list; bit 2: every `DSDeliveryPointInfoResource` and MULE camp locator with its world position). Ends with `[census] done tag=<tag>`.
* `action anim_census -13 <tag>` (round 35 P): the nearest boss's body only (`enemy::BossActors`: Cliff or Higgs), so a run can read
  Cliff's joint count and layout: `[census] boss tag=<tag>: id <id> cliff|higgs entity <p> at <d> m`, the census's body lines
  (`[census]   anim ...; skeleton <p> (<n> joints, layout <hex>, ...)`), `[census] done tag=<tag> (boss)`; with no boss known
  `[census] boss tag=<tag>: no boss known (the boss census has none)` and the action fails.
* `action pose_dump <tag> <frames> <delay_ms>`: Sam's (tag >= 1000: census body tag-1000) AnimationManager, its resource, SkinnedModel and model resource plus the buffers they point to, on consecutive ticks, to `automation\out\pose-<tag>-<n>.bin`.
* `action pose_scan <tag>`: worker thread; world-space float/double triples near Sam and references to his Skeleton, to `posescan-<tag>.bin`.
* `action look_at_body <index> <distance>`: teleport (mode 1) so census body `index` stands `distance` m ahead of Sam.
* `action snap_teleport <x> <y> [z]`: PlaceOn mode 2 (snap to the topmost surface).

Scenarios: `anim-census-discover`, `anim-census-mule`, `anim-census-tour`, `anim-census-tour2`.

### Enemy census (`enemy_census`; enemy sync P0, [enemy-sync.md](enemy-sync.md) section 3)

`native/mod/enemy_census.cpp`. Reads only (ReadProcessMemory) and nothing is written. The walk calls no game function; only
our own Sam's entity and place come from the mod's usual guarded getters (GetLocalPlayerEntity, EntityGetWorldTransform).

* `action enemy_census <tag> [radius_m] [flags]`: walks the game actor registry `[0x147BBB8C0]` and the NPC manager's GUID
  maps `[0x147BF29B8]`. One summary block (actor counts by id type and by class, the NPC map by kind, the MULE manager's
  members and killed records, two fingerprints: `ids` over the sorted type-1 actor ids, `guids` over their sorted GUIDs), then
  one line per MULE / Demens / warrior actor (id type 1), nearest first: id, class, state (2 = its entity is in the world),
  GUID, NPC kind, place (`xf` = the actor's own transform at +0x28, `ent` = its entity's), heading, distance, entity (dead
  flag, how far the entity stands from the actor's transform), low-LOD byte, and for a `DSMuleGameActor` its alert (+0x110)
  and flag words (+0x120, +0x124, +0xEA4). `radius_m` (default 0 = all) limits the per-enemy lines; flags bit 1 adds one line
  per actor of every other type, bit 2 the MULE manager's killed records (raw, 0x28 bytes each). Ends with
  `[enemy] census done tag=<tag>`.
* Round 34 P0a, dev tools only (`dev_tools=1` or a hidden run; otherwise one line
  `[enemy] census tag=<tag>: flags 4 / 8 need dev_tools=1 (or a hidden run): left out`):
  * flags value 4, components: for at most 40 actors (boss classes first, then the nearest), the entity's component list
    (count at +0x90, list at +0x98, at most 256): `[enemy] census tag=<tag>: actor <id> <class> entity <p> comps <n>: <list>`,
    each entry `<RTTI name> 0x<vtable>` plus ` [getter <class>]` when vt[0] is a known damage class's GetRTTI getter (a list over
    1500 characters goes on in `[enemy] census tag=<tag>: actor <id> comps (more): <list>`); then
    `[enemy] census tag=<tag>: components of <n> actors (<c> candidates, <b> with a boss class; flags <f>)`.
  * flags value 8, boss vitals: `[enemy] census tag=<tag>: vitals <class> actor <id>: <values>` for a DSCliffGameActor
    (`life <+0x160>/<DSCliffConfig +0x20 or ?> m160 m164 m168 s1F4 f1F8 s1FC`; round 35: +0x160 is his life, +0x168 his
    endurance), a DSHiggsGameActor (`phase154 health158 b174`), a DSCatcherBaseComponent
    (`health13C max138`), a DSCatcherTitanDamageComponent (`p880 set|null <type> health max scale8E0 cap8E4 queue50`), a
    DSCliffDamageComponent (`queueA8 actor60 <type>`), a DSHiggsDamageComponent (`queueB0`), a DSCatcherQuadDamageComponent
    (`present (no vitals known)`). An unreadable or non-finite value reads `bad`. The offsets are from the decompile, not yet
    seen in a run.
  * The 9 classes (Cliff / Higgs / Titan / Quad / warrior / MULE damage components, the catcher base, the Cliff and Higgs
    actors) are byte-checked once: the vtable's vt[0] is the class's GetRTTI getter (`48 8D 05 rel32 C3`) and the RTTI's name is
    the class's; a class that fails is left out: `[enemy] census byte check FAILED: <class> (vtable 0x.., getter 0x..)`;
    then `[enemy] census boss classes: <n>/9 byte checks ok`.
* Byte checks on first use (18 sites and 4 RIP globals, docs/enemy-sync.md 3.2): a core mismatch (registry, NPC maps) turns
  the census off with one line; a mismatch elsewhere only drops that field.

Scenario: `two-games-enemy-census` (the T0 run).

### Actor census (`actor_census`; round 37, roadmap G28)

`native/mod/actor_census.cpp`, keys and summary in `native/mod/actor_census_rules.hpp` (ctest `st_actor_census_tests`). Reads
only (ReadProcessMemory): nothing is written and no game function is called. Not a dev tool: no tier gate, like `enemy_census`.
Its row is **Actor census** on the Tools tab.

* `action actor_census <tag> [kinds] [radius_m]`: kinds is a bit mask (1 delivery bots, 2 floating carriers, 4 world cargo;
  0 or nothing = all); `radius_m` (0 = all) limits only the per-item lines, never the counts or the CRCs.
* **Bots and carts**: the game actor registry `[0x147BBB8C0]` (taken from the enemy census's byte-checked walk,
  `enemy::CensusRegistry`), each actor matched by its exact vtable: `DSDeliveryBotGameActor` `0x143DC2790`, `DSCartGameActor`
  `0x143D5F5F8` (`DSBaggageGameActor` `0x143DD97D8` is only counted). One line each:
  `[census] tag=T bot|cart NNN id 0x.. <class> state S key K at (x, y, z) hdg H, D m; locator none|yes guid <hex|->`.
  The actor's locator is GameActor `+0x18` (the spawn request's `+0x48`, stored by `0x1422F7BBF`; the registry keys its own
  map `+0x4C0` by that locator's 16-byte ObjectUUID at `+8`, `0x1422FB3E0`). Key: `g:<32 hex>` when the locator has a GUID,
  else `p:<class>@x,y,z` (the place on a 1 m grid).
* **World cargo**: the baggage manager `[0x147BF4968]`, pieces at `+0x20 + i * 0x240` (i < 7832, the array ending at the list count `+0x44D620`; `+0x21` != 0 in use), read
  in chunks of 256. Per piece: the list item `+0x28` (a `DSGameBaggageListItem`, its NameCode at `+0x34`), the place `+0x38`,
  `+0x80` and the holder `+0x90`, the order `+0xB0`. One line each:
  `[census] tag=T cargo NNNN idx I code C key K at (x, y, z) D m; state A/B held H holder K0/K1[ order]`. Key: `c:<code>:h<slot>`
  while Sam holds it (`+0x80 == 1`; the slot is the holder's byte `+1`), else `c:<code>@x,y,z`. Run `20261203-231138`:
  `+0x80` equals the holder's kind byte (holder `+0`) for every piece: 0 none (116 pieces), 1 Sam (22, slots 1..17), 6, 7, 8, 9
  the world's own holders (183, 951, 183, 109), 3 a vehicle (1), 11 and 15 (2 each); two pieces have a list item of another
  class and read `code 0` (`(list item not a DSGameBaggageListItem)`).
* Per kind one summary: `[census] tag=T bots N (GUID g, no place p), crc 0x.., duplicate keys d` (carts the same;
  `cargo N (held h, no place p), ...`). The CRC is CRC-32 over the sorted keys, each followed by a 0 byte: two worlds with the same
  set read the same CRC. Then `[census] tag=T registry: ...`, `[census] tag=T baggage manager: N pieces in use (n not held,
  h held by Sam: by slot s:n ...; by +0x80 holder kind k:n ...), o with an order, x with an odd list item` and
  `[census] actor census done tag=T (bots N, carts N, cargo N; L lines; Sam (x, y, z); t ms)`.
* Byte checks on first use (`[census] actor census byte checks: n/12 ok; bots and carts ok|OFF, cargo ok|OFF (classes n/3)`):
  the spawn's locator store `0x1422F7BBF`, the registry's locator map `0x1422FB41F`, the transform getter `0x141A87230`; the
  baggage walk `0x142CD1380` (its RIP global must be `0x147BF4968`), the list item read `0x142CD1F60`, the place read
  `0x142CA8F10`, the held / holder read `0x142CD9107`, the order getter `0x141FFF050`; each class once (vt[0] is its GetRTTI
  getter `48 8D 05 rel32 C3` and the RTTI's name is the class's). A failed site logs `[census] byte check FAILED: ...` and drops
  its kinds (`[census] tag=T <kinds>: not read (off (a byte check failed))`).
* Ids are never a key: they number a world's spawns in order and differ between two loads of one save.
* **Collectibles: not built.** The `CollectableManager` exports are stubs (`0x141920DC0`, `0x1418E9B10`); the memory chips are
  `DSCollectibleLocator` / `DSCollectibleConfig` with no registry actor class and no decoded manager, so there is nothing
  byte-checkable to walk yet.
* Comparing two worlds: `python -I tools\testenv\actor-census-compare.py build-testenv\runs\<run>` (docs/hidden-testing.md
  "Round 37 G28"). Scenario: `two-games-actor-census` (a probe).

### Boss probe (session.ini `boss_probe=1`, default 0; round 34 P0a, [enemy-sync.md](enemy-sync.md) "Round 34 probes")

`native/mod/boss_probe.cpp`. Read only; no button and no action. With `boss_probe=1` and the dev tools (`dev_tools=1` or a
hidden run); otherwise `[boss] probe OFF: boss_probe=1 needs dev_tools=1 (or a hidden run)`.

* Two pass-through MinHook detours, installed at start-up: the damage amount `FUN_14298C710(DI, class, mode)` and the stun
  amount `FUN_14298C3D0(DI)` (both return a float). Each prologue is byte-checked first; a mismatch keeps that detour out:
  `[boss] byte check FAILED: the damage amount FUN_14298C710 at 0x<addr>` (or `the stun amount FUN_14298C3D0`); a hook
  that MinHook refuses: `[boss] the <amount|stun> detour not hooked (<MinHook status>)`. Then
  `[boss] probe on: byte checks <n>/2 ok; amount detour in|OUT, stun detour in|OUT; vitals at 1 Hz within 300 m, gs bits 15/16/32/34/42 on change (read only)`.
* The original runs first and its value is returned unchanged. Each new return address (up to 64 per function) is logged once:
  `[boss] amount site 0x<ret> (ret), attack 0x<id>, class <c> mode <m>, result <r>, bit8 <0|1|-1>[ (<name>)]` (`stun site`
  for the stun, class -1 and mode -1: it takes the DamageInfo only). Known consumers are named: for the amount cliff, catcher
  base, catcher desc, titan, mule, warrior; for the stun cliff, mule, warrior.
* Every 10 s, for each site called in that window (the calls before the first game-thread tick are not counted): `[boss] amount site 0x<ret>: <n> calls, sum <s>[ (<name>)]`. A full table:
  `[boss] amount sites: the table is full (64 sites): <n> calls from other sites not counted so far`.
* Every 100 ms, on a change, the DSGameState bits (current | requested):
  `[boss] gs bits now BossBattle <0|1>, BeatBoss <0|1>, WW1 <0|1>, HiggsFight <0|1>, bit42 <0|1>` (each with ` (requested)`
  when only requested). Bit 42 is PlayerDied (round 35 S0: the player's death state 0x1428FD570 sets it; `bossrules::kGsPlayerDied`,
  once read as a catcher no-damage bit).
* At 1 Hz, the boss-class actors within 300 m of our Sam (the census's walk, `enemy::BossScan`: the whole registry every 5 s,
  between only the actors that showed a boss class then; the first full walk's cost once:
  `[enemy] boss scan: a full registry walk took <ms> ms (<n> actors, <k> with a boss class); every 5 s, the boss-class actors alone between`):
  `[boss] vitals: <n> boss-class entries within 300 m (was <m>)` on a count change, then one line per entry each second:
  `[boss] vitals <class> actor <id>: <values>, <d> m` (the values as the census's flags 8). With the census off:
  `[boss] vitals off: the enemy census is off (its byte checks)`.
* A fault in the hook's own work: `[boss] probe FAULT in the <amount|stun> detour: the probe stopped (the detours pass through)`, then
  `[boss] probe stopped after a fault: no more summaries, vitals or bits`.

Scenarios (probes, hidden): `boss-probe-ww1`, `boss-probe-beach`, `boss-probe-catcher`, `two-games-boss-probe-ww1`.

### Shared Cliff (`boss_hit`, `boss_hit_send`, `boss_share`; session.ini `boss_share=1`, default on, with `boss_shared_classes=cliff`; round 35 S1, [enemy-sync.md](enemy-sync.md) "Round 35 S1: shared Cliff")

`native/mod/boss_share.cpp` (`bossshare::HitTest` / `HitSend` / `Status`). Rows on the Tools tab ("Boss hit", "Boss hit send",
"Boss share"). The two hit actions need a hidden run or `dev_tools=1` (else `hidden runs or dev_tools only`).

* `boss_hit <attack | 0> [count]` (the host, or solo in a hidden run; count 1..50, default 1; attack 0: 0x47): credited hits on
  this game's Cliff (the shared pair's, else the nearest of `enemy::BossActors`) with the host's own apply code
  (`ecombat::BossApply`: the HIT apply's direct path, the credit stamp, serial `0x5B......`), 150 ms apart, at his chest (1.2 m
  above his root), gated exactly as her relayed hits are (`bshare::HitGate`: dead, phase 3, asleep or hidden, beyond 8 m, the
  attack, the values, 10 a second, lethal per `boss_hits_lethal`). Each logs once his life moves, or after 600 ms at the latest
  (his life read back):
  `[boss] hit test #n cliff XXXXX attack 0x..: applied (life a -> b)` or `[boss] hit test #n cliff XXXXX attack 0x..: refused
  (<why>[: <the apply's reason>])`. The buff's `[enemy] boss scale id ...` line follows an applied hit when the buff is on.
  Refusals: `boss sync is off here`, `the guest sends (boss_hit_send)`, `the apply path is off (enemy_hits, its byte checks, a
  stop)`, `no Cliff here`.
* `boss_hit_send <attack | 0> [count]` (the guest, her Cliff copy frozen): test hits (kind 4, power 1.0) at her frozen copy's
  chest, relayed to the host as BHT1 (the path her real hits take after OnHit drops them on the copy):
  `[boss] her hit #n on cliff XXXXX attack 0x..: sent (BHT1, <kind>, d m from his root)`; the host logs `[boss] her hit #n on
  cliff XXXXX attack 0x..: applied (life a -> b)` (or `refused (<why>)`) and sends the result back:
  `[boss] her hit #n on cliff XXXXX attack 0x..: applied on the host (life a -> b)` or `refused on the host (<why>)`. If her copy
  is given back meanwhile: `[boss] hit send test: her Cliff is not frozen (no shared copy): stopped`. Refusals: `the guest's (the
  host uses boss_hit)`, `her Cliff is not frozen (not shared)`.
* `boss_share` (no numbers; any role): one status line, `[boss] share: role host|guest|solo, on|off, mode <boss_sync's mode>,
  capability <why>, mirror XXXXX, frozen 0|1, place err e m (sets n, teleports n, re-freezes n), pose slot k applies n captures n
  (pushed n), life host h / hers h (writes n, gauge n), hits sent n applied n refused n (at OnHit n seen, n captured, n dropped;
  not applied n, capped n), SBS1 sent n received n dropped n late n other n, BHT1 sent n bad n[, a release pending]` (`not
  applied`: her copy's entries the Cliff applier detour did not apply; `late`: SBS1 reorders dropped; `other`: SBS1 of another
  host Cliff id while her copy is frozen).

Round 35 S2 ([enemy-sync.md](enemy-sync.md) section 32: the profile table, the shared Higgs with `boss_shared_classes=higgs`,
opt-in only):

* `boss_hit <attack | 0> [count] [class]`: class 0 (default) any (the shared pair's first, then the census, Cliff first), 1
  Cliff, 2 Higgs; attack 0 is the profile's test attack (Cliff 0x47, Higgs 0x104). The lines name the class (`[boss] hit test #n
  higgs XXXXX attack 0x104: applied (life a -> b)`); Higgs' gate adds his phases (0..2), his attack allow-list, `immune (entity
  +0x88 bit 8: his handler drops it)` and his by-phase lethal rule. Refusals add `no Higgs here`; with class 0 and no boss, `no
  Cliff here (nor Higgs)`.
* `boss_hit_send` uses her frozen copy's profile (attack 0: its test attack). On Higgs an attack outside his allow-list is not
  sent: `[boss] her hit #n on higgs XXXXX attack 0x..: not an attack Higgs takes (not sent)`. The host's new refusals of a
  relayed hit (X18): `a test hit (kind 4) while the host's debug tools are off`, `a measured amount on a mirror class (or none on
  a link class)`.
* `boss_share` adds `, class higgs, hidden follow n hides n shows` when the pair is his.

Round 47 (M13 G110 / G114; [coop-session.md](coop-session.md) "Cliff to his defeat"):

* The two hit actions and the host's take of a kind-4 BHT1 need a hidden run, or `dev_tools=1` on a sandboxed save
  (`dev::RealSaveRefusal`): with dev tools on a real save they refuse `dev_tools on a real save: refused (<why>)` (the host
  refuses her test hit as `a test hit (kind 4) while the host's debug tools are off`).
* `boss_hit_send <attack | 0> [count] [amount]`: the amount (0 or none: the attack's own; at most 500, the host's hit gate caps any
  BHT1 at `AmountCap`): `Boss hit send: 50 test hit(s) of 0x47 at her Cliff 2E000 (amount 400)`. In WW2 one amount-400 hit took
  60 or 202 of his life (the buff's 0.8 and his own coefficients; 21000 max): about 450 hits to his defeat.
* The host's applied line and her result line are always logged for the hit that took him to 0 (`applied (life 18 -> 0)`, `applied
  on the host (life 18 -> 0)`), past the first-20 / every-50th limit.
* `boss_share` (Cliff now has the hidden follow too) adds `, hidden follow n hides n shows` and, once a defeat was seen, `, defeat hold
  on|off (n this session)[, the host's defeated]`.

Scenarios (probes, hidden): `boss-hit-ww1` (solo: the host's apply on Cliff), `two-games-boss-share-ww1` (the shared Cliff).

### Boss puppet (`boss_puppet`; round 35 puppet Higgs probe 1, Build 1 and phase 3, [enemy-sync.md](enemy-sync.md) section 33)

`native/mod/boss_puppet.cpp` (the pure rules in `boss_puppet_rules.hpp`, unit-tested by `st_boss_puppet_rules_tests`). Tab Tools,
"Boss puppet". Ops 0 (probe 1), 1, 3 and 4 (Build 1), 2 (phase 3), 5 (round 47, the story fight); any other op: `[bpup] boss_puppet <op>
refused: no such op (0 the model probe, 1 the loopback, 2 test hits, 3 off, 4 status, 5 the story-fight override)`.

* `action boss_puppet 0`: read only, the host's or a solo game (refused on the guest: `[bpup] boss_puppet 0 refused: never on the
  guest (the host's or a solo game only)`; no co-op role at all: `the host or solo only (no co-op role here)`). Nothing is written; the
  only game call is one static-layer ray (the dev tools' `dev::GroundUnder`).
  * Higgs: the first `higgs` in boss_sync's census (1 Hz; it runs for linked roles and hidden solo runs), else the nearest Higgs by the
    census's own walk (`enemy::NearestBoss`). None: `[bpup] boss_puppet 0 refused: no Higgs in this world's census`.
  * His model by the ModelOf rule (entity `+0xB8`, the SkinnedModel's vtable and its back pointer `sm+0x48`), its Skeleton (RTTI;
    count `+0x20`, joints `+0x28`, layout `+0x70`) and up to 128 joint names, all ReadProcessMemory reads. Not readable:
    `[bpup] boss_puppet 0 refused: actor <id> entity <p>: no SkinnedModel at +0xB8 (vtable / back pointer)` (or `his model has
    no Skeleton (RTTI)`).
  * Compared with our Sam's skeleton (77 joints, layout BE39C83F) name by name: a name missing or empty counts in `differ`, a name
    found at another index in `order` (the puppet's pose is written by index), a shorter skeleton's missing joints in `differ`:
    `[bpup] his model: actor <id> entity <p> sm <p>: <n> joints, layout <hash>, names match|differ|unknown, order <m> (<k> differ)`,
    then `[bpup]   found by <the boss census | the census walk (boss sync off here)>; his skeleton <p>, Sam's <p> (<n> joints, layout
    <hash>)[ (the same object)]` and, when one differs, `[bpup]   his joint <i> '<name>' is not on Sam's skeleton (the first
    of <k>)`.
  * `[bpup] ground under him: <gap> m` (his root z minus the ground's, the ray from 3 m above him to 200 m below), `n/a (no ground
    within 200 m below)` or `n/a (the ray was not cast)`.
  * The verdict: `[bpup] model check: fit for the puppet (77 joints, BE39C83F, names match, order 0: body 12's pose maps by index)`
    or `[bpup] model check refused: <his skeleton is not a 77-joint skeleton | his skeleton layout is not BE39C83F | Sam's
    skeleton is not available (77 joints, BE39C83F) | his joint names differ from Sam's | his joints are in another order than
    Sam's (the pose is written by index)>`.
* `action boss_puppet 1 <dx>` (Build 1, the solo loopback puppet; solo only, hidden runs or `dev_tools`; refused otherwise:
  `[bpup] boss_puppet 1 refused: <solo only in this build (...) | never on the guest (...) | hidden runs or dev_tools only | no
  realized Higgs in this world's census | dx must be within 50 m | the puppet is off for this session (...)>`): this game's Higgs
  (`enemy::NearestBoss`) encoded every 100 ms as the host's SBS1 sender encodes him (`bossshare::EncodeLoopback`, his pose from one
  borrowed capture slot: `[bpup] loopback: his pose captured in enemy pose slot <k>`), moved `<dx>` metres sideways of his facing,
  decoded and fed to the puppet: `[bpup] loopback on: Higgs <id> entity <p>, his SBS1 encoded and decoded here, <dx> m sideways, at
  10 Hz`. Again while on: the offset changes (`[bpup] loopback: offset now <dx> m sideways`). The puppet (enemy-sync.md section 33
  "Build 1"): `[bpup] spawn waits: <why>` while the gate does not hold, `[bpup] spawning body 12 'higgs' 30 m below his place
  (<x>, <y>, <z>), hidden (spawn <n> of 3 in area <a>)`, `[bpup]   body 12 entity <p>: path '<path>', model <p>, <n> joints, layout
  <hash>, names match|differ, order <m> (<k> differ)`, then `[bpup] puppet live: body 12 entity <p> (spawn <t> s)` and `[bpup]
  model <p>, pose slot <k>, destroy guard <state>, hidden until placed and posed`, or `[bpup] body 12 refused: <why> (held off
  for this area)` / `[bpup] spawn refused: <why>` / `[bpup] spawn failed: <why>`. Then `[bpup] puppet shown`, `[bpup] puppet
  hidden: <why>` (no SBS1 for 1 s, he is hidden / asleep / dead, his phase 3, a cutscene, Sam is asleep or down, a jump of 10 m,
  the place guard's reason, no free pose slot, no pose in his SBS1 (none, or none for 500 ms)), `[bpup] puppet removed: <why>
  (<the teardown step> | forgotten without game calls ... | entity <p> not removed: <why>; <entity already gone; spawner released>)`,
  after a forget of a live puppet `[bpup] orphan <p> still there after the load: hidden and torn down (<step>)` or `[bpup] orphan
  <p> dropped: <why> (gone with its world; nothing called)`, and, after a fault in a puppet path, `[bpup] puppet off: <why> (no
  puppet call any more this session; entity <p> left as it is)`. After a fault elsewhere in the mod's tick: `[bpup] puppet off: the
  mod's tick stopped outside the puppet (...)`, then `[bpup] after the stop: the puppet torn down (...)` (or `... forgotten (...)`). Not realized any more: `[bpup] loopback: Higgs <id> is not realized now (...)`, `[bpup] loopback:
  Higgs <id> found again`.
* `action boss_puppet 2 <attack> [n]` (phase 3: test hits on the host's Higgs through the puppet; the guest only, hidden runs or
  `dev_tools`, with `boss_puppet_classes=higgs`, `boss_puppet_hits=1` and boss_share on, the puppet live and shown in puppet mode;
  refused otherwise: `[bpup] boss_puppet 2 refused: <the guest only (...) | hidden runs or dev_tools only | her hits are off here
  (...) | not an attack Higgs takes | not in puppet mode (no live SBS1 feed) | no live puppet | the puppet is hidden | the attack
  must be 0x1..0xFFFF>`): n hits (default 1, at most 20, one per 400 ms) of `<attack>` at the puppet's chest (its rendered root
  + 1.2 m), each a BHT1 of kind 4 (test: the host's tools needed) through the same send as her real punches
  (`bossshare::SendPuppetHit`): `[bpup] hits test: <n> hit(s) of attack 0x<a> at the puppet's chest (BHT1 kind 4 to the host's
  Higgs <id>, one per 400 ms)`, then per hit `[bpup] hits test <i>/<n>: attack 0x<a> at the puppet's chest: sent|NOT sent (see the
  [boss] line)` and boss_share's `[boss] her hit #<k> on higgs <id> attack 0x<a>: sent (BHT1, a test, <m> m from his puppet's
  root)`. On the host: `[boss] her hit #<k> on the puppet's higgs <id> attack 0x<a>: from her puppet (...)` and `[boss] her hit
  #<k> on higgs <id> attack 0x<a>: applied|no change (life a -> b)` (or `refused (<why>)`); back on the guest `... applied|no
  change on the host (life a -> b)` and the life line with ` - hit`. A test running stops when it is no longer allowed: `[bpup]
  hits test stopped after <i> of <n>: <why>`. Her attack 0x117 is pad X's punch (PlayerComboA_0).
* `action boss_puppet 3`: the loopback off (its capture slot returned) and the puppet removed: `[bpup] puppet removed: boss_puppet 3
  (<the teardown step>)`, or `(none was spawned)` / `(the puppet is off)`.
* `action boss_puppet 4`: `[bpup] status: state <idle|loading|live|off> visible <0|1> applies <n> place err <m|n/a> m (sets <n>,
  jumps <n>) pose slot <k> pushes <n> forced <n> game-drove <n> faults <n> absorbed <n>` (applies: the slot's pose writes after
  the model's animates; place err: the mean step from where the puppet was set to where the next tick found it; sets: its
  `TrySetTransform`s; jumps: the 10 m jump rule; pushes: frames pushed to its slot; forced: forced model updates; game-drove: the
  game's own updates of its model; faults: the puppet-off causes; absorbed: faults absorbed in puppet calls, on their own
  thread); on the guest with phase 3's key also `[bpup]   hits: armed|not armed (<why>); <n> queries tested (<n> lost), <n>
  drained (<n> dropped unarmed, <n> stale), <n> hits (<n> sent, <n> not), <n> misses, <n> repeats; results <n> landed, <n>
  refused`; then `[bpup]   loopback on|off: <n> SBS1 built (<n> failed), <n> fed (<n> with his pose), capture slot <k>, offset <dx>
  m, lag err <m|n/a> m (<n> shown sets: the set place from his live place moved the offset)` (lag err: the mean distance, while
  shown, from where the puppet was set to his live place moved `<dx>` sideways; it includes the 150 ms render delay).
* `action boss_puppet 5 <phase> <fight>` (round 47 G109; the guest only, hidden runs only, the puppet on; [enemy-sync.md](enemy-sync.md)
  section 33 "Round 47: the story fight"): her puppet reads this phase (0..3; 9: his own) and fistfight (0 / 1; 9: his own)
  instead of his frames. `[bpup] boss_puppet 5: the puppet reads his phase <p|his own> and his fistfight <f|his own> (a test: his
  real frames otherwise)`; refused: `the guest only (what her puppet reads)`, `hidden runs only`, `the puppet is off here
  (boss_puppet_classes)`, or the usage `boss_puppet 5 <phase 0..3 | 9 his own> <fight 0 | 1 | 9 his own>`. `boss_puppet 4` then
  adds `[bpup]   story fight: his phase <name> (<n> changes), fistfight on|off (<n>), tar mirror up|down (<n> on; <why>),
  boss_puppet 5 on|off`. Lines of the story fight: `[bpup] his phase <a> -> <name> (change #n[, boss_puppet 5]): the puppet stays
  shown|hidden: <why>`, `[bpup] tar mirror on|off|dropped (#n) ...`, `[bpup] tar mirror not taken by bt_tar (...)`, `[bpup]
  fistfight on|over (#n) ...`, `[bpup] hits disarmed: the host's fistfight (show only: boss_puppet_fight_hits=0)`. Keys:
  `boss_puppet_tar` (1), `boss_puppet_tar_m` (30, 5..100), `boss_puppet_fight_hits` (0).
* Phase 2 (two games, `boss_puppet_classes=higgs` on both; [enemy-sync.md](enemy-sync.md) section 33 "Phase 2"): on the guest the
  puppet is fed by the host's SBS1 in puppet mode, with no op (ops 0 and 1 stay refused on the guest; op 3 removes it, and it
  comes back while the gate holds, within the spawn cap). There `boss_puppet 4` adds `[bpup]   link: mode puppet|not puppet (host's Higgs <id>, same
  area <0|1>), can show higgs|none, <n> SBS1 fed, <n> filtered, <n> life lines` (fed: the host's frames given to the puppet;
  filtered: frames of another boss or class, or out of puppet mode; life lines: `[bpup] life line: <host>'s Higgs: N%|down`).
* With `boss_probe=1` (and the dev tools or a hidden run), the shots diag in `shot_sync`'s Enqueue hook (log only; the hook reads
  boss_sync's census through lock-free atomics and takes no lock): `[shots] boss round diag on (boss_probe=1): ...` at start-up, then
  for the first 12 records whose owner is a census boss `[shots] boss round: owner <p> actor <id> weapon <id> magazine <id> speed
  <v> origin-to-owner <d> m rec5C 0x<x> (#<n>, higgs|cliff)` (the record's weapon `+0x58`, magazine `+0x59`, the speed of the
  velocity `+0x70`, the origin `+0x60` to the owner's root, the attack field `+0x5C`), and every 5 s while any came `[shots] boss
  rounds: <n> in the last 5 s, <total> since the start; the newest: owner <p> actor <id> weapon <id> magazine <id>`. A fault in
  the diag: `[shots] boss round diag FAULT: the diag stopped (the Enqueue passes through)`. Silent where boss_sync's census does
  not run (a solo game outside a hidden run).
* session.ini `boss_probe_zero_amount=1` (default 0; hidden runs only, `boss_probe=1`, role solo or host; `dev_tools=1` alone
  never turns it on; else `[boss] boss_probe_zero_amount=1 ignored: <it needs boss_probe=1 | hidden runs only | the host or solo
  only | the amount detour is out>`): the boss probe's amount detour returns 0 for a Higgs attack on our Sam (the call from Sam's
  damage receiver, return 0x14271C0A1; the attacker id or entity is a census Higgs, else attack 0x58, his round, while the census
  has a Higgs). `[boss] zero amount on (boss_probe_zero_amount=1): ...`, the first 8 `[boss] zero amount: attack 0x<id> <amount>
  -> 0 (by <his attacker id or entity | his round's attack, a Higgs in the census>; attacker id <id> entity <p>)`, then every
  10 s `[boss] zero amount: <n> amounts on our Sam zeroed in 10 s (<total> since the start; a Higgs attacker, or attack 0x58
  with a Higgs in the census)`; a fault: `[boss] zero amount FAULT: the zero amount stopped (the amount passes through)`, or
  after a probe fault `[boss] zero amount FAULT: stopped with the probe (the amount passes through)`. The probe's site summaries
  (`[boss] amount site 0x14271C0A1: <n> calls, sum <s>`) count the amounts before the zero (80 a hit), not what Sam took. The
  only game change of probe 1, for hidden runs. `[config] boss_probe=<0|1> boss_probe_zero_amount=<0|1>`.

Scenario (probe, hidden, solo): `boss-puppet-probe-higgs` ([hidden-testing.md](hidden-testing.md) "Round 35 puppet Higgs: probe 1").

### Bt probe (`bt_probe`; round 28 P3, [enemy-sync.md](enemy-sync.md) section 18; hidden runs or session.ini bt_probe)

`action bt_probe <op> [seconds]`: the BT field census, read only, logged as "[bt]".
* 0 stops it, with a totals line.
* 1 logs a census once a second (or every [seconds], 0.25..30): gazer count, fingerprints both games can compare, nearest gazer, hunter area, catchers and concentration meter, plus change lines.
* 2 writes one full dump: every gazer, every field record with its killed list, the hunter manager, the catchers, and the registry's type-8 count.

It is refused outside hidden runs unless `bt_probe` is set in session.ini.

Round 30 BT S0, the world probes ([enemy-sync.md](enemy-sync.md) section 22). These ops run in hidden runs only; nothing is
installed or called before one of them. Their own byte checks run on the first op (`[bt] probe byte checks: n/n ok; threads ok,
kill ok, crater ok, weather ok, hunter ok`). 10, 11 and 14 also need a sandboxed save.
* 9: the first call installs a pass-through detour on the gazer update FUN_142995210 that counts calls per thread
  (`[bt] probe: gazer update hook in ...`). Each later call logs `[bt] gz update threads: tick N, other M (threads k)`.
* 10 <hi16> <lo16>: a kill for the gazer with locator hi:lo, e.g. `bt_probe 10 0x40AB 0x1A93` for 40AB1A93 (`0 0` = the
  nearest live gazer). It is the update's own rain-gone kill, written inside the detour before the original, and only when the
  gazer is live (state 0, health > 0, last health > 0, flags without 0x1 / 0x8). It logs `[bt] probe kill loc ..: armed ...`,
  then 2 s after the update `[bt] probe kill loc ..: applied, the update ran to its end|returned early|unread (+0x2B0 v), death
  edge seen|not seen (field killed +n)|n/a (...), list a -> b, field killed x -> y` (round 30 review: the death edge is read from
  the field's kill count, not from +0x2B0).
* 11 [m]: the guarded crater m ahead (default 200). The voidout is called with its GameOver flow call FUN_14341F840 dropped
  (a thread-local gate). It is refused unless the manager has its resource, no crater is up and Sam is at least the far
  distance from the spot. It logs `[bt] probe crater at (..) m ..: flow dropped n, crater entity 0x.. (+0x2B0)`, then
  `[bt] probe crater +n s: +0x2B0 0x..` each second for 20 s. If the flow call was neither dropped nor skipped:
  `[bt] FATAL-GUARD: ...`, and 11 is refused for the rest of the run.
* 12: the weather dump, `[bt] weather: area .., regions n (...), rain here x, mgr timefall t area a` and the set rows.
* 14 [m]: the hunter area FUN_1429B8D60 m ahead (default 30; never during a carry). It logs `[bt] probe hunter area at (..)
  m ..: FUN_1429B8D60 returned 0x.., +0x140 0x.. -> 0x..`, then `[bt] probe hunter +n s: ...` each second for 30 s (the area,
  its position, the game state's GameOver and stopping bits, Sam's health and distance).
* 13 is not built.

Scenario: `bt-world-probe` (solo).

Round 31 stage 0, the probes ([enemy-sync.md](enemy-sync.md) section 25; `native/mod/bt_probe_r31.cpp`). `bt_probe` takes up
to 5 numbers: `action bt_probe <op> [a1] [a2] [a3] [a4]` (the action line's numbers stop at 4294967295, 1e9 before round 42). These ops run in hidden runs
only. The ops marked (s) also need a sandboxed save. Their own byte checks (130 sites, data and rel32 targets) run on the first
of them: `[bt] r31 probe byte checks: n/n ok; ...`. A failed group logs `[bt] r31 probe byte check FAILED: <group> (...): ops
.. off` and refuses only its own ops. Game calls run under SEH on the game thread. The detours only count and copy, and an
emergency stop ends every op and a load ends all but 35 (18, 19, 26, 29 and 34 restore what they changed; `bt_probe 0`
stops only the census).
* 15 [s]: the weather dump v2, once or every 5 s for s seconds: `[bt] wx2: slot .. mask .. clock ..`, each masked region's
  row, each rain spot, `[bt] wx2 here: region r raw x clamped y mgr238 a 239 b climate c (rain object ws|differs)`.
* 16 [s=10]: the first call installs ten pass-through counters (the forecast job FUN_142E183F0, its entry FUN_142E17CF0,
  the hunter tick and crowds, the gazer action, the catcher tick, FUN_1429B1CD0, the catcher notify, the effector creator) and
  reads them s seconds later; a later 16 reads them again: `[bt] threads <fn>: tick N, other M (threads k)` and `[bt] wx job
  state at 17CF0: idle a, queued b, done c, other d`.
* 17: the forecast hash check, `[bt] wx hash: n regions, m slots, k mismatches (exact e, previous-slot p, truncation-shifted s,
  golden lines g)` (k = 0: btrules' ForecastSlot matches the game). It replays the job's own steps from the row's clock
  (btrules::ForecastReplay: the base index truncates (T - clock) / 600 in float, so two steps can share an index), and logs one
  exact match per region (at most 8) as `[bt] wx golden: T t region r type y slot i game b (clock c, step k)` for
  btrules::kForecastGolden.
* 18 r state [s=60] (s): region r (-1 = Sam's) gets all 32 slots = state (0 sunny, 1 cloudy, 2 rain, 3 heavy) for s seconds,
  written in the job detour; every 5 s `[bt] wx apply +t: eff0 ..` and the 4 nearest gazers; then `[bt] wx apply: restoring`
  and `[bt] wx apply restored: eff0 e (own forecast; ...)`.
* 19 m radius kind mode (s): a rain (kind 2) or dry (kind 0) spot m ahead, mode 0 once, mode 1 refreshed for 20 s; its owner
  key is a guard page. Every 0.5 s for 40 s `[bt] wx spot +t: raw x at the spot, spots k, ours yes/no life l`, then `[bt] wx
  spot owner: never touched|TOUCHED`.
* 20 [s]: the gazers within 60 m (once, or once a second for s seconds): `[bt] gz dump loc L: ... agit a (graph var idx i) health h prev p`,
  `[bt] gz realize: unit .. range r m budget b` (the first one's unit), `[bt] gz dump: n of m gazers within 60 m (realized,
  state 2: k)`. A gazer has an entity and a DSGazerComponent only while realized: ARMED (rain) and within range r of this
  game's own player (kept to r + 10 m). The agitation is the float [[comp+0x198]+0x58] + i*0x30 + 0x20, where i = [comp+0x160]+0x90 is an index.
* 21 [s=20]: log-only detours on the gazer action and message functions: `[bt] gz action 0x.. ...`, `[bt] gz msg 0x.. ...`,
  `[bt] gz trace done (...)`.
* 22 hi lo kind variant (s): the gazer mirror on one gazer more than 40 m away that has a DSGazerComponent (`0 0` = the
  nearest; `[bt] gz pick: ...` names the nearest one skipped for having no entity or no component) for 20 s, variant 0
  writes and drops, 1 also clears ARMED / NEAR: `[bt] gz mirror +t loc L: ... agit a (idx i) ...` each second, `[bt] gz mirror
  done loc L ...`. The writes stop, and the op ends (`the gazer is gone: another id at its actor's address`), as soon as the actor
  at that address holds another gazer id (+0x08).
* 23 hi lo deg (s): the nearest gazer with an entity turned by deg (TrySetTransform): `[bt] gz yaw loc L: entity yaw a -> b,
  next frame c, actor +0x28 d`.
* 24 [s]: the hunter manager and its crowds every 250 ms while a hunt is up: `[bt] hunt: ...`, `[bt] crowd i: ...`, `[bt] hunt
  dump done: n samples`.
* 25 variant (s): the game's hunter area at Sam (never during a carry); variant 1 also clears the crowd's +0x8B8 bit 0.
  `[bt] hunt self at Sam: ...`, `[bt] hunt end: caller e29e0|e5d50|c6cf0|d9080|other site 0x.. after t s`, `[bt] hunt self
  done (...): end seen yes|no` (always). Variant 1 logs `[bt] hunt self +t: ... Sam tar +0x844 v (+0x848 raw) ...`.
* 26 m radius list (s): a module tar record m ahead (list 0 the meshes +0xD0, list 1 the circles +0x70) for 30 s; every
  100 ms `[bt] tar rec +t: inside yes/no (2D d m vs R, z z vs top T), +0x844 v (+0x848 raw), list non-empty +0x50 b (seen ..),
  fact in_tar .., ...`, then `[bt] tar rec out (...): ... +0x844 max inside a (n samples), outside b (m samples)` (removed).
  +0x844 is the smoothed tar value; +0x848 is the per-update max the locomotion clears at the end of every update (it reads 0
  from the Tick); +0x50 is set whenever the list is non-empty, so it is not the inside cue. "inside" is the locomotion's own
  test: the 2D distance below max(r - 0.5, 1.0) and Sam below the record's z + height. Cargo is read from screenshots only.
* 27 is not built (the echo role's hunt mirror, stage 9 research).
* 28: the crater records, the pending list and the registry: `[bt] crater: n records, pending p, gen g, dirty d ...`.
* 29 m fx (s): the voidout's own blast sequence m ahead without the GameOver flow, for 16 s: fx 0 no filter, 1 the effector
  log, 2 FadeStart 0 / FadeRange 1, 3 FadeStart 150 / FadeRange 450 (restored after): `[bt] blast at (..) m M: entity 0x..
  (far|near art), flow calls n, fx f`, with fx 1..3 `[bt] fx effector res .. guid@+0x08 .. match m, +0x28 FadeStart +0x2C
  FadeRange`, then `[bt] blast done (...): ref released .., flow calls n, Sam health h` (the ref is the game's 24-byte node).
* 30 m radius flags (s): a crater record through the game's pending list (flags bit 0 IsDisableCrater): `[bt] crater add:
  pending, gen g ...`, then the `+9 s` and `+12 s` lines.
* 31: the catcher records, the components and the territories: `[bt] cat mgr: records ...`, `[bt] cat rec i: type t ...`.
* 32 [s=60]: log-only detours on the catcher notify, the drop, the drop list, the gazer respawn and the catcher crater:
  `[bt] cat notify id .. hash 0x.. type t`, `[bt] cat drop at (..) param 0x.. total n`, `[bt] gz respawn on scene ..`,
  `[bt] cat crater id .. at (..)`, `[bt] cat log done`.
* 33 cmd (s): FUN_142A928C0(cmd) once (0 bring a catcher, 1 kill it, 4 force deactivate), with 31 at +1 / +5 s and `[bt] cat
  bring: record n (was m), type t, notify 0x63db9ed5 seen yes/no`.
* 34 [s] (s): ws+0x6518 bit 0 set every frame for s seconds (the BT sky): `[bt] sky +t: ...`, `[bt] sky done (...)`.
* 35 (s): a real voidout at Sam, flow not dropped: the game's own GameOver and respawn follow, then the crater and weather
  dumps (`[bt] void real: ...`). Within 150 s it always ends with `[bt] void real: done (after the respawn | no load within
  120 s | Sam not back within 150 s, flow calls n)`. The LAST step of a run only.
* 36 hi lo code (s): the kill look, bt_probe 10's kill with a reason and the local player as killer (its own read of the
  registry's player id; the local Sam's id is 0): code 0 0x01322187 (rain
  gone), 1 0x74FB05EE, 2 0x523D4DC0, 3 0x5414860D (crater). `[bt] kill look loc L reason 0x..: armed (stats ...)`, then at
  +5 s `[bt] kill look loc L reason r: death anim (screenshot), stats d ...`.

Scenarios: `bt-r31-probe-a`, `-a2`, `-a3`, `-b`, `-b2`, `-b3`, `-b4` (solo) and `two-games-bt-weather-probe`.

### Bt sync (`bt_sync`; round 28 lane B1, [enemy-sync.md](enemy-sync.md) section 21; session.ini bt_sync=0|1|2, default 2)

`action bt_sync <op>`: the BT field sync between the two games, logged as "[bt]". Refused with `bt_sync=0` (the default is 2).
* 0 the status line: `[bt] sync status (action): bt_sync N role R, partner on|off ... bad N, stale N, unsent N`.
* 1 sends FIELD at the next census.
* 3 (hidden runs) a test VOID to the partner: there `[bt] partner voidout (test): ... notice only (no game effect)`.
* 4 (hidden runs) a test NOTICED to the partner: there `[bt] partner sensed (test): ...`.
* 5 (hidden runs; round 30 S1) the test TROUBLE sequence: HUNTED, CATCHER 100 / 60 / 20 %, CLEAR over 6 s (`[bt] TROUBLE sent
  (test): ...`); there `[bt] partner trouble: ...`, the marks and `[bt] markers: n drawn ...`.
* 6 (hidden runs; round 30 S1) a test GZST of the nearest live gazer here (`[bt] GZST sent (test): loc ..`); there `[bt] partner
  gazer state: loc .. ... here: live (id ..)` and a diamond over that gazer.
* 7 <hi16> <lo16> (hidden runs, a sandboxed save; round 30 S2) a real kill of that gazer here (e.g. `7 0x40AB 0x1A93`, `0 0` =
  the nearest live one), tagged a test: `[bt] test kill loc ..: armed`, `[bt] KILL sent (test): ...`; there `[bt] partner kill
  applied loc .. ...` or `held: ...` / `not applied: ...`. The gazer update hook's byte checks: `[bt] world byte checks: ...`.
* 14 / 16 / 18 <hi16> <lo16> (hidden runs, a sandboxed save; `0 0` = the nearest live gazer): a test hurt here: half of its health /
  30 % of its full health / the same 30 % at the next 4 s mark of the PC's clock, so both games of a run do it at once (r20). Works
  without a partner too. `[bt] test hurt loc .. health a -> b`; the scan sends it as BTDM (BTHP to an older partner).
* 15 / 17 <hi16> <lo16> (hidden runs, a sandboxed save; r20; `0 0` = the nearest realized gazer): one REAL hit through the game's own
  damage path on a realized gazer (state 2), no owner and no credit: a blood grenade's blast (0x168, kills a normal one) / a blood
  bullet (the first of the hematic bullets whose attack resource is loaded; 0x2B, 7.5 %, in the runs). `[bt] real hit: gazer loc ..
  health a -> b`, on a death its reason and killer, for 3 s.
* `bt_sync 0` also prints `[bt] damage status (action): ...` (r20: sent, got, written, kills, own hits).

Nothing goes out before the partner's SEH1 beacon and its BTS1 hello (its bt_sync != 0). With bt_sync=2 the guest applies the
host's RESET only on a sandboxed save (host-save guest, test save, hidden run) and not in a menu / cutscene or the hunter area.
Round 30 (session.ini bt_trouble, bt_markers, bt_kill; [enemy-sync.md](enemy-sync.md) section 24): TROUBLE, GZST and KILL.
Scenarios: `two-games-bt-field`, `two-games-bt-trouble`, `two-games-bt-kill`.

Round 31, the feature modules ([enemy-sync.md](enemy-sync.md) section 26). Ops 8..13 go to the modules (each refuses itself
when off, and all are refused after an emergency stop): 8 bt_hunt, 9 bt_void, 10 bt_catcher, 11 bt_extra, 12 bt_tar, 13
bt_mirror. `bt_sync 0` also prints `[bt] r31 status: ...` with each module's part. The config keys (session.ini):
bt_weather, bt_rain, bt_tar, bt_gazer_mirror, bt_void, bt_void_flash_m, bt_catcher, bt_crystals, bt_respawn, bt_sky,
bt_kill_look, and `bt_test_real_save=1` (a guest in a hidden run only: she counts as on her own real save for the BT sync,
the stand-in for the host_save=0 legs; it only takes writes away).

#### Op 8 (bt_hunt)

**Bt sync op 8 (bt_hunt; hidden runs only).** bt_sync.cpp routes the op to `hunt::Command`. The op works with bt_sync 1 or 2, and
it is refused after an emergency stop.

* `bt_sync 8 [secs]`: the test HUNT round this game's Sam. UP at once (r 12 m, 2 members); PULLED level 1.10 (hands 1,
  strength 0.60, deep) from 2 s to 6 s, so TROUBLE says PULLED then; CLEAR after secs (0 or none = 20; clamped to 8..120). The
  partner logs it, draws the tar ring and, with bt_rain 1 there, rains on it. Refused when:
  * not a hidden run;
  * not a two-game session, or bt_sync=0;
  * a test is already running;
  * there is no partner hello yet;
  * the partner's build has no cap 0x400;
  * a load is running;
  * a real hunt is up here;
  * there is no local player transform.
* `bt_sync 8 -1 1|0`: the real-save rehearsal on or off. This game's rain spots follow a real save's gate: none is made (a rain
  spot is timefall there; the UP line says `rain spot: none (...)`). A hidden run's guest is always sandboxed, so this is how the real-save leg runs there. It only makes the gate
  stricter.
* Other arguments: refused with the usage text.

#### Op 9 (bt_void)

`bt_sync 9 <m> <mode>` (bt_void; hidden runs only): a test VOID2 to the partner. Nothing plays in this game.
* `m`: 0..3000 metres.
* mode 0: the spot is m metres ahead of this game's Sam.
* mode 1: m metres from the partner's body, on the line from it towards this Sam, at the partner's height (0 is on the
  partner; when the two stand on each other, this Sam's facing).
* +2 (modes 2, 3): a catcher-flagged test that wants a crater, radius 40 (the partner would apply it only with bt_void=2 on a
  sandboxed save; CR is DROPPED this round, so the partner refuses it: `crater not added: <a gate row's reason, or CR dropped this round>`).

It logs `[bt] void: test VOID2 #n at (x y z): P m from the partner's body, D m from me[, a catcher crater r 40 wanted]: sent`.

`bt_sync 9 <1|0> 4`: this game's real-save stand-in on or off. While it is on, bt_void's own gates act as on a host_save=0
guest: the blast only from 300 m, no crater. It only makes them stricter; nothing else changes. It exists for the gate's leg
3, because a launcherini scenario cannot run host_save=0. It logs `[bt] void: real-save stand-in ON|off on this game`.

It is refused when:
* this is not a hidden run;
* bt_void=0 here;
* the module or the sync stopped;
* the arguments are out of range;
* this is not a two-game role;
* there is no partner hello yet;
* the partner's hello offers no VOID2;
* there is no local player or partner position for the spot.

The stand-in needs only the hidden run and bt_void >= 1.

#### Op 10 (bt_catcher)

`bt_sync 10 [m]`: the test catcher (hidden runs only). The sender makes a test Quad (lion) m ahead of Sam (default 20,
range 1..500) and sends it as a CATCH entry: SPAWN at 100 %, 60 % at 1.5 s, 20 % at 3 s, GONE at 4.5 s. Nothing is spawned in
either game. It logs `[bt] catcher: test catcher XXXXXXXX: Quad (lion) at (...), m ahead: ...` and, once the GONE is sent,
`[bt] catcher: test catcher XXXXXXXX done`.

It is refused when:
* bt_catcher=0;
* the module stopped after a fault;
* this is not a hidden run;
* bt_sync < 1;
* there is no partner;
* the partner's build takes no CATCH;
* a test catcher runs already.

The `bt_sync 0` status gains: `catcher: on|off, hook ...; sent n (spawn, end, failed), tracked, notify n lost n; got n,
partner catchers n, spot ...; reward refused n`.

#### Op 11 (bt_extra)

**Bt sync op 11** (bt_extra's test op; hidden runs only, refused when stopped). The form is `bt_sync 11 <sub> <arg>`.
* `bt_sync 11 0 <field>`: the test RESPAWN, on the host only.
  * `<field>` 0 means the nearest gazer's field; otherwise it is the u32 field id, for example `0x390B7DE4`.
  * It needs bt_respawn=1 and the respawn checks, and is refused while loading. A field with no scene here is refused:
    `field F: no scene of it here (n gazers)`.
  * It sends the RESPAWN through the same gate as a natural call (its line says "test, bt_sync 11").
  * It never calls EnableRespawnGazers on the host.
* `bt_sync 11 1 <s>`: the sky call for `<s>` seconds (1..120; 0 means 10), in any role, solo included.
  * It needs bt_sky=1 and the sky checks. It is refused on a real-save guest while kSkyRealSaveOk is false, while loading, and
    when no weather system is present. A second one is refused while the first runs.
  * The log:
    * `[bt] extra: sky test on for N s: 6508 u 6518 0xX`;
    * every 2 s: `sky +N: 6508 u 6518 0xX`;
    * at the end: `sky test done (time): n calls, ..`;
    * 1 s later: `sky after 1 s: ..`.
* `bt_sync 11 2 <1|0>`: the real-save stand-in, on or off.
  * While it is on, this guest's RESPAWN gate treats the game as host_save=0 and refuses:
    `respawn not applied: field F: this game plays on its own real save (host_save=0): no respawn (bt_sync 11 2: the test's real-save stand-in)`.
  * It is restrictive only and affects no other gate.
  * `[bt] extra: test: this game acts as | no longer acts as a real-save guest for the RESPAWN gate (bt_sync 11 2 n)`.
* A bad `<sub>` is refused with: `bt sync 11: <sub> 0 test RESPAWN [field], 1 sky [s], 2 real-save stand-in 0|1`.

#### Op 12 (bt_tar)

- **Bt sync 12** (hidden runs, bt_tar >= 1): the tar feel's test, with no partner needed (echo or solo). Its arguments:
  - `bt_sync 12` (0 0): a test HUNT 8 m ahead of Sam, r 6 m, for 20 s, then a CLEAR.
  - `bt_sync 12 x y`: the same, centred at (x, y, Sam's z).
  - `bt_sync 12 0 1` / `bt_sync 12 0 2`: this game counts as a real-save guest for the tar gate (on / off). This is the
    refusal path on a sandboxed save.
  - `bt_sync 12 0 3`: the running test ends now.
- The test HUNT goes through the HUNT codec (EncodeHunt / DecodeHunt) into bt_tar's own view only. Nothing is sent.
- It is refused when bt_tar is 0, outside a hidden run, after EmergencyStop, while a test or a partner HUNT is up, or with no
  local player.
- **The boss tar** (round 47 G109, no op: boss_puppet's tar mirror feeds it): `[bt] tar: boss tar (the host's Higgs in his tar
  phase): UP|CLEAR at (x y z) r <m> m (episode <57344+>), Sam <d> m from it`; once: `[bt] tar: boss tar: the locomotion's tar read
  needs only the manager (2/2 byte checks ok): its +0x138 is not required` (or `[bt] tar: boss tar: byte check FAILED:
  <site>: the boss tar keeps the +0x138 rule`); held: `[bt] tar: boss
  tar held out (<why>; hm 0x.., +0x138 set|NOT set, count <n>; Sam <d> m from it)` once per reason. The status adds `boss tar
  UP|down (<n> episodes, <n> feeds, <n> refused)`.
- **Bt sync 0** also prints `[bt] r31 status: tar: ...`.

#### Op 13 (bt_mirror)

**`bt_sync 13 <m>`** (bt_mirror; hidden runs only; refused after an emergency stop and with bt_gazer_mirror=0). bt_sync.cpp
routes op 13 to `mirror::Command` (bt_tar has 12).
* `0` logs the status line (`[bt] mirror: status (bt_sync 13): mirror: ...`).
* `1` makes this game mirror as a real-save guest would: the yaw only, with no kind, no agitation pair and no drop hooks (the
  host_save=0 leg in a hidden run, whose saves are always redirected). A mirror already writing is released (`turn only from
  now on ...`), and the next gate pass starts it again as turn only (`(real save: turn only) (rehearsed: bt_sync 13 1)`).
* `2` returns to normal.
* Anything else is refused: `bt sync 13: 0 status, 1 turn only (as a real-save guest), 2 normal`.

#### Weather (bt_wx)

No new action or `bt_sync N` op: the spec asks for none. The gate uses the existing `dev_weather 1|0` on the host (it calls
kForecastReset, so the host's phase restarts near 0) and `coop_session 1 <ms>` for the outage. The config key:

* `bt_weather=0|1|2` (default 1; [bt] section of the mod ini). 1 sends and compares the host's forecast only; 2 also applies it
  on a sandboxed guest (needs bt_sync=2). A guest on her own real save (host_save=0) is never written at any value.

Scenarios: `two-games-bt-weather`, `two-games-bt-weather-realsave`, `two-games-bt-trouble`, `two-games-bt-trouble-dry`,
`tar-feel-echo`, `two-games-bt-trouble-tar`, `two-games-bt-trouble-tar-realsave`, `two-games-bt-gazer`,
`two-games-bt-gazer-realsave`, `two-games-bt-void`, `two-games-bt-void-crater`, `two-games-bt-void-realsave`,
`two-games-bt-trouble-catcher`, `two-games-bt-kill-look`, `two-games-bt-kill-respawn`, `two-games-bt-kill-respawn-realsave`,
`bt-sky-sun`.

### Odradek probe (`odra`, `odra_replay`; round 28 P4, [enemy-sync.md](enemy-sync.md) section 19; session.ini odradek_probe=1)

`odra <op> ...` / `odra_replay x y z` (`session.ini odradek_probe=1`, default 0; scan and replay in hidden runs or with dev_tools
only; `odradek_sync.cpp`, `odra_rules.hpp`). One byte-checked detour on the scan state machine FUN_14282B530: `[odra] state a -> b`,
`scan edge 3 -> 4: origin ...`, `scan cycle 0>1>2>3>4>5>0 complete`, `survey 244 a -> b ...`, `wave ...`, `decal centre ...`,
`beat ...` (watch on by default).
* 0 the dump (threads, inventory, waves, survey comp and resource, config +0x3320/+0x3324, DSPlayerSystem).
* 1 <0|1> the watch.
* 2 a local scan (the native trigger's writes, state 0/5, Odradek present, body ready). Also with odradek_scan_sync alone
  (odradek_probe=0) in a hidden run: the shipped config's sender (`two-games-round28-defaults`).
* 3 <m> [mode] the survey replayed m m ahead of Sam (FUN_1433123C0 on our own comp; refused while the local scan or a survey
  runs, beyond 300 m, within 1.5 s). mode 1 forces mode 1; 0 or absent uses op 4's mode (mode 0 cannot be forced per call).
* 4 <mode> 0 the comp only, 1 the finished wave moved there first.
* `odra_replay x y z` the same at a point (z 0 = Sam's height).

Ops 0-4 send no wire messages. After the mod's emergency stop the detour passes straight through and pending requests are dropped.
Scenario: `odradek-probe`.

Round 28 O3, the scan sync ([enemy-sync.md](enemy-sync.md) section 19.1; `session.ini odradek_scan_sync`, default 1; the
detour then goes in with either key):
* 5 <m> [mask] a test partner scan m metres ahead shown here (needs odradek_probe): `[odra] partner scan shown ... mode=full|visual
  steps=0x..`, or `queued: <why>` / `dropped: <why>`.
* 6 <mask> the start steps (needs odradek_probe; 1 wave, 2 emit dir, 4 slot, 8 sensor, 16 front, 32 system, 64 survey; default
  127).
* 7 the scan sync status (`[odra] scan sync: key .., start path .. (mask 0x..), ...`; also with odradek_probe=0 when
  odradek_scan_sync=1).
* 8 <m> a test scan m metres ahead sent to the partner (needs odradek_probe=1 and odradek_scan_sync=1; the partner's SOD1 hello
  with cap 0x01 first).

Every op but 7 is refused with odradek_probe=0 ("odradek_probe is off"). Scenario: `two-games-odradek-scan`.

Round 50 (r14), the own scan watch (`session.ini odradek_scan_watch=1`, default 1; needs the detour, i.e. odradek_scan_sync=1 or
odradek_probe=1; log only, no op of its own): `[odra] own scan started (native|odra 2 request)`, `own scan pulse (3 -> 4) n ms
after the start`, `own scan stalled in state n for n s (arm .. body .. ready ..)`, `own scan ended without a pulse ...`, `own
marks shown (state 5) ...` / `own marks ended ...`, `own marks: the partner's scan seq=n was started over our own marks`; the
R1 probe: `R1 press #n: own scan started n ms after it` (the first 5), `R1 pressed, no scan within n ms ...` with the native
trigger's gates (body ready, the Odradek slot's input, an item use in progress, g1..g4, the locomotion state's class, the
menu / wait screen / carry state; at most once per 10 s; skipped while carried). Op 7 adds `own scan watch: n own scan(s)
started; R1 presses n: n scanned, n without a scan, n while carried (probe gates read); n start(s) by the partner's scan on this
Odradek (not counted as hers)` (r14 fixer: a start the partner's scan made in the same tick is not hers). Scenarios: `two-games-odradek-guest-r1`, `-sam`.

### Enemy probe (`enemy_probe`; enemy sync P1-0, [enemy-sync.md](enemy-sync.md) section 7.2; hidden runs only)

`native/mod/enemy_sync.cpp`: freezes one realized MULE with one lever, drives its place, gives it back and watches it.
Needs `pose_hook=1` for the pose step and the shared Sam damage detour (`shots_sync=1`) for the hit counter.

* `enemy_probe 0 [radius_m=120]`: byte checks (23: PostToActor, the Occupied constructor and vtable, the Required vtable and
  its MULE handler, the Occupied handler, DSMuleGameActor's vt+0x10 / 0x40 / 0x48 / 0x50 / 0x58 / 0x60, the actor teleport
  `0x1422F8D90`, Entity_ExportedSetWorldTransform, the NPC weapon update, the MULE weapon's Occupied), then the nearest realized,
  live MULE not held by a sequence: `[enemy] probe pick id=XXXXX dist=.. ea4=.. a88=.. e88=.. weapon268=.. sm=..`.
* `enemy_probe 3 <secs> <path>`: the next tests' length (default 8 s) and path (0 hold its place, 1 a 1 m/s line).
* `enemy_probe 1 <lever> <mode>`: lever 0 none (control), 1 Occupied{1}, 2 Occupied{1} + Required{1}, 3 Sleep (vt+0x50),
  4 Occupied{1} + Sleep; mode 0 no placement, 1 per tick vt+0x10 + Entity_ExportedSetWorldTransform, 2 per tick the actor
  teleport, 3 a teleport every 500 ms with mode 1 between. Then the release (Occupied{0}, Required{0}, wake / show) and a 15 s
  watch; one line `[enemy] probe lever=L mode=M path=P done: err p50 .. p95 .. max .. m; self-moved ..; shots .. hits ..
  (control: ..); animate ../s; ...; release: ea4 ..->.., moved .. m / turned .. deg in 15 s => hold=.. silent=.. release=..`.
  A MULE that leaves the world mid-test (state not 2, another entity) ends it: `done: ABANDONED`.
* `enemy_probe 2 <secs>`: during a test, our Sam's live local pose written onto the MULE's SkinnedModel after each of its own
  animates (real_body's enemy slot; the same 77-joint skeleton checked): `[enemy] probe pose: animate ../s, max joint error .. deg`.
* `enemy_probe 4 [m]`: our Sam m (default 10) from the picked MULE, facing it (the topmost ground). `enemy_probe 9`: release now.
* `enemy_probe 5 <1|0>`: the shield on / off: a Sam damage filter (after the shots' own; the hit counter observes first) drops
  every damage message on our Sam while on (`[enemy] probe shield on|off: ... (n dropped so far)`). dev_god 2 did not keep the
  camp from knocking him out (`Faint`) in three probe runs, the last `20261124-081850`.
* `enemy_probe 20 <lever> [s]` (round 35 P, default 30 s; [enemy-sync.md](enemy-sync.md) section 30): the boss lever on the
  nearest realized Cliff: 1 MsgGameActorSequenceOccupied{1} posted once, 2 + his start transform every tick (his own vt+0x10
  and Entity_ExportedSetWorldTransform), 3 + +0x1F8 bit 12 for the duration, 4 the control (nothing posted or written). At
  the end Occupied{0} is posted if the lever posted Occupied{1}, and bit 12 is cleared if the lever set it and the game never
  held it too. +0x88 bits the release itself set (hidden / asleep, in a cutscene) are undone once no cutscene runs (his vt+0x48
  and vt+0x50). Levers 1-3 are then watched 15 s, read only. A cutscene, an unload or an area change releases it at once
  (`released early: <why>`).
  `[boss] lever byte checks: 7/7 ok`, `[boss] lever L id XXXXX on for S s at (...)`, at 1 Hz `[boss] lever L id XXXXX: drift
  D m (since the last set|from his start), +0x1F8 0x... (occupied 0|1), phase(+0x1FC) P, state(+0x1F4) S, life L`, then
  `[boss] lever L id XXXXX released: max drift D m (...), pushed P m, sets N, his entity's rounds R (owner unverified), ...
  (occupied 0|1; held H of T s), a88 0x.. -> 0x.., ...` and `[boss] lever L id XXXXX after release: moved D m in 15 s, ...`.
  `enemy_probe 20 0` (or `9`) releases now. Refused with a line when no Cliff is known or realized, he already has Occupied
  (bit 14), he is hidden or asleep, a cutscene runs or the world unloads; refused with a reply while a lever, its watch, a
  pending restore or a MULE probe test runs (and the MULE test refuses while a lever or its watch runs).

Scenario: `enemy-freeze-probe`.

### Enemy sync (`enemy_sync`, `enemy_look`, `enemy_shot_test`; `session.ini enemy_sync`, default on with `host_save=1` since round 16b; [enemy-sync.md](enemy-sync.md) section 8)

The P1a mirrors: the host owns every enemy, the guest freezes, drives and poses her copies near her from the host's SEN1 /
SEP1 frames, and replays the host MULEs' rounds from them.

* `enemy_sync 0`: status, one line: `[enemy] sync: role host|guest, on|waiting|off (...)|STOPPED, parts ours 0x.. theirs 0x..,
  fp ids .. guids .. count .. (equal|differ), mirrors n=.. frozen=.. posed=../.., SEN1 rx .. (bad ..) SEP1 rx .., sent: SEN1 ..
  SEP1 ..; enemy shots ... (late dropped ..) ...; guards: attacker drops .., target drops .., shot drops ..`, and the `mirror
  attacks` line (it ends with `bullet hits on mirrors dropped at the bullet n (our Sam's own rounds n, replays n)`). Since
  round 16b the enemy shots part ends with `first hits: shooter n, other mirrors n, partner body n, our Sam n, other n` (each
  enemy replay's first hit at the bullet; the first 80 in hidden runs also as `[shots] enemy replay #n's first hit ...`).
  Round 28 T1: `posed=../.. (all N seated in a V3 truck)` when every remaining mirror is seated in a V3 truck (kept beyond her
  radius on purpose; [enemy-sync.md](enemy-sync.md) 14.21).
* `enemy_sync 1` / `2`: on / off (2 releases every mirror at once: `[enemy] sync off (debug action): n mirrors released`).
* `enemy_sync 3`: the mirror table (`[enemy] mirror id=.. frozen .. err .. m lease age .. ms slot .. pose age .. ms a88 .. ea4 ..`;
  round 17: `.. entity .. host state 0x.. outcome <none|faint|sleep|restrained|dead|down>`, the host's newest SEN1 state bits
  (kRealized 0x01, kDead 0x02, kPosed 0x20, kHidden 0x40, kSeqHeld 0x80) and the host's outcome as known here). Round 17 (R2)
  adds one line: `[enemy] menu keep (round 17): <on | off (enemy_menu_keep=0) | off (enemy_pause_keep_s=0)>; our menu <activity
  | screen (no menu state named; Sam asleep) now | none>, the partner's <activity now | none>; host keep <off | armed | ON (her place held)> (runs n, place used n ticks),
  her camps kept <ON | no> (runs n); guest keep <ON | off> (runs n, mirrors kept n, down n; tail held n); backstop kept n`
  (docs/enemy-sync.md 43).
* `enemy_sync 6 <0|1>` (hidden runs): the far placement's variant A (save, place, restore) / B (also +0x1089 and the re-path).
* `enemy_sync 7 <0|3>` (hidden runs): the driver's teleport cadence: 3 a teleport every 500 ms between the sets.
* `enemy_sync 9 <1|2> <0|1|2>` (hidden runs; round 23 C, [enemy-sync.md](enemy-sync.md) 14.9): fakes a player down. 1 is the host's
  Sam and 2 the guest's Fragile. 0 clears the fake, 1 is "down" and 2 is "limbo". Faking the partner's player feeds the same state
  his beacon would, on this game only. Faking our own player also sends the code in our beacon, so the partner holds as for a
  real one. A link change clears both fakes. Log: `[enemy] enemy_sync 9: host Sam test: down (ours: also sent in our beacon |
  the partner's: here only; applied at the next tick)`. The next tick logs `[enemy] host Sam down (test: down; enemy_sync 9
  fake): holding n mirrors, hiding m (...)`, and a clear logs `[enemy] host Sam back: resuming n (...)`;
  the faking game logs `[enemy] our Sam back (enemy_sync 9 fake cleared): told the partner` (round 23 F; a real recovery
  says `1 s not down`). With
  `enemy_down_hold=0` the down line says the old rules apply. `enemy_sync 0` adds the `[enemy] down hold: ...` line.
* `enemy_sync 10 [0]` (round 45 G87, [enemy-sync.md](enemy-sync.md) 34): the per-GUID id table. `[enemy] idtab: on|adopted|
  not adopted|not sent|off (enemy_idtab=0) (partner takes it|does not take it|not known yet), role .., ours n pairs (censuses n);
  sent|the host's: table #n [complete] (rx, bad; sent maps, packets); host pairs n, hers n: bound n, host only n, moved n,
  collide n, dup n, hers only n; refused ids n (collide n), mirrors released n, binds n; reinforce guard on, blocking now|...
  (refused n / n, passed n / n)`, then (the guest) `[enemy] idtab: frozen mirrors n: every one the same GUID in both worlds`
  (or `... k NOT the same GUID in both worlds`: a bug).
  `enemy_sync 0` prints the same lines.
* `enemy_sync 10 1 <id | -1 | 0>` (hidden runs, guest only): makes her GUID for one id differ from the host's (as if her
  actor of that id were another enemy). -1 picks the first frozen mirror, 0 clears the fake. Log: `[enemy] idtab: test: her
  GUID for id=XXXXX differs from now (it is a frozen mirror here)`; the next census releases that mirror (`[enemy] idtab:
  mirror id=XXXXX released: ...`) and refuses it (`[enemy] idtab: id=XXXXX not bound: ... her actor of this id is ANOTHER
  GUID ...`); a clear binds it again.
* `enemy_sync 10 2` (guest): the reinforce guard's check: forces the block for one call of each detour
  (RequestMuleReinforce / RequestReinforceForEachRoute, with zero arguments): `[enemy] reinforce guard: dev check: both exports' detours
  called with a forced block: refused, nothing called (refused a -> b)` (the check's own calls are then taken off the real refusal counters).
* `enemy_sync 10 3 <1 | 0>` (round 45 review fix; hidden runs, guest only): `1` reads the host's beacon world counter as moved
  on (as if he loaded another save while her world stayed): `[enemy] idtab: the host's world moved on without hers (adopted ..
  with his world n in her world n; now his table .., beacon .., world n): his print refused here until her own world changes`,
  then `the host's print dropped (the host's world moved on without hers)` and `sync off: the host's per-GUID id table is not here
  yet`. `0` clears the fake and her pin as her own world change (a follow load) does: adopted again. `enemy_sync 10` (the guest)
  adds `[enemy] idtab: pinned host print .. (his world n, in her world n; hers now n)[: HIS WORLD MOVED ON WITHOUT HERS, ...]; his
  world moved on n time(s), too few bound n time(s)`.
* `enemy_sync 11 [0]` (round 45 G90, [enemy-sync.md](enemy-sync.md) 35): the corpses. The host: `[enemy] corpses (host):
  partner takes them|...; n tracked (lying, carried, hidden, unloaded, gone); changes, sent n entries in n messages (epoch, ver);
  test states n` and one line per corpse; the guest: `[enemy] corpses (guest): on|off|...; records n, lying frames n; corpse
  mirrors shown lying n, hidden here n; rx n (bad, old); kept n, hides n, released hidden n, frozen again lying n`.
* `enemy_sync 11 <1..5> [id | 0]` (hidden runs, host only): the state the host's CORPSE reports for that dead enemy from now (0:
  the newest corpse), a test: 1 lying, 2 carried, 3 hidden, 4 unloaded, 5 gone. `[enemy] enemy_sync 11: corpse id=XXXXX
  reported as <state> from now (a TEST state; its real state: ..)`; the message carries the test flag (her line says `a test
  state`). `enemy_sync 11 -1` clears every test state (also cleared on a link change).
* `enemy_sync 12 [0]` (round 45 G100, [enemy-sync.md](enemy-sync.md) 36.4): the carried down MULEs. The host: `[enemy] carried
  down MULEs (host): partner ...` (tracked, changes, sent, test states); the guest: `[enemy] carried down MULEs (guest): on|off;
  records n (rx n); hidden now n (hides n, shown again n); her pick-ups refused n (now n)`. Also in `enemy_sync 0`.
* `enemy_sync 12 <1..5> [id | 0]` (hidden runs, host only): the state the host reports for that knocked-out / asleep / tied MULE
  from now (0: the tie keep's newest, else the newest down MULE), a test: 1 lying, 2 carried by his Sam, 3 hidden, 4 unloaded,
  5 gone. `[enemy] enemy_sync 12: down MULE id=XXXXX (<outcome>) reported as <state> from now (a TEST state of the carried-MULE
  entry)`; her line says `a test state`. `enemy_sync 12 -1` clears them (`n carried-MULE test state(s) cleared`).
* session.ini (round 45 G91 / G100): `enemy_tie_keep=<s>` (default 60, 0 off = the game's own decay, max 600: how long the
  owner keeps a partner's tie-up full; [enemy-sync.md](enemy-sync.md) 36.2), `enemy_carry=0|1` (default 1, needs `enemy_corpses`:
  carried down MULEs hidden on her mirror, her pick-up of a host-owned mirror refused). Logged as `[config] enemy_tie_keep=N
  enemy_carry=N`.
* `enemy_sync 13 [0]` (round 45 G94 / G95, [enemy-sync.md](enemy-sync.md) 38): the pause keep and the camp alerts. `[enemy]
  pause (round 45): keep ON|off (enemy_pause_keep_s=N; partner stopped now, N s | no; keeps n, capped n, longest N s, notices
  n); this game stopped 0|1; camp alerts on|off: sent n, tests n, no peer n, received n (bad n), raised n, skipped n`.
* `enemy_sync 13 1 [phase 3..5]` (hidden runs, guest only): a TEST ALERT (SCB1 type 15, flagged `kAlertTest`) for her nearest
  camp whose members are all frozen mirrors of the host's (its phase, the 10 s gap and her distance not checked; the host must
  take camp alerts: `kCap2EnemyAlert`). `[enemy] camp alert cp X -> host (a TEST: enemy_sync 13 1): ...`; the host's `[enemy]
  camp alert from the guest (a TEST) (cp X, her camp's phase P): n=N members, raised R to caution, skipped S`.
* `enemy_sync 14 <s> | 0 | -1` (issue #30, [enemy-sync.md](enemy-sync.md) "Issue #30: her punches on a mirror"; hidden runs,
  either game): the melee diagnostic on for s seconds (at most 300), off with its summary (0), or the summary now (-1). While
  on, the enemies within 30 m of our Sam (the guest: her frozen mirrors; the host: his own realized ones, the vanilla
  reference) are read every tick (the actor's place, any physics character mover the physics world has for it, the drawn
  pelvis, joint 1) and our own Sam's attack queries (a lane on ephit's sphere / capsule detours, never changing a query) are
  measured against the nearest within 5 m. Lines: `[enemy] melee diag on for N s (separation off|ON|not on the host; our attack
  queries watched)`; every 500 ms for the nearest within 4 m `[enemy] melee diag near id=XXXXX: ...` (the actor's and our Sam's
  places, the capsule and pelvis offsets, speed, drive error, pose slot); once per enemy `[enemy] melee diag capsule id=XXXXX:
  ...` (why no capsule: the +0x5A0 reference, the CapsuleComponent by name, the entity's mover and its RTTI, every
  PhysicsCharacterMover found in the entity or its components, the component count); the first 48 queries `[enemy] melee diag
  query #n: ...`; and `[enemy] melee diag summary (<why>; separation off|ON|not on the host): n samples (...); capsule vs actor
  ...; drawn pelvis vs actor ...; her queries n (...): centre to pelvis p50 .. p95 .., to capsule ..., to actor ...; her Sam to
  the pelvis p05 .. p50 .. p95 .. m (inside 0.5 m: n), to the capsule ...; separation pushes n (largest .. m); the host's own
  enemies (the vanilla reference)|her frozen mirrors`.
* `enemy_sync 15 <0|1|-1>` (issue #30; hidden runs): the separation (a mirror's driven place kept 0.6 m out of her Sam's body)
  off / on for this run, -1 back to the key (`enemy_mirror_separate`, default 1): `[enemy] separation off|ON for this run
  (enemy_sync 15; key n; pushes so far n, largest .. m)`. The start-up lines: `[enemy] mirror capsule checks (issue #30): 9/9
  ok` (the diagnostic's physics mover reads) and `[enemy] mirror separation (issue #30): ON (...)|off
  (enemy_mirror_separate=0)`.
* session.ini (round 45 G94 / G95 / G98): `enemy_pause_keep_s=<s>` (default 120, 0..600, 0 the old rules: her camps stay hers
  while her game is stopped), `enemy_camp_alert=0|1` (default 1: her world's alert of a host-owned camp relayed),
  `shots_replay_noise=0|1` (default 0: a partner's replayed rounds make no AI noise here). Logged as `[config]
  enemy_pause_keep_s=N enemy_camp_alert=N shots_replay_noise=N`.
* session.ini (round 45): `enemy_corpses=0|1` (default 1), `enemy_owned_lethal_guard=0|1` (default 1: her lethal rounds on the
  enemies she owns dropped while lethal rounds are refused), `enemy_hits_lethal_stagger=0|1` (default 0, opt-in: her lethal
  rounds sent as non-lethal staggers, attack 0x47 with no damage). Both act only with `enemy_hits_lethal=0`: since 2026-12-06
  (the user's decision) `enemy_hits_lethal=1` is the default and her lethal rounds go through ([enemy-sync.md](enemy-sync.md)
  35.4). `enemy_sync 0` adds `[enemy] hits: lethal rounds (lethal n,
  stagger n): staggered n, her owned ones dropped n (guard on|off), notice posted|not yet`.
* `enemy_look <id | 0 | -1 | -2 | -3 | -4> <m> [aim height m]` (hidden runs): our Sam m from an enemy, facing it (the topmost
  ground). 0 the nearest (the guest: a frozen mirror; the host: a realized enemy), -1 the one the partner body faces (within 25
  deg and 60 m; else the one nearest the partner), -2 the newest replayed shooter (the host: the newest sent one, round 16b),
  -3 m behind it on its line to the partner, facing him, -4 m to the side of that line, facing the shooter. The look points the
  next steered aim (`shots 4 <deg> 1|2`) at it, following the enemy for 60 s at the aim height over its root (default 1.2 m;
  -4: a fixed point on its line for 20 s). `[enemy] look id=XXXXX dist .. m (<how>; it stands at ..): <teleport>`.
  The guest's picks of a frozen mirror (0, -1 and -1's fallback, and `-12`'s nearest live mirror) never take one seated in a V3
  truck (round 28 T1: kept hidden, or posed at its seat with its capsule out of the world, so her rounds never reach it; runs
  20261128-233419 / -225014 of two-games-enemy-mirror picked one); 0's `<how>` reads `the nearest frozen mirror not seated in a
  V3 truck`. An id given explicitly is taken as before.
* `enemy_shot_test <id | 0> [1]` (hidden runs, the guest): 3 enemy replays (kind 2) level at our Sam's chest from 2 m, on the
  mirror's side (its hand's line and 50 deg either side; round 16b: from 3 m along a sloped line they could start in a wall) (0: the mirror of the last `enemy_look`, else the nearest), with the last received fast
  enemy round's ids (else attack 0x56 at 300 m/s); 1 = nohurt (the Sam filter drops it once). 2 s later `[enemy] shot test:
  ref match=1 kept (enemy_shots_hurt) | dropped (nohurt) amount A health H0 -> H1`.

M0 "no statues" (round 20; `session.ini enemy_host_guard` 1, `enemy_entry_err_max` 0 (off), `enemy_host_far` 1500, `enemy_host_hide` 0;
[enemy-sync.md](enemy-sync.md) 8.10): `enemy_sync 0` adds `[enemy] host guard (M0): on, entries refused n (host unrealized /
hidden / far), mirrors released n (...), hidden here for the host now n; entry err max 0 m, host far 1500 m`; a release logs
`[enemy] lease released id=XXXXX: host unrealized | host hidden | host far (...)`. A new world forgets the copies hidden here
(`[enemy] the world changed: n + n hidden mirror(s) of the old world forgotten`); the switch off, a fault and a link change
show them again (`shown and woken again (off | a fault | the link changed ...)`). The stimulus probe logs `hers forgotten`
when the game reused its stimulus or the world changed (no remove).

Scenarios: `two-games-enemy-mirror`, `two-games-enemy-statues` (M0).

P1b / P1c, ownership per camp (`session.ini enemy_owner`; round 21: on by default with `enemy_hits`, the P1c gate
`two-games-enemy-camp` passed; not settable by players: the launcher's session.ini is one-shot; `enemy_sync 5` and `8` do nothing
without it; [enemy-sync.md](enemy-sync.md) sections 10 and 13). Its sub-keys (each default 1): `enemy_owner_outcomes` (her downs
carried onto the host's copies at the return, the outcome setter 0x142AA8000), `enemy_owner_hits` (the host's hits on his
copies of hers relayed to her game), `enemy_follow_guard` (the host hides a copy of hers she reports unrealized, held or
hidden (not down) for a second, or silent 3 s), `enemy_attack_registry` (shots with attack ids up to 0x194 travel when the game lists them; partner part bit 64).
`[config] enemy_owner=1 (default: on with enemy_hits) outcomes=1 hits=1 follow_guard=1 attack_registry=1` at start.

* `enemy_sync 0` adds `[enemy] own: on|off (why), owned here n=.., guest-owned n=.., pending n=.., changes take .. back ..
  forced .. refused .., no-owner>1s .., two-thinking .., resets .., gen ..`.
* `enemy_sync 5`: the ownership table (`[enemy] own id=XXXXX owner host|guest epoch n pending .. ms phase n guest phase n damaged
  n d_g .. d_h .. hold .. s follower none|mirror|far`; the guest's rows end `(here)`), then the `owned here` line.
* `enemy_sync 8 <0|1>`: ownership off (a reset: every enemy the host's, `[enemy] own reset (off here)`) / on.
* `enemy_own <id | 0 | -5> <1 | 2 | 3 | 4>` (the host; hidden runs only until round 25, real games too since round 26: [enemy-sync.md](enemy-sync.md)
  14.19): a forced hand-over (reason 7) of the enemy's whole camp (P1c; the
  id's, the host-owned enemy nearest the partner body (0) or the guest-owned one nearest it (-5)) to the host (1) or the guest
  (2): `[enemy] camp cp XXXXX -> guest (forced: n=..` / `-> host (forced: n=..`; the rules apply afterwards.
  Round 24, a single enemy (`enemy_own <id> 3` / `4`): mode 3 hands ONLY that enemy to the guest with the usual OWN sequence
  (`[enemy] own: XXXXX alone forced to the guest (enemy_own 3; the next walk)`, then `[enemy] single OWN id=XXXXX -> guest
  (forced; camp members left: n; <camp>, n other member(s) hers already; guest .. m, host .. m; epoch ..; its camp is not decided
  until it is back)`, or `[enemy] single OWN id=XXXXX not handed over: <why>`). The other members stay with their owner (on the
  guest: frozen copies of the host's); while it is hers the camp is held out of the camp rules (no CampDecide, no take / back /
  straggler; `[enemy] camp <camp> held: a single member is hers (...)` every 5 s; a whole-camp `enemy_own .. 2` is refused) and
  the loose-member loop leaves it alone. Mode 4 (or 1 on a single id) gives it back: `[enemy] single OWN id=XXXXX -> host (forced
  give-back; epoch ..)`, then the usual `[enemy] OWN id=XXXXX back here (...)` and `[enemy] single OWN id=XXXXX back here (<how>;
  hers .. s): its camp <camp> is decided again after the 15 s hold`. An ownership reset clears the singles. Its own forced backs
  still apply while the camp is held (a lost OWNACK, her silence, the range, unrealized there, a game sequence on the host's copy;
  not the proximity backs): `[enemy] single OWN id=XXXXX -> host (<reason>; guest .. m, silence .. s): its camp is decided again
  once it is back` (round 24 review).
  Round 26 (at the user's request): mode 3 in a real game is how to start a single take: the host opens the debug menu and runs
  `enemy_own 0 3` (the MULE nearest her body) or `enemy_own <id> 3`, and `enemy_own -5 4` / `enemy_own <id> 4` to give it back.
  With `enemy_single_rule=1` (now the default) the host may answer `[enemy] single OWN id=XXXXX held: RULE-B (...)` (it waits up
  to 20 s until the MULE faces her within 60 deg and 25 m, alerted) or `held: camp (...): the whole camp is taken instead` (a
  member of that camp was hers earlier); a straight pass logs `[enemy] single OWN id=XXXXX R1: a single take (...)`. Her game
  then runs the round-25 levers on it (all on by default; `[enemy] take know|camp|tickets|role|face ...` lines) and, with
  `enemy_m2_probes=1`, `[probe] P2 armed id=XXXXX lever a: by itself at her single take` and the D1-D8 lines (`enemy_m2` 2).
* `enemy_camp 0` (hidden runs, the host, round 21): the camp table, one row per camp near her or hers (`[enemy] camp row cp|loose
  XXXXX: owner host|guest, n=.. hers .., guest .. m, host .. m, r .. m, engage .. m, margin .. m, loaded .., phase .., camp ..`),
  then `[enemy] camp rows n=.. (of .. known; owned here n=..; carried .., carry failed .., down already .., followers hidden ..
  now .., stragglers .., no-take ..; her kills seen .., kept .., pending ..; own changes .., most in a minute ..)` (down already: carries skipped because the host's
  copy was down; no-take: members kept out of takes after her split refusals or her kill; round 47: her kills of enemies she owns
  that her SEN1 said dead, those carried although her newest frame no longer said so, and those still waiting for their return;
  round 49, M2 G08: the camps' own owner changes (every take and back but a test op's forced one) and the most of one camp within
  a minute this session, the -net gate being 2; each take / back line also ends `; change #n, k in the last minute`, with
  ` (FLIP-FLOP)` above 2).
* `enemy_camp 3 <id | 0> <k 0..2>` (hidden runs, either game): the outcome setter on our copy (0: the last `enemy_look`'s): k 0
  faint, 1 sleep, 2 restrained (`[enemy] camp test: outcome k 0 on XXXXX here: set | down here already | FAILED (state ..,
  ea4 0x..)`; the guest: one she owns; it is never set on a copy that is down already). On the guest's owned MULE it is then
  carried to the host at the return (`[enemy] OWN id=.. outcome carried: her faint -> faint here (k 0)`) and read back a
  second later (`[enemy] OWN id=.. outcome readback: k 0 -> now faint`; `: NOT TAKEN (a fallback)` or `: a mismatch (a
  fallback)` when the copy did not take it). A copy the host downed already: `her outcome faint not carried: down here
  already (sleep)`.
* `enemy_camp 4 <id | 0> <1 | 0>` (hidden runs, the guest, review fix round 21): her owned copy hidden (1) or shown (0) in her
  game, by id or the nearest standing one she owns (with 0 a fainted, asleep or tied-up one is skipped: the guard never hides
  a down one, round 23; a show with 0: the one hidden last): `[enemy] camp test: her owned copy XXXXX hidden
  here` / `shown here`. Her frames then say hidden, and the host's follower guard hides his copy after a second (`[enemy] OWN
  id=..: the host's follower hidden (her copy is hidden there)`) and shows it again (`the host's follower shown again (her frames
  say realized and free again)`).
* `enemy_look -9 <m> [h]` (hidden runs, round 21): the newest tie keep's MULE (round 45), else the newest outcome set here
  (`enemy_camp 3`) or carried here.
* `enemy_look -12 <s | 0 = 90 | -1 stops it> [attack]` (hidden runs, the guest, round 34 E; [enemy-sync.md](enemy-sync.md)
  section 29): the fire loop at the nearest live mirror (never one seated in a V3 truck) until the host's OUTCOME dead for one of them or the timeout. attack 0:
  her rifle (`enemy_look <id> 5 1.0`, `shots 4 2 2`, every 4.5 s); else test HITs of that attack (`enemy_hit_send <attack> 4
  <id>`, every 1.5 s). `[enemy] fire loop on: ...`, `fire loop: target id ..`, `fire loop: burst n at id ..`, `fire loop: id
  XXXXX dead (the host's OUTCOME) after T s, n bursts`, `fire loop: timeout after T s (...)`, `fire loop: stopped (...)`.
* `enemy_stall_test <s>` (hidden runs, round 34 H, the boss watchdog's B1 test; s 0..120, 0 ends it): the host sends no SEN1
  for s seconds (`[enemy] stall test: SEN1 not sent for S s (hidden runs)`); the guest holds her mirrors' silence release for
  s seconds (`[enemy] stall test: the mirrors' silence release held for S s (hidden runs; a statue for the boss watch's B1)`),
  so they stand as statues; `[enemy] stall test: ended (...)` when it runs out.
* `enemy_look -7 <m> [h]` (hidden runs): the nearest enemy the guest owns (the guest: hers; the host: its frozen copy).
* `enemy_look -8 <m>` (hidden runs, round 20): our Sam m in front of the enemy of the last `enemy_look`, along its facing, facing
  it (a "seen in the open" test: [enemy-sync.md](enemy-sync.md) section 12).
  Round 23 E: a negative m places our Sam that far behind it, along its facing, facing its back (`enemy_look -8 -10`; the
  log line says `behind it, along its facing`), for the M2 probe P1's "behind" step.
* `enemy_look -10 <m>` (hidden runs, round 27 M1): as `-8`, but 40 deg off the enemy's facing (the log line says `in front of it, 40
  deg off its facing`): the L1 probe's arm D puts our Sam there, in the enemy's view beside her.
* `enemy_look -11 <m> [deg]` (hidden runs, round 27 run 3; m default 15, deg default 25, below 90): our Sam m from the enemy of
  the last `enemy_look`, deg off its line to the partner body, on the side its facing is on, facing it (snapped to the ground):
  `[enemy] look id=XXXXX dist d m (g deg off its line to her, on its facing's side; it stands at x, y, z): <teleport text>`.
  `enemy_tgt 11` uses the same placement (esync::PlaceLocalOffLine) for TF0 / TF1 (170 m, 40 deg) and, along its facing, CS.
* `enemy_look -13 <m> [aim height m]` (hidden runs, round 35 P; m default 18, height default 1.4): the nearest boss of
  `enemy::BossActors` (Cliff or Higgs; the other modes walk MULEs only). Our Sam m from it on the line from where he stands, at a
  ground z (between his and the boss's when within 60 m and 10 m of height, else the boss's), placed by the dev_goto tracker
  (`dev::GotoFacing`, never the topmost-ground snap; `waitworld <s> goto` waits on it), facing it; the steered aim (`shots 4
  <deg> 1|2`) then follows its entity for 3 min: `[enemy] look boss id=XXXXX class cliff at 18.0 m (life l/max; it stands at
  x, y, z; Sam to x, y, z, <ground>): <goto line>`, or `[enemy] look boss: no boss known (the boss census has none): refused`.
  Round 35 S0: that z is the ground under the target spot when a static-layer ray (20 m above the slope's z to 200 m below
  it, `dev::GroundUnder`) finds one (`<ground>` = `the ground there`); else the slope's z (`the ground unchecked (ray r): the
  slope's z` / `no ground found there: the slope's z`), and dev_goto's ground check decides.

### Enemy hits (`enemy_dump`, `enemy_attack`, `enemy_ctx`, `enemy_hit_mode`, `enemy_hit`, `enemy_hit_send`, `enemy_hit_watch`; `session.ini enemy_hits`, default on with `enemy_sync`; [enemy-sync.md](enemy-sync.md) section 9)

P2: her hits on the host's enemies (enemy_combat.cpp). All hidden runs only except `enemy_sync 4`. A scenario action takes at
most 3 numbers, so `enemy_hit`'s part / owner / path are set apart (`enemy_hit_mode`).

* `enemy_sync 0` also prints the two P2 lines: `[enemy] hits on mirrors at OnHit n (ours n -> HIT n; others n), at the MULE
  handler n (ours n), passed from the bullet n, ours on a non-entity part n, deduped n, lethal refused n, far n, ring full n; sent
  n (..., values out of range n, stale n, capped n); HITRES rx n (applied n, refused n)` and `[enemy] hits: rx n applied n
  refused {off n, dead n, unrealized n, world n, rate n, far n, fault n, receiver n, attack n, hidden n, lethal n, values n};
  outcomes n tracked (epoch n); ...`.
* `enemy_sync 4`: the outcome table (`[enemy] outcome id=XXXXX <none|faint|sleep|restrained|dead|down> ver n (cause ..) state ..
  bits .. health .. stamina .. last HIT #n; her copy: health .. stamina ..`, her own frozen copy's vitals, which never change;
  the host's rows end `(host)`).
* `enemy_look -5 <m> [h]`: the newest HIT's enemy (the guest: sent, the host: applied; down and dead ones allowed); `-6`: the
  probe's pick.
* `enemy_dump <id | 0> <tag>`: the MULE's actor (0..0x1000), its DSMuleDamageComponent (0..0x700) and entity +0x80..+0xA0 as
  `[enemy] dump tag=T id=XXXXX <actor|component|entity> +0x...: <32 bytes>` lines, after one summary line (state, +0xEA0,
  +0xEA4, +0xEA8, health, stamina, sleep, restraint, the defeat +0x314, the head part +0x528). 0: the probe's pick, else the
  newest HIT's enemy, else the nearest realized live MULE within 150 m.
* `enemy_attack <attack>`: the attack registry's entry: damage +0x24, +0x28, stun +0x2C, the per-part values +0x30..+0x50, the
  ranges +0x68 / +0x6C, the flags +0x90 (bit 6 dedupe forever, 7 falloff, 8 the DamageInfo amount, 10 instant), lethal or not.
* `enemy_ctx <attack> <owner 1 body | 2 none | 3 sam>`: an attack context made (0x14298AC90) and inspected, nothing delivered:
  its class and type check, P+0x08 .. +0x68, Q(ctx+0x68), Q(ctx+0xE8) and the registry's player id.
* `enemy_hit_mode <part> <owner> <path>`: the next `enemy_hit`s' part (-1 none, -2 head: the component's head part, -3 chest,
  >= 0 an index), owner (0 credit, 1 body, 2 none, 3 sam, -1 the session's) and path (0 direct, 1 query, -1 the session's).
  Default: chest, the session's, the session's.
* `enemy_hit <attack | 0> [count] [id | 0]`: hits applied on THIS game with the host's apply code (150 ms apart; attack 0: the
  newest attack the watch saw, else 0x47; power 1.0, the point at the chest 1.2 m or the head 1.62 m over the root):
  `[enemy] hit test #n id=.. attack .. part .. owner .. path ..: applied (ctx .., P+0x0C .., serial 0x5D......, attacker id .. ->
  ..)` (the query adds `query: n in the sphere, n kept, DI part P at (..)` and `part head|chest=P`), then `HIT effect` and, on
  a change, `OUTCOME` (solo too: the enemies hit in the last 30 s). Round 47 (M13 D1): on the guest only on an enemy she owns
  (id, or 0: the newest `enemy_look`, e.g. `enemy_look -7`): her world's own hits, as her weapon's would be; otherwise `the
  guest: an enemy she owns only (enemy_look -7 first; at a mirror: enemy_hit_send)`. The run stops at a dead target: `[enemy] hit
  test: X is dead here (state n): k hit(s) left not applied[ (an enemy she owns: her kill)]`.
* `enemy_hit_send <attack> [count] [id | 0]` (the guest, hits on; P1c: the host too while it relays, at its follower of one she
  owns): test HITs (kind 4, power 1.0) at the mirror's chest through the capture path (0: the newest look's mirror). The relay
  logs on the guest `[enemy] relayed HIT #.. id=.. attack 0x.. from the host (kind test): applied to hers (relayed n, applied
  n)` (`refused: <why>` when her apply refuses it; the host's real rounds log `(kind bullet)`, `(kind direct)` for a melee).
  Round 45 (M11 G92, [enemy-sync.md](enemy-sync.md) 37.1): a negative count is a capture test on the guest: a HIT built as the
  OnHit detour would see it and run through the capture's own rules (`OursFor`, the lethal policy, the dedupes, `GuestCapture`):
  -1 melee (her Sam the attacker), -2 a thrown case (the cargo rule forced), -3 a ram (her vehicle forced; sent twice, so the
  second shows the ram dedupe). Logs `[enemy] capture test k/n id=X attack 0x.. as <melee|cargo|a vehicle ram|..>: hers (the
  capture's rules) | NOT hers`, then the usual `HIT sent ... (<source>)` or the refusal (`the same ram`, lethal).
  Round 46 (M12 G101): -4 her grenade's blast (no attacker of hers in the context, attacker id 0x1FFFFF): hers only by the throw
  rule (`throwrules::ThrowOurs`: a player throwable's attack, her newest throw `throws::OwnThrowNear` within 15 s and 30 m of the
  mirror; ElectricZone 0x17B only after an electric throw); the line reads `as a grenade's blast: hers (the capture's rules)
  [her throw's blast rule]` or `NOT hers (dropped)`.
* `enemy_hit_watch <id | 0> <0 | 1>`: observe only (its hits pass): every DamageInfo given to that enemy, at OnHit and at the
  MULE handler: `[enemy] onhit watch (at OnHit|at the MULE handler): id .. attack 0x.. kind bullet|job serial .. part ..
  amount .. attacker .. (our Sam n, his n) P+0x20 .. (our id ..: equal|differ) ... receiver <class> vt10 OnHit depth ..; point
  (..) valid ..; its health .. stamina ..`.

* `enemy_target <op> [id | 0] [arg]` (round 20 M1 probe, hidden runs, the host; [enemy-sync.md](enemy-sync.md) section 11):
  0 read her body, our Sam and the MULE (`[enemy] target read <who>: entity .. ; +0x170 (AI agent) .. ; +0x178 (faction) ..
  index n`, `[enemy] target read: IsHostileTowards MULE->body .., MULE->Sam .., ...`, the MULE's AIIndividualComponent and
  phase object); 1 / 2 L1 `AlertForEntityWithPerfectThreatInfo` / `AlertForEntity` -> arg 0 her body | 1 our Sam (`[enemy]
  target L1 ...`); 3 L3 RisePhase to arg 1..5 (`[enemy] target L3 RisePhase id=..: phase object .. a -> b`); 4 arg 0 / 1 her
  body's hit watch (hits logged as `onhit watch ... id 00000`); 7 follow for arg s (`[enemy] target follow id=.. t=n s: ...
  facing .. deg; <her body: dist, deg off>; <our Sam: ...>; MULE state .. bits .. phase ..`). 12 byte-checked sites
  (`[enemy] target probe: byte checks (12 sites): ...`; a mismatch turns that lever off).
  Round 20 M2 ([enemy-sync.md](enemy-sync.md) section 12): 8 reads the visual stimuli: our Sam's and her body's
  `AIVisualStimulusComponent` (`[enemy] stimulus <who>: ...`), ours, and a walk of the AI manager's live visual and aural
  lists (`[enemy] stimulus visual #n (Sam's agent, .. m from our Sam): ...`, `[enemy] stimulus walk visual: n live (...); by
  source: ...`); 9 arg 0 removes ours, 1 makes one for her body's agent with our Sam's visual resource (his component's, else
  his stimulus's in the list), 2 the same plus his component's message, 3 the decoy (our Sam's agent, its place written to her
  body each tick) (`[enemy] stimulus: hers made (mode n: ...)` / `hers not made (...)` / `hers removed (...)`; while one is
  made, the follow (7) also logs `[enemy] stimulus hers: at ..`). 10 byte-checked sites (`[enemy] stimulus: byte checks`).
  Probes only: none of it changes play outside hidden runs.

* `enemy_m2 <probe> [id | 0] [arg]` (round 23 E, the M2 probes; hidden runs and `session.ini enemy_m2_probes=1`, default 1 since
  round 26, the action itself still hidden runs only; a real game gets the P2 window, lever a, by itself at her single takes;
  [enemy-sync.md](enemy-sync.md) section 14.11). Probes: they only read the game (every read fault-free or behind an SEH guard),
  except P2's forced hand-over and its levers. Each logs `[probe] P<n> ...` lines and exactly one `[probe] P<n> result ...` line,
  also when it is skipped (`... skipped (<why>)`). Id 0: the last `enemy_look`'s enemy, else the first frozen copy here not seated in
  a V3 truck, else the nearest realized MULE. Off: `enemy_m2_probes=0 (the M2 probes are off)`.
  * 0: the byte checks (`[probe] P0 byte checks (...)`, `[probe] P0 result: knowledge ok|OFF, raycast .., perception ..,
    stimulus +0xA4 ..; ...; role n`). A mismatch logs `[probe] byte check FAILED: <site>` and turns that probe off.
  * 1 `<id> <s>`: a copy's knowledge (DSAINoticeAndKnowledge) every 0.5 s for s seconds: where it was found (`[probe] P1
    knowledge id=.. at <path>`), its entries' types, and whether a PlayerVisual entry for our Sam is being written (fresh: its
    bytes changed within 1.5 s), was written once and left (stale) or is missing (none): `[probe] P1 result id=XXXXX copy
    frozen|live: knowledge <path | not found>; ... PlayerVisual of our Sam: fresh|stale|none (fresh n, stale n, none n)`.
  * 2 `<id> <lever 0..3>` (the guest): armed; when the enemy is handed to her game (`[probe] P2 owned id=..`), the lever is
    applied (a nothing, b a test hit owned by her Sam, c AlertForEntityWithPerfectThreatInfo -> her Sam, d' her Sam's own visual
    stimulus +0xA4 three times for 1 s), and the copy is sampled every 0.1 s for the whole 20 s window (round 24; was 15 s and
    ended at the first shot). Round 24 counts its hits on our Sam (the hit observer's "an owned enemy hit our Sam" attribution,
    per enemy): a hit is a shot's when its shot count rose within 2 s before it, else melee; hit messages under 300 ms apart are
    one attack (a melee swing sends a burst). Lines: `[probe] P2 state id=XXXXX at the hand-over|t=N s: state .. bits .. a88 ..;
    phase .., AI phase ..; camp cp XXXXX phase .. (live|the walk's); other members here n: frozen n, owned here n, running n;
    Sam .. m, .. deg off its facing; shots n, hits on our Sam n` (at the hand-over and every 1 s; state is the actor's ea0,
    bits its ea4), `[probe] P2 id=.. first melee hit on our Sam after N ms` / `first hit on our Sam by its rounds after N ms`, then
    `[probe] P2 result id=XXXXX lever <a..d'>: turned N ms|never, shot N ms|never; first attack after N ms (shot|melee) | never,
    hits on our Sam n (shot n, melee n; attacks n; shots n); all owned hits on our Sam n (...)`, or `not handed over here (no
    hand-over in 90 s)`.
    Round 25 ([enemy-sync.md](enemy-sync.md) 14.18): the third number packs the lever and the window, `v = lever + 100 x secs`
    (`3000`: lever a for 30 s; `4`: lever e for 20 s; 0 secs = 20, at most 40), levers 0..6: e (K1: the game's forced player
    visual), f (C1: her camp forced to 5 at the take), g (T1: tickets of frozen copies returned); e / f / g act inside her take
    itself (the lever keys' own code). In the window the guest also logs, on a 0.25 s schedule for the first 3 s and then every
    1 s: D1 `[probe] P2 pos id=XXXXX t=..: (x,y,z) facing .. deg, .. m/s; Sam .. m, .. deg off`, D2 `[probe] P2 know id=XXXXX
    t=..: K .., n entries (types); force flag n at (..); focus .. [I]` plus one `... entry: <Type>(0xNN) at (..) age .. mem ..
    actor .. flags .. key ..` per PlayerVisual / CPOrder / PlayerLastKnown / InCombat / Damaged entry (or `entry: none`); once a
    second D3 `[probe] P2 camp cp XXXXX t=..: phase .. req .. prev .. counter ..; alert (..); entry1 valid ..; entry2 valid ..;
    rr ..; member ..` (also `before the take` / `after the take`), D4 `[probe] P2 mate id=XXXXX t=..: (..) .. m from ..; vehicle
    e20 .. seat ..; phase ..[; parent <class> at (..)]` (the camp's members running in her world) and D5 `[probe] P2 tickets
    id=XXXXX t=..: group .. (class) level n: n entries (+0x428 .., table ..; parent ..); key .. avail .. holders .. <ids, * a
    frozen copy>` or `unknown link (...)`; at the end `[probe] P2 path id=XXXXX: max distance .. m at t .., first 10 s .. m,
    walked .. m, end (x,y) (..), stopped at t ..|moving at the end, facing her at t ..|never facing her`.
    Round 25 e: D8 `[probe] P2 posts id=XXXXX: cp list n (on n), MULE at (x,y); nearest #k .. m; #i (x,y,z) .. m; ...` (the
    camp's post spots, read only, with D3's `before the take` line). Two more take keys act inside her take, not as P2
    levers: R2 `enemy_take_role=1` (`[enemy] take role id=XXXXX: role 1 -> 0 while hers (cp ..)` | `role n kept` | `skipped
    (..)`, and at the end of the take `... given back: role restored to 1` | `not restored (..)`) and F1 `enemy_take_face=1`
    (`[enemy] take face id=XXXXX: turned from N to M deg off (Sam .. m)` | `not turned (Sam .. m, .. deg off)` | `skipped
    (..)`; a fault turns F1 off). Neither helped ([enemy-sync.md](enemy-sync.md) 14.18); round 26 turned every round-25 key on by
    default at the user's request, in real games too (14.19; each off with `=0`).
  * 3: the perception reads: the partner body's and our Sam's entity +0x314, and the stimulus +0x88 of our agents' visual
    stimuli in the AI manager's thread-safe list (`[probe] P3 result: ...`).
  * 4 `<id> <s>`: the game's raycast (0x141C20CE0, the visual sense's own filter) from a copy's eye (+1.6 m) to our Sam's chest
    (+1.0) and head (+1.5), one call a tick, alternating: `[probe] P4 start ..`, state changes, `[probe] P4 result id=XXXXX copy
    frozen|live: n calls; chest clear n blocked n, head clear n blocked n; Sam .. m`, or `[probe] P4 skipped (<why>)`.
  * 5 `<id> <s>` (the host's own MULE): phase, state, facing and knowledge every 0.25 s (a line a second or on a change):
    `[probe] P5 start #n ..`, `[probe] P5 #n t=..`, `[probe] P5 result #n id=XXXXX: Sam .. m at the start; phase start a end b
    max c, .. first raise ..; ... PlayerVisual of our Sam ..`.
  * 6 `[id | 0] [m]` (default 200 m): every realized MULE within m of our Sam (or the id): its parent chain (entity +0x70, up to 6
    levels) and its ride fields (actor +0xE20 the vehicle id, +0x3C0 the seat): `[probe] P6 id=XXXXX SEATED|not seated at .. m:
    parent chain (+0x70) ..; ride fields ..`, then `[probe] P6 result: n MULEs within .. m, seated n (by the parent chain n, by
    the ride fields n)`.

Scenarios: `enemy-hit-probe` (P2-0, solo), `two-games-enemy-hit` (the gate), `two-games-enemy-target-probe` (the M1 probe),
`two-games-enemy-stim-probe` (the M2 stimulus probe), `two-games-enemy-probe` (round 23 E: P0-P5), `trucks-m2-probe-solo`
(round 23 E: P6), `two-games-enemy-single` (round 24: P2 on one MULE handed over alone, `enemy_own <id> 3`, against a whole
camp), `two-games-enemy-single-walk` and its -know, -camp, -tickets, -hold, -role, -face, -roleface arms
(round 25: the WALK-AWAY and BEHIND cases; enemy-sync.md 14.18; round 26 pins the other keys to 0 in each),
`two-games-enemy-single-defaults` (round 26: the new defaults from the launcher's own files, one single take, R1's camp take).

* `enemy_l1 <op> [a] [b]` (round 27 M1, the L1 probe; hidden runs only, no `session.ini` key; [enemy-sync.md](enemy-sync.md)
  section 15). Does a host MULE go for her partner body once the body carries a visual stimulus made with our Sam's own resource
  and the local player's id (lever L1)? Every op logs `[probe] L1 ...` lines; the first op byte-checks 31 sites (`[probe] L1 byte
  checks (n): stimulus ok, classifier ok, ...`; a mismatch logs `[probe] L1 byte check FAILED: <site>` and turns that part off) and
  puts in three read-only counting detours (the classifier, the result append, the sensor results: `[probe] L1 detours ...`).
  * 0: the reads: `[probe] L1 reads: singleton ..; her agent .. points ..` and `[probe] L1 reads: Sam stim .. off (..) a0 .. a4 ..
    b0 ..; resource ..; getter resource .. (the same as | not Sam's)`, then a counts line.
  * 1 `<0 | 1>`: her stimulus off / on (L1): `[probe] L1 hers made #n (...)` / `hers not made (<why>)` / `hers removed (...)` /
    `hers forgotten (...)`. While it lives the tick writes its place (her body + the offset our Sam's own has), velocity,
    multiplier (1.0 or op 2's), +0xA0 / +0xB0 (our Sam's) and the player id.
  * 2 `<vis x100>`: her multiplier forced (0: she hides). In arm D it also marks the switch phases (0 -> 1 she hides, 1 -> 2 back).
  * 3 `<id> <s>`: the watch, 4 Hz: `[probe] L1 watch id=XXXXX t=..: phase .. ea4 ..; faces her .. deg / Sam .. deg; ...; PV n at
    <her | Sam | none> ..; LK n at ..; goal .. id 0x.. mode .. +68 0x.. +6C 0x.. place -> her|Sam|none|- .. m; shoot pt -> ..; aim
    -> ..; daemon .. centre -> ..; cp alert -> ..; rounds n` (run 2: the shoot goal's +0x68 / +0x6C and its +0x48 place; `shoot
    pt`, the host only: the body shoot job's last aim point from `enemy_tgt`'s bit 32 record, `<her|Sam|none> mode m a s (calls n
    redir n)`, `none (...)` before one, `-` when the MULE is not registered), and `[probe] L1 round id=XXXXX #n: closest her .. m,
    Sam .. m (n new; ...); angles her/Sam/facing h/s/f ... deg; yaw ..` per sample with new rounds (each round's angle off the
    line to her chest, to Sam's chest and off the MULE's facing; -1 unknown). On the guest her own Sam is "her" and the partner body "Sam": the watch of
    her frozen copy ends with `[probe] L1 result arm U21 id=XXXXX: ...`.
  * 4 `<arm> <id>`: an arm starts (1 A, 2 B, 3 C, 4 D, 7 G): `[probe] L1 arm X id=XXXXX: start (...)`, the watch until op 8.
  * 5 `<0 | 1>` (the guest, arm F): her own stimulus standing / crouched: `[probe] L1 vis (standing|crouched): a4 .. a0 .. b0 ..`;
    op 5 1 logs `[probe] L1 result arm F: standing=.. a4_stand=.. a4_crouch=.. lower=0|1 ...`.
  * 6 `<id> [s]` (default 10 s): re-calm: SetPhase 0 on it and every member of its camp, its CP forced to phase 0 (run 2: with
    `enemy_owner=0` the camp is walked on demand, `esync::CampWalkNow`), again every 500 ms while it, a member or the CP reads
    alerted (about 20 per 12 s at most). Run 3: the CP is forced only when it reads alerted (3..5); it rests at PreCaution (2).
    The start line: `[probe] L1 calm #n id=XXXXX: phase 0 on n members, the CP <at c (resting, not forced) | forced 0 (was c, now
    c) | at c (not 3..5, not forced) | unread (not forced) | not found | skipped (byte checks) | FAULT>` (FAULT only for a real
    fault). Every 500 ms: `[probe] L1 calm #n id=XXXXX t=..: phase p, members at 3-5 n/m, members at 1-2 n (first XXXXX), cp c,
    PV n age a at her|Sam|none d m, LK n; quiet q s[; re-applied]` (cp -1 no CP known, -2 unread). Ready: it and every member at
    phase <= 2, the CP at 0..2 (or none), every PlayerVisual entry >= 3 s old and > 3 m from both players, held 1.5 s:
    `[probe] L1 calm #n id=XXXXX: ready|timeout (t s; phase p; PV n LK n; n applies); members at 3-5 n/m, cp c; CP forces n, PV
    age a[; blocked by <phase p | members at 3-5 n | cp c | knowledge unread | PV fresh (age a, d m) | quiet only q s>]` (the
    blocker only on a timeout: the first rule that failed).
  * 7 `<id> [attack]` (default 0x157): the partner-tackle sphere query (layer 0x36, 1 m) at her chest with that MULE's attack
    context; nothing is delivered: `[probe] L1 melee query id=XXXXX attack 0x..: r .. ; seen n, her body n, Sam n`.
  * 8: the arm ends: one `[probe] L1 result arm X id=XXXXX: key=value ...` line (noticed, turned_her / turned_sam, approached_*,
    aim_*, fired, at_her / at_sam, pv_*, lk_*, daemon_*, cp_alert, switch_*, melee_*, the classifier / append / sensor counts;
    run 2: `fired_p=`, `at_her_p=`, `at_sam_p=` per switch phase 0/1/2, `pv_age0=` the youngest PV entry's age and `stim_age0=`
    her stimulus' age at the first sample, s, -1 none). `noticed` is the first sample with a PlayerVisual entry at her younger than
    0.5 s; `pv_start=1` only when that first sample's PV at her is older than her stimulus.
  * 9: stop: hers removed, the watch ended, `[probe] L1 decision: P-full | P-aim | P-nofire | P-notice | FAIL (...)` when B, C or
    D ran, `[probe] L1 stop`.
  Safety: every path that removes her partner body first clears the stimulus' agent (`[probe] L1 release (<why>): ...`); it is
  removed a tick later only while still in the AI manager's live list (else `hers forgotten`). Scenario
  `two-games-enemy-l1-probe`; checker `tools/testenv/enemy-target.py <run folder>`.

* `enemy_tgt <op> [a] [b]` (round 27 M2 / M3 / M4; op 0 in any session, the rest hidden runs only; [enemy-sync.md](enemy-sync.md)
  section 16). The partner stimulus (`enemy_partner_stim`), SPV1, the target pick (`enemy_target_pick`) and the redirects
  (`enemy_target_redirect`); nothing here acts unless one of those keys is on (op 9 needs `enemy_partner_stim`). Round 27 M4:
  the keys are on by default with `enemy_hits` (1 / 71 / 35; 16.1), the destroy guard (16.2) replaces the hidden-runs-only
  refusal. The stimulus is
  made by the host only (the guest logs `[enemy] pstim not made (the guest (host only))`). The first tick with a key on
  byte-checks every site (`[enemy] tgt byte checks (n): stimulus ok, ..., MULE members ok, player objects ok, redirect 1 ok, 2a ok,
  2b ok, 4 ok, 16 (vehicle chase) ok, 32 (shoot actor) ok; redirect 8 deferred (not built)`; a mismatch logs `[enemy] tgt byte check FAILED: <site>`
  and turns that part off; run 3: bit 32 also checks the MULE carrier's wrappers, DSMuleWeaponComponent's vtable 0x143DBA800,
  and its GetTargetPosition wrapper gets its own detour). After a stop or a fault ops 1..13 refuse (`tgt stopped (<why>)`); op 0
  still logs the status, with `; shoot32 vt_other n noslot n` on its summary (the job's calls on a carrier that is neither the
  MULE's nor the plain NPC's, and on a MULE carrier not registered). Once per run: `[enemy] tgt shoot 32: the job's carrier has
  vtable 0x.. (not the MULE's / the NPC's); not counted`, `[enemy] tgt shoot 32: carrier 0x.. entity 0x.. is not a registered
  MULE`, `[enemy] tgt onhit_bad first: receiver XXXXX aref 0x.. att 0x.. vt 0x.. node 0x..`. Once per MULE per arm: `[enemy] tgt
  mismatch id=XXXXX: pick her|Sam|none, place says her|Sam|none (entry type 1|85 age a s)`. A pick change logs the rule that made
  that change (run 3), not the rule of the tick after it.
  * 0: status: `[enemy] tgt status: stim key .. (made | none), pick key .. live .., redirect key .. live sites 0x.., fresh .. ms,
    registered .. (a missed pass kept n), SPV1 fresh | stale` (round 17 review: n counts registered MULEs a registration pass
    did not list while the MULE manager still did, kept one pass; docs/enemy-sync.md 42), the `[enemy] pstim: ...` and `[enemy] spv1 sent n recv n stale n bad n; aim ours .. m,
    hers .. m (SPV1 | default); our down 0|1` lines and a `[enemy] tgt status: engaging her n, Sam n; ...` summary.
  * 1 `<0 | 1>`: the partner stimulus forced off (removed at once: `[enemy] pstim removed (forced off (op 1 0); ..)`) / back to
    the key (made again by the next tick: `[enemy] pstim made #n (...)`). The gate scenario turns it off while a camp re-calms.
  * 2 `<vis x100>`: her +0xA4 forced (0: she hides; it also marks the target arm's switch phases, 0 -> 1 she hides, 1 -> 2 back);
    `-1` back to her SPV1 visibility.
  * 3 `<id> [s]` (default 20 s): the probe's 4 Hz watch of that MULE (`[probe] L1 watch ...`), labelled W, after a geometry line.
  * 4 `<arm> <id>`: a labelled arm on the probe's watch (1 TA, 2 TB, 3 TF0, 4 TF1, 5 TE, 6 TX, 7 CH, 8 CS, 9 CL; TF0 / TF1 run 2's repro with bit 32 off / on):
    `[enemy] tgt geometry id=XXXXX (<label>): her dz .. m horiz .. m pitch .. bearing .. valid 0|1; Sam dz .. m horiz .. m
    bearing .. pitch ..; rule gun|melee (her|Sam); sep s` (run 3: `sep`, the angle at the MULE between her and our Sam, degrees;
    -1 when either is unread or on the MULE) (run 2, valid per arm: melee arms 7..9 |dz| <= 1.0, 2..8 m, bearing <= 45;
    the gun arms 10..30 m, bearing <= 30, the pitch from its eye (1.6 m) to her aim point <= 15; CS judges our Sam; bearing:
    degrees off its facing), `[enemy] tgt arm X
    id=XXXXX: start (stim on|off, vis .., aim .. m SPV1|default, pick live .., redirect sites 0x..)` and `[probe] L1 arm X
    id=XXXXX: start`. It resets that MULE's pick, its her -> Sam flip count, its bucket gap and its shoot counts.
  * 5 `<id> <0 | 1 | 2>`: that registered MULE's pick forced to none / her / Sam (`[enemy] tgt id=XXXXX forced her`).
  * 6 `<bits | -1>`: the redirect bits for this run (`[enemy] tgt redirect bits for this run: n (live sites 0x..)`); -1 back
    to the key (32: the shoot actor). Hooks go in on first use and stay in; a bit off only stops its detour acting.
  * 7 `<id> [arm code]`: the geometry line (`(op 7)`; the gate uses it as a marker; valid by that arm's rule, else the running
    arm's when it is this MULE's, else the gun rule) and `[enemy] tgt id=XXXXX pick her|Sam|none; flips
    her->Sam n; her bucket gap max n ms`, then its shoot line: `[enemy] tgt id=XXXXX shoot: calls n redirected n points n (at
    her n Sam n none n); last her|Sam|none|- mode m age a s, her d m, Sam d m; modes actor n place n other n`
    ([enemy-sync.md](enemy-sync.md) 16.4; run 3: the points by the carrier's mode after them).
  * 8: the arm ends: the probe's `[probe] L1 result arm X id=XXXXX: key=value ...` line and `[enemy] tgt arm X id=XXXXX end: pick
    ..; flips her->Sam n; her bucket gap max n ms`, then that MULE's shoot line.
    M3f: ops 7 and 8 then log that MULE's SIGHT line: `[enemy] tgt id=XXXXX sight: los clear n blocked n out n low_vis n; keeps n
    synth n skip n; her bucket last s s (gap lead a tail b ms)` (pick bits 16 / 32; [enemy-sync.md](enemy-sync.md) 16.3).
  * 9 `<n>` (default 50, at most 500): n create / remove cycles of the partner stimulus while her body lives (U15), radius
    ignored, then made again at once by the same op (the usual rules): `[enemy] pstim cycles n: made n removed n faults n[;
    stopped: <why>]; made again #n` (or `; not made again (<why>)`). Refused while a release is pending.
  * 10: the crash-reporter guard test (a guarded fault).
  * 11 `<id> <arm>` (round 27 run 3, hidden runs): the arm at geometry. Returns `tgt arm-at-geometry armed` at once; the tick polls
    every 50 ms until her geometry is valid for the arm and her horizontal distance is within nominal -4 .. +2 m (TA 25, TF0 / TF1
    22, TE / TX 16, CH 5, CL 6; TB the geometry alone), else 2.5 s, then: TF0 / TF1 place our Sam 170 m
    away, 40 deg off the MULE's line to her (enemy_look -11's placement); CS places it 5 m along the MULE's facing (her not
    judged); the other arms leave it. Op 4's lines follow 150 ms after a placement (else at once), after one of
    `[enemy] tgt arm-at-geometry X id=XXXXX: her valid after n ms (horiz h m, bearing b); Sam <s>`,
    `... her not valid in 2500 ms (horiz h m, bearing b); started anyway; Sam <s>`,
    `... her not judged (a Sam arm; horiz h m, bearing b); Sam <s>` (CS), where s is `placed 170 m 40 deg off her line`,
    `placed 5 m along its facing`, `not moved` or `not placed (<why>)`. A new op 11, op 4 or op 8 cancels a pending one:
    `[enemy] tgt arm-at-geometry X id=XXXXX: cancelled (<why>)`.
    Run 4 (CL 9, TF0 3, TF1 4, TB 2; [enemy-sync.md](enemy-sync.md) 16.6): op 11 places her itself with SCB1 PLACEs to the guest
    (her point from the MULE's own pose 0.35 s ahead, the candidates cycled on a ground miss, >= 900 ms apart, again after 1.2 s
    when she has not arrived within 2 m) until her geometry holds by the margin rule, 6 s at most; TF0 / TF1 judge her again
    after our Sam's snap. Lines: `... first poll: her horiz h m bearing b dz z pitch p (<state>)`, `[enemy] tgt place #n
    id=XXXXX (X, op 11 | kept in view): sent ...` or `... not sent (<why>)`, the end line with `; k places` in its parentheses
    (`her not valid in 6000 ms`). After the start CL / TF0 / TF1 keep her in view (placed again when she leaves its view) until
    it picks or notices her, 6 s or op 4 / 8 / 11: `[enemy] tgt arm X id=XXXXX: kept in view: n re-places (<why>)`. The guest:
    `[enemy] place #n id=XXXXX (arm X): <teleport text>` or `... refused (<why>)`.
    M3f: before each PLACE the host probes all 10 candidates (the ground below each point and the line of sight to her chest
    there) and sends the first whose margin rule holds with the line of sight clear, else the first that holds, else the nearest
    in dz; the PLACE line ends `; ground dz <g>, chosen k of 10, skipped s raised`. TB (code 2) then waits until the MULE sees her
    (her bucket record <= 1.5 s old or the line of sight clear <= 0.5 s), 3 s per candidate, 9 s at most: `[enemy] tgt arm TB:
    her seen (bucket b s, los v) after n ms`, `... her not seen after n ms, next candidate` or `... at the limit: started anyway`.
  * 12 `[0]` (round 27 M4, hidden runs): the destroy guard's removal simulated on the partner body (`rmhook::Simulate`: the
    detour's own path, the game's remove not called, nothing freed): `[enemy] tgt op 12: the destroy guard's removal simulated on
    the partner body 0x..`, then the tick's `[enemy] pstim the game is removing the partner body 0x.. (seen before the free;
    thread n (the game thread), simulated (op 12)): parked (agent cleared, copies n, faults n); removed on a later tick` and
    `[enemy] pstim removed (..)`; the stimulus is refused while the mark stays. `12 0` ends it (`[enemy] tgt op 12 0: the
    simulated removal ended`) and the next tick makes it again. No stimulus: `tgt simulate: no partner stimulus` (refused).
    `12 2` (review): the worker guard's trip (G3) simulated on her live body (`[enemy] tgt op 12 2: the worker guard's trip
    simulated on the partner body 0x.. (still live)`, then the trip line, the parked line (not simulated) and `pstim removed`);
    the gone mark then clears by itself after 1 s (`[enemy] pstim the gone mark on the partner body 0x.. cleared: still live, no
    removal seen (flags 0x..); made again when ready`) and the stimulus is made again once the dead agent ends (2 s). No live
    stimulus: `tgt trip: no live partner stimulus`; a trip already: `tgt trip: a trip already` (both refused).
  * 13 (round 27 M4, hidden runs; the last step of a run: it ends her body): the game's own RemoveEntityNow on the partner body
    (the world's vt+0x20 after its byte checks, on the game thread): `[enemy] tgt op 13: the game's RemoveEntityNow on the partner
    body 0x.. (world 0x..; guard on)`, `[enemy] tgt op 13: called | refused (no world, or its checks failed) | FAULT; guard calls a
    -> b, matched m -> n (thread t, the game thread)`; then the parked line (not simulated), `[enemy] pstim removed (..)` and
    real_body's `[real] the real body entity 0x.. is being removed by the game (seen before the free): its slot dropped, the
    entity not touched` (it spawns her a new body).
  Scenarios `two-games-enemy-target` (the explicit keys) and `two-games-enemy-target-defaults` (M4: no key, ops 12 / 13);
  checker `python -I tools/testenv/enemy-target-gate.py <run folder> [--mode probe|defaults]` (PASS / FAIL / INVALID /
  INCONCLUSIVE per gate item; the mode from the run's session ini when not given).

* `enemy_tgt 14 <1 [s] | 0 | 2 | 3>` (round 28 P1, the attack probe; `session.ini enemy_phit_probe=1`, default 0; 1, 0 and 2 hidden
  runs only; [enemy-sync.md](enemy-sync.md) section 17). 3 in a hidden run puts in the three counting detours (the attack sphere query 0x1429934E0,
  the capsule query 0x14298A3F0, the grab start 0x1424BAA70; byte-checked first) and logs `[phit] hooks: sphere on capsule on grab
  on; byte checks n/n ok`; outside hidden runs 3 only byte-checks and logs that status line (no hook goes in mid-game); 1 [s] starts a watch (default 60 s, at most 300; the hooks first), 0 ends it with the summary, 2 logs the
  summary now. Lines: `[phit] new: ...`, `[phit] overlap pbody|sam: ...`, `[phit] grab: ...`, `[phit] attacker id=XXXXX ...`,
  `[phit] site ...`, `[phit] attacks seen: ...`, `[phit] summary (<why>): ...`. Logs only; no gameplay change.

* `enemy_tgt 14 <5 | 6 | 7 | 8> ...` (round 28 E2, the PHIT relay; `session.ini enemy_partner_melee=1|2`, default 1; mode 2 applies with no damage in our runs; hidden runs
  only; [enemy-sync.md](enemy-sync.md) section 20): 5 <m> the dodge test (each PHIT counts her as m metres further away; 0 off:
  `[phit] dodge test: on|off`); 6 <attack> a local apply test on the guest (a PHIT from the latest `enemy_look` MULE, seq #0,
  applied as if received: `[phit] PHIT struck #0 ... (test): mode ..`, then `PHIT applied #0 ... (hurt|no drop)`); 7 the relay
  status (`[phit] relay (host|guest) status: ...`); 8 <0|1|2|-1> the apply mode for this run (-1 back to the key). Scenario
  `two-games-enemy-attacks`.
  Round 45 (M11 G93, [enemy-sync.md](enemy-sync.md) 37.2): 9 <attack | 0> on the host, a forced strike: the `enemy_look` MULE
  (else the MULE nearest her partner body) strikes her body with that attack through the relay's own send path (0: a grab, sent
  as a held escape, PHIT kind 4); the queue line `[phit] forced strike queued (test): ...` and the sent line ends `(forced)`.
  The push 0x15E, ElectricZone 0x17B and grabs go only to a guest whose scene CAPS says `kCap2EnemyMelee`. Scenario
  `two-games-enemy-melee`.

* `enemy_restrain <id | 0> <mode>` (hidden runs, round 23; the guest, or the host while it relays its hits: `enemy_owner`; the
  restrain relay must be on: `[enemy] restrain relay on`): the tie-up relay's own send path on our frozen copy of an enemy the
  other game owns (id 0: the last `enemy_look`'s, else the frozen copy nearest our Sam, never one seated in a V3 truck). Mode 0 native: the outcome setter k 2 on
  OUR copy (`[enemy] enemy_restrain id=XXXXX: the outcome setter k 2 on our copy (called): the watch reads it next`), then the
  watch reads the copy's +0xEA4 bit 21 exactly as after a real strand and sends HIT kind 5 (`[enemy] restrain HIT sent #n
  id=XXXXX k 2 (strand; native: the copy's +0xEA4): to the host; no HIT of ours was held [enemy_restrain test]`). Mode 2: the
  same with k 0 (a knockout, bit 19). Mode 1 fallback: a synthetic strand HIT (attack 0x15C, weapon 41) through the capture
  path: it is held, the copy watched 1.5 s, and with nothing seen it goes as a test restrain (depth 3: `k 2 (strand (test);
  test (enemy_restrain))`). The owner then logs `[enemy] restrain HIT #n id=XXXXX from the guest (...): outcome setter k 2
  called` and a second later `[enemy] OUTCOME id=XXXXX none -> restrained (cause guest HIT #n, strand): read back 1 s after the
  setter k 2` (the guest as owner: `cause host HIT #n`). Refusals: `restrain HIT #n id=.. from the guest refused: down already |
  dead | unrealized | receiver | hidden | off | attack | world` on the owner, `restrain HIT #n id=.. refused by the host: ..:
  the copy re-posed with the owner's frames` on the sender. [enemy-sync.md](enemy-sync.md) section 14. The round 23 gates use
  mode 1 in both directions (`two-games-enemy-tie`, `two-games-enemy-tie-host`: both PASS, 14.15); modes 0 and 2 and a real
  strand have not run in a game.
  Mode 3 (round 45 G91, [enemy-sync.md](enemy-sync.md) 36.3): a synthetic bola HIT (attack 0x102, weapon 0) through the capture
  path (`[enemy] enemy_restrain id=XXXXX: a synthetic bola HIT (attack 0x102) through the capture path (fallback test)`); the
  watch takes it as the bola's fallback evidence (within 60 m) and sends `k 2 (bola (test); test (enemy_restrain))`. The owner's
  readback restrained then opens the tie keep (`[enemy] tie keep id=XXXXX on ...`, 36.2). Run: `two-games-enemy-restrain-real`.

### Shots (`shots`, `shots_test`, `shots_echo`; `session.ini shots_sync`, default on since round 16; [enemy-sync.md](enemy-sync.md) sections 7.3, 7.5)

`native/mod/shot_sync.cpp`, the pure part `shot_wire.*` (`st_shot_wire_tests`).

* `shots 0` (round 46, M12 G102) also logs `[shots] hand weapon: '<name>' (weapon id N, <class>) for t s: n round(s) captured,
  m sent; maser gun: n holding(s) with rounds through the Enqueue, n without` (or `hand weapon: none; ...`). Every item put
  away or switched logs `[shots] our hand weapon '<name>' (weapon id N, <class>) put away after t s: n round(s) captured, m
  sent while held: <verdict>` (`heldrules::ClassifyShots`; the maser gun's line ends `[the maser gun's classification]`).
* `shots 0`: status: hooks, captured / sent / received / replayed counts, refusals (`refused weapon n mag n origin n filter
  n category n speed n set full n`), the replay hits dropped (`replay hits dropped: our Sam n (dummy-owner hits seen in tests
  n), NPCs n, kept n;`: our Sam by the replay set only; the dummy owner is never a reason to drop), the partner's combat parts,
  our weapon / magazine ids and health. `shots 1` / `shots 2`: on / off live (the hooks stay; off also drops our beacon's
  fire bit, so the partner stops sending). Hidden runs: `shots 3 <m> <deg>` our Sam m from the partner body at deg around its heading
  (0 in front, 90 its right), facing it; `shots 4 [deg]` the game camera checked every tick until it looks at the partner
  body (`[shots] camera aimed #n`; a scenario pulses the right stick until then); `shots 4 <deg> 1` steered: the mod holds LT
  (the aim stance) and drives the virtual right stick itself until the camera's ray points at the body's chest (spine joint 4)
  in yaw and pitch within deg and is still there 250 ms after the stick is released (`camera aimed #n at the partner body
  (steered: yaw .., pitch .. deg off ...)`; LT stays held for the scenario's fire step; gives up after 30 s). Round 15 prove,
  run `20261123-221121`: the pulsed yaw left the pitch where the teleport put it and her shots went into the ground. `shots 4
  <deg> 2` (round 16b): steered, then RT held 2 s while the stick keeps the aim on its point (`...; firing 2 s while it
  follows`, then `[shots] camera aim: fired while following (yaw .., pitch .. deg off at the end)`; LT stays held).
* `shots 11 <x> <y> <z>` (hidden runs, round 35 P): the steered aim (`shots 4 <deg> 1|2`) points at that world point for 60 s
  instead of the partner body: `[shots] aim at point X Y Z (the steered aim, shots 4 <deg> 1|2, points there for 60 s)`.
* `shots_test <m> <flags> [count]` (hidden runs only since the review; also refused while this game cannot replay): one CreateBullet from m ahead of our Sam toward his chest through the replay path, with the
  last captured shot's attack / weapon / magazine ids (fire once first). flags 1: the filter keeps it (the proof under
  `dev_god 0`), 2 no weapon id, 4 no magazine id, 16 the leak test: count (<= 400) replays into the ground 10 m ahead, 4 a tick,
  the working set logged before and after. Logs the registry finds, the attack references (R) and the slot's record after the
  patch, then 2 s later `[shots] test: ref match=0|1 (how .., word ..), dummy owner seen=0|1; dropped by the filter (ref match)
  | kept (nofilter) | a dummy-owner hit only (never dropped) | no damage message of the replay within 2 s` (flag 1 is cleared
  then: a later leak test keeps the filters).
* `shots_echo <0|1> [m]` (hidden runs only since the review): solo: our own captured shots also replayed here from m (default
  2.5) to our right.
* Round 16 (hidden runs only; enemy-sync.md 7.5): `shots 5 <target> <n>`: the aimed test: n (1..8) replays of the partner's
  last received shot (else our own last captured one) from 6 m in front of a target, straight at it; a negative n is the
  control (their damage let through at the bullet). Targets: 1 the nearest vehicle (life), 2 the nearest structure (`100 +
  type`: of that type, `106` a postbox; durability), 3 the cargo piece of `shots 6` (+0x34), 4 the enemy probe's MULE
  (`enemy_probe 0` first; counters only). 2.5 s later `[shots] aimed test #k: ... at the bullet dropped +n (vehicle n cargo n
  structure n bt n npc n player n other n), let through +n (...), our Sam passed +n, BT +n; Sam filter +n, NPC backstop +n;
  value before x after y: unchanged | CHANGED | n/a`. `shots 6`: the cargo target: a piece on the ground within 80 m (a
  DSBaggage2 with an entity), else one piece our Sam carries put down through the game's own exports (unproven: it stayed
  on him in run 092442). `shots 8 <muzzle 0/1> <magazine 0/1>`: the next replays' ids, live (the sound check). `shots 9
  <yaw deg> [pitch deg]`: the steered aim (`shots 4 <deg> 1`) holds the camera that far left of (below) the body, so it shows
  right of the centre. `shots 10 <m>` (round 16b): the enemy replays start m (0..3, default 0) along the shot from the
  host's muzzle place (a test; their first hits are the partner body, not the shooter: enemy-sync.md 8.9).
* `shots 0` now ends with `at the bullet (on, BT off): dropped vehicle n cargo n structure n bt n npc n player n other n;
  seen n, our Sam passed n (parts of him hit n), test let through n, BT reactions dropped n, faults n; hits on frozen mirrors
  dropped n; reused references kept on our Sam n; refused (dummy unknown) n` (review fixes: the owner is read first, so a
  bullet of the game's own is never counted; `BT on` only with `session.ini shots_bt_drop=1`). A hit on our Sam is a replay's
  only when its attacker is the bullet system's dummy too (`reused references kept` counts the others).
* Round 13 (the partner aim, `shots_partner_aim`; docs/coop-session.md "Friendly fire"): `shots 0` also logs `[shots] partner
  aim (shots_partner_aim=1, friendly fire on|off): re-aimed n; left: not at the partner n, the game aimed nearer n, not along
  the camera n, too big a change n, stale n; faults n` and, once a replay hit a part of our Sam, `[shots] parts of our Sam the
  partner's replays hit: n kept (friendly fire) of n; the newest <entity> '<resource>'`. Without an action: the first 12
  `[shots] partner aim: re-aimed (the camera ray through the partner at a m; the game's round met it at m m, g m apart):
  turned d deg onto her` (or why it was left), the first 8 `[shots] a replay hit a part of our Sam: kept (friendly fire) | dropped
  ...`, and the first 12 each of `[shots] geometry: our shot #n from (...) dir (...): the partner body's chest (spine 4) (...)
  d m off the line, t m along it; the camera at (...) fwd (...) passes the chest c m off at a m, x deg from the shot, the lines
  nearest m m along the camera (g m apart)` (the shooter) and `[shots] geometry: replay of #n from (...) (its own start (...),
  m apart, hand yes|no) dir (...): our Sam's chest (spine 4) d m off the line, t m along it` (the victim).
* `[link] combat parts: ... fire off (the partner does not replay shots: shots_sync=0 or its damage drop is not installed)`:
  the partner's beacon lacks the fire bit.
* Other lines (review): `[shots] OFF for replays: the NPC drop is not installed (...)` (`shots_npc_drop=1` but the Humanoid
  hook is missing: nothing is replayed here, ours are still sent); `[link] combat parts: ... fire off (no replays here)`.

Scenarios: `shots-probe` and `shots-hit-drop` (solo, probes), `two-games-shots` (the gate; no switch since round 16).

### Name tags (`name_tags`; scenarios only)

`native/mod/nametags.cpp`, docs/real-partner-body.md section 10.

* `action name_tags 0`: normal (the partner's tag).
* `action name_tags 1`: self test: a tag above your own Sam (`<name> (test)`), to check the projection
  without a partner.
* `action name_tags 2`: log the camera view (position, axes, handedness, near/far, fov, aspect) and where your
  own Sam's feet and tag anchor project on the back buffer.
* `action name_tags 3 <0/1>`: tags off / on for this session (on needs `name_tags=1`).
* Ops 4 (log the vitals) and 5 (fake a down code) of round 38 (G36) are gone: the partner status was reverted at the
  user's request (native UI only; the nametag shows the name only; docs/real-partner-body.md section 10.7).

Scenarios: `name-tags`, `two-games-name-tags`, `two-games-all`.

### Player collision (`collision`; scenarios only)

`native/mod/partner_collision.cpp`, docs/real-partner-body.md section 11.

* `action collision 0`: log the state, the partner's capsule (in world, disable counter) and the self
  checks (Sam's own capsule, its resource and radius, the layer-matrix bits).
* `action collision 1 <0/1>`: collision off / on for this session.
* `action collision 2 <ms>`: log the horizontal Sam-partner distance every tick for `<ms>`
  (`[coll] trace d=... sam=(x, y, z ...) ... body=(x, y, z ...)`: with both heights, for climb checks).
* `action collision 3 <m> [dz]`: pin the partner body `<m>` m ahead of Sam along the camera's forward (where the
  pad's forward walks), facing him, holding its last pose; `3 0` lets it follow the stream again. `dz` (-10..10 m)
  puts it that far above (+) or below (-) Sam: `3 2.5 -2.2` is Sam on a ledge above the partner (collision
  off: `[coll] off: Sam is above the partner (over 1.6 m)`).
* `action collision 4 <layer 10|9|25> <type 0|1>`: reconfigure the capsule (type 0 rigid body, 1 proxy).
* `action collision 5 <m>`: reconfigure the capsule with a standing height of `<m>` m (1 to 6; `0` = Sam's own
  1.65 m resource, the v0.7 capsule that the game offers Climb on). Default 4.0 (`partner_collision_height`).
  `[coll] tall capsule: ...` logs each resource copy, `[coll] reconfigured: standing height ...` the change.
* `action collision 6 <m> [dz]`: the pin of `collision 3`, but the partner body turned the way Sam faces: its
  back to him and to the camera (hidden tests: close shots of the partner's back cargo). `collision 3 0` unpins.

With more than two players ops 0, 2, 4 and 5 act on every other player's capsule (`[coll] player 2: ...`); the pins (3, 6) move the
first partner only.

The capsule is in the world only while the partner is within 4 m of Sam (the state then reads `off: the
partner is not near Sam`) and not riding something (`off: the partner is in a vehicle`).

Scenarios: `collision`, `collision-off`, `two-games-collision`, `two-games-all`.

### Gear (`gear`; scenarios only)

`native/mod/partner_gear.cpp`, docs/real-partner-body.md section 12.

* `action gear 0`: log our gear in full (the inventory's backpack and Odradek, every carrier slot and
  piece with its list item, case type, volume and model, Sam's anchor joints in world space, the frame
  sent), the partner's gear and the prop counters (with `new layouts held a read`: layouts taken only when
  the next read agreed).
* `action gear 1 <0/1>`: the partner's props off / on.
* `action gear 2 <0/1>`: the self view's props off / on (since v0.8 only the BB pod: the self view keeps Sam's real gear).
* `action gear 3 <n>` (hidden test runs on scratch saves only): stack `n` (0..12) synthetic delivery
  cases (large, medium, small, ...) on our backpack; they are sent and shown like carried cargo. `3 0`
  removes them.
* `action gear 4 <0/1>`: our own gear on the debug body (`real_spawn ... 1`): the partner's placement
  path in a solo run (and our gear parts mirrored on a debug Sam).
* `action gear 5 <n>` (hidden test runs on scratch saves only): the next `n` prop starts fail (a
  transient failure injected): they must be retried and come back (section 12.8).
* `action gear 6` (hidden test runs on scratch saves only): every partner prop is hidden behind the
  mod's back, as the game might do; the next tick shows them again (`reshown`).
* `action gear 7 <0..2>`: which of the game's gear entities are mirrored: 0 model components only, 1
  (default) also the proven small DS components (shields, the stowed weapons' paint, hanging boots, simple
  animation, sound), 2 also the chiral cylinder and the backpack belt. A `DSWeaponEntity` is never copied, at
  any level (a copy crashes the game; weapons are their own kind, `gear 17`). Read again at once. Level 2 only in hidden test runs on scratch saves (refused otherwise: not proven safe);
  at level 2 this game also accepts any `ds/entities/` resource from the partner (section 12.5).
* `action gear 8 <0/1>` (hidden test runs on scratch saves only for 1): the BB pod as a copy of the game's
  own pod entity (1) instead of the cinematic pod prop (0, default). Both runs that created such a copy
  crashed (section 12.6).
* `action gear 9 <0/1/2>`: census (read-only) of the local player (0: child entity tree with
  resources, components, positions and nearest joints, the inventory's gear entities, the mesh
  controller's part masks and ArtParts map), the partner / debug body (1) or the self body (2).
* `action gear 10 <0/1>`: the sender's entity-walk cache off / on (default on). The read's cost on the
  game thread is logged after 50 reads and then every 600 (`[gear] read cost (game thread): mean ... us,
  max ... us over N reads; walk cache on (hits, misses); looks read (every 500 ms) mean ... us, max ... us`).

* `action gear 11 <0/1>`: the looks (docs/real-partner-body.md section 13), read-only: 0 our gear (every
  mirrored entity's applied art-parts variations with the source this game finds each in, its shader
  variables, its components and their resources, its pose's skeleton; the backpack's 42 joints), 1 the
  partner's props (the same, plus what each item should show).
* `action gear 12 <0/1>`: gear looks (STV1: variations and shader variables) off / on, both directions (default
  on). Off stops sending and applying; what a prop already shows stays until it is spawned again. The
  periodic `[look] props: ...` line counts applies, variations left out (`unresolved`, `of another kind's
  sources`), shader variables refused at the copy's cap (48 entries) and how often our own gear's sources
  were gathered again; the backpack pose part says `OFF for this session` after a pose-write fault.
* `action gear 13 <0/1>`: the backpack's skinned pose (STK1) off / on (default on).
* `action gear 14 [type] [0/1]` (writes only in hidden test runs on scratch saves): lists the inventory's
  accessory list (inv `+0x37F9 + 0x40 i`: type, worn flag `+0x1D`, item `+0x1F`); with a type (0x0F = 15 the
  Bridges cap (cap00), 0x24 = 36 the Santa hat (cap01), 0x31 = 49 the headcrab (cap02), 0x32 = 50 the hair ornament
  (cap03), 0x0D / 0x0E glasses; docs/real-partner-body.md section 26.3) sets the first such entry's worn flag: the
  game puts the item on or takes it off itself. The cap colour (`gear 15`) does not pick the head item.
* `action gear 27 <0|1|2>`, `gear 28 <type>`, `gear 29 <0|1>` (round 7; docs/real-partner-body.md section 32): Sam's skeleton
  on her. 27: the exo carrier off / on (`session.ini exo_carrier`, default on; off removes both carriers at once); 3 / 4
  the self carrier's pose source (3 Sam's newest capture, the default; 4 the capture the self body was last written from,
  one frame behind while moving); any other value only logs the status line `[exo] exo_carrier on, forced type -1, LegOut
  off, self source Sam's newest; our skeleton speed; partner
  carrier live shown (exo carrier <p>: n pose writes (n refused, n torn, n wpm), n forced updates); self carrier ...`.
  28 (hidden tests; both screens follow, it changes what we read and send, not Sam's own model): the skeleton pieces we
  read replaced by a type's: -1 off (what the game shows), 0 none, 1 speed, 2 all-terrain, 3 power, 4 support; logged
  `[exo] our Sam's skeleton: power (forced: gear 28) (pieces shown <hex>)`. 29: the sender's LegOut suit piece (worn with a
  skeleton) also on her (0 off, the default). The carriers log `[exo] carrier: loading ...`, `[exo] carrier <p> live`,
  `[exo] carrier <p> follows the partner body's pose` (`[exo-self] ... the self body's pose`), `[exo] carrier <p> parts: n
  set (...); shown now: 1 32 33 34 35 (the sender's skeleton: speed)`, `[exo] carrier <p>: shown (n ms after it became
  live)` / `: hidden`, `[exo] carrier removed (<why>)` and, with a shown carrier, `[exo] carrier vs body cm mean/max a / b
  (n joints); ...` (every second in hidden runs, every 10 s otherwise).
* `action gear 30 <3|1|2>` (round 11; docs/real-partner-body.md section 35): the BB pod under the self view. 3 the game's
  own rule for Sam's pod with our hide bit ignored (the default; it turns itself off for the session when it disagrees with
  the pod's own flag for 2 s of plain play while the self view is off, which only the side with the self view off ever
  sees: the host). 1 the fallback only: the last plain-play reading, taken as worn after a load, hidden in the private
  room. Any other value (0, 2, or no argument) only logs `[gear] BB pod under the self view: the game's rule (rule sites ok);
  now shown (the game's rule for Sam's pod); cross-check n match, n mismatch over n reads with the self view off; fallback
  shown (read in plain play); our gear: BB pod 1; the partner's gear: BB pod 1; self view: BB pod 1 wanted, 1 live` (the
  action's own message is the short form, naming the source the last decision used: `the rule`, `its flag`, `the
  private room`, or which fallback).
* `action gear 31 <0|1|2|3>`, `gear 32 <state> [type]`, `gear 33 <0|1>` (round 11; docs/real-partner-body.md section 37):
  her rain hood. 31: 0 off (no hood on her, her hat stays on in the rain as in v0.25), 1 the timed swap (the raised hood
  appears when Sam's is up), 2 the game's unfold mirrored on the exo carrier where it can play it, else the timed swap (the
  default; `session.ini fragile_hood=0|1|2`); any other value only logs `[hood] her hood on (the unfold), hair hidden under
  it where a hair part is found; sites ok / lookup ok / unfold ok; ours: sea otter up (state 6); the partner's: up; partner carrier shown, hood up
  (part 69, idle, slots 7, n calls, 0 faults), hair no part; self ...` (the action's own message is the short form;
  `hair no part` is what every run so far printed: see `gear 33` below). 32
  (hidden tests; both screens follow, it changes what we read and send, not Sam's own hood): our hood reading replaced by
  `state` (0..12; 6 up, 9 lowering, 0 down) and `type` (0 porter, 1 oxi, 2 sea otter, the default); -1 off (what the game
  shows). 33: her hair under the hood 0 shown / 1 hidden (`session.ini hood_hair`, default 1). In practice it changes
  nothing: none of her `fragile_suit` body's parts has a name the mod can find as hair, so no hair part is ever hidden
  (`hair no part`); every hood type covers her hair anyway (docs/real-partner-body.md section 37.4). Logged: `[hood] our Sam's
  hood: sea otter, raising (state 5)` at every state change, `[exo] carrier <p> hood parts (on/off/switch): porter
  54/53/68, ...`, `[exo] carrier <p>: hood animation slots (porter 2, oxi 5, sea otter 4): ok`, `[exo] carrier <p> hood:
  up (part 69; the sender's sea otter hood up, state 6; the unfold)`, `[exo] carrier <p> hood: clip 12 played on slot 4
  (0 ms into the raising)`, `[exo] her body <p>: no hair part found (her hair stays under the hood); parts: ...` (or
  `hair parts under her hood ...` if one were found; `[exo-self]` for her own screen), and the
  carrier meter's `head` figure (her head joint 31 against the carrier's, cm).
* `action gear 34 <method> [pin]` (rounds 12-13; docs/real-partner-body.md sections 37.6-37.8): her folded hood (the roll
  on her collar, mesh D of her porter suit) while the raised hood shows, on each of our fragile_suit bodies (the partner
  body, the self view) from its own carrier. Method: 0 never hidden; 1 the mask (the product: view mask 0 on mesh D's slot
  in that body's own mesh instance tree; the whole of mesh D goes, the roll and its two small knee flaps); 2 the private
  bindings (mesh D's node pointed at a copy of the model's merged joint bindings with the 10 roll joints' inverse binds
  zeroed: the roll only); 3 the LOD pin only (nothing hidden: the control for stills); 4 / 5 the mask / the private
  bindings with no raised hood needed (her bare collar in stills; only in scenarios where every body of ours is her
  porter suit: another body's checks fail and turn the hiding off); -1 the product again (1, the tree's pin); -2 everything
  written back now (`hoodfold::RestoreAll`, the emergency stop's call: `shown again ... (everything written back; test)`,
  hidden again by the next tick); -3 <0|1> the setting `hood_fold_hide` as if session.ini said so (`[hood] TEST: the
  setting hood_fold_hide as 0`, then the `[hood] her folded hood hidden while her raised hood shows: off` line). Methods 2,
  4, 5, -2 and -3 are refused outside hidden tests (`gear 34 <n>: hidden tests only`). Pin (the
  second number): 0 or left out the tree's LOD1 threshold raised to its MaxDistance (the product), 1 off (LOD1, where the
  roll is merged into her suit, drawn beyond 2 m: at the usual camera distance), 2 the drawable's LodDistanceScale (x
  0.001). Any other method only logs the status (`[hood] folded hood on: method 1, pin 0; partner the mask, LOD0 pinned,
  self the mask, LOD0 pinned; 2 hidden, 0 shown again, 4 writes, 0 raced; carriers dressed for her colour on (partner 14,
  self 14)`). `session.ini hood_fold_hide=0|1` (default 1 since round 13; `gear 34` only acts while it is 1). Logged:
  `[hood] her folded hood: 26 code sites verified (...)`, the first find's `[hood] fold probe (<body>): ...` lines (the
  drawable, its entry, the tree's nodes, mesh D's node: mask, bindings, skin mode, LOD thresholds), each write `[hood]
  fold <self|partner>: tree <p> D node <p>: mask 07 -> 00 (read back 00; entry +0x10C 07)`, `... LOD1 threshold 2.00 ->
  100.00 (read back 100.00)`, `... bindings <p> -> <p>`, `... LodDistanceScale 1.000 -> 0.001` and their write-backs,
  `[hood] her folded hood hidden on the <self|partner> body (the mask, LOD0 pinned; method 1)` (method 3: `[hood] her
  folded hood not hidden on the <body> body (LOD0 pinned; method 3)`), `[hood] her folded hood shown again on the <body>
  body (everything written back; <why>)` (why: `the raised hood is gone`, `no raised hood` after a test method 4 / 5,
  `the method hides nothing` for method 0, `the setting is off`, `the body went`, `the hiding went off`, `test`), after
  a colour change's tree rebuild `[hood] fold <body>: tree <p> rebuilt or gone (nothing of ours to write back)` and
  `[hood] her folded hood hidden again on the <body> body's rebuilt tree <p>`, `[hood] her folded hood not found
  yet on the <body> body (<why>): trying again in 1 s (n of 3)` and, after 3 or a code mismatch, `[hood] her folded hood
  is not hidden this session: <why>` (everything of ours written back first).
* `action gear 35 <0|1>` (round 12; section 37.5): the exo carriers dressed in the colour her suit wears (1, the default,
  `session.ini hood_colour`) or in the sender's Sam's (0, v0.26). Logged: `[exo-self] carrier <p> dressed for her colour 14
  (Sam's exos 31 -> 1, his colour 16)` (`[exo]` on the partner body; ending `: the sender's row (her look over the link)`
  when the row came over STC1), `... dressed like the sender's Sam again (her colour not known)`.
* `action gear 36 <0|1|2>` (round 14; docs/real-partner-body.md section 39): the hip crates (the weapon case and the
  folding ladder on Sam's waist slots) sent and drawn on the partner as the game's own baggage model (`session.ini
  waist_cargo`, default 1 since round 15, section 39.6): 0 off (v0.28: not sent, not drawn), 1 on; both sides (sender and
  receiver) follow it; `gear 36 5 <0|1>` (round 15, tests): whether the next baggage models made get their representation's
  message handlers (default 1; 0 is round 14's form, made but not drawn); `gear 36 3` also sets every ArtParts part of each hip prop shown, `gear 36
  4 <0..7>` picks the extra components of the next ones made (bit 0 the item's own DSSimpleAnimation, bit 1 the weapons'
  ExternalAnimation, bit 2 a StencilBufferComponentResource from our weapon resources; default 7; tests); any other value
  only logs `[gear] waist_cargo 1; hip pieces: ours sent n, the partner's n; baggage model props n live, n shown; n made
  here, n not made`, then `[gear]   baggage models on (ok): n created (weapon case S n, M n, L n, ladder n), n refused, n
  faults`, and per partner hip prop `[gear]   partner hip prop <i> '<model>': live, shown; joint 1 at (x, y, z) m; world
  (...)` with `[gear]     entity flags 0x..., animation simple external, stencil yes (extras mask 7); ArtParts n part(s):
  ...` and `[gear]     model rep: 20 handler(s) bound, 2 mesh entries` (round 15: the handlers on the entity rep's
  dispatcher bound to the model's SkinnedModelRep, and its mesh entry count; `0 ..., 0 mesh entries` = not drawn). "live,
  shown" is our own prop state; the model rep line is the game side.
  Other lines: `[gear] our carried cargo: n hip piece(s) sent as the game's own baggage model (waist_cargo on)` (when the
  count changes), `[gear] baggage models: baggage config / entity resource / builder addresses verified (baggage models
  on)` (or the first mismatch), `[gear] baggage models: config <p> checks out (31 models; host EntityResource <p> ...)`,
  `[gear] baggage model <p> (Entity, representation EntityRep, model SkinnedModel) of the config's model 15 ('weapon case
  S (wsm0)')`, before it (round 15) `[gear] baggage model <p> reps: DSSimpleAnimationComponent no rep;
  StencilBufferComponent rep handlers 0 -> 3 (cached set); ExternalAnimationComponent no rep; SkinnedModel rep handlers 0
  -> 20 (cached set)` (with `gear 36 5 0`: `SkinnedModel 0 handler(s) (binding off)`); the status line ends `; reps bound
  n, n skipped (binding on); n undrawn (handlers, no meshes: removed)`; a fault or an unexpected entity: `[gear] ...
  baggage models off for this session`. Review: `[gear] prop i '<model>' refused for this session: its model rep has n
  handler(s) bound but 0 mesh entries 1.5 s after it was made (not drawn)`; the `our carried cargo: ... (waist_cargo on|off)`
  line is also logged on every switch.
* `action gear 36 6 <0|1>` (round 20 F2; docs/real-partner-body.md 39.8): `session.ini cargo_cases_any_slot` at run time: the
  weapon cases and folding ladders stacked on the back sent too (1, the default; not the arms or hands) or the hips only (0).
* `action gear 36 8 <0|1>` (round 40 M6 G54; docs/real-partner-body.md 39.10): `session.ini cargo_exact` at run time: every
  carried piece (back, arms, hips, hands) sent and drawn as the game's own baggage model, with a partner whose frames carry
  STC1 `kGearCargoExactCap` (1, the default) or round 20's values (0). `gear 36 2` adds `[gear]   cargo_exact 1 (our frames
  carry kGearCargoExactCap 1, the partner's 1): the partner's n cargo piece(s), n as their own model, 0 on the cutscene
  fallback: #i <model name> (own model) joint j shown; ...`.
* `action gear 36 10 <0|1>` (round 40 M6 G55; docs/real-partner-body.md 39.11): `session.ini cargo_cond` at run time: each
  carried piece's contents life and coating sent in STC1's condition trailer to a partner whose frames carry
  `kGearCargoCondCap`, and the partner's logged (1, the default), or neither (0). With it, `gear 36 2`'s `cargo_exact` line
  adds ` life L% coat C%` to each partner piece (`?` when unknown). Logs: `[gear] our carried cargo: the condition of n
  piece(s) read (k worn ...)`, `[gear] partner cargo condition: piece #i (<model>): life a% -> b%, coating c% -> d%`.
* `action gear 38 <0|1> [extra]` / `gear 38 2` (round 20 stage 3; docs/real-partner-body.md section 41): the suit rig on
  the exo carriers (`session.ini exo_rig`, default 1): 0 off (round 19's look: the pod and the frame with nothing joining
  them to her), 1 on; `extra` (0..15, `session.ini exo_rig_extra`, default 0) the optional parts, a mask: 1 legbelt 31,
  2 cantmount 47, 4 subpouch 29, 8 bodyparts 49 (looks only; left out = 0). 2 only logs the status line: `[exo] exo_rig on,
  extra 0; partner carrier live rig 2 25 26 27 28 44 46; self carrier live rig 2 44 46` (the rig each carrier asks now;
  right after a switch it shows the last tick's). Each carrier logs its rig on a change: `[exo] rig (section 41): parts 2 25
  26 27 28 44 46` (`[exo-self]` for her own screen; ` (exo_rig_extra on)` with extras), and its parts line ends `; rig on`,
  `rig off`, `rig none` (nothing worn) or `rig not on this tree`. Scenarios: `rig-fragile`, `two-games-rig-fragile`.
* `action gear 39 <0|1|2>` (round 20; docs/textures.md "The Fragile Express logo", docs/real-partner-body.md section 42):
  the logo on Fragile's hood and cap. 0 BRIDGES, 1 the logo (this game's `fragile_logo`; on the guest it goes out in the
  LOOK, flag bit 2, so the host follows), 2 only logs. Logged: `[logo] logo on (the partner's choice -1), copies made;
  logo-carrier <p> look ...; logo-carrier-self ...; logo-cap-ours ...; logo-cap-partner ...` and each carrier's mesh mask;
  on a change `[logo] exo-self carrier <p>: the Fragile Express logo on its hood` / `BRIDGES on its hood again` and
  `[logo] logo-cap-ours <p>: the Fragile Express logo on it` / `BRIDGES on it again` (a silver or gold cap: BRIDGES).
* `action gear 40 <op>` (round 28 O1; docs/real-partner-body.md section 12.9; `session.ini odradek_gear`, default 0): the
  partner's Odradek on the partner body (two STC1 odradek items, drawn as cinematic props). `gear 40 0|1` sets odradek_gear off /
  on at run time and re-lays out the partner props; `gear 40 2` the status line (`[odragear] ...`); `gear 40 3 0|1` the test hold
  (our Odradek read as in a cutscene: not sent); `gear 40 4 <joint|-1>` the anchor joint (-1 auto: the shoulder 35, or the chest 5
  when the other screen draws us as Fragile). Scenario `two-games-odradek`. Round 29 O2 (section 12.10; `session.ini
  odradek_pose`, default 1, effective while odradek_gear is on): `gear 40 5` the Odradek pose streams' status, written to the
  log as `[odrapose] status: odradek_pose on|off, ...` (what we send, what arrives, the props' pose targets, the body follow, the
  FK check, and the counts since the last `gear 40 5`: `received arm +n (moving +m), body +n (moving +m), applied arm +n body
  +n`; the reply is a short line); `gear 40 6 0|1` odradek_pose off / on at run time; `gear 40 7 0|1` whether the partner's
  body prop may follow its arm prop's tip. Every 30 s `[odrapose] summary: ...`. Scenario `two-games-odradek-pose`.
* `action gear 41 <0|1|2>` (2026-12-08; docs/real-partner-body.md section 48; `session.ini head_cover`, default 1): the head
  cover. 0 / 1 off / on at run time (Sam's hidden cap and glasses are shown again at once when it goes off), 2 the status
  line: `[cover] head cover on|off: our character covers hats+glasses|hats|glasses|nothing, the self body ...; n hidden now,
  n hides, n shown again, n faults`. A character covers when its fit row (native/mod/body_fit.hpp) says so: the sender
  never sends a covered head item, and the self view hides Sam's own cap and glasses entities (`[cover] Sam's <item> <p>
  hidden: '<key>' covers its own head`). Scenario `real-body-tour-new` (C1-C3).
* `action gear 42 <0|1|2>` (GitHub issue #34; docs/real-partner-body.md section 50; `session.ini hood_suit_only`, default
  1): Sam's raised hood only on a porter-suit body. 0 / 1 off (v1.0.6: on every body) / on at run time (the hood goes from
  a body without a porter suit at once, and its hat stays on in the rain), 2 the status line: `[hood] hood_suit_only on|off:
  partner body <key> (hood up|none, carrier live|none), self body <key> (...); our character keeps its hat in the rain |
  hides its hat under a hood`. Scenario `two-games-hood-suit`.
* `action gear 37 <0|1>` (round 20 cap probe, hidden runs; docs/textures.md "For developers"): does the per-drawable texture
  override reach a worn cap's entity? 0 our head accessories (Sam's own entities on her head under the self view), 1 the
  partner's head props (joints 31..34). Per entity: `[tex] cap probe <who> <p> <class>: +0xB8 <p> <class>, drawable <p>, n
  mesh(es), n override table(s)` and `[tex] cap probe <who> <p>: the override core made n entries for a colour map (per mesh:
  ..); override tables a -> b -> c; n undone: the override reaches this entity's drawable` (nothing is bound: every entry is
  undone at once); then `[tex] cap probe: cap probe: n entities, the override reaches n`. Fails with 0 entities (no cap worn:
  `gear 14 15 1` puts the Bridges cap on).
* `action gear 26 <0|1|2|9>` (round 6; docs/real-partner-body.md section 31): what is in a hand on the other screen
  (`held_items`): 0 off (only v0.9's cutscene-prop weapons), 1 the ladder / PCC / climbing anchor, 2 every item in a hand
  (the default); any other value only logs `[gear] held_items 2; held clones on (ok): n resource(s) re-typed, n entities
  created (n approximate), n not owned, n refused, n faults; held props n live, n shown; ...; the item's own pose: n sent,
  n received, n written` and, per held item, ours (`[gear]   ours: weapon item ...`) and each clone (`[gear]   gear held
  clone ...: ... m from the body's joint ...; skeleton ...; pose target ...`). Round 46 (M12 G102; coop-session.md "Held items
  the receiver does not own"): the status line adds `(n approximate, n streamed)` and `stream (held_stream n[, TEST: our own
  ignored]): ok | not checked | <why off>, n asked, n loaded, n timed out, n wrong object; slots n ready, n loading, n failed`.
  `gear 26 5 <0|1|2>`: `held_stream` at run time (0 off: an item we do not own is not drawn; 1 streamed by GUID, else its
  class fallback prop; 2 the class fallback prop only), logs `[gear] held items: <mode>`; `gear 26 4 <0|1>` (hidden runs only):
  our own resources ignored, every held clone streamed by GUID (`[gear] held items: TEST: our own resources ignored (every
  held clone streamed by GUID)`). Either clears the fallbacks taken and re-matches the props at the next tick.
* `action gear 25 <0|1|2>` (round 6 T3; docs/real-partner-body.md section 30): her boots' style at run time: 0 `prop`
  (Sam's boots on her feet), 1 `own` (her own boots, painted with the boot pictures; no boots prop, feet not scaled, Sam's
  boots entity hidden under the self view), 2 only the status line: `[gear] boots_look own (partner: own (the partner's
  look) | prop ... | ours; self: Sam's boots shown, hidden by us yes, sets n clears n reasserts n; parts <hex> sent <hex>)`.
  The `[boots]` lines say each decision: `[boots] self view: her own boots, Sam's hidden (boots_look=own, ...)` /
  `... Sam's boots on her feet ...`, `[boots] partner: her own boots (no prop) (boots_look=own from the partner's look,
  parts <hex>)` / `... Sam's boots on the body (the prop) ...`, `[boots] Sam's boots entity <p> hidden under the self view`
  / `... shown again`.
* `action gear 24 <percent>` (hidden test runs on scratch saves only): our backpack's rain cover's durability, in percent of
  its level's maximum, in both copies of its data block (docs/real-partner-body.md section 28); in timefall the game's own
  update then wears it out and removes it (0.2 % broke within 7 s, run `20261122-085045`). The cover's wear is logged
  without it: `[gear] wear: the backpack's rain cover (level 2): durability 4.00 % (180 of 4500)` at first sight, at every
  step (1 % under 10 %, 10 % above), and `... broke: worn out in timefall ...` when the game removes it; a gear layout
  change names what it lost or gained (`[gear] our gear lost 1 item(s) of resource 2 '...backpack_temp' 0dfece64...`,
  `[gear] our gear: the backpack's rain cover is gone ...`, `[gear] the partner's gear: ...`).
* `action gear 15 <0..24>` (hidden test runs on scratch saves only): our cap colour byte (inv `+0x4BE0`:
  0..22 a colour index, 23 silver, 24 gold); the game re-colours the cap itself.
* `action gear 17 <0/1>`: weapons in hand and on the backpack (docs/real-partner-body.md section 17) not sent /
  sent (default on; the partner's props follow). The result reports the weapon watch: changes seen, how many of
  their reads waited for the watch's 40 ms gap, and the time from a draw / holster to the frame that carries it
  (mean, max). Weapons with no prop on the other screen are not sent (logged once each).
* `action gear 18 <0/1>`: the self view headgear's mover writes (docs/real-partner-body.md section 20) off (every
  accessory's mover back to the identity, and the v0.11 head lift back) / on (the default). `[headgear] our entity ...
  hangs on HLP_Head but has no offset of its own`: an unlisted head item is shown, so no offset is written and the lift
  holds every head item up while it is shown. `action gear 19 <0/1>`: the headgear and boots meters (`[headgear] self
  ...`, `[headgear] partner head prop ...`, `[boots] boots' feet vs the drawn feet ...`; every second) off / on. By
  default they run in hidden tests only (never in play).
* `action gear 20 <percent>` (1-100, default 1): the partner body's feet scale under its boots prop (section 21;
  100: not scaled). `action gear 21 <0/1>`: boots sync at run time (section 21): our boots item not sent and the
  partner's boots prop not drawn (0) / both (1, the default with `boots_sync=1`).
* `action gear 22 <0/1>`: her hat in the rain (docs/real-partner-body.md section 26.8): the worn hat the game hides under
  Sam's hood drawn on our hoodless character on both screens (1, the default) / the game's look (0). `action gear 23
  <which> <0..63>` (hidden test runs on scratch saves only): the glasses' colour bytes (inv `+0x4BDC`: 0 A lens, 1 B lens,
  2 A frame, 3 B frame), to wear a user's outfit in a run.
* `action gear 16 <0/1>`: Sam's head parts (hair, hood, face lines; docs/real-partner-body.md section 14) not
  named / named in our frames (default on). Off only stops naming them, so a partner body keeps what it had
  last: to see the cutscene defaults, set 0 before the body comes. The result says whether the last read was
  taken or held (not the porter suit, Sam hidden by a part mask, the hood switch animation) and how many parts
  were set on our partner body. `gear 14 53 0` takes the cyphead accessory off (the metal-line hair and face
  lines).

Scenarios: `gear-self`, `two-games-gear`, `two-games-all`, `gear-full`, `two-games-full-gear`, `two-games-gear-look`,
`echo-hair`, `two-games-hair`, `two-games-looks-menu`, `two-games-fragile-cover`.

### Smooth animation (`smooth`; scenarios only)

`native/mod/real_body.cpp`, docs/real-partner-body.md section 3.5. Needs the pose hook.

* `action smooth 0`: log the smooth mask, the frame cap, the update frequency (entity `+0x204`) of the
  partner body, the self body and Sam, the setter's byte check and its call / fault counts, props boosted
  and restored.
* `action smooth 1 <mask>`: the smooth features at run time (bits: 1 the 240 Hz update boost of our
  bodies and gear props, 2 interpolation in the partner body's own update, 4 capture-time stamps on our
  STJ1 frames; 7 all = `smooth_pose=1`, 0 = the v0.7 behaviour). Clearing bit 1 puts each body and prop
  back at its own frequency in the next tick (props within 250 ms).
* `action smooth 2 <fps>`: this game's frame cap now (0 off, else 15..240; the same wait as
  `session.ini frame_cap`, which it replaces until the end of the session). A `settings.cfg` fps limit
  (`graphics low`: 30) still applies on top.
* `action smooth 3 <n>`: log the next `n` frames (up to 600) one by one: frame time, the partner's, the
  self body's and Sam's joint step in degrees, pose writes (`[smooth] seq` lines).

While a body is live a `[smooth]` line is logged every second in hidden tests (one second in ten
otherwise): presented fps, pose writes per frame, new vs repeated poses, stutter, jerk, latency, the echo
error against Sam (section 3.5 "The meter").

Scenarios: `smooth-echo`, `smooth-two-games`.

### Audio probe (`audio_probe`; scenarios only, `session.ini audio_probe=1`)

`native/mod/audio_probe.cpp`, [audio-research.md](audio-research.md) section 9 (Phase 0). Logging only: the
hooks are installed at start-up (each byte-checked, a mismatch skips that hook and the log names it) only
with `audio_probe=1`; with the key off nothing is hooked.

* `action audio_probe 0`: a summary line (Wwise calls per kind, game objects and their owners, voice-path
  counts, ring drops). The same line is logged every 10 s while anything changes.
* `action audio_probe 1`: the full dump: per thread, per event (posts by owner, RTPCs set on the object
  before the post, the owners), the player's game objects, the other posting objects grouped by owner, the
  instance creators, the local player's animation sound indices, the talk requests per owner.
* `action audio_probe 2 <n>`: asks the local player's voice queue for test situation `n` the way
  `PlayPlayerVoice` does (the check `0x142717F30`, then `0x1427352E0` with flag 1, on the game thread).
  0 ReceivedLike, 1 Jumping, 2 OutOfBreath, 3 Humming, 4 AlmostThere, 6 Cold, 7 HoldBaggageNormal (the
  list in `kSituations`). It needs the player getter `0x14283EC30` to return the local player (a
  `DSPlayerEntity`). The only call the probe makes into the game.
* `action audio_probe 3`: the local player's components (and which derive from the talk / voice / sound
  types). `action audio_probe 4`: reset the counters.

*(2026-11-18, audio-research.md section 18)* The probe also hooks `SetGameObjectOutputBusVolume` and
`SetGameObjectAuxSendValues` (observational) and registers Wwise bus meters (`RegisterBusMeteringCallback`, peak) on
Sam's voice chain `0xDCB6FE59`, `0x3D52851C`, `0xEE074523`, `0x5FD8F5F6`, `0x7CC88FD9` and the master `0xE2B7BC37`.
Lines: `[audio] voice bus meters registered (...)`; `[audio] mix-bus node for bus 0x... ` (each bus that gets a mix node,
once; only those can be metered: in this game Sam's chain mixes first at `0x7CC88FD9`); `[audio] voice after mute (...)`
with the game's volume / aux-send calls on the objects whose voice self_voice silenced and, per bus, frames, loud frames
(peak > -60 dBFS) and the max split by the self_voice state (not muting / v0.11's volume 0 / stopping); `[audio] voice
bus 0x7CC88FD9 loud from <t> s for <ms>: ...` for each loud stretch (the timeline to lay next to the `voice post #N`
lines). The hidden test silences the device buffer only, after the mix, so the meters read what would be heard.

Scenarios: `audio-probe` (Sam), `audio-probe-fragile` (the guest-Fragile self view).

With `self_voice` muting (below) the probe owns the talk-handler hook and asks `self_voice` first: a dropped talk is
logged as `[audio] talk #N MUTED ...` and counted as `(MUTED by self_voice)` in the dump's talk requests.

### Self voice (`self_voice`; `session.ini self_voice=auto|sam|mute`)

`native/mod/self_voice.cpp`, [audio-research.md](audio-research.md) section 9 (Phase 1), sections 14 and 17. Sam's voice
(spoken lines and the grunts, efforts and breathing) is muted at `DSTalkComponent`'s `MsgDSStartTalk` handler
when the talk is the local player's own (or the cargo menu figure's while it shows the chosen character). Since
2026-11-18 the local player's muted talk **runs** and only its voice post is silenced in Wwise (a PostEvent detour,
partner_sound's or the probe's, calls `selfvoice::PrePost` / `AfterPost`; `[voice] Sam's muted voice: the talk runs ...`);
without such a detour the talk is dropped as before. The figure's talks are always dropped. *(Changed after v0.11,
audio-research.md section 18)* the voice post is **stopped** right after it is posted (`StopPlayingID`, 0 ms): v0.11's
volume 0 was undone by the game's own sound-instance update and the grunts were heard. Only Sam's 28 voice events
(`selfvoice::kSamVoiceEvents`) near the local player are stopped. The `[voice] counts` lines add `dropped N, ran with the
voice stopped M` and `Sam's voice posts stopped N of M (exact, a muted talk pending, none pending), stop call faulted,
post failed; near the player, a muted talk pending, not one of Sam's voice events N; other talkers kept`; such a
not-Sam post is also logged (`an external-source post ... is not one of Sam's voice events: kept`). The hook
is installed at start-up only when the setting resolves to mute (`auto` with a character other than Sam, or `mute`);
otherwise nothing is hooked and the action reports "not armed". Every second in which a count changed the mod logs
`[voice] counts: ... local player talks muted N passed M; menu figure talks muted N passed M ...`.

* `action self_voice 0`: the counts (also in the result text).
* `action self_voice 1 <0|1>`: mute off / on at run time (only when armed). With it off, the same talks are
  counted as passed: the A/B within one run.
* `action self_voice 2 <list>`: the cargo menu's figure (`DSPlayerAKukanEntity`) says a random line of its line
  list `list` (0 or 1: the figure has 2 lists of 8 sentences in the 100% save) through the game's own
  `PlayAkukanVoice` export (`0x142757D40`, byte-checked with its tail jump to `0x14273BB10`; the figure's
  resource, list count and sentence count are read fault-free first). Fails when Manage Cargo is not open.
* `action self_voice 3 <n>`: test situation `n` (the audio probe's list: 0 ReceivedLike, 1 Jumping, 2 OutOfBreath,
  3 Humming, 4 AlmostThere, 5 IdleBreathingWhenOverburdened, 6 Cold, 7 HoldBaggageNormal) through the local player's
  voice queue (the game's `PlayPlayerVoice` path, byte-checked, SEH-guarded); works without the probe and when nothing
  is armed. The result says `check 1, queued 0|1` (the queue refuses some requests by priority or repeat rules).
* `action self_voice 4 <0|1>`: how a muted voice post is silenced: `1` stopped (the default), `0` v0.11's
  `SetGameObjectOutputBusVolume(object, 0)` before the post, not stopped. Test only, for before / after measurements (it
  lets the grunts through); logged as `[voice] ... v0.11's volume 0 (debug op 4 0, now on|off): set on N voice posts`.

Scenarios: `grunts-fragile` (the grunts: walk, run, jumps, situations with the stop, with v0.11's volume 0 and with the
mute off, measured by the probe's bus meters), `self-voice-fragile` (guest-Fragile self view with the audio probe), `self-voice-own-hook` (the same
without the probe: self_voice's own hook, the shipping set-up; with `sound_sync=0` partner_sound hooks only PostEvent
for the silencing), `self-voice-sam` (the Sam control: not armed), `bb-answer-selfview` (the self view without the mute:
BB's answer control), `two-games-audio` (the final run), `audio-keys-off` (every audio key off).

With `voice_sync=1` (below) the same hook is installed even when nothing is muted (a Sam host): it then only copies
the local player's talks for the partner voice, and `self_voice 1` reports "not armed" (nothing to mute).

### Voice sync (`voice_sync`; `session.ini voice_sync=1`, `voice_subtitles=0|1`)

`native/mod/partner_voice.cpp`, [audio-research.md](audio-research.md) section 15 (Phase 2). Each player hears the
other's voice: the local player's talks go out as STS1 (kind 0 while the character is Sam, kind 1 without the line
otherwise) and the partner's are played with the game's `DSTalkComponent::PlaySentence` on the invisible talking
entity at the partner body's head. Log lines (`[pvoice]`): `sent seq N kind K ...`, `received seq N kind K sentence
i/n <GUID>: resolved to SentenceResource ...`, `partner line seq N ... -> PlaySentence(...) = 1 | talking entity ...
at (x, y, z) ...`, `not played: <why>`, `subtitle request: ... -> DROPPED (a partner line ...)|DROPPED (the local
player's own muted line, self_voice)|shown`, every 60 s (was 5 s) `talking entity ... | partner head ..., d m apart`,
and `counts` every 10 s when they changed. At most 2 received lines are handled a tick (the rest wait); a partner
line's subtitle is dropped only within 2 s of `PlaySentence`, and not at all when the game refused the line.

* `action voice_sync 0`: the counters (sent / received / played / refused / unresolved / skipped / subtitles / link).
* `action voice_sync 1 <n>`: play sentence `n` (modulo the map size; the map is sorted by GUID, so `n` names the
  same sentence on every game: 700 is a spoken one) on the talking entity as if the partner had said it, with the
  same checks (paused / menu, distance, the entity's `DSTalkComponent`). A line those checks refuse is logged with
  the reason (`test line seq 0 ...: not played: <why>`) and named in the result text; the action itself succeeds.
* `action voice_sync 2 <0|1>`: **test only**: 1 sends Sam's lines as kind 0 even when this player is not Sam (the
  other direction of a host-Sam / guest-Fragile run); 0 back to normal.
* `action voice_sync 3`: rebuild the GUID map from the local player's resident sentence group and log it.

Scenarios: `voice-sync-echo` (role echo: our own lines come back through STS1 to the echo partner), `two-games-voice`
(host Sam, guest Fragile, the probe on both), `two-games-voice-own` (the same without the probe; the guest with
`voice_subtitles=1`).

### Sound sync (`sound_sync`; `session.ini sound_sync=1`, `sound_steps=0|1`)

`native/mod/partner_sound.cpp`, [audio-research.md](audio-research.md) section 16 (Phase 3). Each player hears the
other's footsteps, foley, cargo and weapon sounds: the Wwise events posted on the local player's own game objects go
out as STA1 in the pose datagram, and the partner's are posted on our own Wwise objects at the partner body's joints,
at the pose play time. Log lines (`[psound]`): `mirror post <category> ev 0x... pid N obj ... tag T (<owner>) | slot
<joint> offset (x, y, z) m ...` (sender), `partner post <category> ev 0x... (their pid N) -> pid M on our object i
... | at (x, y, z): the partner's <joint> joint (h m over the body's root) + (offset) m, d m from that joint ... |
play time - event time +n ms` (receiver), `gate closed: <why>` / `gate open again after n ms (was: <why>): N partner
item(s) held back, M posted while it was closed`, `stopped the partner's sounds on N object(s): <why>`, and `status`
(two lines: sent, received) every 30 s (was 5 s) when the counters changed. The first 30 mirrored posts of each side
are always logged. Since 2026-11-18 (audio-research.md section 17.4): `partner post <category> ev 0x... refused: not on
the allow-list` (the first 10), and the status lines add `invalid items dropped`, `event ids learned here`, `refused
(allow-list)`, `re-registered`, `capped (15 min)`, `partner_volume 0` and `volume`. Owner labels outside the allow-list
read `denied (not on the allow-list): ...`. `session.ini partner_volume=0..100` sets the volume of the partner's sounds.

* `action sound_sync 0`: the counters (both lines) and, per owner label (`DSCustomSoundComponent of the player`,
  `SoundComponent of DSWeaponEntity (a child entity, depth 1)`, `material effect emitter (...)`, `denied (camera): ...`),
  the registrations, posts and sent posts.
* `action sound_sync 1 <0|1>`: log every mirrored post on both sides (1) or only the first 30 (0).
* `action sound_sync 2`: stop every partner sound we play now (`StopAll` on our objects).
* `action sound_sync 3 [ms]` (2026-11-18, real-partner-body.md section 22.9): the vehicle line of the counters now, and
  for `ms` (at most 600,000) the vehicle sound trace every 500 ms: `vehicle trace tx obj 0x... tag T | loops <ev>/<pid>
  ... | N rtpc(s): <id>=<value> ...` (the sound objects of the vehicle we ride with something on them) and `vehicle trace
  rx our object i tag T active n | at (x, y, z) = the vehicle + (offset); vs the copy entity + offset d m | N rtpc(s):
  ...` (our objects playing the partner's vehicle sounds).
* `action sound_sync 4 <0|1>`: the vehicle sounds off / on at run time (both sides; needs `vehicle_sound=1` and
  `vehicle_sync` not 0 at start, which install the instance create / setup hooks).

**Vehicle sounds** (`session.ini vehicle_sound=1`, default, with `sound_sync=1`; real-partner-body.md section 22.9).
Log lines: `vehicle sounds: our vehicle <p> (<class>, seated|parked): N of its sound object(s) known, M loop(s) playing
on them` / `vehicle sounds: no vehicle reported now (was <p>): its loops stopped on the receiver`, `vehicle post ev 0x...
pid N tag T [(held loop)] on vehicle <p> | at (x, y, z) m in its frame | N rtpc(s): ...`, `vehicle loop picked up ...`,
`vehicle refresh ...` (the first 40 lines only), `vehicle loop ev 0x... pid N stopped by the game after n ms (fade f
ms)[: the stop goes out]`, `vehicle loop ev 0x... pid N stopped on the receiver: <why>` (sender); `partner post vehicle
ev 0x... (their pid N[, held loop]) -> pid M on our object i (tag T) | at (x, y, z): the partner's vehicle + (offset) m
in its frame, d m from its origin; vs the copy entity's own transform + offset: e m | ...` (the first 60),
`stopped N partner vehicle sound(s): <why>`, `a held partner vehicle loop (their pid N, our pid M) had no refresh for n
ms: stopped` (receiver); a third status line `vehicle (vehicle_sound on|off): sent: ... | received: ...` (since the review
it ends `tags skipped as still held n (forced m)`). Since the review (real-partner-body.md section 22.10) the create /
setup hooks are their own group, installed only with `vehicle_sound=1` and `vehicle_sync` not 0: when they cannot be
installed the log says `vehicle sounds off: <hook> (<why>)` and the partner's footsteps and foley stay on. The vehicle
sound meter says `vs the copy entity's own transform + offset: no copy` (the copy not live yet: the sound is placed at the
partner's vehicle frames) or `copy hidden over our own vehicle` (the copy is put below meanwhile).

Scenarios: `vehicle-echo-sound` (role echo: our vehicle's sounds come back to the echo copy; cuff map, held sends, the
key at run time, getting off, vehicle sync off; the trike and the truck), `two-games-vehicle-sound` (both directions,
all three kinds, both sides' cuff map, held sends 3 s / 12 s), `sound-sync-echo` (role echo: our own sounds come back
through STA1 to the echo partner, then the cuff map holds them back), `two-games-sound` (host Sam, guest Fragile, the probe on both), `two-games-sound-own` (the same with
the partner sounds' own hooks), `sound-sync-volume` (the echo steps with `partner_volume=50`), `two-games-audio` (all
audio with the launcher's default keys). The cuff map shows a "new ranked event" notice in these saves: A takes it away and B
then closes the map (START does not).

### Vehicle sync (`vehicle_sync`; `session.ini vehicle_sync=0|1|2|3|4`, default 1 (solid copies; 3 holograms); `vehicle_overlap_hide=0|1`, `vehicle_look=0|1`, `vehicle_packs=0|1`, default 1)

`native/mod/vehicle_sync.cpp`, [real-partner-body.md](real-partner-body.md) section 22. The vehicle a player rides goes
out as STM1, and the other screen shows a copy of it under the partner's body: since section 22.11 the trike's (also
for the Kusanagi) and the truck's solid cutscene bodies (the default, `vehicle_sync=1` / `2`; each copy's collision
turned off on its own entity before it is shown and checked every 250 ms), the roadster as its construction hologram (no
solid roadster copy exists), or with `vehicle_sync=3` all three as holograms (v0.13's default). Log lines (`[vehicle]`): `game checks ok`, `our vehicle <ptr>:
DSVehicleSpeedCar, kind 1, ride state 0; resource 'ds/entities/vehicle/pe_ds_vehicle_casp' <guid> (...); skeleton 23
joints, layout ECF43324` (first sight), `ours: roadster riding (2), seated, at (x, y, z) v m/s, seat (x, y, z), 23
joints ...; N frames sent (...)` (every 2 s while one is reported), `our Sam got off vehicle ...: reported as parked
...`, `our last vehicle ...: no longer reported (we are beyond 250 m, after n s parked)` (section 22.13; it was `(60 s |
beyond 30 m)` before), `first frame from the partner`, `the partner's
vehicle copy '<key>' loading / live after n ms / placed / shown / posed from the partner's vehicle joints / removed
(<why>)`, `the partner's <copy>: no copy (<why>)` (once per reason: the mode, a refusal) and, in hidden tests or
while a trace runs, every 5 s while a copy is live `meter (5 s): partner body vs the copy's seat ... cm; play delay ... ms; the
sent joints turned up to ... deg; the copy's pose vs the closest of the last 6 given ... deg` and the frame-aligned `meter:
while the partner's vehicle moved, N frames (ticks) and M pose writes on the copy (M/N per frame), repeats ..., interpolated
in its update ... (held at the newer frame ...); largest joint turn per write ... deg mean, ... sd, ... max`. Since the
second milestone also: `vehicle registry checks ok`, `overlap: copy '<key>' hidden: our own <class> <ptr> stands in its
place (d m, dz, yaw)` / `shown again (...)`, `the partner's vehicle copy '<key>' held where it stands (<why>; the
partner's pose is n ms old)` / `plays again`, `the partner's vehicle jumped n m between two frames ...: not slid`, `our
last vehicle <ptr> is gone (not in the vehicle registry | its vtable / GUID changed)`, `our last vehicle <ptr> forgotten
(our Sam is a new entity: a load)` (since 22.13 a menu no longer forgets a parked vehicle), `[smooth] vehicle copy update frequency 1 (14.99 Hz) -> 6 (240 Hz)`. Since the third
milestone (section 22.7): `our <key>'s look: n variation(s), m colour index(es)`, `our vehicle <ptr> shows n pack(s)`,
`the partner's <key>'s look: ...`, `look of the partner's <key> on copy '<copy>' (n variation(s), m colour(s); k of our
own vehicles of that resource as sources): applied | partly applied: <why>`, `the partner's <key>: its look is not
applied (copy '<copy>' has another model)`, `pack copy i '<battery_pack | defense_pack>' loading / placed: read back d m
from where it was put` (hidden tests / trace), `n pack copy(ies) removed (<why>)`, `pack copy '<key>' refused for this game
run: <why>`, and a fourth status line (`status: looks ...; packs ...; [look] ...`). Since the review (section 22.10):
`the partner's vehicle look refused: ArtParts bits or a shader variable other than the colour index` (STV1 item 255 with
anything the sender does not read; counted as `received (n refused)` in the status line); while a copy overlaps our own
vehicle it is also put 20 m below (the vehicle sound meter then says `copy hidden over our own vehicle`). Since section
22.11: `solid copies: collision switch checks ok (...)` (or `FAILED: the solid copies are off, the holograms stand in`),
`the partner's <key>: copy '<copy>' [(<why it is the hologram>)]` (once per change), `<trike | truck | battery_pack |
defense_pack>: collision turned off on the copy: flag 1 -> 0, physics instances n -> 0 of m parts`, `copy '<key>':
collision found ON again (...; #n): turning it off again`, `copy '<key>' refused for this game run: <its collision could
not be turned off | kept coming back | is unreadable>` (the hologram stands in) and a status line `status: solid
copies: ...`. Since section 22.12 (wear, lights, cargo): `our <key>'s state: wear w on n part(s) (spread s), m light(s):
<part>=<value> ...; e entries, k left out [(changed)]`, `our vehicle's carrier: ...` / `our vehicle <ptr> carries n cargo
piece(s) drawn (...)`, `our vehicle's state / cargo blocks do not encode (...): sent without them`, `wear / lights of the
partner's <key> on copy '<copy>': wear w on n part(s), m light(s); k variable(s) set` (each full apply, the first 30) or
`... : FAILED | looks OFF: <why>`, `the partner's <key>: its wear and lights are not applied (copy '<copy>' has another
model)`, in hidden tests / the trace `wear / lights read back on copy '<copy>': wear entries n (n as sent, n not), lights
n of n as sent, gauge colours n of n as sent` (gauge colours since 22.13), `the partner's vehicle carries n cargo piece(s)
(k left out by the sender)`, `cargo prop i '<case_s | case_m | ...>' loading / placed at (x, y, z) in the vehicle's frame:
read back d m from where it was put / shown / hidden`, `cargo prop i '<key>': colour variation v applied | partly applied
| NOT applied`, `n cargo prop(s) removed (<why>)`, `cargo prop '<key>' refused: <why>; cargo props off for this game run`.
Since section 22.13: `<key or path>: collision turned off on the copy: ...` also for the gear props (partner_gear: case
props, weapons, boots, the pod; the first 40 calls of the session are logged, gear props first), `<key>: collision found
ON again (flag f, n physics instances of m parts): turning it off again` (packs, cargo props, gear props: checked every
second), `pack copy '<key>' refused for this game run: its collision <could not be kept off | kept coming back>`, `[gear]
prop i '<key>' refused for this session: its collision <could not be turned off | could not be kept off | kept coming
back>`, `spawned 60 m below (the watcher stands within 40 m of the usual spawn point)` (the first 5), `the partner's
vehicle changed from <key> to <key> (another model on copy '<copy>'): the copy comes back in its own look`, `our parked
vehicle <ptr> still reported after 60 s`, `the partner's parked <key> still shown after 60 s (copy '<copy>')`, `our
parked vehicle <ptr> kept after n ms without a send tick (our Sam slept: a menu)`.

* `action vehicle_sync 0`: six status lines: ours; the partner's copy and the pose targets; the seat meter over the
  session and overlap hiding; `status: looks ...; packs ...; [look] ...`; `status: wear / lights: ours ..., n applies on
  the copy (n full, n of changes only; n variables set, n failed, n read-back mismatches); cargo: ...` (full / changes
  split since 22.13: a full apply sets everything, every 2 s and after each look apply); `status: solid copies: collision
  switch ok, n turned off, n found on again, n failures, n checks of packs / cargo / gear props, n spawned 60 m below (the
  watcher near); refused at some point: ...`. The result text is a one-line summary.
* `action vehicle_sync 1 <0|1|2|3|4>`: the mode at run time (0 removes the copy and stops sending; 1 (the default) and 2
  the solid trike and truck copies with looks and packs, collision off on each, and the roadster's hologram; 3 all three
  kinds as construction holograms (v0.13's default, opt-in); 4 the roadster's copy only, the first milestone's default;
  switching between 3 and the others respawns the copy). Every mode but 0 sends what we ride.
* `action vehicle_sync 2 <0..5>`: show the partner's vehicle as copy 1 roadster hologram, 2 trike (solid), 3 truck
  (solid), 4 trike hologram, 5 truck hologram whatever it is (0 = by its kind; the override ignores the mode). No joint pose on another skeleton. A solid copy shown
  through the override has its collision turned off too. Hidden tests of the copies (only the roadster is reachable at
  the 100% save's start).
* `action vehicle_sync 3 <ms>`: trace for that long: `trace tx t=<QPC ms> pos=(...)` every tick on the sender (our
  vehicle) and `trace rx play=<sender ms> now=... placed=(...)` on the receiver; on one PC both games share the QPC
  clock, so the placement error is the receiver's placement against the sender's own transform at the play time.
* `action vehicle_sync 4 <right cm> <forward cm>` / `6 <up cm>`: an offset of the copy in the vehicle's frame (origin
  tuning; 0 by default).
* `action vehicle_sync 5`: describe our current / last vehicle and the copy (components, resource, skeleton).
* `action vehicle_sync 7`: the game's vehicle registry (`registry n: <class> <ptr> '<resource>' (<allow-list key>) kind,
  ride state, flags, at (x, y, z), d m from Sam, forward`) and the parking manager's 9 slots (raw; research). The World's
  entity list never holds vehicles (the first milestone's 7 / 8 read it).
* `action vehicle_sync 8 [side m] [kind]`: hidden tests: place Sam `side` m (0 = 1.8) beside the nearest registered
  vehicle (kind 0 any within 40 m; 1 roadster, 2 truck, 3 trike, 4 the Kusanagi trike within 400 m), on the side he is
  on, facing it (its Use Vehicle prompt needs that: run `20261118-151711`), at its height; beyond 3 m snapped to the
  ground (a watching point). X then gets him on.
* `action vehicle_sync 10 <ms>`: hidden tests (automation runs only): all our sends held that long (pose, joints, vehicle,
  gear, ...), the link stays up: the other side sees a silent partner (a link stall, a load, a pause).
* `action vehicle_sync 11 <0|1>`: overlap hiding off / on at run time (`vehicle_overlap_hide`).
* `action vehicle_sync 12 [m] [kind]`: hidden tests: a watching point `m` m (0 = 12) back along the game camera's forward
  from a point 8 m ahead of the nearest such vehicle, 4 m to its right, snapped to the ground.
* `action vehicle_sync 13`: the meters logged now (a segment boundary).
* `action vehicle_sync 16 [m] [x shift]` / `17`: hidden tests of the copies' collision: 16 places Sam `m` m (0 = 3) before
  the live copy (moved `x shift` m on world x: in echo -4 is our own vehicle, the control) along the camera's forward,
  facing it (`16 0.01`: at its origin, inside its body); 17 logs where he is along that line, beside it, and his height
  over its origin (`dz`: about 1 m on the solid trike while its collision was on, v0.13; 0.11 m since section 22.11).
* `action vehicle_sync 21`: the live copy's collision state (`collision state: copy '<key>' live: flag f, n physics
  instances of m parts; our own vehicle <ptr>: flag f, n instances of m parts; collision offs ...`; our own vehicle is
  the control: flag 1, 15 instances of 37 parts for the garage roadster).
* `action vehicle_sync 22 <forward m> [right m]` / `23`: hidden tests (automation runs only): the copy pinned at our own
  vehicle's place plus that offset in its frame (`pin: the copy pinned ... at (x, y, z), forward (fx, fy)`), so we can
  drive into it; 23 lets it follow its frames again.
* `action vehicle_sync 18 <kind> [deg]`: hidden tests: every tick checks whether the game camera looks at the nearest
  registered vehicle of that kind (5: the partner's vehicle copy; 6: the real shared vehicle the partner drives here or
  drove last, which is not in the registry's list while the NPC controller holds it) and logs `camera aimed #n ...` once it does within 25 deg
  (or within `deg`, 1..25: a walk-in test, where Sam walks where the camera looks)
  (`until 25 150 camera aimed #n => pad none 200 rx=32767` turns the camera onto it; 100 ms pulses barely move it; `#n`
  counts per game; for 6 deg: first 25 with 200 ms pulses, then `vehicle_sync 18 <kind> 6` with `pad none 60
  rx=26000` pulses, about 0.6 deg each: scenario `two-games-veh-block`).
* `action vehicle_sync 14 <0|1>` / `15 <0|1>`: the partner vehicle's look / packs off / on at run time (`vehicle_look`,
  `vehicle_packs`; looks off respawns the copy in its own look, packs off removes the pack copies).
* `action vehicle_sync 24 <n> [model]`: hidden tests (automation runs only): n synthetic cargo pieces (0..32) of
  EDSBaggage2Model `model` (default 2, a medium case; 1 small) added to the cargo of the vehicle we report, laid out on
  its roof (truck, 2.75 m up) or behind the rider (trike 1.3 m, roadster 1.45 m), colour variations 0..3 of the baggage
  config; they go out in STM1 version 3's cargo block like real pieces (docs/real-partner-body.md section 22.12; the
  100% save has no delivery cargo to load). `24 0` takes them off again (the receiver's case props go).
* `action vehicle_sync 19 [kind]`: hidden tests (automation runs only): the census of every registered vehicle of that kind
  (0 all, as 8) within 400 m and of the live copy: its look (`[look] ... variation ... / var <hash> ... part ...`), its
  resource's variation references with their offsets, its baggage carrier (`census ... slot i type t: n stack(s), n
  piece(s)` and each piece's model and place in the vehicle's frame) and its child entities with their resources.
* `action vehicle_sync 9 <x> <y>`: hidden tests on scratch saves: place Sam at x, y at his own height
  (`TeleportMode::place`). Beside the parked roadster: `9 -1094.4 276.9` (X then gets him on).

Scenarios: `vehicle-echo-trike` (role echo: the roadster's meter without and with the smoothing, then the trike, the
Kusanagi trike and the truck, the truck disposed of), `vehicle-echo-collision` (walks into the solid copies and the
holograms on the garage floor; v0.13), `vehicle-echo-solid` (section 22.11: walks through the solid copies with their
collision off, Sam at their origins, our own roadster driven through a solid copy pinned ahead of it), `two-games-vehicle-trike` (all three kinds both ways, overlap, held sends), `vehicle-garage-scout` (the registry,
the garage lift), `vehicle-echo` (role echo: our own roadster comes back through STM1, the copy 2 s behind and 4 m beside),
`two-games-vehicle` (host Sam drives, the guest Fragile watches), `two-games-vehicle-guest` (the guest drives, the host
watches).


### Real partner body (`real_probe`, `real_spawn`, `real_remove`, `real_names`, `real_stats`, `real_mirror`, `real_control`, `self_view`, `real_outfit`; scenarios only)

`native/mod/real_body.cpp`, mechanism and evidence in [real-partner-body.md](real-partner-body.md). Needs the pose
hook, which is installed at start-up only with `session.ini partner_body=real` or `pose_hook=1` (scenario line
`ini pose_hook=1`).

* `action real_probe`: the player's own resource reference (path key, GUID byte order compared with
  `ds_player_character`'s decoded GUID), the streaming manager, Sam's SkinnedModel and skeleton. Reads only.
* `action real_spawn <body id> <distance m> <mirror 0/1>`: loads a body from `body_table.cpp` (1 Sam, 2 porter,
  3 Fragile, 4 Die-Hardman, 5 Cliff, ...) by path + GUID and stands it `distance` m ahead of Sam facing him (a
  negative distance: behind him, facing his way). Mirror 1: it copies Sam's live pose.
* `action real_mirror <0/1>`, `action real_remove`, `action real_names` (77 joint names, Sam vs the body),
  `action real_stats` (hook counters, latch, partner-vs-published angle check).
* `action real_control <n>`: the n-th streamed-out collectors item through the same fake path+GUID reference
  (a control for the load mechanism; holograms are refused afterwards because they have no SkinnedModel).
* `action self_view <0/1> [body id] [follow]`: the self view (docs/real-partner-body.md section 8). 1: a body
  (`body id`, 0 = this game's `my_character`) is shown in place of the local Sam on this screen; 0: off, the
  body goes and Sam is shown. `follow`: how the body follows Sam (1 Sam's own model update copies his world
  transform, v0.18's default; 2 the body's own update; 3 the tick only; 4 the default since v0.19: mode 1 plus, in the
  body's own update, Sam's world predicted for this frame (docs/real-partner-body.md section 26); 0 unchanged).
  `real_stats` reports it too, and a `[self]` line is logged every second while the body exists (with follow 4 also
  `[self] follow 4: predicted N, after Sam N, skipped N ...; step cm mean / max`).
  Since GitHub issue #1, `self_view 1` also forgets an earlier refusal of that body in the self slot (its load failures and
  the refusal they made), so turning the view on by hand tries the body again (before, the refusal turned it off at once).
  `self_view 2 <reason 0..63> <0/1>` sets / clears one hide reason on the local Sam's Root mask (26 =
  photo mode's "hide Sam", 63 = a stray bit of ours, to test the repair). Only in hidden tests on
  redirected scratch saves; refused otherwise.
  `self_view 3 <0/1>`: the cargo menu's Sam figure (docs/real-partner-body.md section 15): 1 (the default) the
  self body takes its place while the on-foot cargo menu is open (Manage Cargo, menu kind 0, only; every other
  kind shows Sam), 0 the menu shows Sam. `self_view 5 <0/1>`: the self view fit (docs/real-partner-body.md
  section 16): 1 (the default, session.ini `self_fit`) Sam's hidden skeleton takes the character's bone
  lengths while the body is shown, so his gear, cargo and boots sit on the character; 0 Sam's proportions.
  `self_view 6 <0/1>`: the fit's same pose (section 16.1): 1 (the default) Sam's hidden skeleton takes the pose
  the self body was last written from, so the gear stays on the body while moving; 0 Sam's newest pose (the
  gear runs one frame ahead of the body: up to 20 cm at the hands running at 30 fps). `self_view 7 <percent>`
  (0-150, default 100): the fit's head lift, how far Sam's head joint (the cap, the glasses) sits from her head
  back towards his own (0: her head; the cap sinks over her eyes). The `[self] fit` line every second has the
  meter (Sam vs body per joint, mean / max), the leak check and the lift.
  `self_view 8|9 <which> <mm>` (-100..100; which: 0 every item of the cap class, 1 every pair of glasses, 10-17 one
  item: 10 eyewear0, 11-13 glasses00-02, 14 cap00 the Bridges cap, 15 cap01 the Santa hat, 16 cap02 the headcrab, 17
  cap03 the hair ornament): the headgear offset up (8) / forward (9) in Sam's head helper's frame
  (docs/real-partner-body.md sections 20 and 26.3), at run time (it then stays for later shows). `self_view 10 <0/1>`: the per-item headgear offsets (1, the default with `self_headgear=1`) or the v0.11
  head lift (0: `self_view 7`'s lift applies again, the movers go back to the identity). `self_view 11 <percent>`
  (1-100, default 1): her feet's scale under Sam's equipped boots (section 21); `self_view 12 <0/1>`: her feet
  scaled (1, the default with `self_feet_hide=1`) or kept. `self_view 13 <0/1>`: follow mode 4's rule, 1 v0.20's (the
  default: the step also while driving, the consistency gate, the dt scale) or 0 v0.19's (no step while Sam has a
  parent; for before / after pictures). The `[self] follow 4 meter` lines score both on the same frames
  (docs/real-partner-body.md section 26.6). `self_view 14 <mask>`: the gear placement fixes of v0.21 (section 26.7):
  bit 1 the self view's props (the BB pod) also placed in the self body's own update, bit 2 the tick's placement
  extrapolated one frame in the body's frame; 3 the default, 0 v0.20's (for before / after runs). Hidden test runs
  only: `self_view 15 <0/1>`, the drawn-vs-anchor meter (`[gear] drawn vs anchor <partner|self>` lines; off with a
  one-line reason when Entity::Update's stamp sites do not match), with the exo carrier measured too (`[exo-meter]`
  lines, docs/real-partner-body.md section 49).
  `self_view 25 <mask>`: how her skeleton and accessories track her body (`session.ini exo_track`, default 15; section
  49): bit 1 the placement history kept over a republish of the same props, 2 the carrier's root in its own pose, 4 its
  last pose written again by an update without a fresh one, 8 the self carrier placed in its own update on the self
  body's world for the frame; 0 v1.0.5's (for before / after runs).
  `self_view 16 <0/1>`: Sam's head items onto her drawn head every frame (docs/real-partner-body.md section 26.8): 1
  (the default) v0.22, 0 the plain offset of v0.21 (for before / after runs).
  `self_view 17 <mask>`: the self view over loads (docs/real-partner-body.md sections 33 and 34): bit 1 the load rule
  (not shown through a load or the post-load Setup; the show waits for a fresh game update of Sam), bit 2 the private
  room's close-up hold (Sam stays in `PrivateRoom|Cutscene` right after a load until the game state changes) and the
  stall guard (in that state, Sam shown when the game stops moving him; retired in round 11, off by default), bit 4 the
  clothes rule (Sam shown while the game changes his clothes, the body back 0.5 s after); 5 the default, 3 v0.25, 0 v0.24
  (before / after runs).
  `self_view 18 <mode>`: her room outfit (section 34): 0 never the room body, 1 the rule (the default: her black suit in
  the private room with `room_outfit=black`), 2 always the room body (even with `room_outfit=suit`), 3 always her base
  body. 2 and 3 change her body at once (a visible swap when she is shown, never in a cutscene or a menu).
  Hidden test runs only: `self_view 19 <request>`: Sam's body variant request (his streaming control +0x76, the byte the
  private room's uniform menu writes): 0..7 a variant (0 the porter suit, 1 the private room's clothes), 8 the game's own
  choice (the node-graph variable: the room's clothes in the room, the suit in the field). The switch then runs as the
  wardrobe's does (`[clothes]` lines: start, each state, the end with its duration, the paint effect and
  DSPlayerLoadingModel). Byte-checked with the clothes rule (`[clothes] Sam's clothes change readable`).
  `self_view 20 <mask>`: Fragile's face (docs/real-partner-body.md section 36): bit 1 Sam's facial clip on her self view's
  face, bit 2 the face block sent with our joint frames and the received one played on the partner body's face; 3 the
  default, 0 off (the faces hold their default pose, the v0.25 look). `self_view 21`: the face sync's status line
  (`[face] face sync mask ...`: the byte checks, Sam's facial tables, the plays, landings and faults on each face, the
  partner's last received id).
  `self_view 22 <0/1>`: the far hips rule (docs/real-partner-body.md section 38.3): 1 (the default) beyond 1.45 m from the
  root her hips take Sam's translation minus her rest offset (blended from 1.15 m), 0 v0.26's plain ratio everywhere; on
  the self view, the partner body and the fit alike. `self_view 23 <0/1>`: the follow 4 trace (section 38.2), off by
  default: `[self] trace` lines with the scored frames around every frame where Sam's world or his root joint moved over
  0.5 m (8 before, 8 after: his world and root joint, her world and pose root, the rule's reason, her drawn root against
  his).
  `self_view 24 <1/2>`: the cutscene rule (docs/real-partner-body.md section 43) now, as `session.ini self_cutscene`:
  1 (the default) Sam shown in every cutscene, in-game cutscene and movie of the game state (the playable private room
  keeps her; with a body that is not Sam also while Sam is bound to a sequence, section 43.6), 2 the same or while Sam is
  bound to a sequence for every body. 0 (off, v0.45) is refused since the character choice and the rule stays 1 (the
  message says `self_cutscene=0 ignored: cutscenes always show Sam`). Logs `[self] self view cutscene rule ...` with the
  cutscenes and unshows counted so far.
  Round 13 (the guest "flying in the air infinitely", docs/real-partner-body.md section 54): `self_view 26 <0/1>` sets
  `session.ini body_collision_off` now (it applies to the next spawn: `self_view 1 <id>` respawns): 1 the self body spawns
  60 m below Sam and its collision is turned off at its realize, before the follow places it on him, and kept off; 0 the
  v1.0.8 spawn at Sam, solid. `self_view 27`: the live self body's collision census in the log and the message (its flag,
  how many of its model parts carry a physics instance, its child entities), whether it was turned off and how often it
  was found on again, the throw guard's mode, trips and acts. `self_view 28 <0/1/2>`: `session.ini self_throw_guard` now
  (0 off, 1 log only, 2 the self body goes when it throws Sam: for this world, the second time for the session).
  `self_view 4`: the
  subspace work object's state and menu kind, and every ArtPart of the menu's figure (asked / effective
  visible, top-level, children) in the log. In hidden tests a `[menu] subspace state ...` line is logged on
  every change (with `(opens N)`, the times the menu reached its open state) and a `[menu] figure ...` line
  every second while the menu is anywhere but idle.
* `action real_outfit <mode> [a] [b]`: the partner Sam's outfit (docs/real-partner-body.md section 9,
  `native/mod/partner_outfit.cpp`). The modes:
  * 0: log our own Sam's outfit (inventory bytes, exos index, variant) and the art-parts variations of
    our Sam and of the slot's and self bodies.
  * 1: dress the slot's Sam body (a debug `real_spawn 1`, or the partner) like our own Sam, continuously.
  * 2: dress it with exos `a` (0..43) and suit colour `b` (0..16); anything else = none.
  * 3: override off; the partner's own outfit applies again.
  * 4: overwrite our own Sam's suit colour byte with `a` (0..16); the game re-dresses Sam itself at once.
    Only in hidden tests on redirected scratch saves; refused otherwise. Round 15 (docs/real-partner-body.md section
    40): on a host-held save guest this is a pick, as the colour menu's close is (`[suit] guest: picked suit colour a
    (test action ...)`); `real_outfit 4 a 1` writes the byte only (as a load or a script's ApplyInventorySetting): not a
    pick, and the mod puts her pick back.
  * 5 `c` (v0.23, docs/real-partner-body.md section 27): Fragile's porter suit on our `fragile_suit` bodies (the slot's
    and the self view's) in colour `c` (0..16; 0 her own suit); `-1` = follow the suit colour again (purely visual).
  * 6: Fragile's suit: each `fragile_suit` body's drawable and meshes, and the state (`[suit] suit: slot ...; self ...`).
  * 9 `mask` (round 15, section 40; the game starts with 1 since the review; no value: 3): bit 1 a host-held save guest's
    own Sam's suit colour byte follows her pick (so the game's colour menu opens on what Fragile wears; off: the world's own
    byte put back when it still holds ours; the emergency stop puts it back too), bit 2 Fragile on the private room colour
    menu's figure (kind 6), in the colour being previewed (off by default until stills show it).
  * 10: the colour menu and the guest's pick to the log (`[suit] wardrobe read: open o category c previewed v staging s;
    guest pick on|off: saved p, menu rule r, align a (...), picks n; menu active ...`).
  * 11 (hidden tests only, in the private room, redirected scratch saves): opens the game's colour menu with the call the
    room's own state makes (0x142D1BD70; byte-checked, SEH-guarded): `[wardrobe] TEST: the uniform menu's opener
    0x142D1BD70 called (flag now 1)`.
  * 12 (review; hidden tests only, redirected scratch saves): the open colour menu counts as if a suit colour had been
    previewed (a save with no suit colours unlocked shows none): `[suit] guest: a suit colour preview noted in the open
    wardrobe (test action)`.
  * 7 `m` `ch` (tests): which meshes the binds use (`-1` the product's, `-2` the whole model at once, else a bit mask)
    and channels (`ch` bits 1 Color, 2 Reflectance, 4 Roughness; 0 the product's); rebinds.
  * 8 `v` `r` (tests): the metals' look: variant `v` (0 the product's, 1 Sam's measured sets, 2 = 0) and roughness `r`
    (-1 the variant's); rebinds.
  Log lines: `[suit] Fragile's suit colours available|unavailable: <reason>`, `[suit] constant texture <rgb> made by the
  game's loader ...`, `[suit] body <e>: colour N on (#k: <channels>; albedo ..., reflectance ... roughness ...)`,
  `[suit] body <e>: colour N taken off (<n> override(s) undone, <why>)`, `[suit] ... FAULTED` (the feature off).
  Round 15: `[wardrobe] menu OPEN|closed, category c, previewed v, staging s; Sam's suit colour byte b; subspace kind k/n
  state t` (every change), `[suit] guest: the wardrobe closed with her Sam's suit colour N: her new pick | her pick (the
  colour she wore) | not a pick (it opened on s, not her pick p; no suit colour previewed or confirmed)`, `[suit] guest: her
  Sam's suit colour byte a -> b (her pick) written`, `[suit] wardrobe: her self body
  shows colour N (...)`, `[menu] the wardrobe (the private room's uniform menu) is open`.
* GitHub issue #6 (docs/real-partner-body.md sections 9.5, 27.2, 37.5): Sam's story suit. `session.ini partner_sam_variant`
  (default 1; 0: always the porter-suit body, v1.0.2): our Sam in the starting suit is the `sam_mule` body (id 15) on the
  other screen. `session.ini fragile_start_colour` (default -1 = row 5, the measured light grey; 0..16 forces a row): the
  colour a `fragile_suit` player's Fragile wears while her Sam wears the starting suit. Both are allowed in scenario ini
  lines. No new action: `self_view 19 0` / `19 2` switch Sam between the porter and the starting suit in a hidden run,
  `real_outfit 4 c` picks, `real_outfit 5 c` overrides her colour. Log lines: `[outfit] our Sam's suit: start|porter|other
  (variant v, by its GUID | a clothes switch, by index | by index (the variant not loaded))`, `[sync] Sam's suit (self view
  off): sending 'sam_mule' (was 'sam'): our Sam wears the starting suit`, `[suit] Fragile follows Sam's story suit: row 5
  ...`, `[suit] her Sam wears the starting suit: Fragile in row 5 (no pick | pick p kept for the porter suit; ...)`, `[suit]
  her Sam wears the porter suit: Fragile in colour c (her pick | her Sam's suit colour)`, `[suit] guest: <why>: her
  remembered pick p forgotten (...)` / `no remembered pick`, `[outfit] body <p>: gold (16) has no exos here (...): palette
  row 9 instead`. Scenario `two-games-start-suit`.

Scenarios: `real-body-diag`, `real-body-tour`, `real-body-tour-all` (every table id, solo), `self-view`, `self-view-edges`, `self-view-menu`, `outfit-probe`, `fragile-suit-colours`, `fragile-suit-tune` (solo), `two-games-real-self`, `two-games-outfit`, `two-games-fragile-suit` (role host), `echo-real-100`, `echo-real-fragile-100` (role echo),
`two-games-real`, `two-games-real-fallback` (role host, two games). `real_spawn` takes any id in the table,
offered or not (the debug way to prove a new body before it gets `offered`). The partner's character in a
session comes from the peer's `my_character`; `session.ini partner_character` overrides it for debugging
(docs/real-partner-body.md section 5).

### Coop session (`coop_session`; `session.ini host_save=1`)

The host-held save session (docs/coop-session.md). `action coop_session 0` logs the status (`[coop] status: ...`):
host phase, load counter, the offer's phase and progress, the partner's phase and loaded save, both game builds; on
the guest the host's phase, the bytes received, the save loaded, the gate's blocks. `2` (host) offers the newest save
now (as for a late join), `3` (guest) accepts the one-time "Teleport to host" offer (the Teleport to partner action),
`4` (host) logs the save slots and their write times. Hidden runs only (refused otherwise): `1 <ms>` drops every
received datagram for ms (`0` ends it), `5 <type> <index>` the pause menu's Load on the host (`0x142636990`; in a solo run with the save redirect it is
called with no session: `[coop] test: pause-menu Load ... requested (solo)`), `6`
QuitGame (`0x142642B20`), `7` the checkpoint retry request (`0x14362D750` with index -2, as the Game Over screen's
Retry; the host's detection sees it as a Retry; `7 1` only asks: `test: checkpoint PRESENT|absent`; `7 2` requests it even without one: the game ignores it, and since round 38 (G34) the host's pending load is cleared at once, `[coop] host: TEST: the Retry without a checkpoint is ignored by the game: you stay in the world (load #n not pending)`, so the guest's repatriation teleport finds him in the world), `8 <0|1>` the guest's waiting panel hidden (the input block and the
gate stay). GitHub issue #3 (New Game together, docs/coop-session.md "New Game together"): `10 0` logs its status (`[ngt] ...`:
the number, both stages, the hold, one world or not); `10 1` (hidden runs only) makes the HDR / SDR settings page that is up
finish at its next update (the game's own "page finished" `0x141B1EB60`; the page's accept is a pad hold a hidden run may not
pass): `[ngt] test: the HDR settings page finished ...`. The menu's header shows the session's one-line status and, after a late join, the **Teleport to host**
button.
Round 40: the header also shows `Notice: <banner>`, the co-op banner text the box used to draw (`overlay_banners=0` is
the default; players get the info-log line instead, docs/coop-session.md "Notices as info-log lines"). The late-join
offer is accepted by F or the pad's X held 0.8 s too (`[coop] guest: Teleport to host accepted (<key> held S s; debug
action #n: Teleport to partner)`); the button stays.

### Vehicle share, Vehicle dump, Vehicle summon (`vehicle_share`, `vehicle_dump`, `vehicle_summon`; `session.ini vehicle_sync=5` with `host_save=1`)

The real shared vehicles (docs/real-partner-body.md section 23). `action vehicle_share 0` logs the status
(`[vshare] status: ...`): role, on / off and why, the world, the poll, messages sent / received, the gate's counters
(passed, the mod's own, the guest's load window, online dropped, forwarded, dropped) and the victim chooser's; on the
guest the table, bindings, mirrors per path, removals and re-placements; on the host the snapshots, ADD / REM and the
guest's requests. `1 [tag]` = `vehicle_dump`, `2 <kind> [m]` = `vehicle_summon`, `3` a snapshot now (guest: asks; host:
sends one unasked), `4` (guest) the last binding plan per vehicle, `7` the gate and eviction counters. Hidden runs only:
`5 <0..3>` the guest's mirror path (0 auto, 1 exact-id only, 2 fallback spawn only, 3 re-place only), `6 <kind> [m]` the
removal bit on the nearest vehicle of that kind within m (default 60).

`action vehicle_dump [tag]` logs every in-use unit of the roadster, truck and trike pools (`[vshare] unit T<tag>: ...`:
pool index, id, actor state, flags, +0x19C bytes, area, rider, GUID, life, battery, entity, place, and on the guest its
binding) and a summary line (`[vshare] dump T<tag>: N units in use (roadster a, truck b, trike c) ...`). It works
without the sync too (a diagnostic), when the pool layout's bytes match.

`action vehicle_summon <kind> [m]` (1 roadster, 2 truck, 3 trike; m ahead of Sam, default 8) asks for a vehicle through
the game's own request path: a parking manager slot of that kind through the garage slot spawn `0x142D5CB20`, else
`0x142F830A0` with a record like one of this world's vehicles of that kind. On the guest its gate drops it and forwards it
to the host (the whole summon path of M2.3).

`action vehicle_share 8 [kind] [m]` (host) logs the game's own persisted entry of every live vehicle of that kind (0 any)
within m (default 400) of Sam: what the host's next save writes for it (`[vshare] persisted entry of ...: place ..., x m
from where it stands now`).

`action vehicle_share 10 [tol m] [1|2]` (round 45, M10 G84, the long trip; both games, reads only) checks one unit per id within
tol (0 = 0.5 m). On the guest it compares her live units with the host's table (his newest snapshot with its ADD / REM since: ask
one first with `vehicle_share 3`); on the host `10 <tol> 1` marks every live unit's place now (before his save: `[vshare] host:
places marked: N live units (world #n; k more the save does not write)`) and `10 <tol> 2` compares the live units now (after his
reload) with that mark. The mark holds only the units his save writes (the game's entry writer 0x142F7CF20 refuses an unowned
world vehicle more than 150 m from the player, 0x142F70020; each such unit is logged `left out` and not compared after the
reload, here again or not). A
reference entry matches the unit of ours with the same kind and id, else the one the guest's binding maps it to
(`vwire::CompareById`, st_vehicle_wire_tests `TestLongTrip`). Log: `[vshare] <role>: per-id compare vs <the host's table | the
mark>: EQUAL | DIFFER: N reference, N ours; one unit per id N, within T m N, farther N (worst D m, 0xID), missing N, duplicates N
ours N reference, extra N (world #n ...)`, plus up to 12 lines for the entries that are not within (which id, where on each
side).

`action vehicle_share 9 [tag] [m]` (round 23 D, both games; docs/enemy-sync.md 14.10) logs every truck of the truck pool
within m of Sam (0 = every truck), one line each (`[vshare] trucks tag=<tag> tNN ...`): its class (player vehicle, MULE
truck empty, MULE truck MULE-driven, MULE truck player-driven, or model unknown when the truck is not spawned), the driver's
id, kind, seat and camp, the raw driver fields (unit +0x158 and +0x19D, the seat's +0x63C and +0x8B0), unit +0x198 and
rec2, its place and distance, and whether it is shared or left to each game and why. A summary line follows
(`[vshare] trucks tag=<tag> done: N (player .., MULE empty .., MULE-driven .., ...), nearest MULE truck ...`). It is read
only, works when the shared vehicles are off too (its byte checks then run on their own), and also runs at the end of
every `enemy_census` while `vehicle_mule_log=1`.

### Vehicle drive (`vehicle_drive`; `session.ini vehicle_sync=5` with `host_save=1`)

Remote driving, ownership and state on the real shared vehicles (docs/real-partner-body.md sections 23.11 - 23.21).
`action vehicle_drive 0` logs the status (`[vdrive] status: ...`): on / off and why, frames sent (DRIVE, PARK) and
received (refused: not from the owner), followers attached / detached / failed, VOWN messages, claims, grants, denies,
forced ride-offs, input updates, the battery probe. `1` one line per vehicle with drive state: owner and epoch, the
follower, our Sam on it, frames, the placement error mean / max and angle, corrections per band, life / battery writes.
`2 <0|1> [0|1]` the native net correction off / on (the second value: on parked vehicles too; off by default, they are teleported), `3 <parked m> <driven m>` the ignore bands (0 = 0.1 / 0.3), `5 <0|1>`
native lamps and sounds (as `vehicle_real_native`), `8` the battery probe. Hidden runs only: `4 <0|1>` corrections off /
on (the open-loop replay), `6 <kind> [m]` moves the nearest vehicle of that kind m (0 = 0.6) sideways with RequestTeleport
(a push), `7 <life>` sets the life of the vehicle our Sam drives (else the nearest within 30 m), `9 [m]` places our Sam m
(0 = 9) to the left of the vehicle the partner drives here, facing it (snapped to the ground; with a third value 1
  placed at the vehicle's height instead, for the underground garage) (then `vehicle_sync 18 6` aims the camera at it).
v0.21 (the driven follower's controller, docs/real-partner-body.md section 23.25): `13 <0|1>` v0.20's follower (lerp
target, sample-and-hold inputs, bands and 100 ms nudge, measured velocities in the frames; set it on both games for a
"before" run), `15 <ms>` the input lead (inputs of the frame nearest to play time + ms, 16 by default), `16 <kp> <ki>`,
`17 <kyaw> <tau s>`, `18 <max dv m/s a tick> <max correction m/s>`, `19 <s>` logs the controller every tick for s seconds
(`[vdrive] trace: ...`), `20 <+1|-1> <max rad>` the side-error pursuit's sign and limit. Hidden runs only: `10 <dv>` the
next DRIVE frame's velocity x off by dv (one odd frame, as play test 3's false crash), `11 <fwd m> <right m>` moves the
follower's target for 1.5 s and logs the step response every tick (`[vdrive] step ...`), `12 <m/s> <laps>` the owner's
autopilot (its virtual pad) on play test 3's road from the start area's garage down past the big hologram (0 = off; at
the end of a lap it brakes and, with laps left, puts the vehicle back at the start; `[vdrive] autopilot: done (#n)`),
`14 <place>` puts the vehicle our Sam drives (else the nearest within 30 m) at 1 the road's start, 2 the top of its
downhill, 3 its bottom, heading along the road. `21 <amount> <period s>` (hidden runs) adds a slalom to the
autopilot's steering (`amount` of full lock, 0 = off), after `12`. `22 <x> <y>` (round 45, M10 G84; hidden runs with the save
redirect only) the long trip: the vehicle our Sam drives goes to within 25 m of (x, y) in hops, each one the game's vehicle
teleport (Sam aboard, as the autopilot's lap reset) onto the topmost static ground the world ray finds there
(`dev::GroundUnder`) + 1 m, tilted to the ground there (four probe rays 3 m around the landing; at most 0.5 m per m), heading
along the hop; the next hop once it stands (or 6 s). Each hop tries 11 bearings (0, +-15 .. +-75 deg off the target's) at 60, 45,
30, 15 and 8 m (`vwire::TripChoose`, st_vehicle_wire_tests `TestLongTrip`): a candidate counts with ground, at most 8 m lower than
the vehicle stands (a 38-45 m drop in one hop ruined the truck in runs `20261205-205155` / `-213728`), not deeper into a 300 m
keep-out around a BT field (`bt_rules.hpp` `kKnownFields`) or the Terrorist Camp Northwest, and bringing it nearer by a fifth of
the hop; of those the gentle one (grade 0.25 or less, the landing's slope 0.35 or less) with the most progress, else the most
progress over the square of its steepness. The vehicle's life is put back to its maximum before every hop (a test mover in a
sandboxed world; the first write is logged, the count is in the ARRIVED line). No ground under any candidate (not streamed in):
it waits 1 s, 40 times at most. No usable candidate with ground, 15 hops without getting 5 m nearer (stalled), 400 hops, a
refused teleport or Sam off the vehicle end it. `25 <route>` (hidden runs) makes the next trip go through a surveyed route's via
points first (a via counts once the vehicle is within 15 m of it, or within 45 m and nearer the next one than it is; one not 5 m
nearer in 6 hops is skipped, logged: its spot too steep to stand on): route 1 is
Mountain Knot City's road rebuilder (the complete-100 truck) to the Incinerator West of Lake Knot City, 76 points, 4.1 km, from
the ground of run `20261205-215809-long-trip-survey` (`kTripRoute1` in vehicle_drive.cpp says how it was found). `24 <m>` sets
the next trip's arrival radius (5-300 m, default 25). `23 <r> <step>` (hidden runs, reads only) logs the topmost static ground on
a square of side 2r around our Sam, every step m (default 600 / 20; r / step at most 100): `[vdrive] ground scan #n: around our
Sam at (...)`, a row a line (`row k/N: y Y, x X0 step S: z z - z ...`, `-` no ground), `done, h of n points with ground`
(scenario `long-trip-survey`, five squares around and north of Mountain Knot City). Log: `[vdrive] long trip: <kind> 0xID from
(...) to (x, y): D m in hops of up to 60 m, arrival radius R m[, through route 1's via points ...]`, one `hop n to (...) (the
ground +-dz m, bearing +-a deg, L m, grade g, slope there s[, STEEP]), D m to the target[ (via k of N)]` per hop, `via k of N
(...) reached at (...)` every tenth via, then `ARRIVED: ... at (...), d m from the target (arrival radius R m), after n hops (k
off the straight bearing, s shorter, t steep; the largest drop m; v via(s) skipped) in t s, D m from where it started (...); life kept n time(s)` or
`FAILED: <why>` / `STOPPED: our Sam no longer drives (after n hops in t s; the vehicle 0xID still in our world, life l of m, at
(...) | gone from our world (ruined or removed))`, each with a per-game `(#n)`. `22 0 0` stops it. Its DRIVE / PARK frames go
to the partner as any drive's (her follower teleports along; the vehicle leaves her streaming range).
`26` (hidden runs, a guest; more than two players) sends a claim of the vehicle another player drives here, or drove last, as if our Sam had
got on it: the host refuses a further guest's and the driver notices nothing. `9` and `vehicle_sync 18 6` take that vehicle too when the partner
drives none now. With more than two players the host's `0` also logs what each further guest was sent.

### Riding together (`ride_state`, `ride_board`, `ride_exit`, `seat_measure`, `ride_test`; `session.ini ride_together=1` with `vehicle_sync=5`)

Carried passengers in the shared real vehicles (docs/real-partner-body.md section 24). `action ride_state` logs the state
(`[ride] state: ...`): on / off and why, the passenger side (idle, requesting, riding: the vehicle and ride id), the
driver side (carrying: the ride id), boards, exits, requests, denies, accepts, ENDs sent / received, dropped messages, the
pose override's writes, the input block's counters, the capsule's counter and on byte, the seats in use (a second line:
the native prompt, on / off and why, the partner's vehicle id, lifted, riding, the provider's passes, lifts and RideOff
passes, the presses taken from TryStart, the game's last answer per slot). `ride_board`
boards the vehicle the partner drives here now (a completed hold: every boarding check applies). `ride_exit [1]` gets off
now (by choice: under 2 m/s; 1 also above, hidden tests; in the game a second hold within the 3 s wait above 2 m/s
jumps off). `seat_measure` logs, for the vehicle our Sam drives (or the
last one measured), his root and pelvis in its frame, its joint 1 and the game's seat helpers through it, the passenger
seat from the helpers and the one in use, and keeps his seated pose for the solo test. `ride_test <op>` (hidden tests):
`1` carries our Sam on the measured vehicle as a passenger is carried (no partner, the kept pose), `2` ends it, `4 [dv]` a
crash of dv m/s (0 = 12) next tick while riding, `5` rolls the vehicle our Sam drives over (45 x 4 deg about its forward
axis by RequestTeleport), `6` stops the vehicle our Sam drives dead (RequestTeleport onto its own place), `7` the game
takes our Sam next tick, `8 [m]` places our Sam at the passenger door of the vehicle the partner drives here, facing it,
`9` the riding module's emergency stop (riding stays off), `10` asks to ride (as `ride_board`) and runs the emergency
stop in the same call (the driver's ACCEPT then always arrives after the stop: it is ended at once, never a carry), `11`
logs the boarding check now (`[ride] test: boarding now: <block>`; the action succeeds either way), `12 <0|1>` turns the
game's own "Use Vehicle" prompt off (the ImGui hold prompt boards, as when its byte checks fail) or back on, `31` / `32` / `33 <m>` the x / y / z of the measured kind's
passenger seat (this session), `30` the seat table again. v0.21 (section 24.13): `15` logs the landing shield, the health
guard, our Sam's health and the crash rule; `16 <0|1>` the landing shield and the health guard off (v0.20: the game hurts
or kills a carried Sam) / on; `17 <0|1>` v0.20's one-frame crash rule (exit and the D3-3 hit for every kind) / the
confirmed one; `18 <0|1>` arms a write watchpoint (debug register 0 on every thread) on our Sam's health for the next
carry and logs each write's instruction and the code on its stack (`[ride] test: health write #n by ds.exe+...`;
disarmed 5 s after the ride). The passenger's pose and camera (v0.21, docs/real-partner-body.md sections 24.14 / 24.15):
`20 <0|1>` the passenger's ride camera off (the on-foot camera) / on, `21 <0|1>` the camera meter (`[ridecam] passenger|driver
...`) every 5 s / every second, `22 <0|1>` the passenger's pose v0.20 (the driver's live pose) / the seated idle (now, if
carried), `23 <what> <value>` the seated idle's tuning (0 the arms 0/1, 1 along the thigh 0..1, 2 up m, 3 inward m, 4 the
forearm twist deg), `24` logs the seated idle's state, `25 <0|1>` the camera's collision against the ridden vehicle on (v0.20)
/ ignored, `26 <0|1>` (hidden tests) the seat teleport held while the vehicle stands, `27 <0|1|2>` the vehicle's yaw
quaternion for the camera off / on / its conjugate, `28 <0|1>` the heading's slow follow off / on. `29 <0|1>` (hidden tests)
the seat back after a save off (v0.20: the save's exit leaves our Sam on foot) / on (docs/real-partner-body.md 24.16).
The passenger's boots (v0.22, docs/real-partner-body.md 24.17): `34 <0|1>` the boots meter (`[ride] boots meter: life ... (main
layer bare, kind state, item), +/- in 1 s; queued; on-foot flag, move level, speed; status +0x140 +0x144; skipped; events
j/t/l/s/p ..., dropped ...`) off / every second, `34 2` a mark (`[ride] boots mark #n: life ... (unchanged|dropped|rose
+/-... since mark #n-1, ... s)`), `35 <0|1>` (hidden tests) the boots guard off (v0.21: a carried Sam's boots wear) / on.
The trike driver's back (v0.23, docs/real-partner-body.md 24.18; `session.ini ride_hide_pack`, default 1): `36 <1|0|-1>`
(hidden tests) the hide forced on (our Sam's inventory gets the game's HideBackpack + HideSpareShoes now, ride or not) /
forced off / back to following the ride (`[ride] test: the trike pillion hide forced ON | forced off | follows the ride`).
`ride_state` logs a third line: `[ride] state: trike pillion hide on|OFF, held 0|1 (N hide(s), M release(s)), test t,
inventory +0x4C7C 0xNN` (the byte: bit 0 HideBackpack, bit 1 HideSpareShoes; the game's own HideBaggage event writes bits
0..4). The driver's game logs `[ride] trike pillion: the driver's backpack and cargo hidden (... 0x00 -> 0x03; #n)` and
`... shown again (<why>) after s (...; #n)` (why: the ride is over, the passenger's body is not seated, a new Sam, test,
the mod stopped); the passenger's `[gear] the partner's backpack props hidden (our Sam rides on the partner's trike
pillion)` / `... follow its frame again`. `gear 0`'s carrier line counts the pieces the game hides (`n hidden by the game:
hide mask 0xM`), and every change of that count is logged (`[gear] our carried cargo: n of m pieces hidden by the game
now (carrier hide mask 0xM)`): hidden pieces are not sent (v0.22 sent every carried piece as shown).
Round 30: `8` refuses while our Sam asks to ride or is carried. Round 31: the truck side seats were removed
(docs/real-partner-body.md 24.19), and with them `40`-`44` and `2 1`.

### Save guard (`save_guard`; with riding together, or in a hidden run)

No save of the game captures our Sam while he rides as a passenger (docs/real-partner-body.md section 24.12): the game's
save system's capture kick `0x14362DB80` is hooked: a save's capture waits (at most 3 s) until the ride has put him beside the vehicle (the save processor runs unchanged).
`action save_guard 0` logs the state (`[save] state: ...`): on / off and why, the hold, the pending request, the save
system's state, the counters (requests, at once, held, released, capped, issued, dropped by the game, gone, finished ok /
not ok, waited for a held capture, capped unplaced), the processor's, the kick's and the tick's threads. `save_guard 2` logs our Sam's place, his parent, and his distance from
where the last held save released him (in the frame the vehicle had then); `save_guard 2 <n>` logs the same as
`[save] where (check n): ...`, so a scenario's `waitlog` (which searches the whole log) matches that one call. Hidden runs only: `1 [type] [1]` a save now
through the game's own DSCreateSaveGame (type 4 the next autosave, 1 manual; into the run's scratch copy; the game may
refuse it: its reasons are logged; a third value 1 makes a refusal succeed for a scenario's `until`; 2 the same plus a
second DSCreateSaveGame at once while the first is pending: the log says whether the holder still has the same request), `3` the pause
menu's Load of the run's newest save (host, or a hidden solo run; coop_session 5), `4 0/1` the hold off / on, `5` the game's refusal reasons
now (its query `0x1433FEA20`, the autosave cooldown, the save queue), `6 [s] [1|2]` the next forced save stays pending until
our Sam boards (1: and sleeps in a menu; 2: and the vehicle drives at 8 m/s or more), `7 [s]` the same without letting anyone board.

### Friendly fire (`friendly_fire`; the host's `session.ini friendly_fire=1`, docs/coop-session.md "Friendly fire")

Tools tab. `0` the status line (any session). Hidden runs or dev_tools=1 only: `1 <attack> [owner 1 body | 2 none | 3 sam]`
an apply test on our own Sam (`[ff] FHIT struck` / `[ff] FHIT applied #n attack 0x.. (kind) (test): health a -> b, stamina c ->
d (hurt: ...|no drop)`), `2 <0|1>` the 60 s probe (`[ff] probe (query): our Sam's attack ... gap g m: a hit (FHIT)|a miss|not a
relayed attack`, `[ff] probe: a hit on the partner body ...` at OnHit), `3 <attack> [dx m]` a test FHIT to the partner. Proven:
`20261208-201606-two-games-ff-melee`, `20261208-203228-two-games-ff-shots` (docs/dev-tools.md "Friendly fire").

### Fun (`fun`; the host's `session.ini fun_*` keys, docs/coop-session.md "Fun modes")

Tools tab. `0` the status (any session): `[fun] status (host|guest|solo, pN): rule #n <modes with their options>; epoch 0x..;
active 0x..; sent 0|1; frames out n (refused n) in n (bad n); events out n in n (rested n)`, then one line per other player with
a state. Hidden runs or dev_tools=1 only: `1 <bit> <0|1>` a mode off or on now (0 the rope, 2 bonk, 3 speed, 4 shared
pain, 5 moon boots): on the host his rule changes for both games, on a guest it is refused, in a solo game it makes a rule as if a
partner were there. `2 <kind 1 bonk | 2 pain> <player, -1 all>` a test event to the others (`[fun] event #n kind k from pN: ...`
in their logs). `3 <percent> <seconds>` the pace of our own Sam (`[fun] pace 140% for 11 s: ok (entry n)`; 100 or 0 s ends it;
refused while the speed mode acts). `4 <bit> <value>` the first option of a mode (3: the world's speed in %, 4: the share in %, 5: the
gravity in %), on the host or alone; both games follow. Scenarios: `two-games-fun-modes`, `two-games-fun-rule`, `two-games-fun-off`.

### Tether (`tether`; the rope of REALLY STRANDED TOGETHER, docs/coop-session.md "Fun modes")

Tools tab. `0` the status of the rope (native/mod/tether.hpp): `[tether] status: armed|not armed|off (byte checks), at work|at rest;
calls n, changed n, clipped n, refused n, passed on: ...; hangs n, health writes dropped n`. The rest is for hidden runs or
dev_tools=1, with a detour that is armed (the host's `fun_tether` or `fun_moon`, or `fun_expected` with bit 0 or 5 at the start). A test
partner takes the place of a real one:

| op | what it does |
| --- | --- |
| `1 <m east> <m up>` | he stands there, measured from our Sam |
| `2 <m>` | the rope's length |
| `3 <m/s> <s>` | a push toward the direction `11` found (east without it) |
| `4 <value> <s>` | a lean in the balance code (-30 to 30; it only counts while he walks) |
| `5 [reaction]` | a stumble (the game's reaction by its number: 29, his trip, when left out; 11 a stagger on the spot) |
| `6 <0\|1> [ms]` | a `[tether] probe:` pair of lines a second; with ms also `[tether] trace` lines |
| `7 <0\|1\|2>` | he stands, pulls, hangs |
| `8` | the test is over |
| `9 <0\|1\|2> [1]` | a fall on the rope: not held, let down, held; `1`: without the health window |
| `10 <m/s> <s>` | he walks (negative: away from the edge) |
| `11 <m> [m around]` | our Sam before the highest edge of at least that many metres (rays on a 2 m grid) |
| `12` | the actions of his controller that run, the mover's mode, ground or none, and what the game moves him by; reads only |

The status also has a line per rope: who is at the other end, its state and why, its length, the way, how taut, the pull and the
hold in kg, our drag. While a rope pulls, `[tether] 10 s: gap max .. mean .., taut .. %, e max .., drag max .., jolt max ..` (every 60 s
outside a hidden run; the jolt is the biggest change of his speed from one update to the next).

Scenarios: `two-games-tether` (75 ms late; `-20`, `-150`), `two-games-tether-hang`, `two-games-tether-menu`, `two-games-tether-states`, `two-games-tether-down`,
`two-games-tether-scenes`, `two-games-tether-room`, `two-games-tether-burst`, `fun-moon-solo`, `fun-probe-solo`, `fun-pace-solo`,
`two-games-fun-strike`.

### Rope (`rope`; the drawn rope of REALLY STRANDED TOGETHER, docs/coop-session.md "Fun modes")

Tools tab. `0` the status (any session): one line for each rope (`[rope] status: p0-p1: the model; 6.00 m of 6.00 m, 29 bones, reset
n time(s); end gap max 0.002 m; n pose writes, ...`, or `not drawn: <why>`), for a drawn one also how high each of its 40 points
lies over the ground in cm (`used/now`: the height the rope uses / a new ray), and the answer `rope: 1 rope(s), 1 shown as the
model`. Hidden runs or dev_tools=1 only: `1 <m>` a test rope that long to the partner's body without the rule (`1 0`: off again);
`2 <n> <value>` how it looks, for this game run (0 half the width of the turn round the waist, 1 half its depth, 2 its height over
the hips, 3 the knot in front of it, 4 the thickness, 5 the loose tail; metres, 4 a factor); `3 <0|1>` as if the model could not be
used: the plain line; `4 <0|1>` the ends moved on to where the bodies will be when the frame is drawn (default 1);
`5 <colour>` its colour, red x 65536 + green x 256 + blue (14184476 is the orange D8701C it has). A drawn rope also tells its length
and the way from knot to knot, and `over an edge` when it lies on one.

### Split (`split`; split screen, docs/sandbox-and-local-test.md "Split screen")

Tools tab; refused in a game without `split_player`. `0` the status, three `[split] status:` lines: the controller (`pad <none|xinput:n|ps:n>,
reader hooked|NOT hooked, answers|waits|no pad|never read; reads n, without a controller n, other slots n, kept from the game n; buttons
0x..`), the window (`window x,y wxh in place|NOT in place, scaling stretch|NONE|not known, never the active one|plain, active 1|0|-1 ...`)
and the sound (`sound hooked|NOT hooked|not yet hooked, volume n%, buffers n, scaled n, of an unknown format n, streams n, gain 0.nn`, with
`(silent: one screen)` on player 2 during a shared cutscene). The window line ends with `one screen off|on, in front|on, behind it|on, own
monitor (n times, words 0x.. 0x.., clicks dropped n)`: this game's word and the other one's (`kScene*` in stcoop/split_control.hpp).
`1 <kind 0|1|3> <index 0..3>` this game's controller from now on (0 none: keyboard and mouse, 1 PlayStation, 3 XInput), `2 <percent>
<mute 0|1>` its volume, both exactly as if the launcher had asked (`[split] control: the debug action: ...`); the launcher's next change wins.
Proven: `two-games-split`, `two-games-split-cutscene`, `two-games-split-cutscene-quit`.

### Boss state (`boss_state`; r24, docs/coop-session.md "Her boss state after the host's boss (r24)")

Tools tab; hidden runs only (sandboxed saves), without `boss_probe=1` too. The game's own notifies, no boss and no order: `0` BossBattle and
AfterBeatBoss off, `1` BossBattle on (as if a fight runs), `2` AfterBeatBoss on as well (as if the boss is beaten: the game takes the
player's controls, and START opens nothing). It calls NotifyBeatBoss `0x1433CA050` and NotifyBossBattle `0x1433CA0C0` (`void (bool)`) on the game
thread, each after a check of its bytes and of its RIP target, the DSGameState global `[0x147BF6E88]`; they only request the state bits
16 / 15 (and clear 58). Refused outside a world. Log: `[boss] boss_state N: asked: requested BossBattle b, AfterBeatBoss b`. Proven:
`two-games-boss-end-off`, `two-games-boss-end`.

### Move fade (`move_fade`; GitHub issue #27, docs/coop-session.md "Fewer teleports (issue #27)")

Tools tab. `0` the status line (any session): `move fade: move_fade=N, byte checks ok|FAILED, the fade object up|not up, its state
N none|fading out|black|fading in, covers N`. Hidden runs or dev_tools=1 only: `1` a test cover now, as before an automatic move:
the game's own FadeOutScreen (Black, Immediately), then FadeInScreen (Black, Middle) 0.7 s later; the states are logged for 4 s
(`[move] fade: test cover: the state ...`). Refused while the game's own fade runs or its UI layer is not up. Proven:
`20261209-115622-two-games-cutscene-pull-far` (the test cover), `20261209-120532-two-games-move-fade` (a real move).

### Vehicle hits (`vehicle_hit`; `session.ini partner_vehicle_damage=1` with `vehicle_sync=5`)

The partner's vehicle hitting our Sam (docs/real-partner-body.md section 25). `action vehicle_hit 0` logs the state
(`[vhit] state: ...`): on / off and why, the direct path / the state-4 bracket / the damage-handler detour, the calls per
kind and path, faults, hits, Sam's damage messages (all, of our attack, capped, preliminary, other), STH1 sent / received,
the forced paths, the partner capsule's vehicle boxes, our health. `vehicle_hit 1 <kind> <0 | 1 | 2>` forces a kind's
path (auto: direct for every kind, the bracket only when the direct path's checks failed; direct, bracket; this
session). `vehicle_hit 2` (hidden tests) one hit on our Sam now from the vehicle the
partner drives here (the crash sphere, the direct path). `vehicle_hit 8 [m ahead] [m right]` (hidden tests) puts our Sam
that far in front of the vehicle the partner drives here (default 15 m), facing it. `vehicle_hit 9` logs the vehicle boxes
the partner capsule rule sees. `vehicle_hit 10 <kind> <m>` (hidden tests, the owner's game) puts the nearest free vehicle of
that kind |m| m in front of the vehicle the partner drives here (else of our Sam) by RequestTeleport, facing it (negative m:
broadside). `vehicle_hit 11` logs the life (`+0x6E8` / `+0x6EC`) and place of every shared vehicle within 300 m (compare
both games). `vehicle_hit 12 <kind> <m>` (hidden tests) puts the nearest free vehicle of that kind m along the nearest free
truck's forward (negative: behind it), on its heading. G99 (MULE trucks; `session.ini enemy_truck_rams=1`, the guest
with `vehicle_mule_v3=1`): `vehicle_hit 0` adds a `[vhit] rams: ...` line (on / off, calls, hits, STH1 ram reports sent / not
sent / received). `vehicle_hit 3` (hidden tests) one ram on our Sam now from the nearest followed MULE truck (the host's MULE
drives it). `vehicle_hit 13 [m ahead] [m right]` (hidden tests) puts our Sam that far in front of the nearest followed MULE
truck, facing it.

### Truck v3 (`truck_v3`; round 28 P2; `session.ini vehicle_truck_probe=1`, default 0)

Read-only probe of the MULE trucks' controllers (docs/enemy-sync.md 14.20); every line starts `[truckv3]`. At start-up (key on)
`[truckv3] byte checks n/43 ok (groups ok 0x3F), get-off detour on` (groups: 0x01 pools, 0x02 vehicle, 0x04 actors required;
0x08 ride, 0x10 controller, 0x20 get-off optional). `truck_v3 9` logs, per vehicle whose driver seat (+0x8B0) is a non-player,
an `id` line: [vehicle+0x528] against the driver MULE's controller input (actor+0x3D0+0x30) SAME / DIFFERS, the controller's
state (+0x18), driver (+0x20), vehicle (+0x00) and AI drive component (+0x100), the ride's seat (+0x3C0), vehicle id (+0xE20),
handle (+0xE28) and riding bit (+0xE44), +0x63C, the ride state, speed, life, the mismatches; then the 48 input bytes and
whether the wire check accepts them; `id done: ... identity same k/n`. `truck_v3 8`: every riding MULE's transform in its
truck's frame (local position, rows, yaw, parent) and its capsule (+0x5A0); `seats done`. `truck_v3 1 [s]`: the watch
(`board` / `leave` / `seat` / `ctl` lines, a driver's boarding reads its identity; a `drive` line per MULE-driven vehicle every
5 s). The get-off detour (0x142AFB010, pass-through) logs `get-off #n caller site 0x.. (name) ...` (the first 40) and counts
per caller. `truck_v3 0`: the watch off and the `status` line. Scenario: trucks-v3-solo.

`truck_v3 3` (round 28 T1, works with vehicle_truck_probe=0; docs/enemy-sync.md 14.21): the `[truckv3] v3 status:` line (key, live
state, hello tx/rx, host MULE-driven/starts/stops/DRIVE+npc frames/claims denied/PARK lifts, guest followed/attached/frames
in/refused/parked lifts/driver-seat refusals). Scenario: two-games-truck-v3-host (gate `python -I tools\testenv\truck-v3.py <run>`).

`truck_v3 4` (round 29 T2, `vehicle_mule_seat`, default 1, acts only with vehicle_mule_v3=1; works with vehicle_truck_probe=0;
docs/enemy-sync.md 14.22): the `[truckv3] v3 seats status:` line (key, ready, byte-check groups and the capsule toggle, V3 live,
the partner's seats bit; host: STO1 sent / empty / failed, entries from the parent chain / the seat table, over 8, unsendable,
trucks; guest: STO1 in / bad / dropped / old / empty, records, seated noted; capsule off / on / failed; shove alarms). With the
seat key on the byte checks are `n/58` (group 0x40: the capsule toggle; 0x80: a MULE's body parts, ragdoll and mover). Scenario:
two-games-truck-v3-seated (gate `python -I tools\testenv\truck-v3.py <run>`, its T2 checks).

`truck_v3 5 <mask>` and `truck_v3 6 <mode>` (round 29 T2, hidden runs only; refused otherwise): on the guest, only the seats
whose bit is set in `mask` are shown (-1 all, the default), and only the passes in `mode` switch a shown seated MULE's physics
off (bit 0 its art-part bodies, bit 1 its ragdoll; -1 both, the default). Lines `[truckv3] v3 seats: the seat mask 0x..` /
`the body passes 0x..`. For comparing which part of a rider pushes her truck.

### World sync (`world_dump`, `world_sync`, `dev_build`, `dev_build_remove`, `dev_build_decay`, `dev_build_mats`, `dev_ladder`, `dev_rope`; ziplines W4; on with `host_save=1` unless `world_sync=0`)

Shared structures (docs/world-sync.md). All log `[world] ...` lines. `world_dump` and `world_sync` work in any session
(read only, except `world_sync 1` / `5`); the `dev_build*` tools are dev tools (`Tool::structure`: sandboxed saves only;
on a co-op guest they ask the host).

| Action | Args | What |
|---|---|---|
| `world_dump` | `[category or -1] [n] [net: 0 all, 1 stage, 2 player, 3 net]` | The census: counts per category x net type (Stage / Player / Net), offline / uploaded / removing, the id counters and the creation queue; the nearest n (default 16) with id, type, state, level, place, durability, materials, offline, server id, UUID. |
| `world_sync 0` | | Status: on / off and why, world, census, the partner's HELLO, the guest in the host's world / the snapshot, bound / mapped / pending mirrors / held builds, the gate. |
| `world_sync 1` | | Guest: SNAP_REQ now (a heal); host: CHECK now. |
| `world_sync 2` | | The guest's binding (host id -> guest id for mapped ones). |
| `world_sync 3` | | Counters: messages sent / received by type, bad / stale / repeats, mirrors (exact, mapped, FAIL), created for the guest, removals, refusals, held builds; W2: `[world] counters W2:` contributions applied / dropped / retries, level-ups queued (host, guest), the guest's level-up requests swallowed, double requests dropped, our MATS (not shared, pending), STATE applied (pending), durabilities applied, excess; G49: `[world] counters G49: created loaded L, 645 S, off O; game messages for them (watch on|OFF): structure created C, level-up started U, level reached R, state X, other Y; dropped D` (the creation modes the mod used, the game's construction messages for the ids it created or saw enqueued, and how many of the guest's mirrors' build messages it dropped); then the online gate's `[gate] counts:` line. |
| `world_sync 4 <id or 0>` | | One structure (0 = the nearest shared one): state, level, place, durability, own / others' materials, flag bytes, offline, server id, entity; for a contributable one (W2) also `[world] materials id N (hid H) <type>: level L of MAX, status S (enough / missing / max level / no level-up / a level-up runs)[, running][, queued]; invested a/b/c/d/e/f, the next level needs ... in all (... still), repair ..., list n, dur D of MAX; reaches R`. The six materials are chiral crystals, resins, metals, ceramics, chemicals, special alloys. |
| `world_sync 5 <0/1>` | | Hidden runs: hold the guest's GBUILDs back (retry tests). |
| `world_sync 10 <type or -1> <m>` | | Count check near our Sam: `[world] check: type T within r m: n (ids ...) offline n level L` (-1 = every shared type). |
| `world_sync 11 <id or 0>` | | Record round trip: the game's ExportInfo twice, the Record back into a record, the live fields: `EQUAL` / `DIFFERS`. |
| `world_sync 12 <id or 0> [m]` | | W3, hidden runs: Sam to a structure (0 = the nearest shared one, ladders / ropes too), `m` (default 1) short of it on the line from where he stands, through `dev_goto` (then `waitworld 45 goto`): a ladder's / rope's prompts ("Hold START: Collapse Ladder / Recover Rope") show only within reach. Log `[world] to structure id N (type) at (...): Sam to (...)`. |
| `world_sync 13` | | The online gate: on / off, its vtable slots, its counts (with `mirroring leaks n`), and the net probe's line (GitHub #32: `[gate] net probe gate (<role>): icon on/off`, its ON count, total and longest time, still-on warnings, login state, attempt, pending, facility slot). |
| `world_sync 14 <id, 0 or -1>` | | W3 probe: watch a structure (0 = the nearest ladder / rope): every census logs a change of its state or flag bytes cp+0xA8..+0xB1, or `GONE from the live list` (how a pick-up looks: run `20261121-174141`). -1 stops. |
| `world_sync 15 <id or 0> [deg]` | | W3, hidden runs: from now on every tick checks whether the game camera looks at a structure (0 = the nearest ladder / rope of any owner; a rope: 6 m down its direction, the edge it hangs over) within `deg` (default 15) and logs `[world] camera aimed #n` once (a scenario turns the camera with `until 45 300 \[world\] camera aimed #1 => pad none 120 rx=32767`, as `vehicle_sync 18`). |
| `world_sync 16 <id or 0> [m]` | | W4: a zipline's links, one line each (0 = every zipline within `m`, default 300, of our Sam): `[world] zipline id N (hid H, zipline, net n, level L, state S) at (...): k link(s): <ids>`. The links are the game's own (the zipline's activation links it to every zipline of its area within the config's range, cp+0x528); the same ziplines link the same in both worlds. |
| `world_sync 17 <0/1>` | | G04: the Net census now: `[world] net census: N net structures (by type: ...), crc 0x...` and a detail line (why asked, login state, stage / own / net counts); 1 also lists every Net structure sorted by key (`[world] net k: s:<server id> type T (name) at (x, y, z) id N`). Also logged by itself at each world's load, at a new link session and every 10 minutes in every host-held save session, world sync on or off (docs/world-sync.md "Net census (G04)"). |
| `world_sync 18 <id \| -1>` | | Round 44 (M10 G80): the auto-pavers now: `[world] roads: N auto-pavers, C complete, W worn, crc 0x...; why asked, host\|guest\|solo world n`; an id (or -1: every one) also logs `[world] road: auto-paver id N road R level L/M [complete], road state S (unbuilt\|kept\|worn), highway P% (set F, area A, k entries) at (x, y, z)`. Read only, any session (group roads of the byte checks). Also logged by itself with the Net census (each world's load, a new link session, every 10 minutes). docs/coop-session.md "Roads and signs". |
| `world_sync 19 <0/1>` | | Round 44 (M10 G81): the sign census now: `[world] sign census: N signs (own W, online O, saved S[, other X]), crc 0x...; why asked, ..., duplicate keys D, not a sign F`; 1 also lists every sign sorted by key (`[world] sign k: x,y,z/type own\|online\|saved at (x, y, z)`). Read only (the online sign manager 0x147C12F10); also logged with the Net census. |
| `world_sync 20 <id \| 0>` | | Round 44 (M10 G80): a dev road completion on the host or a solo game (sandboxed saves only, `dev::DecideNow(structure)`; in hidden runs only with the online gate in): the auto-paver with that id, or the nearest unfinished one (0), gets the terminal commit's AddOwn of what its next level still needs, then the game's QueueLevelUp: `[world] dev road: auto-paver id N road R level L/M: materials a/b/c/d/e/f -> status 0, level-up requested (the terminal's QueueLevelUp)`. With road_follow=1 the host's watch then logs `[coop] host: road completed (...)` and arms the story follow. Round 45 (G80 phase B), on the guest: `world_sync 20 <id \| 0> [material 1..5, default 2 metals]` is her dev devote (sandboxed saves only, `ledger::TakesRoads()`): the pieces of that material her Sam carries (never order cargo or a hazard; the largest first) that fit what the paver still needs are taken off her Sam (the game's DeleteBaggage), her paver gets them (AddOthers; Status 0 -> QueueLevelUp), and the devote goes to the host as a dev road spend: `[world] guest: dev road devote: auto-paver id N road R level L/M: metals n (k piece(s) taken off her Sam); her paver invested A -> B, status S; a road spend to the host (he applies it to his paver and pays it)`. |
| `world_sync 21 <n>` | | Round 45 (M10 G80 phase B), hidden runs, host only: the guest's next `n` road devotes are refused as "his game does not take road contributions now": `[world] test: the guest's next n road devote(s) are refused (as his game not taking them)`, then `[world] host: the guest's road contribution (spend #k, ...) on auto-paver id N road R REFUSED: ... (test: world_sync 21); nothing applied`. Her side: `[kit] guest: road contribution (spend #k, auto-paver id N) REFUSED by the host: ...; native info log: "Road contribution not taken by <host>'s world: ..."` and the `[nativeui] post` of that line. |
| `world_sync 30 <n>` | | Round 44 (M10 G79), hidden runs, host only: the guest's next `n` builds are refused (REJ `disabled`): `[world] test: the guest's next n build(s) are refused`, then `[world] host: test: the guest's build #k is refused (world_sync 30; m more)`. Her side: `build #k REFUSED by the host`, then her refund step (`given back in her sandbox`, `nothing given back (...)` or, for a dev build, `a dev build took no tool from her`). |
| `world_sync 31` | | Round 44 (G79): our build tools now, read only: `[world] tools: PCC p, ladders l, climbing anchors a (n pieces)` (Sam's pieces by NameCode; the refund and the pick-up evidence read the same list). |
| `dev_build` | `<type> <anim 0/1> [m ahead, default 8]` | A structure in front of Sam through the game's own queue (InitInfo, NewId, owner, +0x645 and +0x623 with anim, the printer at the structure), always offline. Player types: 3 safe house, 6 postbox, 9 watchtower, 12 catapult, 15 generator, 18 timefall shelter, 31 bridge 30 m, 34 bridge 45 m, 41 chiral bridge, 44 jump ramp, 22 zipline (W4). On the guest: the record goes through the EnqueueInfo detour like her PCC commit (held) and a dev GBUILD asks the host. |
| `dev_ladder` | `<length m, 0 = 9.65> <mode 0/1> [m ahead, default 3]` | W3. A ladder (type 25) as the player's commit places one: InitInfo, level, the durability from the ladder config (+0xA0[level]), +0x578 mode, +0x57C / +0x580 lengths, +0x623 / +0x645, then **the game's own placement check** 0x142C38200 (the build preview's): it snaps the transform and fills the geometry; the first of Sam's front at a few distances and turns the game accepts is taken (`[world] dev ladder: the game's placement check accepts try N ...`), else the action fails (a spot the check refuses is removed by the ladder's own re-check a moment later). Offline; on the guest a dev GBUILD as `dev_build`. |
| `dev_rope` | `<length 1..30 m> <level 0..2> [m ahead, default 3]` | W3. A climbing anchor with its rope (type 28): as `dev_ladder`, with +0x578 length, +0x57C direction (0, 1, 0: the rope ExportInfo's default) and +0x588 longest 30 m. Needs an edge (the check refuses flat ground): `goto -1153.4 338.0` (the 100% save has an online rope there) works. |
| `dev_build_remove` | `<id or 0> [1 dismantle / 0 the removal bits / 2 the removal bits for the nearest too]` | 0 = the nearest shared structure, a dismantle (RemoveManually, through the detour: the guest sends REMREQ) unless the second value is 2 (round 44 G79: the removal bits, so a structure at durability 0 is classed `decay` on the host). |
| `dev_build_decay` | `<id or 0> <seconds>` | Host / solo: the structure's timefall durability (cp+0xD8). W4: a shared ladder's / rope's too; the host's DUR carries it to the guest. |
| `dev_build_mats` | `<id or 0> <0 materials / 1 repair> <share or units>` | W2. The terminal's commit without the UI or the inventory. Materials: `<share>` (0 < f <= 1, default 1) of what the next level still needs, through AddOwn (our detour: on the guest it goes to the host as MATS), then, at Status 0, the terminal's QueueLevelUp (through the detour: swallowed on the guest, the host's call). Repair: `<units>` (default 10) of the material that repairs this type most (config +0x210), the repair commit's durability step (cp vt+0x140) and AddRepair. Log `[world] dev contribution: id N (hid H, type) level L: materials ... -> status S[, level-up requested ...]` / `[world] dev repair: ... -> durability A -> B s`. |
## Dev tools (`dev_*`; `session.ini dev_tools=1`, the launcher's Debug page "Dev tools"; always on in hidden runs)

Spawning, world control and player cheats for play-testing and for hidden scenarios. Code: `native/mod/dev_tools.{hpp,cpp}`
(`st::dev`), the rules in `native/mod/dev_rules.hpp` (unit-tested by `st_dev_rules_tests`), the vehicles in
`native/mod/vehicle_share.cpp` (`DevSpawn`, `DevRemove`, `DevRepair`). In game: the debug menu's **Dev tools** tab (F9; mouse
and pad), on the host and on the guest. Every tool is one debug action, so scenarios use the same calls as the buttons.

### The real-save rule (`dev_rules.hpp` `Decide`)

| Tool class | Tools | Solo / echo, or host with `host_save=0` | Host, `host_save=1` | Guest, `host_save=1` |
|---|---|---|---|---|
| player | refill, god mode, infinite ammo, places, teleports | any save | any save | yes |
| world | weather, MULEs / BTs, boots, chiral crystals | sandboxed save only (that world only) | sandboxed save only, the host's world only | its own world only (a copy of the host's save, never kept) |
| vehicle spawn | `dev_vehicle` | sandboxed save only | sandboxed save only; shared with the guest (M2) | asked of the host's game, which spawns it only when **its** dev tools are on and **its** saves are sandboxed |
| vehicle edit | remove, repair | sandboxed save only | sandboxed save only (a removal reaches the guest) | refused: shared vehicles live in the host's world |

"Sandboxed" = `automation::SavesRedirected()`: the launcher's Local test (and Play with test save), a hidden run, or a co-op
guest. The online host with `host_save=1` plays on its real saves, so there every world tool is refused with
`refused: this game plays on its real save and this changes what the save keeps (use the launcher's Local test with a test
save)`. The page shows each class's state (green / amber with the reason) and greys its buttons. A guest's dev vehicle
request carries `vwire::ReqReason::dev` (3) in the SVM1 request; the host logs `[vshare] host: the guest's dev request #N
refused: refused by the host: its game plays on its real save` (or `... its dev tools are off`) and sends a refused result
(the guest's "could not summon" notice). A v0.18 host's decoder refuses reason 3 outright: nothing spawns.

### Actions

| Action | Numbers | What it does (proof run) |
|---|---|---|
| `dev_status` | `0` | Logs `[dev] status: <class> tools: allowed / <reason>` for the four classes, `[dev] status: time of day: allowed / <reason>` (the Player tab's time rows: the real-save rule; round 42 also the guest under weather sync) and `[dev] status: heal: allowed / <reason>; teleport to partner: allowed` (round 42 G66). `1 1` / `1 0` (hidden runs) acts as if this game played on its real save / back. `2 [tab]` (hidden runs) selects the open menu's Dev tools tab, or tab 1..5 (round 42: `2 2` the Player tab). `3 <m>` (hidden runs) puts Sam m metres up (fall tests). |
| `dev_vehicle` | `kind variant [m]` | A vehicle `m` metres ahead (default 8, 3..40): the game's spawn `0x142F830A0(R, record, xf, 1, 0, 0)` with a fresh record `rec0 = kind | variant << 6`, `rec2 = 0`. Refused when that kind's pool has no free unit (the game would evict a vehicle the save holds). 2.5 s later `[dev] vehicle check: new <kind> 0x<id>, unit variant N (asked N), entity ... +0x4C8 N`. All 14 pairs proven in `20261120-041615-dev-tools-solo`; host-shared and guest-asked in `20261120-041914-two-games-dev-tools`. |
| `dev_vehicle_remove` | `[m] [1]` | The game's removal bit (`unit+0x198 |= 0x2000`) on the nearest vehicle within m (default 15) nobody is on; with `1` the newest dev vehicle instead (the page's "Remove last spawned"). "Nobody" includes the partner on the host of a shared-vehicle session: a vehicle the guest drives (the host game's rider field stays empty, the guest drives it through the mod) or rides is skipped (the shared-active set's riding mark, or vdrive's follower for the partner); "last" on it is refused with `the partner is on it`. |
| `dev_vehicle_fix` | `[m]` | Repair and recharge the nearest vehicle within m (default 10), ridden or not: the game's own race-reset sequence (`0x142D6ED80`): vt `+0x118` Repair (per kind), battery `B = [e+0x898]`, `B+8 = B+0xC`, `0x142F5A260(B)`, `B+0x34 = 0`. Proven: the garage roadster's life 8271 -> 12500 (`20261120-035314`). |
| `dev_refill` | | `RecoverFull` body `0x142738940(Sam, 0)` (the export `0x1426E6F50` passes flags 0): health, stamina, battery, the BB, paint / frost. Status, equipment and parameter objects (`Sam+0x54E0`, `+0x54C8`, `+0x54C0`) are checked non-null first. Stamina 942 -> 1000 in `035314`. |
| `dev_god` | `0 / 1 / 2` | The retail `DebugSettings` (`[0x147BE6A50]`, RTTI checked) `+0x24` EGodMode: 0 off, 1 on, 2 invulnerable. Restored by `dev_god 0`; the game never saves it. **Not a fall guard**: a 40 m fall killed Sam with 1 and with 2 (`035314`, `041615`: health 0, knot space): a fatal fall is not a damage message. |
| `dev_ammo` | `0 / 1` | `DebugSettings +0x28` infinite ammo (read by the weapon code at `0x1435BD545`). |
| `dev_weather` | `0` clear, `1` timefall, `2` heavy, `3` the game's mix | `SetForecastTypeOfRegionDirectEx 0x142E1FE20(area, region, type)` for the 64 regions of the current area (types 6 SunnyOnly, 3 RainyOnly, 5 HeavyRainOnly, 2 Average), then `ResetForecastTime 0x142E1FC80(1)`: the sky follows within seconds (rain and Sam's hood in `041615` 04, clear in 05). Without the reset nothing visible changed in 9 s (`035801`). |
| `dev_enemies` | `1` / `2` / `3` | 1: `ResetAndResurrectAllMulesByMissionChange` (`0x142B64420`): every killed MULE and terrorist (one manager, 150 members in the 100% save) comes back at its camp. 2: `RemoveAllMulesFromWorld(0)` (`0x142B645F0`). 3: `ResetAllGazers` (`0x1429A7220`): the BT fields start again. There is no "spawn an enemy here" in the game: go to a camp or a BT area with the place list. |
| `dev_places` | | The current area's delivery points (`DSMissionSystem [0x147C0AFF8] +0x78820`: `Array<Ref<DSDeliveryPointInfoResource>>`, u32 count, u32 capacity, data at `+8`; entry RTTI checked; `+0x68` area, `+0x6A` type, `+0x70` DeliveryPointLocatorId, `+0x78` order, `+0x80` transform), nearest first, to the log with their kind (delivery base, prepper shelter, safe house, post box, MULE post, place) and locator id. The name is the entry's own localized text (`DescriptionText +0x20`, the text pointer inside the LocalizedTextResource, cut at the length stored after it: the text is not always zero-terminated), read at runtime (nothing shipped); without one, the type's name from the game's `EDSConstructionPointType` RTTI. Area 200 of the 100% save: Mountain Knot City, the preppers, MULE camps, terrorist camps, Distribution Center North of Mountain Knot City, Lake Knot City ... (more than 64; the page lists the nearest 64). |
| `dev_place` | `n [kind] [mode]` | Sam beside the n-th nearest place (of `kind`: 0 any, 5 post box 5-7, 20 MULE post, -1 delivery base, else that type), facing it, through the `dev_goto` tracker (`waitworld <s> goto`). Delivery bases, prepper shelters and safe houses (types 0-4, `devrules::LandsOnOwnPoint`) land on the place's own point, the terminal, as before round 18 (the game pushes Sam out of it): the ring below, at the structure's height, went into the terrain the knot cities are dug into and Sam fell through the ground (v0.32.0). Until round 18 he was put on the place's own point, the structure's origin: inside a post box or MULE post he could not walk out (the control in `20261124-183622-place-teleport`: the pads moved him 0.49 m / 0 m). Now (`devrules::PlanLanding`): the place's construction point (DSConstructionPointManager `0x147BF4960` live list `+0x56A258` / `+0x56A260`: the one whose id (`cp+0x30`) is the place's locator id (`+0x70`) within 10 m, else the nearest of the same type group within 3 m; `cp+0x468` transform, `cp+0x90` config, its RTTI name checked) gives the stand point, the game's own `GetConstructionPointFrontAccessTransform` math (cp pos + offset x its rows, config `+0x2D0` TerminalFrontAccessOffset), used when 0.8-12 m from the construction point and within 4 m of its z; else a ring around the construction point (the place when none was found) at the config's box half-extent (`+0x50` / `+0x60`, when 0.05-50 m; else 1.5 m for post boxes / MULE posts, 4 m for others) + 1.2 m: +forward, -forward, +right, -right at its height (PlaceOn mode 1), last +forward at twice that on the topmost ground (mode 2). **In practice the ring is the landing**: all three configs measured report TerminalFrontAccessOffset (0, -0.70, 0) (MULE post, zip-line, terminal), 0.7 m, under the 0.8 m minimum (and behind the origin, inside a post's box). A candidate where Sam falls (more than 5 m below its height: a slope steeper than the probe's 2.5 m, or a drop) is placed again once (far places: the ground streams in), then the next candidate (`[dev] place N: Sam fell again ... trying <next>`). Once settled Sam is checked against the box (shrunk 0.1 m, his body 0.9 m up) and against the boxes of the post boxes, MULE posts and structures of the place's own kind within 10 m (a neighbour: a second post box, a player-built one; bigger structures such as shelters or bridges are not checked: Sam may stand inside their boxes): inside one, the next candidate (`[dev] place N: Sam in <box> after <rule> ... trying <next>`); none left: `INSIDE`, and Sam is put back where he started (the goto fails: `... Sam is back where he started`). The menu shows the goto's outcome under the Teleport to place button. Measured (`20261124-183622-place-teleport`): the MULE post's `DSMulePostConstructionPointConfig` offset (0, -0.70, 0) (0.7 m: too close, so the ring), box +-0.70 x +-0.70 x -1.00..2.50, Sam 1.3 m away by the post box ("Unlock Postbox" shown), pads 8.15 m / 6.02 m; a zip-line (`DSZiplineConstructionPointConfig`, box +-2 m) 2.6 m away, pads 5.98 m / 7.06 m (run `183005` needed the second candidate: the game pushed Sam into the box); South Knot City (`DSTerminalWithSHConstructionPointConfig`, box FLT_MAX: unusable) the ring at 5.2 m, no box check. The place's locator id equals the construction point id (590, 2103, 232). `mode` (hidden runs on a sandboxed save only): 1 the old landing on the place's own point (the control); 2 the structure's own point as the first candidate, so the box check must move Sam to the next one (the retry path, `place-teleport`). Area 200 of the 100% save has no post box place (types 5-7): the post box path is the same code, not run. Only within the current area: the game has no cross-area teleport (story points: test saves, docs/sandbox-and-local-test.md). |
| `dev_marker` | `0` / `1 e n` | Map markers: 0 logs them (`[dev] marker C0: id 7 at (...), 175 m, on the ground` / `the terrain height, the game's raycast pending` / `ground snap pending`, `area 200 (newest)`); 1 (hidden runs on a sandboxed save only) adds one e m east and n m north of Sam through the game's own add ("Teleport to map marker" above). |
| `dev_items` | `1` / `2 n` | 1: `RecoverOrSupplyShoes` body `0x142744B40(status, 0, 1)` (new or repaired boots). 2: `AddChiralCrystalCount(n)` (`0x1426E6530`, default 100; 18753 -> 19253 in `035314`). |
| `dev_goto` | `x y [z]` | Sam anywhere in this area (sandboxed saves only: world class), then the ground (docs/dev-tools.md "Go anywhere"). z 0 / left out: the topmost ground (PlaceOn mode 2 at the ray centre 500); else PlaceOn mode 1 at z + 0.5. Refused while the placement gate is shut (on a vehicle, a load, a menu). Every tick `devrules::GotoAdvance`: within 25 m of x, y (a place's point inside a terminal: the game pushes Sam out, 3.5-8.3 m seen) and 5 m of z, playable and still for 1.5 s: `[dev] goto #n: settled at (...) after N s (k placement(s))`; more than 5 m below z: placed again (at most 4, 1 s apart); 25 s: `NOT settled`. The scenario's `goto` and `waitworld <s> goto` wait for it. 7 places up to 4 km apart in `20261121-084610-goto-places`. |
| `dev_give` | `g` / `0 code [count]` | Round 22 (world class: sandboxed saves only; `session.ini dev_give=1` default, `dev_give_max_kg` 30 (1..200), `dev_give_per_frame` 4 (1..16), `dev_give_slot` 1 (0..31)). Gives Sam gear through the game's own `CreateAndAddBaggageToPlayer(code, 1)` ("Dev give" below): `1` weapons, `2` throwables, `3` tools, `4` equipment, `5` supplies, `6` late (hematic grenade handgun, sticky gun, maser gun, gravity gloves, quadruple rocket launcher), `7` custom (the hematic long guns); `0 <code> [count]` one listed code 1..5 times. The page's **Give ...** buttons (Items section). Logs `[dev] give <g>: n requests (... kg, budget 30 kg, 4 a tick), n skipped`, then `[dev] give <g>: n added, n skipped (why)` and 3 s later `[dev] give <g>: k/n arrived` (new baggages of those list items in the baggage manager). Proven in `20261125-130606-dev-give-solo`: weapons 8/8, supplies 6/6, Blood Bag 2/2 on Sam, his carried slots 9 -> 17 -> 25. |
| `dev_cargo` | `op [n] [count]` | Round 37 (G27; world class: sandboxed saves only; dev_give's switch `dev_give` and budget `dev_give_max_kg`). Delivery cargo on Sam and back ("Dev cargo" below): `1 <n> [count]` list entry n (1..7) 1..4 times, `6 <code> [count]` a listed NameCode, `2` drops the newest given piece Sam carries, `3` picks the nearest given piece within 10 m up, `4` status, `5` the game's cargo catalogue (read only), `7 <percent>` (round 40 G55) wears the newest given piece on Sam to percent of its contents life and coating, `8 <1 body bag | 2 bomb | 3 living cargo> [n]` (round 40 G51-G53) gives the n-th story cargo list item of that kind, `9` (round 40 G52) deletes the newest given piece on Sam with the game's DeleteBaggage (a stand-in disposal), `10 <code> [1]` (round 43 G69) remembers the highest piece Sam holds with that NameCode (a seed's order cargo) so `2` can drop it (GitHub issue #31: with `1`, the nearest piece of that NameCode lying on the ground, no holder, within 10 m of Sam, so `3` picks a save's lost cargo or material piece up), `3 1` picks up at any distance, `11 <material 1 resins \| 2 metals \| 3 ceramics \| 4 chemicals \| 5 special alloys> [n]` (round 45 G80 phase B) gives the n-th raw material list item of that kind (ascending NameCode: its list item's +0x40 material descriptor is a DSGameRawMaterialtListItem with that +0x48 index) through dev_give's CreateAndAddBaggageToPlayer (`[dev] cargo material: metals 1 of 22 (code 28921446, 20.0 kg) picked from the game's list ...`; in story-pack the piece holds 200 metals). Logs `[dev] cargo <name>: k/n arrived`, `[dev] cargo drop: piece #i: ... : on the ground | NOT dropped`, `[dev] cargo pick-up: piece #i: ... : on Sam | NOT picked up`. Proven in `20261203-225142-dev-cargo-solo`: one Normal M case (15 kg) on Sam, on the ground (entity index 123, the game's own "Carry on Back" prompt), on Sam again. Delivery at a terminal is not proven (below). |
| `dev_gameover` | `[reason]` | Round 38 (G32; world class: sandboxed saves only). The game's own GameOver request (`0x1433C9A60`: type 1, reason 13 by default as a voidout's, no mission): the Game Over screen follows ("dev_gameover" above; `two-games-guest-gameover`, `20261204-011014`). |
| `dev_faint` | `[x y [z]]` | Round 38 (G35; world class: sandboxed saves only). The game's own Faint request (`0x14341F3D0`, flow record 5): Sam faints (gs bit 14) and wakes at `x y [z]`, else at the game's own wake point (`0x14269B150`); the loading screen after a long move is accepted for the hidden player ("dev_faint" above; `two-games-host-faint`, `20261204-015347`). |
| `dev_fasttravel` | `[id] [1]` | Round 41 (G57; world class: sandboxed saves only). The game's own fast travel (`DSMissionLogicCommand FastTravel 0x1433C9A10`, flow record 8: gs bit 12, Sam put at construction point `id`, else the nearest base / shelter of this area more than 1 km away whose point has a private room; the point looked up first). From the open world it stays black in `PrivateRoom|FastTravel|Setup` (runs 20261204-155036, -160842), so it is refused without the `1` ("dev_fasttravel" above; `two-games-fasttravel-follow`). |
| `dev_kill` | `[h]` | Round 38 (G31; world class: sandboxed saves only). Sam's health to 0 through the game's health setter `0x1427400F0` (flag 1: no mission damage stat): he dies, the game's PlayerDied / Seam follow ("dev_kill" above; `two-games-guest-down-open`, `20261204-003528`). Round 38 (G36): `h` > 0: his health to `h` (a damage below the current value; he lives; its partner status test was reverted with that display). |
| `dev_boots` | `0` / `1 p` / `2 0/1` / `3 t` | 3 (round 6 T3; sandboxed saves only): equip boot type t (EDSPlayerShoesType 0..10: 0 barefoot, 2 sole grass, 3 porter, 4-6 all-terrain Lv1-3, 7 mule, 8 terrorist, 9 chiral, 10 reflect) with the game's `SetShoesForcibly` `0x1426E7430` (the request byte status `+0x3B8`; the status tick `0x14273251B` equips it): `[dev] boots: SetShoesForcibly(t) requested (worn type now n; ...)`, then `[boots] our boots' ArtParts: 32, shown <hex>` (the shape: docs/real-partner-body.md section 30.2). 0: the boots' durability to the log. 1: set it to p % (sandboxed saves only): `SetShoesLifeByRate`'s body `0x142741860(status, p/100, 0)` with Sam's status `[Sam+0x54E0]` read and checked first. 2: a `[dev] boots meter: ...; +x in 1 s` line every second (hidden tests: the passenger's boots). The durability is two parts (the setter `0x142741720(status+0x320, v)`): the first `+0x334` (200) points at `+0x33C`, the rest at `+0x32C` up to `+0x330` (3400); 40 % = 1440 of 3600 (`20261121-084433-spawn-showcase`: 200 + 926.6 before, 200 + 1240 after). Refused without worn boots (`+0x368` empty: the game's setter would do nothing). |

Time of day and teleport to the partner are the existing actions (`set_time_of_day`, `teleport_to_partner`); the page has
buttons for them (Dawn / Noon / Dusk / Night). The time buttons sit under the world tools' gate with the weather (greyed on a
real save), and the action itself refuses on a real save from every tab ("Time of day" above).

### Dev give (`dev_give`; round 22; `session.ini dev_give`, `dev_give_max_kg`, `dev_give_per_frame`, `dev_give_slot`)

Code: `native/mod/give_rules.hpp` (`st::giverules`: the allow list, the groups, the plan; unit-tested by
`st_give_rules_tests`), `native/mod/dev_tools.cpp` (`Give`, `GiveTick`). Every weapon and piece of gear is a DSBaggage2 named
by a u32 baggage name code. Only the 79 codes of the allow list are ever given: weapons, throwables, tools, equipment and
items, with their weights. Refused: any other code (`not on the verified list ...`), the 70 catalogue special entries
(vehicles, upgrades, unlocks: `a catalogue special entry ...: never given`) and the Revolver (a story item). A press is planned
against a weight budget (`dev_give_max_kg`, default 30 kg; each group fits): what would go over it is skipped and named in the
log (`over the 30 kg budget: <item> (<kg>)`). At most 16 requests a press, one press at a time. A code this game's catalogue
lacks is skipped (`not in the game's baggage list: <item>`). Same gate as the other world tools (sandboxed saves only;
`dev_give=0` turns it off).

| Group | Items |
|---|---|
| 1 weapons | Handgun Lv2, Anti-BT Handgun Lv2, Assault Rifle Lv3, Non-lethal Assault Rifle Lv3, Shotgun Lv2, Riot Gun Lv2, Bola Gun Lv2, Grenade Launcher (29.7 kg) |
| 2 throwables | grenades (9.5 kg) |
| 3 tools | Ladder, Climbing Anchor Lv2, PCC Lv2, Repair Spray x2 (19.2 kg) |
| 4 equipment | Power Skeleton Lv3, Armor Plate Lv4, Power Gloves (8.6 kg) |
| 5 supplies | Blood Bag x2, Bridges Boots Lv3, Spare Magazine x3 (3.3 kg) |
| 6 late | Hematic Grenade Handgun, Sticky Gun, Maser Gun, Gravity Gloves, Quadruple Rocket Launcher (28.6 kg) |
| 7 custom | the hematic long guns (24.0 kg) |

How (O observed in the binary, I inferred, U unknown):

* [O] The `CreateAndAddBaggageToPlayer` thunk `0x142CD1440` (`E9 1B 56 00 00`) jumps to the body `0x142CD6A60(u32 code, u8)`.
  The body builds a 0x90-byte request (`+0` type 3, `+4` the code, `+8` 0x1FFFFF, `+0x10` the u8) and pushes it with
  `0x142C2A9C0` onto the baggage manager's request list (`[0x147BF4968] +0x46D9F0`: count, capacity, data `+8`). No lock and
  no null check of the manager: the mod calls it on the game thread only, after reading the manager.
* [O] The list is consumed by `0x142C95530` (reads `+0x46D9F8` / `+0x46D9F0` at `0x142C95564`); the spawn path takes the
  manager's critical section (`+0x46DB80` / `+0x46DB08`). [I] The baggage appears on Sam (or beside him when he is full) a
  few frames later.
* [O] Each code is looked up first with `GetBaggageListItemByName` `0x1433C8CE0` (`mov rcx,[0x147C0DD98]`, jump to
  `0x143439DF0`, a read-only crc32 hash map: entries `+0x158`, 0x18 bytes, key `+8`, value `+0x10`); the list item's RTTI
  name must be `DSGameBaggageListItem`. [O] Its name code is at `+0x34` (`+0x30` 0) for all 11 items given in
  `20261125-125658`.
* The u8 (`dev_give_slot`, default 1): [O] the consumer compares it with a holder's kind byte (holder `+1`) and turns 12 into 1.
  [O] 0 made the baggages at the world origin (1187 m from Sam), unheld, `+0x21` 1 (`20261125-125658-dev-give-solo`); Sam's
  carried slots did not change. [O] 1 put them on Sam: `+0x21` 2 (his carried items' value), a holder, 1.3-2.6 m from him,
  his carried slots 9 -> 17 -> 25, the ladder and guns on his pack in the screenshot (`20261125-130213`, `130606`). [U] The
  other kinds. [U] What happens at Sam's weight limit (the budget keeps a press under 30 kg).
* The check, independent of the call: the baggage manager's array (`[mgr] +0x20 + i*0x240`, i < 7832; `+0x21` in use [I],
  `+0x28` list item, `+0x38` position, `+0x90` holder) is scanned before the press and 3 s after it (retried each second up
  to 20 s): `[dev] give <g>: k/n arrived (new baggages of those list items after 3 s)`, each with its `+0x21` byte, its
  distance from Sam and its holder.
* Scenarios: `dev-give-solo` (the scenario parser took numbers up to 1e9 until round 42; since G62 an action's numbers reach
  the full u32 range, 4294967295, so any NameCode can be given with `dev_give 0 <code>`; a refused action fails its step, so the refusals are unit-tested and the scenario reads the gate with
  `dev_status`). The RB hold in it did not open a weapon wheel (the screenshot shows Sam's pack); the menu screenshot shows
  the Dev tools page's top.
* Pacing: `dev_give_per_frame` calls a tick (default 4). A fault in either call turns give off for the run
  (`[dev] give: CreateAndAddBaggageToPlayer(<code>) faulted; give off for this run`).

Byte checks (feature `give`): the thunk `0x142CD1440`, the body's prologue `0x142CD6A60`, the request build and push call
`0x142CD6ACF` (manager global RIP target `0x147BF4968`, checked at `0x142CD6AD3`), the push `0x142C2A9C0`, the consumer's read
`0x142C95564`, the lookup thunk `0x1433C8CE0` (RIP target `0x147C0DD98`, checked at `0x1433C8CE2`) and its body
`0x143439DF0`. A mismatch turns give off (`Off (game build differs): give: <site>`) and greys the buttons.

### Dev cargo (`dev_cargo`; round 37; roadmap G27; dev_give's `session.ini` keys)

Code: `native/mod/dev_cargo_rules.hpp` (`st::devcargo`: the allow list, the refusals, the ops, the plan, the drop and pick-up
choice; unit-tested by `st_dev_cargo_rules_tests`, 177 checks), `native/mod/dev_tools.cpp` (`CargoCmd`, `CargoTick`, and
`StartGive` / `GiveTick` shared with dev_give). Hidden scenario: `tools/testenv/scenarios/dev-cargo-solo.txt`.

* **Give** (`1 <n> [count]`, `6 <code> [count]`): the same byte-checked `CreateAndAddBaggageToPlayer` as dev_give, 1..4 pieces a
  press within `dev_give_max_kg`. Only the 7 NameCodes of the allow list are created: the orders' own cargo read from carriers
  in the round 37 cargo probe (story pack points 10, 11, 13): 1 Order 1 cargo (Normal M, 15 kg; in game "Smart Drugs"), 2 Order 2
  cargo (Normal S, 1.5 kg), 3 Order 5 cargo (Normal S, 5 kg), 4-6 Order 1 cargo A-C (Normal S, 1.5 kg); and (round 40, G54) 7 the
  catalogue's ToxicGas example 1634533454 (case 18, volume 3, 30 kg: drawn as model 30 PoisonGas). The catalogue's SmallDelicate
  example is not listed: given the same way it lands in the world, not on Sam. Refused: code 0, dev_give's
  gear (`personal gear ...: dev_give gives it, not dev_cargo`), the catalogue's special entries, the Revolver, any other code.
  The game's own list item is then checked too: attribute `+0x3A` 0 (not Personal) and a delivery case `+0x3B`
  (`cargorules::DeliveryCase`), else the piece is skipped. The new pieces (their baggage array index) are remembered, up to 16.
* **Drop** (`2`): the newest remembered piece that is on a holder within 4 m of Sam (and a holder kind the game's place step
  takes) goes through `AddBaggageToTemporaryList(index)` `0x142CD1380` and `PlaceTemporaryListBaggagesAroundPlayer(1)`
  `0x142CD16F0` (body `0x142CD8F90`, step `0x142CD9070`). The u8 must be 1: the step skips a held piece (`+0x80 == 1`) when it
  is 0 (`0x142CD9107`), which is why shots 6's drop with 0 never left Sam. Refused while the game's temporary list
  (`[mgr] +0x46DDA8`) holds anything or its place flag (`+0x46E0D9 & 0x20`) is set. Checked 1.5 s later.
* **Pick-up** (`3`): the nearest remembered piece not on a holder within 10 m, whose `+0x21` is 1, 2 or 8, goes through
  `AddBaggageToPlayerByGameActorId(index, dev_give_slot, &zero GGUUID, 0)` (thunk `0x142CD1360`, body `0x142CD6400`: a type 1
  request; the consumer finds the piece by the id's low 13 bits at `0x142C95B2B`). Checked 1.5 s later.
* **Wear** (`7 <percent>`, round 40 G55): the newest remembered piece on Sam (held, within 4 m) gets its contents life
  (`+0x34`) and coating (`+0x30`) set to percent (1..100) of its list item's ContentsDurability (`+0x54`) and CaseDurability
  (`+0x58`): what a fall or timefall would do, for the cargo condition sync. Only after the game's two rate getters
  (`0x142CD1FE0`, `0x142CD1F90`) byte-check. Logs `[dev] cargo wear: piece #837 (Order 1 cargo ...) to 60%: contents life
  900.0 -> 540.0 of 900, coating 900.0 -> 540.0 of 900; this world only`; refused with no piece on Sam or no durability.
* **Story cargo** (`8 <kind> [n]`, round 40 M6 G51-G53): the n-th (1..64, ascending NameCode) list item of the game's own
  baggage list that is that kind (`cargorules::StoryOf`: attribute 0 and case 6 = body bag, case 16 = living cargo, contents
  byte `+0x3C` 3 = bomb), given like `6` (one piece, outside `dev_give_max_kg`; the allow list does not apply, the kind check
  replaces it). Logs `[dev] cargo story: living cargo 1 of 7 (code 11886701, 28.0 kg) picked from the game's list`, then the
  give's own lines. Run `20261204-145740`: living cargo (28 kg) and a bomb (80 kg, case 1 volume 3) land on Sam; run
  `20261204-145322`: a body bag (55 kg) does not: the game left it 1262 m from Sam on no holder (as the SmallDelicate example
  before it) with a 0.3 s `Loading|SystemPause` flash; `3 1` (any distance) is the next try, not run.
* **Dispose** (`9`, round 40 G52): the newest remembered piece on Sam (held, within 4 m) is deleted through
  `cargostrip::DevDelete` (the game's own `DeleteBaggage` export, the same byte checks and `__try` as the G50 strip). Logs
  `[dev] cargo dispose: piece #1117 (living cargo 1 of 7 ...) deleted with the game's DeleteBaggage; this world only`. How a
  hidden run makes a "disposal" for ORD1's story cargo (the guest's 'disposed' line) without an incinerator or a tar belt. A
  slot the game reuses for a later give is remembered as the new piece (fixed after run `20261204-145740`, whose second
  dispose was refused: the bomb took the deleted living cargo's slot #1117).
* **Dispose story cargo** (`9 1`, round 40 review): the story-cargo piece Sam holds (a body bag, a bomb or living cargo,
  attribute 0; the highest baggage index), whoever made it: a story seed's piece too, not only one dev_cargo gave
  (`cargostrip::HeldStory`). Logs `[dev] cargo dispose: piece #n (body bag, code c, held by Sam) deleted ...`. The seed
  scenarios two-games-cargo-body-bag / -bomb use it.
* **Adopt** (`10 <code>`, round 43 G69): the highest piece Sam holds with NameCode `code` (a story seed's order cargo, not
  one dev_cargo gave) is remembered as the newest given piece, so `2` drops it: `[dev] cargo adopt: piece #34 (NameCode
  709475486 = 0x2A49BC9E, held by Sam) remembered: ...`. Nothing in the world changes. Used by `two-games-handover`.
* **Pick-up at any distance** (`3 1`, round 40 G51): as `3` without the 10 m limit (the add-by-id request is not a proximity
  action); for a given body bag the game put far from Sam. Not run yet.
* **Status** (`4`) logs each remembered piece: `+0x21`, held, holder and its kind, distance, entity index. **Catalogue** (`5`)
  reads the baggage list map (`[0x147C0DD98] +0x158`, 0x18-byte entries): in the proof run 1720 list items, 425 Personal; case 0
  1195 (395 volume M), case 1 56, case 17 3, case 18 24, and cases 6 and 16 (not delivery cases). Round 40 (G54): also each case by
  volume with an example and the model the game draws it with (`[dev] cargo catalogue:     case 18 volume 3: 24 items, e.g. code
  1634533454 (30.0 kg, contents 0) -> model 30 'PoisonGas'`), and the Personal items by case (`case 0: 245, case 2: 47, case 4:
  58, ...`). No Delicate (case 13) item exists outside Personal. Round 40 (G51-G53): also the story cargo of each kind with up
  to 8 examples and their model (`story cargo body bag: 10 item(s), e.g. 506360244 (case 6 vol 4 contents 0, 45.0 kg) -> 31
  'DeadBodyBag'`; `bomb: 2 item(s), e.g. 1142789921 (case 1 vol 3 contents 3, 80.0 kg) -> 22 'BombBarrel'`; `living cargo: 7
  item(s), e.g. 1382690150 (case 16 vol 2 contents 6, 28.0 kg) -> 3 'NormalLarge'`) and the chooser's per-NameCode model
  overrides (manager `+0x46DFB0` count, `+0x46DFB8` entries; the wrapper `0x142C5ACC0` byte-checked first): 0 entries on
  complete-100.
* Proof (`20261203-225142-dev-cargo-solo`, complete-100 save, PASS, saves unchanged, 0 game-server writes): `#837 +0x21 2, held 1,
  holder kind 1, 1.5 m: on Sam` -> drop -> `+0x21 2 -> 1, held 1 -> 0, holder -> 0, 0.7 m from Sam, entity index 123: on the
  ground` (the screenshot shows the case on the floor with the game's "Smart Drugs / Carry on Back" prompt) -> pick-up ->
  `+0x21 1 -> 2, held 0 -> 1, holder kind 1, 1.5 m: on Sam`.
* **Not proven: delivery at a terminal.** A piece made by NameCode belongs to no order: the create request carries only the
  code, and the terminal's deliverable check (`HasCanDeliveryBaggage` `0x1433CE970`) goes by the order (mission id). So no
  terminal lists it for a standard delivery, and walking a terminal's menu in a hidden run would also need its own pad
  calibration. A delivery test needs an order's own cargo (an order started with `story_order`, or a story-library point that
  carries it), not dev_cargo.
* Byte checks (feature `cargo`; the give itself is feature `give`): `0x142CD1380` (RIP target the manager global, checked at
  `+6`), `0x142CD16F0` (jump to `0x142CD8F90`), `0x142CD8F90` (RIP checked at `+0x1D`), `0x142CD9107`, `0x142CD1360` (jump to
  `0x142CD6400`), `0x142CD6400`, `0x142CD6462` (the type 1 request; RIP checked at `0x142CD647F`), `0x142C95B2B`. A mismatch
  turns cargo off (`Off (game build differs): cargo drop / pick-up: <site>`); a fault in a call turns it off for the run.

### Story tools (`story`, `story_load`; docs/dev-tools.md "Story tools")

Code: `native/mod/story_state.{hpp,cpp}` (`st::story`, ticked from `dev::Tick`), the rules in `native/mod/story_rules.hpp`
(`st_story_rules_tests`). The page's **Story** section (top of the Dev tools tab) shows the state line, the manual slots of the
sandbox (story points) and a Load button.

| Action | Numbers | What it does (proof run) |
|---|---|---|
| `story` | `0` | The story state to the log: `[story] summary: Episode 2 "Amelie" \| in progress: Order 6 (sub, id 65), Order 5 (main, id 60) \| main done 4/60 (highest Order 4, 1 started), sub done 0/37 \| crc 0x41CFDF14; facts: episode index -2, episode hash 0x...`. Read only (any session with the dev tools on). |
| `story` | `1` | Every main / sub order: `[story] mission id 60 Order 5 (main, episode 2): order started (2), state in progress (4)`. |
| `story` | `2` | The sandbox's manual slots with their `[Slot]` title and detail (`[story] slot manualsave13 (story library): Order In Progress: No. 5 ...`). |
| `story` | `3` | The load's gate here: `[story] load gate: allowed` or the refusal (scenarios check refusals with it: a refused `story_load` fails its step). |
| `story` | `4` | Round 39 (M5 G44): the world progress, read only. One line per place of the residents' list: `[story] place N: household id I, level L, points P` (level -1 means no friendship entry). Then `[story] world progress: stars S at P places (C connected), points N; Q-pid U units, J joined (K UCA); crc 0x... (H households listed)`. It reads the residents' friendship table `[0x147BFD948]`+0x18 and the Q-pid units `[0x147BFDFF0]` (docs/coop-session.md "World progress"). In a world only; off when its byte checks failed (`world progress OFF` in the story tools line). `20261204-061841-two-games-world-progress`. |
| `story` | `5 n` | Round 39 (G44), **sandboxed saves only** (`DecideJump`'s sandbox tier: dev_tools, redirected saves, never the guest; refused: `[story] level raise refused: <why>`). Raises place n's connection level by one (the `story 4` numbering; `n` 0 picks the first connected place below level 5). It calls the game's own `SetForceFirendshipOfHouseholdByGGUUID` `0x142F410A0`, which sets the level, raises the points to its threshold, and updates the terminal UI only when Sam is at that place's terminal. Logs `[story] level raise: place N (household id I): level L -> L+1, points P -> Q (...)` (a host_save host adds that the partner gets it with his next save) and `[story] level raise: world progress <before> -> <after>`. A host_save host's story follow then arms with low priority. A fault turns the raise off for the run. `20261204-061841-two-games-world-progress` (place 1: level 2 -> 3). |
| `story_load` | `n` | The game's own Load Game of `manualsave<n>` (`0x142636990(app, 1, n)` after the slot refresh `0x141A00DA0(0)` and the exists check `0x1426376E0`): in a world only, sandboxed saves only, never on a host-held save session's guest. Logs `[story] load of manualsave<n>: in the world after N s` and `[story] after the load of manualsave<n>: <state>`. A host with `host_save=1` offers the load to the guest (M1's in-world Load detection). `20261120-045106-story-points`, `20261120-044929-two-games-story`. |

The place list and the page's view are refreshed once a second on the game thread, and only while the world is played (Sam
awake, nothing loading, no stopping game event): `GetCurrentArea`'s slow path, called during a load, held the game thread for
200 s (runs `20261120-040412` / `040828`, the guest's load).

### Story jump tools (`story_save`, `story_area`, `story_order`, `story_order_id`, `story_scene`, `story_episode`, `story_cut`, `story_movie`; round 32; docs/dev-tools.md "Story jump tools")

Code: `native/mod/story_jump.{hpp,cpp}` (`st::storyjump`, ticked from `story::Tick`), the rules in `native/mod/story_rules.hpp`
(`DecideJump`, the area table, `OrderStartCheck`; `st_story_rules_tests`), the catalogue in `native/mod/story_catalogue.{hpp,inc}`
(generated from `tools/testenv/cutscenes.txt`, `demo-scenes.txt`, `movies.txt` by `tools/re/gen_story_catalogue.py`). Sandboxed
saves only (`story_rules.hpp DecideJump`: never on a real save, never on the guest of a host-held save; one exception since
round 39 G41: `story_order 2` on that guest in a hidden run with the guest lock on, the stand-in for her terminal delivery, which
the lock always refuses). The lab tier (`story_order 2`
and `4`) also needs a hidden run or `story_lab=1` in session.ini. Every write waits for the world gate: in a world, nothing loading
or saving (`0x1426303B0`), the area manager idle (`+0x4C` 0xFFFF, gs `0x20000000` clear), no cutscene (`roomoutfit::CutsceneState`: gs `0x40`
except the playable private room's PrivateRoom|Cutscene|StayPrivateRoom, gs Movie / InGameCutscene, or Sam bound to a
sequence), Sam free (`PlacementGate`; the order calls skip this one). When the world gate faults at run time every running job
is dropped once: `[story] the world gate is off: running jobs dropped (save yes|no, area .., order .., cut .., movie ..; movie
reference none held|kept)` (our forced activation cleared, the movie reference released unless the game still points at it). Rows on the Dev tools tab; buttons in the page's Story section.
None of these is proven in a game run yet: the probe scenarios `story-*` (`# select: probe`) are their first runs.

| Action | Numbers | What it does |
|---|---|---|
| `story_follow` | `0` / `9` | Round 32 D, story follow (docs/coop-session.md "Story follow"; `coop::StoryFollowCommand`). 0: the status to the log, `[coop] story follow: host: story follow on\|OFF (byte check); world #W; ARMED\|idle; target 0x..; queued ...; last offer #L; last read episode E, N completed, done crc 0x..` or `guest: story follow gate idle\|WAITING for save #L (<reason>); loaded world #W; last verify: ...`; round 39 (G42), the host also logs its follow save's own line `[coop] story follow: host: follow save idle\|WAITING\|off (story_follow_quicksave=0)\|OFF (this run)[, a request of ours in the game's hands] (K request(s), R refused; this wait: E order edge(s))` (docs/coop-session.md "Order changes and the host's follow save"; the follow save itself has no action: it runs in play); round 39 (G43), the guest's gate line adds `; cap countdown running` while the 10 s countdown after the wait cap runs, and the guest logs `[coop] story follow: guest: combat reason on\|OFF (byte check) (combat C, BT catcher B); wait cap N s, countdown 10 s` (the game's in-danger flags +0x60F / +0x60E). 9 (hidden runs, host): a fake story change, a salt in the trigger's key (STORY keeps the real story): `[coop] test: a fake story change (#K): the trigger sees the story's key change at the next read; the next save is offered`. Refusals: `story follow: no host-held save session ...`, `story follow is off (story_follow=0)`, `story follow 9: hidden runs only`, `story follow 9: host only`, `story follow 9: story follow is not on here`. |
| `story_save` | `[type]` | 1 (default) a manual save, 4 an autosave of this world, once Sam stands 3 s (save_guard's `CallCreateSave`, the game's `DSCreateSaveGame`). `[story] save here: type 1 requested (episode E, area A, crc 0x..)`, `[story] save here: posted after T s (pending (holder type 1, id 0x..))`, `[story] save here: written to manualsave<n> after T s` (or `autosave<n>`; `slot unknown` when the save system's slot fields are unchecked), then the slot list is read again. Refusals: `[story] save here: refused: <why>` (the world gate, `refused: pending ...`, the save system's mask / cooldown / queue). |
| `story_area` | `area` | The game's own area change (`RequestAreaChange 0x1426368A0(session, area, -1, -1)`), to the area's own start (the arrival transform cleared, `0x1432C7060`). Areas: 0 100 200 400 500 (WW1) 510 (WW2) 520 (Vietnam) 600 (the Beach) 700 1100 1200 1400; 300 is a stub world. `[story] area jump 200 -> 500 requested (origin pose x y z)`, `[story] area jump: in area 500 after T s at x y z (gs 0x..; player entity changed yes\|no) - a linear world entered this way has no mission: use story_area -1 to return`. 60 s without arriving: `[story] area jump 200 -> 500 timed out (state: +0x28 S +0x48 A +0x4C P; gs 0x..)`. Refusals: `[story] area jump refused: busy (save/load)`, `area manager mid-change`, `same area (already in area A)`, `not a known area (N)`, `area 300 is a stub world (300)`. |
| `story_area` | `-1` | Back to the area and pose before the first jump of the chain (the arrival transform `0x1432C86C0` set to the kept pose): `[story] area jump 500 -> 200 requested (return) ...`, `[story] area jump: in area 200 after T s at ... ; back at the origin`. |
| `story_area` | `area preset` | Round 35 rematch: the same jump, landing at a named arrival instead of the area's own (`storyrules::ArrivalPresetPoint`, set through the arrival transform `0x1432C86C0`). Preset 1 (`b01`; a scenario may write `story_area 600 b01`, the automation parser turns the name into 1; the menu takes the number): `ch_area_locator_b01_from_04_m00610` (-694.44, 165.39, 102.98 + 1 m, Col0 (-0.998, -0.061)), the private room's Sleep-graph arrival on the Beach, about 133 m from the `cs07_00800` origin. Area 600 only. `[story] area jump: arrival set to ch_area_locator_b01_from_04_m00610 (-694.4 165.4 104.0); read back flag 1 at ...`, then the usual lines; refused: `[story] area jump refused: preset b01 is a Beach01 locator: area 600 only (preset 1)`, `unknown arrival preset (1 b01) (preset N)`, `an arrival preset is for a forward jump only (preset N)`. Without a preset (0) `story_area` is unchanged. |
| `story_area` | `-2` | The area manager to the log (read only): `[story] area: area manager valid V, area A, pending P, state (+0x28) S, a/b A B, arrival flag F; gs 0x..; origin held\|none`. |
| `story_order` | `0 N` | Order N to the log (read only): `[story] order N: id I main\|sub ep E area A; open 0x28=.. 0x29=.. order 0x2A=.. attempt 0x2C=.. flags 0x30=0x..; order point area A2 at x y z; start gate free` (or `start gate: <why>`: scenarios repeat this op until the start may go), then `[story] order N record: id I <RTTI>[ (DC nightmare)], attempt T[ (running)][; also with this Order No.: id I2 (DC nightmare, <RTTI>, area A, attempt T), ...]`. Round 37 (G29): an Order No. can have several records (the DC nightmare rematches 20xxx / 25xxx share Orders 1-7, 16, 46, 64, 65, 68); every op (0, 5, 1, 2, 4) uses `storyrules::PickOrderRecord`'s record: a running one (attempt 4 / 0x800, the one `story 0` lists) first, then a story id over a nightmare id, then a DSExMissionResourceBase record. The start / complete / fail watch follows that record by its id. |
| `story_order` | `5 N` | Sam to Order N's order point (`dev_goto`) when it is in this area; else `Order N starts in area A2 (you are in A): story_area A2 first, or a story point there`. |
| `story_order` | `1 N` | The game's own order start (`0x1433B80A0(MS, id, 0, 0)`: CanStart, then the start queued). `storyrules::OrderStartCheck` first: `Order N is completed in this save; load an earlier story point`, `Order N is already running (attempt state S)`, `Order M is in progress; complete it or load a point`, `Order N starts in area A; story_area A first`. The episode is set first when it is behind (`[story] order N: episode set E0 -> E first (SetEpisode)`; when the start then does not happen: `[story] order N: the start did not happen; episode E -> E0 restored|NOT restored`; with SetEpisode off: `order N start refused: it needs episode E (now E0) and SetEpisode is off`). `[story] order N start requested (id I, episode E)`, `[story] order N attempt X -> Y, order state .. -> .. (T s)`, `[story] order N started: attempt 4 after T s: running`; 30 s without: `[story] order N stalled at X after 30 s`. The game's refusal: `the game refused the start (CanStart: pending op or capacity)`. |
| `story_order` | `2 [N]` | Lab tier. The game's order success (`0x1433B82D0(MS, id, 0, 0)`) for the running order (N 0: the only running main order; `no order running`, `two orders run, give N`). The attempt must be 4 or 0x800. `[story] order N complete requested (id I, attempt A)`, `[story] order N completed by request after T s (done_crc 0x.. -> 0x..; menu open yes\|no; gs 0x..). graph tail skipped: no end cutscene, no next order opened, no episode change`. `the game refused (pending op)`; 15 s without: `complete not seen within 15 s`. Round 39 (G41): on the guest of a host-held save only in a hidden run with the guest lock active (`DecideJump`'s `guest_lock_test`); the lock refuses the success: `[story] order N complete: refused by the guest lock (id I, attempt A): it counts on the host's game` (the action FAILS; her order stays in progress). |
| `story_order_id` | `0 id` / `5 id` / `1 id` | Round 35 S2 (route C): a mission by its id instead of its Order No. (the post-game ones; `1 20615` the Higgs rematch). The info is the game's own lookup `0x14333B210(MS+0xA8, id, 0xFF)`; the main / sub list's resource with that id, when there is one, adds its Order No., order point and episode. 0 (read only): `[story] order id I: in the Order list\|not in the Order list; order N: id I ...; start gate free\|: <why>` (or `no mission with that id in this world`). 5: Sam to its order point in this area (`[story] order id I: go to its order point x y z: <goto>`; `order id I: no readable order point`, `order id I starts in area A2 (you are in A): ...`). 1: `storyrules::OrderStartCheck` (as `story_order 1`), then `0x1433B80A0(MS, id, 0, 0)`: `[story] order id I start requested (Order N, attempt A, order state S)`, `[story] order id I attempt X -> Y, order state .. -> .. (T s)`, `[story] order id I started: attempt 4 after T s: running`, `[story] order id I stalled at X after 30 s`; `order id I: the game refused the start (CanStart: its conditions, a pending op or capacity)`. It never sets the episode (`order id I start refused: it needs episode E (now E0); story_order_id never sets the episode`), never completes or fails (ops 2 / 4 refused: `story_order_id: 0 id log, 5 id go to its order point, 1 id start (no complete, no fail)`), and is refused on the guest (`story_order_id: never on the guest (the host's or a solo sandbox only)`). The same sandbox gate as `story_order 1` / `5`. |
| `story_scene` | `0 id` / `1 id` / `2 id` | Round 35 rematch (route 1): a mission's large scene by its mission id. The mission's GUID is its Order list resource's ObjectUUID (+8), else `storyrules::MissionGuidOf`'s table (615, 20615, 20610); the game's own lookup `0x14333B970(MS+0xA8, &guid)` must find a resource whose id (+0x38) is `id`. Read: its vtable +0x148 SceneActivationFact / +0x150 SceneUnloadingFact / +0x158 LargeScene GUID (const getters the game calls itself, called only when the slot is in .text), the facts' values through the bool get `0x141AFCC10` with the **DSMissionSceneContext** GUID `0x144DD95F0` (182b9aef-...; not the Global context), `IsRunningMissionLargeScene 0x1433CFCE0(&guid)`, called only when the game's mission-scene list 1 (`[[MS+8]+0x30]`) already has a count: else its `0x1433A84B0` -> `0x1433A6F30` would fill that lazy cache, so running reads `-2` (not read). 0 (log, not strictly read only: the getters and the bool get run game code; the sandbox tier, also during a cutscene): `[story] scene id I: mission <guid> (from its Order list resource +8\|the table ...), resource 0x.. (id I); activation fact 0x.., unloading fact 0x.., large scene <guid>\|none (DSMissionSceneContext)`, `[story] scene id I now: scene fact F, unloading fact U, running R; BossBattle B, HiggsFight H; order attempt A state S flags 0x..; area A pending P; gs 0x..` (-1: no fact / unreadable; running -2: the scene list is still empty, not read). 1 / 2: `ActivateMissionLargeScene 0x1433C7010(&guid, 1\|0)`, the sandbox tier, never during a cutscene, and only for 615 / 20615 / 20610 (`storyrules::SceneWriteRefusal`; never a ranking 25xxx mission): 1 only while that mission's own order runs (attempt 4 / 0x800, `story_order_id 1` first) in its scene's area (600; 1400 for 20610) with BossBattle (gs bit 15) set, so the scene fact 615 and 20615 share (`ldfp_00615_mission_scene_condition`) is never set with no mission running; 2 never while the order runs or BossBattle / HiggsFight is set (it would unload the scene under the live boss or its cutscene: end a run with `quit` instead): `[story] scene id I before on\|off: ...`, `[story] scene id I on\|off: ActivateMissionLargeScene(<guid>, 1\|0) called; scene fact F0 -> F1, unloading fact U0 -> U1, running R0 -> R1`, `[story] scene id I after on\|off: ...`. Refused: `scene id I: refused: <why> (order attempt A, area N, BossBattle B, HiggsFight H)` (the rule above), `scene id I: refused: ActivateMissionLargeScene would do nothing (...)` (no activation fact, the same as the unloading one, or no large scene: the game would skip the set), `scene id I (<guid> from ...): the resource that GUID finds is mission M, not I`, `... has no mission resource for that GUID`, `scene id I: no GUID known (...)`, `story_scene: never on the guest (the host's or a solo sandbox only)`, the world gate (`the game is loading`, `busy (save/load)`, `area manager mid-change`). After 1, a 1 Hz watch for 60 s: `[story] scene watch id I: 1 Hz for 60 s`, `[story] scene watch id I +T s: <the same state>`, `... done (60 s)` (or `ended by story_scene 2`; `no world now (a load or off)` while loading). Never writes a fact itself, never NotifyBeatBoss / NotifyBossBattle, never a mission result. A FAULTED `ActivateMissionLargeScene` or scene-fact read is not recovered: the fault may leave the FactDatabase's SRW lock (db+0x18) or its listener critical section (db+0x30) held, so the game may hang at its next fact access; `[story] ... FAULTED: the FactDatabase lock may still be held ...` turns `story_scene` and `story_cut`'s play fact off: restart the game. |
| `story_order` | `4 N` | Lab tier. The game's order fail (`0x1433B75E0(MS, info)`): `[story] order N fail requested ...`, `[story] order N failed by request after T s (attempt A, order state S)`. |
| `story_episode` | `E` | `SetEpisode 0x14335F3A0(&Episodes[E] +8)`: the story facts only. `[story] episode set E0 -> E (index fact F, hash 0x..; matched M)`. `no mission goals (not in a world)`, `episode E is not in the Episodes array (0..15)`. |
| `story_cut` | `0` | Census (read only): the scene array (`0x147BC9218` +0x20 / +0x28) against `demo-scenes.txt`: `[story] cut census: N scenes, M demo scenes known: cs01_s00300 (row R, active A startable S forced F) ...` (the whole list; the page shows `cut census: N scenes, M demo scenes known (the list is in the log)`), `[story] cut census: K scenes not in demo-scenes.txt; first: <guid> ...`. |
| `story_cut` | `1 row [1]` | Plays loaded demo scene `row` (`1 row 1`: its play fact set as the mission does, not reported to the cut follow, so the host's play fact watch must see it: `[story] cut play NAME (row R): the play fact set as the mission does (not reported to the cut follow)`). A Scene is only a container: the cutscene is its root SequenceNetworkInstance, found in the registry `[0x147BD3050]` by the row's network GUID (`demo-scenes.txt` column 6; resource `+8`). After `CanStartCutscene 0x1433CB250`: **a network in its wait loop** (started, busy, AutoStart; most demo networks) gets its play fact (column 7) set true in the Global context (`0x141AFD260(db, 0x1448887B0, fact, 1)`; the fact is the BooleanFact of one of the resource's BooleanFact nodes, `+0x28` / `+0x30`): `[story] cut play NAME (row R): network <...> (1 of K matching) runs its wait loop; its play fact next`, `[story] cut play NAME (row R): the play fact F (Global, persistent P, default D) set: 0 -> 1; waiting for the network to leave its wait loop`, `[story] cut play row R: the network left its wait node T s after the play fact; gs 0x40 seen\|not yet; bound yes\|no`, `[story] cut play row R: the play fact F back to V (past the wait loop\|the end\|the world gate is off): ok`; it ends `ended (the network finished and left the registry: AutoDestroy)`, `the wait loop did not end within 20 s of the play fact`, or at 240 s (the watch only: the network is the mission's own, never stopped). **Not spawned** (the scene's content out of range): `NAME is out of streaming range: D m from Sam (it streams within R m: the radius + 160 m): story_cut 5 ROW takes Sam there`; within range the scene is forced active (`SetForcedActivation 0x14241DEC0(scene, 1)`, its value before put back at the end) and the network waited for 30 s (`the network spawned after T s`), then played as above. **An idle network** (not started; the gate `0x142E1FC20` for a gated one): `DSNotifyStartSequence 0x1433CA200` (the gs `0x40` request, as the mission does), then the network's `Start 0x1424E8520`. `[story] cut play NAME (row R): network <inst guid idle started req auto gated at x y z> (1 of K matching) asked to start`, `[story] cut play row R: gs 0x40 after T s; bound yes\|no`, `... the network started after T s`, `... the network runs after T s`, end: `[story] cut play NAME (row R): network started yes\|no, ran yes\|no; gs 0x40 seen\|never; bound yes\|no; frames F0..F1; ended (the network is idle again) after T s (our sequence notice dropped); Sam moved D m`. It ends when the network ran and is idle again, `never ran within 20 s` (our start request `+0x1A7` withdrawn), `the network left the registry`, or at 240 s (network Stop). Refusals: `NAME is not loaded in this world (its mission's area is A; load a story point near Order O)`, `NAME is loaded but ... its condition is false here`, `NAME has no sequence network in the data`, `NAME's network already runs (not in a wait loop: busy or has already played \| its wait loop; no play fact in the data \| its wait loop; the play fact step is off)`, `its play fact F is not among the network's BooleanFact nodes`, `the game refuses a cutscene now (gs 0x.., phase)`, `the game's sequence gate is shut`. |
| `story_cut` | `5 row` | Takes Sam to demo row `row`'s scene origin (scene `+0x20` / `+0x28` / `+0x30`, the ground under it through `dev_goto`), so the game streams the scene and spawns its network: `[story] cut go NAME (row R): Sam to the scene's origin X Y (the ground; D m away, radius R m; scene <stream ... origin ...>): <goto>`. The pose before it is the one `story_cut 3` goes back to. Sandboxed saves only. |
| `story_cut` | `2` / `3` / `4 row` | 2 stops our play (the network's `Stop 0x1424E8570`; an idle one has its start request withdrawn); 3 Sam back to his pose before the play (or before `story_cut 5`) (`dev_goto`; offered when he moved more than 30 m; the pose is dropped on a load and refused in another area: `the pose held is from area A (you are in B): not restored`); 4 one row to the log (read only): `[story] cut row R scene: stream S res R content C (none\|spawning\|spawned\|destroying) enabled E autostart A forced F radius R m; origin X Y Z, D m from Sam`, `[story] cut row R: NAME, Order O, episode E, area A, scene guid G; loaded, activated (start req, stop req, forced, N spawned entities); network G2: K of the N in the registry` (then one `[story] cut row R network i: ...` line per match) or `...; not loaded`. |
| `story_movie` | `row` | Movie `row` of `movies.txt` (0-based; 5 is `sq_cs02_s00400`): our StreamingRef `{ds/movies/movie_list, GUID}` at priority 7 (`0x141DDB460`), then `PlayMovie 0x143634F70(session +0x880, res)`. Waits up to 30 s for the debug menu to close. `[story] movie NAME (row R) requested`, `[story] movie NAME (row R): resource after T s; play requested`, `[story] movie NAME (row R): view open yes; gs 0x40000 yes after T s`, `[story] movie NAME (row R): view open yes\|no; gs 0x40000 yes\|no; closed after T s; reference released\|kept (the game still points at it)`. The ref is kept while the game's GameMovie (session +0x880) +0x10 still holds the resource and +0x18 is not 0: `[story] movie: GameMovie +0x10 still points at the resource (+0x18 M); the reference is kept until it moves on`, retried at 2 Hz, `[story] movie: the kept reference is released (GameMovie +0x10 moved on)`; a new movie meanwhile: `movie refused: the last movie's resource is still the game's (GameMovie +0x10); its reference is kept`. `resource not loaded after 10 s (box flags 0x..)`, `the loaded object is a X, not a MovieResource`. |

The page's Story section also sends existing actions, each with its own gate: **Fall death** `dev_status 3 40`, **Voidout**
`bt_probe 35`, **Retry** `coop_session 7`, **Pause** / **Close pause** / **Skip** `scene 2` / `3` / `4`.

### Scene (`scene`; round 32 B / C / E; docs/real-partner-body.md sections 44 / 45 / 46)

Code: `native/mod/scene_sync.{hpp,cpp}` (`st::scene`, ticked from `player_sync` after `coop::Tick`), the rules and the SCN1
codecs in `native/mod/scene_rules.hpp` (`st_scene_rules_tests`). Row **Scene** on the Tools tab.

| Action | Numbers | What it does |
|---|---|---|
| `scene` | `0` | The state to the log: `[scene] state: local kind N (name) flags N cut #N guid ... frame N / N; partner ...; episode on/off[, held][, linked]; sequence reads ok/<why>; link up/down gen N hello sent/got; tx/rx counters`. Read only. |
| `scene` | `1 1` / `1 0` | The probe on / off: every change of the game state (current, requested, kind), bound, the root GUID, asleep, visible, the scene-hide counter, the area and the self view logged with its time (`[scene] probe +N.NNN s: gs cur 0x... req 0x... (kind N name) bound N frame N stop N guid ... asleep N visible N scene_hide N area N self N`), the frame at 2 Hz, a 300 ms frame stall once, and once per GUID the sequence, root and resource RTTI names. |
| `scene` | `2 [mode]` | The cutscene pause opened through the game's own request `0x143112570(DemoPause, mode)` (mode 3 by default, 1..4). Hidden runs or `dev_tools=1` only. Logs `[scene] pause open (mode N) called: before ...; after ...` (the DemoPause and skip-state bytes, 0x147BE630A), and `[scene] 0.5 s after the pause open: ...`. |
| `scene` | `3` | The pause closed: SkipMenu's OnContinue `0x1432778D0`, or (its byte check off) `PageFinished(menu system)` `0x141B1EB60` alone. 0x147BE630A is not written (it is the skip confirm). Hidden runs or `dev_tools=1` only. `[scene] pause close (OnContinue\|PageFinished) called: ...`. |
| `scene` | `4` | The skip: SkipMenu's OnSkip `0x14327B090`, only while the pause is open (the OnOpen detour's state, or DemoPause +0x18). Hidden runs or `dev_tools=1` only. `[scene] pause skip (OnSkip) called\|refused\|FAULTED: before ...; after ...`. Round 32 C: it goes through the OnSkip detour, so a linked guest's (or any guest's with `cutscene_guest_skip=never`) is refused (`[scene] guest skip refused (...)`, the result `scene skip refused (the guest's skip rule)`); the host's sends SKIP to the guest (`[scene] host skip (cut #N, guid G): SKIP sent`). OnSkip only arms the skip (skip state `+0x20` bit 2 set); a kind-3 page never gets the fade end (OnFadeAnimationEnd `0x14310F700`), so once DemoPause's Update has run, scene_sync does its tail: `0x147BE630A = 1`, then PageFinished `0x141B1EB60(menu system)`; the SkipSequence event's next tick seeks to its end frame (`[scene] skip finished (630A = 1, PageFinished: the fade end's step) called N ms after OnSkip, kind 3: before ...; after ...`). Kinds 1 / 2 / 4 have the game's own fade end; they are only watched (`[scene] skip: the pause page closed by itself ...`, or `[scene] skip: the fade end did not close the page \| the pause did not process OnSkip within 3 s`). |
| `scene` | `5` / `6` | Round 32 C: pause / resume as the player's Options / Resume does. Hidden runs or `dev_tools=1`, the pause mirror on (`[scene] pause mirror on`). In a cutscene of our own: 5 opens our pause (the `scene 2` call, mode 3), 6 closes it (OnContinue); the OnOpen / OnClose detours then send PAUSE / RESUME to a linked or held partner (`[scene] pause open (kind 3)\|pause close (OnContinue) (scene N, cut #N) called`). A guest held behind the host's cutscene (no cutscene of its own): PAUSE / RESUME to the host, as its START does (`[scene] held: scene 5\|scene 6: PAUSE\|RESUME sent to the host (its cut #N)`). Refused: `the pause is already open\|closed`, `no cutscene here and not held behind the host's`. |
| `scene` | `7` | Round 32 E: the linear section state once, any mode: `[scene] section state: follow on|off (section_hold=N, pending area ok|off); host tracker read|none area N prev N <phase> <section> (#N), pending N; edges N (last start|end|moved A -> B, story 0|1); AREA tx N rx N; partner seen|none area N <phase> <section> (#N, gs 0x.., T s ago); guest held|banner|free (<why>)[: <banner>]`. docs/real-partner-body.md section 46. |
| `scene` | `8 <1\|2\|0> [s]` | Round 38 (M4 G33), hidden runs only, the host with section follow on: its SCN1 AREA carries a fake Game Over (1) or Knot Space (2) state bit for s seconds (default 20, 1..120; 0 clears it at once). Only what the guest is told changes: the host's own game, saves and state are untouched. `[scene] fake host moment: Knot Space for 40 s (the AREA's state bits only; scene 8, hidden runs)`, then `[scene] fake host moment over (gs 0x200): the AREA carries the real state again`. The guest's side: `[scene] host Knot Space: banner only (the host is in the open world (a banner only: the input stays free))` in the open world, a hold inside a linear section. Scenario `two-games-host-down-banner`. |
| `scene` | `10` | Round 38 (M4 G35), hidden runs only, the guest: accept the open faint regroup offer (since G34 also the one after the host's death far away, "<host> died and was repatriated D away ..."), as holding F or the pad's X (refused with no offer open). `[scene] regroup offer #n accepted (scene 10 held, ...)`, then `[scene] regroup #n (the regroup offer): placed at the host's position ...`. |
| `scene` | `11 <s> [1]` | Round 41 (M7 G58), hidden runs only, the guest with section follow on: her area follow waits s seconds (0..600; 0 releases it): `[scene] section follow: the area change to <area> (area N) waits: a test hold (scene 11, hidden runs)`. The follow stage stays settling, so nothing is held. With the `1` (and s > 0) her next follow takes the host's pose as not fresh, so it takes the facility nearest his last position instead of his position. `[scene] test follow hold: on[, the next follow takes the host's pose as not fresh] (scene 11, hidden runs)` / `released`. Used by `two-games-region-follow-ft` to let the host change area and get in his truck first. |
| `scene` | `9` | Round 38 (M4 G33), the guest: Keep playing, as the F9 menu's button, while held behind the host's cutscene (refused otherwise: `scene 9: not held behind the host's cutscene`). `[scene] Keep playing chosen (scene 9) after N s held: the guest's input is free, the banner stays`, then `[scene] guest released during the host's cutscene (Keep playing (the player's choice), held N s)`. |

In hidden runs (or with `dev_tools=1`) four logging-only detours are installed: DemoPause OnOpen `0x1431105E0` and OnClose
`0x14310FFB0` (vtable `0x143E6B060` slots 3 / 5), OnSkip and the sequence seek-all `0x1424AE820` (the first 40, then every
200th). Round 32 C: OnOpen, OnClose and OnSkip are also installed in every `host_save=1` session with `cutscene_sync=1`
(the pause mirror and the guest's skip refusal, real-partner-body.md section 45; they log only with the probes there), the
seek-all stays the probes' alone (`[scene] pause hooks: ..., seek-all not used`). Each logs its caller and the pause bytes (`[scene] hook OnOpen ...`, `[scene] hook OnClose ... (looks like a skip|resume)`,
`[scene] hook OnSkip from ...`, `[scene] hook seek-all #N ...`). Every site is byte-checked; a mismatch turns off that
detour or call only, with one line. Scenarios: `cutscene-signals-probe`, `cutscene-signals-probe-b`, `cutscene-pause-probe`
(all `select: probe`), `two-games-cutscene-presence`, `two-games-cutscene-pause`, `two-games-cutscene-skip`.

### Mission (`mission`; round 39 G45; session.ini `mission_watch=1`, `mission_hold=1`; [coop-session.md](coop-session.md) "Mission steps and the guest's hold")

Code: `native/mod/mission_watch.{hpp,cpp}`, the rules in `native/mod/mission_rules.hpp` (`st_mission_rules_tests`). Row
**Mission** on the Tools tab. Active on both games of a host_save=1 session (`[mission] watch on (host|guest): ...`).

| Action | Numbers | What it does |
|---|---|---|
| `mission` | `0` | The status line: `[mission] status (asked): role, hold on/off/n/a, world #n: nodes, runs, ahead, refused; totals; the host's NODE relay or the guest's feed`. The guest also logs `[mission] guest: the host's world #n, N node(s) of his (N NODE), settled 0/1, feed 0/1, N order(s) he leads of her N`. Read only. |
| `mission` | `1 <1\|0>` | The guest's hold on / off (mission_hold) for this run. Hidden runs or `dev_tools=1`, the guest only. |
| `mission` | `2` | The node tables to the log: this game's, the global handlers' and (the guest) the host's. |

The hook is the handler run `0x1433A5B50` (byte-checked with 4 more sites, see coop-session.md). A mismatch turns the watch
off with one `[mission] watch OFF: ...` line. Scenario: `two-games-mission-hold`.

### Dev infolog (`dev_infolog`; round 40; session.ini `native_notices=1`; [coop-session.md](coop-session.md) "Native UI")

Code: `native/mod/native_ui.{hpp,cpp}`, the rules in `native/mod/native_ui_rules.hpp` (`st_native_ui_rules_tests`). Row
**Dev infolog** on the Dev tab. The mod's notices through the game's own info log (the lines at the left of the screen).

| Action | Numbers | What it does |
|---|---|---|
| `dev_infolog` | `0` | Status: `[nativeui] status: ready; manager 0x..., table N items, "{0}" item found, 6/6 of the mod's items found, ring count N; queued, posted, duplicates, stale, refused, faults`, then the HUD's suppression mask and reason and the 6 newest ring entries (item, flags 1 in use / 2 handed to the HUD / 4 done, show mask, text). Read only, always allowed. |
| `dev_infolog` | `1 [n]` | Queues "Stranded Together: native info log test #n" (`n` counts up when left out). |
| `dev_infolog` | `2 <0..4>` | Queues a localized item: 0 order undertaken `0x2E4BD2BB`, 1 order completed `0x3D1B214F`, 2 delivered `0x67FE6160`, 3 completed `0x5975A4C8`, 4 connection `0x1482BA31`; the argument is "Stranded Together test order" (2 and 4: "Fragile"). |
| `dev_infolog` | `3 [n]` | The test line twice in a row: the second is dropped (`[nativeui] dropped (the same line within 10 s): ...`). |

Ops 1-3 need the dev tools (`dev_tools=1` or a hidden run) and a sandboxed save (`dev::RealSaveRefusal`), and refuse while
the notices are off. Each post logs `[nativeui] post: ...: ring count a -> b, newest slot s item 0x... "<read back>"`; a
line the HUD holds back logs `[nativeui] held: ...` and waits in the queue (coop-session.md "Native UI").
The co-op notices use the same path (`[notice] <channel> started: "..."`; coop-session.md "Notices as info-log lines").

| Check | Address | What |
|---|---|---|
| info-log post (its table reads `+0x20` / `+0x28`) | `0x1430929F0` | `(mgr, u32 hash, FmtArg* a0..a3)` |
| info-log manager getter | `0x14307A4F0` | `*(UISystem + 0x48)` |
| UISystem getter; its `mov rax, [rip+...]` | `0x1430125A0`; `0x1430125B9` (RIP target = the global `0x147C00128`) | the global is read directly (the getter's null path is fatal) |
| ring push (count at `+0xFA0` of the ring = mgr `+0xFC8`) | `0x143084D10` | 100 entries x 0x28 at mgr `+0x28` |
| WString from UTF-16, empty, release, assign | `0x14191CA20`, `0x14191CAA0`, `0x14191CAD0`, `0x14191CAF0` | the argument string |
| the game's own `{0}` post (a0 type 6, assign, `mov edx, 0x3F549218`) | `0x142DDF05A` | the layout mirrored |

Not on the page's check list: `0x14308EF90` (the HUD's suppression, read only through mgr `+0xFD8` / `+0xFE0`),
`0x1430917C0` (the episode-title hold), `0x1430870F0` / `0x143087670` (the HUD's flushes). A mismatch turns the notices off
with one `[nativeui] notices OFF: <site> byte check failed` line. Scenario: `native-infolog-solo`.

### Order track (`order_track`; round 40; session.ini `order_relay=1`, `order_track_mirror=1`; [coop-session.md](coop-session.md) "The host's orders in her native order list")

Code: `native/mod/order_relay.{hpp,cpp}` (`orders::Command`), the rules in `native/mod/order_rules.hpp` (`TrackDecide`,
`NoticeStep`, `DoneTrack`; `st_order_rules_tests`). Row **Order track** on the Dev tab. The cuff order list's show / hide
(the order's hidden bit, DSMissionInfo `+0x30` bit 19) and the guest's mirror of the host's.

| Action | Numbers | What it does |
|---|---|---|
| `order_track` | `0` | Status: `[orders] track status (host\|guest\|solo): hidden bit read, setter on, mirror on; destination markers (type 9): n; n set(s), n fault(s), n notice(s)`, then one line per order in progress here: `[orders]   Order 6 (sub, id 65): state 4, hidden 0, flags 0x0000014C, kind 1[, never toggled][; the host's: hidden\|shown\|not read]` (the host's bit on the guest only). Read only, always allowed. |
| `order_track` | `1 <mission id> <1\|0>` | Hides (1) or shows (0) this game's order with that mission id through the game's own setter 0x143344CE0: `[orders] track test: id X: hidden a -> b (the game's setter, hide\|show); destination markers ...`. On the host the next ORD1 carries the bit and the guest's copy follows it. Dev tools (`dev_tools=1` or a hidden run) and a sandboxed save (`dev::RealSaveRefusal`) only; refused while the setter is off. |

Byte checks (a mismatch turns the mirror off, `[orders] <role>: order list show / hide: n/5 byte checks ...`):

| Check | Address | What |
|---|---|---|
| hidden getter | `0x1433423D0` | `mov eax, [rcx+30h]; shr eax, 13h; and al, 1; ret` |
| hidden setter (159 bytes, rel32s wildcarded); its MissionSystem load; its refresh tail call | `0x143344CE0`; `0x143344D60` (RIP target `0x147C0AFF8`); `0x143344D79` (target `0x1433E1270`) | `(DSMissionInfo*, bool hide)` |
| destination list refresh | `0x1433E1270` | called by the setter itself |

The destination marker count in the log is the dev tools' user-marker pool (marker manager `0x147BFD940` `+0x5EF8`, type 9;
4 more checks): it stays 0 for orders (the mission markers live elsewhere), so it is a hint only; the screenshots are the
proof. Scenario: `two-games-host-orders`.

### Sub relay (`sub_relay`; round 39 G48; session.ini `sub_relay=1`; [coop-session.md](coop-session.md) "The host's subtitles on the guest")

Code: `native/mod/sub_relay.{hpp,cpp}` (`subrelay::Command`), the rules in `native/mod/sub_rules.hpp` (`Decide`, the SUB1
codec; `st_sub_rules_tests`). Row **Sub relay** on the Dev tab. The host's subtitle lines shown by the guest's own native
subtitles (no custom box).

| Action | Numbers | What it does |
|---|---|---|
| `sub_relay` | `0` | Status: `[sub] status: role host\|guest\|solo, on\|off \| observed n requests, n removals, n ring drops \| host: sent n lines, n removals; not sent: ... \| guest: received n lines, n removals (link n in, n dropped, n bad); shown n, removed n (+n after 15 s), not shown n (field n, her cutscene n, duplicate n, loading n, no path n, pool n, other n), faults n; her own requests n; n line(s) up; shown over her stalled cutscene state n` (the last count since round 19 B3, `sub_stall_show`); on the guest a second line (r19 review fix) `[sub] status: her cutscene now: kind K[, linked][, rootless S s]: <verdict>` (subrules::LiveText: e.g. `nothing of hers plays`, `linked with the host's, rootless under 8 s`, `a root sequence plays`). The answer: `sub relay on: sent n, received n, shown n, not shown n`. Read only, always allowed. |
| `sub_relay` | `1 [s]` | Dev tools or a hidden run: a test line "Stranded Together: subtitle test #n" in this game's own subtitles through the same path as a relayed line (a mod text resource, mode 1, the game's request through the trampoline), removed after s seconds (default 4) through the game's removal: `[sub] test line #1 "Stranded Together: subtitle test #1" -> shown in this game's own subtitles (owner 0x..., text slot 0; removed after 8 s)`, then `[sub] test line #1 removed`. |
| `sub_relay` | `9 [s]` | Round 18 (B3b), hidden runs only, the host with the relay on and a guest taking SUB1: one synthetic SUB1 to the guest as a cutscene line of his (kind 1, mode 1), a short Kana + Han text ("Sam desu. Tesuto no jimaku #n" in Katakana, Hiragana and two Han characters) (GUID "STSUBKANA...", key "STSUBSYN..."), its removal sent after s seconds (default 8): `[sub] synthetic line N (cutscene, Kana, 112 B): "..." sent (removed after 8 s)`, then `[sub] synthetic line N: remove sent`. The guest logs the usual `[sub] rx ...` line. Used by two-games-sub-relay-language to screenshot how her game draws the script (run 20261219-204028: glyphs in an English game). |

Byte checks: see coop-session.md "The host's subtitles on the guest" (9 checks; a mismatch: `[sub] native subtitle path NOT
usable: ...`, the relay is off and the action answers `sub relay <the reason>`). Scenarios: `two-games-sub-relay`, `sub-relay-probe`
(solo: the cutscene's lines through the request), `two-games-sub-relay-language` (round 18: the languages in SETS, `sub_relay 9`). Since
round 18 the relayed text is logged as UTF-8 (a Russian or Japanese line reads as itself).

### Timers (`timers`; round 39 G46; session.ini `timer_hold=1`, `timer_sync=1`; [coop-session.md](coop-session.md) "Order timers")

Code: `native/mod/order_timers.{hpp,cpp}` (`ordertimers::Command`), the rules in `native/mod/order_rules.hpp` (`TimerSync`,
`TimerHold`; `st_order_rules_tests`). Row **Timers** on the Tools tab.

| Action | Numbers | What it does |
|---|---|---|
| `timers` | `0` | This game's started timers, each with the wall-clock time and its end: `[timers] <role>: at 16:46:54.483 UTC: own id 60 #2 running, 54.72 s left of 60 s (ends 16:47:49.202 UTC)` (count timers as `own count timer 0x...`), then `the manager holds n timer(s) (n entries), n not started: id .. #.. .. s, ...`. The guest also: `the host's timer ...` (counted on from ORD1's age) and her copy compared: `compare id 60 #2: hers 54.72 s left (running), his 54.72 s left (running), diff +0.00 s (within 1 s): match`, and `hold on, n hold(s) so far; sync on, n set(s), n match(es) logged`. Read only, always allowed. |
| `timers` | `1 <s left> [mission id]` | Hidden runs only (sandboxed saves): this game's started timer (a running one first) of that mission set to s seconds left through its own SetCurTime: `[timers] <role>: TEST: own timer id 60 #2 set to 20.0 s left of 60 s (its SetCurTime; was 54.2 s left)`. |
| `timers` | `2 <1\|0>` | Hidden runs or dev_tools, the guest: her timer hold on / off (`timer_hold`): `[timers] guest: the hold on\|off (timers 2)`. |
| `timers` | `3 <mission id> [timer id]` | Hidden runs only: a not-started or stand-by timer of that mission started through its own Start (vtable `+0x08`; a control-mode-1 timer is refused): `[timers] <role>: TEST: own timer id 60 #2 started (its Start, from stand-by; limit 60 s)`. |
| `timers` | `4 <1\|0>` | Hidden runs or dev_tools, the guest: her timer sync on / off (`timer_sync`): `[timers] guest: the timer sync on\|off (timers 4)`. |

Byte checks: see coop-session.md "Order timers" (a mismatch: `[timers] order timers OFF: ...`, the action answers `timers:
off`). Scenarios: `two-games-host-orders` (the G46 steps), `order-timers-probe` (solo census).

### Order cargo (`order_cargo`; round 40 M6 G50; session.ini `strip_order_cargo`; [coop-session.md](coop-session.md) "Order cargo is the host's")

Code: `native/mod/cargo_strip.{hpp,cpp}` (`cargostrip::Command`), the rules in `native/mod/cargo_rules.hpp` (`Classify`,
`Decide`, `LoadPassDue`, `StripBroke`, `StripNotice`; `st_cargo_rules_tests`). Row **Order cargo** on the Dev tab.

| Action | Numbers | What it does |
|---|---|---|
| `order_cargo` | `0` | Any role: `[cargo] status (guest\|host\|solo): strip_order_cargo=n (strip\|lock\|off (logged only)), delete ok\|OFF; n pass(es): n stripped, n locked, n left, n fault(s); broken orders n`, then one `[cargo] census   #idx: 0x<NameCode> attr a case c vol v order id state s: <verdict> -> kept` line per piece this game's Sam holds and `[cargo] census: Sam carries n piece(s), k of them order cargo`. Read only. | Round 19: then `[cargo] gate (bag_edit_gate=n): now clear\|<why>; n wait(s) of the pass, n delete(s) refused, n deferred (k waiting), n made after the screen closed, n dropped`.
| `order_cargo` | `1` | Dev tools or a hidden run, a host_save=1 guest in the host's world: the after-load pass now (`strip_order_cargo` decides: strip, lock or only log), with its checks 2.5 s / 3 s / 15 s later. |
| `order_cargo` | `2 [mode]` | Round 19 (B1, `bag_edit_gate`; coop-session.md "The baggage-edit gate (r19)"). Dev tools or a hidden run, a host_save=1 guest: `strip_order_cargo` for this session (`1` strip, `2` lock; `0` or none: unchanged) and this world's after-load pass re-armed through Tick's GATED path: it waits while a terminal / cargo menu (or a cutscene, a load) is up (`[cargo] guest: load #N: the pass waits: ...`) and runs 4 s after it closed. `[cargo] guest: order_cargo 2: strip_order_cargo=n (...) for this session; this world's after-load pass re-armed ...`. (`1` still runs the pass at once; under a cargo screen its deletes are refused by the gate's last line and the pass re-arms itself.) |

Byte checks: see coop-session.md "Order cargo is the host's" (15; a mismatch: `[cargo] byte check FAILED: ...`; the delete
path off locks instead of stripping). Scenarios: `two-games-order-cargo`, `two-games-order-cargo-off` (the control),
`two-games-order-cargo-bodybag` (for later: no seed).

### Guest kit (`guest_kit`; round 42 M8 G62; session.ini `guest_kit`; [coop-session.md](coop-session.md) "Her own kit across loads")

Code: `native/mod/guest_kit.{hpp,cpp}` (`guestkit::Command`), the rules in `native/mod/kit_rules.hpp` (`Gate`, `InKit`,
`Consumable`, `SnapshotPlausible`, `Compute`, `Restored`, `Summary`; `st_kit_rules_tests`). Row **Guest kit** on the Dev tab.

| Action | Numbers | What it does |
|---|---|---|
| `guest_kit` | `0` | Any role: `[kit] status (guest\|guest, off\|host\|solo): guest_kit=n (restore\|logged only (the control)\|off), add path ok\|OFF; n pass(es): n added, n removed, n surplus kept, n fault(s); snapshot taken\|none (load #N): n piece(s): <names>`, then `[kit] census: Sam carries n piece(s); her kit n piece(s): <name xN, ...>; other pieces n`. Read only. |
| `guest_kit` | `1` | Dev tools or a hidden run, the host_save=1 guest with redirected saves: her kit on Sam becomes the snapshot now. |
| `guest_kit` | `2` | Same gate: the after-load pass now against the snapshot (`guest_kit` decides: restore or only log), with its census 3 s later. |

Byte checks: see coop-session.md "Her own kit across loads" (12; a mismatch: `[kit] byte check FAILED: ...`, the adds off; the
removes use cargo_strip's DeleteBaggage checks). Scenario: `two-games-guest-kit`.

### Guest cosmetics (`guest_cosmetics`; GitHub issue #29; session.ini `guest_cosmetics`; [coop-session.md](coop-session.md) "Her own cosmetics across loads")

Code: `native/mod/guest_cosmetics.{hpp,cpp}` (`guestcos::Command`), the rules in `native/mod/cosmetics_rules.hpp` (`Gate`,
`MakePlan`, `Refresh`, `Watch`, `Encode` / `Decode`, `Describe`; `st_cosmetics_rules_tests`). Row **Guest cosmetics** on the Dev
tab.

| Action | Numbers | What it does |
|---|---|---|
| `guest_cosmetics` | `0` | Any role: `[cosmetics] status (guest\|guest, off\|host\|solo): guest_cosmetics=n (restore\|logged only (the control)\|off), sites ok\|OFF; world #N waiting\|restoring\|steady; n restore(s), n write(s) (n failed), n gave up, n snapshot(s); held: <fields>`, then `[cosmetics] now (read from her Sam's inventory): glasses A lens n frame n, B lens n frame n, cap colour n, suit colour n; worn: <names> (n of 7 entries)`, `[cosmetics] snapshot: ...` and `now matches her snapshot` or `now differs from her snapshot: <writes>`. Read only. |
| `guest_cosmetics` | `1` | Dev tools or a hidden run, the host_save=1 guest with redirected saves in the host's world: her look becomes the snapshot now (only once this world's restore is over). |
| `guest_cosmetics` | `2` | Same gate: the restore now against the snapshot (`guest_cosmetics` decides: write or only log). |

Byte checks: see coop-session.md "Her own cosmetics across loads" (6; a mismatch: `[cosmetics] byte check FAILED: ...`, the
feature off). Her look for a test: `gear 23 <which> <0..63>` (glasses colours), `gear 15 <0..24>` (cap colour), `gear 14 <type>
<0|1>` (an accessory's worn flag), `real_outfit 4 <0..16> 0` (the suit colour). Scenarios: `two-games-guest-cosmetics`,
`two-games-guest-cosmetics-body` (a Fragile id 3 guest, the suit colour too).

### Guest state (`guest_state`; round 50 r14; session.ini `guest_state`, `guest_state_pos`; [coop-session.md](coop-session.md) "The guest's saved state")

Code: `native/mod/guest_state.{hpp,cpp}` (`gstate::Command`), the rules in `native/mod/guest_state_rules.hpp` (`Encode` /
`Decode`, `PlaytimeFromTitle`, `WorldVerdict`, `FilterKit`, `FilterLook`, the vitals' targets, `PosWhy`, GST1;
`st_guest_state_rules_tests`). Row **Guest state** on the Dev tab.

| Action | Numbers | What it does |
|---|---|---|
| `guest_state` | `0` | The host: `[gstate] host: status: guest_state=1; guest 1: n ask(s), n put(s), n write(s), n refused; guest 2: ...`. The guest: `[gstate] guest: status: guest_state=1 pos=1; key known; answered; stored yes rev n; world #N live\|held (an earlier save)\|...; verdict: ...; <what was put back>; n put(s), acked rev n; n retries` (r14 fixer: RETRY answers, the host could not answer yet). |
| `guest_state` | `1` | The guest (after the host answered): her state composed and sent now (`[gstate] guest: her state rev n sent (debug action; ...)`); the host writes it within 10 s (`[gstate] host: stored guest 1's state rev n ...`). r14 fixer: the periodic PUTs go on afterwards; the first logs `sent (changed, the first since a forced send; ...)`. |
| `guest_state` | `2` | Either game: the pack customization block `[equipment +0x4CB8] +0x3E0` logged read only (`[gstate] pack block entry i: ...`, then `[gstate] pack block (read only): n entries used, ..., cover worn w level l durability d; hash h; same as / bytes differ from the last probe`). |
| `guest_state` | `3 <op> <a> <b>` | r15 (B4), dev tools or a hidden run, sandboxed saves; `guest_state_backpack=1`: the pack's customization block `[equipment +0x4CB8] +0x3E0` (docs/coop-session.md "The guest's saved state", her pack). Edits go through a copy of the live block and the game's own commit `0x142937010` (bit 4 set for a pouch change), never the menu's editor `[0x147BEB0E0]`. `3 0` dump: one `[gstate] pack dump cell i (x, y): type, id, anchor, rot, flags, +0x1E, entity, payload` line per used cell, then `[gstate] pack dump: n cell(s) used; layout ... (ok \| why not); figure f, colour c, cover worn w level l durability d; state bits 0x..; id counter n; figure entity yes\|none; the menu editor's cached block ...; hash h` and her Sam's pieces. `3 1 <colour>` the paint (ShaderColorIndex), `3 2 <0..8>` the figure, `3 3 [cell]` a 1x1 patch moved to a free cell (added when there is none; a fresh id), `3 4` a grenade pouch removed (none: logged, nothing changed); each logs `[gstate] pack TEST: <what>: committed: ...` and, 3 s later, the pieces the capacity recompute moved or deleted. `3 5 [colour] [figure]` (the guest) her layout set to a test layout (colour, figure, a patch) and put on through the real apply (fresh ids, the commit, bit 4, the verify: `[gstate] pack: world #N: her layout put on (try 1): ...`, `after the apply (+x s): her layout is on (ok)`); `3 6` the same with this world's latest unlocked figure and patch (the earlier-save test). `3 7` the unlock table (`[gstate] pack unlock: ...`: each option, figure and cover item, the colour list). |

Byte checks (the guest, at her first put-back; a mismatch turns off only that field, `[gstate] guest: byte check FAILED: ...`):
the battery refill `0x1427E1010` (`+0x4810 = +0x4814`), RecoverFull's stamina store `0x1427389AB` (`+0x108 = +0x104`), the
health setter `0x1427400F0` and its write `0x14274019B` plus RecoverFull's call of it `0x14273898E`, SetShoesLifeByRate's body
`0x142741860` and its `(max + spare) x rate` `0x1427418EB`; the BB through bb_state's checked SetBBStressByRate. Scenarios:
`two-games-guest-state-rejoin`, `two-games-guest-state-earlier`.

### Resource ledger (`resource_ledger`; round 42 M8 G63; session.ini `resource_ledger`; [coop-session.md](coop-session.md) "The host pays for what she spends")

Code: `native/mod/res_ledger.{hpp,cpp}` (`ledger::Command`), the rules in `native/mod/ledger_rules.hpp` (`Gate`, the LDG1
codec, `Applied`, `CrystalDebit`, `MatchPieces`, `SendDue`, `AmountsText`; `st_ledger_rules_tests`). Row **Resource ledger** on
the Dev tab.

| Action | Numbers | What it does |
|---|---|---|
| `resource_ledger` | `0` | The host: `[kit] ledger status (host): resource_ledger=n (the host pays\|off); the guest takes it yes\|no; n spend(s) paid: <amounts>; short <amounts>; n resend(s) answered seen before; n refused; n fault(s); n waiting; LDG1 received n, dropped n; his chiral crystals N`. The guest: `[kit] ledger status (guest): ...; the host takes it yes\|no; n spend(s) sent: <amounts>; answered n: the host paid <amounts>; n open, n resend(s), n answered seen before, n not paid; LDG1 received n, dropped n; her chiral crystals N (the host's after spend #n: N)`. Read only. |
| `resource_ledger` | `1` | Dev tools or a hidden run, the host_save=1 guest with redirected saves in the host's world: resend the newest answered spend (retry flag). The host must answer `seen before (not debited again)`. |
| `resource_ledger` | `2 <n>` | Same gate: a test spend of n chiral crystals: her `AddChiralCrystalCount(-n)` (sandbox), sent with the dev flag; the host pays it only while his saves are sandboxed (else `refused`). |
| `resource_ledger` | `3` | Round 45 (M10 G80 phase B), any role, read only: the material pieces Sam carries (her terminal's material read: the list item's DSGameRawMaterialtListItem and its index; order cargo and hazards left out): `[kit] material pieces on Sam (host\|guest\|solo): resins n piece(s) a, metals n piece(s) b, ... (n in all, ...)` and up to 16 `[kit]   piece i: NameCode c, <material> amount` lines. The status line (`0`) also ends with `road devotes applied n, refused n[, unsent n] (road_contrib=n, the guest sends them \| the host takes them yes\|no)`. |

Byte checks: see coop-session.md "The host pays for what she spends" (10 + AddChiralCrystalCount; a mismatch: `[kit] ledger
byte check FAILED: ...`; the piece debits use cargo_strip's DeleteBaggage checks). Scenario: `two-games-host-pays`.

### BB state (`bb_state`; round 42 M8 G64; session.ini `bb_state`; [coop-session.md](coop-session.md) "The partner's BB")

Code: `native/mod/bb_state.{hpp,cpp}` (`bbstate::Command`), the rules in `native/mod/bb_rules.hpp` (`Gate`, `DevSetGate`,
`StateOf`, `TierOf`, `PodLook`, the BBS1 codec, `ShouldSend`, `Describe`, `Watch`, `GateVerdict`; `st_bb_rules_tests`). Row
**BB state** on the Dev tab.

| Action | Numbers | What it does |
|---|---|---|
| `bb_state` | `0` | `[bb] <role>: status: bb_state on\|<why off>; reads ok\|FAILED; own <state>; partner takes BBS1 yes\|no; sent n (not sent n, no partner n); partner <state>[ (stale)]; rx n (bad n, old n, link n / dropped n); pod looks n (failed n), prop 0x...`. Read only. |
| `bb_state` | `1` | The probe, read only: `[bb] probe: reads ok; Sam ... param ... (DSPlayerParamComponent): stress S / max M (copy C), danger d, +0x7F71 .., +0x45DD .., +0x7F70 .., flags 5D/5E/5F .., affection level L points P`, the inventory line (`+0x4C81`, pod black, the pod entity and its DSBBPodComponent, the player system's stress-rate and black-request slots), the own pod's light, and gear_look's full dump of the own pod entity (`bb-own-pod`) and of the partner's pod prop (`bb-partner-pod`). |
| `bb_state` | `2 <s> <leg>` | Watches this game's BB for s seconds (default 20): one `[bb] watch <leg> <t> s: <state>` line a second and `[bb] watch <leg> done: n samples: stress first F, min, max, last %, rise R; danger n, rising n samples`. Leg 1 = control, 2 = mirror: kept for `5`. Read only. |
| `bb_state` | `3 <pct>` | Dev tools or a hidden run, ONLY a host_save=1 guest with redirected saves (`bbrules::DevSetGate`; the host and any real save are refused, logged `[bb] <role>: dev: stress set refused: ...`): her stress set through the game's own SetBBStressByRate (`0x1426E7210`, byte-checked; the game applies it on its next player update): `[bb] guest: dev: stress set to 90 % through SetBBStressByRate(0.90) ...`. |
| `bb_state` | `4 <0\|1>` | `1` sends this game's real pod light (when its pod carries the two light variables; complete-100's does not) instead of the tier only; `0` back. |
| `bb_state` | `5 <mirror on>` | The kAgitOnHost gate verdict from the two legs' watches (`bbrules::GateVerdict`): `[bb] gate verdict: control rise R (n samples, danger n, rising n), mirror rise R (...): no effect on the host's BB: kAgitOnHost may stay true` or `the mirror stresses the host's BB: kAgitOnHost=false` (or no verdict: no mirror / a leg under 5 samples). |

Byte checks: see coop-session.md "The partner's BB" (7 read sites + SetBBStressByRate). Scenario: `two-games-bt-gazer-bb`.

### Private room (no action; round 42 M8 G65; session.ini `partner_room_hide`; [coop-session.md](coop-session.md) "The private room and the partner")

No new action. `log_status` shows it: on the player in the room `game state: 0x8000000008 [PrivateRoom|bit39]`, on the
partner `partner=0000000000000000 state=none` for the whole stay. The `[room]` log lines (player_sync.cpp, room_rules.hpp)
tell the rest. There is no scripted room exit: no dev_tools op (the RE facts are in coop-session.md). Scenario:
`two-games-room-hide`.

### Partner map (`partner_map`; round 41 M7 G59; config `partner_map_marker`; [coop-session.md](coop-session.md) "The host on her map")

Code: `native/mod/partner_map.{hpp,cpp}` (`pmap::Command`), the rules in `native/mod/partner_map_rules.hpp` (`GateOf`, `Decide`,
`NoteVanished`, `PickLetter`, `MarkedText`; `st_partner_map_rules_tests`); the pool's read / add / remove in `dev_tools.cpp`
(`dev::MapMarkerPool`, `MapMarkersRead`, `MapMarkerAdd`, `MapMarkerRemove`). Row **Partner map** on the Dev tab.

| Action | Numbers | What it does |
|---|---|---|
| `partner_map` | `0` | Any role: `[pmap] status (guest\|host\|solo): on\|off ...; <why>; marker E0 id n at (...) D m from the host's pose (...) (pose S s old, on her map yes\|no, D m from her); placed S s ago; n add(s), n move(s), n remove(s), n fail(s), n reached, n removed on her map, n taken back; hidden below 50 m, shown from 80 m`, then one `[pmap] pool <slot>: id n at (...)[ (the partner marker)]` per active user marker and `[pmap] pool: n user marker(s), k of them the partner marker`. |
| `partner_map` | `1 <0\|1>` | The guest: off / on for now (`[pmap] guest: partner marker switched off\|on for now (debug action)`; off removes it at once, on places it again on the next 1 Hz step). The host: refused (never on the host). |

### Ping (`ping`; round 41 M7 G60; config `ping_relay`; [coop-session.md](coop-session.md) "Pings")

Code: `native/mod/ping_relay.{hpp,cpp}` (`ping::Command`), the rules in `native/mod/ping_rules.hpp` (`Encode`, `Decode`,
`GateOf`, `DetectStep`, `ShowDecide`, `PingText`; `st_ping_rules_tests`); the pool through dev_tools' byte-checked
`MapMarkersRead` / `MapMarkerAdd` / `MapMarkerRemove`. Row **Ping** on the Dev tab.

| Action | Numbers | What it does |
|---|---|---|
| `ping` | `0` | Any role: `[ping] status (guest\|host\|solo): <gate>; partner takes PNG1: yes\|no; sender: n sent, n not sent, n held by the 2 s gap, n without a partner, last step: <why>; receiver: n rx, n bad, n placed, n removed, n gone, n dropped, n fail(s), n without a free route; ping marker E0 id n at (...) placed S s ago; <why>`, then one `[ping] pool <slot>: id n at (...)[ (the ping marker)]` per user marker and `[ping] pool: n user marker(s), k of them the ping marker`. Read only. |
| `ping` | `1 <m east> <m north>` | Sends a test ping (PNG1 kind 1) at that offset from this game's Sam, to a partner that takes PNG1: `[ping] <role>: sent #n (seq s): a test ping at (...)`. Nothing is added on this game; the partner shows it as any ping (a guest: her sandbox marker; the host: an info-log line). |

### Hey (`hey`; round 42 M7 G60 follow-up; config `hey_relay`; [coop-session.md](coop-session.md) "The Hey relay")

Code: `native/mod/hey_relay.{hpp,cpp}` (`hey::Command`), the rules in `native/mod/hey_rules.hpp` (`Encode`, `Decode`, `GateOf`,
`Decide`, `FlagsOf`; `st_hey_rules_tests`); the play through `pvoice::PlaySituation`. Row **Hey** on the Dev tab. Ops 1 and 2
are sandbox-only: dev tools on and this game's saves redirected (`dev::RealSaveRefusal`), never on a real save.

| Action | Numbers | What it does |
|---|---|---|
| `hey` | `0` | Any role: `[hey] status (guest\|host\|solo): <gate>; partner takes HEY1: yes\|no; watched: on foot yes\|no[ - why], on a zipline yes\|no[ - why]; this player Sam: yes\|no[ (sent as Sam: test)]; sender: n shout(s) (n dev), n not queued by the game, n not this game's Sam, n sent, n held by the 2 s gap, n without a partner, n not sent, n record(s) lost; receiver: n rx, n bad, n played, n not played (a gate or the game), n duplicate, n unknown, n not Sam, n voice_sync (n heard as the talk, n not), n rate; Fragile's line: on\|OFF[ - why], n call(s), n played, n not played, loads n, fails n, late n, releases n, held\|not held; link: n HEY1 received, n dropped` (round 45: the Fragile part counts a Fragile-suit partner's calls, which play her line "Hey Sam."). Read only. |
| `hey` | `1 [n]` | A dev shout: the game's own voice check `0x142717F30` and enqueue `0x1427352E0` on this game's Sam (a `DSPlayerEntity`) with the on-foot call situation n (0..3, `0x144BD1660`), as the shout handler calls it: `[hey] <role>: dev: Sam shouts situation 0x62F7EBFD (the on-foot call 0) through the game's enqueue: check 1, queued 1`; then it goes out as any shout of this player (flag dev). Refused (logged) with dev tools off, a real save, or a failed byte check. |
| `hey` | `2 <0\|1>` | Test only: 1 this player's shouts are sent as Sam's (flag Sam) although the character is not Sam, so the partner's play path can be run with a Fragile guest; 0 back to the character's: `[hey] <role>: test: this player's shouts are sent as Sam's (hey 2 1)`. Since round 45 a partner game that draws her as Fragile's porter suit plays her line "Hey Sam." anyway (the body view wins: never Sam's voice from her body). |

### Like relay (`like_relay`; round 48 M14 G123; config `like_relay`; [coop-session.md](coop-session.md) "Likes from the guest")

Code: `native/mod/like_relay.{hpp,cpp}` (`likes::Command`), the rules in `native/mod/like_rules.hpp` (`GateOf`, `EntryLikes`, `NewLikes`,
`OutAdd` / `OutTake` / `OutDrop`, `IdOf`, `Accept`, `PopStep`, `RxDrop`, `MakePop`, `CounterOf`; `st_like_rules_tests`) and the
message in `native/mod/scene_rules.hpp` (`EncodeLike` / `DecodeLike`, SCN1 type 12). Row **Like relay** on the Dev tab. Ops 1 and 2
are test only: a hidden run, or dev tools on with this game's saves redirected (`dev::RealSaveRefusal`), never on a real save
(`[like] <role>: test refused: ...`). No UI of the mod's: log lines, the game's own like counter pop, Sam's line and one info-log
line (the user's native-UI rule).

| Action | Numbers | What it does |
|---|---|---|
| `like_relay` | `0` | Any role: `[like] status (host\|guest\|solo): <gate>; partner takes LIKE: yes\|no; show path ok\|OFF[ - why]\|n/a; read path ok\|OFF[ - why]\|n/a; guest: n dropped item(s) read (n with none, n unreadable), n sent (n like(s)), n not sent, n waiting, n dropped, n test; host: n rx, n duplicate, n shown (n like(s)), n pop(s) not queued, n ReceivedLike asked, n info-log line(s), n like(s) dropped, counter after the pop: n unchanged, n changed`. The side a game does not use reads `n/a`. Read only. |
| `like_relay` | `1 [n]` | The guest: n test likes (default 1, at most 99) put in her outbox as hers (flag test) and sent as LIKE through the real send path: `[like] guest: test: n like(s) queued as hers (like_relay 1)`, then `[like] guest: sent #k (id 0x........): n like(s) (test)`; the host logs `[like] rx n (...)`, `shown #k`, `pop #k` and `3 s after pop #k`. |
| `like_relay` | `2 [n]` | The host: n test likes shown here as if she sent them (no link needed; the same show path): `[like] host: test: n like(s) shown here as if the guest sent them (like_relay 2)`. |

### Npc double (`npc_double`; round 48 M14 G129; config `npc_double_guard`; [coop-session.md](coop-session.md) "Partner activity, the tag's gates, lifts and doubles")

Code: `native/mod/npc_double.{hpp,cpp}` (`npcdouble::Command`), the rules in `native/mod/presence_rules.hpp` (`StoryCode`,
`LocationMatches`, `DoubleGuard` / `DoubleStep`; `st_presence_rules_tests`); the body choice in `player_sync.cpp`
(`RealBodyToShow`: the porter body while the guard is on). Row **Npc double** on the Dev tab. Op 1 is test only: a hidden run,
or dev tools on with this game's saves redirected (`dev::RealSaveRefusal`), never on a real save. Read only otherwise: the walk
reads the World's entity list (byte-checked World::AddEntity, `[double] the world's entity list read from [0x147BC4E70]+0x438
(2 byte checks ok)`); nothing is sent or written. No UI of the mod's (the user's native-UI rule): only the partner body changes.

| Action | Numbers | What it does |
|---|---|---|
| `npc_double` | `0` | `[double] status: npc_double: on\|off, character '<code>\|-', guard ON\|off (entries n), scans n, nearest <m> m (<location>\|-), test <m> m, faults n`. The character is the partner body's story code (`fgl` for Fragile; `-` for Sam, the porters, the guard, the medic). Read only. |
| `npc_double` | `1 <m>` | A test double `<m>` meters from the partner body, fed to the guard as if the world held one (`-1` takes it away): `[double] test double on\|off (<m> m from the partner body)`; within 30 m the guard turns on (`[double] guard on (#n): ... (test double, action npc_double 1) ...`) and the partner shows as the porter body; taken away, `guard off after <s> s: no '<code>' within 40 m for 5 s` and the partner's own body comes back. Refused outside a hidden run or redirected saves: `npc_double 1: hidden runs or dev tools on redirected saves only`. |
| `npc_double` | `2` | A scan to the log: every entity within 40 m of the partner body, `[double] scan: <m> m <entity> <location>` with `<- the partner's character` on a double, or `(the partner's character, not a double: hidden\|the mod's own hologram)`; then `[double] scan: n entities in the world, n within 40 m of the partner body, character '<code>'` and `npc_double scan: nearest '<code>' <m> m (<location>)`. Needs a partner body (`npc_double 2: no partner body`). |

### Look sync (`look_sync`; round 48 M14 G120 + G128; config `look_sync`; [coop-session.md](coop-session.md) "The partner's look: dirt, wet, the skeleton's light")

Code: `native/mod/partner_look.{hpp,cpp}` (`plook::Command`), the rules in `native/mod/look_rules.hpp` (`st_look_rules_tests`).
Row **Look sync** on the Dev tab. Ops 2 and 4 are test only: a hidden run, or dev tools on with this game's saves redirected
(`dev::RealSaveRefusal`), never on a real save. No UI of the mod's: only the partner body's shader variables change.

| Action | Numbers | What it does |
|---|---|---|
| `look_sync` | `0` | `[plook] <role> status: look_sync 1\|0, reads ok\|OFF, on 1\|0, partner takes LOOK yes\|no; sent n (n test, n not sent), rx n (n test); body: n applies (n failed), read back ok n / bad n; carrier: n applies (n failed), read back ok n / bad n; apply on\|off; ours: <our look>`. Read only. |
| `look_sync` | `1` | The probe, read only: Sam's paint object and amounts, the paint window +0xA900..+0xA95C, the battery, and every shader variable of Sam, the partner body and our own body (`[plook] probe: ...`). |
| `look_sync` | `2 <fraction>` | Test: our suit battery set to that fraction of its maximum (`[plook] <role>: test: our suit battery a -> b / max (look_sync 2 f)`); the next LOOK carries it. |
| `look_sync` | `3 <0\|1>` | The partner's look put on its body off / on (off leaves what was put on). |
| `look_sync` | `4 <intensity\|-1>` | Test: our skeleton lights sent at that intensity, flagged test (`test: our skeleton light sent forced`, `test: forced intensity X`); `-1` sends them as the game shows them again. |

### Settings match (`settings_match`; round 48 M14 G126; config `settings_match`, `difficulty_follow`; [coop-session.md](coop-session.md) "Difficulty between the two games")

Code: `native/mod/settings_match.{hpp,cpp}` (`setmatch::Command`), the rules in `native/mod/settings_rules.hpp`
(`st_settings_rules_tests`). Row **Settings match** on the Dev tab. Ops 1 and 2 are test only: a hidden run, or dev tools on with
this game's saves redirected (`dev::RealSaveRefusal`), never on a real save. No UI of the mod's: one line in the game's own info
log on a mismatch.

| Action | Numbers | What it does |
|---|---|---|
| `settings_match` | `0` | `[settings] <role> status: settings_match 1\|0, reads ok\|OFF, on 1\|0, partner takes SETS yes\|no; ours <difficulty> (changes n), the partner's <difficulty>; compare the same\|MISMATCH\|unknown (n mismatch(es)); sent n (n not sent), rx n; info-log lines n queued, n not; follow on\|off (n write(s), n failed); language (sub_lang 1\|0) ours <ELanguage>, the partner's <ELanguage>, partner takes it yes\|no, note posted\|tried\|none` (round 18: the written languages in SETS; 0 = not known / not sent). Read only. |
| `settings_match` | `1 <d>` | Test: our profile difficulty byte (EDSPlayerProfileValueType 6, the byte the options menu stores) set to `d`: 0 Very Easy, 1 Easy, 2 Normal, 3 Hard, 4 Very Hard; `-1` one that differs from the partner's (Normal, or Hard when the partner plays Normal); `-2` the partner's; `-3` back to the value before the first test (`[settings] <role>: test: our difficulty a -> b (settings_match 1 d)`). Our next SETS carries it, flagged test. Memory only (the profile is not marked for saving). |
| `settings_match` | `2 <0\|1>` | Test: difficulty_follow off / on for this process (only a sandboxed guest follows; `difficulty follow ON\|off for this process (settings_match 2)`; off puts her own value back: `difficulty follow stopped (settings_match 2 0): her own <d> back`). |

### Crash test (`crash_test`; round 49 M15 G132 + M2 G13; [coop-session.md](coop-session.md) "Logs, session header and crash dumps")

Code: `st::crash::Command` in `native/mod/dllmain.cpp`, the writer in `native/mod/crash_dump.{hpp,cpp}`, names and masks in `native/mod/log_rules.hpp` (`st_log_rules_tests`). Row **Crash test** on the Dev tab. Ops 1 and 2 are test only: a hidden run, or dev tools on with this game's saves redirected (`dev::RealSaveRefusal`), never on a real save. No UI: log lines only.

| Action | Numbers | What it does |
|---|---|---|
| `crash_test` | `0` | The writer's status: `minidumps on\|OFF, folder <dir>, written this run n (test n), dumps in the folder n, real crash dump used\|unused, faults at the exit n`. |
| `crash_test` | `1` | The next per-frame tick faults: `[crash] test: the per-frame tick faults now (a null write inside the tick's guard)`, then the existing path: `[mod] EXCEPTION in the per-frame sync: co-op disabled for this run (the game keeps running)`, every system's emergency stop, `[coop] host-held save session STOPPED (<role>)`. The guard absorbs the fault (`[seh] absorbed 1 fault(s) ... passed to the game's report 0`): no minidump. Refused when the sync is already off. |
| `crash_test` | `2` | A test minidump through the same writer thread: `crash\crash-<time>-<pid>-test.dmp` and its note, `[crash] minidump written: ... no exception (a test dump)`. At most 3 a run; the launcher's crash card ignores test dumps. |

### Steam selftest (`steam_selftest`; round 49 M15 G131; [coop-session.md](coop-session.md) "Steam networking")

Code: `native/mod/steam_selftest.{hpp,cpp}` (`steamtest::Command`), the transport in `native/net/steam_transport.cpp`, the link v2 test end in `native/net/steam_link_harness.cpp`. Row **Steam selftest** on the Dev tab. Op 1 is test only: a hidden run, or dev tools on with this game's saves redirected (`dev::RealSaveRefusal`). It uses only the user's logged-in Steam client and our own SteamID: nothing reaches another PC, no game-server call. No UI: log lines only. In a UDP game Steam is acquired for the test (`steam::WantPump`).

| Action | Numbers | What it does |
|---|---|---|
| `steam_selftest` | `0` | The last verdict: `verdict pass\|fail[, reason r]; messages to self delivered\|not_delivered\|not_run; messages-leg pair ok\|<reason>\|not_run`. |
| `steam_selftest` | `1` | On its own thread (45 s cap): G `[steamtest] G: Steam ready (Messages002 yes, Sockets012 yes, Utils004 yes)`; P an in-process `CreateSocketPair` (no network loopback) with two of our SteamTransports on the connection leg, the session.ini send config applied (`[steamtest] steam=config; ...; result=ok`) and two link v2 ends: `[steamtest] P: pair handshake N ms, frames 500/500, reliable 64/64, released N/N, bad identity 0, send_fail 0, faults 0, send config ok`; M `SendMessageToUser` to our own SteamID on test channel 0x5354: `[steamtest] M: SendMessageToUser(self) result 1 (1 = ok), received 1 (matching 1, from our own id 1) ...`; E (when M delivered) two of our transports on the Messages leg through our own SteamID (channels 0x5355 / 0x5356): `[steamtest] E: messages-leg handshake N ms, frames N/300 ..., reliable 32/32, released N/N, ...; quick status read (...)`; last `[steamtest] verdict pass\|fail (...)`. A fault inside steamclient sets the process-wide fault latch (as the link's own transport would). |

### Visit selftest (`visit_selftest`; friendly visits; [coop-session.md](coop-session.md) "Friendly visits")

Code: `native/mod/visit.{hpp,cpp}` (`visit::Command`), the lobby proof in `native/mod/steam_lobby.{hpp,cpp}`
(`lobby::Command`). Row **Visit selftest** on the Dev tab. No UI: log lines only. Op 1 is test only (a hidden run, or dev
tools on with this game's saves redirected) and is refused while a visit uses the lobbies in this game.

| Action | Numbers | What it does |
|---|---|---|
| `visit_selftest` | `0` | `[visit] visit: <host\|visitor\|off>, <state>, matchmaking <broker\|lobbies\|none>, link <per-visit\|as configured>; visit selftest: <the lobby selftest's last verdict>`. |
| `visit_selftest` | `1` | On its own thread (45 s cap; Steam acquired in a UDP game too): `[lobby] interfaces: SteamMatchMaking009 = <ptr> (user n), SteamUtils009 = <ptr>; 20 flat exports byte-checked`; S1 CreateLobby (public, 2) polled to its `LobbyCreated_t`; S2 SetLobbyData `st=1 st_build st_selftest=1 st_open=0` + joinable, read back (no visitor ever matches a selftest lobby); S3 members 1, member 0 and the owner are us; S4 a chat line (`STV1 selftest`, no code) to our own lobby read back with GetLobbyChatEntry; S5 RequestLobbyList with the selftest filter, worldwide (whether the account's own lobby is listed is logged as it is: on 2026-12-10 it was not); S6 LeaveLobby; `[lobby] verdict pass\|fail (<reason>): <facts>`. |
| `visit_selftest` | `2` | Hidden runs only, a visitor during a visit: the rule probe. Sends straight to the host what her own game never sends in a visit (her config forces those off), as a modified visitor would: a forged LDG1 spend (1 chiral crystal), a lethal HIT (key 0x3FFE, attack 0x47), a VOWN CLAIM of a roadster (0x041FFE) and a CUTASK. `[visit] probe: ...` per message, then `[visit] visitor: the rule probe: visit probe: ledger probe sent; lethal probe sent; claim probe sent; cutask probe sent`. The host must answer each with `[visit] host: refused (<rule>): ...`. |
| `visit_selftest` | `3` | The refusal counts of this visit: `[visit] visit refusals: remreq n, ledger n, lethal n, claim n, cutask n, pull n, vehicle_hit n, blocked n (rules on\|off)`. |

### Throw sync (`throw_sync`; round 46 M12 G101; config `throw_sync`; [coop-session.md](coop-session.md) "Throws")

Code: `native/mod/throw_sync.{hpp,cpp}` (`throws::Command`), the rules in `native/mod/throw_rules.hpp` (`KindOf`, `PropKeyOf`,
`SendVerdict`, `Encode`, `Decode`, `ArcAt`, `Predict`, `RxTable`, `ThrowOurs`, `GateOf`; `st_throw_rules_tests`). Row **Throw
sync** on the Dev tab. No UI: log lines only (the user's native-UI rule).

| Action | Numbers | What it does |
|---|---|---|
| `throw_sync` | `0` | Any role: `[throw] status (host\|guest): <gate>; watched: yes\|no[ - why]; partner takes THR1: yes\|no; sender: n throwable(s) seen (n ours, n enemies', n others), n test throw(s), n sent, n ended, ...; verdicts: sent n, no kind n, not ours n, mirror n, far n, full n; her newest throw: yes\|none (s ago, electric in 15 s: 0\|1); receiver: n THR1 (n bad, n dup, n full), n began, n ended, n drawn, n never drawn; props: n (n ready), n load(s), n failed, n removed; link: n THR1 received, n dropped`. |
| `throw_sync` | `1 <kind> [speed]` | Hidden runs, or dev tools on redirected saves: a test throw from this game's Sam (no game entity): a ballistic arc from 1.6 m up and 0.4 m ahead of Sam along his facing, 35 deg up at `speed` m/s (default 14), ended 1.6 m below its start or after 4 s. Sent as THR1 (flag kTest) through the real send path every 100 ms and taken as her newest throw (`OwnThrowNear`, for the capture's throw rule). Kinds: 1 grenade, 2 hematic, 3 electric, 4 smoke, 5 EX, 6 launcher shell, 7 spear. Logs `[throw] <role>: ours #n: a test throw ...`, `#n sent to the <partner>: THR1 id n, <kind> (test), at (..), velocity (..)`, `#n (<kind>, test) ended (landed: ...)`; the partner's game logs `the <role>'s #n began`, `prop 'w_...' shown at (..), d m from this Sam`, `ended (burst) at (..) after s, n sample(s), drawn at n place(s), highest h m above its start`. |
| `throw_sync` | `2 [kind \| 0]` | The props for the partner's throws of that kind (0 every kind) loaded now, hidden 30 m under Sam with their collision off (`prop 'w_...' ready (hidden, collision off)`); they are kept 120 s after their last use. |

### Bt sense (`bt_sense`; round 46 M12 G103 + G104, round 47 M13 D3; config `bt_sense`, `bt_sense_marker`, `bt_sense_hunt`; [coop-session.md](coop-session.md) "BTs that sense the partner", "A real hunt from her body")

Code: `native/mod/bt_sense.{hpp,cpp}` (`bt::sense::Command`), the rules in `native/mod/bt_sense_rules.hpp` (`Sense`,
`TrackTable`, `EncodeHgz` / `DecodeHgz`, `HereOf`, `SenseNoticeWant`, `EpisodeStep`, `MarkDecide`, the texts;
`st_bt_sense_rules_tests`); docs/enemy-sync.md 26.8. Row **Bt sense** on the Dev tab. No UI beyond the game's own info log and
(her sandbox only) one of her game's own user markers (the user's native-UI rule). Refused after an emergency stop and while
`bt_sense=0`, `bt_sync=0` or not in a two-game session.

| Action | Numbers | What it does |
|---|---|---|
| `bt_sense` | `0` | Any role: `[bt] sense: status (action): sense: senses her now n, rises r falls f, fed k; HGZ sent n (end e, skip s) got g bad b; host-only now n episodes e; marker D0\|none (added a moved m removed r gone g fail f); last <send why> / <marker why>` and one line per tracked gazer: `[bt] sense: record loc L (field F name): senses her \| does not sense her`. Round 47 (M13 D3) adds `[bt] sense: hunt from her body: on\|off; starts n, fail f, episode #e on (its hunt started)\|on\|off; last: <why>` and, in the status, `hunts n (fail f, up yes\|no, episode e)` on the host or `his hunts at her n (up yes\|no)` on the guest. Reads only (the hunt start itself runs from the tick, never from this action; `bt_sense_hunt=0` turns it off). Round 48 appends `; lasted 3 s n, short s; hold on\|off (checks ok\|FAILED\|not run): holds h, let go l, dropped d, fail f[, held now]` to that line and `lasted n, short s; holds h, let go l, dropped d, fail f` to the host's `hunts` part of the status (`bt_sense_hunt_hold=0` turns the hold off). |
| `bt_sense` | `1 [m]` | Hidden runs only, the host only: a test HGZ entry (field 0, loc 7E570001, "senses her" + the test bit) `m` metres north of the partner's body (default 20), sent once a second for 10 s, then the end message: `[bt] sense: host: HGZ sent (test, n left): a host-only test entry loc 7E570001 ...`. Her game treats it as a host-only gazer (her episode, her info-log line, her user marker on a host_save=1 guest). Nothing changes in either world. |

### Catcher link (`catcher_link`; round 46 M12 G105; config `catcher_link`; [coop-session.md](coop-session.md) "Catcher fights after a capture")

Code: `native/mod/bt_catlink.{hpp,cpp}` (`bt::catlink::Command`), the rules in `native/mod/bt_catlink_rules.hpp`
(`PairCatchers`, `KeepPairs`, `FollowLife`, `Measure`, `HostGate`, `SeqRing`, `Rate`, `RetreatDue`, `PickTarget`;
`st_bt_catlink_rules_tests`); docs/enemy-sync.md 26.9. Row **Catcher link** on the Dev tab. No UI: log lines only (the user's
native-UI rule). Every line starts `[bt] catlink:`. Ops 1, 2, 4 and 6 need dev tools on a sandbox save or a hidden run; op 3 a
hidden run. `catcher_link` is on by default since 2026-12-06 (the user's decision; 0 is the opt-out).

| Action | Numbers | What it does |
|---|---|---|
| `catcher_link` | `0` | Any role: `[bt] catlink: status (action): catlink: <role>, peer takes it ...; host: applied n refused r dup d ...` and `[bt] catlink: records: n in this world`, then one line per catcher record: `[bt] catlink: record KKKKK Quad (type 1) live\|gone at (x y z) d m: comp found\|none life L / M, parameter radius R m, retreat r dismiss d grabbed g timer t`, and on the guest one per pair: `[bt] catlink: pair Quad host KKKKK <-> hers KKKKK (d m), comp found, follows n`. Reads only. |
| `catcher_link` | `1 <amount> [n]` | The host or solo: n (default 1) direct test applies of `amount` on this game's own nearest catcher through the host's apply and gate: `[bt] catlink: host: hit test #n on quad KKKKK (5.0): applied (life 100.0 -> 95.0)`. Writes this game's catcher life (the same path as her relayed hits). With `boss_hits_lethal=1` (the default) the apply that would end it writes 0.01 and adds `(boss_hits_lethal=1: it ends it: the game's own finishing hit next)`; then the finish lines: `his Quad KKKKK finish: game hit #1 (attack 0x168, 100) handed to the game's own damage path (OnHit)` and `his Quad KKKKK FINISHED by the game's own apply (life 0.00 after 1 game hit(s), t ms; her hit #n): its death and DEFEAT are the game's` (else `finish ended: ...` / `NOT finished: ...`); needs `enemy_hits` on (solo: `ini enemy_hits=1`). Round 47 M13 D2. Hidden runs, or `dev_tools=1` on redirected saves only (else `catcher_link 1: hidden runs, or dev tools on redirected saves only`); a host on his real save also refuses her kind-4 test hits (`test_off`), even with `dev_tools=1` (review M12). |
| `catcher_link` | `2 <amount> [n]` | The guest, when the host takes the link: n (default 1) measured test hits (kind 4) relayed to the host's catcher (her pair's, else his nearest in her view), one per 300 ms. The host logs `host: her hit #n on quad KKKKK (kind 4 test, 5.0 measured): applied (life a -> b)`; she logs `guest: her hit #n on the host's quad KKKKK: applied on the host (life a -> b)` and her paired catcher follows. |
| `catcher_link` | `3 <cmd>` | Hidden runs only: the game's catcher command FUN_142A928C0(cmd) without a hook (0 the open-world bring, 1 all retreat): `[bt] catlink: <role>: catcher command c called (records n; no hook; hidden run)`. |
| `catcher_link` | `4` | The guest (hidden runs): her paired catchers retreat now through the single-target DsNotify 0x3DC0213F: `[bt] catlink: guest: her catcher KKKKK told to retreat (catcher_link 4 (test)): ...`; their dismiss flag +0x271 is set, GONE follows. |
| `catcher_link` | `6 [attack] [amount]` | The guest with host_save=1 (round 47, M13 D2; hidden runs only, review M13d: her detour relays the hit as an ordinary kind-3 hit the host applies without his tools gate): one real game DamageInfo (attack default 0x168 BloodGrenadeBlast, amount default 1.0, no owner) on her first paired catcher through the game's OnHit (`ecombat::TestHitEntity`), so the measure detour measures a real hit of the game: `[bt] catlink: guest: real test hit #n on her paired Quad KKKKK (attack 0x168, 1.0, through the game's OnHit; detour calls n so far): delivered`, then `her hit #n on her Quad KKKKK: 4.17 measured (attack 0x168; her life 100.0 kept), relayed for the host's KKKKK: sent`, and the host's `(kind 3 her hit, attack 0x168, 4.2 measured): applied`. No damage within 3 s is logged. Op `0` adds `[bt] catlink: finishes (action): boss_hits_lethal=1; started n, done n, gone n, spent n; game hits n (not delivered n); Titan game hits n; guest real test hits n, detour calls n, measured n relayed n`. |
| `catcher_link` | `5` | Any role (round 47, M13 G106): `[bt] catlink: puppet status (action): catpuppet: on; bodies N (shown N); loads ...` (or `catpuppet: off (...)`) and `[bt] catlink: census (action): n record(s)`; a record not logged before gets its census line `[bt] catlink: census: record KKKKK Quad (type 1): components base, quad damage; life 100.0 / 100.0 (base +0x13C)`. Read only. Config: `catcher_link_types` (default quad), `catcher_puppet` (default 1), `boss_link_census` (default 1); [coop-session.md](coop-session.md) "Catcher types, the boss census and the one-sided puppet". |
| `catcher_link` | `0` / `1` / `2` on a Titan | Round 47 (M13 G108), with `titan` in `catcher_link_types`: `0` adds, for a Titan record, `[bt] catlink: record KKKKK Titan live at (x y z) d m: titan damage found, life L / M, flags 0x..., phase p of n (lo-hi ...)` (its [DSCatcherTitanDamageComponent+0x880]+0x50 / +0x54, +0x134 and the phase table [dmg+0x8A8]). `1` on the nearest record when it is the Titan: the Titan apply (life - amount, never across its current phase, never below 1): `solo: hit test #n on Titan KKKKK (5.0): applied (life a -> b)`, `applied (held at the Titan's phase floor)` or `his Titan is at its phase floor ...`; with `boss_hits_lethal=1` a hit at the phase floor goes to the game's own damage path instead, at most once a second: `Titan KKKKK at its phase floor (life L): her hit #n handed to the game's own damage path (attack 0x168, d): delivered` (round 47 D2; built, not run). `2` aimed at his Titan: sent only when the host's scene CAPS say kCap2TitanLink, else `guest: test hit for the host's Titan KKKKK NOT sent: the host does not take Titan hits ...`. No hidden run has had a Titan yet; [coop-session.md](coop-session.md) "The Titan link". |

### War gimmicks (`war_gimmicks`; round 47 M13 G111; config `war_gimmicks`; [coop-session.md](coop-session.md) "War-section gimmicks")

Code: `native/mod/war_gimmicks.{hpp,cpp}` (`war::Command`), the rules in `native/mod/war_rules.hpp` (`WarArea`, `FreezeOf`,
`FireLogged`, `Count`, `CensusLogDue`, `PickBurst`, `BurstShots`, `BurstRadius`; `st_war_rules_tests`); the host's shells to the
guest through throw_sync (`Kind::war_shell`, `ShellVerdict` in `native/mod/throw_rules.hpp`). Row **War gimmicks** on the Dev tab.
No UI: log lines only (the user's native-UI rule). Every line starts `[war]`.

| Action | Numbers | What it does |
|---|---|---|
| `war_gimmicks` | `0` | Any role: `[war] status (host\|guest): fire hooked yes\|no; her launchers <freeze>; fires n, held n; shells: the guest takes them (kCap2WarShells)\|the host's drawn here (throw_sync)\|...`, then the census `[war] <role>: census (war_gimmicks 0) (WW1\|WW2\|Vietnam, area a): launchers n (enabled n, bursting n, aimed at this Sam n), airplanes n, fixed guns n` and one line for each of the 12 nearest launchers (id, place, distance, enabled, burst, shots left, target mode). `<freeze>` is `frozen: ...`, `frozen (held until she leaves this section ...)` or `not frozen (<why>)` (not a guest, host_save=0, the fire not hooked, not in a war section, the host's area not known, the host not in this section). Reads only. |
| `war_gimmicks` | `1 [shots] [radius]` | Hidden runs, or dev tools on redirected saves (else refused): the nearest launcher within `radius` m (default 600, 10..2000) that can aim (target mode 1, a point, or mode 0 with a target entity) gets a burst of `shots` (default 3, at most 10): its shots left (+0xB8) and its burst flag (+0xBD) are set and the game's own launcher update fires them. Logs `[war] <role>: test burst (hidden run): launcher N at d m (target mode m, ...), k shot(s): set (the game's update fires them\|held here: her launchers are frozen)`, then per shot `test burst fire #n (launcher N): fired, a shell made in this world` (the host; his throw_sync logs `war shell #n: a DSMortarShell from launcher N ...: tracked, sent to the guest (the test burst's)`) or `held, no shell made in this world` (a frozen guest). Writes this game's launcher only. |

### Section content (`section_content`; round 47 M13 G112 / G113; config `section_content`, `postgame_follow`; [coop-session.md](coop-session.md) "Story content and rematches")

Code: `native/mod/section_content.{hpp,cpp}` (`content::Command`), the rules in `native/mod/content_rules.hpp` (`kItems`, `Find`,
`FormatItem`, `ProfileOf`, `WatchStep`, `NoticeText`, `NoticeRouteOf`, `PostGameTick`; `st_content_rules_tests`); the arm in
`native/mod/coop_session.cpp` (`HostPostGameReturn`). Row **Section content** on the Dev tab. No UI: log lines only, and the guest's
one info-log line for the host's start (the user's native-UI rule). Every line starts `[content]`. The full line is logged; the reply
is cut at 160 characters.

| Action | Numbers | What it does |
|---|---|---|
| `section_content` | `0` | Any role: `[content] section_content: <role> on\|off; in progress: <ids>\|none (n starts, n ends); notices n (n queued); post-game on\|off: roll on\|off, n roll(s), n return(s), n given up; stand-in ON\|off`. |
| `section_content` | `1 <id>` | Any role: the catalogue row of a mission id and its co-op path from this game's session.ini (`id 20615 (Order 65, no episode, area 600): the Higgs rematch (20615), Higgs, base 615; co-op path here: puppet (...)`), or `mission id N is not catalogued (18 items)`. Reads only. |
| `section_content` | `2 <0\|1>` | The host; hidden runs, or dev tools on redirected saves (else refused): a stand-in staff roll on / off. Only this module's post-game watch and the follow save's safe point see it (EndingStaffRoll, gs bit 52); nothing in the game changes. Turned off, the post-game return follows at the first 5 s clean. |

### World cargo (`world_cargo`; round 43 M9 G68; config `world_cargo`; [coop-session.md](coop-session.md) "World cargo")

Code: `native/mod/world_cargo.{hpp,cpp}` (`wcargo::Command`), the rules in `native/mod/world_cargo_rules.hpp` (`GateOf`,
`EncodeCensus` / `DecodeCensus`, `EncodeRequest`, `EncodeAnswer`, `Table::Merge` / `Claim` / `HostPickedUp` / `LinkLost`,
`PickCensus`, `PropFor`, `RefusalNotice`; `st_world_cargo_rules_tests`). Row **World cargo** on the Dev tab. Op 3 is
sandbox-only: dev tools on and this game's saves redirected (`dev::RealSaveRefusal`), never on a real save. Pieces to drop
come from `dev_cargo 1 <n>` (give) and `dev_cargo 2` (drop).

| Action | Numbers | What it does |
|---|---|---|
| `world_cargo` | `0` | Any role: `[wcargo] status (<role>: <gate>; partner takes BAG1: yes\|no; census: n read(s), n sent (last k piece(s)); partner's census: n received (k piece(s), current\|old), n bad; props: n live, n made, n failed, n removed, read-back error max E m; table: n entr(y/ies), owners n the host / n the guest / n on the ground, n full; requests ...)`, then (the host) one `[wcargo] status:   sid n NameCode 0x... <model> at (...): host slot s, guest slot s, owner <who>` per table entry. Read only. |
| `world_cargo` | `1` | This game's census now, in the log: `[wcargo] <role>: census now: k piece(s) on the ground within 120 m of this Sam (...)` and one line per piece (slot, NameCode, model, case, volume, +0x21, life, place, distance, flags). Read only. |
| `world_cargo` | `2 [sid]` | The guest: a pick-up request to the host for his piece `sid` (0 or none: the nearest prop drawn of his cargo): `[wcargo] guest: pick-up request #n sent to the host for his piece sid s (NameCode 0x...) at (...)`; the host logs his table's verdict, she logs his answer (and, when refused, the one info-log line). Sends only; nothing in either world changes. |
| `world_cargo` | `3 <0\|1>` | The host, test only: 1 the table grants a request when it can although G69's hand-over does not carry it (the table only: no proxy, no piece moves; the race test); 0 back: `[wcargo] host: test: grants are on (the table only)`. |
| `world_cargo` | `4` | The guest (GitHub issue #31, `cargo_follow=1`; coop-session.md "Her copy follows his piece"): her follows of the host's pieces, one `[wcargo] guest: follow status: the host's piece #i NameCode 0x... sid s, first at (...): <where it first lay \| carried by the host (her copy hidden) \| her copy at his piece's place \| her copy taken by her \| no copy of hers>; her copy slot j (on the ground \| taken: on her Sam or a holder \| gone) at (...), n place(s); at its first place in her world now: k piece(s) of that NameCode` per follow. Read only. The host: refused (his world is never moved). |
| `world_cargo` | `5 [NameCode] [m]` | The guest, dev tools and redirected saves (the v1.0.6 Local test report, `cargo_spawn`; coop-session.md "A piece with no copy of hers"): her Sam put `m` (default 0.9) from her copy of the host's piece lying on the ground (a made copy first, else a moved one; optionally of that NameCode), on the far side from his Sam, facing it, through `dev_goto` (`waitworld 45 goto` after it): `[wcargo] guest: to her made|moved copy (slot #j) of the host's piece #i NameCode 0x... sid s at (...): her Sam to (...), 0.9 m from it, facing it (...): goto #n: ...`. For the pad pick-up of a run (pad Y, the game's Carry on Back). |
| `world_cargo` | `7 [NameCode] [m]` | The host, dev tools, `lost_take` on (round 50, r14; coop-session.md "Lost cargo: her pick-up holds his piece"): his Sam put `m` (default 0.9) from the nearest piece of his held (hidden) for the guest (optionally of that NameCode), facing it, through `dev_goto` (`waitworld 45 goto` after it): `[wcargo] host: to his held piece (slot #j, sid s) NameCode 0x... at (...): his Sam to (...), 0.9 m from it, facing it (...); pieces of that NameCode lying there now: n: goto #k: ...` (n counts hidden pieces too: nothing was deleted). For the pad pick-up that the can-move detour refuses. `world_cargo 0` (status) ends with `lost take: on (his pick-up refused), h held now, ... r can-move refusal(s), a answer(s) rx, g order key(s) gained`. r15 (B1): with no hold of that NameCode left, the newest place where a hold ended with his piece shown again (her world loaded again, a link drop) is used instead (the last 4 are kept): `[wcargo] host: to his piece shown again after its hold (slot #j, sid s) NameCode 0x... at (...): ...` (for his pad pick-up after her reload). r15 also appends `; CARRY (r15): <state>, n sent, n received (newest: k piece(s), h held for her, complete\|not complete, serial s, epoch e, t s old), n re-check(s), n hold(s) kept by a re-check, world epoch e` to the status. |
| `world_cargo` | `8 <NameCode> [m]` | Either role, in the world (r15, B1): this world's pieces of that NameCode, read only with fault-free reads: `[wcargo] <role>: pieces of NameCode 0x... in this world: h held, k in a holder, n lying within m m of this Sam (f lying farther): #i held\|in a holder\|lying at (...) d m, order key 0x...[, delivered][, held for her (hidden)]; ...` (m default 30, at most 2000). "held" is a piece in a hand or on a back (the game's held byte 1); a piece of his held for her lies hidden on the ground and is listed as lying, `held for her (hidden)`; also one she took while his cargo menu lists it (r22), which is hidden only once that menu closed. r15 (B2): a material piece also lists `, amount a` (+0x100). |
| `world_cargo` | `9` | The guest, dev tools, `lost_take` on (r15, B1): her world epoch raised by one without a reload, standing in for a world-ready edge that is no new world (a private room exit, a pull, a cutscene's end): `[wcargo] guest: world cargo 9: her world epoch raised to e without a reload ...`, then her remembered held pick-ups that her holders no longer carry are forgotten (`lost take: her world changed (...) (world epoch e): n remembered held pick-up(s) forgotten here (...), k kept (...)`) and her CARRY (BAG1 type 17) goes out at once. The host re-checks every open hold on it: `lost take: her world changed (serial s, epoch e): k hold(s) kept (her first CARRY after it still lists them held for her), 0 shown again`. Changes nothing in either world. |
| `world_cargo` | `10` | Either role, `lost_take` on (r15, B1): the newest CARRY in the log (the host: her newest received; the guest: her newest sent): `[wcargo] <role>: CARRY #q (her newest[ sent]): n piece(s), complete\|not complete, world serial s, epoch e` and one `CARRY slot #j NameCode 0x... sid s <on her back\|in her hands\|on her hips / equipped\|in one of her vehicles\|on one of her carriers>, life l, held for her\|the hand-over's proxy\|hers` per piece. Read only. |
| `world_cargo` | `11 <NameCode>` | The guest, dev tools, `cargo_drop` on (r15, B2; coop-session.md "Cargo she drops, picks up or loses"): her next drop of that NameCode is sent as thrown (DROP how 2), the stand-in for a real throw: `[wcargo] guest: world cargo 11: her next drop of NameCode 0x... goes as thrown`, then at the drop `drop: world cargo 11: her drop of NameCode 0x... goes as THROWN`. Changes nothing in either world by itself. |
| `world_cargo` | `12` | Either role (r15, B2): the host's cargo drop ledger (`[wcargo] host: ledger: her piece #i NameCode 0x... sid s: <state>, his slot j, seq q, answer type t verdict v why w, n s ago`, 60 at most) or the guest's tracks (`[wcargo] guest: track: her piece #i NameCode 0x... sid s: carried\|settling\|lying (<where>), seq q, his piece lies there\|not bound[, DROP waiting]`). `world_cargo 0` also logs `[wcargo] status: cargo_drop: ...` (the ledger's and the outbox's counters, the story lock, the pack clean). Read only. |
| `world_cargo` | `13 [NameCode]` | Either role, dev tools and redirected saves, `cargo_menu_ground`'s byte checks passed (r16, B2; coop-session.md "Menu drops", world-sync.md "The cargo menu's ground carrier"): the cargo menu's put-down stand-in. The newest piece of that NameCode (0: any) on this Sam is taken off its slot with the game's own detach 0x142CA1A70 (piece, 1) and added to the menu's ground carrier `[[0x147BF5148] +0x90]` with 0x142C7DBD0 (carrier, 0, piece, 0, 1), the game's own overflow call. Logs `[wcargo] <role>: menu ground: world cargo 13 (the menu put-down), before: piece #i: +0x21 u, +0x80 0x.., +0x84 0x.., +0x88 0x.., holder slot set\|none (+0 0x.., +1 0x..), at (...), entity index e, <in the cargo menu's ground column \| on Sam \| loose on the ground \| in another holder>; <lies on the ground \| taken> for world_cargo; world ready; menu +0x11B8 0x..`, the same after, and `world cargo 13: piece #i NameCode 0x...: detach ok, add ok`. Her game then sends a DROP as for a hand drop. |
| `world_cargo` | `14 [slot \| NameCode]` | Either role, dev tools and redirected saves (r16, B2): the menu-open adoption stand-in, 0x142CF5130 ([0x147BF5148], piece) on that slot (1..7831), else the nearest piece of that NameCode (a value above 7831), else any piece, lying loose within 4 m of this Sam. Logs the same piece status before and after. On the host, for his piece held for her (lost_take), it also calls the menu's own take onto his backpack (0x142D1A590 through store_guard's `MenuTakeToPack`; the can-move detour answers): `menu ground: world cargo 14: his piece #i held for her (sid s): the cargo menu's take onto his backpack (0x142D1A590): called, reason r (refused\|moved\|other), the piece stayed\|MOVED` (H5: reason 3 expected). |
| `world_cargo` | `15 [1]` | Either role, dev tools and redirected saves (r16, B2): the menu-close release. `15`: 0x142C4FFE0 (the ground carrier, 0): `menu ground: world cargo 15: the menu-close release 0x142C4FFE0 called: n piece(s) were in the ground carrier; menu +0x11B8 0x.. -> 0x..` and per piece `after the release, moved d m: piece #i: ...`. `15 1`: the menu carrier set's +0x11B8 \|= 0x42 (WriteProcessMemory) so the game's own per-frame close path (0x142D1E380 → 0x142D14F10) releases them on its next frame; 400 ms later `world cargo 15 1: the game's close path ran: menu +0x11B8 now 0x.., k piece(s) still in the ground carrier` and the per-piece lines (if the bits are still set, the byte is put back and the line says the close path did NOT run). `world_cargo 0` adds `menu ground (r16): on\|off (...), menu open\|closed\|unread, n read as ground, n move(s) waited, n went after the release, n gave up, n release(s) called, n other type-12 carrier(s), n dev op(s); DROPs waiting for his menu: n` (r16 fixer: the releases the mod called for a piece left 60 s in the closed menu's carrier, pieces whose type-12 holder slot is not the menu's ground carrier, her DROPs his game keeps until his menu lets go). The per-piece lines also name the holder slot's carrier (`its carrier the menu's ground carrier` / `another carrier`). |
| `world_cargo` | `16` | The guest, `lost_take` and `cargo_hold_keep` on (r16, B1; coop-session.md "Lost cargo: her pick-up holds his piece", "r16: her held cargo across a load"): the keep in the log, read only: one `[wcargo] guest: keep status: NameCode 0x... sid s (was her slot #i), cargo id 0x..., pick-up place (x, y, z), condition (contents c, coating k[, a material]), <waiting\|taking\|giving\|taken\|given\|failed[: why]>; twin slot #j, new slot #n` per entry of the last keep, one `[wcargo] guest: keep memo: her slot #i NameCode 0x... sid s, cargo id 0x..., pick-up place ..., condition read\|not read, ...` per remembered held pick-up, then `[wcargo] guest: keep status: on\|<why off>; n entr(y/ies) in the last keep (p pending, her CARRY waits\|her CARRY goes\|done), m remembered held pick-up(s); l load(s) kept, t re-taken, g given, f failed, s skipped, d restored copies deleted on 'released', r twin refusal(s)`. The host has no keep: it gets only the row below. `world_cargo 0` (status) also ends with `; keep (r16): on\|<why off>, l load(s), t re-taken, g given, f failed, p pending` (the host: `the guest's`). |
| `world_cargo` | `16` | Either role (r20, B1, on top of the row above; coop-session.md "Cargo menus and held pieces (r20)"): the cargo menu in the log, read only: one line per piece in its ground column or held for her (`menu dump (now): piece #i NameCode 0x...: in the menu's ground column\|not in the menu[, held for her], +0x80 0x.., +0x90 set\|0`), the panel's row list (count, the first 12 types), one line per row WITHOUT A SLOT, then `+0x11B8 0x.. (bit 0x80 set\|clear), game state 0x...: the menu is UP\|closed; n piece(s) in its ground column, m held for her; k baggage row(s), j without a slot; hold menu (r20): ...` with the counters. |
| `world_cargo` | `17` | Either role, dev tools and redirected saves, a cargo menu up (r20, B1): the menu's own snapshot saved under an own key (0x142C6A000) and restored (0x142CA61C0), what one press of A does; a menu dump before and after, then `world cargo 17: the menu's snapshot saved (0x142C6A000) and restored (0x142CA61C0): called; pieces in the ground column a -> b, rows without a slot c -> d`. With `cargo_hold_menu=0` and a held piece in the column the next panel read can crash the game. |
| `world_cargo` | `18 <NameCode> [m]` | The guest, dev tools and redirected saves (r22): her loose piece of that NameCode nearest her Sam moved `m` meters (0.5 to 20, either sign; default 5) along x in her own world, onto the ground there, with the follow's checked setter: the stand-in for a copy that rolled away. No message says so; the host sees it in her next census. `[wcargo] guest: world cargo 18: her loose piece #i NameCode 0x... moved from (...) to (...) (the stand-in for a roll): ok\|<why not>`. Used by `two-games-menu-lost-roll`. |
| `world_cargo` | `14 <NameCode> 1` | As `14`, for the host's piece held for her, past `cargo_hold_menu`'s filter (r20, B1): puts it into an open menu's ground column, to test the can-move rule by itself. |

### Hand-over (`handover`; round 43 M9 G69; config `handover`; [coop-session.md](coop-session.md) "Hand-over")

Code: `native/mod/handover.{hpp,cpp}` (`handover::Command`), the rules in `native/mod/handover_rules.hpp` (`GateOf`, `KindOf`,
`DecideGrant`, `EncodeHand` / `DecodeHand`, `EncodeProxy` / `DecodeProxy`, `StepHold`, `OnProxyMsg`, `GiveBack`, `NewSlot`,
`WhereOf`, `CensusRevokes`, `LineText`; `st_handover_rules_tests`). Row **Handover** on the Dev tab. Both ops read only. The
hand-over itself has no action: it follows a granted pick-up request (`world_cargo 2`).

| Action | Numbers | What it does |
|---|---|---|
| `handover` | `0` | Any role: `[hand] status (<role>: <gate>; partner takes the hand-over: yes\|no; condition getters verified\|NOT verified): host holds n active, n offer(s), n handed, n returned, n cancelled, n refused; guest proxies n active, n made, n failed, n removed, n removal(s) failed, n gone, n left with her world; rx ...; tx ...`, then one `[hand] status:   hold sid ...` (host) or `proxy sid ...` (guest) line each. |
| `handover` | `1 <NameCode>` | Any role: the pieces of that NameCode in this world: `[hand] <role>: count: NameCode 709475486 (0x2A49BC9E) in this world: 1 piece(s) (0 on Sam, 1 on the ground, 0 elsewhere)`. The save proof's count (before and after a load). |

### Delivery (`delivery`; round 43 M9 G67 + G74; config `delivery`; [coop-session.md](coop-session.md) "Deliveries")

Code: `native/mod/delivery.{hpp,cpp}` (`delivery::Command`), the rules in `native/mod/delivery_rules.hpp` (`GateOf`, `EncodeReq` /
`DecodeReq`, `EncodeAns` / `DecodeAns`, `DecideDelivery`, `Ledger`, `WatchStep`, `StepPending`, `OnAnswer`, `WhyText`, `Retry`,
`DeliveredLine`; `st_delivery_rules_tests`). Row
**Delivery** on the Dev tab. Ops 0, 3 and 6 read only; ops 1, 2 and 4 are the guest's, dev tools and redirected (sandboxed) saves only.
Her own terminal delivery has no action: the detour on the terminal's request builder takes his pieces out of her request and asks
the host (DLV1 type 6); the host's game runs his order's delivery through the game's own path, once per delivery id.

| Action | Numbers | What it does |
|---|---|---|
| `delivery` | `0` | Any role: `[dlv] status (<role>: <gate>; the partner takes the delivery: yes\|no): host ledger n run, n answered again, n completed, n delivered (order not completed), n refused, n failed, n game call(s) (n faulted), job none\|queued\|watching his order; guest n waiting, n asked, n completed, n delivered, n refused, n failed, n given up, n entries taken out by the detour (n faulted, n evaluation(s) skipped, n proxy piece(s) deselected in another order's entry), n not sent to an older build; rx ...; tx ...; n info-log line(s)`, then one `[dlv] status:   delivery #<id> sid ... NameCode ... order ...: <verdict>` line per ledger record (host), one `[dlv] status:   waiting #<id> sid ...` line per pending request (guest), and `[dlv] status:   the mission system's event lists (a save waits while any is not empty): counts a b c d e f; ...` (the six lists at `MS+0x814F0`; a save is dropped after 120 frames while one is not empty). | r15 B3 adds `[dlv] status (r15 B3): delivery_group on|off (the partner takes it: yes|no), delivery_lost 0|2; host: n group(s) received, n run, n refused, n job(s) dropped after 120 s; guest: n group(s) listed, n waiting, n asked, n completed, n refused, n given up, n late completion(s) removed; lost cargo: n entries left to her sandbox (n piece(s) taken there), n taken out (online: the host's); n entries taken out by the guest lock; n order hint(s), n reason line(s)` and one `[dlv] status:   group #<id> order <key>, n piece(s) ...` line per waiting group.
| `delivery` | `1 [sid]` | Guest, dev tools only: her proxy of the host's piece (sid, or the first one) asked of the host without a terminal (`dev op (no terminal)`): the same DLV1 request her terminal's detour sends, flagged a dev request. The host runs his order's delivery at its delivery point only when his own dev tools are on and his saves redirected (round 43 review fix; else `refused: a dev delivery is refused by the host: ...`, final). |
| `delivery` | `2 [sid]` | Guest, dev tools only, sandbox: her game's own terminal path (the request builder `0x1433BD3B0` and the evaluation) for her proxy at her order's delivery point: `[dlv] guest: dev op: her own terminal path for her proxy of piece sid ...: called; the request n entries (n other(s) taken out), her order's entry built\|NOT built...; the evaluation TOOK her proxy\|did not take her proxy\|not run; the detour took n entries out; afterwards her proxy is still on her\|is NOT there any more`, then one line per request entry. Since the round 43 review fix her proxy carries his order's key and cargo id (her sandbox), so the builder lists it in her order's entry and the evaluation reaches the detour: `the detour took 1 entry out`, then `[dlv] guest: her delivery evaluation: her proxy ... taken out of her delivery of order <id> at point <p>` and `her terminal path (dev op): ... delivery #<id> asked of the host's game` (a dev request). Used by `two-games-delivery`. r15 B3: every proxy of hers of that order is given to the builder (as her terminal gives it every piece on her Sam); with `delivery_group=1` the detour sends the entry as one group (`[dlv] guest: her terminal path (dev op): her delivery of order <id> (...) at point <p> taken out whole: group delivery #<id> asked of the host's game with n piece(s) ...`; `two-games-delivery-group`). |
| `delivery` | `3 <id \| 0>` | Any role, solo too, read only: `[dlv] <role>: order <id> (<name>): read; attempt a (running\|not running), state s (completed\|not completed); resource kind k; delivery point p` (-1: none read). `0`: every running order with its state, kind and delivery point, then `[dlv] <role>: n running order(s) listed (byte checks ok\|FAILED ...)`. Used by `probe-delivery-orders`. With an id (round 50, r14) also `[dlv] <role>: order <id>'s destination object: <RTTI> (point p), a DSDeliveryPointInfoResource (+0x80 transform); at (x, y, z), d m from Sam` (`probe-deliverable-hud`). |
| `delivery` | `4` | Guest, dev tools only: her last request sent again with the same delivery id (try 200): `[dlv] guest: dev op: delivery #<id> (piece sid n) sent again with the same id: sent (the host must answer from his ledger)`. The host answers from his ledger and does not run the delivery again (`answered again`). |
| `delivery` | `5 <her slot \| -1> [point]` | Guest, dev tools only, sandbox (r15 B3): her game's own terminal path for one piece of hers (`-1`: her first lost-cargo twin the host holds for her, in the order she picked them up; her Sam can keep the piece after it, marked delivered: no terminal screen closes) at `point` (default: the piece's order's own point): the builder in mode 0, then mode 1 when mode 0 made no entry (a lost-cargo order is listed by mode 1 only): `[dlv] guest: dev op: her own terminal path for her piece #n (NameCode ..., order key 0x... [: a lost-cargo order], flags ...) at point p (builder mode m): called; ...; the evaluation TOOK it (delivered in her sandbox)\|did not take it\|not run; the detour took n entries out, n lost-cargo piece(s) noted delivered in her sandbox; afterwards the piece is still on her\|is NOT there any more`. With `delivery_lost=2` the note makes her GONE say "delivered in her sandbox" and the host deletes his held piece. Used by `two-games-delivery-lost`. |
| `delivery` | `6` | Any role, read only (r23): `[dlv] <role>:   result record in place n: order key 0x..., its description there\|GONE (a freed order)` for each record his next results screen would show (up to 16 pages), then `[dlv] <role>: results list: n page(s), n record(s), n of a freed order; n record(s) of lost jobs kept out so far`; and the game's route recorder: `[route] <role>: n route(s), n node(s) (guard on\|OFF (dev)\|not installed, erase on\|OFF (dev))`, `[route] <role>:   order 0x...: [begin, end) open\|closed[ empty\| OUTSIDE]` (up to 64). |
| `delivery` | `7 1` / `7 2 [n]` / `7 3 <mask>` | Dev tools and redirected saves only, in the world (r23's control runs, scenario `two-games-delivery-lost-results`). `7 1`: the game's own opener of the results screen (`0x1433C9940`; it opens only when the list holds a record). `7 2`: two made-up routes in the recorder's next job, one given the range [n, n) (default 0x80338E70, the tester's value) and closed, the other erased: with the guard off **the game crashes** at ds.exe+0x3409FEB. `7 3`: the fixes that stay on: 1 a lost job's record is kept out, 2 the route guard, 4 a lost job's route is erased (7 all, the default; 0 none: the next results screen after a lost job crashes at ds.exe+0x3250844). |

### Store guard (`store_guard`; round 43 M9 G70 + G72 phase 1; config `store_guard`; [coop-session.md](coop-session.md) "Lockers, posts and recycling")

Code: `native/mod/store_guard.{hpp,cpp}` (`storeguard::Command`), the rules in `native/mod/store_guard_rules.hpp` (`GateOf`,
`BoxOf`, `Classify`, `Text`, `Throttle`, `Fnv`; `st_store_guard_rules_tests`). Row **Store guard** on the Dev tab. Ops 0 and 1
read only (any role); op 2 is the guest's, with the guard on, dev tools and redirected (sandboxed) saves only. Her own menu
moves need no action: the detour on the cargo menu's move `0x142D1A590` refuses them.

| Action | Numbers | What it does |
|---|---|---|
| `store_guard` | `0` | Any role: `[store] status (<role>: <gate>): refused n (n take, n store, n recycle), last <kind> (<box>), n info-log line(s), n read fault(s), n dev move(s)`. |
| `store_guard` | `1` | Any role, read only: `[store] <role>: census: Sam n, private locker n, shared locker n, postbox n, MULE post n, recycle shelf n, donation shelf n; other n; n of the MULE post count on MULEs themselves; fingerprint 0x... (Sam and private locker)`; from the second census on `; since the first census: unchanged\|CHANGED`. The shared locker, postboxes and MULE posts stream with the area (counted, not in the fingerprint). |
| `store_guard` | `2 <kind>` | Guest, guard on, dev tools only: a refused move through the game's own cargo menu move (through the detour): 1 a take from her private locker, 2 a store into it, 3 a recycle (onto the terminal shelf's recycle slot 0x1E), 4 a take from a postbox, 5 a take from a MULE post (a MULE post's own piece first). Real pieces and slots when her world has them (Sam's backpack slot from her carrier `+0x54D0` / `+0x50` and the slot lookup `0x142C52010`; the recycle shelf from the menu model's `+0x98` carrier), else stand-ins (logged `a stand-in`). Called only when the detour's own verdict refuses it. `[store] guest: dev move k: <what>: piece #i NameCode 0x... (carrier c slot s) -> the real slot (carrier c slot s) ...`, then `the game's move returned 3 (refused); the piece did not move; census fingerprint 0x... -> 0x... (unchanged)`. Used by `two-games-store-guard`. |
| `store_guard` | `3 <kind>` | Round 50 (r14), either role, `ride_cargo_guard=1`, dev tools and redirected saves only: the carried passenger's move through the game's own cargo menu move (through the detour): 1 a piece on our Sam to the ground (a stand-in ground slot, carrier 0xC), 2 onto the vehicle he rides (its carrier's PassengerSeat slot, else a stand-in truck slot), 3 a stand-in vehicle piece onto his backpack, 4 inside his own pack (never called: must stay allowed). The game's move is called only when the ride guard refuses it: `[store] <role>: ride guard: refused <what> while carried as the passenger ...`, the info-log line (`native info log: "Co-op: you cannot handle cargo while riding as a passenger. Nothing was moved." (queued)`, then at most one per 10 s), `ride dev move k: ... returned 3 (refused); the piece did not move`. Otherwise only the verdict: `ride dev move k: ...: not refused (allowed) (carried 0\|1): not called`. Op 0 adds `[store] status (<role>): ride guard on\|off: refused n (last ...), n info-log line(s), n dev move(s); carried now 0\|1`. Used by `two-games-ride-truck-pack`. |

### Vehicle cargo (`vehicle_cargo`; round 43 M9 G71; config `vehicle_cargo`; [coop-session.md](coop-session.md) "Vehicle cargo")

Code: `native/mod/vehicle_cargo.{hpp,cpp}` (`vcargo::Command`), the rules in `native/mod/vehicle_cargo_rules.hpp` (`GateOf`,
`EncodeVcar` / `DecodeVcar`, `LocalOf` / `Compose`, `Memo`, `DecideClear`, `PropFor`, `DecideMove`, `PickUnload`, `SendNow`;
`st_vehicle_cargo_rules_tests`). Row **Vehicle cargo** on the Dev tab. Log lines `[vcargo] <role>: ...`.

| Action | Numbers | What it does |
|---|---|---|
| `vehicle_cargo` | `0` | Any role: `[vcargo] status (<role>: <gate>; partner takes VCAR\|does not take VCAR): census n, VCAR sent n / received n (n bad); her copies: n memo, n cleared, n delete(s) failed; props n made, n removed; refused n load(s), n take(s); n info-log line(s); n unload request(s); n dev load(s); n left a carrier`. |
| `vehicle_cargo` | `1` | Read only. The host: his census now, logged in full (`census #n: n shared vehicle(s) read, n with cargo, n piece(s) listed ...` and a line a piece; round 50 with `vehicle_cargo_seat=1`: `...; n seat piece(s) left out (slot type 69: the driver's own pack)`; op 0 then adds a `seat slot (69)` status line). The guest: her census now (`census: n shared vehicle(s) of the host's bound here; memo n (n cleared); n uncleared piece(s) ...`). |
| `vehicle_cargo` | `2 [k] [vehicle]` | Guest: her unload request for the host's k-th piece (1-based; 0 = 1) in his shared vehicles (vehicle = its host id, 0 any) from the newest VCAR: a world_cargo pick-up request by its session id; the host's hand-over answers (a grant makes her proxy). |
| `vehicle_cargo` | `3 [NameCode] [slot type]` | Host, dev tools and redirected saves only: a probe of the game's own cargo menu move `0x142D1A590` of a piece Sam carries (not Personal; that NameCode, else a drawn case) into the nearest shared vehicle within 15 m (slot type 69 PassengerSeat by default, else Default 0). Logs what it returned and, 1.5 s later, `dev load check: ... is in the vehicle's carrier: loaded\|NOT loaded`. Round 43: nothing moves (Default 0: a capacity check only, returns 0; PassengerSeat: 3). r14 fixer: the byte check of `0x142D1A590` is skipped whenever store_guard's detour is on it (`storeguard::Hooked()`; the ride guard hooks it on the host by default), so the dev load works again with ride_cargo_guard=1. |
| `vehicle_cargo` | `4` | Guest, store guard on, dev tools and redirected saves only: her proxy's load into the nearest shared vehicle (30 m) through the game's own menu move (through the store guard's detour), called only when this guard's verdict refuses it: `refused a load of a host-owned piece into his vehicle ...`, her info-log line, `dev load test: her proxy #i -> the host's truck ...: returned 3; the piece did not move`. Used by `two-games-vehicle-cargo`. |

### MULE theft (`mule_theft`; round 43 M9 G73; config `mule_theft` (opt-in, default 0) and `mule_guard` (default 1); [coop-session.md](coop-session.md) "MULE cargo theft")

Code: `native/mod/mule_theft.{hpp,cpp}` (`mtheft::Command`), the rules in `native/mod/mule_theft_rules.hpp` (`GateOf`, `PickHold`,
`PickPost`, `Decide`, `UseSite`, `RefuseTake`, `EncodeTheft` / `DecodeTheft`, `LineText`; `st_mule_theft_rules_tests`). Row
**MULE theft** on the Dev tab. Log lines `[mtheft] <role>: ...`. The theft needs the user's confirmation and is off by default
(round 43 review fix): with `mule_theft=0` op 2 answers `no theft: the MULE theft is off (opt-in: mule_theft=1 turns it on)` and op 1
`the host with the theft on only`; op 3 needs only the guest's MULE guard (`mule_guard=1`, the default).

| Action | Numbers | What it does |
|---|---|---|
| `mule_theft` | `0` | Any role: `[mtheft] status (<role>: <theft gate>; MULE guard <guard gate>; byte checks n/n; partner takes THEFT: yes\|no): host grabs n, thefts n, refused n, her own pack n, moves failed n, THEFT not sent n, dev n, last <why>; guest MULE questions: n from his mirrors (n refused), n from her own MULEs, n with the piece out of its post (left to the game), n with no entity; THEFT rx n (n stolen, n without a proxy, n bad)`. |
| `mule_theft` | `1` | Host, read only: his live MULE posts (`MULE posts: n live of n construction points (n slot-checked); the nearest to her body\|his Sam`) and the nearest one's place, distance and pieces. |
| `mule_theft` | `2` | Host, dev tools and redirected saves only: a simulated grab at her body (the real grab's path; any live MULE post): her first carried proxy's piece moved into his nearest MULE post with the game's AddBaggageToDeliveryPoint request, then `is in his MULE post #n after n ms: verified`, the hold's end, THEFT, his info-log line; or `no theft: <why>`. |
| `mule_theft` | `3 [0 \| 1]` | Guest, dev tools and redirected saves only: the MULE guard's check (r21). Asks the game's question 0x142AA48E0 for a real frozen mirror (`1`: a MULE she owns) and a real piece of hers (on the ground or on her Sam) the game itself says yes to, past the detour and through it; nothing moves: `dev ask: the host's mirror id n and her piece #n ...: the game's own answer 1, with the guard 0: refused by the guard; the piece did not move`, or for a MULE she owns `with the guard 1: left to the game`. Fails with no mirror here. |
| `mule_theft` | `4` | Any role, read only: where this world's pieces lie: `pieces: n in use, n on MULEs, n in MULE posts, n on the ground, n with no slot and no entity`. |

### Bots (`bots`; round 44 M10 G75; config `bot_sync`; [coop-session.md](coop-session.md) "Bots")

Code: `native/mod/bot_share.{hpp,cpp}` (`botshare::Command`), the rules in `native/mod/bot_rules.hpp` (`GateOf`, `WantBits`,
`StepBits`, `IsDispatch`, `OwnerOf`, `WrongSam`, `Encode` / `Decode`, `MatchAll`, `Extrapolate`, `ErrStats`; `st_bot_rules_tests`).
Row **Bots** on the Dev tab. Log lines `[bots] <role>: ...`. Ops 2 and 4 change a bot of this world: dev tools and redirected saves
only (hidden runs).

| Action | Numbers | What it does |
|---|---|---|
| `bots` | `0` | Any role: `[bots] <role>: status: on\|off; linked n; ...`: the host's BOT1 sent / empty, the guest's BOT1 rx / dropped, mirrors, held, `wrong_sam found n, after hold n (max n)`, self-moved, `dispatch refused n (lines n)`, poses and faults. |
| `bots` | `1` | Read only: the census of this world (`census: n bot(s) in use in this world (bot groups n)` and a line a bot: id, GUID, AI mode, riding, dock, player_riding, a88, state, place, heading, MIRROR / HELD, the distance from Sam). |
| `bots` | `2 [radius m]` | Host, dev tools and redirected saves only: his nearest bot within radius (default 60) follows him: a bot in his hangar is first placed 3 m beside his Sam and launched with the game's own launch 0x142B93E80, then the AI-mode setter 0x142B94320 sets Follow (`dev call: bot id .. -> Follow ...; now dock .., state n`). |
| `bots` | `3 [reset]` | Guest: the place-error summary of her mirrors (`place error: p50 .. p95 .. max .. m over n sample(s)`); `3 1` resets it. |
| `bots` | `4 [radius m]` | Guest, dev tools and redirected saves only: her own dispatch, simulated: her nearest bot in her hangar within radius placed beside her Sam and launched (`dev dispatch: her bot id .. launched ok: now dock Undocked, state 2`); the next scan refuses it (held, one info-log line). |

### Carriers (`carriers`; round 44 M10 G76; config `carrier_sync`; [coop-session.md](coop-session.md) "Floating carriers")

Code: `native/mod/carrier_share.{hpp,cpp}` (`carshare::Command`), the rules in `native/mod/carrier_rules.hpp` (`GateOf`, `RootOf`,
`Classify`, `Match`, `HostOnClaim`, `HostOnRelease`, `GuestOnAnnounce`, round 45's `GuestOnHost`, `HostOnReleaseMsg`, `HostOnGuestFrame`,
`GuestReleaseGiveUp`, `Encode` / `Decode`, `SendDue`, `Extrapolate`, `ErrStats`,
`TowPlace`; carrier ride's `Rank`, `HostOnClaimRanked`, `HostTakeOver`, `GuestMayClaim`, `LocalOf` / `Compose`, `SeatDue`,
`DetachAfterRide`, `PickSpare`; `st_carrier_rules_tests`). Row **Carriers** on the Dev tab. Log lines `[carriers] <role>: ...`. Ops 2 and 3 move a
carrier of this world: dev tools and redirected saves only (hidden runs).

| Action | Numbers | What it does |
|---|---|---|
| `carriers` | `0` | Any role: `[carriers] <role>: status: on\|off; the partner takes CAR1 n; carriers n (held here, owned by the partner, mirrored); CAR1 sent / received; claims, grants, denies, releases (given up), backs (again); mirrors, poses, faults; place error`. |
| `carriers` | `1 [radius m]` | Read only: the census (`census: n carrier(s) known in this world` and a line a carrier: id, state, entity, place, home, the distance from Sam, puller, the cart behind, hold, owner, MIRROR). |
| `carriers` | `2 [radius m] [1\|id]` | Dev tools and redirected saves only: "deploy": the nearest carrier of this world within radius (default 3000; realized ones first; not one mirrored here) put 3 m to Sam's right with the actor teleport (`dev deploy: carrier .. placed 3 m beside our Sam ok`). A stand-in for a fresh deploy; the game does not draw it (its place mode stays 2, stored: `carriers 11` puts it into the world). A third number 1 (carrier_spares on) marks it new this session (`dev deploy: carrier .. marked new this session`): his frames carry the fresh flag; a third number 256 or more (round 50): only the carrier with that id. |
| `carriers` | `3 1` / `3 0` | Dev tools and redirected saves only: pull on: the game's cart attach 0x14265A260 with our Sam as the puller on the deployed carrier (`its puller now .. (our Sam pulls it)`) plus the dev tow (put 2.5 m behind Sam whenever over 4 m away); `3 0`: the game's detach and `dev pull off: carrier .. moved n m from the pull start (max n m); n m of it by the game's own pull, n dev tow assist(s) ...`. |
| `carriers` | `4 [reset]` | The place-error summary of the mirrors in this world (`place error: p50 .. p95 .. max .. m over n sample(s)`); `4 1` resets it. |
| `carriers` | `5 [id]` | Read only: a carrier's place (the deployed one, else the one that moved most while mirrored): `carrier .. at (..): n m from its home, n m from our Sam; moved n m while mirrored; <hold>; owner ..`. |
| `carriers` | `6 0` / `6 1` | Round 45, the host only, dev tools and redirected saves only: the stale-view test (a short link outage keeps the link session, so it does not show it). `6 0`: his ownership records start over (host, epoch 0) as his world reload does, no message (`dev: every carrier record's ownership starts over ...; n was the guest's`): her next frame gets `BACK again` and she re-claims; `6 1`: he takes back every carrier she owns as a link drop does (`dev: carrier .. back to the host as a link drop does (epoch n)`), and the next tick sends `BACK to the guest after the take-back she did not hear`. |
| `carriers` | `7 [id\|0\|-1\|-2] [m]` | Carrier ride, dev tools and redirected saves only: our Sam placed m (default 2.2) beside a carrier, facing it, with the game's teleport (`dev: our Sam placed .. beside carrier ..: ok`): 0 the nearest carrier the partner's frames pose here (else the deployed one), -1 the nearest realized one within 300 m, -2 the nearest one anywhere, else the carrier with that id. It becomes the carrier `carriers 3` pulls. |
| `carriers` | `8 0\|1` | carrier_spares on (round 50; carrier ride before), dev tools only. The guest: 1 draws the host's fresh carriers with a spare of hers even when her world has the same carrier (`dev: the host's fresh carriers are drawn with a spare of hers (forced)`); the host: 1 marks the deployed carrier new this session. |
| `carriers` | `9 [1]` | Read only: the ride summary (`ride summary: on; our Sam rides n now, the partner rides n of ours now; rides, SEAT sent / received, take-overs, detaches, spares drawn; the partner body on its seat p50 / p95 / max; our seat's drift ...`); `9 1` resets the meters. |
| `carriers` | `10 0\|1` | Carrier ride, dev tools only: 1 leaves a mirror within 5 m of our Sam (or one he rides) awake instead of asleep (`dev: mirrors near our Sam left awake ...`). With the dev tools on and carrier ride on, the log also has `the game's cart ride prompt (ride action slot 1): ...` on a change and `cart targeting: candidates n, bits 0x.., pick ..` once a second near a carrier (read only). |
| `carriers` | `11 [id] [0\|1]` | Round 50, dev tools and redirected saves only: the realize. The game's place mode setter 0x14265A0B0 with mode 1 (into the world) on the carrier with that id; the guest with id 0: her copy stored here of the carrier the host's newest frame names (within 5 s), at his frame's place; else the deployed one. A third number 1: 3 m to Sam's right. Then the sleep bit set and cleared 1 s later (`dev realize: carrier .. the game's place mode setter (mode 1) ok (place mode 2 -> 1 ..); the sleep set ok`, `dev realize: carrier .. woken ok`). The carrier is then drawn and rideable. |
| `carriers` | `12 [id]` | Round 50, dev tools and redirected saves only: the put-away stand-in: the place mode setter's mode 2 (stored as cargo; the puller detached; no cargo item moves) on that id or the deployed one (`dev put-away: carrier ..: .. (mode 2, stored as cargo) ok (place mode 1 -> 2 ..)`). The guard's `stored` leg. |
| `carriers` | `13 0\|1` | Round 50, dev tools and redirected saves only, the deployed carrier: 0 teleports it 900 m (`dev jump: carrier .. teleported 900 m`; the owner's guard sends GONE, a jump); 1 sends one forged frame of it 900 m away (`dev: a forged frame of carrier .. 900 m away .. sent`; the receiver refuses it: `jumps .. refused`). |
| `carriers` | `14 [s]` | Round 50, dev tools only: our CAR1 muted for s seconds (default 8; `dev: our CAR1 muted for n s`): the host's guard take-back after her frames stop. |

### Vehicle battery (`vehicle_battery`; round 44 M10 G83; config `vehicle_battery_sync`, `vehicle_battery_guest_charge`; [coop-session.md](coop-session.md) "Vehicle battery")

Code: `native/mod/vehicle_battery.{hpp,cpp}` (`vbattery::Command`), the rules in `native/mod/vehicle_battery_rules.hpp` (`Encode` /
`Decode`, `Decide`, `HandoffDue`, `Fraction`, `Tolerance`; `st_vehicle_battery_rules_tests`). Row **Vehicle battery** on the Dev
tab. Log lines `[vbat] <role>: ...`. Op 2 changes a vehicle of this world: dev tools and redirected saves only (hidden runs).

| Action | Numbers | What it does |
|---|---|---|
| `vehicle_battery` | `0` | Any role: `[vbat] <role>: status: on\|off; the partner takes VBT1 n; sent n (failed, handoffs); received n (bad, other world): applied, same, skipped, her charge applied n (again skipped n, refused n); dev n`. |
| `vehicle_battery` | `1 [radius m]` | Read only: the nearest shared vehicle within radius (default 15): `read: truck 0x.. (d m) battery n % (cur / max; the unit's stored f); VOWN owner .., epoch n`. |
| `vehicle_battery` | `2 <fraction> [radius m]` | Dev tools and redirected saves only: sets that vehicle's battery to the fraction (0..1) of its maximum with the game's notify (`dev set: .. battery a % -> b % ...`). In a session the owner's next VBT1 takes it to the partner (on the guest while she owns the vehicle: her charge, applied once in the host's world unless `vehicle_battery_guest_charge=0`). |

### Garage (`garage`; round 44 M10 G82 + G85; config `garage_sync`, `garage_guard`, `vehicle_online_share`; [coop-session.md](coop-session.md) "Garages and online vehicles")

Code: `native/mod/garage_share.{hpp,cpp}` (`garage::Command`), the rules in `native/mod/garage_rules.hpp` (`Encode` / `Decode`,
`CensusCrc`, `CompareCensus`, `CommitStores`, `DecideStore`, `AdmitOnline`, `EntryOnline`, round 45 `AdmissionState`,
`OnlineShapedFlags`, `EntryCategoryFromFlags`; `st_garage_rules_tests`). Row **Garage** on the Dev tab. Log lines `[garage] <role>: ...`;
the online vehicles' lines are `[vshare] host: ... ONLINE ...`. Read only, except `4` (a dev spawn).

| Action | Numbers | What it does |
|---|---|---|
| `garage` | `0` | Any role: `[garage] <role>: status: census on\|off, guard on\|off (n/6 byte checks ok); the partner takes PARK n; sent, received, compares equal / differ (last); stores, refused, faults, lines; online vehicles: admitting\|dropping, dropped, admitted, announced, mirrored`. |
| `garage` | `1` | Our census now: `census: units roadster a/g truck a/g trike a/g (alive/in a garage); manager yes\|no facility f mode m; slots [..]; crc ..` (slot: state, P parked; kind; o out). |
| `garage` | `2` | Guest: the compare with the host's newest PARK (`census vs the host: EQUAL\|DIFFER ...` and both censuses). |
| `garage` | `3 [radius m]` | The store guard's decision for the nearest shared vehicle within radius (default 30) as if it stood on the lift: `store test: <kind> 0x.. (ours 0x.., d m) on the lift: REFUSED\|passes (<why>)`; a refusal on the guest posts the guard's native line. Nothing is stored. |
| `garage` | `4 [kind] [m]` | Round 45 (G85 proof). Host only; dev tools and redirected saves only (refused otherwise: `garage 4: dev tools and redirected saves only`). No hidden run gets a runtime online request from the game: the online producers `0x1434B3C20` / `0x1434B4660` place other players' vehicles from server data. This op asks the game's own spawn (`vshare::DevSpawn(kind, 0, m, ..., online)`; default kind 2 truck, m 8) for a vehicle. The host's enqueue detour then shapes that request like the producers' (`garagerules::OnlineShapedFlags`: bit 0 cleared, `0xC0A` set: 0x800 online, category 2) before its own gate decides. Lines: `[garage] host: online test: ...`, `[vshare] host: dev online request: flags 0x.. -> 0x.. (the online producers' shape)`, then `dev online request: ADMITTED\|DROPPED at the enqueue (online admitted n, dropped n)`, then the diff's `ADD <kind> 0x.. (our spawn, entry, ONLINE (another player's))`. On the guest, her `ADD from the host: ... ONLINE (another player's; mirrored as LOCAL in our sandbox)` and her mirror. The host's unit stays without an actor (state 0, life -1000): the request has no online handle. Her LOCAL mirror is a complete vehicle. |

### Far apart (`far_apart`; round 41 M7 G61; config `far_notice`; [coop-session.md](coop-session.md) "Far apart")

Code: `native/mod/far_apart.{hpp,cpp}` (`farapart::Command`), the rules in `native/mod/far_rules.hpp` (`GateOf`, `Classify`,
`Step`, `FarText`, `OtherText`, `BackText`; `st_far_rules_tests`). Row **Far apart** on the Dev tab.

| Action | Numbers | What it does |
|---|---|---|
| `far_apart` | `0` | Any role: `[far] status (guest\|host\|solo): <gate>; state in range\|far\|another region\|none (<why>); the host N m from her, his pose S s old, his area a, hers b; far beyond 350 m, back within 250 m; lines: far n, other region n, back n, quiet n; returns n`. Read only. |

### Enemy vitals test and gazer hurt (`enemy_vitals_test`, `bt_sync 14`; round 49, r12-health)

* **Enemy vitals test** (`enemy_vitals_test <id | 0> <health> <stamina>`, hidden runs, the owner game):
  writes that MULE's own health / stamina (negative: unchanged) so the next VITALS carries them; refused on a frozen copy and,
  on the guest, on an enemy she does not own. **Bt sync 14** (`bt_sync 14 <hi16> <lo16>`, hidden runs, sandboxed save): halves
  that gazer's health here (0 0: the nearest live one); the 5 Hz scan sends it as BTDM (r20; BTHP to an older partner). docs/enemy-sync.md section 41.

### Byte checks (`dev_tools.cpp kSites` + `vehicle_share.cpp kDevSites`)

On the dev tools' first tick (`dev::Check`, which also runs `vshare::DevCheckResult`): `[dev] dev tools: 60/60 byte checks ok;
on: refill, god mode / ammo, weather, MULEs, BTs, places, boots, chiral crystals, boots' life, place stand point, give` and `[dev] vehicles: pools ok, spawn ok,
repair ok, variant read-back ok`. A mismatch turns that tool off with `[dev] byte check FAILED: <site>` and the page shows
`Off (game build differs): <tool>: <site>` (the vehicle tools' as `vehicle tools / spawning / repair: <site>`; their buttons
are greyed: no pools greys spawn, remove and repair, no spawn path greys spawn, no Repair greys "Repair nearest"). A Repair
or battery notify that faults at run time turns repair off for the run with the same line.

| Check | Address | Gates |
|---|---|---|
| RecoverFull body (status / equipment / params offsets), its export, the battery body | `0x142738940`, `0x1426E6F50`, `0x1427E1010` | refill |
| god mode readers (`>= 1`, `== 2`), infinite ammo reader, SetGodMode, EnableInfiniteAmmo; the DebugSettings global's RIP target; RTTI `DebugSettings` `0x144F10E90` | `0x1434F6EFE`, `0x1434F6F43`, `0x1435BD53E`, `0x1438282B0`, `0x143828300` | god mode / ammo |
| SetForecastTypeOfRegionDirectEx, its table row, ResetForecastTime, the weather global, GetCurrentArea | `0x142E1FE20`, `0x142E1FE79`, `0x142E1FC80`, `0x142E1FE34`, `0x14262A860` | weather (and places: area) |
| MULE resurrect thunk / body / its player-object call, remove-all thunk / body; the MULE manager global | `0x142B64420`, `0x142B168F0`, `0x142B169BA`, `0x142B645F0`, `0x142B140C0` | MULEs |
| ResetAllGazers thunk / body, the gazer global | `0x1429A7220`, `0x1429A17A0` | BTs |
| GetDeliveryPointInfoResources (DSMissionSystem global `+0x78820`); RTTI `DSDeliveryPointInfoResource` `0x144DD5E50`; enum `EDSConstructionPointType` `0x144C33550` (names only) | `0x1433CA80A` | places |
| GetConstructionPointFrontAccessTransform body (the manager global's RIP target `0x147BF4960`), its export thunk, its reads `cp+0x4A0`, `+0x468`, `+0x478`, `+0x480`, `+0x90` config, config `+0x2D0`; GetNearestConstructionPointId's live-list read (`+0x56A260`, `+0x56A258`; RIP target checked at `0x142CD8A28`) and its id read (`cp+0x30`); a live-list walk's type test (`cp+0x34`); a live-list walk's collision box read (`cp+0x90` config `+0x50` / `+0x60`) | `0x142CD80E0`, `0x142CD19A0`, `0x142CD8115`, `0x142CD8168`, `0x142CD8179`, `0x142CD818A`, `0x142CD8192`, `0x142CD81AD`, `0x142CD8A5C`, `0x142CD8B3C`, `0x142CCECA9`, `0x142CD9377` | place stand point (off: no construction point is looked up; Sam lands on the ring around the place, 1.5 m / 4 m + 1.2 m, with no box check) |
| the map markers (`kMkSites`, "Teleport to map marker" above; their own line) | `0x142F40090`, `0x142F22D00`, `0x142F22DBE`, `0x142F22E02`, `0x142F36783`, `0x142F22C90`, `0x142F29320`, `0x142F29430`, `0x142F378B0` (remove, round 41) | map markers (the remove: the partner marker) |
| CreateAndAddBaggageToPlayer thunk / body / request push call (manager global RIP target `0x147BF4968`), the push, the consumer's read, GetBaggageListItemByName thunk (RIP target `0x147C0DD98`) / body ("Dev give" above) | `0x142CD1440`, `0x142CD6A60`, `0x142CD6ACF`, `0x142C2A9C0`, `0x142C95564`, `0x1433C8CE0`, `0x143439DF0` | give |
| AddBaggageToTemporaryList (manager global RIP target), PlaceTemporaryListBaggagesAroundPlayer thunk / body / the step's held-piece rule, AddBaggageToPlayerByGameActorId thunk / body / its type 1 request (RIP target), the consumer's lookup by id ("Dev cargo" above) | `0x142CD1380`, `0x142CD16F0`, `0x142CD8F90`, `0x142CD9107`, `0x142CD1360`, `0x142CD6400`, `0x142CD6462`, `0x142C95B2B` | cargo drop / pick-up |
| the health setter's entry (first 5 bytes wildcarded), its `+0xC0` write, its PlayerDied request; RecoverFull's call of it (RIP target) | `0x1427400F0`, `0x14274019B`, `0x1427401EF`, `0x14273898E` | kill (test) |
| RecoverOrSupplyShoes export; AddChiralCrystalCount (DSPlayerSystem global) | `0x1426E6F80`, `0x1426E6530` | boots, chiral crystals |
| SetShoesLifeByRate export (status `+0x54E0`, r8 0, jump to the body), its body (`+0x368`, the r8 test), its `(+0x334 + +0x330) x rate` and setter call, the setter (`+0x1C` / `+0xC` / `+0x8C`, flags `+0x90`), SetShoesForcibly (type `+0x3B8`) | `0x1426E7460`, `0x142741860`, `0x1427418EB`, `0x142741720`, `0x142741757`, `0x1426E7430` | boots' life (`dev_boots`) |
| the race reset's repair + battery sequence, the three Repair functions, the battery notify, each vehicle vtable `+0x118` = its Repair | `0x142D6EE21`, `0x142F7B090`, `0x142F7B140`, `0x142F7B320`, `0x142F5A260` | vehicle repair |
| the variant write (unit `+0x198 >> 22` -> entity `+0x4C8`) | `0x142F77023` | the check's read-back only |
| the pools, the unit layout, the spawn and its record (vehicle_share's `kCore` / `kSpawnG` sites, checked here when the shared vehicles are off) | see section 23 | vehicle spawn / remove / repair |

### Not done

* No cross-area travel (the script exports `DSMissionLogicCommand_sFastTravel` -> `0x1433C9A10` and `sChangeArea` -> `0x1433CB320`
  are leads, not decompiled: Ghidra was down in round 4); `dev_goto` stays within the save's area.
* No free camera (photo mode's pan range and `SetObserverPositionOverride` are the leads, docs research only), no "MULE
  here" (moving a live MULE to Sam through its actor's `vt+0x40`: unproven), cargo is given, dropped and picked up again
  with `dev_cargo` (round 37) but no delivery at a terminal is proven ("Dev cargo" above), no mission start / skip (story points are saves of the story library loaded with
  `story_load`: docs/dev-tools.md "Story tools" says why).
* God mode does not survive a fatal fall (above).
* The vehicle variants' names are not known: the page shows "truck, variant 6". From the screenshots: truck 0 grey, truck 6
  yellow; trike 7 is the one the 100% save holds (`0x01E005`), likely the Kusanagi.

## Byte-check table

| Check | RVA | Gates |
|---|---|---|
| PlayerGame::PlaceOn (whole function) | `0x2634F00` | teleport, unstuck |
| DSPlayerEntity::GetPlayer | `0x27115B0` | teleport, unstuck |
| PopWorldTransform guards (DSPlayerSystem global, `+0x206D0`, `Sam+0x678`) | `0x26E9953` | teleport, unstuck, heal |
| GameModule suspend check (GameModule global, `+0x44C`) | `0x26A05A6` | load mask, teleport, unstuck, heal, time, voice ping |
| IsStoppingGameEvent (DSGameState global, `+8`, `+0x10`, mask) | `0x2DD3760` | game state, teleport, unstuck, heal, voice ping |
| DSGameState setup phase (`+0x5E0`) | `0x2E0E950` | game state, teleport, unstuck, heal |
| IsBoundToSequence (export + body) | `0x34FD620`, `0x2381700` | teleport, unstuck, heal |
| GetCurrentArea fast path (global, `+0xA8`, `+0x48`) | `0x262A864` | area |
| SetTimeOfDay event (GameModule `+0x58`, call, `+0x2C`) | `0x35720FC` | time |
| GameWorldTimeState::SetTimeOfDay (whole function, incl. the instant path) | `0x3631F90` | time |
| GetHealth / GetMaxHealth | `0x27105E0`, `0x2710F60` | health, heal |
| Entity_ExportedHeal / Entity::Heal / DSPlayerEntity::OnHeal | `0x2361BD0`, `0x234C310`, `0x2713AE0` | heal |
| Heal body (DSPlayerSystem global) / heal gate (`+0x206D1`, `[0x147C0AFF8]+0x8170C`) | `0x27023C0`, `0x26A05F0` | heal |
| Safe-transform picker (`+0x7F73`, `+0x81F0`, `+0x8230`, ...) | `0x27A4A40`, `0x27A4B79` | unstuck |
| Return-to-safe warp (`Sam+0x54C0` -> picker) | `0x26EA537` | unstuck |
| DSEchoComponent::Play (whole function) | `0x2BBF3A0` | voice ping |
| GameModule loading check called by Play | `0x2DCAC40` | voice ping |
| DSEchoComponent update, sentence pick (`+0x30`, `+0x60`, `+0x68`, resource `+0x20/+0x28`) | `0x2BB705F` | voice ping |
| Entity::SetUpdateFrequency (prologue to the regroup call; lock `0x147BC4828`, World `0x147BC4E70`, regroup `0x1423FC0E0` targets) / scheduler regroup prologue | `0x235F5A0`, `0x23FC0E0` | smooth (240 Hz boost) |
| Vehicle classes: vtable slot 0 = the RTTI getter (`DSVehicleSpeedCar` / `DSVehicleTruck` / `DSVehicleMotorbike`), the constructors' `+0x4C4` kind writes, the type / ride state reads (`+0x4C4`, `+0x4CC`), Entity_ExportedGetParent (`+0x70`) | `0x3E274D8`/`0x2F6BC10`, `0x3E26790`/`0x2F6BCB0`, `0x3E25DB8`/`0x2F6BB60`; `0x2F62201`, `0x2F62571`, `0x2F61CFC`; `0x2FA73B6`, `0x2FA74B8`, `0x2361B80` | vehicle sync (sender) |

Regenerate the hex with `DS.load().rd(va, n).hex()` from `tools/re/dsre.py` after a game
patch, re-verifying each meaning first. The save guard's own 18 checks are in docs/real-partner-body.md section 24.12.

## Tests

No game needed: `st_overlay_tests` covers the new registry rows, the handlers
(teleport modes, partner teleport, heal, time, freeze, voice ping with/without a partner,
unstuck failure) against `tests/overlay_sync_stubs.cpp` (which also stands in for
`game_actions`), the snapshot's diagnostics block, the flag/load-mask/area decoders and the
copy-diagnostics report. `st_overlay_harness` draws the new Status/Player rows. The stub
teleport answers "not implemented in the test stub" by default, which the harness expects.

## First in-game run checklist

1. Log: the `[game] actions: N/N byte checks ok` line, nothing DISABLED.
2. Status tab: game state `none` while walking; Pause menu shows `PauseMenu (stopping
   event)`; the load mask is non-zero during a load; time of day matches the sky; health
   plausible.
3. Teleport to a saved position 50 m away: the `teleport check +0.5 s/+2 s` lines say ok and
   Sam does not snap back. Then a far one (a few km): watch for falling through the world.
4. Snap to ground (x, y) on open terrain, then near a building.
5. Unstuck after walking a bit: should land on a recent safe spot.
6. Heal after a fall; Set time of day 03:00 and 15:00; Freeze time and wait a few minutes.
7. Voice ping with role=echo: hear a line from the partner; if refused, note the state.

## Fragile's textures in the game (`tex`; round 6 T2; `session.ini fragile_textures=1`, default on)

`action tex <mode> [a] [b]` (Tools tab, scenarios; docs/textures.md, docs/real-partner-body.md section 29.3). Modes 0, 1,
4 and 7 work in any session; the others only in a hidden run (refused otherwise).

* `tex 0`: the state to the log: `[tex] bodies: self ... look <id8> overrides N entries N ...; partner ...` (both
  bodies), `[tex] link: ...` (STT1 counters: messages, chunks and blobs sent / received, refused, cache hits),
  `[tex] status: ...` (ring size, rebuilds and slots kept / dropped, clones made / failed, the filter mode, the worker's
  state and the looks it settled), one line per clone and per filtered override entry.
* `tex 1`: rescan the textures folder now (as the hot reload does after a save).
* `tex 2 [n]` (hidden): dump the slots of our override entries in the next n (default 2) rebuilds: per slot the texture
  it holds before ours goes in (`S0`..`B2` = one of the slot table's originals, `OURS`, `other(<guid8>)`) and after.
* `tex 3 <c>` (hidden): our own Fragile bodies use colour folder c (0..16; -1 = follow the suit colour).
* `tex 4 0|1`: the feature off (her looks undone at once) / on again.
* `tex 5 0|1|2` (hidden): the slot filter: 0 the product (her suit's slots only), 1 keep every slot (the v0.23
  behaviour: shows the pattern on her boots and neck too), 2 = 1 and the probe dump.
* `tex 6` (hidden): release at once every texture of ours nobody used for 0.6 s (the 5 s rule of `textures_free=1`, default).
* `tex 7`: the guest sends its look again; the host lets go of the partner look's RAM copies and shows the newest LOOK
  again at once (its blobs are read from the disk cache when a body needs them): `[tex] host: tex 7: N of the guest's M
  blob(s) let go of from RAM ...; look #E shown again`.
* `tex 9 <n>` (hidden): an in-memory test pattern on our own Fragile bodies (no files, no game data): 1 a magenta /
  green checker on her suit (S0), 2 also yellow / black stripes for her boots' colour (B1, the boots rule, T3), 3 the
  boots stripes only; 0 off.
* `tex 10 <t>` (hidden; round 6 T3): her boots' pictures follow boot type t (0..10; -1 = our Sam's).
* `tex 11 <v>` (hidden; round 8): the metal variant of the ready-made gold / silver (0 the product: since round 9 the
  polished metal, Sam's measured colours and Roughness x1.15; 1 "Sam's hue", 2 "Sam measured", 3 the round-7 prototype
  (satin, Roughness x0.75: generator 1's product, kept for side-by-side comparisons); docs/textures.md "Ready-made
  colours"); the looks are rebuilt.
  The variant is in the built cache key and the RECIPE, so the host makes the same one (a host whose build knows fewer
  variants refuses the RECIPE and asks for the blob).
* `tex 12 <m>` (hidden; round 8, host): how a guest's ready-made colour (STT1 RECIPE) is made: 0 here (the product),
  1 never here (always asked from the guest), 2 refused as if this game's Original pictures differed (the fallback test).

Log lines the scenarios match: `[tex] ready: manifest table <hex> ok`, `[tex] look <id8> for colour <c> (<folder>): <k>
slot(s) edited (<slots>)` (colour 0 or `textures_defaults=0`), round 8: `[tex] look <id8> for colour <c> (<folder>):
ready-made (<slots>)` / `yours: <k> slot(s) (<slots>)[, ready-made <slots>]`, `[tex] ready-made <slot> <id8> for colour
<c> made in <ms> ms (analysis <a> ms, make + encode <e> ms)` / `... from the cache`, `[tex] ready-made colours off: <why>`,
`[tex] look #<n> sent: colour <c>, <k> blob(s) (<r> ready-made: recipe sent); ...` (guest), `[tex] partner look #<n>:
<slot> <id8> is ready-made colour <c> (generator <g>): making it here`, `[tex] partner ready-made <slot> <id8> made here
in <ms> ms: the same as the guest's (no transfer)[; no longer wanted (kept in the cache)]` / `... not made here (<why>): asking
the guest for it`, `[tex] partner look #<n>: <k> ready-made blob(s) of an older look no longer made here`, `[tex] host: the
partner's ready-made colours come over the link (about a minute each) because <why>: press Extract textures ...` (host),
`[tex] built <slot> <id8> in <ms> ms`, `[tex] clone <slot> <id8>: hw ...`, `[tex] body
self|partner|debug ...: look <id8> bound (...), rebuild kept <n> / dropped <m> slot(s)`, `[tex] body ...: look ... taken
off`, `[tex] reload: colour <c>'s pictures changed`, `[tex] boots look <id8> for boots <n>[ worn][ gold|silver]: <folder> (<slots>)` / `... nothing edited (her own boots)`,
`[tex] her boots: type <t>[, worn] (look key <k>, boots_look=own|prop)`, `[tex] look #<n> sent: colour <c>, <k> blob(s);
boots <t>[ worn], her own boots|Sam's boots (prop)` (guest), `[tex] partner boots: her own boots (no prop) ...` (host), `[tex]
partner look #<n>: received <slot> <id8> (<bytes> B in <ms> ms, <rate> KB/s) valid`, `[tex] partner look <id8>: complete
for colour <c> (<k> blob(s), cache hit <h>, made here <m>)` (host), `[tex] clone <slot> <id8>: hw ... released (unused for 5 s | tex 6; ...)`, `[tex] refused <id8>: <reason>`, `[tex] off: <reason>`, `[tex] ...
FAULTED`.

## Fragile's textures: the launcher's command-line test actions (round 6, T1)

The extractor is driven from the launcher's command line (docs/textures.md "For developers", docs/launcher.md
"Command line"):

* `StrandedTogether.exe --extract-textures --out <dir> [--game-dir <game>] [--no-previews]`: the Tools card's Extract
  textures, without the window; `--out` must be the folder the launcher's settings name.
* `--allow-out-under <dir>` (tests, the hidden check): any `--out` inside `<dir>`, never the user's Documents, Desktop,
  Pictures, OneDrive or the user profile outside the temp folder.
* `--cancel-after-sets <n>` (tests): the process ends itself in the middle of set n with a `.partial` on disk (exit 3),
  to prove the next run cleans up.
* `--check-textures --out <dir>`: the Check my edits report (`check ...` lines).
* The hidden check: `tools/testenv/Test-TextureExtract.ps1` (docs/hidden-testing.md).
