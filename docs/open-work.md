# Open work after v1.0.6

What v1.0.6 shipped unfinished or unproven, by area, so the next round can pick it up. Each item says why it is open.
The research notes and run ids behind them are in the session notes; the run directories are under `build-testenv/runs/`.

## GitHub #32: the host's "connecting" icon stays on (open, diagnosis only)

- **What the icon is.** It is the HUD's save/load icon of type NETWORK_CONNECTING (EDSUISaveLoadIconType 2), confirmed in Ghidra and in game.
  - It shows while bit 2 of the SaveLoadIconHUD mask (`[0x147C00128]+0xC8`, mask at `+0x20`) is set.
  - Its only writer is `0x1430AC3E0`, called every frame by the HUD manager update `0x14300F640`. It sets the bit while either:
    - a DSNetLoginManager login attempt runs (`[0x147C16740]+0x309`, not on HUD page 0x15), or
    - the online-inventory counter `**([0x147C0AFF8]+0x58)` is above 0 and one of the construction manager's facility slots (`+0x56A6A0`, 11 x 0x18) is set (`0x142C52FE0`).
- **What v1.0.6 ships.**
  - The read-only probe `net_probe=1` logs `[gate] net: ... icon ON / still ON` with which of the two inputs holds it.
  - A safety fix: the thread-local ScopeMirroring flag can no longer leak through an `__except`.
  - `gate_host_vanilla` is built but stays 0, because no run drives a structure call inside a mod scope on the host.
- **Not fixed.** The structure-call drops cannot hold the icon on (see docs/world-sync.md), so the cause is one of the two inputs above. Hidden runs cannot reproduce it:
  - they cannot walk out of a real safe house, and
  - the shared test account takes the host offline.
- **Next step.** Get a host log from the reporter with the `[gate] net:` lines around the moment the icon sticks. Then target the input it names: a facility slot left set after a safe house, or a login retry that never ends.
- **Also open.**
  - The generic-send backstop still only logs and drops; it does not give the task the game's own failure path.
  - HUD page 0x15 is not identified.

## GitHub #27 follow-ups (teleports)

- A pending move dropped by the room guard as someone leaves a private room is covered by unit tests only. A hidden run cannot leave a room.
- The fast-travel follow is dropped on HER room edges only.
  - If the host fast-travels and then sits in his own private room, her follow waits and fires once he has been out for 10 s, within the 90 s window.
  - Decide whether that should become the hold-F offer instead.
- The guest's own death or Game Over teleport is dropped, not held, when the guard refuses it (for example the host is in his room). Consider holding it with a cap.
- The host's story-cutscene plan (CUTPLAN) still teleports the guest across the map for long story cutscenes.
  - This is by design for 1:1 story sync.
  - `cut_follow_max_m` is built, default 0 = no limit. Set it if players find long cutscene pulls unwanted.
- Not rerun after the change:
  - the far-pull scenarios (now set `cut_pull_max_m=0`): pull-kind1, pull-beat, relay-kind1, relay-script, relay-script-alone
  - the prologue pull scenarios, which rely on the 105 m pull being under the 120 m limit: pull-guest-first, follow-prologue, fragile, fragile-host, follow-rows3
  - two-games-guest-gameover
- The fade was run over the story follow and the plan teleport only, not over the fast travel follow, faint regroup or section arrival. The game's FadeOutScreen leaves some HUD lines visible over the black (game behaviour).
- BB flashbacks: with the private-room teleport removed (as asked in #27), the guest sees the host's flashback only if she is already in her own private room.
  - Bringing her in would need Route L: a follow-load of the host's in-room save, just for a flashback.
  - The host's real leaving flashback (the room's exit prompt) was never run; only the lab play path was.

## GitHub #28 follow-ups (skeleton and accessories)

- Fixed for the self view on foot (`exo_track=15`).
- Not measured: vehicles, being carried or seated, cutscenes, the cargo-menu figure, and frame rates other than 60.
- Partner accessories still show rare 3-6 cm frames from extrapolation.
- Per-body skeleton fit rows for non-Sam bodies are not done.

## GitHub #29 follow-ups (cosmetics)

- Proven in game: glasses colours and the glasses worn flag across a load and a teleport.
- Not proven in game:
  - a hat being put on (the test save has none)
  - the real locker close in the private room
  - the respawn, flashback and Game Over reload restores
  - a late join reading `guest_cosmetics.txt`
  - a Sam guest
  - a real two-PC session
- A guest with no remembered file keeps her first world's look (the host's) until she changes it.

## GitHub #30 follow-ups (guest melee)

- Fixed by keeping enemy mirrors 0.6 m out of her body (`enemy_mirror_separate=1`), only for standing, conscious mirrors.
- Not watched by a person in a real fist fight.
- Not tested:
  - MULE melee on her at very close range
  - Higgs or BTs
  - V3 trucks
  - camps other than Lake Knot City

## GitHub #31 follow-ups (thrown cargo)

- Her own copy follows the host's piece (`cargo_follow=1`). Proven with the dev drop and dev pick-up, on the complete-100 seed.
- Not tested:
  - a real throw
  - her pad pick-up
  - his piece rolling on
  - his second pick-up
  - a world reload or link drop during a follow
- Origins are learned only from pieces first seen on the ground, never from a piece he carried in and dropped (review fix, unit-tested).
- The host still sees the guest's moved pieces as props, by design.

## Private room together (GitHub #2, dropped)

- Dropped at the user's request in #27. The code was removed in v1.0.6.
- Route L (a follow-load of the host's in-room save) is the known working way in, if it is ever wanted again.

## Friendly fire

- Proven in runs: punches and bullets.
- Not run with real input:
  - tackles, kicks, swung or thrown cargo, and grenade blasts (all use the same relay)
  - EX, electric and hematic grenades
  - a death by friendly fire
- With the rule on, the shots replay even with "Show my partner's gunfire" off; only a game without enemy sync (no shot hooks) cannot be shot (logged).
- The launcher box was never clicked in a hidden run; the ini line it writes is what the runs use.

## All characters

- Head cover proven in game on the porter (id 2) only. The cover rows for the other helmets and hoods come from tour frames.
- Ids 1-16 have no cover review: the Bridges guard (13), the porter without a suit (6), Die-Hardman (4) and Higgs (12) may need cover rows.
- Head-item offsets are tuned only for Fragile. Every other own-skeleton body keeps the generic head lift; the grouped tuning runs were not done.
- None of the 64 new bodies has been seen as the partner over the link in a two-game run.
- Id 68 (security_v02b) still needs one frame.

## Carrier riding (partial, off)

- `carrier_ride` stays 0. No hidden run got Sam onto a carrier: the game's ride prompt never appeared beside a dev-placed or mirrored carrier.
- Next: a Local Test with a carrier deployed from the cargo menu, in both directions. Then check:
  - the SEAT message
  - the partner body on the seat
  - the detach after a ride
  - the slide after a let-go on a slope
- Then flip the default.

## Not started

- Three players (presence first) and friendly visits ("friendly invasions"). The research is done; the build is batch B.
