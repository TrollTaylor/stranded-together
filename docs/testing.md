# Testing milestone 1

Every step writes `<game>\stranded_together\stranded_together.log`. Read it after each
run; each install step logs one line saying whether it worked and why not.

## 0. Offline checks (no game)

```bash
ctest --test-dir build -C Release --output-on-failure
```

- `st_net_tests`: pose codec, rotation round-trips, DST1 join codes (incl. typo detection),
  a full link v2 handshake + pose exchange between two in-process sessions, and a
  wrong-secret session that must never connect.
- `st_vehicle_wire_tests`: the real shared vehicles' pure part (SVM1 on link channel 3,
  [real-partner-body.md](real-partner-body.md) section 23): every message's round trip and decoder rejection, the
  snapshot's chunking and reassembly (out of order, duplicates, a newer snapshot), the spawn request flags against
  0x142F830A0's own formula for every bit pattern, the guest's gate, the binding rules (GUID, same id within 5 m,
  re-place / remove + mirror, riders, mappings) and the host's removal guard, eviction refusal and rate limit. Stage 2
  (section 23.11 - 23.21): the STD1 drive / park frames and the VOWN messages (every round trip and rejection, the 48
  input bytes' rules), the ownership rules (claim, the host wins ties, release at rest, silence, epochs), the rest
  detector, the correction bands and the clamped nudge, the teleport clearance footprints and the rotation helpers.
- `st_save_xfer_tests`: the host-held save's transfer (STX1, [coop-session.md](coop-session.md)): SHA-256 known
  answers, every decoder rejection, the sender and receiver against each other (resume, supersede, SHA mismatch
  retries, version refusal, disk and parse errors), checkpoint.dat validation, the guest's allowed paths, the link's
  burst cap, the read-only reader / sandbox writer / part store on temporary folders (never a real save), and the game
  side's decision rules (`coop_rules.hpp`: the -2 follow-up rule, the host's phase, late join, a stale offer on
  reconnect, the guest's slot alternation).
- `st_fakepeer_selftest_1`, `_3`, `_7`: the `link.cpp` the game DLL uses, as a host, against one, three and seven fake guests over
  UDP on 127.0.0.1: each takes a small save over the real transfer, gets its own character and name, and hears all the others; a
  script's spend and structure reach the host; the Fun state arrives; one hides, leaves and comes back.
- `st_fakepeer_tests`: the fakes' options, ways, actions and Fun state frame (read back by the game's own reader).

## 1. Solo in-game test (echo)

```powershell
.\tools\deploy.ps1 -Session echo
```

Start DS from Steam, load a save, walk around.

Expected log lines, in order:

```
[mod] Stranded Together 0.1.0+xxxxxxx loaded into ds.exe
[config] role=echo ...
[game] GetLocalDSPlayerEntity         at ds.exe+0x2757A30 (known rva)      <- x7, all found
[mod] frame pump hooked
[sync] first tick on thread N
[sync] local player entity 0000000000000000 -> 00000xxxxxxx               <- after the save loads
[partner] echo resource ...: <type> -> builds <EntityType>; N components: ...  -> OK
[partner] spawned ...: <type> flags=... (visible=1 hidden=0 asleep=0) model=... ; N components: ...
[sync] partner spawned from the echo resource: entity=... at (x, y, z) flags now 0x... (set visible ok, wake ok)
[sync]   Sam flags 0x... -> 0x...                                          <- must NOT say "Sam was put to sleep"
[sync] partner +1s: flags=0x... at (...) target (...)                      <- partner position vs where we put it
[sync] tick rate: 60.0 Hz over 10 s                                        <- confirms the hook is per-frame
```

What to look for, and what each failure means:

