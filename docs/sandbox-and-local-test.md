# Test saves and the local two-player test

Two Debug tools of the launcher (**Debug > Test saves**), both built on the save redirect of
the hidden test runs ([hidden-testing.md](hidden-testing.md) "Saves"), now usable in normal,
visible play:

* **Test save**: play a save you picked once (a downloaded 100% save, a friend's save) on a
  copy. The game reads and writes only that copy; your own save folder is only read (your
  profile is copied in) and is hashed before and after.
* **Local two-player test**: two copies of `ds.exe` on this PC, host and guest, linked over UDP
  loopback, each on its own copy of the test save (or of your saves), like Diamond Dogs
  Together's two-window test ([ref-ddt/docs/single-pc-testing.md](../ref-ddt/docs/single-pc-testing.md)).

## Layout

```
<game>\stranded_together\sandbox\<name>\     a sandbox (name: test, local-host, local-guest)
    saves\                                     what the game sees as %LOCALAPPDATA%\KojimaProductions
        .st-redirect-probe                     the mod's self-test file (only a sandbox has it)
        DeathStrandingDC\<account>\profile\    YOUR profile (copied; profile.dat is bound to your account)
        DeathStrandingDC\<account>\autosaveN\  the test save's slots (autosave*/manualsave*/quicksave*)
        DeathStranding\<account>\transfer\
    settings.cfg                               the game folder's settings.cfg as the local-test games see it
    sandbox.json                               what it was seeded from
<game>\stranded_together\instances\host|guest\  per-game mod folder of the local test (ST_INSTANCE_DIR):
                                               session.ini, stranded_together.log, link-status.json
```

A test save folder may be laid out as `<folder>\DeathStrandingDC\<slots>` (the downloaded 100%
save), `<folder>\DeathStrandingDC\<account>\<slots>`, or be the `DeathStrandingDC` / account
folder itself (`core::CheckSeedFolder`). The sandbox is seeded on first use and keeps its
progress between games; **Reset test saves** deletes all three sandboxes (the next game seeds
them again). Picking another folder resets them too.

## The mod side (`native/mod/sandbox.*`, `automation.cpp` `EarlyInit`)

`session.ini` keys (written by the launcher only; one-shot like every launcher session):

| Key | Effect | Gate |
|---|---|---|
| `sandbox_saves=<name>` | DllMain installs the save redirect (the same 31 file-API hooks as hidden runs) with the scratch copy `stranded_together\sandbox\<name>\saves`; self-test through the hooks (`<real root>\.st-redirect-probe` must be answered from the sandbox) | `[A-Za-z0-9_-]{1,40}`; a missing seed, a failed hook or self-test: **the game ends in DllMain** (exit code `0x53540006`) and `<mod>\sandbox-refused.txt` says why |
| `sandbox_foreign_saves=1` | ds.exe's save-owner check is skipped (the 3 byte-checked `jne`->`jmp` of hidden-testing.md "Using another save") | only after the redirect self-test passed (`SandboxForeignAllowed`) |
| `appdir_settings=1` | `<game>\settings.cfg` (+ `settings.cfgtemp`, `settings.cfg.tmp`) is redirected to the sandbox's `settings.cfg` | needs a redirect |
| `second_instance=1` | CreateMutexA/W(Ex) hooked in this process: `DeathStrandingDCAppMutex` (CreateMutexA at 0x1417EAE1D; `exit(1)` on `ERROR_ALREADY_EXISTS` at 0x1417EAE96) becomes `DeathStrandingDCAppMutex-StrandedTogether-2`; self-tested | needs a redirect (two games never share one save tree) |
| `local_input=host\|host_pad\|guest` | the input split (below) | the overlay is installed for it |
| `local_window=left\|right` | the game window gets a title bar and the left / right half of its monitor | |
| `frame_cap=<15..240>` | the game thread waits once per presented frame (frame pump hook, `dllmain.cpp` `FrameCap`) | |

`sandbox::Decide`: no key -> nothing is installed (zero behaviour change); `automation=1` wins
(hidden runs keep their own rules); `second_instance`/`appdir_settings`/`sandbox_foreign_saves`
without a redirect -> refused. Any `role=guest` without a redirect -> refused (`Mode::refuse_host_save`, round 33:
the guest never has a save, whatever `host_save` says; the reason names `host_save`); a guest file without
`host_save` is read as `host_save=1` (`sandbox::EffectiveHostSave`; the host's default stays off), so the local test's
old mode writes `host_save=0` on its guest explicitly. A ds.exe started by `st_testenv_supervisor` must have an
automation or sandbox session: without one (a session.ini deleted between deploy and start) it
ends in DllMain instead of running on the real saves. The same for a game started with
`ST_INSTANCE_DIR` (the launcher's local test): no session.ini in its folder, or one without
`sandbox_saves=` / `automation=1` (`Mode::refuse_instance`) -> it ends in DllMain and
`sandbox-refused.txt` in its instance folder says why (its one-shot file was already used, or
ds.exe restarted itself).

Evidence in the log: `[sandbox] saves=redirected: ...`, `[sandbox] test save: the game reads and
writes only the sandbox copy`, `[sandbox] foreign saves: check bypassed at ...`,
`[mod] second instance: mutex=renamed (1 call(s) ...)`; `<mod>\sandbox-active.txt` (written in
DllMain).

**Per-game mod folder.** `ST_INSTANCE_DIR` (environment of the process; 1..3 plain components,
`sandbox::ValidInstanceDir`) moves session.ini, the log, link-status.json and the automation
channel to `stranded_together\<dir>`. Only the launcher's local test (`instances\host|guest`)
and the testenv supervisor (`automation\guest`) set it; a game started through Steam never has it.

### Input split and focus (`overlay_input.*` `LocalMode`)

| | host | host_pad | guest |
|---|---|---|---|
| keyboard + mouse | yes (when its window is in front) | yes | (its window still takes keys when you click it) |
| XInput pads | read as disconnected, no rumble | yes | yes |
| cursor clip / move | only while its window really is the foreground window | same | never |
| `GetForegroundWindow` | real | real | its own window (ds.exe clears its keyboard state otherwise) |
| `WM_ACTIVATEAPP(FALSE)` | handed on as TRUE | same | same |

ds.exe sets its app-active flag only from `WM_ACTIVATEAPP` and its pad reader ignores pads while
it is clear (hidden-testing.md "Pad input in gameplay"), so both games keep running and reading
their pads unfocused. Not isolated: PlayStation (HID) pads and Steam Input, which ds.exe reads
itself: such a pad drives both games.

### Split screen (`split_*`, v1.5.0; the game's side)

Two players on one PC, each in a game of his own (`split_rules.hpp` lists and checks the keys; one bad value turns the whole of it off with
`[config] split screen off: ...`). The input split above is used as it is: the keyboard player's game is `host`, a controller player's
`guest`. Without `split_player` none of this is installed. With it the Local test's `local_input` and `local_window` are ignored;
`mouse_lock=1` still works.

* **Settings.** Player 2 runs on a test save, whose own `settings.cfg` is redirected as ever (`appdir_settings=1`). Player 1 on his REAL save
  has `split_settings=1`: in DllMain `<game>\settings.cfg` (and the `temp` / `.tmp` names next to it) goes to
  `<game>\stranded_together\split\host-settings.cfg`, which the launcher writes first. Nothing else is redirected and `SavesRedirected()`
  stays false. No such file, or a failed self-test: the game ends in DllMain, the reason in `sandbox-refused.txt`. Log: `[split] settings.cfg
  of the game folder is redirected ... saves redirected: no, this game plays the real save`.
* **Boot rule** (ds.exe 0x14262E760, `split_rules.hpp` `BootAccepts`): the window in `settings.cfg` must be at least as large as the picture,
  or the game shows "Invalid Graphics Configration" for ten seconds and starts fullscreen. So the file holds the pane's place with the
  PICTURE's size (`SettingsWindow`), and only `split_rect` holds the pane.
* **Window** (`overlay/split_window.*`): on the window's thread, a plain popup at `split_rect`; the game and Windows cannot move, resize or
  maximise it, and Alt+Enter cannot make it fullscreen. The swap chain's scaling is logged at the first Present (`the picture is WxH, scaling
  stretch`: ds.exe asks for it itself, the mod changes nothing). While another player has the keyboard, a controller player's window never
  becomes the active one: a click on it is eaten, and if it opened in front it gives the front back. ds.exe reads controllers only while it
  takes itself for the active program, so it is told so when the window is found, and again whenever the flag is off.
* **Controllers** (`split_pads.*`): a detour on the game's pad reader 0x1419B3090 (`uint8_t(controller, state, last, stamp*)`) sets the device
  and the index before each read, for XInput and PlayStation pads alike. Only the first player slot gets one; `none` answers "no pad" and
  device 0, which also keeps rumble off the other player's controller. A pad given to the other player while it shakes is stopped first
  (`XInputSetState`; a PlayStation pad through the game's own 0x1419B91D0, on the reading thread). The menu's, the waiting screen's and the passenger's blocks are applied
  to the state it read, and its buttons go to `RidePadButtons`. Other code bytes: one line, `kErrPad`, and XInput pads are still kept apart
  through `XInputGetState`.
* **Volume** (`split_audio.*`, `split_gain.hpp`): the samples are scaled in `IAudioRenderClient::ReleaseBuffer` (float, 16, 24 and 32 bit).
  Windows' own volume of the program is not touched: Windows would remember it for the next normal game.
* **Output device** (`split_audio=<IMMDevice id>`): the game's way to the Windows default is answered with that device. Not there: the default.
  `split_audio_peer` names the other game's, so each knows whether the two play on one device.
* **Live changes**: `split_control=<8 hex>` names a 512-byte shared block (`stcoop/split_control.hpp`). The game takes controller and volume
  from it ten times a second and writes its report four times a second. No block: the start values stay.
* **One screen in cutscenes** (`split_rules.hpp` "one screen": `OneStep`, `OneRect`, `UnderRect`; no key, it is how split screen works). While
  both players are in the same story cutscene, or a full-screen story movie, player 1's window covers the monitor in front of player 2's
  window and, if both games play on one device, player 2's game is silent. When it ends or is skipped both windows go back to `split_rect` and
  player 2's volume counts again.
  * *Who decides.* Each game writes one word about its own player into the block (`SplitBlock::scene`, `kScene*`, from `scene::SplitWord`: in a
    cutscene, the story's by its root's class, a cut-in / death / room one, linked or planned with the other game, on the way, held, loading, black
    fade, has control). Player 1's game decides and sets `kSceneOne`; player 2's game follows that bit. The launcher neither writes nor reads
    these words, so the block's version stays 1.
  * *In:* player 1 is in a story cutscene (or one known to be shared) for 0.2 s and player 2 is not playing on: in it too, late, on the way,
    held, loading or dead. Player 2 alone in one: nothing happens until player 1 is in it. Terminal and delivery cut-ins, deaths and the
    private room of one player never do it.
  * *Out:* at once when player 1 has control, or when the link, the block or the other game is gone (its window closed, or no report for 4 s);
    after 1 s when player 2 plays on. Between two cutscenes it stays: 1 s without control, 4 s under a black fade, at most 45 s in a load. After a
    lost link or a stale report 3 quiet seconds must pass before it comes back.
  * *The place.* The largest rectangle of the picture's shape on the monitor of both windows, in the middle (the picture is stretched to its
    window). The swap chain is not touched: ds.exe sizes it by its own setting, not by the window. Player 2's window keeps its place, cut to what
    player 1's covers. The window in front takes no focus; player 2's covered game drops mouse presses and the wheel, while the keyboard and the
    controllers go on (pause, skip). A covered `Present` is answered as shown, so her game keeps running.
  * *Two monitors:* the windows stay; only player 2's sound stops, and only on one device.
  * Log: `[split] one screen: on|off (<why>): player N ...; words 0x.. 0x..`, `[split] sound: silent while one screen ...` / `volume N% again`.

A hidden run has no launcher: with `split_control` set, player 1's game makes the block itself there (`two-games-split-cutscene`).

Not isolated: Steam Input. Not proven by any hidden run: real controllers (in what order two games see two PlayStation pads above all), clicks
and the front window, the taskbar, and what one hears.

### Graphics

Two games share the GPU, so the launcher caps both (v0.23: at 60 fps by default, the Local test's **Frame rate** choice
30 / 60 / 120 / Uncapped; v0.22 and before at 30). The binding limit is the game's own: each sandbox's `settings.cfg`
`"fps"` / `"limit_fps"` (read at boot, clamped 15..240; `sandbox.hpp` `LowGraphicsSettingsCfgAt`), with `frame_cap=<rate>`
as a loose safety net (uncapped, a hidden game rendered about 1000 fps and starved the second; with a cap the host's CPU
time per second fell from 8.1 s to 1.9 s). Measured at 60 on this PC (RTX 5080; hidden runs `20261121-133753`,
`-133938`, `-134423`, the launcher's own files): both games 58-61 fps (median 60.0) through the whole run, no
renderer or D3D12 device failure (`D3D12CreateDevice ... hr=0x00000000`).
It also asks for the windows side by side (`local_window`): the move runs on the game window's
own thread (a registered message the subclass handles; from the render thread it deadlocked both
games, hidden run 20261116-160909) and the subclass keeps the size when ds.exe asks for a
full-monitor window, **but in hidden runs both windows still ended at 2560x1440 at 0,0**: ds.exe
resizes its window another way. Until that is found, set **Windowed** (and a lower resolution)
once in each test window's graphics options; that is saved in that sandbox only.

**Low graphics settings could not be forced.** The engine's own graphics file is
`appdir:settings.cfg` (keys `rendering_width`, `window_mode`, `limit_fps`, ... found in
FUN_142644FF0 / FUN_142643B40); `appdir_settings=1` redirects it per sandbox and the launcher
seeds `sandbox.hpp`'s `LowGraphicsSettingsCfg`, and the testenv also merged
`GraphicQuality`/`WindowMode` into the profile's `game_settings.cfg`. In hidden runs none of
these changed the boot display mode (still 2560x1440, runs 20261116-153540 .. -154718). Lower
the quality once in each test window's options: those settings are saved into that sandbox
only (its profile / its settings.cfg), never into your own.

## The launcher side (`native/launcher/core/core_sandbox.*`, `core_model.cpp`)

* **Choose folder...** (`IFileOpenDialog`, folders only) -> `set_test_save_folder`: must hold save
  slots; remembered in `launcher-settings.json` `"test_save": {"folder", "use", "host_pad"}`.
* **Play with test save (your saves untouched)**: Debug tools only (solo, loopback) with
  `sandbox_saves=test` + `sandbox_foreign_saves=1`, started through Steam like every launch.
  **Also for Host, Join, Solo test** adds the same keys to every game started from the launcher.
* Before such a game the launcher hashes `%LOCALAPPDATA%\KojimaProductions` (every file, SHA-256;
  `stranded_together\sandbox\real-saves-before.txt`); after it exits it compares and says
  "Your own saves were not changed", or names what changed (the game itself only writes the copy,
  so a difference would be Steam Cloud), or shows the mod's refusal from `sandbox-refused.txt`.
  It also deletes `sandbox-active.txt` before the launch; when the game has run 20 s without the
  mod writing it again (the session.ini never reached that game, e.g. deleted by another program),
  the Debug page warns at once that the game may be on your own saves, and says so again after it.
  The local test's refusals (`instances\host|guest\sandbox-refused.txt`) are read only for the
  local test, never for a later "Play with test save" game. One test at a time: nothing else
  starts while the local test runs.
* A test save picked inside `stranded_together\sandbox` is refused (it would be emptied first).
* **Local two-player test**: seeds `local-host` and `local-guest` (from the test save, or a full
  copy of your saves when none is picked), merges the low graphics settings at the Frame rate into each `settings.cfg` before every test, writes
  `instances\host\session.ini` (role=host, UDP 27555 -> 27556, a fresh secret, `local_input=host`
  or `host_pad`, `local_window=left`) and `instances\guest\session.ini` (role=guest, 27556 ->
  27555, `second_instance=1`, `local_input=guest`, `local_window=right`), both with
  `appdir_settings=1`, `frame_cap=<the Frame rate>` (60 by default; v0.22: 30), `debug_menu=1`. It starts `ds.exe` directly with
  `SteamAppId=1850570` (steam_api64's RestartAppIfNecessary then answers false: no relaunch
  through Steam), `SteamGameId` and `ST_INSTANCE_DIR`, the guest 8 s after the host; shows both
  games' link state; when both have exited it removes unread session.ini files and compares the
  real save tree. Steam must run (both games sign in with your account).
  Since v0.19, with Debug > **Host holds the save** (default on) both files also carry `host_save=1`
  (`core::MakeLocalTestInis`): the guest game is the host-held save session's guest on `local-guest`, which is
  prepared like `coop-guest` before every start (no slot of its own: the host's save arrives over the link), and the
  host game plays its `local-host` copy. So the local test shows the waiting screen, the save transfer, the shared
  vehicles, riding together and vehicle hits (docs/coop-session.md). With the option off, each game plays its own
  copy as before (the guest's file says `host_save=0`: round 33 reads a guest file without the key as `host_save=1`),
  and both windows show the amber "Co-op features OFF: host_save=0" notice. The local test's guest folder keeps its
  own low-quality `settings.cfg` (written before every start); the online Join guest's `coop-guest` folder gets a copy
  of your `<game>\settings.cfg` once (round 33, `appdir_settings=1`), so its graphics stay yours.
* The second game shows **"Unable to log in to Death Stranding game server. Launching in Offline
  Mode... Error Code: 50000"** (the game server refuses the same account twice; hidden run
  20261116-155336): press OK (A / Enter) and it continues offline.

## Tests and evidence

* `st_launcher_core_tests` `TestSaves`: seed-folder layouts, seeding (your profile, the test
  slots, no `steam_autocloud.vdf`, the probe), refusals (outside `sandbox\`, overlapping the real
  tree, no slots), the session.ini keys (round trip and invalid combinations), the real model's
  Play with test save (session.ini keys, the after-game check), "Also for Host, Join, Solo test",
  a refusal by the mod, the local test (both session.ini files, the start environment, the guest
  8 s later, the end), and the fake real save tree byte-identical at the end.
* `st_testenv_tests` `SandboxRules`: names, `ST_INSTANCE_DIR`, the mutex rename, `Decide`, the
  foreign gate, the game_settings merge, the two-game and sandbox-session session.ini texts, the
  `@guest`/`@both` scenario steps.
* Hidden runs ([hidden-testing.md](hidden-testing.md) "Two games" and "Test-save session").
* Not run visibly: the launcher's buttons against the real game (the hidden runs exercise the
  same mod paths with the supervisor's session.ini files); the input split and window placement
  with a real keyboard, mouse and pad.
