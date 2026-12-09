<p align="center">
  <img src="docs/readme/logo.png" alt="Stranded Together" width="420">
</p>

<p align="center">
  <b>Two-player online co-op for DEATH STRANDING DIRECTOR'S CUT</b><br>
  Windows · Steam · <a href="https://github.com/TrollTaylor/stranded-together/releases">Download</a>  
  
</p>
<p align="center">
  <img href="https://discord.gg/BSqjfUMKVg" src="https://cdn.simpleicons.org/discord" alt="Discord" width="32" height="32" />
  <a href="https://discord.gg/BSqjfUMKVg">Join the Discord Server</a> 
</p>
<p align="center">
  <img src="docs/images/readme-two-players.png" alt="Sam (the host) and Fragile (the guest) side by side at a river under snowy mountains" width="800">
</p>

Stranded Together lets two people play DEATH STRANDING DIRECTOR'S CUT together over Steam. One player **hosts**: they
play their own save, exactly as in single player. The other **joins** and plays in the host's world: the same story,
the same roads, the same cargo and the same enemies. Each player picks Sam or Fragile in her porter suit (by default
the host is Sam and the guest Fragile; both may pick the same one), and cutscenes always show Sam on both screens. The host's game saves the progress; the guest's
own saves are never opened or changed.

A fan project built on the launcher and network stack of
[Diamond Dogs Together](https://github.com/TrollTaylor/diamond-dogs-together) (MGSV co-op). Not affiliated with Kojima
Productions, 505 Games or Sony Interactive Entertainment.

## Requirements

- DEATH STRANDING DIRECTOR'S CUT on **Steam** (not the Epic Games Store version), Windows 10 or 11.
- Steam running and logged in on both PCs, each with its own account, and the two of you friends on Steam.
- The **same Stranded Together version** and the same game version on both PCs (the launcher checks both).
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

Keep the launcher open while you play: its **In game** page shows the connection. The player who joins finds every step
in plain words in [FRIEND-GUIDE.txt](tools/launcher/FRIEND-GUIDE.txt) (also in the zip, under `stranded_together\`).

<p align="center">
  <img src="docs/images/readme-both-views.png" alt="The same moment on both PCs: the host's screen on the left, the guest's on the right" width="800"><br>
  <sub>The same moment on both PCs: the host's screen (left, "Guest" above Fragile) and the guest's (right, "Host" above Sam).</sub>
</p>

## What is synced

- **One world, one story:** the guest plays a copy of the host's save and follows the host's loads, story saves,
  flashbacks, the Beach and other area changes, and watches the story's cutscenes together with the host.
- **Each other's character:** Sam or Fragile, as each of you picked, with their real animation, gear, cargo, held tools and weapons, a name
  above the head; you cannot walk through each other. Gunfire, Odradek scans, footsteps and voice are heard and seen
  on both screens.
- **Vehicles:** every vehicle is one shared vehicle; ride along in your partner's passenger seat.
- **Structures:** postboxes, bridges, generators, ladders, ropes and ziplines either player builds appear in both
  worlds and stay in the host's save; both can pay materials into the same structure.
- **Cargo and orders:** the host's orders reach the guest and she can carry his order cargo. Handing cargo over and her
  deliveries of his cargo are built but have no in-game control yet.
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
- Two players only. Two-PC sessions over Steam are new in 1.0: everything above is tested with two games on one PC
  ([docs/friend-test.md](docs/friend-test.md) lists what only a two-PC session can prove).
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
- [docs/launcher.md](docs/launcher.md): every launcher page (Debug, Tools, Local two-player test on one PC).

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