| Observation | Meaning / next step |
|---|---|
| `[game] ... NOT FOUND` | Different ds.exe build; signatures need updating (`tools/re/mksigs.py`). |
| no `first tick` | The RunCallbacks wrapper is not called per frame in this build; pick another hook. |
| `tick rate` far from the frame rate | Wrapper not per-frame (e.g. 1–10 Hz); movement will look choppy. |
| `[partner] ... -> REFUSED: ...` | The echo resource failed a safety check (player/AI parts); nothing is spawned. Send the log. |
| `echo config not loaded yet` forever | The echo data is not loaded in this area/mode; send the log. |
| `not spawning: the game's echo teardown condition is set` | Expected briefly; if it never clears, that condition is misread. Send the log. |
| `partner spawn FAULTED inside CreateEntity` | CreateEntity rejected the resource; spawning stops for this run. Send the log. |
| `trace ... awake=0` while you are walking | The sleep flag reading is wrong for this build; the partner will never spawn. Send the log. |
| `<-- Sam was put to sleep!` | The player-system trap fired despite the gate: quit, set `partner_activate=0`, retry and send both logs. |
| Spawned but invisible | Try `partner_activate=0` vs `1` and compare the `flags` in the log (bit 0x100 = asleep). |
| `partner +1s` position far from target, partner snaps back | The clone's DSPlayerMover overwrites our transform each frame; next step is driving the mover instead of the entity. |
| Partner copies your stick input / camera jumps / stamina drains twice | Its player components are live; expected risk of the clone approach (see docs/reverse-engineering.md). Report which. |
| `EXCEPTION in the per-frame sync` | Co-op disabled itself; the game keeps running. Send the log. |

## 2. One PC, full network path (UDP + fakepeer)

```powershell
.\tools\deploy.ps1 -Session udp-host
# start DS, load a save, then:
.\build\Release\st_fakepeer.exe --role guest --local 27556 --remote 27555
```

The fakepeer says when it is in your world and prints a line a second; in game the partner circles you
(3 m radius, 8 s per lap). Allow `st_fakepeer` and `ds.exe` through Windows Firewall
if asked (loopback normally needs nothing).

### Fake guests

One `st_fakepeer` plays up to seven guests of a host with `max_players` in his session.ini:

```powershell
.\build\Release\st_fakepeer.exe --remote 27555 --count 3 --path walk --radius 4
```

| option | |
|---|---|
| `--count N`, `--first N`, `--of N` | how many, and which numbers they have (the name, the character, the place on the ring) |
| `--name TEXT`, `--body sam,higgs,12` | names (default `Fake 1`..) and characters (keys or ids, body_table.cpp; default: seven different ones) |
| `--path orbit`, `stand`, `walk`, `follow` | round the host; still, looking at him; out and back; behind him on his own way |
| `--radius`, `--lap`, `--walk`, `--speed`, `--gap`, `--offset X,Y` | metres and seconds for those |
| `--joints off`, `--gear echo` | no animation (then no body); the host's own cargo and gear sent back |
| `--no-world`, `--load S` | no answer to the host's save; how long the "load" takes (2 s). The save is never written anywhere |
| `--fun walk`, `stand`, `brace`, `hang`, `--mass KG` | how hard it pulls on the rope while the host's Fun rule has a mode on |
| `--script "2 hello; 5@1 build 11 3 0"` | actions, so many seconds after it came into the world; `@1` for fake 1 alone |
| `--control FILE` | actions while it runs: every new line of the file |
| `--host-ini FILE` | the port and the secret from a host's session.ini |

`st_fakepeer --help` lists the actions (hello, build, spend, hit, hide, leave, vanish, join, body, name, path, fun, bonk, pain, raw).
What the host does with a further guest's build, spend or hit depends on players_rules.hpp: a part that is off refuses it.
In hidden runs: [hidden-testing.md](hidden-testing.md) "Fake guests".

## 3. Two PCs over Steam

The full two-PC test script, with pass criteria and how to send the logs: [friend-test.md](friend-test.md).

Both players: put `StrandedTogether.exe` and `winhttp.dll` in the DS folder (next to
`ds.exe`). Host: open the launcher → Host → send the copied `DST1-…@…` code. Guest:
Join → paste → Play. Both games start through Steam. The launcher's In game page shows
the link state (`connected`, `relay`/`direct`, RTT) from `link-status.json`.

The two builds must match: the handshake compares build ids and refuses a mismatch.

## Uninstall

```powershell
.\tools\deploy.ps1 -Uninstall
```
