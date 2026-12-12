# Dev tools

The dev tools (vehicles, player cheats, weather, enemies, items, places) and their real-save rule are documented in
[debug-actions.md](debug-actions.md) "Dev tools". This file covers the **story tools**: reading where the story stands, and
going to a story point, built as groundwork for a later story sync (story sync itself is not built).

## Hidden tests: quickstart, go anywhere, spawn (v0.22)

For hidden runs (docs/hidden-testing.md "Quickstart, go anywhere, inline steps, held sessions"). Every world-changing tool
is the `world` class of `dev_rules.hpp` `Decide`: sandboxed saves only (a hidden run, a Local test on a test save), never a real
save; `dev_status 1 1` acts as a real save to prove the refusal.

### Go anywhere (`dev_goto`, scenario `goto`)

| What | How |
|---|---|
| Sam to a named place | `goto <place>` (tools\testenv\places.txt: 20 places of area 200 from the game's own delivery points) |
| Sam to coordinates | `goto x y z`, or `goto x y` for the topmost ground under x, y |
| The partner (the other game's Sam) | `@guest goto <place>`; both: `@both goto <place>` |
| A vehicle at a place | `goto <place>`, then `action dev_vehicle <kind> <variant> <m>` (spawned m metres ahead of Sam) |
| A new place | stand there, `action log_positions` (or `dev_places`: the area's delivery points), add a line to places.txt |
| Beside a structure | `action dev_place <n> <kind>` (the n-th nearest; kind 20 MULE post, 5 post box, -1 delivery base), then `waitworld 45 goto` |
| A map marker | `action dev_marker 1 <m east> <m north>` (hidden runs: the game's own add), then `action teleport_to_map_marker`, `waitworld 45 goto` |

Within the area the save is in (complete-100: area 200 in every slot). Far jumps stream in after the teleport: the mod places
Sam again when he falls more than 5 m below the target (ground not loaded yet) and the step waits until he stands there; 3.3 to
8 s for 0.1 to 4 km (`20261121-084610-goto-places`). Gaps: no cross-area travel yet (leads in debug-actions.md "Not done");
places of area 100 (Capital / Port Knot City) need a save there (`dev_places` on the story pack's early slots; round 37: `ckc`
and `incinerator-ckc` added from point 11); "Fragile's
safehouse" is not a delivery point of area 200: which spot is meant is open.

Round 35 S0: before `settled`, a static-layer ray under Sam checks the ground. If he still hangs at the height PlaceOn was
given, the step does not pass. With ground further below, he is placed again on it; with none within 300 m, he goes back to
his start and the goto fails (`[dev] goto #n: no ground under (x, y) ...`). For 10 s after `settled`, a fall (1 s, 8 m) also
puts him back at his start (`[dev] goto #n: Sam is falling ...`). Details: docs/debug-actions.md "dev_goto: the ground and
the fall watch".

Places and markers (round 18, docs/debug-actions.md "Dev tools" `dev_place` and "Teleport to map marker"): a place teleport
lands Sam beside the structure, at its stand point or on a ring around its collision box, facing it, and checks he is
outside the box once settled (a post box or MULE post used to swallow him: `place-teleport.txt` keeps the old landing as a
control). The menu's **Teleport to map marker** (Player tab, also on this page) puts him on the ground at the newest map
marker or the one picked; `marker-teleport.txt` adds markers through the game's own add and teleports to a near and a far one.

### Spawn and set (all proven in `20261121-084433-spawn-showcase`)

| What | Action |
|---|---|
| Truck / roadster / trike, any of the 14 variants | `dev_vehicle 2 0 10`, `dev_vehicle 1 0 10`, `dev_vehicle 3 0 10` (kind, variant, metres ahead); `dev_vehicle_remove 0 1` the newest |
| Weather | `dev_weather 0` clear, `1` timefall, `2` heavy timefall, `3` the game's mix |
| Time of day | `set_time_of_day <h>`; `freeze_time 0/1` (the cycle) |
| MULEs / terrorists / BTs | `goto terrorist-camp-nw` (or `mule-camp-sw-ckc`, `mule-camp-sw-lkc`), `dev_enemies 1` resurrect, `2` remove, `3` reset the BTs |
| A cap / hat | `gear 14 15 1` the Bridges cap (36 Santa hat, 49 headcrab, 50 hair ornament; `0` takes it off): the inventory's own worn flag, the game puts it on |
| Glasses | `gear 14 13 1` / `gear 14 14 1` (the two glasses types); `gear 14` lists the accessory entries |
| Cap colour | `gear 15 <0..24>` |
| Glasses colours | `gear 23 <0 A lens / 1 B lens / 2 A frame / 3 B frame> <0..63>`; GitHub issue #29: `guest_cosmetics 0` reads the guest's look back from her Sam's inventory and compares it with her snapshot (coop-session.md "Her own cosmetics across loads") |
| Boots' durability | `dev_boots 0` read, `dev_boots 1 <percent>` set (SetShoesLifeByRate), `dev_boots 2 1` a 1 s meter, `dev_items 1` new boots |
| God mode / ammo / refill | `dev_god 2`, `dev_ammo 1`, `dev_refill` |
| Weapons and gear (round 22; `20261125-130606-dev-give-solo`) | `dev_give 1` weapons, `2` throwables, `3` tools, `4` equipment, `5` supplies, `6` late, `7` custom; `dev_give 0 <code> [count]` one listed code (the page's **Give ...** buttons; sandboxed saves only; up to `dev_give_max_kg` 30 kg a press; `dev-give-solo.txt`) |
| Delivery cargo (round 37; `20261203-225142-dev-cargo-solo`) | `dev_cargo 1 <n> [count]` one of 6 listed order cargo NameCodes (`6 <code>` by code), `2` drop the newest given piece, `3` pick it up again, `4` status, `5` the game's cargo catalogue, `7 <percent>` wear the newest given piece on Sam (round 40 G55: its contents life and coating, for the cargo condition sync; `two-games-cargo-cond`), `10 <code> [1]` remember a piece Sam holds (1: the nearest of that NameCode on the ground within 10 m, a save's piece; GitHub issue #31, `two-games-cargo-follow`) so `2` / `3` drop / pick it up (sandboxed saves only; dev_give's switch and budget; `dev-cargo-solo.txt`; docs/debug-actions.md "Dev cargo") |
| Death (round 38; `20261204-003528-two-games-guest-down-open`) | `dev_kill`: Sam's health to 0 through the game's own health setter (sandboxed saves only; "Dev kill" below) |
| Game Over (round 38; `20261204-011014-two-games-guest-gameover`) | `dev_gameover [reason]`: the game's own GameOver request, a voidout's by default (sandboxed saves only; "Dev gameover" below) |
| A faint (round 38; `20261204-015347-two-games-host-faint`) | `dev_faint [x y [z]]`: the game's own Faint request, Sam wakes at the point given (sandboxed saves only; "Dev faint" below) |
| A fast travel (round 41; `two-games-fasttravel-follow`) | `dev_fasttravel [id] 1`: the game's own FastTravel to construction point `id`, else the nearest base / shelter of this area more than 1 km away with a private room (sandboxed saves only; from the open world it stays black in the room setup, so the `1` forces it; "Dev fasttravel" below) |
| A native info-log line (round 40; `20261204-083614-native-infolog-solo`) | `dev_infolog 1 [n]` a test line, `2 <0..4>` a localized order / delivery line, `3 [n]` the same line twice, `0` the status (sandboxed saves only for posts; docs/debug-actions.md "Dev infolog") |
| Raw materials and a road devote (round 45; `20261205-202251-two-games-road-devote`) | `dev_cargo 11 <material 1..5> [n]` the game's n-th raw material piece of that kind (2 metals: 200 a piece); `resource_ledger 3` the material pieces Sam carries; the guest's `world_sync 20 <id \| 0> [material]` her dev devote at an auto-paver (her pieces off her Sam, sent to the host as a road spend: he applies and pays it); the host's `world_sync 21 <n>` refuses her next n devotes (hidden runs) (sandboxed saves only; docs/coop-session.md "Roads and signs") |
| A story point | `start story <n>` with `-SeedSaves story-pack`, or `story_load <n>` in the world |

Not done: delivering dev_cargo's cargo at a terminal (a piece made by NameCode belongs to no order, so no terminal lists it:
docs/debug-actions.md "Dev cargo"; the catalogue's special entries stay refused), an enemy
"here" (`MultiSpawnpoint_ExportedSpawn` / `AIBehaviorGroup_ExportedSpawn` are leads), a vehicle moved to a place (spawn one
there instead).

Read-only censuses, with no tier gate (they write nothing): `enemy_census` (docs/debug-actions.md "Enemy census") and, round
37 (roadmap G28), `actor_census <tag> [kinds] [radius]`, the delivery bots, floating carriers and world cargo with keys
that match across two worlds (docs/debug-actions.md "Actor census"; `two-games-actor-census`,
`tools\testenv\actor-census-compare.py`).

The net probe (GitHub issue #32, session.ini `net_probe=1`, default; read only, no tier gate, every role): the game's own
"connecting" icon and its inputs (login state and attempt, the login task state (round 12), online-inventory counter,
facility slot), logged on change as `[gate] net: ...`; `world_sync 13` prints the probe's line with the gate's counts
(`mirroring leaks n`) and the login ticket guard's (`login_ticket_guard=1`, default since round 12: `ticket guard on (taken n,
ignored n)`; `[gate] login: ...` lines). docs/world-sync.md "The connecting icon (#32)".

Carrier ride (session.ini `carrier_ride=1`, default 0; docs/coop-session.md "Carrier ride"): `carriers 7` stands Sam beside a
carrier, `carriers 8` forces / marks spares, `carriers 9` the ride summary, `carriers 10` leaves near mirrors awake (dev tools
and redirected saves only; docs/debug-actions.md "Carriers"). With the dev tools on, the log reads the game's cart ride prompt
and the ride action's cart targeting (read only).

### Dev kill (`dev_kill`; round 38, roadmap G31)

Sam dies: his health goes to 0 through the game's own health setter `0x1427400F0` (flag 1, so no mission damage stat), which
asks for PlayerDied; the game's own death, Seam and Game Over follow. It exists to test the guest's open-world down
(docs/coop-session.md "The guest down in the open world"): `@guest action dev_kill` in `two-games-guest-down-open`. World class
(dev tools on, a sandboxed save only: never on a real save), refused during a goto, carried, or out of play; byte-checked
(the setter's entry, write and PlayerDied request, and RecoverFull's call of it) and run under `__try`. God mode or
ride_together's death guard keeps him alive (`NOT dead`). Details and logs: docs/debug-actions.md "dev_kill".

**Damage** (round 38, roadmap G36): `dev_kill <h>` with `h` > 0 sets his health to `h` instead (below the current value, else
refused): he lives. (It was the partner status test; that display was reverted at the user's request, native UI only:
docs/real-partner-body.md section 10.7.) Same gate, byte checks, setter and `__try`; log `[dev]
damage #n: Sam's health H -> h / M (the game's health setter 0x1427400F0): he lives`. Not on the page's button (it kills).

### Dev gameover (`dev_gameover`; round 38, roadmap G32)

The game's own Game Over: the script command DSMissionLogicCommand GameOver `0x1433C9A60` posts a GameOver request (type 1,
reason 13 by default, a voidout's; no mission) to the flow manager; the Seam, the voidout cutscenes and the Game Over screen
follow (about 90 s before its menu takes input). It exists to test the guest's Game Over (docs/coop-session.md "The guest's
Game Over"): `@guest action dev_gameover` in `two-games-guest-gameover`. World class (dev tools on, a sandboxed save only:
never on a real save), refused during a goto, carried, out of play, without the flow manager, or within 20 s of the last;
byte-checked (the command and the two targets it names) and run under `__try`. Details and logs: docs/debug-actions.md
"dev_gameover".

### Dev faint (`dev_faint`; round 38, roadmap G35)

Sam faints as when MULEs knock him out: the flow manager's Faint request `0x14341F3D0` runs the game's Faint flow (gs bit 14,
the fade, the move to the wake point, the fade in), without the knock-down animation or a cargo theft. The wake point is
`x y [z]`, else the game's own (`0x14269B150`, always logged; it was Sam's own position in the hidden runs). It exists to test
the faint's banner and regroup (docs/coop-session.md "A faint"): `action dev_faint <x y z>` on the host and `@guest action
dev_faint <x y z>` in `two-games-host-faint`. A long move ends on the loading screen's "Resume Game", which waits for a press:
the op presses it for the hidden player (story_jump's checked OnPressAccept), only within 120 s of its own faint. World class
(dev tools on, a sandboxed save only: never on a real save), refused during a goto, carried, out of play, without the flow
manager, or within 30 s of the last; byte-checked (the request, its record id 5, the flow's gs request, the wake point, and
Sam's faint state's four operands) and run under `__try`. Details and logs: docs/debug-actions.md "dev_faint".

### Dev fasttravel (`dev_fasttravel`; round 41, roadmap G57)

Sam fast-travels as a mission script makes him: `DSMissionLogicCommand FastTravel 0x1433C9A10(point id)` posts the flow
manager's FastTravel flow (record 8: gs bit 12, the fade, Sam put at the construction point in this area, the fade in). The
point is `id` (a delivery point's locator id), else the nearest place of this area's place list more than 1 km away; the op
looks the point up first with the flow's own lookup (`0x142C57350`), since the flow does not check it. It exists to test the
fast travel follow (docs/coop-session.md "Fast travel"): `action dev_fasttravel 0` on the host and `@guest action dev_fasttravel
0` in `two-games-fasttravel-follow`. A loading screen's "Resume Game" is pressed for the hidden player as dev_faint's. World
class (dev tools on, a sandboxed save only: never on a real save), refused during a goto, carried, out of play, without the
flow or point manager, or within 30 s of the last; byte-checked (the command and its two operands, the request and its record
id 8, the flow's gs request, the point lookup and the flow's call of it) and run under `__try`. From the open world it does not complete: in runs `20261204-155036` (a terrorist camp's point, no room) and `20261204-160842` (the prepper shelter 'Evo-devo Biologist', point 216, with a room) the game went straight to `PrivateRoom|FastTravel|Loading|SystemPause|DirectIntoPrivateRoom`, then stayed black in `PrivateRoom|FastTravel|Setup|DirectIntoPrivateRoom` for 90 / 140 s (the flow travels through the destination's private room: its first state hands the point to `0x1426B99C0`, which keeps the point's `+0xC0` as the room, `0x1FFFFF` none). So the op refuses unless forced (`dev_fasttravel <id> 1`; the game must then be closed), takes only a point with a room (`+0xC0`), and its automatic pick takes delivery bases, prepper shelters and safe houses (place types 0..4). Details and logs:
docs/debug-actions.md "dev_fasttravel".

### Friendly fire (`friendly_fire`; the host's launcher toggle, docs/coop-session.md "Friendly fire")

Tools tab, row **Friendly fire**. `friendly_fire 0` (any session): the status, `[ff] status: ff (<side>): rule on|off (key k,
partner CAPS3 0x..), ff_melee m, capture on|off, hooked h; caught n ..., sent n (unsent, limited, relay off), rx n (bad),
applied n (hurt, no drop), refused n (dodged), faults n; our Sam health h stamina s; query lane armed|ready|off (hits,
misses, too old, other attacks)`. Hidden runs or dev_tools=1 only: `friendly_fire 1 <attack> [owner]` strikes our own Sam
with that attack (owner 1 the partner body, the default; 2 none; 3 our Sam) through the FHIT apply and logs `[ff] FHIT
struck` / `[ff] FHIT applied ... health a -> b, stamina c -> d`; `friendly_fire 2 <0|1>` the 60 s probe (every query of our
Sam's tested by the lane, hit or miss, and every hit on the partner body at OnHit); `friendly_fire 3 <attack> [dx m]` a test
FHIT to the partner at her body (dx metres east of it: a dodged strike). Scenario ini keys: `friendly_fire`, `ff_melee`
(launcher-ini overrides too). Runs: `two-games-ff-shots`, `two-games-ff-off`, `two-games-ff-melee`, probe `two-games-ff-probe`
(docs/hidden-testing.md "Friendly fire").

### Visit selftest (`visit_selftest`; friendly visits, docs/coop-session.md "Friendly visits")

Op 0 the visit status (role, machine state, matchmaking, whether the per-visit key is in) and the lobby selftest's last
verdict; op 1 (hidden runs, or dev tools on redirected saves) the one-PC Steam lobby proof: a public selftest lobby of our
own (`st_selftest=1`, `st_open=0`: never a visitor's match), its data, membership and a chat line read back, a lobby list,
left. Op 2 (hidden runs, a visitor during a visit) the rule probe: a forged LDG1 spend, lethal HIT, VOWN CLAIM and CUTASK
sent straight to the host, which must refuse each; op 3 the host's refusal counts. Details and the log lines:
docs/debug-actions.md "Visit selftest". Proven in `20261210-020900-visit-lobby-selftest` (op 1) and
`20261210-031102-two-games-visit-rules` (ops 2 and 3). "Dev build remove" takes a third number: with id 0, the nearest
structure of that type (the visit run dismantles the host's postbox, then her own generator).

## Story tools

### What works

| | How | Where |
|---|---|---|
| Read the story state (episode, the orders in progress, what is done) | `[story]` log line on every change, 1 Hz while in a world | host and guest, any session with the dev tools on (read only) |
| Dump it | `story 0` (summary), `story 1` (every main / sub order), `story 2` (the story points), `story 3` (may this game load one?), `story 4` (the world progress: each place's connection level and points, the Q-pid units; round 39 G44) | debug actions, and the Dev tools page's buttons |
| Raise a connection level | `story 5 n`: place n's level up by one, through the game's own `SetForceFirendshipOfHouseholdByGGUUID` (round 39 G44; docs/coop-session.md "World progress") | sandboxed saves only; never the guest |
| Show it | the **Story** section at the top of the Dev tools tab (F9): the state line, the story points, **Load story point** | in game |
| Go to a story point | `story_load <n>`: the game's own Load Game of `manualsave<n>` | sandboxed saves only (Local test, hidden runs); never the guest of a host-held save session |
| Keep story points | `tools\testenv\Story-Library.ps1`: a library of saves at known story points, packed into one test-save folder | `testenv-saves\story` and `testenv-saves\story-pack` (git-ignored) |

Code: `native/mod/story_state.{hpp,cpp}` (`st::story`, ticked from `dev::Tick`), `native/mod/story_rules.hpp` (the pure part,
`st_story_rules_tests`), the rows `story` / `story_load` in `debug_actions.cpp`, the page in `overlay_menu.cpp`
(`StorySection`).

### The rule

Reading is allowed wherever the dev tools are on. **Loading a story point replaces the world a save keeps**, so
`storyrules::DecideLoad` allows it only when this game's saves are sandboxed (`automation::SavesRedirected()`, and not the
hidden-run real-save override `dev_status 1 1`):

| Session | `story_load` |
|---|---|
| a game on its real save (solo, the online host with `host_save=1`, a `host_save=0` pair) | refused: `refused: this game plays on its real save; loading a story point would replace your progress at the next autosave (use the launcher's Local test with a test save, or a hidden run)` |
| the guest of a host-held save session | refused: `refused on the guest: the host's game holds the world (load the story point on the host; its load comes to you)` |
| a sandboxed solo game or `host_save=0` pair | allowed (that world only) |
| the sandboxed host of a host-held save session (the Local test) | allowed; M1 offers the load to the guest, which follows |

The page shows the refusal in amber and greys the button. Nothing in the story tools writes a fact or a mission state.

### How the game keeps the story (proven)

Static research (decompiles in Ghidra, capstone over the on-disk ds.exe, the game data's RTTI enums), confirmed in the
hidden runs below. ds.exe DC, PE timestamp 1706443442.

* **Episode.** `DSMissionGoalsResource` at `[[[0x147C0B000] +0x28] +0x1F0]` (`DSMissionSystemResource` -> its data ->
  `MissionGoals`; null outside a world). Its `Episodes` array (+0x40 count, +0x48 data; 16 episode resources, index 0 the
  prologue) and two persistent facts: `CurrentEpisodeIndexFact` (+0xA0) and `CurrentEpisodeHashFact` (+0x68). Read with the
  FactDatabase int getter `0x141AFC710([0x145794720], &ctx 0x144DD9600, fact)` (a shared-lock lookup). `SetEpisode`
  (`0x14335F3A0`) writes the hash = CRC-32C (the `crc32` instruction, start 0, no inversion) of the episode GUID's two
  qwords and sets the index fact to -2; so the index wins when it is 0..15, else the hash is matched against the Episodes'
  hashes (`storyrules::ResolveEpisode`). Every `story 0` of the runs read index -2 and a hash that matched: Episode 15
  `0x7745F917`, Episode 2 `0x5FBA5950`, the values the research predicted.
* **Orders.** `DSMissionSystem [0x147C0AFF8]`, its main / sub list `[MS+0x618B0]` (`{i32 n, i32 cap, Resource** data}`;
  resource `+0x38` MissionId, `+0x40` Order No., `+0x44` category 0 main / 1 sub, `+0x46` < 2 main or sub, main `+0x1A0`
  EpisodeId) and the mission info by id `0x14333B210(MS+0xA8, id, 0xFF)`. The info has **two** states:
  * `+0x2A` u8 `EDSMissionOrderState`: 1 not started, 2 started, **4 completed** (the game's own `CountCompletedMissions`
    `0x1433CBD90` counts `== 4`). This is the story's progress.
  * `+0x2C` u16 `EDSMissionState`: the current attempt (**4 in progress** = the order being played;
    `CheckDSMissionProgressSimple` is `== 4`), 1 available, 16 success, ...
  The first probe counted "done" from `+0x2C == 16` and found 0 everywhere (run `20261120-044156`); the order state is the
  one that moves.
* `main_total` is 60 (category 0 includes orders beyond the 48 story orders of the data catalogue), `sub_total` 37.

The summary (`storyrules::Summary`, `story::GetSummary()`): episode, the facts as read, main done / total, the highest
completed Order No., main orders started, sub done / total, up to 6 orders in progress (id, Order No., main / sub), and a
CRC-32C over every (MissionId, order state, attempt state) in the game's list order.

### Story points: the story library

There is no chapter select to call: the 84 `*_debugentry` graphs are not in the archives and every `Debug*` script export
is the stub `0x1418E9B10` (`ret 0`). The safe way to a story point is a **save made at that point**, loaded by the game's
own Load Game.

```
pwsh -File tools\testenv\Story-Library.ps1 -List
pwsh -File tools\testenv\Story-Library.ps1 -Add -Source <slot folder or checkpoint.dat> -Label ep2-order05
pwsh -File tools\testenv\Story-Library.ps1 -Add -FromRun build-testenv\runs\<run> -Label ep3-start     # newest save the game wrote in that hidden run
pwsh -File tools\testenv\Story-Library.ps1 -Add -FromSandbox local-host -Label ep3-start              # newest save of a Local test sandbox
pwsh -File tools\testenv\Story-Library.ps1 -Pack
pwsh -File tools\testenv\Start-TestRun.ps1 -Scenario story-points -SeedSaves story-pack
pwsh -File tools\testenv\Story-Library.ps1 -Probe build-testenv\runs\<that run>                       # each entry's episode
```

* An entry is `testenv-saves\story\<NN>-<label>\checkpoint.dat` + `story.json` (title and detail from the save's `[Slot]`
  header, sha256, where it came from by kind and slot only: `own saves: manualsave3`, never a path or an id; the episode and
  state line after `-Probe`). Up to 10 entries.
* `-Pack` writes `testenv-saves\story-pack\DeathStrandingDC\manualsave<10+NN>\checkpoint.dat` (and `STORY-PACK.txt`): one
  folder in the test-save layout. Slots 10..19 stay clear of M1's guest slots 5 / 6.
* Every source is opened read-only and closed at once (refused while the game writes it: `checkpoint.dattemp`); the tool
  writes only below `testenv-saves\story` and `testenv-saves\story-pack`.
* **Making new points from sandboxed play:** play a Local test (or a hidden run) to the point you want, save, then
  `-FromSandbox local-host` (reads `<game>\stranded_together\sandbox\local-host\saves`) or `-FromRun <run>` (reads the run's
  `saves-scratch-changed`). Saves of another account need the foreign-save bypass, which hidden runs and the Local test have.

The library today (`-Probe 20261120-045106-story-points`):

| Slot | Entry | Story state after the load |
|---|---|---|
| manualsave10 | `prologue-order01` (own saves) | Prologue, Order 1 in progress, 0 done |
| manualsave11 | `ep1-order02` (own saves) | Episode 1, Order 2 in progress, 1 done |
| manualsave12 | `ep1-order03-done` (own saves) | Episode 2, nothing in progress, 3 done (Sam in the private room) |
| manualsave13 | `ep2-order05` (own saves) | Episode 2, Order 5 (main) and Order 6 (sub) in progress, 4 done |
| manualsave14 | `postgame-ep15` (complete-100) | Episode 15, 48/60 main and 34/37 sub done, highest Order 70 |

**Using it:** hidden runs `-SeedSaves story-pack`; the launcher's Local test: Debug > Test saves > Choose folder >
`testenv-saves\story-pack` (its layout is `<folder>\DeathStrandingDC\<slots>`). Continue loads the newest entry; then the
Dev tools page's Story section (or the game's own Load Game menu) goes to any other.

Which seeds the co-op playthrough still needs, episode by episode, and in what order to capture them:
docs/playthrough-plan.md (roadmap G26 / G30). Round 37 (G26): a hidden run cannot make the first one, the Episode 1 body bag
(it is Order 3, id 30, not Order 2; a lab start of Order 3 makes no bag: `probe-body-bag`); the plan's "Seeds to capture"
gives the steps to capture it by hand and the check run `story-seed-bodybag`.

### `story_load`: how it loads

In a world only (session global set, a local player, nothing loading; menus and cutscenes are fine, as for M1's guest,
which calls the same function in any state). It checks the slot file below the sandbox's own save folder
(`SavesScratchRoot()\DeathStrandingDC\<account>\manualsave<n>`), then the slot cache refresh `0x141A00DA0(0)`, the exists
check `0x1426376E0(app, 1, n)` and the pause menu's Load Game `0x142636990(app, 1, n)` (all three proven by M1). The pending
load is followed: the world unloads (or the local player changes), then the new world must stand 3 s with its mission goals
before `[story] load of manualsave<n>: in the world after N s` and `[story] after the load of manualsave<n>: <state>`
(timeouts: 30 s to start, 180 s to arrive). At the title the game's own Load Game is the way (the request is refused there).
In a host-held save session the host's in-world Load hook sees it (`[coop] host: in-world Load (type 0x1, index 13 ...) ->
manualsave13 (load #2)`) and the guest follows.

### Why no mission jump

`RequestDSMissionStart` (`0x1433C9C30`), `RequestDSMissionSuccess` / `Fail`, `OpenMissions`, `SetEpisode` and the fact
setters exist and could be called, but every main order is a node graph scripted against the world the earlier orders left
(areas and the chiral network unlocked, NPC and BB state, cargo, cutscenes). A forced start or success skips none of that and
the next autosave keeps the half-set state: a soft-lock risk with nothing to gain over a save made at that point. They are
not built. For story-sync research later they are listed with their bytes in the research notes (the addresses above plus
`0x1433C9C30`, `0x1433C9C80`, `0x1433C9BF0`, `0x1433CFF90`, `0x14335F3A0`, `0x141AFCE50`); any such tool must stay
sandbox-only behind the same rule.

### What future story sync can use

* **Compare:** `story::GetSummary()` on both games (any thread). Two games at the same story point have the same `crc` (the
  two-game run: host and guest both `crc 0x41CFDF14` after the load). A sync can send `{episode, crc, main_done,
  highest_done_order, progress ids}` in the link's STATE message and show "story differs from the host" outside M1 sessions.
* **Bring the guest along:** in a host-held save session the guest already follows every host load (M1), so a story point
  the host loads, by `story_load` or the game's menu, reaches the guest (proven).
* **Diagnose:** `story 1` lists every order's order state and attempt state, the raw material for deciding what a sync
  would have to carry.
* **Test:** the story library gives repeatable starting points in hidden runs (`-SeedSaves story-pack`, `story_load <n>`).

### Byte checks (`story_state.cpp kSites`)

On the first tick: `[story] story tools: 32/32 byte checks ok; probe on, load on, order names on` (round 39: the last 5 are the order names', docs/coop-session.md "The host's orders on the guest's screen"). A mismatch turns off the probe or the load
(`[story] byte check FAILED: <site>`, the page shows `Off (game build differs): story probe: <site>`).

| Check | Address | Gates |
|---|---|---|
| SetEpisode body (the goals path `+0x28` / `+0x1F0`, Episodes `+0x40` / `+0x48`), its hash fact `+0x68` / context / FactDatabase / `crc32`; RIP targets `0x147C0B000`, `0x144DD9600`, `0x145794720` | `0x14335F3A0`, `0x14335F413` | probe |
| the episode getter (index fact `+0xA0`, the same context and FactDatabase as RIP targets) | `0x14333C820` | probe |
| FactDatabase int getter | `0x141AFC710` | probe |
| GetMainMissionIdArray (`[MS+0x618B0]`, `+0x46`, `+0x38`; RIP target `0x147C0AFF8`) | `0x1433CD980` | probe |
| mission info by id; CheckDSMissionProgressSimple (`MS+0xA8`, `+0x2C == 4`); GetMissionCategory (`+0x44`); CountCompletedMissions (`+0x2A == 4`; RIP targets `0x147C0AFF8`) | `0x14333B210`, `0x1433CA510`, `0x14335E670`, `0x1433CBDB5` | probe |
| the goals context GUID (16 data bytes); RTTI `DSMissionGoalsResource` `0x144DC5010`, `FactDatabase` `0x144885B30`, `DSMainMissionResource` `0x144DD7650` (objects are checked against them before every read) | `0x144DD9600` | probe |
| ContinueLastSave (the session `0x147BE6318` and app `0x147BE6330` globals), slot cache refresh, slot exists, pause-menu Load Game | `0x142642A00`, `0x141A00DA0`, `0x1426376E0`, `0x142636990` | load |

The game calls are SEH-wrapped as a last resort only; every pointer and object is checked first. A fault turns that part off
for the run.

Round 40: `story::MissionInfoOf(id, &view)` (story_state.hpp `InfoView`: the info, its resource, `+0x2C` state, `+0x2A`
order state, `+0x30` flags, the resource's `+0x46` kind) reuses the "mission info by id" check above (no new site); a fault
in the lookup turns the probe off. Its user is the order list's show / hide mirror (docs/coop-session.md "The host's orders
in her native order list", the `order_track` action in docs/debug-actions.md), which has its own 5 byte checks.

### Proof runs (hidden, foreground, one at a time)

* `20261120-045106-story-points` (`-SeedSaves story-pack`): **pass**, 0 failures, game exit code 0, saves unchanged, restored,
  no violation, 0 cloud uploads. Continue (Episode 15), the slot list, the page (`01-dev-page-story`), all five story points
  loaded in 3.6..6.6 s each with their state (`10-manualsave10` .. `14-manualsave14`: "Prologue: Porter / [Order No. 1]
  Smart Drug Delivery" on the HUD, Sam in the private room for Episode 2, ...), `story 1`, the real-save refusal through
  `story 3`.
* `20261120-044929-two-games-story` (`host_save=1`, `-GuestSeed profile-only`): **pass**, 0 failures, both exit codes 0, saves
  unchanged, restored, no violation, 0 uploads. Both probes read Episode 15 `crc 0x7FB255DD`; the guest's gate refuses, the
  host's allows; the host's `story_load 13` is offered as load #2, the guest writes it as manualsave6 and loads it; both
  read Episode 2 `crc 0x41CFDF14`; the guest's page (`03-guest-dev-page`) shows the state and the refusal.
* `20261120-044156` and `-044646` (fails, fixed): "done" from the wrong state field; the load was refused in the private
  room by a stop-event gate the game's load does not need; `?action` still counts a refused load as a failure (hence `story 3`).

### Gaps

* No free story jump at the title (use the game's Load Game there). Round 32 adds an order start, a lab-tier complete and the
  episode set inside a loaded world: "Story jump tools" below.
* The library holds five points (the prologue to Order 5, and post-game); Episodes 3..14 need saves made in sandboxed play
  (`-FromSandbox` / `-FromRun`). Building them needs real play (bosses, cutscenes): not automated (round 37 G26: not even the
  body-bag point, see above). The library holds 10 entries; the playthrough plan needs 18.
* A save's `[Slot]` title is in the language it was made in (complete-100's is Portuguese); non-ASCII shows as `?`.
* Reading the facts of a save file offline (without loading it) would need the save's compression format: not done; the
  library's states come from loading each entry (`-Probe`).
* Not run visibly with the launcher's Local test (the hidden two-game run uses the same mod paths with `host_save=1`).

## Story jump tools

Round 32. Jumps inside one loaded world, for story-sync testing: save here as a new story point, jump to another area and
back, log / go to / start an order (and, lab tier, complete or fail it), set the episode, the census of the loaded demo
scenes and play one, play a movie. Code `native/mod/story_jump.{hpp,cpp}` (`st::storyjump`, ticked from `story::Tick`), rules
in `story_rules.hpp`, catalogue in `story_catalogue.{hpp,inc}`. Actions and their exact log lines: docs/debug-actions.md
"Story jump tools". Proven in hidden runs (round 32): the census, save here, an order start (and the lab complete, 0
game-server writes), the linear order probe, and the area jump to 500 / 600 and back. Still open: see "Gaps".

### Tiers (`storyrules::DecideJump`)

* **Sandbox**: the dev tools on, the saves redirected (a sandboxed save), not the guest of a host-held save. Refusals:
  `refused: this game plays on its real save; a story jump changes what the next autosave keeps ...`, `refused on the guest:
  the host's game holds the world (jump on the host; story follow brings its next save to you)`.
* **Lab** (`story_order 2` complete, `4` fail): sandbox, and a hidden run or `story_lab=1` in session.ini (default 0): `refused:
  lab tool, it fakes an order result the game may report online (hidden runs, or story_lab=1 in session.ini)`.
  Round 39 (G41): the one lab op allowed on the guest of a host-held save is `story_order 2`, in a hidden run, with her saves
  redirected and the guest lock active (`DecideJump`'s `guest_lock_test`): the stand-in for her terminal delivery, which the
  lock refuses (coop-session.md "The guest lock").
* Read-only ops (`story_order 0`, `story_area -2`, `story_cut 0` / `4` / `6`, `story_fact 0` / `2`) need only the dev tools on.
  `story_cut 7` and `story_fact 1` (issue #2 r5 stage 1): sandbox, and on the guest of a host-held save lab in a hidden run only.
  `story_cut 1 <row> 2` (issue #2 r5 stage 7, critic C22): the guest's only, lab in a hidden run only: the play fact set as
  her mission does (not marked as the mod's set, so her cut relay may hold it); no watch of its own.
* Round 37 (G29): `story_order N` means the record `storyrules::PickOrderRecord` picks among every main / sub record with
  Order No. N: a running one (the record `story 0` lists) first, then a story id over a DC nightmare rematch (ids 20000-29999,
  `ds/mission/nightmare_mission`: DSMainMissionResource with EpisodeId -1 and no order point; 25130 / 25320 / 25430 / 25500 /
  25610 / 25630 / 25640 carry Orders 1-7, 20130 / 20430 / 20610 / 20615 / 20640 their base orders 16 / 46 / 64 / 65 / 68).
  Before round 37 the first match won, so Orders 1-7 read the nightmare record (Order 2 -> 25320 while 20 ran), and the
  round 32 `story-order-start` / R3 start and lab complete of "Order 4" acted on 25500, not Order 4 (id 50).
* Round 35 S2, `story_order_id <op> <id>` (route C: a mission by its id, for the post-game ones the Order No. list does not reach,
  e.g. `1 20615`, the Higgs rematch): ops 0 log, 5 go to its order point, 1 start only, with `story_order 1`'s sandbox tier,
  world gate and `OrderStartCheck`; never a complete or a fail (no lab ops at all), never the episode set (a mission of a later
  episode is refused), and refused on the guest of any session (`never on the guest (the host's or a solo sandbox only)`); its
  op 0 is refused there too.
* Round 35 rematch, `story_scene <op> <id>` (route 1: a mission's large scene, `ActivateMissionLargeScene`): op 0 log (no
  write, no lazy scene-list fill; also during a cutscene), 1 on, 2 off, every op with `story_order_id`'s sandbox tier; 1 / 2
  only for 615 / 20615 / 20610, never in a cutscene: 1 only inside that mission's running order in its area with BossBattle, 2
  never under a running order or a boss fight; refused on the guest for every op. `story_area <area> <preset>`: the same tier as `story_area` (preset 1 `b01`, area 600).
* The host of a host-held save may jump; once per run: `[story] jump on the host: the guest does not follow until the next
  offered save`. (Round 33 S2: with `section_follow_area=1`, the default, the guest's game follows the host's area by its own
  area change all the same: `storyjump::FollowAreaAt`, the same jump without the tier gate, landing at the host's position or
  the area's arrival point; docs/coop-session.md "Section follow".)
* Round 33 S3: `storyjump::FollowCutscene(now, net, play, ...)` is story_cut's start without the tier gate, for the guest of
  a host-held save (cut_follow.cpp, on the host's CUTPLAN): the network by GUID, its play fact (a wait loop) or
  DSNotifyStartSequence + Start (idle), watched like a story_cut play (`storyjump::FollowCutsceneRunning`, `FollowTick`); the
  guest's Sam is not put back (no `story_cut 3` offer). Read only, asked first by cut_follow (review fixes):
  `storyjump::FollowCutsceneHere` (the network here and startable / absent / never / the registry unreadable) and
  `storyjump::FollowCutsceneScene` (the catalogued demo row of that network and its Scene's origin and radius in this world).
  `storyjump::FollowRefusedOnSam()`: the last FollowArea / FollowAreaAt was refused by the world gate's Sam step. `storyjump::CheckNow()` runs the byte checks at start-up (cut_follow's
  detours patch DSNotifyStartSequence and the network Start next). story_cut's play fact path tells cut_follow on the host
  (`cutfollow::NoteFactStart`): docs/coop-session.md "Cutscenes together".

### The world gate

Every write waits for: a session and a local player, nothing loading, the busy predicate `0x1426303B0(session)` false (a save or
load queued), the area manager idle (`[0x147AE90E8] +0x4C == 0xFFFF`, gs `0x20000000` clear), no cutscene (`roomoutfit::CutsceneState`: gs `0x40`
except the playable private room PrivateRoom|Cutscene|StayPrivateRoom, gs Movie / InGameCutscene, Sam bound to a sequence), and Sam free (`game::PlacementGate`; the order calls skip it: the private room of a story point holds it shut;
`story_cut 2` skips the cutscene part). `story_save` and the arrival of a jump also need the gate free for 3 s. The page shows
the gate's reason ("Not now: ..."). A fault of the busy predicate turns the gate off for the run and drops every running job once (our
cutscene's sequence notice dropped and its network stopped, or its start request withdrawn; an unused arrival pose cleared; the movie
reference released unless the game still points at it). A byte check turns off only its own tool:
`RequestAreaChange` only the area jump, `SetEpisode` only the episode set (an order start that needs an episode change is then
refused).

### What each tool calls

| Tool | Game calls (ds.exe DC) | Watch |
|---|---|---|
| `story_save` | save_guard's `CallCreateSave` (`DSCreateSaveGame`), type 1 / 4 | save_guard's watch: `saveguard::TakeFinished` (60 s) |
| `story_area` | arrival set `0x1432C86C0` (a ground pose for 500 / 510 / 520 / 600, the kept pose for -1; other areas: clear `0x1432C7060`), `RequestAreaChange 0x1426368A0`; the loading screen's `OnPressAccept 0x143258EB0` (see below) | manager `+0x48` / `+0x4C`, gs, 3 s standing (110 s) |
| `story_order` | info by id `0x14333B210`, start `0x1433B80A0`, success `0x1433B82D0`, fail `0x1433B75E0`, `SetEpisode 0x14335F3A0` | the info's `+0x2A` / `+0x2C` at 2 Hz (30 s / 15 s) |
| `story_order_id` (round 35 S2) | info by id `0x14333B210` (the main / sub list `+0x618B0` walked for a resource with that id at `+0x38`), start `0x1433B80A0`; op 5: `dev_goto`. The same byte checks as `story_order` (feature `order`) | the info's `+0x2A` / `+0x2C` at 2 Hz by its id (30 s) |
| `story_scene` (round 35 rematch) | the mission's GUID (its Order list resource `+8`, else a table: 615 / 20615 / 20610), the game's mission-by-GUID lookup `0x14333B970(MS+0xA8, &guid)` (the resource's id `+0x38` must match), its vtable `+0x148` / `+0x150` / `+0x158` getters (SceneActivationFact, SceneUnloadingFact, LargeScene GUID), the bool get `0x141AFCC10` with the DSMissionSceneContext GUID `0x144DD95F0`, `IsRunningMissionLargeScene 0x1433CFCE0`; ops 1 / 2: `ActivateMissionLargeScene 0x1433C7010(&guid, 1 / 0)` (it sets the activation fact in DSMissionSceneContext through `0x141AFD260`, and the unloading fact to the opposite when there is one) | op 1: 1 Hz for 60 s (`[story] scene watch id I +T s: scene fact, unloading fact, running; BossBattle, HiggsFight; the order's attempt / state / flags; area / pending; gs`) |
| `story_episode` | `SetEpisode 0x14335F3A0(&Episodes[E] +8)` | the story summary right after |
| `story_cut` | scene array `0x147BC9218`, the SequenceNetworkInstance registry `[0x147BD3050]`, `SetForcedActivation 0x14241DEC0`, the FactDatabase `[0x145794720]` bool set `0x141AFD260` / get `0x141AFCC10` with the Global context `0x1448887B0`, `DSNotifyStartSequence 0x1433CA200` / `DSNotifyEndSequence 0x1433CA170`, network `Start 0x1424E8520` / `Stop 0x1424E8570`, the gate `0x142E1FC20`, `CanStartCutscene 0x1433CB250`; op 5: `dev_goto`; ops 6 / 7 and `story_fact` (issue #2 r5 stage 1): the condition walk (`cut_mirror.cpp`), the FactDatabase int get `0x141AFC710` / set `0x141AFCE50`, the cache bytes and `SetForcedActivation` (below) | the scene's stream / content bytes, the network's started / busy bytes and current node (`+0x70`), gs `0x40`, bound, scene_sync's frames (`scene::GetLocalCut`), 4 Hz (30 s spawn, 20 s wait loop, 240 s) |
| `story_movie` (off: `story_movie=1`) | StreamingRef copy `0x141DDB460` / release `0x141DE4320` (a temporary proxy `{ds/movies/movie_list, GUID}`, priority 7; String ctor / dtor `0x14190AA00` / `0x14190AD20`), `PlayMovie 0x143634F70(session +0x880, res)` | the ref's loaded bit (10 s), gs `0x40000` (15 s to open, 600 s at most) |

All calls are SEH-wrapped and made on the game thread. A fault turns only that tool off for the run, with its reason on the
page.

**The loading screen's Accept.** After an in-session area change the switch finishes and the loading screen waits for the
player's Accept: gs holds Setup | SystemPause | WaitCloseLoadingScreen (bit 41). Once the area is the target, nothing is
pending, no AreaChanging / Loading bit is set and bit 41 has held for 2.5 s, the jump presses Accept once: `OnPressAccept
0x143258EB0(nullptr)`, only when the screen (`[[0x147C00128] +0x2C8]`) is shown, session `+0x44C` (load pending) is 0 and
`LoadBusy 0x14324EE40(ls)` is 0. Log: `[story] area jump: the loading screen waited for Accept 2.5 s; OnPressAccept called
(gs cur .. req ..)`. A LoadBusy fault turns the Accept off for the run; the timeout line says whether Accept was pressed.

**The arrival pose.** The linear worlds have no designed spawn: their only AIMarker is `P_1`, a placeholder at (0, 0, 1990),
and with the arrival cleared the spawn `0x142632DE0` put Sam ~100 m under the WW1 terrain (run 20261128-123913, the grey
void). A forward jump into 500 / 510 / 520 / 600 sets the arrival to one of the game's own mission locators on the ground
(`storyrules::ArrivalPoint`: `00320_marker_cliff_area_05`, `locator_00500_marker_gate`, `locator_00630_marker_cliff_01`,
`locator_00650_knot_space_sam_position`, +1 m), the way a ChangeArea node does. Round 35 rematch: `story_area <area>
<preset>` takes a named arrival instead (`storyrules::ArrivalPresetPoint`; preset 1 `b01`, `story_area 600 b01` in a
scenario: `ch_area_locator_b01_from_04_m00610` (-694.44, 165.39, 102.98), Col0 (-0.998, -0.061), +1 m, the private room's
Sleep-graph arrival on the Beach ~133 m from the `cs07_00800` origin; area 600 only). With no preset the jump is unchanged. Logs: `[story] area jump: arrival set to
<locator> (x y z); read back flag 1 ...`, then on arrival `arrival consumed by the spawn; D m from the pose, z +N` and 5 s later
`5 s later in area A at x y z (...) - standing` (or `- FELL (no ground there)`: more than 3 m under the pose). A rejected
request clears the arrival again. RequestAreaChange's args 3 / 4 (construction point / program ids) never place the player:
the battlefields have no construction points, so the jump passes -1 / -1.

**Order complete.** The order counts as complete when its state (`+0x2A`) reaches 4 (Completed); the attempt counter goes
back to 1 at the same moment, so it is not checked. An order with a start point goes to that point's area first
(`point_area`).

**Save slot.** `story_save` names its slot from save_guard's watch; when the watch has no type / index, it takes the
newest `manualsave*` / `autosave*` / `quicksave*` `checkpoint.dat` in the account folder written since the save was asked for
(`story::NewestSlotSince`, 2 s slack).

**The movie (`story_movie`).** Off by default: its play request hung the game in run 20261128-121454. `story_movie=1` in
session.ini turns it on for research; the refusal says so.

### Byte checks (`story_jump.cpp kSites`, `kRips`)

42 sites (prologues, with call and RIP displacements wildcarded, the mission-scene list fill's `+0x30` branch at `0x1433A6FE4`,
and the Global and DSMissionSceneContext fact contexts' 16 bytes each), 27 RIP targets (among them the session, area manager, DSMissionSystem, DSMissionSystemResource, scene array,
sequence network registry, FactDatabase and DSGameState globals, the game's own Global bool set at `0x1426168DB`, and
ActivateMissionLargeScene's / IsRunningMissionLargeScene's DSMissionSystem, lookup, FactDatabase, context and bool set, and
IsRunning -> `0x1433A84B0` -> `0x1433A6F30`) and the streaming manager's vtable `+0x10` (70 checks), checked on the first
use (verified against the on-disk ds.exe with `tools/re/dsre.py`). One summary line: `[story] story jump tools: N/M byte checks
ok; save on|OFF, area on|OFF, order on|OFF (lab on|OFF, fail on|OFF), episode on|OFF, census on|OFF, cut on|OFF (play fact
on|OFF), movie on|OFF, scene on|OFF, scene fields on|OFF` (round 35 rematch: `scene` is `story_scene`, feature `kFScene`;
GitHub issue #2 stage 1: `scene fields` is the read-only Scene field log below, feature `kFSceneFields`, two checks of its own).
A failed site: `[story] jump byte check FAILED: <site>`; only the tools that use it go off (`story jump: <site>` on the page;
the busy predicate or RequestAreaChange off: every write tool off). `story_save` also needs save_guard's own checks: when
save_guard is not installed (no riding together, no hidden run) they run on the first `story_save`, without hooks:
`[save] byte check FAILED: <site> at 0x.. (story save)`.

### The catalogue

`tools/testenv/cutscenes.txt` (611 cutscenes: name, root SequenceResource GUID, Order No., episode), `demo-scenes.txt` (195 demo
scenes since the stage 0 scan below, the first 51 hand-kept: sequence, Scene GUID, Order No., episode, area, root SequenceNetwork GUID, play fact GUID, play fact name, play fact
persistent; two have no Scene GUID in the data, two no network and no play fact) and `movies.txt` (54 movies of
`ds/movies/movie_list`). Names and ids only. `python -I tools/re/gen_story_catalogue.py` writes `native/mod/story_catalogue.inc`
from them (`--tsv <dir>` first rewrites the three lists from the research TSVs; the network and play fact columns come from
the archive walk and are kept by name).

**The scan (GitHub issue #2 stage 0).** `python -I tools/re/gen_story_catalogue.py --scan` reads every sequence network, Scene
and script core of the prefetch list from the game's archives (`tools/re/ds_archive.py`; about 88,800 paths, 7,879 cores kept,
45 s; cached in `tools/re/.cache/storyscan.json.gz`, `--rescan` reads again, `--game <dir>` names the game folder) and
rewrites `demo-scenes.txt` append-only (the 51 hand-kept rows first, unchanged, then 144 scanned rows: 195; 197 with the r5
stage 0 X2 rows below), the new
`tools/testenv/cut-roots.txt` (4,697 runtime roots: every SequenceResource of every network, sorted by GUID bytes, with its
class: story, mission, death, private room, cut-in, BB / radio, knotspace / nightmare, other) and the `.inc`. It needs
decima-workshop's type JSON `dsdc_types.json.gz` (GPL, not in the repo): it is kept in `tools/re/.cache/dsdc_types.json.gz`
(git-ignored; `--types <path>` for another place; see [game-data-index.md](game-data-index.md)). The new demo columns:
class (story, death, special, other), mission (gl_ld_mission id), trig (`walkin`: a script among the Scene's own cores handles
MsgTriggerEntered, references a CollisionTrigger and the row's play or AlreadyPlaying fact; `area`: no other referencer of the
play fact, or a scene-activation handler; `node`; `none`), leadin (that script reads an `*ingame_sequence*` fact), chain
(another demo network with its own row references the play fact: never positional), play setter (`graph`: only the
mission's own graph references the play fact; `script`, `network`, `mixed`: graph and script) and the AlreadyPlaying fact.
All are reference-based (who names the fact), not proven reads or writes. `tools/testenv/demo-review.txt` is the hand review
(one line per play fact: `ok`, `boss`, `room`, `unreviewed`); an unreviewed row is never followable
(`storycat::DemoFollowable`: story, mission > 0, Scene GUID, play fact, review ok). `--check` proves the 51
legacy rows reproduce, no root sits in two classes, lists rows that share a network, story rows without a Scene GUID and the
H1 / H3 candidates (walk-in, no lead-in, graph setter, not chained, a mission in story-pack points 10-15; the setter `mixed`
rows as a fallback list).

**The r5 stage 0 scan (GitHub issue #2 r5).** The scan cache is version 2 (the Scene condition fields, the condition
resources, the graph constants' facts, the pause events: an old cache is read again). `--scan` (the `Stage0` class) adds four
demo columns, so `demo-scenes.txt` has 20: room_parent (under `scn_private_room_instances`), force_safe, allowed_parent (only
`sq_cs03_s00100_parent` for rows 22 / 23) and since (the `cut_rows` level the row's stage 0 data counts from: 4 for the Scene
GUIDs the scan found for rows 20, 24, 64, 110 and 133, the rows reviewed `ok4` / `boss4` and the X2 rows; `0` otherwise; a
row's since is kept from the file on the next scan). It appends the two X2 rows (195 cs76_s02450, 196 cs07_s00500), maps a
root network with no row of its own to its core's first row in `cut-roots.txt` (X1 sub-roots) and writes
`tools/testenv/mirror-facts.txt`: the mirror allow-list (GUID, name, bool / int, class C / P / F / G, rising only,
persistent, owner rows, reader rows; 153 facts, its crc in the header). `demo-review.txt` takes `ok4` / `boss4` (an `ok` /
`boss` that counts from `cut_rows=4`) and, for a row with no play fact, its root network GUID as the key. The `.inc` gains
`ST_DEMO`'s room_parent / force_safe / since / allowed_parent and `ST_MFACT` / `ST_MFOWN` / `ST_MFREAD` / `ST_MFCRC`
(`storycat::kMirrorFacts`, `kMFactOwners`, `kMFactReaders`, `kMirrorListCrc`, which `MirrorListCrc()` recomputes at compile
time). `--check` prints every story row's columns with the reason a row is not force-safe, the mirror list's counts and what
it left out, and fails unless the plan's expected room_parent rows, known-unsafe rows, allowed parent, L Scenes, X1 sub-roots
and X2 rows hold (`STAGE 0 CHECK PASSED`). See [coop-session.md](coop-session.md) "Stage 0 catalogue columns". `story_cut 0`
logs the census's known list in parts (`... demo scenes known (part): ...`) so the whole list is in the log.

**Which rows the cut follow binds (stage 2, key `cut_rows`).** `storycat::DemoInRows`: `cut_rows=3` (default since run
`20261207-220921`) every followable row whatever its setter (142 bound); `cut_rows=2` binds the 46
hand-kept story rows (`DemoLegacyStory`: the 44 followable ones and cs02_s03610 / cs03_s00150, which have no Scene GUID, as
v1.0.3), the scanned followable rows whose play fact setter is `graph`, and the 14 rows reviewed `boss` (bound only so that
the boss refusal names them; the boss column `storycat::DemoBoss` replaced the play fact name parse `BossFightCutMission`,
and the two agree on every hand-kept row); `cut_rows=1`
the 51 hand-kept rows exactly as v1.0.3; `cut_rows=0` none. `cut_rows=4` (r5 stage 0, `CutRows::kRowsReviewed`; not the default: stage 8's runs could not prove it, coop-session.md "Stage 8: the cut_rows=4 rows") adds the rows
whose stage 0 data counts from 4 (`DemoSinceOk`, `DemoSceneAt`) and the self-starting X2 rows (`DemoSelfStart`). `FindDemoNet(net, play, rows)` serves the host's
plan, the guest's follow, the CUTASK answer and the follow's scene lookup. The host's play fact watch keeps one entry per
(network instance, row) (`DemoRowsOfNet`: 37abf773 holds cs00_s00200 and cs00_s00220), up to 96 entries; the guest's armed
table holds up to 64 facts of armable rows (`DemoArmable`: bound, a play fact, not a boss row, and for a scanned row only
setter `graph`; the hand-kept rows keep v1.0.3's arming). A full table is logged once when it fills
(`[story] play fact watch: the watch table is full ...`, `[story] cut relay: the armed table is full ...`) and once when it
has room again. The `[config]` cut_pull line ends `cut_rows=N cut_pull_kind1=N cut_pull_root_ms=N`.

**The kind 1 pull's root facts (stage 3).** `storycat::RootPull(guid, rows)` gives the pull's gate a runtime root's table row:
found, class (`RootClassShared`), mission, demo row, positional (`DemoPositional`: walk-in or area, never a chain), boss,
reviewed ok, followable here (`DemoInRows` and `DemoFollowable`: the guest's pull defers to the host's plan for these) and
beat (`DemoBeat`: a cs5x-cs7x demo of a mission folder with its own play fact, never pulled). The class is
`storycat::RootClassOf` (a story root whose row is reviewed `room` is a private room root). `RootVetoesKind2` names the root
classes that end a kind 2 pull.
`scenerules::PullRootClassWhy` names each per-player class in the refusal. Unit tests: `tests/scene_rules_tests.cpp`
`TestCutPullKind1` (the gate's order, the root's binding, the played roots, the pull against the plan) and
`tests/story_rules_tests.cpp` `TestRootPull` (the logged roots through the real table). The rules and runs: coop-session.md
"The kind 1 pull".

**How a demo cutscene plays.** A demo Scene is a container; its root SequenceNetwork is the cutscene. 49 of the 51 networks
AutoStart into a looping `Wait_Sequence` whose InterruptHandler (or InterruptNode) leads to a BooleanFact node: false loops back,
true runs on into the cutscene sequence. The fact (`ldfn_00060_Cs02S00850_play` for row 16) is the mission's trigger, always in
the Global context, and the node polls it on each network update. So `story_cut 1` sets that fact (after `CanStartCutscene`),
watches the network leave its wait node, and puts the fact back to its value before 1 s later (a reset network must not replay
at once; eight play facts are persistent, `ldfp_`). A network that is idle and not started (no wait loop) is started the old
way (`DSNotifyStartSequence`, then its `Start`). The scene's content (and so its network) only exists near Sam: the streaming
manager ticks only scenes within their ActivationRadius + 160 m of the focus (its spatial tree), so a far scene is refused with
its distance, and `story_cut 5 row` takes Sam to the scene's origin (the ground under it; read from scene `+0x20`, nothing in
the catalogue) first. A near scene not yet streamed is forced active (`SetForcedActivation`, put back at the end). GUID text is the Windows form; the raw bytes
are its `bytes_le` (as `scenerules::GuidText` prints them). scene_sync's probe and episode lines name the cutscene (`; cut
cs02_s00400`, or `not in the catalogue`). Rows are 0-based: `story_cut 1 <row>`, `story_movie <row>`.

**The cut roots in the logs (GitHub issue #2 stage 1, log only).** Every cut line that carries a root (CutTag, the probe,
the cut follow's host lines) names it from the root table: `; root sqCs02S00850 (story, mission 60, row 16 cs02_s00850)`,
else the older `; cut <name>`, else `; root not in the root table` (a root to add). On both roles each local cut logs
`[scene] cut begin #N at x y z (kind K; area A)` at its first tick, then once per new root `[scene] cut #N root <guid>: <root>
(<ms> after its begin; kind K)` and the partner's roots once each (`[scene] partner cut #N root ...`). A root of a demo row with
a Scene GUID adds `[scene] cut #N scene fields of <row>: origin, radius, condition (+0x258) set / none, its result (+0x260),
activated (+0x29C), content (+0x2E8: 3 idle, 0 spawning, 1 spawned, 2 destroying), forced (+0x330); play fact <name> 0/1,
AlreadyPlaying 0/1` (`not in its network` when the fact is only in a script; one structural read of the Scene, gated by the content test 0x14240F8DE and UpdateActivation's condition
step 0x14241C7E7; when one fails: `... not read (a byte check failed: ...)`). Only the play and AlreadyPlaying facts are
resolvable (through the row's network nodes); the Scene's other condition facts are not catalogued. Run
`20261207-201510-cut-walkin-probe` (`cut-walkin-probe.txt`, H1): cs02_s00850 began by itself at its trigger 692092d9 as kind 1
with no kind 2 first, its root named 0 ms after the begin.

**Scene conditions and the force (GitHub issue #2 r5, stage 1; dev ops, no ini key).** Rules and runs: coop-session.md
"Scene conditions: the stage 1 probe".

* `story_cut 6 <row>` (read only, both roles): `[story] cut probe: resolver: N scenes walked, C conditions, F distinct facts,
  L of them on the allow-list; R of 153 allow-list facts resolved (...)`, then `cut probe row R NAME: N Scene entr(y|ies) in
  the array, D distinct Scene objects (array state S); room_parent .. force_safe .. boss ..; AlreadyPlaying v`, per copy its
  fields (`activated a (predicted p[: why]), started, enabled, forced, relation, conditions, caches +0x260 / +0x270 / +0x271,
  +0x29B, content, ForceUnload / ForceDeactivate, owned, radius, origin`), each condition slot's facts (`name [#idx class]=v
  (graph)`, `[not listed]` for a fact off the allow-list), its ancestors (array members only; `(the private room's
  instances)`), the descendants a force would flip (`predicted flip k: <guid> (catalogued row R ...|not catalogued)`), and
  `mirror would: ...; force would: [refuse: ]why (Sam D m from its focus: in range|story_cut 5 first; it streams within M m)`.
  The page line: `cut probe row R NAME: N copies; mirror would: ...; force would: ...`.
* `story_cut 7 <row> [1]` (sandbox tier; the guest: lab tier in a hidden run only, as `story_order 2`'s guest-lock test): the
  gate `cutmirror::SceneForceGate` (refusals in order: manager shutting down, not in the array, boss, parent private room,
  not force_safe, chain incomplete, an ancestor outside the array or a room ancestor, not started, not enabled, forced 2,
  ForceUnload, ForceDeactivate, AlreadyPlaying (unless `[1]`), more than one copy in reach, an inactive ancestor that is not
  the allowed parent, catalogued or self-net predicted flips). Refused: `cut force NAME (row R) refused: why; no byte
  written`. Else the cache bytes that read 0 for a set condition are written top-down (ancestors first), the top ancestor's
  forced state re-applied, then `SetForcedActivation(scene, 1)`: `[story] cut force NAME (row R): +0x260 0->1, +0x271
  0->1; SetForcedActivation ok; activated a -> b, content c, caches x y z (...)`, and story_cut 1's watch takes over (its
  network, its play fact). While it is watched a written byte the game sets back to 0 is written again (`re-asserted`); at
  its end `[story] cut force row R: caches restored (p of w bytes put back, l left as the game set them); re-asserted n
  time(s); ...` and `cut play row R: the scene's forced state back to 0: ok`. An already activated Scene: nothing written,
  `story_cut 1`'s play instead.
* `story_fact 0` lists the allow-list with this world's values (`[story] story fact list (part k): #i name=v ...`, then
  `story fact list: 153 facts on the allow-list (crc 0x4917CE1B), R resolved here, ...`); `story_fact 2 <i>` reads one;
  `story_fact 1 <i> <v>` sets one (host / solo: sandbox tier; the guest: lab tier in a hidden run only): `story fact #i NAME
  (bool, F demo flag) set: a -> b (read back c); N loaded Scene(s) read it; ...`, then the reader and owner rows' scene
  fields at +0, 0.1, 0.5 and 2 s (`[scene] fact +0.1 s scene fields of ...` and one `scene chain of ... copy c/n` line per
  copy). The index is the allow-list's (0-based, `tools/testenv/mirror-facts.txt` order): the debug actions take numbers only.
* `story_cut 2` with nothing to stop now answers `nothing to stop: no play of ours is running` (ok, no longer a failure), and
  stops a forced run still waiting for its network (its bytes restored).
* Byte checks (110 in all with these; the summary line now ends `..., scene fields on|OFF, conditions on|OFF, int fact
  on|OFF, force on|OFF`): `conditions` the graph / leaf / list collectors (and the condition vtables' `+0x68` slots that name
  them), the Scene's condition copies at construction, the listener registration and notify `0x1424062E0`, the relation
  `0x14240F870`, the spawn predicate `0x14240F7E0` (its RIP to the scene array), OwnedByParent, the stream state, the force
  facts' read, UpdateActivation's children loop and the two fact notifies (the fact vtables' `+0x98`); `int fact` the int
  get `0x141AFC710` / set `0x141AFCE50`; `force` UpdateActivation `0x14241C790` and its started / enabled / forced test, the
  stream gate `0x14240F8C0` (its RIP), the constructor's cache init, the listener register, the force-fact read
  `0x14241C6F0` and SetForcedActivation (its jump to UpdateActivation). A miss turns only its feature off (the probe without
  `conditions`, an int `story_fact 1` without `int fact`, `story_cut 7` without `force`). Scene Start is never called (critic
  C18).

**Containment and resync keys (GitHub issue #2 r5, stage 3).** Rules and runs: coop-session.md "Containment and resync".
`cut_resync` (default 1, both roles), `cut_resync_lock_s` (300..900, default 300: the guest's resync window cap),
`cut_resync_stuck_s` (0..300, default 15; 0 logs the stuck copy only). Test keys, honoured in hidden runs only
(`automation::Enabled()`; the testenv ini allow-lists take them): `cut_resync_all=1` (the guest asks for a resync after every
followed cutscene) and `cut_skip_relay_test=1` (the host's skip of a linked cutscene is not sent to the guest). The
`[config] cut_pull=...` line ends with all five. The launcher writes none of them.

**The fact mirror keys (GitHub issue #2 r5, stage 4).** Rules and runs: coop-session.md "The fact mirror". `cut_mirror` (0
off, 1 log only: the guest logs `would set`, 2 apply; default 2), `cut_mirror_hz` (1..10, default 4), `cut_mirror_flags`
(default 1: the F class, earlier demos' flags), `cut_mirror_int` (default 1: `ldf_story_progression_int`),
`cut_mirror_success` (default 0: success facts never while their mission may be in progress here). They need host_save=1
and cutscene_sync=1, and on the guest cut_follow=1 (r5 review). The testenv ini allow-lists take all five, and the `[config] cut_pull=...` line ends with them. Stage 4
grew the allow-list to 158 facts (a row's own `AlreadyPlaying` is listed now), so `story_fact` indices moved:
`ldfp_00060_Cs02S01300_end` is #38 (it was #33) and `ldfp_00820_progress` is #136 (it was #131).

**The Scene override key (GitHub issue #2 r5, stage 5).** Rules and runs: coop-session.md "The Scene override". `cut_force`
(default 1): the guest forces a planned row's condition-false Scene active in her world (route R2, stage 1's `story_cut 7`
core through `storyjump::ForceFollowRow`) when the fact mirror will not move it, the row is force_safe and the resync is on;
the resync then replaces her world. It needs cut_follow, `cut_active_gate=1` and `cut_resync=1`; both roles send CAPS3
`kCap3Force` (4) with it. `story_cut 7` now refuses while the follow's override is held (and the follow waits while a
`story_cut 7` override is held). The testenv ini allow-lists take it, and the `[config] cut_pull=...` line ends with it.

**The area-arrival key (GitHub issue #2 r5, stage 6).** Rules and runs: coop-session.md "Area-arrival cuts".
`cut_follow_area_s` (default 60, 0..180, 0 off): the guest keeps a host CUTPLAN that waits for her area open that long
while his cut still runs, and asks the host for facts again when her scene array grows. `cut_follow_area_early` (default
0 since the r5 review; needs `cut_follow_area_s` > 0): her section follow into 500 / 510 / 520 / 600 or back to her origin
area starts at the host's area-change begin. The followed cut's link window becomes 30 s plus the key.
Test op `scene 11 <s>` (hidden runs only) holds her area follow for s seconds (`scene 11 0` releases it). The testenv
ini allow-lists take both keys; the `[config] cut_pull=...` line has `cut_follow_area_s` and ends with
`cut_follow_area_early`. The r5 review fixes (coop-session.md "Review fixes") add no other key.

**The script-set rows keys (GitHub issue #2 r5, stage 7).** Rules and runs: coop-session.md "Script-set rows, guest first".
`cut_arm_script` (default 1): the guest's cut relay also holds her own set of the four script-set rows (59 cs02_s01910,
102 cs06_s00200, 109 cs06_s00500, 180 cs10_s00360), for `cut_relay_script_s` (default 20, 5..60) only; a hold she was
released to play alone then runs alone (its chain is not held again). The host's pull for such a CUTASK gives up 5 s before
her hold ends. Lab op `story_cut 1 <row> 2` (the guest of a hidden run only, lab tier): the play fact set as her mission does
(not marked as the mod's set), so her cut relay sees it. The testenv ini allow-lists take both keys, and the
`[config] cut_pull=...` line ends with them.

**The mission beats key (GitHub issue #2 extra D4).** Rules and runs: coop-session.md "Mission beats both ways".
`cut_pull_beats` (default 1, both roles): the kind 1 pull takes a cs5x-cs7x mission beat's root like a main story cut's
(0: round 48's refusal, `a mission beat (cs5x-cs7x): the host's plan follows it, never a pull (cut_pull_beats=0)`; the
host's CUTASK pull for her held rows 40-49 is not affected, as in v1.0.3). `cut_arm_beats` (default 0, the guest; the D1-D4
review split it off): with `cut_pull_beats=1` and `cut_arm_script=1` her cut relay also holds her own set of the cs50 NXT
beats 189-194 for `cut_relay_script_s` (no run yet). The testenv ini allow-lists take both (and `cut_relay`, as a
launcherini test switch, for its run); the `[config] cut_pull=...` line has `cut_pull_beats` and ends with `cut_arm_beats`.
No new dev op.

**The order mirror key (GitHub issue #2 extra D2).** Rules and runs: coop-session.md "The host's order start mirrored".
`story_guest_order_mirror` (default 2; the guest of a host-held save with the guest lock on): 0 off, 1 log only, 2 her game
starts the host's in-progress main order (his ORD1) in her world through the game's own order start, and deletes her world's
new copy of its cargo (strip_order_cargo=1; Order 3 only, and only while her world is clean right then: the D1-D4 review), 3 also lets her own game's non-terminal start of such an order through the lock.
The testenv ini allow-lists take it (and `story_follow_quicksave`, as a launcherini test switch, for its run); the `[config]
story_follow=...` line ends with it. No new dev op: `story 0` / `story_order 0 N` read her copy.

**The private room together key (GitHub issue #2 extra D1), removed.** `cut_room_together`, `cut_room_return`, `cut_room_exit`
and the dev op `dev_room` (debug action "Dev room") were removed for GitHub issue #27 (coop-session.md "Fewer teleports
(issue #27)"); the testenv ini allow-lists refuse the three keys now. The record of its routes: coop-session.md "Private
room together (D1), removed".

**Fewer teleports (GitHub issue #27).** New keys `cut_short_s` (default 15), `move_room_guard` (1), `story_follow_near_m` (30),
`move_fade` (1); `cut_pull_max_m` defaults to 120. The testenv ini allow-lists take all four; the `[config] cut_pull=...` line
ends with them. New debug action "Move fade" (`move_fade`, tab tools): 0 the status line (the key, the 23 byte checks, the
game's fade state), 1 (hidden runs or dev tools) a test cover now: the game's own FadeOutScreen (Black, Immediately), then
FadeInScreen (Black, Middle) 0.7 s later, its states logged (`[move] fade: test cover: the state ...`).

**The flashback movies key (GitHub issue #2 extra D3).** Rules and runs: coop-session.md "Flashback movies together (D3)".
`cut_movie_follow` (default 1 since run `20261208-191626-two-games-flashback-follow`; both roles of a host_save=1 session):
the host's private-room flashbacks play in the guest's own private room, and after the movie her room's own exit lifts her
out with him (a vanilla flashback is part of leaving the room; the game's exit, not the mod's). New dev op `dev_flashback` (debug action "Dev flashback", dev tools on a sandboxed save;
`DecideNow(Tool::world)` and the real-save refusal): `dev_flashback -1` (or 0) logs the status (the byte checks, the game
state, the flashback network's instances, the three facts, the GameMovie resource); `dev_flashback <1..25> <cliff 0|1>` sets
the three facts in this game's world for that table row (only in the private room, no movie playing, the network
registered, and not within 45 s of a private-room movie's end here: a second one set then crashed both games, run
20261208-111900) and starts the watch (`[cut] flashback follow: +N s ...` lines). The set gate refuses it first while Sam's
SequenceComponent is bound (+0x50 set, +0x78 0: the crash's own predicate) or this room's exit runs
(`ldf_common_play_exit_privateroom`, `ldf_common_term_exitprivateroom`): `dev_flashback refused: her Sam is bound to a
sequence ...`. `dev_flashback <row> <cliff> 1` takes the room's EXIT path instead (the EnumFact entry,
`ldfn_is_enabled_specified_flashback` 1, `ldf_common_play_exit_privateroom` 1: the host's real leaving flashback through the
change-clothes network); it is refused while that network is not registered, which is the case in the idle room (run
20261208-190514), so it has never played. The status adds a line `status: the room's exit: ...` (Sam's SequenceComponent,
the two exit facts, the two networks, the gate), and for 40 s after any room movie `after the movie +N s: ...` lines show the
room's exit tail. The testenv ini allow-lists take the key; the
`[config] cut_pull=...` line ends with it.

### The page (Dev tools tab, Story section)

World: **Save here** (with "A saved point keeps whatever the tools changed: jump, then save."), the area list, **Jump to
area**, **Return**, **Log area**. Orders: Order No., **Log order**, **Go to start**, **Start order**; lab: **Complete
running**, **Fail order**; Episode and **Set episode**. Cutscenes: **Census**, the demo-scene list (`[loaded]` from the newest
census, "Loaded only"), **Play cutscene**, **Stop**, **Restore Sam**, **Log row**, and **Pause** / **Close pause** / **Skip**
(`scene 2/3/4`). Movies: the list and **Play movie** (it plays once the menu is closed). Death and retry: **Fall death**
(`dev_status 3 40`), **Voidout** (`bt_probe 35`), **Retry** (`coop_session 7`), each with its own gate.

### Probe scenarios (solo, `-SeedSaves story-pack`, `# select: probe`)

| Scenario | What it settles |
|---|---|
| `story-cut-census` | story points 10..13, `story_cut 0` at each with `scene 1 1` on: which demo scenes a world holds (read only) |
| `story-area-jump` | story point 14, `story_area 500` and `-1` back |
| `story-area-jump-600`, `story-area-jump-510-520` | the Beach; WW2 then Vietnam then back (a chain returns to its first origin) |
| `story-save-point` | story point 13, `story_save 1`: the slot it lands in, the slot list after |
| `story-order-start` | story point 12, Order 4: log, start, then (lab) complete (before round 37 this acted on 25500, see G29) |
| `story-order-pick` | round 37 G29: points 11 / 10 / 13, `story_order 0 N` reports the in-progress id `story 0` lists (Order 2 id 20, 1 id 10, 5 id 60, 6 id 65); point 12, Order 4 is id 50, not 25500, then its start and `gear 0` (R3 on the right record) |
| `probe-body-bag` | round 37 G26: point 11, Orders 2 and 3 (`story_order 0`), `dev_places` (area 100), `gear 0`, the world-cargo census, `story_cut 0` and the cs01 rows' scene origins; then (lab) Order 2 completed and Order 3 started and the same reads: can a hidden run make the body-bag seed? No: no body bag appears (run `20261203-233152-probe-body-bag`; docs/playthrough-plan.md "Seeds to capture") |
| `story-seed-bodybag` | round 37 G26, after the seed is captured by hand (entry 05, `manualsave15`): it loads as Episode 1 with Order 3 (id 30) running, Sam's carrier holds a piece, the census shows a held order piece; `gear 0` logs the bag's case, model and attribute. Not run yet (no seed) |
| `story-order-linear` | story point 13, `story_order 1 39`: does the order's graph change the area? |
| `boss-probe-higgs-order-id` | story point 14, `story_order_id 0 / 5 / 1 20615`: does the post-game Higgs mission start by its id, and is a DSHiggsGameActor there after it (the census at 5 / 15 / 30 s)? |
| `boss-probe-higgs-rematch` | round 35 rematch, route 1: story point 14, `story_area 600 b01`, then `story_order_id 1 20615` in area 600 and `story_scene 1 20615` (ActivateMissionLargeScene): does BossBattle hold, does the mission's large scene run, and is a DSHiggsGameActor there (the census at 5 / 15 / 30 s, tags 151-153; tag 154 at the fight scene's origin)? |
| `boss-puppet-probe-higgs` | round 35 puppet Higgs, probe 1: the rematch's route, then `boss_puppet 0` (his model against Sam's 77-joint BE39C83F skeleton, the ground under him), the attack probe, `enemy_attack` / `enemy_ctx 0x58`, body 12 by Sam and 40 s of the fight with `boss_probe_zero_amount=1`: does body 12's pose map onto him by index, what are his rounds (U1s), does he melee (U1m)? |
| `story-cut-play` | story point 13, `story_cut 4 16`: the scene not streamed and its distance from Sam (out of range: `story_cut 1` would be refused), `story_cut 5 16`, the network spawned in its wait loop, `story_cut 1 16` (its play fact), the wait loop left and the fact back, the skip (scene 2 / 4), the end line, `story_cut 3` |
| `story-cut-force` | issue #2 r5 stage 1 (R2): story point 13, `story_cut 6` / `5` / `7` on row 44 cs56_s50120 and row 40 cs50_s01010 (forced, played, caches and forced state restored), row 17 refused by the gate (`story_cut 6`), row 62 read only (run `20261208-003446-story-cut-force`) |
| `two-games-cutscene-follow-inactive` | issue #2 r5 stage 2 (`cut_active_gate`): point 13, the host plays row 40 at its place (`story_cut 5 40`, `story_fact 1 38 1`, `story_cut 1 40`); the guest at the spawn, her row 40 Scene inactive: held with `activated 0`, no teleport (run `20261208-010301-two-games-cutscene-follow-inactive`) |
| `two-games-cutscene-follow-active` | issue #2 r5 stage 2 (critic C7): as above, but the guest sets her fact #38 first (lab tier): her row 40 Scene activated, mission 75 not in progress: teleported, started by the play fact, linked (run `20261208-011424-two-games-cutscene-follow-active`) |
| `two-games-cutscene-resync` | issue #2 r5 stage 3 (`cut_resync`, test key `cut_resync_all=1`): point 13, row 16 played by the host (`story_cut 1 16 1`), followed and linked, his skip; her copy contained from its start, RESYNC reason 6 at its end, the host armed (`SectionArm` cut resync) and his own autosave offered, her resync window over at that load, story follow verified (run `20261208-015736-two-games-cutscene-resync`) |
| `two-games-cutscene-stuck` | issue #2 r5 stage 3 (`cut_resync_stuck_s`, test key `cut_skip_relay_test=1`): as above, but the host's skip is not sent: her copy still runs 15 s past his end, the stuck-copy escape skips it here, RESYNC reason 5, the host's autosave loaded, verified (run `20261208-015950-two-games-cutscene-stuck`) |
| `two-games-cutscene-mirror` | issue #2 r5 stage 4 (`cut_mirror=2`): point 13, the host sets row 40's gate fact (`story_fact 1 38 1`); the mirror sets it in the guest's world (`applied ldfp_00060_Cs02S01300_end 0 -> 1`, her three copies `activated 1`) before his CUTPLAN; teleported, started, linked, his skip, resync reason 3, verified (run `20261208-025751-two-games-cutscene-mirror`) |
| `two-games-cutscene-mirror-missed` | issue #2 r5 stage 4: point 15, the host plays cs00_s00200 alone (guest `cut_rows=0`, `cut_pull=0`); its `AlreadyPlaying` is deferred while his cut of row 1 runs and set in her world 2.2 s after; her row 1 Scene deactivates and her own walk into the shelter starts no cutscene (run `20261208-030936-two-games-cutscene-mirror-missed`) |
| `two-games-cutscene-force-follow` | issue #2 r5 stage 5 (`cut_mirror=0`, `cut_force=1`): point 13, the host sets row 40's gate fact in his world only and plays it; her Scene stays condition-false, so her follow teleports, forces it active (`cut force follow cs50_s01010 (row 40): ... activated 0 -> 1`), starts the same network, links, takes his skip, asks RESYNC reason 2; the override ends after both chains (+0x330 back) and the load forgets its caches; away and back, no replay; her probe of row 17 refuses it (parent private room) (run `20261208-035444-two-games-cutscene-force-follow`) |
| `two-games-cutscene-force-area` | issue #2 r5 stage 6 (`cut_follow_area_s=60`): point 13, the host goes to Central (200) and the guest follows; her follow is held (`scene 11 120`); the host goes back to area 100 and plays row 40 (`story_fact 1 38 1`, `story_cut 1 40`); her plan waits for her area; the hold is released, she follows back, `this game is in his area ... his cut still runs`, her copy starts and links; his skip ends it |
| `story-cut-census-14` | issue #2 r5 stage 6 (solo, story point 14): `story_cut 0`, then `story_cut 6` for every area-200 row: which rows are activated, force ok or refused at point 14 |
| `two-games-cutscene-relay-script` | issue #2 r5 stage 7 (`cut_arm_script=1`): point 13, row 59 cs02_s01910; the guest at its scene origin sets its play fact as her mission does (`story_cut 1 59 2`): held up to 20 s, CUTASK, the host pulled to her; his `story_cut 1 59 1` there sends his CUTPLAN; her held set made at it; both linked (chain to cs67_s00100); his skip ends hers |
| `two-games-cutscene-relay-script-alone` | issue #2 r5 stage 7: the same hold, but the host fires nothing: his pull goes back after 5 s, her set is made after `cut_relay_script_s` (20 s) and she plays row 59 alone; its chain's set is not held again (the alone-run gate) |
| `two-games-cutscene-pull-beat` | issue #2 extra D4 (`cut_pull_beats=1`, `@guest ini cut_relay=0`): point 13, row 40 cs50_s01010 (a mission beat); the host sets its gate fact #38 (the mirror takes it to her) and stands at its scene origin, she 15 m east; her `story_cut 1 40 2` begins her copy; the host's kind 1 pull by its root puts him at her place; his `story_cut 1 40` there begins his; linked on both; his skip ends hers |
| `two-games-order-mirror` | issue #2 extra D2 (`@guest ini story_guest_order_mirror=3`, `ini story_follow_quicksave=0`): point 11; the host completes Order 2 by request and starts Order 3 (id 30); her game starts it in her world (`start requested here`, `started here: attempt 4`), deletes her copy of its body bag (`no duplicate` at +15 s), refuses her lab complete of it; then his own save is offered and she verifies Order 3 (run `20261208-084511-two-games-order-mirror`) |
| `flashback-lab` | issue #2 extra D3 P1 + the set gate (solo, story points 13 and 12): `dev_flashback -1` in the field (network not registered) and in the room (the gate open, Sam free); `dev_flashback 6 0 1` refused (no change-clothes network in the idle room); `dev_flashback 2 0` plays to its end, the exit tail binds Sam, a second `dev_flashback` is refused by the gate, the room's own lift takes him out (runs `20261208-102717`, `20261208-190903-flashback-lab`) |
| `two-games-flashback-follow` | issue #2 extra D3 P2 (story point 12, launcherini, the default `cut_movie_follow=1`, no ini override): the host's `dev_flashback 6 0` sends MOVIE, the guest plays it in her own room, linked; his pause and skip relayed; his second `dev_flashback` right after is refused (the set gate, or the 45 s window); both games leave their rooms by their own lift (runs `20261208-103230` / `20261208-104318` / `20261208-112746` / `20261208-191626-two-games-flashback-follow`) |
| `story-cut-force-14` | issue #2 r5 stage 8 (solo, story point 14): `story_cut 4` / `6` of the since-4 rows; row 24 cs03_s00150 forced (`story_cut 5` / `7`): stage 0's Scene GUID spawns the row's network, its play fact is taken, but no cutscene begins post-game (mission 140's script); 64 / 110 / 126 refused (run `20261208-061101-story-cut-force-14`) |
| `story-cut-x2-probe` | issue #2 r5 stage 8 (solo, story point 13, read only but the goto): the X2 row 195 cs76_s02450 at its Scene's origin: the Scene spawns, no network comes (its Scene script spawns it at Order 6's delivery), so no idle start (run `20261208-061304-story-cut-x2-probe`) |
| `two-games-cut-conditions-probe` | issue #2 r5 stage 1 (R1; two games, launcher inis, `-GuestSeed profile-only`): both probe rows 16, 17, 18, 40, 59, 62 and list the allow-list; the guest's `story_fact 1 38 1` (#33 before stage 4's list) and her row 40 Scene re-evaluated by the game (run `20261208-001502-two-games-cut-conditions-probe`) |

The order complete is in `story-order-start` and `probe-body-bag` only: never in a non-probe scenario.

### Gaps

* A forced complete skips the order's graph tail (no end cutscene, no next order, no episode change); the next autosave keeps
  the half-set story. Sandboxed saves only, and the lab tier; the way back is `story_load`.
* An order left at attempt 2 (start queued, the graph never set 4) cannot be completed: `story_load`.
* An area jump into a linear world (WW1, WW2, Vietnam, the Beach) has no mission there: `story_area -1` or `story_load`.
  In a host-held save session it is a section start all the same (real-partner-body.md section 46; `two-games-section-follow`,
  `two-games-section-follow-beach`; an open region: `two-games-region-follow`). An area jump to an open region (0 / 100 /
  200 / 400) has no arrival point: the game's own spawn, or (the guest's follow) the host's position.
* `story_cut` plays only scenes loaded and activated in this world; a scene's prerequisites (its mission state) are not set, and
  a network that has already played is refused. Only the play fact is set: rows 2, 3, 32 and 38 also need a fact to be false
  first, row 17 needs `ldfp_00060_bb_addiction` (else it plays another cutscene), and the inner wait loops of rows 9, 24 and
  28 wait on facts the mission sets. The play may write mission facts of its own (the network's graph nodes): sandboxed saves only.
* The movie: its play request hung the game (run 20261128-121454), so `story_movie` is off unless `story_movie=1`.
* The area log has no ground distance (no ground probe API here); the complete's "menu open" is `PlacementGate` 1 or 2.
