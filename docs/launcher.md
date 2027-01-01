# The Stranded Together launcher (`StrandedTogether.exe`)

A small Win32 + Direct3D 11 + Dear ImGui window that sits in the DEATH
STRANDING DIRECTOR'S CUT game folder, checks the install, writes the session
settings for the in-game mod, starts the game through Steam, shows the link
status the mod reports and carries the Debug page (test options, live mod
log, mod on/off, test saves and the local two-player test). It updates itself and the mod from
GitHub Releases ([Updates](#updates)). It never injects anything and never writes your saves:
Debug > Test saves only reads them (copies into `stranded_together\sandbox`).
Installed like Diamond Dogs Together: extract the release zip into the game
folder and run `StrandedTogether.exe` ([packaging.md](packaging.md) builds
the zip).

## Where it lives and what it checks

The release zip is extracted into the game folder:

```
<game>\ds.exe                                the game (Steam app 1850570)
<game>\winhttp.dll                           the mod (a winhttp proxy ds.exe loads from its folder)
<game>\StrandedTogether.exe                  this launcher
<game>\stranded_together\package.json        from the zip: version, build id, SHA-256 of every file
<game>\stranded_together\README.txt          from the zip: install / play / debug / uninstall
<game>\stranded_together\THIRD_PARTY_NOTICES.txt
<game>\stranded_together\...                 written by the launcher / the mod (below)
```

On start the launcher checks, in this order:

| Check | Result when it fails |
|---|---|
| `ds.exe` next to the launcher | "Move me to your game folder" page. Steam's own copy of the game is found from the registry (`SteamPath`/`InstallPath`, the `Steam App 1850570` uninstall key), every library in `libraryfolders.vdf` and `appmanifest_1850570.acf` `installdir` (default `DEATH STRANDING DIRECTORS CUT`), and offered with "Open my game folder". |
| Folder path (not a drive root, not a junction/symlink, not too long) | "Co-op can't start here" card. |
| `ds.exe` SHA-256 = `9D5306D7…EDD2B`, `steam_api64.dll` SHA-256 = `F1EB582E…AB69` | **Warning only**: "Untested game version" banner. Hashes are cached in `launcher-settings.json` by size and write time (ds.exe is 86 MB). |
| `winhttp.dll` (`core::CheckMod`) | The Play page's mod chip and, when co-op cannot start, its card (Host/Join/Solo unavailable): **missing**: "Install the co-op mod first" with the steps. **foreign** (not a PE carrying the `StrandedTogether.WinHttpProxy.v1` marker or legacy `\\.\GLOBALROOT\SystemRoot\System32\winhttp.dll.` / `C:\windows\system32\winhttp.dll.` forwarders naming `stranded_together`, or a link): "Another winhttp.dll is in the way"; the file is never renamed, replaced or deleted. **disabled** (only our `winhttp.dll.disabled`): "The mod is switched off" with **Enable mod**. **ok**: SHA-256 equals `package.json`'s `winhttp.dll` row, the exe in the folder equals its `StrandedTogether.exe` row and its `build_id` is this launcher's: chip "Mod 0.1.0". **mismatch** (ours, but any of those differ, or `package.json` is damaged): **warning only**, "The mod files don't match" card. **dev_build** (ours, no `package.json`, e.g. `tools\deploy.ps1`): chip "Mod: development build" and a one-line note. Re-checked every 2 s when the size or write time of the DLL, its `.disabled` twin, `package.json` or the exe changes. |
| Steam running with a logged-in user (`HKCU\Software\Valve\Steam\ActiveProcess` `pid` alive, or any `steam.exe` process, and `ActiveUser` != 0; since 1.0.1 an `ActiveUser` that is not one of the accounts in `<SteamPath>\config\loginusers.vdf` is taken as stale and the most recent login is used: Steam can leave a dead `pid` and a placeholder `ActiveUser` such as 0x1234 after it restarts itself; `--selftest` prints `steam: running, logged in (account ...NNNN[, from loginusers.vdf: Steam's ActiveUser is stale])`) | Host is disabled ("Start Steam and log in": the join code carries the host's SteamID64). Join and Solo test stay available (`steam://` starts Steam). |

## Linux / Steam Deck (Proton 11.0)

Tested on Steam Deck (SteamOS / Proton 11.0) with Steam and LAN/VPN (UDP) transports, `host_save=1`, sandboxed `coop-guest` saves, and the D3D12 `vkd3d-proton` overlay (`F9` menu and name tags). Full setup instructions: [docs/steam-deck.md](steam-deck.md).

* **Run the launcher in DEATH STRANDING's own Proton prefix** (app id 1850570) using [`tools/steamdeck/launch-steamdeck.sh`](../tools/steamdeck/launch-steamdeck.sh) or `protontricks-launch --appid 1850570 StrandedTogether.exe`. In another prefix (a standalone non-Steam shortcut) the launcher and game do not see your saves.
* **The mod's DLL & prebuilt v1.5.3 forwarders.** Wine uses its own `winhttp.dll` unless told otherwise (`WINEDLLOVERRIDES="winhttp=n,b"`). In addition, prebuilt v1.5.3 releases used `\\.\GLOBALROOT\SystemRoot\System32\winhttp.dll.*` PE export forwarders, which fail in Wine/Proton (`STATUS_DLL_NOT_FOUND 0xc0000135`); builds from source resolve System32 dynamically via `winhttp_proxy.cpp` + `winhttp_proxy_x64.asm`, and [`tools/steamdeck/patch-proton-winhttp.py`](../tools/steamdeck/patch-proton-winhttp.py) patches prebuilt v1.5.3 releases in-place.
* **What the launcher does differently under Wine** (seen by ntdll's `wine_get_version`; on Windows nothing changes):
  Steam counts as running with a `steam.exe` process or `SteamAppId` / `SteamGameId` / `STEAM_COMPAT_*` set; a missing sign-in is a
  warning ("Steam: cannot tell"). The account number comes from the registry, else `loginusers.vdf` (the prefix's, or the Linux
  client's through `Z:`), else the only account folder under `KojimaProductions\DeathStrandingDC`. Host, Join, Split screen and
  Solo test start `ds.exe` directly with `SteamAppId` set (`launch=direct`), not through `steam://`.
* `launcher.log`, `--selftest` and the log zip's `summary.txt` name `wine=<version>` and why each check passed
  (`core::WineReport`): send the zip with a report.
* Not tested on Steam Deck: split screen's two simultaneous instances, controllers, and audio routing.

## Play

* **Host**: makes a new 20-character secret, takes the own SteamID64
  (`76561197960265728 + ActiveUser`), formats the code
  `DST1-SSSSS-SSSSS-SSSSS-SSSSS-CC@<SteamID64>` with st_net's
  `stcoop::steam_code::Format`, copies it to the clipboard, writes
  `session.ini` (role=host) and opens `steam://rungameid/1850570`. Under the card, **Your
  character** (Host tab): the character the guest sees the host as, Sam (the default) or Fragile
  (porter suit), the same list as Join's (below); written as `my_character=<key>` (a host always gets
  the key, `sam` when nothing was picked) and remembered in `launcher-settings.json` `"host_character"`
  (screenshot `47-play-host-fragile`). Under it, **Friendly fire** (Host tab, default off, greyed while a session runs):
  the host's rule for the whole session. Ticked, the host's `session.ini` gets `friendly_fire=1` and both players can hurt
  each other: gunfire and punches at full damage (tackles, swung or thrown cargo and grenade blasts go the same way but are
  not tested yet; the note under the box says so since the 2026-12-09 review) (a player can
  die: the guest reloads and is put back beside the host, the host dies by the game's own rules). Vehicles keep their own
  per-player box (**Partner's vehicles can knock me down**). Saved as `"debug"` `"friendly_fire": true|false`. The Join
  tab only says "Friendly fire is the host's choice."; the guest's game follows the host's rule (coop-session.md
  "Friendly fire"). Under it, **Players** (2 to `core::kOfferedSessionPlayers`, default 2): `max_players` in the host's
  ini, from 3 on. From 5 on the list says "experimental: needs a fast upload". From 3 on the lines under it say what
  everyone gets, what only the first guest gets, how later guests differ, from 5 on the upload that many players need, and
  that more than two players over Steam have not been tested (`ui::PlayersNoteFor`; screenshots `61-play-host-players`, `62-play-host-players-many`). These sentences
  describe the mod: change them together with what later guests can do. When Fun modes are on, a line above **Host game**
  names them, and those that stay off with this many players (`LauncherUi::FunLine`, also on Split screen).
* **Join**: the field accepts a pasted code or a Steam invite string
  (`+stranded_join <code>`), validated live with the same parser the mod uses
  (`stcoop::steam_code::Parse`: blanks, case, dashes, O->0, I/L->1 tolerated;
  the player's own code is refused). Writes role=guest with `peer_steamid` and
  `secret` from the code.
* **The host-held save** ([coop-session.md](coop-session.md)): Join always writes `host_save=1` (round 33: the guest
  never has a save); Host writes it with the Debug option **Host holds the save** (default on).
  * **Host**: plays on its own saves, which hold the co-op progress. Before the game starts the launcher copies the
    host's account folder (`%LOCALAPPDATA%\KojimaProductions\DeathStrandingDC\<account>`, read only; every slot,
    `profile\`, the settings files, not `steam_autocloud.vdf`) to `stranded_together\backups\<yyyyMMdd-HHmmss>\`
    (`core::BackupHostSaves`; written as `<stamp>.partial`, renamed when complete, `backup.json` inside with a `seq`
    one higher than any backup there; the newest 5 by `seq` are kept (not by the local-time name: a clock that was set
    ahead once or a DST fall-back never gets a fresh backup pruned; the one just made is never pruned, and
    `later_stamped_kept=N` in `launcher.log` says when the clock went back) and only folders with our `backup.json` are
    ever deleted; Debug option **Back up my saves before co-op**,
    default on; a backup that fails stops Host with the reason). It also hashes every file of the real save tree that
    is not a save slot before and after the game and logs the result (`host_save=checked nonslot_changed=N` in
    `launcher.log`; account folders are masked). The Host card says "Co-op saves into your own save ... A backup of
    your saves is made first".
  * **Join** (every Join, whatever the Debug option says): the guest's game runs only on the private folder
    `stranded_together\sandbox\coop-guest`, a dummy save folder
    (`core::SeedSessionGuest`): every slot folder and `incoming\` there is deleted at each session start (the last
    session's copy of the host's save is a disposable cache), another account's folder is deleted, the guest's OWN
    `profile\` and settings files are copied from its real account folder (read only; never `steam_autocloud.vdf`,
    never a slot, never another account's `profile.dat`) on first use, and again whenever the real files changed since
    the last copy (round 18: `coop-guest\profile-source.txt` records their sizes and SHA-256; a copy from before r18
    has no record and is refreshed once; a refresh is staged in `coop-guest\profile-refresh.tmp` and swapped in, and a
    failure never refuses the Join: before the swap it keeps the old copy, a failed put-back leaves it in
    `profile-old.tmp`, a loose file failing after the swap logs `partly refreshed`; the next Join tries again). DS DC takes its text and voice language from `profile.dat`
    (Steam's language is only a new profile's default), so before r18 a guest's co-op game kept the language of her
    first Join for good. Settings and bindings changed only during co-op stay in `coop-guest` until the real files change
    (any solo session rewrites `profile.dat`) and never reach the real tree; the game folder's `settings.cfg` (the graphics) is
    copied to `coop-guest\settings.cfg` once when missing (read only, the game folder is never written; round 33), so the
    guest keeps its graphics; then the redirect probe. session.ini gets `sandbox_saves=coop-guest`,
    `sandbox_foreign_saves=1` and `appdir_settings=1` (the game reads `<game>\settings.cfg` from that copy) with
    `host_save=1` (`MakeSessionIniText` refuses a host-save guest without the first two; `launcher.log`
    `host_save=guest ... settings_cfg=copied|kept profile=copied|refreshed|refreshed-no-record|kept|failed|none`). The guest's game does not save: the mod refuses its own manual and
    auto saves by the game's own no-save rule (`guest_save_refuse`, docs/coop-session.md "The guest never has a save"). Join refuses, before anything is deleted, when `coop-guest`, a folder
    above it or anything below its `saves\` is a link (junction, symbolic link): the wipe never reaches through a link
    into the real saves. The real save tree is hashed before and compared after the game,
    and a game that does not confirm the redirect (`sandbox-active.txt`) or that the mod refused
    (`sandbox-refused.txt`) is reported as for a test save. Without a Steam account Join refuses. The Join tab says
    what the guest's progress is: a disposable copy of the host's world, not kept; own saves never opened.
  * Off: the host plays the old mode on its own save (no `host_save`, no backup). Join is unchanged (always on the
    host's save from `coop-guest`), so a partner who joins such a host waits for a save that never comes: the Host page
    says so ("A partner who joins always plays on the host's save and waits for it").
* **The join code** (round 49, M2 G09 / G11; docs/coop-session.md "Steam networking"): Host keeps its secret in
  launcher-settings.json `host_secret` (never logged; Collect logs redacts it), so Host gives the same code each time and a
  partner's saved code works again after the host's game restarted. **New code** (Host tab, under Host game; not while a
  game runs) drops it: the next Host makes a fresh code. A new code ends in `#<version>` (this launcher's numeric version);
  the Join tab refuses a code of another version with both versions named, and (round 49, M15 G130) a code WITHOUT a
  version ("This code comes from an older Stranded Together than yours (x.y.z) ... your partner updates (About > Check for
  updates), then sends a new code."): every code of 0.52 and later carries one (the launcher's Host code, and the game's
  Steam Join Game / invite code, `link::BuildJoinCode`), so a code without one is from 0.51.0 or older, which the link's HELLO
  would refuse after both games had started. A Steam Join Game code handed over by the game keeps the host's version
  (`steam_invite.cpp` InviteOf) and gets the same check in the Join tab. The in-game page adds one quality line
  (loss, jitter, up / down KB/s) from link-status.json `net`; a guest still connecting after 60 s gets a checklist;
  `retrying` reads "Waiting for Steam"; a refusal by the host's game names the reason in plain words.
* **Your character** (Join tab): the character the host sees you as, written as
  `my_character=<key>` (the mod sends it as STJ1 `body_id`; see
  [real-partner-body.md](real-partner-body.md)). **Each player, host or guest, picks any offered
  character, and both may pick the same one** (the user's decision 2026-12-08, real-partner-body.md section 48):
  the Host and Join rows (and the local test's two rows) open one list (`core::CharacterChoices`,
  `core::PickCharacter`; dimmed while they cannot change, connected or a local test running). Its top section
  **Recommended** holds Sam (porter suit), Fragile (porter suit) and Porter (`kRecommended` in body_table.cpp; on
  the porter Sam's cap and glasses are hidden, `head_cover`); below it **All characters (experimental)** lists every
  other offered body sorted by character, then outfit ("Cliff (flashback uniform)"). The open list is about 14 rows
  high and scrolls. The defaults: the host Sam
  (`core::kHostCharacter`), the guest Fragile (porter suit) (`core::kGuestCharacter`, screenshot
  `05-play-join-valid`), so nothing changes until a player picks. Under every row: "Cutscenes always show
  Sam on both screens." (the mod's rule, whatever either player picked: neither the self view nor the
  partner body is ever drawn in place of Sam in a cutscene). The rows need Debug > Partner body = Real
  character (Hologram installs no pose hook, so no character is sent and there is no self view): with
  Hologram they are greyed out with the note "Needs Real partner body (Debug)." (screenshot
  `39-play-join-hologram`). The list is exactly the bodies marked `offered` in `native/mod/body_table.cpp`
  (proven in game: 80 of 86 ids, real-partner-body.md section 48; screenshot `38-play-join-characters`), which
  the launcher compiles in (`core::OfferedCharacters`), so the mod and the launcher share one list. There is no
  Debug gate any more. The note beside it: your partner sees you as this
  character, and so do you on your own screen (the self view, Debug > "See yourself as your
  character", default on; with it off: "On your own screen you stay Sam"). The Join pick is remembered in
  `launcher-settings.json` `"my_character"`, the Host pick in `"host_character"`; any offered body counts. A missing, unknown or no
  longer offered key is the default (Fragile (porter suit) for Join, Sam for Host). **Saved choices from
  before** (no `"character_defaults": 2` in the file): the old default
  `"sam"` (or nothing; compared without case, as the mod finds keys, so a hand-edited `"Sam"` too) becomes
  `fragile_suit`, both for `"my_character"` and the local test's
  `"test_save"` `"guest_character"`; any other pick is kept as it was (`core::GuestPickFromSettings`). The
  marker is written with the next save, so `"sam"` picked later stays `"sam"`. The host's picks are newer and
  need no migration. Echo (Solo test) and solo sessions carry the Join character (`BaseIni`), and so does
  `--write-session` (`host` takes `"host_character"`).
* **Solo test**: role=echo. The mod spawns a clone of the player that replays
  their movement `echo_delay_s` behind (Debug page). The launcher writes it with
  `transport=udp`, `udp_peer=127.0.0.1`, ports 27555/27556 (loopback only, no
  secret), so nothing reaches Steam or the network even if the mod opens its
  transport.
* **Advanced: connection and name**: Steam (default) or LAN / VPN (UDP) with
  the partner's IPv4 and both ports (default 27555/27555; two copies on one PC
  swap them), and an optional display name. Persisted in
  `launcher-settings.json`. In LAN mode the guest still pastes the host's code
  (it carries the shared secret).

### Steam Join Game

Round 48 (M14 G25; [coop-session.md](coop-session.md) "Link security and Steam invites"). A host on the Steam transport shows
"Join Game" to its Steam friends until its first partner has joined (the mod's rich presence `connect` = `+stranded_join
<code>`; it comes down as soon as she is in, and from then on the host takes only her account). When the partner clicks it:

* **Her game is closed:** Steam starts the game with the code on its command line. The mod writes
  `stranded_together\join-request.txt` (the code and the time; like session.ini it holds the secret and is never logged), starts
  this launcher and closes that game at once (a partner's game needs the launcher's set-up first). The launcher (a new window, or
  the one already open: it looks once a second while no session runs) takes the file once, deletes it, and opens **Play > Join**
  with the code filled in; she presses **Join** as with a pasted code. A file older than 5 minutes or with a bad code is deleted
  (`join_request=refused reason=stale|bad_format|code` in launcher.log); a taken one logs `join_request=taken (Steam Join Game)`.
* **Her co-op game runs:** the mod hands the code to the launcher the same way and says in the game's info log to quit the game
  and press Join in the launcher (nothing happens when she already is that host's partner). A game started without co-op does not
  react: quit it, then click Join Game again.
* session.ini `steam_invite=0` (not written by the launcher) turns the rich presence off. The real Steam Join Game needs two PCs
  and two accounts: not tested here (the launcher side is covered by `st_launcher_core_tests`).

### Talking to each other

Stranded Together has no voice chat of its own (round 48, M14 G125): the partner's Sam speaks the game's own lines (voice sync,
the Hey call), nothing from a microphone. Talk over **Discord** (a voice channel or a direct call; the overlay works over the game)
or **Steam voice chat** (Steam friends list > the partner's name > Start voice chat; Shift+Tab opens it in game). Either runs beside
the game and the mod; neither needs a setting here.

### Split screen

Two players on this PC, side by side, each with their own controller (or one on keyboard and mouse). It is two games, linked
over UDP on 127.0.0.1; Host and Join stay as they are. Code: `core/core_split.*` (the rules, no Windows calls),
`core/core_split_win.cpp` (monitors, controllers, memory, windows), the session itself in `core_model.cpp`; what the page
gets is `split_view.hpp`.

* **Player 1** plays the **real save**, exactly like an online host: the backup first (Debug "Back up my saves before
  co-op"; `SplitView::backup` says whether one is made), then Steam starts the game. Nothing of his is redirected except
  `settings.cfg`: his game reads `stranded_together\split\host-settings.cfg` (`split_settings=1`). His own `settings.cfg` is
  only read.
* **Player 2** has no save: a guest on `sandbox\split-guest`, prepared like Join's `coop-guest` before every start (its slots
  wiped, the player's own profile copied). A folder of its own, so that the small split picture never ends up in the next
  online Join. Her game is started directly (Steam starts one game only) with `ST_INSTANCE_DIR=instances\split-guest`, as soon
  as player 1's window is at its place, or 8 s after his game appeared. `guest_stats=0`: both games run on one Steam account,
  and its achievements belong to player 1.
* **Layouts**: Side by side, Top and bottom, Two monitors. `core::PlanSplit` gives each player the largest 16:9 to 21:9
  window in his part of the screen. ds.exe draws only certain sizes (720 lines at least) and refuses a `settings.cfg` whose
  window is smaller than its picture, so the file names a window of the **picture's** size at the pane's place, and the real
  window goes only into `split_rect`; the mod shrinks it. Every plan is checked with the game's own boot rule
  (`split::BootAccepts`).
* **Picture**: Low (the smallest size, low settings, `streaming_memory_mb` 2048) or My settings (the player's own file with
  the size of the window). 30, 60 or 120 frames per second.
* **Checks before the start** (`core::SplitPreflight`): stops for a running game, Steam, a used port (27555, 27556), no save,
  a screen that is too small, one controller for both; warnings for a controller that is not connected, little memory, a small
  graphics card (two games use 9 to 10 GB of it: 8 GB is less than that and the text says so), little disk space.
* **While it runs** the controllers can change hands and the volumes can change (the shared block of
  `stcoop/split_control.hpp`); layout and picture need a new start. If player 2's game stops, player 1 plays on and **Restart
  player 2** brings her back into the same session. If player 1's game stops, player 2's window is asked to close after 5 s.
  **Close both games** asks both windows, player 2 first. The launcher ends only player 2's process by force, only when the
  player asks, 20 s after her window was first asked to close (a game that hangs may have none), and only if process number and start
  time match; never player 1's. If her window does not take the close for 20 s, player 1's is asked all the same.
* Once both windows are at their place a black window goes behind them and the launcher minimises itself. While one of the two
  games is in front, both and the black window are above the taskbar; when another program is in front they are behind it.
  The launcher does this ten times a second, also while it is minimised, so it must stay open for it; without it the games go on.
* **Sound output**: each player's tile can pick the Windows output device that game plays on, or "Windows default". The list
  is read every few seconds (`Env::AudioOutputs`). It applies when the games start, so it is greyed out while they run. A saved
  device that is not there stays saved and the default is used. It shows when there is more than one device or a choice is saved.
* **In a story cutscene both players are in** player 1's picture fills the whole monitor; afterwards both halves are back. If
  both games play on one device, player 2's game is silent meanwhile; on two devices each player hears their own game. With Two
  monitors both windows stay. The two games decide and do this themselves (sandbox-and-local-test.md "Split screen"). The screen
  card says it in one line (`ui::SplitCutsceneText`).
* **Reconnect player 2** (both games run; asks once first): for a player 2 who is stuck (a cutscene that never ends, a terminal,
  a story reward that did not come). The launcher asks her window to close, ends the process if it is still there after 20 s
  (she has no save to lose; player 1's is never ended), waits until the process and UDP port 27556 are free (10 s at most,
  then `guest_lost` with the reason and Restart player 2), clears her word about cutscenes in the control block, and starts it
  as Restart player 2 does: the same session, her save folder wiped of slots and `incoming\`, the graphics file and
  `session.ini` written again. The session, the record and player 1's game are not touched. For player 1's game this is the
  guest who leaves and joins again: a new link session, and the late-join rule offers her the newest save. Player 1 should be
  out of a cutscene and save first. `launcher.log`: `split=reconnect_asked`, `split=guest_ended`, `split=guest_restarted`.
  **Not tried with real games.**
* `stranded_together\split\record.json` names the two games. A launcher that is closed and opened again takes the session over
  (`AdoptSplit`, before `AdoptSession`, which would take player 1's game for an online host). The games keep the shared block open
  (`split_block_map.hpp`), so the new launcher finds it, and it takes controllers and volumes from there, not from the saved choices.
* **The tab** (Play > Split screen, `launcher_split_page.cpp`; screenshots `48-play-split` to `56-play-split-ended`, `63-play-split-reconnect` and `64-...-reconnecting`): a card per
  player (character, controls, sound output, volume), the screen with a small drawing of where the two pictures go, the checks, and the start
  button, which stays grey while a check blocks. A controller's line turns green while a button on it is held. While the games
  run the tab shows their state and the buttons of that state, the other Play tabs are locked, and the sidebar says "Split
  screen". Close both games asks once first when player 1's game runs, because what he did since his last save is lost.
* Choices: `launcher-settings.json` `"split"` (absent while they are the defaults: Sam on keyboard and mouse, Fragile on the
  first controller).

The unit tests use a made-up PC. A hidden run with two real games took the window places, volumes and characters this launcher writes
(`20261223-012415-two-games-split-launchervalues` PASS, on test saves). Not proven: the written `host.ini` itself on a real save, the start
through Steam, real controllers, the sound and the order of the windows on a real desktop, the real launcher closed and opened again
beside two games, and how much memory the Low picture needs.

### Fun modes

The list of modes, their options, ranges and texts is `native/mod/fun_table.cpp`, shared with the mod. All are off by default;
the choices are in `launcher-settings.json` `"fun"` (only what is not the default). The host decides: Host, Split screen's
player 1 and the Local test's host get the `fun_` keys, with every option of a mode that is on. A mode that is not for this many
players is left out (`core::FunIni`) and stays picked: the rope is for 2 or 3 players, the others for any number a host can choose.

**A guest is made ready at the start.** A guest's modes are the host's and come over the link, but what they hook goes in best
while her game starts (BONK's health guard: without it she is not knocked down until her next start). `fun_expected=<bits>` asks
for that and turns nothing on. A guest started on this PC (split screen, the Local test with both guests) gets the modes the host's
file has on. An online guest's launcher cannot know what the host picks, so Join always writes every mode
(`core::kOnlineGuestFun`); until his rule comes the hooks only pass the game's own calls on. A visit has no Fun modes and gets
no line.

**The Fun page** (`launcher_fun_page.cpp`, sidebar, between In game and Tools; screenshots `57-fun` to `60-fun-in-game`) is drawn
from that table: the mode marked `top` as the large card with the picture (drawn in code: two porters and a rope, amber when the
mode is on), the others two in a row. A mode's options show while it is on. Two more lines come from the row: `how`, the controls the game itself never explains (the rope: both
triggers, hauling up, being let down), and for how many players the mode is, unless it goes with every number a host can choose
(`ui::ModePlayersText`). A new mode or option needs no launcher code; without
an icon in `LookOf` a mode gets the spark. Switching a mode on switches off those it does not work with, and a line says so
(`core::SwitchFun`). While a game runs everything is greyed out: a session reads the choices when it starts.

## Debug page

Three tabs (`ui::DebugTab`):

* **Options**: **Debug tools only (solo)** (role=solo: the in-game debug menu
  and the mod log, no partner, no network; loopback UDP like the echo; it
  always writes `debug_menu=1`, whatever the checkbox below says) and
  **Echo test**; sliders for echo delay (0-10 s), echo offset (0-20 m), send
  rate (1-120 Hz) and partner interpolation delay (0-1000 ms); **In-game
  debug menu** on/off and its key (F1-F12, default F9); **Partner body**: Real
  character (experimental) or Hologram (`partner_body=real|holo`, default real: how your
  partner is drawn on your screen; the mod falls back to the hologram when the real body
  fails). Hologram also means this game sends no joint frames (no pose hook), so the partner
  sees you as a hologram whatever character you picked: the option's text says so, and with
  Hologram set the Host, Join and local-test character rows are greyed out with "Needs Real partner body
  (Debug)." (screenshot `39-play-join-hologram`); **See yourself as your
  character** (`self_character=1`, default on, needs Real character: on your own screen Sam is replaced by the
  character you picked on Host or Join; written for any role (host, guest, echo, solo) whose character is not Sam;
  cutscenes always show Sam on both screens; Sam comes back whenever the game hides him itself, the character is not
  ready or the mod stops, see
  docs/real-partner-body.md section 8.3; untick it to stay Sam on your own screen); **Show player names above heads** (`name_tags`, default on:
  your partner's name floats above their body and yours is sent to them, docs/real-partner-body.md section 10;
  unticked writes `name_tags=0`: nothing is drawn or sent); **Mute Sam's voice when you are not Sam** (`self_voice`,
  default on = `self_voice=auto`: playing Fragile or anyone but Sam, Sam's lines, grunts and breathing are not heard
  on your own game; footsteps, gear, BB and radio calls stay; unticked writes `self_voice=sam`; the setting is
  saved as `"self_voice": "auto"|"sam"` in launcher-settings.json); **Hear your partner's voice** (`voice_sync`,
  default on = `voice_sync=1`: your partner's lines, grunts and breathing play from their body when they are near
  you, and yours from yours; a partner who is not Sam is silent (only Sam's voice exists in the game's resident
  lines); unticked writes nothing, the mod's default is off; saved as `"voice_sync": true|false`;
  docs/audio-research.md section 15); below it, while the voice is ticked, **Show your partner's lines as subtitles
  (with their name)** (`voice_subtitles`, round 48, default on = `voice_subtitles=1` written with `voice_sync=1`: your
  partner's lines show in the game's own subtitles as "Name: ..." when your game's subtitles option is on; unticked or
  with the voice off nothing is written and the mod's default 0 applies; saved as `"voice_subtitles": true|false`); **Hear your partner's footsteps and sounds** (`sound_sync`, default on =
  `sound_sync=1`: your partner's footsteps, movement, cargo and weapon sounds play from their body when they are near
  you, and yours from yours (experimental: footsteps are recognised by position); unticked writes nothing, the mod's
  default is off; saved as `"sound_sync": true|false`; docs/audio-research.md section 16); while it is ticked, the slider
  **PARTNER SOUND VOLUME** (0-100 %, default 100: `partner_volume=N` is written only below 100; 0 = your partner's
  sounds are not played; their voice is not affected; saved as `"partner_volume": N`; docs/audio-research.md section
  17.3); **Players block each other** (`partner_collision`,
  default on, needs Real character: your partner's body stops you like another character, docs/real-partner-body.md
  section 11; unticked writes `partner_collision=0`); **Partner's vehicles can knock me down** (`partner_vehicle_damage`,
  default on: your partner's truck, trike or roadster hits you like an enemy MULE truck, damage and the knock-down, never
  an instant kill, also when you jump off it above 8 m/s; riding as the passenger nothing hurts you, from any source,
  until 1.5 s after you are off (the ride's health guard, docs/real-partner-body.md section 24.13); each player's own
  setting decides for their own Sam;
  docs/real-partner-body.md section 25; unticked writes `partner_vehicle_damage=0`; saved as
  `"partner_vehicle_damage": true|false`); **Show my partner's gunfire** (`shots_sync`, default on: your partner's shots on
  your screen with the game's muzzle flash, tracer and impacts, visual only; each player decides for their own screen;
  docs/enemy-sync.md 7.5; unticked writes `shots_sync=0`; saved as `"partner_gunfire": true|false`; the shots hurt only when
  the host turned on **Friendly fire**, and while it is on they are shown and can hit you even with this box off: one rule
  for both players, review fix 2026-12-09); (**Allow other characters** is
  retired since 2026-12-08: every offered character is in the list. `"debug"` `"allow_other_characters"` is still read
  and saved so older files keep it, but it does nothing);
  **CO-OP SAVE**: **Host holds the save**
  (`"debug"` `"host_save"`, default on: Host and the Local test write `host_save=1`, see Play above; off = the old mode
  for the host and the Local test; Join always writes `host_save=1`), **Back up my saves before co-op** (`"backup_host_saves"`, default on, only with the first) and **Share
  structures, ladders, ropes and ziplines** (`"share_world"`, default on, only with the first: `world_sync=1` / `0` for Host, Join
  and the Local test, docs/world-sync.md);
  **Dev tools** (`"debug"` `"dev_tools"`, default off, needs the debug menu: writes `dev_tools=1`, the debug menu's Dev
  tools tab; world-changing tools only on a test save, docs/debug-actions.md "Dev tools");
  **Lock the mouse to the focused game window (Local test)** (`"debug"` `"mouse_lock"`, default on: the Local test writes
  `mouse_lock=1` into BOTH games' files, `core::MakeLocalTestInis`; Host and Join never write it, `ApplyDebugOptions`
  leaves it out. In the game: the cursor stays inside the client area of the game window that is in front, F10 (F11
  when the menu key is F10) moves to the other game's window, Alt+Tab / the Win key / minimising leave; see "Mouse lock"
  below);
  **Wake the partner clone** (`partner_activate`); **Verbose mod log**; **Reset to
  defaults**. Saved in `launcher-settings.json` under `"debug"` (sliders when released)
  and written into every `session.ini`, Host and Join included
  (`core::ApplyDebugOptions`).
* **Files and log**: Open mod folder, Open log, **Copy error.txt** (the
  game's crash report next to ds.exe, enabled when it exists), **Disable mod
  / Enable mod** (renames `winhttp.dll` <-> `winhttp.dll.disabled`; only our
  DLL, never while a session runs or ds.exe runs, never over another file),
  **Clear session** (cleanup plus deleting a `session.ini` this launcher did
  not write, e.g. a persistent `deploy.ps1 -Session` file; not while the game
  runs), **Copy log**, and a live tail of `stranded_together.log` (last 400
  lines, re-read once a second, "Follow" keeps it at the end).

* **Test saves** ([sandbox-and-local-test.md](sandbox-and-local-test.md)): **Choose folder...**
  (a folder picker; the folder must hold save slots, e.g. a downloaded 100% save; remembered in
  `launcher-settings.json` `"test_save"`), **Open test-save folder**, **Reset test saves**,
  **Play with test save (your saves untouched)** (Debug tools only on the sandbox copy
  `sandbox\test`, `sandbox_saves=test` + `sandbox_foreign_saves=1`), **Also for Host, Join, Solo
  test**, the result after the game (real save tree compared by SHA-256, or the mod's refusal), and
  the **Local two-player test** (two ds.exe on this PC, started directly with `SteamAppId`,
  loopback UDP, each on its own sandbox; **Pads on the host too**; **Frame rate** (v0.23: 30, **60** (the default), 120
  or Uncapped (240 fps, the game's own maximum), remembered in `"test_save"` `"fps"`: each sandbox's `settings.cfg` gets
  `"fps"` / `"limit_fps"` at that rate (the game's own limiter; it turns 0 into 15, so the maximum is written as 240) and
  both `session.ini` `frame_cap=<rate>` (0 for Uncapped); v0.22 ran at 30); **Host appears as** and **Guest appears
  as**: each game's `my_character`, any offered character for either game (the same one for both if you like), Sam for the host and Fragile (porter suit) for the guest by
  default, greyed out with Hologram; remembered in `"test_save"` `"host_character"` and `"guest_character"`;
  "Cutscenes always show Sam on both screens." under them) with both
  games' link state. Since v0.19 it plays the online session: with **Host holds the save** (the default) both
  files carry `host_save=1` (`core::MakeLocalTestInis`, the one place that builds them), so the guest window shows the
  waiting screen, gets the host's save over the link, and the shared vehicles, riding together and vehicle hits run as
  online. The host game plays its `local-host` copy of the test save (never your saves; no backup is made); the guest
  game runs on `local-guest`, prepared like `coop-guest` before every start (`SeedSessionGuest(local-guest)`: its slots
  and `incoming\` wiped, your profile kept). With the option off, the old local test (each game on its own copy; a
  `local-guest` left without slots by a host-save test gets its copy back). v0.18.0's local test wrote no `host_save`
  at all: none of those features ran in a play test and nothing said so.
* **A second guest** (2026-12-10, more than two players stage 0; `"test_save"` `"second_guest"`, off by default and
  only written when on): a third game, started a few seconds after the guest (`instances\guest2`, sandbox
  `local-guest2` prepared like `local-guest`, UDP port 27557, `instance_number=3`, the guest's character and pad); the
  host's file gets `max_players=3`. The card says what she shares, what stays with the host and the first guest, and that three games need
  about 40 GB of free memory; while the games run it shows her pid and link state. docs/coop-session.md "More than two players".
* **Players** (Play > Host; launcher-settings.json `"debug"` `"host_players"`, 2 by default and saved only when another
  number): 2 up to `core::kOfferedSessionPlayers`, from 5 on marked "(experimental: needs a fast upload)". Above 2 the
  host's session.ini gets `max_players=<n>` (`--write-session host` too); the join code is the same for all guests. The note
  under it (`ui::PlayersNoteFor`) says what everybody shares, what only the first guest gets, what the host pays and, from 5
  on, the upload (`HostUploadMbit`: worked out and rounded up, 10 Mbit/s for 8 players; a run with six simulated guests measured about
  8). `core::kMaxSessionPlayers` is what a file may say. Both are the link's own numbers
  (`stcoop::link::kMaxPlayers`, `kOfferedPlayers`): lowering `kOfferedPlayers` alone takes numbers out of the list and the texts
  (a stored higher one then reads as the highest offered), and the mod follows. docs/coop-session.md "More than two players".
* **Never silent when they are off.** With Host holds the save off, Host and the local test card say what that
  costs (Join always plays on the host's save) ("no waiting screen, no shared vehicles, no riding together, no vehicle hits"). While a game runs, the Play
  page's session note, the In game page and the local test card show the mod's own `features_off` line from
  `link-status.json` (the features that game has off and why: `host_save=0`, a byte check that failed, a session
  stopped); the game shows the same as an amber overlay notice (docs/coop-session.md "When the features are off").

The Play > Solo test tab links to it; Tools points to it.

### Mouse lock (Local test)

Play test 2 (v0.19.0): with two windowed games side by side the cursor walked out of the game being played into the other
one. ds.exe clips the cursor only in gameplay (one pixel at the window centre, and only while its window has the focus
when that request changes) and frees it in the title, every menu, the map and after any focus change; the guest's game
never clipped at all (its clips are kept from the system: it is the pad player). With `mouse_lock=1`
(`native/mod/overlay/mouse_lock.hpp`, decided every Present):

* The cursor stays inside the **client area of the game window that really is in front** (the real foreground, never the
  guest's hooked `GetForegroundWindow` answer), from the moment the cursor is inside it (a click into it, moving into
  it, or F10). Coming to the front by Alt+Tab or the taskbar with the cursor elsewhere does not grab it. The game's own
  tighter one-pixel clip in gameplay is left alone; its `ClipCursor(NULL)` (menus, title, map) becomes the client area;
  the F9 menu keeps the cursor inside the window too.
* **Leaving:** F10 (F11 when the menu key is F10) puts the cursor in the centre of the other game's window and brings it
  to the front (found by the window property `StrandedTogether.LocalSlot` both Local test windows carry); Alt+Tab, the
  Win key, minimising and Ctrl+Alt+Del work as always. Losing the focus, minimising and a title-bar drag release the
  clip at once; only our own clip is ever released (never one another program set). The clip also goes when the game
  window closes or the game exits. The game that is not in front never frees the focused game's clip: ds.exe calls
  `ClipCursor(NULL)` whenever its window lacks the focus (on every menu / map / cutscene edge), and that release only
  goes through when the clip in effect is one this game set itself (`[mouse] the game freed the cursor while another
  window is in front: not applied`). This holds in the Local test with or without the lock.
* The startup hint (top left, 4 s after you are in the world, for 12 s) reads `F9: debug menu | F10: other game window |
  Alt+Tab: leave`; the debug menu's Settings tab has a "Lock the mouse to this game window" switch and the state line.
* Log: `[config] mouse_lock=1`, `[mouse] lock ON (local test) ...`, `[mouse] lock: holding the cursor inside the game
  window (client ...)` / `cursor free: <why>`, `[mouse] lock: released (<why>)`, `[mouse] F10: switched to the right
  (guest) game window`.
* Hidden runs never clip, move or activate anything (the cursor belongs to the user's desktop): they log `[mouse] lock
  (hidden run, not applied): would hold ...` and `[mouse] F10: would switch to ...` (docs/hidden-testing.md,
  `two-games-launcher-f9`).

## Tools: Save backups (round 49, M15 G133 = M2 G23)

The Tools page's **Save backups** card lists the host backups (`stranded_together\backups`, made by Host, above) newest
first by `seq`: time, "Before co-op" / "Before a restore (undo)", save slots and size (`core::ListHostBackups`, rescanned
every 3 s while shown and after a restore). A backup of another Steam account (or with Steam not logged in) is greyed out
with the reason. **Restore...** asks once ("Replace your saves with the backup of <time>? Your current saves are backed up
first"), then **Yes, restore** runs `core::RestoreHostBackup`: refused while a game runs, a session or the Local test is
on, or an update runs; your current account folder is backed up first (`"reason":"restore"`, the restored backup never
pruned), then the account folder becomes exactly the backup's (Steam's `steam_autocloud.vdf` kept; `remotecache.vdf` and
every other folder untouched), swapped in by two renames and compared by SHA-256. The result line says how to undo it and
to keep the local files if Steam reports a cloud conflict. **Open folder** opens `stranded_together\backups`.
`launcher.log`: `save_restore ok=1 from=<stamp> undo=<stamp> slots=N files=N autocloud=kept|none verified=1`. Details:
docs/coop-session.md "Undo a session". Screenshot scene `46-tools-save-backups`.

## Tools: Fragile's textures (round 6)

The Tools page's **Fragile's textures** card (docs/textures.md has the player's guide):

* **Extract textures** starts the launcher's own exe as a child (`--extract-textures`, `CREATE_NO_WINDOW`, below normal
  priority, stdout on a pipe read by a worker thread: `core::TextureTasks`), so the game's `oo2core_7_win64.dll` never
  loads into the window's process and a crash there cannot take the window down. A progress bar follows its
  `progress <done> <total> <what>` lines; **Cancel** is `TerminateProcess` on that child only (the next run deletes its
  `.partial` files). Refused while a game started from this folder runs. The result line says how many pictures and MB,
  and that edited pictures were kept; `launcher.log` gets one `textures=done|failed|cancelled exit=.. sets=.. skipped=..
  written=.. kept=.. bytes=.. ms=..` line.
* **Open folder** creates the folder when missing and opens it; **Check my edits** scans it on a worker thread (every
  edited picture decoded) and lists the edited folders, wrong sizes, unreadable files and unused names; **Change
  folder...** picks another folder (not a network path, not inside the game folder, Windows or Program Files), **Use the
  default folder** goes back. The status line comes from the folder's `.manifest.txt` and a hash of the editable pictures
  (worker thread, only when the Tools page is shown): "Not extracted yet", "Extracted <date>: 17 suit colours, 10 boot
  types", the edited folders, or "updated since the extraction" when ds.exe or the slot table changed.
* **Her boots** (round 6 T3; docs/real-partner-body.md section 30): two choices under the buttons, "Her own boots,
  painted" (default: her own model's boots on both screens, painted with the boot pictures of the guest's boot type) and
  "Sam's boots on her feet" (Sam's real boots of that type over her feet, v0.22). Written as `boots_look=own|prop` into
  every session.ini (Host, Join, Solo test, Debug tools only, both Local test files); the guest's choice is what both
  screens show (it travels in the textures LOOK).
* **Fragile in the private room** (round 11; docs/real-partner-body.md section 34): "Black suit" (default: her black
  Fragile Express suit while she is in the private room, on both screens, and her porter suit again when she leaves; she
  changes during the room's load, and Sam's clothes changes at the wardrobe inside the room do not change hers; the
  user's suit pictures are not seen on the black suit) or "Porter suit" (her porter suit there too, v0.25). Settings `"textures"."room"` = `black` / `suit`, written as
  `room_outfit=black|suit` into every session.ini the same way as `boots_look` (`RoomOutfitFromSettings`,
  launcher_core_tests).
* **Automatic extraction** (round 9; docs/textures.md "Get the pictures"): the real window (`ModelStart::
  auto_extract_textures`, set only by launcher_main.cpp; a model a test makes has it off unless the test turns it on on
  a temporary folder, as `AutoExtractModel` does) decides at most every 5 s from the folder's `.manifest.txt`
  (`core::DecideAutoExtract`): never extracted, an older `extract` version or another slot table starts the same child as
  Extract textures, in the background ("Extracting automatically", Cancel works); never while a game of this folder,
  Local test or a session runs (it waits), never in a OneDrive folder or one the mod cannot use, never with less than
  1.4 GB free on its drive, never over an index that does not read (damaged or a newer version's: the player's call; one
  another program holds for a moment is looked at again), and never in a folder it saw extracted that lost its
  extraction since (`"textures"."extracted"`; deleted to free space, a missing drive). The card says "by itself" only
  when it will run. Nothing waits for it: Host / Join / Local test start at any time (a game that starts first shows
  Fragile's own suit; the mod waits while `.extract.lock` is held, then shows the ready-made colour). A failure is one
  quiet line on the card and a record in the settings (`"textures"."auto": {"key": "<version>|<extract
  version>|<ds.exe stamp>|<folder>", "failures", "last_s", "error"}`): the next try 10 minutes later, then 1 hour, then
  none for that key until the button is pressed (it clears the record; its own failure counts as the first, its error
  shown once) or Stranded Together / the game / the folder changes. A run that left unpainted pictures behind (another
  program had them open) counts like a failure. A cancel (either kind) stops it until the launcher starts again (one line
  says so). Unticking **Extract automatically when needed** (`"auto_extract"`, default on) lets a run in progress finish
  (the card says so). `launcher.log`: `textures=auto-extract; reason=...`, `textures=auto-done|auto-failed|auto-cancelled
  exit=.. [incomplete=N] [; failures=N; error=...]` (one line per run); `textures=auto-failed; failures=N; error=...` only
  when the child could not even start.
* **READY-MADE COLOURS** (rounds 8 / 9): On (default) / Off, `"textures"."defaults"`; Off writes `textures_defaults=0` into
  every session.ini (Host, Join, Solo test, Debug tools only, both Local test files): an unpainted colour folder is then
  her own suit. With Off the card's status, intro, automatic success line and Check my edits say so instead of naming
  ready-made colours.
* Settings: `launcher-settings.json` `"textures": {"dir": "" (= <Documents>\Stranded Together\Textures, resolved with
  SHGetKnownFolderPath at use; <LocalAppData>\Stranded Together\Textures when Documents is inside OneDrive or not a local
  drive folder, so the game pictures are never uploaded; the card says why), "previews": true, "boots": "own" | "prop",
  "auto_extract": true, "defaults": true, "auto": {...}, "extracted": "<the folder last seen extracted, lower case>"}`. Nothing is created in Documents until an extraction (by hand
  or automatic) or Open is pressed.
* Every session.ini (Host, Join, Solo test, Debug tools only, both Local test files) gets `textures_dir=<the folder>`
  when the mod can use it (`TexturesDirForSession`); an unusable one (a network path) is left out and named on the card,
  so it never stops a session from starting. A picked folder inside OneDrive gets a warning on the card.
* In the game (round 6 T2, T3): the guest's mod reads that folder and puts the edited suit and boots pictures on
  Fragile, on both screens (docs/textures.md "See your pictures in the game", "Her boots"); the host's mod gets them over
  the link. Besides `boots_look` and `textures_defaults=0` (READY-MADE COLOURS Off) the launcher writes no other texture key: the mod's defaults are `fragile_textures=1`, `textures_send=1`, `textures_receive=1`,
  `textures_hot_reload=1` and `fragile_suit_colour=0` (the v0.23 tint, now only a fallback; add the keys by hand to
  change them). The card has no checkboxes for them yet.

## In game

While the game starts or runs, the In game page polls `link-status.json`
(2 Hz) and shows the state, partner, ping, route (Steam relay / Steam direct /
LAN) and whether the partner's character is visible. "Cancel" works until the
game process exists.

## Updates

The launcher updates itself and the mod from GitHub Releases
(`native/launcher/core/core_update.*`, adapted from DDT's; releases are made
by `tools\release.ps1`, see [releasing.md](releasing.md)).

**Check.** Once per launch, on the first tick in a game folder, unless About >
"Check for updates when the launcher starts" is off (`auto_update_check` in
`launcher-settings.json`, default on); and on About > **Check for updates**.
It reads `https://api.github.com/repos/TrollTaylor/stranded-together/releases?per_page=20`
(`ParseReleasesFeed`) and picks the highest SemVer `tag_name` that is newer
than this launcher's version (`0.1.0+abc1234` compares as `0.1.0`), skipping
drafts, prereleases (and `-rc` style tags), and releases without exactly one
uploaded asset named `StrandedTogether-<version>.zip` whose
`browser_download_url` is `https://github.com/TrollTaylor/stranded-together/releases/download/<tag>/<name>`.
Source zips, `zipball_url` and any other asset are never taken. The asset's
`size` and `digest` (`sha256:...`) are kept for the download check.

**Banner.** Play shows a card on top (`ui::UpdateBannerFor`): "Update
available: version X" with the first lines of the release notes, **Release
notes** (the release page) and **Update now**; a progress bar while it
downloads; a spinner while it installs; "Version X was not installed" with
the reason and **Try again**; "Updated to version X" in the new window. A
failed check or "You have the latest version" only shows on About.

**Update now** (`RealModel::start_update`, on its own thread):

1. Refused with a sentence while `ds.exe` runs from the folder or a session
   is starting or running ("Quit DEATH STRANDING first...").
2. Downloads to `stranded_together\update.zip` (at most the feed's size, 256 MB),
   then checks the size and GitHub's SHA-256 digest.
3. `ApplyUpdate` checks the zip (`VerifyUpdateZip`): it opens, has at most
   64 entries, only `StrandedTogether.exe`, `winhttp.dll` and files under
   `stranded_together/` (never `ds.exe` or another game file, never a file
   the launcher or mod writes: `session.ini`, settings, logs...), its
   `package.json` is ours with the release's version, and its `files[]` lists
   every other entry exactly once with a matching SHA-256 (and size);
   `winhttp.dll` must be the Stranded Together proxy, the exe a PE.
4. Refused when `winhttp.dll` in the folder is another program's (it is never
   replaced). A mod switched off stays off: the new DLL becomes
   `winhttp.dll.disabled`.
5. Every file is written next to its target as `<file>.st-new`; then each
   old file is moved aside (`StrandedTogether.exe` -> `StrandedTogether.exe.old`,
   which works while it runs; others -> `<file>.st-old`) and the new one moved
   in. `ds.exe` is checked once more right before. Any failed move puts every
   old file back.
6. The new `StrandedTogether.exe --after-update <pid>` is started
   (`StartSuccessor`) and must set the event `Local\StrandedTogether-update-<pid>`
   within 20 s; if it exits first, or does not answer in time (it is then
   ended, so its exe can be replaced), the update is rolled back (the old exe
   comes back from `.old`) and the player gets "your current version was put back".
   While the update downloads or installs, Host, Join, Solo test and the mod
   switch are refused ("An update is being installed...").
7. The old window closes (`ui::CloseForUpdate`). The new one signals, waits
   up to 15 s for the old process to exit (ends it if it hangs), claims the
   folder's single instance, deletes `StrandedTogether.exe.old` (retrying for
   5 s) and says "Updated to version X".

Every start also deletes a leftover `StrandedTogether.exe.old` and repairs an
update that was killed half way (`CleanUpdateLeftovers`: `*.st-new` deleted,
`*.st-old` moved back when its file is missing). `launcher-settings.json`,
logs, `session*.ini` and anything else in `stranded_together\` that the zip
does not carry are left alone. Each step is one `update=...` line in
`launcher.log`; Collect logs' `summary.txt` has `update=<status>`.

**WinHTTP without importing it.** The launcher sits next to the mod's
`winhttp.dll` proxy, so `core_update.cpp` never links `winhttp.lib`: it
includes `<winhttp.h>` for types only, loads System32's copy with
`LoadLibraryExW(L"winhttp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)`,
refuses the module unless `GetModuleFileNameW` is `<System32>\winhttp.dll`
(a module of that name loaded from elsewhere would be returned instead), and
takes the eleven functions it needs with `GetProcAddress`. Requests use the
system proxy settings, follow redirects (a release asset redirects to
GitHub's download host) but never from https to http, send
`User-Agent: StrandedTogether-Launcher/<version>`, and time out after 10-30 s.

**Developer flags.** `--update-feed <url>` reads the releases from a loopback
feed (`http(s)://127.0.0.1` or `localhost` only; then download URLs must be
loopback too) and checks on start whatever the setting says;
`--update-now` (with `--update-feed`) installs a found update at once. The
restarted launcher gets `--update-feed` again but not `--update-now`.
[releasing.md](releasing.md#testing-the-updater-without-github) has the recipe.

## The contract with the mod

### `stranded_together\session.ini` (launcher -> mod)

Written before the game starts. **Without the file the mod stays idle and the
game runs vanilla.** Every launch writes `one_shot=1`: the mod renames the
file to `session.last.ini` as soon as it has read it, so starting the game
from Steam afterwards runs it unmodded even if the launcher never cleans up.
An unread file is deleted after the game exits (or after Cancel / End
session / Clear session). Plain `key=value` lines, LF, the first line a `#`
comment starting `# Generated by Stranded Together` (that header is how
cleanup recognises the file as ours, besides the recorded hash).

```
# Generated by Stranded Together. The mod renames it to session.last.ini once read; without this file the game runs unmodded.
role=host|guest|echo|solo     solo = Debug tools only
transport=steam|udp
peer_steamid=<SteamID64>        guest only (the host's id from the code)
secret=<20 Crockford base32>    host: new; guest: from the code; echo / solo: absent
udp_peer=<ipv4>                 udp only
udp_port_local=<1..65535>       udp only
udp_port_peer=<1..65535>        udp only
send_hz=30                      1..120          (Debug page)
interp_delay_ms=100             0..1000         (Debug page)
echo_delay_s=2                  0..10, the mod's range (Debug page)
echo_offset_m=1.5               0..20           (Debug page)
partner_activate=1              wake the partner clone (Debug page)
verbose=0                       (Debug page)
debug_menu=1                    the in-game debug menu (Debug page)
debug_menu_key=F9               F1..F12 (Debug page)
dev_tools=1                     only when the Debug page's Dev tools is ticked: the debug menu's Dev tools tab
one_shot=1                      always: the mod renames the file to session.last.ini once read
name=<display name>             optional; printable ASCII, no # ; = quotes, <= 32 chars
sandbox_saves=<name>            Debug > Test saves: the game runs on stranded_together\sandbox\<name>
sandbox_foreign_saves=1         with sandbox_saves: skip ds.exe's save-owner check (after the redirect self-test)
appdir_settings=1               local test and Join: the game folder's settings.cfg -> the sandbox's (Join: coop-guest's copy,
                                seeded once from the game folder's file)
second_instance=1               local test, second game: its single-instance mutex is renamed
host_save=1                     the host-held save session (every Join; Host with Debug "Host holds the save", default on;
                                docs/coop-session.md). A guest with it always has sandbox_saves=coop-guest and
                                sandbox_foreign_saves=1 (the writer refuses it otherwise; the mod ends any guest in
                                DllMain without a confirmed redirect, whatever host_save says: exit 0x53540006,
                                sandbox-refused.txt). A guest without host_save=1 gets host_save=0 written (the local
                                test's old mode): the mod takes a guest file without the key for host_save=1. The
                                launcher never writes the mod's test key coop_test_build=<text> (hidden runs only: a
                                fake game build for the version check; ignored outside automation=1)
local_input=host|host_pad|guest local test: input split, keeps running unfocused
local_window=left|right         local test: the window takes that half of the monitor
mouse_lock=1                    local test, Debug "Lock the mouse to the focused game window" (default on; written only when
                                set, 0/1 only): the cursor stays in the game window in front, F10 switches game
world_sync=1|0                  shared structures, ziplines, ladders and climbing ropes (docs/world-sync.md): Debug "Share
                                structures, ladders, ropes and ziplines" (`"share_world"`, default on, CO-OP SAVE, only with Host holds the save)
                                for Host, Join and both Local test files; with host_save=1 the line is always written
                                (world_sync=0 when off: the mod's own default is on with host_save=1; both games must agree)
boots_look=own|prop             her boots (round 6 T3, the Tools card's choice; "textures"."boots"): her own boots painted
                                (own, the mod's default) or Sam's boots on her feet (prop); every session and both Local test
                                files; parsed strictly (own / prop)
textures_defaults=0             Fragile's ready-made colours off (round 9, the Tools card's READY-MADE COLOURS: Off;
                                "textures"."defaults"): written only when off (the mod's default is on); every session and both
                                Local test files; parsed strictly (0 / 1)
textures_dir=<folder>           Fragile's textures (docs/textures.md): the Tools card's folder (default <Documents>\Stranded
                                Together\Textures, <LocalAppData>\... when OneDrive syncs Documents), every session and both Local test files; parsed strictly (a full drive
                                path, no control characters). The mod reads it for Fragile's edited suit (round 6 T2) and
                                never writes there (its cache is its own cache\built-textures); a folder the mod cannot use
                                (a network path) is left out, never an error; hidden runs drop it (a run with a `textures` line gets
                                its own <run>\textures instead)
frame_cap=60                    local test: at most that many frames per second (the Frame rate choice: 30 / 60 (default) /
                                120; not written for Uncapped, where the game's own limit of 240 in settings.cfg holds)
my_character=<key>              the character the other player sees you as: an offered body_table key, the player's pick on
                                Host or Join (any offered body; Recommended: sam, fragile_suit, porter);
                                always written for a host (sam when nothing was picked); both players may pick the same.
                                Cutscenes always show Sam on both screens, whatever it says
partner_body=real|holo          how the partner is drawn on this screen (Debug page; default real)
self_character=1                you see yourself as my_character too (Debug page; any role, never for sam)
self_voice=auto|sam             auto: Sam's voice is muted on your game when your character is not Sam (Debug page "Mute Sam's
                                voice when you are not Sam", default on; unticked writes sam; always written). The mod also
                                takes mute (a test value); a missing key keeps Sam's voice. docs/audio-research.md Phase 1
voice_sync=1                    each player hears the other's voice (Debug page "Hear your partner's voice", default on;
                                written only when ticked, the mod's default is off). docs/audio-research.md Phase 2
voice_subtitles=1               your partner's lines show in the game's own subtitles as "Name: ..." (Debug page "Show your
                                partner's lines as subtitles (with their name)", default on, shown only while "Hear your
                                partner's voice" is ticked; written together with voice_sync=1; unticked, or the voice off,
                                writes nothing and the mod's default 0 applies: no partner subtitles)
sound_sync=1                    each player hears the other's footsteps, foley, cargo and weapon sounds (Debug page "Hear
                                your partner's footsteps and sounds", default on; written only when ticked, the mod's
                                default is off). The mod also reads sound_steps=0|1 (not written: 1, footsteps by
                                position). docs/audio-research.md Phase 3
partner_volume=0..100           the partner's footsteps and sounds at this percent (Debug page slider "PARTNER SOUND
                                VOLUME"; written only with sound_sync=1 and below 100; the writer refuses values outside
                                0..100; the mod's default is 100). docs/audio-research.md section 17.3
name_tags=0                     no name tags (Debug page; written only when unticked, the mod's default is on)
partner_collision=0             you can walk through your partner (Debug page; written only when unticked, default on)
partner_vehicle_damage=0        your partner's vehicles never hurt or knock down YOUR Sam (Debug page "Partner's vehicles can
                                knock me down"; written only when unticked, the mod's default is on; with vehicle_sync=5;
                                docs/real-partner-body.md section 25)
shots_sync=0                    your partner's gunfire is not shown on YOUR screen (Debug page "Show my partner's gunfire";
                                written only when unticked, the mod's default is on; docs/enemy-sync.md 7.5). The mod also
                                reads shots_muzzle, shots_sound, shots_friendly_fire (a dev override only: dev_tools=1 or a
                                hidden run), shots_npc_drop, shots_hit_drop and shots_bt_drop (not written)
friendly_fire=1                 the HOST's friendly-fire rule (Play > Host and the Local test card "Friendly fire", default
                                off; written for a host only, never for a guest or Solo test; parsed strictly: 0 or 1). The
                                host's game sends it in CAPS3 and the guest's game follows it; a guest's own key is ignored.
                                The mod also reads ff_melee (not written; default 1: the melee / tackle / cargo / blast
                                relay with the rule on). docs/coop-session.md "Friendly fire"
ride_together=0                 no riding together on this game (mod key only; default on; section 24)
guest_stats=0                   split screen's player 2: this game reaches no Steam achievements or statistics
fun_<mode>=1                    a Fun mode that is on, then fun_<mode>_<option>=<n> for each of its options
                                (native/mod/fun_table.cpp). A host only
fun_expected=<bits>             a guest: the modes to be ready for at the start, nothing is on by it. On the host's own PC
                                (split screen, Local test) the modes his file has on, for Join every mode; never for a visit
split_player=1|2                split screen (native/mod/split_rules.hpp): player 1 is the host, 2 the guest. With it:
split_rect=x,y,w,h              the window, in physical pixels of the whole desktop
split_input=kbm|pad             what this player uses, and
split_pad=none|xinput:0..3|ps:0..3   the controller at the start
split_volume=0..100             this game's sound in percent
split_audio=<device id>         the output device this game plays on (IMMDevice id; not written: the Windows default)
split_audio_peer=<device id>    the other game's, so that both know whether they share one device
split_control=<8 hex digits>    the name of the shared block for changes while the games run
split_settings=1                player 1 only: the game's settings.cfg is stranded_together\split\host-settings.cfg
carrier_ride=1                  one rides a floating carrier while the other pulls it (mod key only, not written by the
                                launcher; default 0 until a ride passes in game; both games, with carrier_sync=1 and
                                host_save=1). docs/coop-session.md "Carrier ride"
cut_pull_max_m=0                a partner's cutscene pulls this game's Sam from any distance, as before GitHub issue #27
                                (mod key only, not written by the launcher; default 120 m). The same issue's cut_short_s=0
                                (default 15 s: a shorter cutscene moves nobody), move_room_guard=0 (default 1: no automatic
                                move near a private room or safe house), story_follow_near_m=0 (default 30 m) and
                                move_fade=0 (default 1: the game's own fade over a move) are mod keys only too; the Local
                                test runs their defaults. docs/coop-session.md "Fewer teleports (issue #27)". The private
                                room together's keys (cut_room_together, cut_room_exit, cut_room_return) are gone.
enemy_sync=0                    no shared enemies (mod key only, not written by the launcher; default on with host_save=1
                                since round 16b, which the Local test and "Host holds the save" write; docs/enemy-sync.md 8)
partner_gear=0                  no backpack or cargo on the bodies, none sent (mod key only, not written by the launcher; default on)
guest_cosmetics=0               a host_save=1 guest no longer gets her own glasses / cap colours, suit colour and worn cap or
                                glasses back after a load of the host's save (GitHub issue #29; mod key only, not written by
                                the launcher; default 1; 2 logs the difference only). docs/coop-session.md "Her own
                                cosmetics across loads"
smooth_pose=0                   the bodies keep the game's 60 Hz updates (v0.7; mod key only, not written by the launcher; default on)
partner_collision_height=0      the partner's capsule at Sam's own 1.65 m, climbable as in v0.7 (mod key only; default 4.0 m: no climbing)
name_tag_font=default           name tags in Segoe UI instead of the game's menu font (mod key only; default game)
self_headgear=0                 the self view's cap and glasses go back to v0.11's head lift (mod key only; default on:
                                an offset per item for Fragile's head; docs/real-partner-body.md section 20)
self_feet_hide=0                the self view keeps the character's own feet under the equipped boots (mod key only;
                                default on; section 21)
boots_sync=0                    the equipped boots are not sent or drawn on the partner (mod key only; default on; section 21)
vehicle_sync=0|1|2|3|4|5        the partner's vehicle (mod key only). Default with host_save=1: 5 ("real", section 23):
                                every vehicle is one real game vehicle in both worlds, no copies (off with a one-line
                                reason when its byte checks fail: then 1). Default otherwise 1: solid trike and truck
                                copies with the partner's paint and packs, their collision off on each copy (you walk
                                and drive through them), no roadster and no hologram (decision D2-1); 2 the same; 3 all
                                three as holograms (opt-in); 4 the roadster's hologram only (opt-in); 0 nothing read,
                                sent or spawned; a parked vehicle stays shown while its driver is within 250 m of it;
                                sections 22.11, 22.13, 23)
vehicle_real_native=1           vehicle_sync=5 only (mod key only; default 0): the real follower vehicle's lamps and engine /
                                road sounds are the game's own only; 0 keeps the v0.14 lamp writes and the STA1
                                vehicle-sound mirror on the real vehicle until a hidden run proves the native ones
                                (section 23.16)
vehicle_overlap_hide=0          the partner's vehicle copy stays shown where your own vehicle of the same kind stands (mod
                                key only; default on: hidden there until it moves away; section 22)
vehicle_look=0                  the partner's vehicle copy keeps its own look and carries no cargo (mod key only; default
                                on: on the solid trike / truck copies the partner vehicle's paint, gold / silver / broken
                                / ride-type variations, wear (rust), lamps and battery gauge; on every copy, holograms
                                too, the cargo on it as case props; 0 turns all of it off, sent and shown;
                                sections 22.7, 22.12, 22.13)
vehicle_packs=0                 no battery / defense packs on the partner's solid vehicle copy (mod key only; default on;
                                not with vehicle_sync=3; section 22.7)
vehicle_sound=0                 the partner's vehicle sounds (engine, road noise...) are not sent or played (mod key only;
                                default on, with sound_sync=1; section 22.9)
```

`my_character` is written for every host (his pick, `sam` when none) and otherwise only when
set; `MakeSessionIniText` refuses a key that is not an offered body (exact spelling), for the host
too, and a `partner_body` other than `real` or `holo`. `self_character=1` is written for any role
(host or guest) whose `my_character` is set and is not `sam`, and only when the Debug option is on and
Partner body is Real character (`core::ApplyDebugOptions`); the mod treats a missing key as off.

`max_players` (2 to 8, `core::kMaxSessionPlayers`) is written only for a host and only above 2; `instance_number=3` only with `second_instance`
(the Local test's third game). `host_save=1` is written only for a host or a guest; a guest's needs
`sandbox_saves=coop-guest` (or `split-guest`, split screen's player 2, or `local-guest` / `local-guest2`, the local test's guest games: `core::IsHostSaveGuestSandbox`) and `sandbox_foreign_saves=1` in the same file
(`MakeSessionIniText` refuses anything else, and `host_save` for echo or solo). A guest without it gets an explicit
`host_save=0` (round 33: the mod reads a guest file without the key as `host_save=1`). `--write-session` follows the
Debug option for a host (no backup); a join always seeds `coop-guest` first and writes `host_save=1` with
`appdir_settings=1`, as Join does.
The sandbox keys are written only together (`MakeSessionIniText` refuses `second_instance`,
`appdir_settings` or `sandbox_foreign_saves` without `sandbox_saves`, a name that is not
`[A-Za-z0-9_-]{1,40}`, other `local_input`/`local_window` values, `frame_cap` outside 15..240).
The local test's files are `stranded_together\instances\host|guest\session.ini` (the games get
`ST_INSTANCE_DIR=instances\host|guest`), never `stranded_together\session.ini`.

Friendly visits (docs/coop-session.md "Friendly visits"): the mod reads `visits`, `visit`, `visit_len_s`,
`visit_cooldown_s`, `visit_ep_max`, `visit_blocked`, `visit_lobby` and (hidden runs only) `visit_test_broker`. The
launcher writes them only for these two (a missing key is off, so every other file stays byte for byte as before; the Local
test never writes them):

* Play > Host with "Allow friendly visitors" ticked (DebugOptions `allow_visitors`, launcher-settings.json
  "debug"."allow_visitors", off by default), Host holds the save on and the Steam transport: `visits=1`,
  `visit_len_s=<visit_minutes * 60>` (10 / 20 / 30 / 60 min, "visit_minutes"), `visit_lobby=1`, `visit_blocked` when set.
* Play > Join, "Visit someone" (`LauncherModel::visit`): role=guest on the coop-guest sandbox exactly like Join
  (`PrepareCoopGuest`: host_save=1, sandbox_saves=coop-guest, sandbox_foreign_saves=1), transport steam, NO secret and NO
  peer_steamid, `visit=1`, `visit_ep_max` (the "Hosts up to" pick, "visit_ep_max", 1..15), `visit_lobby=1`,
  `visit_blocked`. Refused in LAN mode, without Steam, and (review, round 11) while "Hosts up to" still says "Choose your
  episode" (`core::VisitEpisodeProblem`: the launcher cannot read the visitor's own episode, and "any episode" by default made
  the spoiler filter do nothing; `st_launcher_core_tests` VisitEpisodePick).
* The notes (review, round 11): "Allow friendly visitors" says a friend's code does not work while a visitor is in the world
  (untick it when a friend is about to join); the note for 3 and more players says that this has not been tested over Steam;
  the Local test's "A second guest" says that voice and sounds stay with the host and the first guest.

`MakeSessionIniText` refuses: `visits` without a host with host_save, `visit_len_s` outside 30..7200, `visit` on anything but
a host_save guest on the coop-guest (or local-guest) redirect with sandbox_foreign_saves (no visit without the redirect),
`visit_ep_max` outside 0..15 or without `visit`, `visit_lobby` / `visit_blocked` without either, a block list that is not
individual SteamID64s separated by single commas (32 at most; `NormalizeVisitBlockList` makes the typed form canonical). A
Steam guest still needs `peer_steamid` and a secret unless it is a visitor. The block list field and the tally (counted
from `stranded_together\visit-tally.txt`, which the mod appends one line to per finished visit) are on both pages.
`st_launcher_core_tests` VisitSettings covers the settings round trip, the writer, the parser and each refusal.

The `guest_stats`, `fun_` and `split_` lines come last and only when set, so a file without them is the same, byte for byte, as
one of v1.0.18. (Join's file always has one, `fun_expected`.) `MakeSessionIniText` refuses: `fun_` keys for anything but a host, a key or value the table does not have, an
option without its mode, a mode that is not for this number of players, two modes that exclude each other, `fun_expected` for anything
but a guest, or on a visit; `split_` keys without `split_player`, without `split_control`, on another connection than udp to 127.0.0.1,
without `host_save`, with `local_input` / `local_window`, `split_settings` on a redirected game, and a split guest without
`second_instance` and `appdir_settings`.

`core::MakeSessionIniText` validates every field (canonical secret, individual
SteamID64, canonical IPv4, port ranges) and `core::ParseSessionIniText` reads
it back (used by the tests and to show the host's code again after the window
was reopened). This matches `native/mod/config.cpp` `LoadConfig` (same keys,
`#`/`;` comments, BOM tolerated). A file without `one_shot` (hand-written,
`tools\deploy.ps1 -Session`) is read on every start; `ParseSessionIniText`
reads it back with `one_shot=false`. The launcher's text was fed to the mod's
real `LoadConfig` in a scratch harness: every key known, values as written,
the file renamed.

### `stranded_together\link-status.json` (mod -> launcher)

Written by the mod about once a second:

```json
{"v":1,"pid":1234,"state":"connected","transport":"steam","route":"relay","peer":"Sam",
 "rtt_ms":48,"remote":"visible","reason":"","code":"DST1-...","time_utc":"2026-11-15T12:00:00Z"}
```

* `state`: `idle|listening|waiting|connecting|handshake|connected|reconnecting|lost|rejected|error`
  * Also accepted, because the current mod writes them:
    * `off` / `disabled`: the link has not started. With a `reason`, the page says "Co-op did not start".
    * `echo`: in echo role the page only reads `remote`.
* `peer`: the mod writes `steam:<SteamID64>` or `ip:port`. The page shows a Steam peer as
  "Steam player ...1234", so the full SteamID never appears on screen.
* `remote`: `none|spawning|visible|failed`
* Anything that is not `"v":1` with a `state` is ignored.
* **Stale** when `time_utc` is more than 15 s old or `pid` is not running: the
  page then says "The game is not responding" (no ping, not connected).
* `reason` is shown as-is in lost/rejected/error/reconnecting sentences.
* While the game is still starting, a stale or foreign status is ignored.
* The launcher never reads `code` (it has its own); Collect logs redacts it.

`core::StatusViewOf(status, fresh, role)` turns one status into the headline,
detail and tone (pure, unit-tested; the mock model uses it too, so the
screenshots show the real wording).

### Session lifecycle (`stranded_together\session-record.json`)

The DDT pattern, slimmed: the record (`v:1`, product
`stranded-together-session`, `session_id`, `active`, `role`, `transport`,
`ini_sha256`, launcher and helper pid + start time) is written **before**
`session.ini`, everything under the per-folder mutex
`Local\stranded-together-play-<16 hex of SHA-256(upper-case game path)>`.

* **Activate** refuses while `ds.exe` runs from the folder, or while another
  live window/helper owns an active session, or when a `session.ini` that is
  not ours exists.
* **Cleanup** never runs while `ds.exe` runs from the folder. It deletes
  `session.ini` only when its hash matches the record or it carries our header
  (a hand-written file is left alone and reported), deletes `link-status.json`
  when its writer is gone, and marks the record inactive.
* **Helper**: after a successful activation the launcher starts itself hidden
  as `StrandedTogether.exe --watch <session_id>` (`CREATE_NO_WINDOW`,
  breakaway from the job). It waits for `ds.exe`, waits for it to exit (a
  restart within 8 s counts as the same game) and cleans up; if the game never
  starts it cleans up after 10 minutes. So closing the launcher window is safe.
* **The window** also cleans up when it sees the game exit (4 s), and on start
  it cleans up a leftover session whose game is not running and whose window
  and helper are gone (PC restarted, helper killed).
* After a one-shot launch the host's code for a reopened window is read from
  `session.last.ini` (only when its hash is the recorded one).
* **Tools > End session** does the same cleanup on request (not while the game
  runs).

Logs: `stranded_together\launcher.log` (redacted: no codes, secrets, SteamIDs,
user names or paths; rotated at 1 MB to `launcher.old.log`).
**Collect logs** (Tools; round 49 M15 G132, DDT style) makes
`stranded-together-logs-<host|guest|local|split|none>-<stamp>.zip` on the Desktop (Documents when there is no Desktop),
shows the path and opens Explorer on it (`core::CollectLogs`). In a folder of the same name:

* `mod/`: `stranded_together.log` (its last 8 MB) and the rotated `.prev`, `.prev2`, `.prev3` logs, `session.ini`,
  `session.last.ini`, `link-status.json`, `session-record.json`, `package.json`, `launcher-settings.json`,
  `join-request.txt`, `sandbox-*.txt`, `launcher.log`, `launcher.old.log`; `instances/host/`, `instances/guest/`: the
  same for the Local test's two games, `instances/split-guest/` for split screen's player 2; `*/crash/crash-*.txt`: the mod's minidump notes;
* `game/error.txt` (the game's crash report) and `game/settings.cfg`;
* `manifest.txt`: the installed mod files with size and SHA-256 against `package.json`, ds.exe and steam_api64.dll
  against the tested hashes; `saves.txt`: the guest sandbox's save list (names and sizes only);
* `summary.txt`: role, launcher and package versions, Windows, GPU, Steam running (steam.exe) and signed in, the newest
  crash evidence, the partner's `[session] peer:` lines, the minidumps, what was included and what was missing.

Every text goes through the same redaction (`core::Redact` + `RedactWords` with the Windows user name): SteamIDs keep
`7656119` and the last 4 digits (765612... accounts too), Steam account numbers (the SteamID3: `userdata\<n>`,
the save folder's `DeathStrandingDC\<n>`, the mod log's `Steam account <n>` / `(account <n>`; review M15), `X:\Users\<user>`, join codes
(`DST1-<redacted>`), secrets, invites, public IPv4 addresses (`a.b.x.x`, anywhere in the text) and e-mail addresses; this
covers breakpad's `Steam_SetMinidumpSteamID: Caching Steam ID:` line, crash text, the launcher log, session.ini and
join-request.txt. Minidumps (`crash-*.dmp`, the game folder's `*.dmp`) are binary and may hold identifiers: always listed,
packed (the newest 3, at most 256 MB) only when **Include crash dumps (may hold IDs)** is ticked (default off).

**After a crash**: on the next start (and while the game is closed) a new non-test, non-empty mod minidump or a newer
`error.txt` shows a card on the Play page once: "DEATH STRANDING crashed (...). Press Collect logs ..." with **Collect
logs** and **Dismiss** (`launcher-settings.json crash_seen_ms`).

**Without the launcher**: `stranded_together\Collect-Logs.bat` (runs `Collect-Logs.ps1`: Windows PowerShell 5.1, ASCII,
CRLF; `-IncludeDumps`, `-OutputDirectory <dir>`) makes the same zip with the same redaction. Both ship in the package
under `stranded_together\` (the updater takes only the exe, the dll and `stranded_together/*` from a release zip; the rotated
logs, `crash/` and `instances/` count as files the mod writes, never from a zip).

## DLL-search hazard (the launcher lives next to the mod's winhttp.dll)

`ds.exe` loads `winhttp.dll` from its folder; so would any program in that
folder that imports winhttp (winhttp is not a KnownDLL). The launcher
therefore:

* does **not import WINHTTP.dll** at all: the updater loads System32's copy
  explicitly ([Updates](#updates));
* links with `/DEPENDENTLOADFLAG:0x800` (static imports resolved from
  System32 only; this also keeps the game's own `d3dcompiler_47.dll` out);
* calls `SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32)` first thing in
  `wWinMain` (later `LoadLibrary`/COM loads).

The ctest `st_launcher_no_winhttp_import` (`st_launcher_update_tests
--check-imports StrandedTogether.exe`) reads the built exe's import and
delay-import tables and its load config: no `winhttp*`, and
`DependentLoadFlags` = `0x0800`. Today's imports: d3d11, D3DCOMPILER_47,
dwmapi, ole32, SHELL32, USER32, GDI32, ADVAPI32, bcrypt, KERNEL32, IMM32.
An end-to-end self-update was run with an invalid `winhttp.dll` (a few bytes
that only pass the "ours" byte test) next to the exe: the launcher checked,
downloaded, installed, restarted and never loaded it.

## Command line

```
StrandedTogether.exe                      the window (real model)
  --mock [--mock-scenario <name>]         simulated model: ready | wrong-folder | not-installed |
                                          untested-version | steam-offline | partner-drops |
                                          dev-build | mod-mismatch | mod-foreign | mod-disabled |
                                          update-available (Update now simulates download/install)
  --scale <f>                             force a UI scale
  --selftest                              built-in checks (exit 0 = passed); reports, but does not
                                          fail on, a folder without ds.exe
  --screenshot-all <dir> [--scale 1]      render every page hidden and save PNGs (64 scenes)
    --window-size <w>x<h>                 with it: a larger window than 820x580, the default and smallest size
  --watch <session>                       the hidden helper
  --after-update <pid>                    (the updater) the new window waits for the old one to close
Developer only (no window, no Steam launch, no helper):
  --write-session host|join|echo|solo [--code <code>] [--transport steam|udp]
                  [--udp-peer <ip>] [--udp-port-local <n>] [--udp-port-peer <n>] [--game-dir <dir>]
  --write-session local-test --out <dir> [--game-dir <dir>]
  --write-session split --out <dir> [--game-dir <dir>]
  --end-session [--game-dir <dir>]
  --collect-logs [--out <dir>] [--game-dir <dir>] [--include-dumps]
                                          the Collect logs zip (default: the Desktop); prints its path and entries
  --update-feed <url> [--update-now]      releases from a loopback test feed; install at once
Fragile's textures (no window; the Tools card runs the first as its child):
  --extract-textures --out <dir> [--game-dir <dir>] [--no-previews]
                  [--allow-out-under <dir>] [--cancel-after-sets <n>]
  --check-textures --out <dir>
```

`--extract-textures` reads the game's archives read-only and writes only under `--out`, which must be the folder the
launcher's settings name; tests and the hidden check pass `--allow-out-under <dir>` instead (the out folder inside it,
never the user's Documents, Desktop, Pictures, OneDrive or the profile outside the temp folder). Exit 0 with a `done`
line, 1 with an `error <sentence>` line, 3 for the test hook `--cancel-after-sets`. docs/textures.md "For developers".

`--write-session` is meant for testing the mod without the window: it writes
`session.ini` (and the record) exactly as the buttons do, with the Debug
page's saved options and `one_shot=1`, prints the host code, and leaves the
file until the game reads it, `--end-session` or the next launcher start with
the game closed. `--selftest` also reports the mod state and `package.json`.

`--write-session local-test --out <dir> [--second-guest]` writes the local two-player test's `host.ini` and `guest.ini`
(with `--second-guest` also `guest2.ini` and the host's `max_players=3`; only the flag decides, never the stored card
option, so two-game hidden runs stay two-game) into `<dir>`
only (never into the game folder, nothing seeded, no game started): `core::MakeLocalTestInis` + `MakeSessionIniText`
with the Debug options and test-save picks read (read only) from that game folder's `launcher-settings.json`, the
launcher's defaults without one (`core::RunWriteLocalTestIni`). The hidden test environment plays exactly these files
(docs/hidden-testing.md "The launcher's own session.ini").

`--write-session split --out <dir>` does the same for split screen: `host.ini`, `guest.ini`, `host-settings.cfg` and
`guest-settings.cfg` for this PC's screens and the stored choices (`core::MakeSplitInis`, `core::RunWriteSplitIni`).

## Build and tests

`cmake/launcher.cmake` (included by the root `CMakeLists.txt`):

* `st_imgui` (static): Dear ImGui 1.92.6 + Win32/DX11 backends, `third_party/imgui` (MIT, see `UPSTREAM.txt`).
* `st_launcher_core` (static): the launcher core (with `core_update`), join code, UI logic, mock model and entries. Links `st_net` for the DST1 code (only `steam_join_code` and `link_crypto` objects are pulled in); never `winhttp.lib`.
* `st_launcher` (WIN32 exe, `OUTPUT_NAME StrandedTogether`), `/W4 /WX /utf-8 /permissive-`.
* Tests: `st_launcher_core_tests` (join code round trip, session.ini text incl. `one_shot`/debug keys/`solo`/`my_character` (either role picks Sam or Fragile (porter suit): a Fragile host with the self view, a Sam guest, both the same)/`partner_body`/`voice_sync`/`sound_sync`/`partner_volume` (0..100, written only with sound_sync below 100)/`self_voice`
 (auto, sam, mute; anything else refused), the offered character list, status parse and view, Steam library parsing and game-folder discovery from a fake `SteamPath`, `package.json` parsing and every mod state, disable/enable, Debug options persistence, redaction, UI logic, a session activate/cleanup round trip and the real model on a temporary fake game folder with a fake Env: Debug tools only, Clear session, live log, crash report, package ok/mismatch/foreign, a window reopened after the mod consumed `session.ini`), `st_launcher_update_tests` (SemVer incl. prerelease order; the feed: drafts, prereleases, source-only releases, foreign or query URLs, two matching assets, digests, `/releases/latest`, loopback feeds; `VerifyUpdateZip`: wrong version, missing or unlisted files, hash mismatch, game or runtime files, a foreign DLL; `ApplyUpdate`: success, ds.exe running before and during, foreign DLL, a failed move half way, a failed restart, a fresh folder, a switched-off mod, leftovers; the real model on a fake feed and fake HTTP: once per launch, the setting, refused while the game runs, digest mismatch, offline, success with `--after-update <pid>`, the new window's cleanup, rollback, `--update-feed`/`--update-now`; the banner logic, command line and mock; the real WinHTTP client against an HTTP server on 127.0.0.1), `st_launcher_no_winhttp_import`, `st_launcher_selftest`, `st_launcher_screens` (fails on `imgui-error|FAIL:`), `st_launcher_assets_current` (`make_launcher_assets.py --check`).

```
cmake -S . -B build-launcher -G "Visual Studio 17 2022" -A x64
cmake --build build-launcher --config Release --target st_launcher st_launcher_core_tests st_launcher_update_tests
ctest --test-dir build-launcher -C Release -R st_launcher
```

### Logo and icon

`tools/launcher/make_launcher_assets.py` (Pillow) reads `docs/readme/logo.png`
and writes `native/launcher/resources/st_logo.png` (the emblem: pods and cable,
384 px wide) and `st_launcher.ico` (16-256 px). The black lettering of the logo
is invisible on the dark UI, so the script cuts the pods out by alpha: the
first of the alpha row runs (the lettering is the second). Icons of 48 px and
below show the left pod alone (the pair is a thin strip at that size). The
window draws the title "STRANDED TOGETHER" itself as spaced Segoe UI Light text
with faint drip lines, like the logo. `--check` compares pixels (tolerance 2).

## Reused from Diamond Dogs Together vs changed

| DDT | Here |
|---|---|
| `launcher_main.cpp` (window, DX11 + WARP, WIC logo, screenshot driver, DPI, dark title bar, single instance per folder, update hand-off) | Kept; rebranded; file dialogs and folder picker removed; `SetDefaultDllDirectories`; 820x580. |
| `launcher_theme.*` (widgets: Button, Segmented, RadioRow, Checkbox, ProgressBar, Spinner, StatusDot, cards, drawn icons) | Kept; Death Stranding palette (amber `#E8A33A` accent, LED blue `#5BB8FF` secondary, blue-grey panels); Bahnschrift titles; Segoe UI Light spaced title; icons `cable`, `echo`, `network`, `steam`, `stop`. |
| `launcher_app.*` | Same structure (sidebar, pages, cards, code card, join field, screenshot scenes); pages are Play (Host / Join / Split screen / Solo test + Advanced), In game, Fun, Tools, Debug, About. Character picker, HUD, Settings, saves, uninstall and local test removed; the update card on Play and the Updates section on About kept. |
| `launcher_parts.*`, `launcher_split_page.cpp`, `launcher_fun_page.cpp` | New here: the small pieces several pages use (messages, lists, sliders, tiles of one height), Play > Split screen, the Fun page. |
| `launcher_ui_logic.*` | Same ideas (page rules, join field, code split, ping tone, pacing, command line); new tabs, LAN checks, scenes, options. |
| `launcher_model.hpp`, `launcher_model_mock.*` | Trimmed interface; added install checks, transport/LAN, solo test, end session; mock builds its link view with the real `StatusViewOf`. |
| `launcher_join_code.*` | Same, on `stcoop::steam_code` (DST1, `+stranded_join`). |
| `launcher_entry.*` | `--watch`, `--write-session`, `--end-session`, `--selftest`, single instance, the new window's side of the update hand-off; local-test entries removed. |
| `core_util`, `core_json`, `core_env(_win32)`, `core_log`, `hash`, `file_io`, `crc32`, `inflate`, `zip` | Copied unchanged except the namespace (`ddt` -> `st`), comments and `ds.exe` as the game process. |
| `core_paths` | Same algorithm; DS constants, new file layout, `PlayMutexName` prefix. |
| `core_text` | Secret/SteamID/INI/redaction kept (DST1 and `+stranded_join` redaction, `secret=` redaction); lab.ini/coop.ini, MGSV sentences, missions and launch evidence replaced by `session.ini` and `StatusViewOf`. |
| `core_session` | Activate/cleanup/helper pattern kept on one file and a smaller record; save handoff, relaunch, marker and coop.ini removed. |
| `core_install` | The gate (hashes as warnings), `package.json` (simpler than DDT's: version, build id, file hashes) and the winhttp.dll check (ours / foreign / disabled), mod on/off, Steam account, settings and Collect logs (also `session.last.ini`, `package.json`, `error.txt`); no setup steps or uninstall. |
| `core_model` | Rewritten small (about 570 lines instead of 1,900) on the same patterns. |
| `core_update` | Same flow (feed, download, staged install with rollback, hand-off to the new exe); WinHTTP loaded from System32 instead of imported; an `HttpClient` seam; the zip verified against its `package.json` (every file) and the feed's digest; prereleases skipped; `.st-new`/`.st-old`; no GPL source-zip rules. |
| `core_saves`, `core_localtest*`, `qar`, `fpk`, `fox2`, `runtime_dat`, `ddt_datbuild`, assets | Dropped. |

### Screenshots

`st_launcher_screens` renders 64 scenes into `build-launcher\launcher-shots\`
(`01-play-host` ... `64-play-split-reconnecting`), among them `36-debug-test-saves`, `37-debug-local-test`,
`38-play-join-characters` (the character list open), `39-play-join-hologram` (the character row greyed out),
`47-play-host-fragile` (the Host tab with Fragile (porter suit) picked), `40-debug-options-characters`
(Debug > Options scrolled to PARTNER BODY; there is no "Allow other characters" box any more), `41-debug-options-coop`
(Debug > Options scrolled to CO-OP SAVE: "Host holds the save" and "Dev tools" ticked), `42-debug-local-test-off`
(the Local test card with "Host holds the save" off: its warning), `10-play-dev-build`,
`11-play-mod-mismatch`, `13-mod-foreign`, `14-mod-disabled`,
`20-ingame-solo`, `27-debug-options`, `28-debug-files`, `29-debug-in-game`,
and the updater's `31-play-update-available`, `32-play-update-downloading`,
`33-play-update-failed`, `34-play-updated` and `35-about-updates`. Split screen has `48-play-split` ... `56-play-split-ended`,
the Fun page `57-fun` ... `60-fun-in-game`, the player choice `61-play-host-players` and `62-play-host-players-many`, Reconnect player 2
`63-play-split-reconnect` and `64-play-split-reconnecting`.
A scene can scroll to a place on its page: `scene_scroll_` names a `ScrollHere` mark. Look at new pages with `--scale 1.5` and
with `--window-size 1280x800` too.

## Not done / not verified

* Not run against the real game: the end-to-end launch through Steam, the mod
  reading `session.ini` and writing `link-status.json` were not exercised (the
  mod was being written in parallel). The helper was verified with a stand-in
  `ds.exe` process in a scratch folder (it removed `session.ini` 8 s after that
  process exited); the window's own paths are covered by the fake-Env tests.
* The real window was not opened interactively; every page was checked from
  the hidden `--screenshot-all` render of the mock model.
* "Ours" for a DLL without `package.json` is a byte-pattern test (the
  proxy's forwarders plus the folder name), not a signature: a deliberately
  crafted DLL would pass it. With `package.json` the SHA-256 decides.
* The Debug page, mod on/off and the package checks were verified with the
  unit tests, the screenshots, `--selftest` / `--write-session` in a scratch
  game folder extracted from a real zip, and the mod's `LoadConfig` in a
  harness; not against the running game.
* No saves, uninstall, or Steam invites from the launcher (invites are the
  mod's job: `+stranded_join` connect strings are accepted when pasted).
* The updater was run end to end only against a loopback feed (a scratch
  game folder, a hand-made 0.1.1 zip, `--update-feed ... --update-now`: checked,
  downloaded, verified, installed, restarted, `.old` deleted); against GitHub
  only the check (the repository has no release yet). The first real release
  will be the first real download from GitHub's asset host.
