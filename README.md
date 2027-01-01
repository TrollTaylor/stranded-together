<p align="center">
  <img src="docs/readme/logo.png" alt="Stranded Together" width="420">
</p>

<p align="center">
  <b>Online co-op and split screen for DEATH STRANDING DIRECTOR'S CUT</b><br>
  Windows · Steam · <a href="https://github.com/TrollTaylor/stranded-together/releases">Download</a><br>
  Playing DEATH STRANDING 2: ON THE BEACH? <a href="https://github.com/TrollTaylor/stranded-together-2">Stranded Together 2</a> is the mod for it
</p>
<p align="center">
  <img href="https://discord.gg/BSqjfUMKVg" src="https://cdn.simpleicons.org/discord" alt="Discord" width="32" height="32" />
  <a href="https://discord.gg/BSqjfUMKVg">Join the Discord Server</a> 
</p>
<p align="center">
  <img src="docs/images/readme-two-players.png" alt="Sam (the host) and Fragile (the guest) side by side at a river under snowy mountains" width="800">
</p>

Stranded Together lets you play DEATH STRANDING DIRECTOR'S CUT together over Steam, or two of you on one PC. One player
**hosts**: they play their own save, exactly as in single player. The other **joins** and plays in the host's world: the
same story, the same roads, the same cargo and the same enemies. Two players is the default; more can join
([More than two players](#more-than-two-players)). Each player picks a character (by default the host is Sam and the guest
is Fragile in her porter suit; both may pick the same one), and cutscenes always show Sam on every screen. The host's game
saves the progress; the guest's own saves are never opened or changed.

New in 1.5: a rope that ties you to your friends and other [Fun modes](#fun-modes), [Split screen](#split-screen) on one PC,
and more than two players.

A fan project built on the launcher and network stack of
[Diamond Dogs Together](https://github.com/TrollTaylor/diamond-dogs-together) (MGSV co-op). Not affiliated with Kojima
Productions, 505 Games or Sony Interactive Entertainment.

## Requirements

- DEATH STRANDING DIRECTOR'S CUT on **Steam** (not the Epic Games Store version), Windows 10 or 11.
- Steam running and logged in on every PC, each with its own account, and every guest a Steam friend of the host.
- The **same Stranded Together version** and the same game version on every PC (the launcher checks both).
- For split screen: one PC, one copy of the game and one Steam account, but a strong PC ([Split screen](#split-screen)).
- Windows, or SteamOS / Steam Deck through Proton 11.0 ([Steam Deck guide](docs/steam-deck.md)).
- No port forwarding: the connection goes through Steam.

## Install

1. Download `StrandedTogether-<version>.zip` from [Releases](https://github.com/TrollTaylor/stranded-together/releases).
2. In Steam, right-click DEATH STRANDING DIRECTOR'S CUT, **Manage → Browse local files**: the folder with `ds.exe`.
3. Extract **everything** from the zip into that folder: `StrandedTogether.exe`, `winhttp.dll` and the
   `stranded_together` folder.
4. Run **StrandedTogether.exe** (the launcher). SmartScreen may say "Windows protected your PC": **More info → Run
   anyway** (the launcher is not signed).

The launcher checks its folder, the game version and its own files, and updates itself when a new version is out
(**Update now** on the Play page). Starting the game from Steam on its own runs it **without** the mod: co-op is on only
when the launcher starts the game.

## Host and join

1. **Host:** **Play → Host → Host game**. The game starts and a join code is copied to your clipboard. Send it to your
   partner (it works like a password: do not post it in public). Pick **Continue** or **Load** on your title screen as
   usual. Before each session the launcher backs up your saves.
2. **Join:** **Play → Join**, paste the code, **Join game**. Your game waits on its title screen ("Waiting for <host> to
   start the game"), receives the host's save and puts you next to the host as your character. Steam's own **Join Game** on
   the host in your friends list fills the code in for you.
3. **On one PC:** **Play → Split screen**, pick a controller for each player, **Start split screen**.

Keep the launcher open while you play: its **In game** page shows the connection. The player who joins finds every step
in plain words in [FRIEND-GUIDE.txt](tools/launcher/FRIEND-GUIDE.txt) (also in the zip, under `stranded_together\`).

<p align="center">
  <img src="docs/images/readme-both-views.png" alt="The same moment on both PCs: the host's screen on the left, the guest's on the right" width="800"><br>
  <sub>The same moment on both PCs: the host's screen (left, "Guest" above Fragile) and the guest's (right, "Host" above Sam).</sub>
</p>

## Fun modes

Open **Fun** in the launcher and switch on what you like. Everything is off by default. The host decides, and everyone in the game
gets it. It works online and in split screen. Save your game before you try a new one.

- **REALLY STRANDED TOGETHER** (2 or 3 players): a real rope between you, bright orange. Run, and you pull your friend along.
  - Hold both triggers to stand firm.
  - If one of you falls over an edge, the rope holds. The other walks away from the edge to haul them up.
  - If you hang: let go of both triggers, then hold both for a second to be let down.
  - You choose the length (3 to 15 m), how strict the rope is, and whether a hard pull can make you stumble. A stumble can cost a
    little health.
  - Three players make a chain in the order you joined. With four or more the rope stays off.
  - The rope takes a break in menus, cutscenes, private rooms, vehicles and boss fights.
- **BONK**: your punch knocks a friend flat. The punch costs no health, but cargo can fall, and Lou will not like it.
- **OVERCAFFEINATED / MOLASSES**: the whole world runs faster or slower, from 60 to 140 %.
- **SHARED PAIN**: when one gets hurt, everyone does. A share never kills you.
- **MOON BOOTS**: you fall slowly, and landing no longer hurts. You do not jump higher.

## Split screen

Two players on one PC: **Play → Split screen**. Your friend needs no copy of the game and no Steam account.

- Side by side, top and bottom, or a monitor each.
- Pick a controller for each player. One of you can use keyboard and mouse.
- Each player can have their own sound output, for example two headsets.
- Player 1 plays the real save, and the launcher makes a backup first. Player 2 is a guest in that world and has no save.
- Cutscenes you are both in fill the whole screen. Afterwards both halves are back.
- The game runs twice, so it needs a strong PC: about 10 GB of free memory and 9 to 10 GB on the graphics card. A card with 8 GB
  is below that. The Low picture and 30 frames per second help.
- Turn Steam Input off for DEATH STRANDING, or one controller may move both players.
- Player 2 stuck? **Reconnect player 2** restarts that game, and it loads player 1's last save.

## More than two players

**Play → Host → Players**, up to 8. Everyone joins with the same code. Two is still the default. Five and more are experimental and
need a fast upload on the host's side: with 8 players the host's game sent about 8 Mbit/s. That was measured with two real games and
six simulated guests, never with that many real people.

| Everyone | Only the host and the first guest to join |
| --- | --- |
| The host's save and story, cutscenes, weather | Driving and riding in vehicles |
| Everything that is built (the host pays) | BTs and bosses |
| Enemies: every hit counts | Order cargo and deliveries |
| Seeing each other: body, name, outfit, and the backpack and cargo of the players nearest to you | Handing things over, friendly fire |
| Seeing the vehicles move, with their drivers | Hearing each other's character: voice and sounds |

Later guests meet BTs of their own. A package they pick up is only in their copy of the world, and that copy is gone when they
leave. MULEs only notice the host and the first guest.

## What is synced

This is what two players share. What a third player and later ones get: [More than two players](#more-than-two-players).

- **One world, one story:** the guest plays a copy of the host's save and follows the host's loads, story saves,
  flashbacks, the Beach and other area changes, and watches the story's cutscenes together with the host.
- **Each other's character:** Sam or Fragile, as each of you picked, with their real animation, gear, cargo, held tools and weapons, a name
  above the head; you cannot walk through each other. Gunfire, Odradek scans, footsteps and voice are heard and seen
  on both screens.
- **Vehicles:** every vehicle is one shared vehicle; ride along in your partner's passenger seat.
- **Structures:** postboxes, bridges, generators, ladders, ropes and ziplines either player builds appear in both
  worlds and stay in the host's save; both can pay materials into the same structure.
- **Cargo and orders:** the host's orders reach the guest, and she can carry his order cargo and deliver it at the order's
  terminal. To give each other something, put it down and let the other one pick it up.
- **Enemies and BTs:** MULE camps and terrorists are shared (the guest's hits count, a camp near her runs in her game);
  BT fields, hunts, voidouts and catchers show in both games; Cliff, Higgs and the catchers are linked between the two
  games (partly: see the limits).
- **The world around you:** the host's weather and time of day, fast travel together, your partner on the map, map
  pings and the "Hey" call.

Every feature in detail: [docs/features.md](docs/features.md) and [docs/coop-session.md](docs/coop-session.md).

## Known limits

- What the guest does is kept only when the host's game saves it. Her deliveries, items and porter grade are a copy
  that goes away at the host's next load.
- The guest's game never saves and cannot start a world by itself: it always waits for the host.
- Some things still run separately in each world: wildlife, pickups like crystals and memory chips, some mission
  scripts, and online features (other players' structures and signs).
- Boss fights are only partly shared: some are proven with test hits only, and the Titans and some scripted story
  moments still run in each world on their own.
- Steam achievements and stats on the guest's account may react to events in the host's world.
- Our own tests run two or three games on one PC ([docs/friend-test.md](docs/friend-test.md) lists what only a two-PC
  session can prove). Not tested yet: the Fun modes and more than two players between real PCs, more than three real
  players, and split screen with real controllers.
- The rope can pass through rocks and cargo. It was only tested at 6 m and Normal strength.
- With OptiScaler or another frame-generation mod installed, the in-game debug menu (F9) and the name tags stay off
  (drawing over its swapchain crashed the game on an Intel Arc B580); co-op itself is not affected.

## Logs for a bug report

After a session (or a crash), both players: quit the game, then **Tools → Collect logs** in the launcher. A
`stranded-together-logs-<host|guest>-<date>.zip` appears on your Desktop; send it to whoever asked for it. Join codes,
Steam IDs, IP addresses, e-mail addresses and your Windows user name are removed from every file first. If the launcher
does not start, `stranded_together\Collect-Logs.bat` makes the same zip. After a game crash the launcher offers Collect
logs by itself the next time it starts.

## Undo a session (host)

**Tools → Save backups** lists the backups the launcher made before each session. Pick the one from before the session,
**Restore...**, **Yes, restore**; your current saves are backed up first, so a restore can be undone too. Details:
[docs/coop-session.md](docs/coop-session.md#undo-a-session-round-49-m15-g133--m2-g23).

## Uninstall

Quit the game, close the launcher and double-click `stranded_together\Uninstall.bat`: it removes `StrandedTogether.exe`,
`winhttp.dll` (only when it is Stranded Together's) and the `stranded_together` folder, keeping the host's save backups.
Your saves are not touched.

## More

- [FRIEND-GUIDE.txt](tools/launcher/FRIEND-GUIDE.txt): the guide for the player who joins.
- [docs/friend-test.md](docs/friend-test.md): a first two-PC session, step by step, and what to write down.
- [docs/coop-session.md](docs/coop-session.md): how the host-held save session works.
- [docs/launcher.md](docs/launcher.md): every launcher page (Play, Fun, Tools, Debug with the Local test on one PC).
- [docs/steam-deck.md](docs/steam-deck.md): SteamOS / Steam Deck setup through Proton (including LAN / VPN UDP over Tailscale).

## For developers

Build (Visual Studio 2022 Build Tools, CMake 3.20+):

```bash
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release
```

How the mod and launcher fit together, tests, the hidden test environment, dev tools and releases:
[docs/development.md](docs/development.md) (with [testing.md](docs/testing.md),
[hidden-testing.md](docs/hidden-testing.md), [reverse-engineering.md](docs/reverse-engineering.md),
[packaging.md](docs/packaging.md), [releasing.md](docs/releasing.md) and the plan in
[coop-roadmap.md](docs/coop-roadmap.md)).
