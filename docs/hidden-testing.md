# Hidden testing: Death Stranding on a private desktop

Runs the real game on a **private, never-displayed Windows desktop**, drives it
through the mod with scripted commands and collects logs and screenshots. Nothing
appears on your screen, the game's audio is muted, and a pad in your hands never
reaches it. Modelled on Diamond Dogs Together's `tools/worker` (MGSV), much smaller.

```powershell
pwsh -File tools\testenv\Start-TestRun.ps1 -Probe            # D3D12 on a private desktop, no game (~10 s)
pwsh -File tools\testenv\Start-TestRun.ps1 -Scenario smoke   # the real game, <= 6 minutes
pwsh -File tools\testenv\Restore-TestRun.ps1 -RunDir build-testenv\runs\<run>   # only after a crash
# no scenario file: straight into the world, then these steps (see "Quickstart, go anywhere, inline steps")
pwsh -File tools\testenv\Start-TestRun.ps1 -SeedSaves complete-100 -Steps 'goto lake-knot ; screenshot lake'
```

Build: `cmake -S . -B build-testenv -G "Visual Studio 17 2022" -A x64` then
`cmake --build build-testenv --config Release` (Start-TestRun builds `st_mod`,
the supervisor and the probe itself unless `-NoBuild`).

Watch runs live (step k of N, progress, logs, screenshots), batches
(`tools\testenv\Run-Batch.ps1 -Scenarios a,b,c`) and Claude workflow runs in **devdash**, a separate
read-only page outside the game: `devdash.bat` at the repo root (copy of
`tools\devdash\devdash.bat.example`). See [devdash.md](devdash.md).

## Status (2026-11-16)

| What | Result |
|---|---|
| Probe (D3D12, private desktop, RTX 5080) | **works**: flip-discard swapchain created, every `Present` answers `DXGI_STATUS_OCCLUDED` (0x087A0001) but frames are rendered and paced: `Present(1,0)` 144.6 fps (the monitor's rate), `Present(0,0)` 5164 fps; 575/575 back-buffer captures pixel-exact; input desktop stayed `Default`; `GetForegroundWindow()` = NULL there, `GetActiveWindow()`/`GetFocus()` = the window. |
| Mod side (overlay harness, 64 checks) | **works**: capture with the menu closed (incl. a 10-bit buffer), PNG round trip through WIC, virtual pad on `xinput1_4`, foreground answer, cursor isolation, menu kept on focus loss, `OCCLUDED` answered as `S_OK`. |
| End to end with a fake `ds.exe` (ctest `st_testenv_e2e`) | **works**: real supervisor + real mod on a private desktop; screenshots before/after a virtual A press differ as expected, quit through `WM_CLOSE`, the scratch game folder is restored byte for byte. |
| Saves | **redirected**: with `automation=1` the mod hooks the Win32 file API in DllMain and sends every access under `%LOCALAPPDATA%\KojimaProductions` to a scratch copy; the supervisor backs the real tree up, confirms the redirect before any step, compares by hash afterwards. 6 real runs: real tree identical every time, 0 Steam Cloud uploads. See "Saves". |
| Real game, start-up | **solved**: ds.exe quit with code 0 because the mod's overlay loaded `d3d12.dll` before the game's own device creation (ds.exe's check at 0x1419A6CE9). The overlay now waits for the game's delay-load in automation runs. See "Why the game quit at once". |
| Real game, smoke (12:25, 12:28) | **passes**: title -> Continue (virtual pad) -> Sam in the world (Incinerator West of Capital Knot City) -> debug menu -> quit with exit code 0 in ~50 s; screenshots in `runs\<run>\automation\`; saves identical. |
| Real game, 100% save (14:34-14:44) | **passes** with `-SeedSaves complete-100`: the save is owned by an Epic account (`epic_<id>`); the mod skips ds.exe's save-owner check (3 byte-checked `jne`->`jmp`, automation + `automation_foreign_saves=1` only), Continue loads Episode 15, `echo-holo-100` walks and shows the hologram trailing. See "Using another save". |
| Two games, hidden (16:15, 16:22) | **pass** with `-Scenario two-games -SeedSaves complete-100`: host + guest ds.exe on one private desktop, the guest survives the single-instance mutex (`mutex=renamed`), both link over UDP loopback (`[link] CONNECTED` on both), both show the other's hologram (`partner=visible` on both snapshots), both saves redirected to their own scratch copy, real tree unchanged, 0 uploads. See "Two games". |
| Two games, real bodies (19:31-19:36) | **pass** with `-Scenario two-games-real` and `-Scenario two-games-real-fallback` (`-SeedSaves complete-100`): each game shows the other as a solid character copying its animation (guest sees Sam, host sees Fragile; Cliff in a scratch variant), and a host whose guest sends no joint frames shows the hologram. Both games exit 0, real tree unchanged, 0 uploads. These runs used a build from before the 19:57/20:05 changes; on the final build only `two-games-real` was rerun (20:24, pass). See docs/real-partner-body.md section 5 and the "Two games" run table. |
| All 16 real bodies, solo (20:01) | **pass** with `-Scenario real-body-tour-all -SeedSaves complete-100`: every body_table id loads, maps all 77 joints and mirrors Sam's pose (run 20261116-200116). See docs/real-partner-body.md sections 1 and 2. |
| Test-save session, hidden (16:19) | **pass** with `-Scenario sandbox-alive -SandboxSession -SeedSaves complete-100`: the launcher's visible-play session.ini (no `automation=1`) redirects in DllMain and bypasses the owner check (`[sandbox] ...`). See "Test-save session". |
| Real game, walking (13:54, 13:56) | **passes**: the virtual pad's left stick walks Sam (20.2 m in a 6 s hold), the right stick turns the camera; `echo-holo` shows the echo partner hologram trailing Sam. The first runs "did nothing" because this save holds the player in a scripted BT scene ~5-20 s after it loads, exactly when they pushed the stick. See "Pad input in gameplay". |

## How it works

```
Start-TestRun.ps1 ─> st_testenv_supervisor.exe (GUI subsystem: never a console window)
   │  preflight: no ds.exe running, Steam running, no steam_appid.txt, scenario parses
   │  saves: %LOCALAPPDATA%\KojimaProductions hashed (saves-before.txt), copied to
   │         <run>\saves-backup (verified), <run>\saves-restore.txt written BEFORE any change
   │  game folder: winhttp.dll, error.txt, every file of stranded_together\ backed up to
   │               <run>\backup, manifest <run>\restore.txt written BEFORE any change
   │  deploy: build-testenv winhttp.dll + stranded_together\session.ini
   │          (role=solo, loopback UDP, debug_menu=1, automation=1, one_shot=1)
   │          + stranded_together\automation\saves = scratch copy of the saves (verified)
   │  CreateDesktopW("StTestEnv_<pid>_<tick>")   -- never SwitchDesktop
   │  job: kill-on-close, die-on-unhandled-exception (no WER dialog), UI limits
   │       (no desktop switch/create, no display-mode or SystemParametersInfo changes,
   │        no clipboard, no ExitWindows)
   │  CreateProcess(ds.exe, STARTUPINFO.lpDesktop = WinSta0\StTestEnv_..., suspended,
   │                SteamAppId=1850570, SteamGameId=1850570, stdout = <run>\game-stdout.txt)
   │                -> job -> resume
   │  saves gate: automation\saves-redirect.txt (mod DllMain) within 10 s and the log line
   │              "[auto] saves=redirected" within 30 s, else kill the job (no step runs)
   │  every second: no window of a job process on the user's desktop, the input desktop
   │                unchanged, no ds.exe outside the job -> otherwise kill the job, stop
   │  scenario steps -> <mod>\automation\in\NNNN.cmd, acks <mod>\automation\out\NNNN.done
   │  end: quit command, 30 s grace, TerminateJobObject (only our processes)
   └─ collect <run>\game\ (mod log, session.last.ini, link-status.json, new error.txt,
      saves-redirect.txt, exit-trace.txt), <run>\automation\ (screenshots, results.txt,
      status.txt), what the game wrote into the scratch saves (saves-scratch-*), restore
      the game folder, compare the real saves by hash (restore them if they differ),
      Steam's cloud_log lines for the run (steam-cloud.txt), summary.json
```

**Why no relaunch through Steam.** ds.exe calls `SteamAPI_RestartAppIfNecessary(1850570)`
(wrapper 0x141A1F670 = `mov ecx,0x1C3CCA; jmp [IAT]`, called from 0x1418EA074) and
returns 0 when it says true. The shipped `steam_api64.dll` (RVA 0x92D0) first reads
`GetEnvironmentVariableA("SteamAppId")`: 1..31 characters with a non-zero number
returns false, before it looks at `steam_appid.txt` and before it would open
`steam://run/1850570`. The supervisor sets `SteamAppId` in the child's environment
only, so no `steam_appid.txt` is ever written (the preflight refuses if one exists, and
restore checks it is still absent). Verified in the one real run: Steam logged
"Game process added: AppID 1850570 ... ProcID 22760" (SteamAPI_Init connected) and
no second ds.exe appeared.

### The mod side (`session.ini automation=1`)

`native/mod/automation.cpp` reads `automation`, `automation_mute` and
`automation_isolate` from `session.ini` itself, before `LoadConfig` renames a
one-shot file, and starts a thread that only does file I/O. It never writes game
memory (the one exception: with `automation_foreign_saves=1`, written only for `-SeedSaves`,
DllMain flips 3 byte-checked branch bytes, see "Using another save") and reads it only through `ReadProcessMemory` (the `pad` result's "game pad
state", see "Pad input in gameplay"; a bad page fails the read instead of faulting);
game actions are queued to the existing debug-action queue and run on the
game thread (`st::debug::OnTick`), screenshots are taken inside `Present`.
Before that, `DllMain` installs the save redirect ("Saves") and the exit tracer, and in
automation runs the overlay is installed only once ds.exe has loaded `d3d12.dll` itself
("Why the game quit at once").

Commands (one per line in `automation\in\*.cmd`, files in name order):

| Command | Does |
|---|---|
| `wait <ms>` | sleep |
| `log <text>` | `[auto] <text>` in stranded_together.log |
| `screenshot <name>` | the back buffer being presented -> `out\<name>.png` (menu open or closed) |
| `pad <buttons> <ms> [lx= ly= rx= ry= lt= rt=]` | virtual XInput pad 0: `A`, `A+START`, `DPAD_DOWN`, `none`...; then idle but connected (a last word `keep`: the pad stays held after the command, for mid-walk screenshots; `pad none 0` releases it). Result: pad reads, `player moved <m> m (speed <v>)` (x/y distance of the local player over the hold) and, for holds >= 600 ms, the `game pad state` 300 ms in (see "Pad input in gameplay") |
| `padoff` | virtual pad disconnected |
| `key <F9\|esc\|w\|0xNN> <ms>` | `WM_KEYDOWN/UP` posted to the game window (window procedure only; posted keys never reach `WH_KEYBOARD` hooks, so most game keys will not react) |
| `hookkey <F9\|esc\|a\|0xNN> <ms>` | our installed `WH_KEYBOARD` procedure, run on the game's window thread in ds.exe's call order: `HC_NOREMOVE` first (its pump's `PeekMessage(PM_NOREMOVE)`), `HC_ACTION` only if not eaten, a key nobody ate then goes to ds.exe's own keyboard procedure at `HC_ACTION` (`0x1419B9920`, byte-checked) and is posted on as `WM_KEYDOWN/UP`. The closest a hidden run gets to a physical key (never `SendInput`: it would type on the user's desktop); the result says "eaten at HC_NOREMOVE" / "passed to ds.exe's keyboard procedure and the game window". The game itself still ignores the key for its own input in a hidden window (run `20261120-102245`: F on the game's Use Vehicle did nothing); our hook's reads (F9, the ride key) see it |
| `menu open\|close\|toggle` | the F9 debug menu |
| `action <name> [n n n]` | a debug action by its label in snake case (`respawn_partner`, `log_status`, `teleport x y z`) |
| `waitplayer <s>` | until the tick's snapshot has the local player |
| `waitlog <s> <text>` | until a new log line contains `<text>` |
| `snapshot` | the tick's snapshot as the result line |
| `quit` | `WM_CLOSE` to the game window, `TerminateProcess` after 20 s |
| `quit pad` | the game quits by its own menu: pad A on the selected item (e.g. the guest title's Quit Game after `pad DPAD_DOWN`); the supervisor expects the exit as after `quit`; `TerminateProcess` after 20 s if the game stays |

Results: one line per command in `out\results.txt`, `out\NNNN.done` (`ok|fail`, count,
last detail), `out\status.txt` every second (presents, fps, back buffer, queue, pad
reads, foreground answers, `WM_ACTIVATEAPP` counts, silenced audio buffers, snapshot),
`out\ready.txt` when the channel is up.

Isolation hooks (overlay, automation only; `automation_isolate=0` turns them off):

* **Pad**: ds.exe calls `LoadLibrary("xinput1_4.dll")` + `GetProcAddress("XInputGetState")`
  at 0x1419B1C57 and polls through that pointer (+0x16818, call at 0x1419B1DC7);
  `XINPUTUAP.dll` (delay-loaded) is only its fallback. Both exports are hooked (the
  overlay previously hooked only XINPUTUAP, so the menu's pad blocking now also works).
  In automation only virtual pad 0 exists; real pads read as disconnected. The packet
  number changes with every state change.
* **Rumble**: ds.exe also takes `XInputSetState` from xinput1_4 (pointer at +0x16820,
  called by its vibration routine 0x1419B24F0 with the pad index). Since pad 0 reads as
  connected, the game rumbles it (run 14:07: 924 calls, the first at 32639/21074 in the
  BT scene); unhooked, that went to the user's real controller in XInput slot 0. In
  automation both exports' `XInputSetState` are hooked: index 0 answers `ERROR_SUCCESS`
  and is dropped, other indices "not connected"; nothing reaches the system (status.txt
  `xinput_set_hook`, `vibration_kept`). Not isolated: PlayStation/HID pads and Steam
  Input, which ds.exe reads itself (`FUN_1419B3090` devices 1, 2, 4; it switches a
  controller to whichever device shows activity, `FUN_1419B2680`). Touching a real
  DualSense during a hidden run can steer the hidden Sam, and the game may write its
  rumble/light bar. Keep such pads idle or unplugged during hidden runs.
* **Foreground**: `GetForegroundWindow` answers the game window (ds.exe compares it with
  its window at 0x141A18719 and clears its keyboard state at 0x1419B9691 when they
  differ); before the first `Present` attaches the overlay, the process's largest visible
  top-level window.
* **Display**: `Present`/`Present1` answer `S_OK` instead of `DXGI_STATUS_OCCLUDED` (a
  game may stop rendering while occluded); `SetFullscreenState(TRUE)` answers
  `DXGI_ERROR_NOT_CURRENTLY_AVAILABLE` and fullscreen swapchain descriptions are made
  windowed; `SetCursorPos`/`ClipCursor` never reach the system.
* **Audio**: `IAudioRenderClient::ReleaseBuffer` (vtable slot 4 of the shared-mode render
  client, found on a throwaway client) gets `AUDCLNT_BUFFERFLAGS_SILENT`. Process-local;
  nothing is written to the volume mixer. `--keep-audio` turns it off.
* **Activation**: the overlay posts `WM_ACTIVATEAPP(TRUE)` to the game window when it
  attaches and before every `pad` hold, and hands any `WM_ACTIVATEAPP(FALSE)` to the game
  as `TRUE` (`st::overlay::input::AssertActive`; counted as `activate_app_*` in
  status.txt; the first 24 activation/focus messages are logged). ds.exe sets its
  app-active flag only from that message and its pad reader ignores "mode 1" controllers
  while it is clear (see "Pad input in gameplay"). Defensive only: in every real run so far
  the flag was already set (the window is activated on its own desktop when it is created,
  no `FALSE` ever arrived) and the controller in use is mode 0, so this was not what
  stopped the sticks.
* Focus loss does not close the debug menu (the hidden window never has focus).

Screenshots: `st::overlay::CaptureBackBuffer` (overlay_renderer.cpp) records
PRESENT->COPY_SOURCE, `CopyTextureRegion` to a readback buffer, COPY_SOURCE->PRESENT on
the game's DIRECT queue (found like the menu's renderer: swapchain-creation hook, else
`ExecuteCommandLists` capture), waits for its fence (3 s, then 10 s; never frees objects
the GPU may still write) and converts 8-bit RGBA/BGRA, R10G10B10A2 and FP16 (sRGB-encoded)
to RGB. PNGs use zlib stored blocks (no dependencies; ~6 MB per 1080p shot).

## Saves

Hidden runs that press CONTINUE load a save, DS writes `profile\profile.dat` on load and
autosaves in the world, and Steam runs AutoCloud on the game's exit. So the game never
sees the user's real save folder: every access is redirected to a scratch copy, the
redirect is proven before any scenario step runs, and the real tree is checked by hash
afterwards.

**Where DS keeps them (static, `ds.exe`).** `FUN_14192DC90` mounts the file devices.
Its `user:` device is `getenv("USERPROFILE")` (`FUN_141A1F110`) + `"AppData\Local\"` +
company + `"\"` + product + `"\"` + the Steam account id
(`SteamInternal_ContextInit` -> `ISteamUser`) + `"\"`. Company and product come from the
platform object (`DAT_14577D3F0`, vtable +0x120/+0x130, set in `GameMainProg` from the
Decima strings at 0x144560010 `KojimaProductions` and 0x144560040 `DeathStrandingDC`).
The `xfr:` device (the original DEATH STRANDING's saves, for the import) is
`...\KojimaProductions\DeathStranding\<id>\transfer\` (+0x140, 0x144560070
`DeathStranding`). There is no `SHGetKnownFolderPath`/`SHGetFolderPath` import: the
root comes from `USERPROFILE`, and Steam's AutoCloud rule is `WinAppDataLocal`
`KojimaProductions/DeathStrandingDC/<id>` (cloud_log). On disk (this PC, account
12345678): `autosaveN\checkpoint.dat`, `manualsaveN\...`, `quicksaveN\...` (0..22),
`profile\profile.dat` (written by the game on every load), `profile\game_settings.cfg`,
`profile\bindings.cfg` (the settings files), `steam_autocloud.vdf` (Steam's), and
`DeathStranding\<id>\transfer\` (empty). The checkpoint writer `FUN_141A01ED0` uses
`checkpoint.dattemp` (0x143BA4370) next to `checkpoint.dat`.

**Which APIs (static).** Everything below those devices goes through ds.exe's Win32
`SystemFileDevice` (`FUN_1419xxxxx`/`FUN_14218xxxx`): imports `CreateFileW` (10 call
sites), `FindFirstFileW`/`FindFirstFileExW`/`FindNextFileW`, `GetFileAttributesW` (13),
`SetFileAttributesW`, `DeleteFileW`, `MoveFileW`, `MoveFileExW`, `CopyFileW`,
`CreateDirectoryW`, `RemoveDirectoryW`, `GetFullPathNameW`, `GetFileAttributesA` (1);
the CRT (`_wfopen`, `_wfsopen`, `fopen_s`) ends in `CreateFileW` too.

**The redirect (mod, `session.ini automation=1` only; `st::automation::EarlyInit`).**
Installed from `DllMain` of `winhttp.dll` (a static import of ds.exe, so before
ds.exe's own code runs; MinHook needs no loader calls there). Hooks the function bodies
in `kernelbase.dll` (kernel32's exports are stubs into it; the bodies also catch
kernelbase's internal calls) plus kernel32's `MoveFileW`/`MoveFileA`/`MoveFileExA`/
`CopyFileA`: `CreateFileW/A`, `CreateFile2`, `FindFirstFileW/A`, `FindFirstFileExW/A`,
`GetFileAttributesW/A`, `GetFileAttributesExW/A`, `SetFileAttributesW`, `DeleteFileW/A`,
`RemoveDirectoryW/A`, `CreateDirectoryW/A`, `CreateDirectoryExW`, `MoveFileW/A`,
`MoveFileExW/A`, `MoveFileWithProgressW`, `CopyFileW/A`, `CopyFileExW`, `ReplaceFileW`
plus (not imported by ds.exe, so no other route reaches the root) `SetFileAttributesA`,
`CopyFile2`, `CreateHardLinkW` (31; the 12 ds.exe imports are required). Every path argument under
`%USERPROFILE%\AppData\Local\KojimaProductions` (or `%LOCALAPPDATA%\KojimaProductions`,
or a test root from `automation_save_root=`) is mapped to
`<game>\stranded_together\automation\saves\<rest>` (`st::automation::saves::Map`:
case-insensitive, `/` and doubled separators, `.`/`..`, trailing dots/spaces of a
component, `\\?\`/`\??\`/`\\.\` prefixes, alternate data streams of the root; the scratch
copy is outside every root, so mapping twice changes nothing). A path is also checked as
Win32 resolves it (`GetFullPathNameW`: relative and drive-relative paths) and with 8.3
short names expanded (`saves::ExpandShortNames`, through the unhooked `FindFirstFileExW`).
Not covered (ds.exe never spells its paths so; it builds them from `getenv("USERPROFILE")`
+ `GetLongPathNameA` + `GetFullPathNameW`): other names for the same folder (junctions,
symlinks, `subst`, `\\localhost\C$\...`, `\\?\Volume{...}\...`) and the native API
(`NtCreateFile`, which ds.exe does not import). Self-test before the game runs:
`GetFileAttributesW`/`CreateFileW`/`GetFileAttributesA` of `<real root>\.st-redirect-probe`
must be answered from the scratch copy (only the supervisor's seed has that file). Then
`automation\saves-redirect.txt` is written. If anything fails (no root, no seeded copy,
a required hook, the self-test) the mod writes `automation\saves-redirect-failed.txt`
and ends ds.exe with exit code `0x53540005` from DllMain: the game never runs
unprotected. The same happens when ds.exe was not started by the supervisor (its child gets
`ST_TESTENV_SUPERVISED`): `automation=1` left behind by an interrupted run must not turn
a launch through Steam into a redirected one whose progress would land in the scratch
copy (ctest `st_testenv_e2e` checks this refusal). And if the bootstrap thread finds
`automation=1` but no active redirect (DllMain could not read session.ini), it ends the
game the same way. Hidden runs also block `ShellExecute(Ex)A/W` (ds.exe imports
`ShellExecuteA`): whatever it would open (a browser tab) would be outside the job and on
the user's desktop. In the log: `[auto] saves=redirected: ...` (once, at load), then one line
per redirected place (`[auto] saves: read DeathStrandingDC\12345678\profile -> scratch`,
at most 96) and, for discovery, one per place the game writes outside the root
(`[auto] write outside the save root (write): C:\Users\...\D3DSCache\...`, at most 48).
Globals are plain arrays (no destructors), so the hooks stay valid while the process
exits; a path that cannot be decided (out of memory) fails the call instead of reaching
the real file.

**The supervisor.** Before anything changes: `saves-before.txt` (every folder and file
with size + SHA-256), `saves-backup\` (verified against it), `saves-restore.txt`. The
scratch copy is seeded from the backup (verified) plus the probe file. After the launch
it waits for `saves-redirect.txt` (10 s) and the `[auto] saves=redirected` log line
(30 s); without both, or with `saves-redirect-failed.txt`, it kills the job and runs no
step. After the exit: the scratch copy's changes are kept (`saves-scratch-after.txt`,
`saves-scratch-changed\`), the supervisor waits for Steam's AutoCloud pass (below), then
the real tree is hashed again (`saves-after.txt`; so the check also covers what Steam did
after the exit); any
difference is restored from `saves-backup\` (files that appeared go to `saves-added\`,
never deleted; new empty folders removed) and verified (`saves-restored.txt` = `ok` /
`INCOMPLETE`). `Restore-TestRun.ps1` / `--restore <run>` does the same after a crash.

**Steam Cloud.** Steam's AutoCloud runs on the hidden game's exit too (`Running
AutoCloud on exit`), but it only looks at the real folder, which the redirect never
touches: every run since the redirect logged `Skipping un-modified file` for all 33
files and `0` upload lines (`Need to upload file` / `HTTP upload` / `Upload OK`); the
supervisor collects the run's lines to `steam-cloud.txt` and fails the run on any upload
line (`cloud_uploads` in summary.json).

## Why the game quit at once (solved)

The first real run (11:32) and the first run of this round ended with ds.exe exiting
by itself, code 0, before any window. The supervisor now records who ends the process:
the mod hooks `RtlExitUserProcess`/`TerminateProcess` in automation runs and logs the
call stack (`[auto] exit: ...`, `game\exit-trace.txt`). Run 12:20 (`-Scenario alive`):

```
ExitProcess(0) on the main thread: ucrtbase+0xA0813 <- ds.exe 0x141A12A4E (FUN_141A12A20 = platform
Exit: _exit) <- 0x1419A6CEF <- 0x1419A54FC <- 0x141990315 <- 0x14262F2D3 <- 0x14262C2EA (app init)
<- 0x1418E9E6C (GameMainProg) <- 0x1418EA224 (main)
```

`FUN_1419A6980` creates the D3D12 device. On entry it takes
`GetModuleHandleA("d3d12.dll")` and the module range; after `D3D12CreateDevice` it
compares the device's vtable pointer with that range and, when the module was loaded and
the vtable is outside it, calls `platform->vtable[+0x180](0)` at 0x1419A6CE9 =
`FUN_141A12A20` = `_exit(0)`. The device vtable always lives in `D3D12Core.dll`
(checked on this PC: vtable 0x7FFBAC0D9078 inside D3D12Core, not d3d12.dll), so the
check fires exactly when `d3d12.dll` is already loaded before the game's own delay-load,
which the mod's overlay did (`LoadLibraryW(L"d3d12.dll")` + a probe device at ~0.15 s;
the game reaches its device ~0.3-0.6 s after start). It has nothing to do with the
private desktop, the job or the environment: the `-NoMod` run (12:22, no overlay) lived
49 s with its window on the private desktop. This matches the Steam overlay log of 11:32
(7 factories, no device hooks).

Fix (automation runs): the Bootstrap thread waits until ds.exe has loaded `d3d12.dll`
itself before the overlay installs (`st::automation::WaitForGameD3D12`, logged as
`[auto] overlay deferred 313 ms until ds.exe loaded d3d12.dll itself`). The overlay
then misses the swapchain-creation hook and finds the DIRECT queue through
`ExecuteCommandLists` (logged `queue from ExecuteCommandLists`), which works.
**The same exit hits a normal launch with `debug_menu=1`** (the overlay install path is
the same); the overlay's own install order (`native/mod/overlay/overlay.cpp`
`st::overlay::Install`) needs the same deferral outside automation.

## Pad input in gameplay

The first `echo-holo` run (12:55) pressed A at the title fine, but in the world
`pad none 5000 ly=32767` and `pad none 900 ly=32767 rx=32767` neither moved Sam nor
turned the camera, although ds.exe read the pad ~5000 times.

**The input path (static, ds.exe).** `FUN_1419B1D30` polls `XInputGetState` through the
pointer at +0x16818 (call 0x1419B1DC7) into a ring of 0x2D0 states per pad (32 bytes:
`XINPUT_STATE`, packet number as u64 at +0x10, result at +0x18; the ring only advances
when the packet number changes). `FUN_1419B1EE0` walks the ring back over the packets newer
than the caller's last one (`min(last, newest-1)`, so the newest state always counts: a
held stick with an unchanged packet number is still read), ORs the buttons and turns the
newest sticks into floats with a 7849 deadzone (`(|v|-7849)/24918`, clamped to 1). The pad
controller (`FUN_1419B3090`; device at +0x28: 1 PlayStation pad, 2 Steam Input, 3 XInput,
4 HID, switched to whichever device shows activity) writes a 0xB0-byte pad state (LX LY
RX RY floats first). Before that it checks `controller+0x68 == 1 && !platform+0x68` and
then answers an empty pad (state 2): platform (`DAT_14577D3F0`)+0x68 is the app-active
flag, written only by the window procedure 0x141A19BE0 on `WM_ACTIVATEAPP`
(`mov [rdi+0x68], (wParam == 1)` at 0x141A19ECA). The input manager `DAT_147BE6330`
keeps 7 player slots (0xF0 bytes; +0x30 controller, +0x40 the pad state, +0xE4 state,
+0x108 player id); the action layer (`FUN_14358C0E0`, `FUN_1432960C0`) maps it and treats
keyboard/mouse (`DAT_147BE69F0` keys, `DAT_147BE69F8` mouse records) as "in use" when they
show activity.

**What the game actually saw (runs 13:40-13:43).** The `pad` command now reads that state
back through `ReadProcessMemory` (gated on the pad reader's prologue bytes, so another
ds.exe build reads nothing):

```
pad none 6000 ly=32767 -> app_active=1 mouse=idle keys_down=0
                          slot0(player=0 state=1 device=3 mode=0 pad=0 sticks=0.00,1.00,0.00,0.00)
pad none 1500 rx=32767 -> slot0(... sticks=0.00,0.00,1.00,0.00)
```

So the stick reached the game's input manager at full deflection: XInput device, pad 0,
mode 0 (not gated), app active, keyboard/mouse idle. Nothing in the input path dropped it.

**Root cause: the save, not the input.** A run that pushed the stick in 1.5 s steps from
the moment the player appeared (`diag2`, 13:45) shows it: the player appears at 31.0 s;
Sam walks at ~4 m/s from 31.8 s, stops at ~36.5 s and does not move for any stick until
~49 s, then walks again (4.0-4.2 m/s). In that window the save (Incinerator West of
Capital Knot City, Episode 1, right after the cremation) plays its scripted BT scene
("We've got company": Sam crouches, the Odradek opens); START and B do nothing there either.
The 12:55 run and the first `walk` runs pushed the stick 8 s after the player appeared
(39-49 s), entirely inside that hold; the run that pushed the stick at 49 s (`diag1`)
walked. The camera stick is held in the same scene. The end of the hold varies a little
per run (13:54 and 14:07: a 1 s push 18.8 s after the player appeared still moved Sam
0.02 m, the next one at ~20 s moved him 2.6-2.9 m), hence the probe loop.

**What the scenarios do.** After `waitplayer`, wait 17 s, then
`until 45 300 ly=32760 -> ok: .*player moved ([1-9]|[1-9][0-9]+)\.[0-9]+ m => pad none 1000 ly=32760`
(1 s pushes until one moves Sam >= 1 m; the odd `ly=32760` makes the probe's log lines
unique, since `waitlog`/`until` match any line of the whole log), and verify a walk with
`waitlog 5 pad none 6000 ly=32767 -> ok: .*player moved ([5-9]|[1-9][0-9]+)\.`. Do not walk
out onto the apron: the BTs there catch Sam within seconds (13:50 run: tar, "Shake Off",
then a capture scene). The scenarios turn the camera round first (right stick at full
deflection: ~1.3 s per 180 degrees) and walk back into the incinerator building (a hall
~40 m deep). Movement is camera-relative: `ly=-32767` walks Sam towards the camera.

## Runs (2026-11-16, all on the private desktop)

| Run (`build-testenv\runs\`) | Switches | Outcome | Saves |
|---|---|---|---|
| `20261116-113201-smoke` (before this round) | smoke | ds.exe exit 0 after 1.4 s, no window | unchanged (read only then) |
| `20261116-122025-alive` | `-Scenario alive` | exit 0 after 2.98 s, no window; exit trace -> 0x1419A6CEF (above); game stdout captured (BuildID `dsq 179/4027081`, SaveGame version 67) | redirect confirmed (marker 2.31 s), real tree unchanged, 0 cloud uploads |
| `20261116-122211-alive` | `-Scenario alive -NoMod` (redirect only) | alive 49.3 s, window `DEATH STRANDING DIRECTOR'S CUT` on the private desktop only; killed at the end (no quit command) | confirmed, unchanged, 0 uploads, scratch unchanged |
| `20261116-122344-boot` | `-Scenario boot` (overlay deferred) | alive 88.7 s, 8 screenshots: black, then the title menu from ~20 s (CONTINUE selected); `quit` -> exit 0 via `main` | confirmed, unchanged, 0 uploads |
| `20261116-122558-smoke` | `-Scenario smoke` | **pass**: title, Continue, local player after 29 s at (543.37, 330.40, 237.29), in-world, debug menu, log_status, quit -> exit 0 after 48.4 s | confirmed, unchanged, 0 uploads; scratch `profile.dat` changed (discarded) |
| `20261116-122820-smoke` | `-Scenario smoke` (+ `06-later`) | **pass**, same path, exit 0 after 52 s | confirmed, unchanged, 0 uploads; scratch `profile.dat` changed (discarded) |
| `20261116-124653-smoke` | `-Scenario smoke` after the review fixes (path forms, 8.3, supervisor gate, ShellExecute block; 31 hooks) | **pass**, same path, exit 0 after 52.6 s; 4 ShellExecute hooks, nothing blocked | confirmed, unchanged (also by an independent sha256 of all 34 files), 0 uploads |
| `20261116-125503-echo-holo` | old `echo-holo` (stick 8 s after the player appeared) | steps ok, but Sam did not move (543.37,330.40 -> 543.36,330.40) and the camera did not turn: inside the scripted BT hold | confirmed, unchanged |
| `20261116-133628-walk` | first `walk`, with the activation fix | same: the 6 s `ly` moved Sam 0.03 m; `WM_ACTIVATEAPP(TRUE)` seen 4x, never FALSE | confirmed, unchanged |
| `20261116-134015-walk` | + game pad state read back | the game's input manager held `sticks=0.00,1.00,..` / `0.00,0.00,1.00,..` (XInput, mode 0, app active): the input arrived | confirmed, unchanged |
| `20261116-134208-walk` | + keyboard/mouse activity | mouse idle, 0 keys down; still no movement at 40-48 s | confirmed, unchanged |
| `20261116-134339-diag1` | START, B, DPAD_RIGHT, then `lx` (scratch scenario) | START/B did nothing at 43-46 s; `lx` at 49 s walked 1.8 m (speed 3.98), camera turned | confirmed, unchanged |
| `20261116-134510-diag2` | 14 x (1.5 s `ly`, snapshot) from the player's appearance (scratch scenario) | walks 31.8-36.5 s (4.15, 3.88 m/s), held 36.5-49 s, walks again from ~49 s (4.0-4.2 m/s, 16 m): the scripted hold | confirmed, unchanged |
| `20261116-134759-cal1` | camera calibration (scratch scenario, role echo) | right stick ~1.2-1.5 s per 180 degrees; 9.5 m in 3 s; hologram partner visible; BT tar on the apron at ~63 s | confirmed, unchanged |
| `20261116-135029-echo-holo` | `echo-holo` draft walking out onto the apron | gate after 2 probes, 17.65 m in 6 s, then caught by BTs (tar, "Shake Off", capture scene) | confirmed, unchanged |
| `20261116-135236-expl1` | walking into the incinerator building (scratch scenario, role echo) | 20 m into the hall, hologram trailing Sam in view, no BTs | confirmed, unchanged |
| `20261116-135430-echo-holo` | final `echo-holo` | **pass**: 19.9 m in 6 s, camera round, hologram trailing Sam by ~3-5 m in `05-trailing-a`..`07-trailing-c` (`06-trailing-b` clearest), merged at `08-stopped` | confirmed, unchanged, 0 uploads |
| `20261116-135611-walk` | final `walk` | **pass**: gate after 2 probes, 20.18 m in 6 s (checked by `waitlog`), camera turned in `03`/`05` | confirmed, unchanged, 0 uploads |
| `20261116-143459-smoke` | `smoke -SeedSaves complete-100` (first bypass run) | **pass**: `foreign saves: check bypassed` (3 sites), no "corrupted" dialog, local player at (-1100.18, 273.92, 352.69), but the screenshots were still the loading screen (12%, 14%): this save loads longer | confirmed, unchanged, 0 uploads |
| `20261116-143642-seed-discover` | screenshot every 12 s after Continue (scratch scenario, role echo) | world shown ~20 s after the player entity first appeared (entity re-created at 49.8 s); Episode 15 garage, hologram visible; Sam sits down after ~1.5 min idle; the game autosaved into the scratch copy (`autosave4`) | confirmed, unchanged, 0 uploads |
| `20261116-144148-echo-holo-100` | `echo-holo-100 -SeedSaves complete-100` | **pass**: control after 3 probes, 16.80 m in 6 s, hologram trailing in `06-trailing-a` / `08-trailing-c`, debug menu `10-debug-menu` | confirmed, unchanged, 0 uploads |
| `20261116-144316-smoke` | `smoke` (own saves, after the change) | **pass**, no `foreign` line anywhere, `"foreign_saves":false` | confirmed, unchanged, 0 uploads |
| `20261116-144423-echo-holo-100` | `echo-holo-100 -SeedSaves complete-100` again | **pass**: 3 probes, 16.90 m in 6 s | confirmed, unchanged, 0 uploads |
| `20261116-140715-echo-holo` | `echo-holo` after the review (XInputSetState hooks) | **pass**: gate after 2 probes, 20.12 m in 6 s, hologram trailing Sam in `05`..`07`; the game's 924 rumble calls answered by the mod, none reached a real pad | confirmed, unchanged, 0 uploads |

Every run: no window of the job on the user's desktop, input desktop `Default`
before/after, no violation, game folder restored (`restored.txt` ok), no `error.txt`.

## Scenarios (`tools/testenv/scenarios/*.txt`)

```
role solo|echo|host          session role (default solo); host: a second (guest) game too ("Two games")
guest unredirected           role host only: the guest's session.ini is role=guest host_save=1 WITHOUT any save
                             redirect (no automation=1, no sandbox_saves); the supervisor expects its mod to end it in
                             DllMain (exit 0x53540006 + sandbox-refused.txt naming host_save) within 15 s and stops
                             the whole run otherwise (summary.json "guest_refused_as_expected"); no @guest step or ini.
                             Round 33: the mod refuses any role=guest without a redirect, whatever host_save says
ini <key>=<value>            an extra session.ini line, for every game of the run; only partner_body,
                             partner_character, my_character, self_character, partner_holo, partner_marker, partner_voice,
                             partner_activate, pose_hook, echo_delay_s, echo_offset_m, send_hz,
                             interp_delay_ms, name, name_tags, partner_collision,
                             partner_collision_layer, partner_collision_height, partner_gear, extra_gear, name_tag_font,
                             smooth_pose, frame_cap, audio_probe, self_voice, voice_sync, voice_subtitles, sound_sync,
                             sound_steps, partner_volume, self_headgear, self_feet_hide, boots_sync,
                             vehicle_sync, vehicle_overlap_hide, vehicle_look, vehicle_packs, vehicle_sound,
                             vehicle_real_native, host_save, ride_together, partner_vehicle_damage,
                             coop_test_build, coop_test_title_off, guest_skip_logos (the host-held
                             save session, docs/coop-session.md; coop_test_build: a fake game build;
                             coop_test_title_off=1: the guest's native title not installed, the
                             full-screen panel fallback; both honoured in hidden runs only;
                             guest_skip_logos=0: the guest's boot logos play; guest_title_early=0:
                             the guest's waiting title only from the coop tick, GitHub issue #35)
                             and the BT keys bt_probe, bt_sync, bt_trouble, bt_markers, bt_kill,
                             bt_weather, bt_rain, bt_tar, bt_gazer_mirror, bt_void, bt_void_flash_m,
                             bt_catcher, bt_crystals, bt_respawn, bt_sky, bt_kill_look, bt_hp (round 49),
                             bt_test_real_save, enemy_vitals (round 49), the cutscene keys cutscene_sync, cutscene_hold, cutscene_hold_max_s (round 38), cutscene_terminal_free, cutscene_pause_sync,
                             cutscene_guest_skip, the story follow keys story_follow, story_follow_wait_s,
                             story_guest_lock, story_warn (round 32 D), the section keys section_follow,
                             section_hold (round 32 E), section_follow_area (round 33 S2), cut_follow (round 33 S3),
                             the pull keys cut_pull, cut_pull_fire_s, cut_pull_lead_m, cut_pull_max_m,
                             cut_follow_stream_s (GitHub issue #2 part A; launcher ini overrides too), cut_rows (stage 2),
                             cut_pull_kind1, cut_pull_root_ms (stage 3; launcher ini overrides too),
                             cut_active_gate, cut_follow_back (r5 stage 2), cut_resync, cut_resync_lock_s,
                             cut_resync_stuck_s and the test keys cut_resync_all, cut_skip_relay_test (r5 stage 3),
                             cut_mirror, cut_mirror_hz, cut_mirror_flags, cut_mirror_int, cut_mirror_success
                             (r5 stage 4), cut_force (r5 stage 5), cut_follow_area_s (r5 stage 6),
                             cut_follow_area_early (r5 review), cut_pull_beats, cut_arm_beats (issue #2 extra D4
                             and its review; cut_relay
                             is a launcherini test switch too, for its run), story_guest_order_mirror (issue #2
                             extra D2; story_follow_quicksave is a launcherini test switch too, for its run),
                             cut_short_s, move_room_guard, story_follow_near_m, move_fade (GitHub issue
                             #27; the D1 keys cut_room_together, cut_room_return, cut_room_exit were removed
                             with it and are refused now),
                             cut_movie_follow (issue #2 extra D3; default 1 again since run 20261208-191626),
                             friendly_fire, ff_melee (friendly fire; the host's launcher key and the
                             FHIT relay; both are launcherini test switches too: `@host ini friendly_fire=1`),
                             guest_save_refuse (round 33 S1: 0 lets a host-save guest's game save into
                             its scratch copy again; the save guard's guest scenarios set @guest ini
                             guest_save_refuse=0), the boss probe key boss_probe (round 34 P0a: needs
                             dev_tools=1 or a hidden run; read only), the boss sync / buff keys boss_sync,
                             boss_shared_classes, boss_status_banner, boss_buff, boss_health_mult,
                             boss_buff_classes, boss_buff_when, boss_buff_test_partner (round 34 F / G;
                             boss_buff_test_partner=1 with boss_buff_when=2 counts a partner as present for
                             the buff, dev_tools=1 or a hidden run only), the notice keys native_notices,
                             overlay_banners, startup_hint (round 40: the info-log notices, the dev banner
                             box, the start-up hint), the orders keys order_relay (round 39 G40) and
                             order_track_mirror (round 40: her order list's show / hide follows his), the
                             New Game together keys newgame_together, newgame_together_wait_s,
                             newgame_together_adopt (GitHub issue #3) and newgame_together_auto (GitHub
                             issue #5: 0 gives the guest the v1.0.2 title pages), the story suit keys
                             partner_sam_variant and fragile_start_colour (GitHub issue #6)
                             (bt_test_real_save=1, usually as @guest ini: a hidden-run guest counts as on
                             her own real save for the BT sync, the host_save=0 legs' stand-in)
                             (testenv_core ScenarioIniKeyAllowed; a scenario
                             frame_cap is written after graphics low's 30, so it wins).
                             Round 33: the mod reads a guest file without host_save as host_save=1 (the
                             guest never has a save); the guest's file gets host_save=0 written by the
                             supervisor unless an ini / @guest ini line sets host_save
                             (testenv_core GuestNeedsHostSaveDefault), so a scenario without host_save keeps
                             the old mode on both games
@host ini <key>=<value>      the same, for the first game only; @guest ini for the guest game only (role
                             host). Written after the shared lines, so they win (the mod keeps a key's last
                             value). @both ini is refused (plain ini already goes to both); ini cannot be
                             optional
graphics low [fps]           30 fps cap, appdir settings.cfg + profile overrides (see "Two games");
                             fps (30..240) replaces the preset's "fps" / "limit_fps" 30 (frame-rate tests).
                             v0.23: with launcherini and no fps named, the launcher's Local test rate (its
                             host.ini frame_cap: 60 by default; 0 = its Uncapped, 240), the same text the
                             launcher merges (sandbox.hpp LowGraphicsSettingsCfgAt); supervisor.log says which
                             ("graphics low: the game's frame limit 60 fps (the launcher's Local test rate)")
@guest <step>                the step goes to the guest game (role host); @both <mod command> to both
players <2..8>, fakes <n>,   more than two players, the last n of them st_fakepeer's: see "Three games" and "Fake
fakes start|stop, @fakes     guests"
timeout <s>                  steps limit, 30..1200 (default 360). The game's whole lifetime is capped
                             at 360 s, or at the scenario's own limit above 360 s (round 45, G84:
                             the user's decision of 2026-12-05, a long trip gets a longer run, not a
                             split one; testenv_core.hpp RunLifetimeSeconds): steps get at most the
                             cap minus 45 s (315 s of 360), the last 45 s are kept for the final
                             screenshot, quit, exit and kill. The run's limit is the smaller of the
                             scenario's and --timeout-s / -TimeoutSec; Run-Batch.ps1 and
                             Start-TestRun.ps1 pass -TimeoutSec only when it is given, so a
                             scenario's own line decides (every run without such a line: 360 s as
                             before)
waitready <s>                until automation\out\ready.txt exists
waitlog <s> <regex>          until a stranded_together.log line matches (ECMAScript)
nolog <regex>                fails at once if any log line so far matches (a negative check; @guest too)
until <s> <ms> <regex> => <mod command>   repeat the command until the log matches
untilnew <s> <ms> <regex> => <mod command>
                             as until, but only lines written since this step started (an older match never ends it)
sleep <ms> / note <text>     supervisor side
start [continue | load <type> <index> | story <n>] [control <s>]
                             quickstart: into the world with no menu step (below). Expands where it stands to
                             "waitready 90" + "waitworld <s>" (default 120) for every game (@both in a two-game run)
goto <place> | goto <x> <y> [<z>]
                             Sam to a named place (tools\testenv\places.txt) or coordinates (z 0 or left out: the ground
                             under x, y), then the ground streams in: "action dev_goto x y z" + "waitworld 45 goto".
                             @guest goto / @both goto / ?goto as any step
waitnew <s> <regex>          as waitlog, but only lines written since the PREVIOUS step started (no counted regexes)
<anything else>              one mod command (checked when the scenario is parsed)
```

Mod commands added in v0.22: `waitworld <s> [goto]` (until the local Sam is playable and still for 1.5 s: a player, awake,
nothing loading, no menu / cutscene / setup phase, the placement gate open, his place steady; a new player entity restarts the
window. `goto`: the newest `dev_goto` settled too, and the step fails with its reason when it did not; a `dev_goto` that was
refused before it moved Sam (sandbox gate, target, not playable, on a vehicle) still takes a new goto number and publishes
`failed`, so a `?goto` whose action was refused fails its `waitworld` at once instead of passing on the older goto). `waitplayer` stays
(a player entity exists: it is there seconds before he can be played).

A leading `?` makes a step optional. A failed required step ends the scenario; the
supervisor then takes `screenshot zz-final` and sends `quit`.

* `smoke.txt`: channel up, overlay attached, 25 s for the title (boot.txt: black, then the
  title menu after ~15-20 s; no "press any button", no notices; CONTINUE is selected when a
  save exists), `01-title`, `pad A`, `02-after-continue` (loading, black), A again every 5 s
  only while there is no `[sync] local player entity 0 -> <entity>` (none was needed),
  `waitplayer`, 10 s, `03-in-world`, `snapshot`, debug menu open, `04-debug-menu`,
  `action log_status`, close, `05-menu-closed`, 4 s, `06-later`, `snapshot`, `quit`.
* `walk.txt`: Continue, wait out the scripted BT hold, 1 s probes until Sam moves, camera
  round (`rx`, 1.3 s), 6 s walk into the incinerator building (must move >= 5 m), a quarter
  turn left; snapshots and screenshots `02-control` .. `05-turned-left`.
* `echo-holo.txt` (role echo): the same start, a 6 s walk into the building, the camera
  turned round to look back, then 3 x 1.5 s walking towards the camera with screenshots
  `05-trailing-a` .. `07-trailing-c` of the hologram partner trailing 2 s behind (it fades
  within 2 m, so only while Sam keeps moving), `08-stopped`, `log_status`, the menu.
* `echo-holo-100.txt` (role echo, with `-SeedSaves complete-100`): Continue into the 100% save,
  1 s probes until Sam moves (the world loads 5-20 s after the player entity appears), 6 s walk
  (>= 3 m), camera round, 3 x 1.5 s towards the camera with screenshots `06-trailing-a` ..
  `08-trailing-c`, `09-stopped`, `log_status`, `10-debug-menu`.
* `real-body-tour.txt`, `real-body-tour-all.txt`, `real-body-diag.txt`, `echo-real-100.txt`, `echo-real-fragile-100.txt`: the real
  partner body (docs/real-partner-body.md). They use `pad ... keep` (the pad stays held after the command, so
  screenshots are taken mid-walk; `pad none 0` releases it). `real-body-tour-all.txt` spawns every id
  1-16 in mirror mode (idle and two walk frames each); each body's `waitlog` names only that body,
  because the regex searches the whole log, and is optional, so a body that never loads does not end
  the tour.
* `real-body-tour-new.txt` (2026-12-08, every character; docs/real-partner-body.md section 48; role host, `launcherini
  local-test`, `@host ini my_character=porter`, `@host ini head_cover=1`, `-SeedSaves complete-100 -GuestSeed profile-only`):
  ids 17-86 worn in turn as the HOST's self view (`self_view 1 <id> 4`, one `?waitlog` and one frame each, about 3.4 s a
  body) with Sam's cap and glasses worn and his camera turned to his front, then the head cover on the porter: `C1` covered,
  `C2` after `gear 41 0` (cap and glasses back on both screens), `C3` after `gear 41 1`; the guest's `self_view 15 1`
  meter says whether her screen got any head prop of his. A body is offered (body_table.cpp) only after its
  `[self] showing '<key>'` line and a frame of it drawn in Sam's pose (Sam slides off the platform mid-tour, so later
  frames show him resting or climbing). Passed: run `20261209-092405`. The story pack is no good for this tour: its
  Continue puts Sam in the Seam (run `20261209-091150`, which still proved ids 17-51 load, validate and latch).
* `self-view.txt` (role solo, `my_character=fragile`, `self_character=1`): the self view
  (docs/real-partner-body.md section 8): standing, looking at the camera, walking and running towards
  and away from the camera as Fragile; a game hide reason simulated (`self_view 2 26 1`: the body goes,
  reason 63 cleared, nobody visible; cleared again: Fragile back), then `self_view 0` (Sam again, for
  comparison), a stray reason 63 with no body (`self_view 2 63 1`: repaired in the next tick, Sam stays
  visible) and back on with the other follow modes. `self-view-edges.txt`: the same start, then the purple
  roadster next to it (the scenario's frames call it the trike; X: get
  on, ride, X: get off) and a rest (hold B: sit, hold X: Sleep, B: stand up). `self-view-menu.txt`: the same start,
  then the on-foot cargo menu (START opens the cuff map with the "Sam" entry focused, A on it = "Manage Cargo";
  B closes it, `until` steps wait on `[menu] subspace state 5 ... (opens N)`): first with the menu figure off
  (`self_view 3 0`: Sam), switched on while open (Fragile in his place), the figure turned, closed; three more
  open / close cycles; then the self view off and the menu once more (Sam with every part back).
  `two-games-real-self.txt`
  (role host): `two-games-real` with `@guest ini self_character=1`: the guest sees itself as Fragile, the
  host never gets a self body (`nolog`).
* `collision.txt` (role echo), `collision-off.txt` and `two-games-collision.txt` (role host): player collision
  (docs/real-partner-body.md section 11). The echo partner is pinned ahead of Sam (`action collision 3`), Sam
  walks into it at full and half stick, round it and on, with the distance logged every tick (`action collision
  2`); the `-off` copy runs the same steps with `partner_collision=0`. `collision.txt` first pins the partner
  7 m ahead (the capsule stays out of the world beyond 4 m). Two games: the guest walks the host's path
  into the host's standing body, then each partner is pinned 30 m ahead for the far tag (` · ` distance).
* `collision-climb.txt` (role echo): no climbing on the partner and the game-font name tags
  (docs/real-partner-body.md 11.5 and 10.6). The default 4.0 m capsule pinned ahead; Sam walks into it from four
  directions pressing A (held, repeated), X and Y; the trace logs Sam's height. Control: `action collision 5 0`,
  Sam's own 1.65 m capsule, where the game offers Climb. Then the tag near, far and self, and the game's own
  `Map/Information` header (START) for comparison. `collision-layers.txt` and `collision-height.txt`: the
  research runs (layers 9, 25, 10 with `action collision 4`; heights 2.6, 2.0, 3.2 and 1.65 with
  `action collision 5`).
* `two-games-all.txt` (role host): name tags, gear and collision together, all on by default. The host
  Sam with `name=TagPlayer`, the guest Fragile with self view and `name=TagFriend` (different names: no
  `(host)`/`(guest)` suffix, 9 B labels). Different gear (`gear 3 1` on the host, `gear 3 2` on the guest),
  each checked on the other game (`the partner's gear: ... cargo 3` / `cargo 2`); the guest then walks into
  the host's standing body with the distance traced on both games, and walks back so the host sees her back.
  Note: `waitlog` matches any line of the log so far, so each check names text that cannot have appeared
  before (the cargo counts here).
* `audio-probe.txt` (role solo, `audio_probe=1`) and `audio-probe-fragile.txt` (the same steps with the
  `fragile_suit` self view): docs/audio-research.md Phase 0. Idle, walk, run, jumps (A while running), seven
  test situations through the game's voice queue (`audio_probe 2 <n>`), the assault rifle aimed and fired,
  the cargo menu, idle again, then the dump (`audio_probe 1`). The hidden game is silent: the evidence is
  the `[audio]` log lines only.
* `self-voice-fragile.txt` (role solo, `self_voice=auto`, `audio_probe=1`, the `fragile_suit` self view),
  `self-voice-own-hook.txt` (the same set-up without the probe: self_voice's own hook) and `self-voice-sam.txt`
  (Sam, `partner_body=real` for the menu log lines; the control, not armed): docs/audio-research.md Phase 1
  (section 14). The audio-probe steps, then Manage Cargo opened with `until ... subspace state 5 ... (opens N) =>
  pad A` and the figure asked to speak (`self_voice 2 0`, `2 1`); on the Fragile runs the mute is switched off
  (`self_voice 1 0`) for a few talks and a second menu, then on again. `nolog` checks that no unmuted talk of
  the local player was logged before the mute-off section. Evidence: `[voice] counts` / `status` lines,
  `[audio] talk #N MUTED`, the voice posts and the dump's per-event post counts. *(2026-11-18)* Since the talk runs and
  only its voice post is silenced (audio-research.md section 17.2), the Fragile runs check instead `nolog \[voice\] Sam's
  muted voice: no PostEvent hook` and `nolog \[voice\] an external-source post .* was not matched to a muted talk`; the
  own-hook run (no probe, `sound_sync=0`) also asks `ReceivedLike` with `self_voice 3 0`.
* `grunts-fragile.txt` (role solo, the `fragile_suit` self view, `self_voice=auto`, `sound_sync=1`, `audio_probe=1`):
  docs/audio-research.md section 18. Idle, walk, run, jumps while running, the Jumping and OutOfBreath situations, idle,
  with Sam's muted voice stopped; the same moves with v0.11's volume 0 (`self_voice 4 0`, the "before"), with the mute off
  (`self_voice 1 0`, the control) and stopped again. Evidence: the probe's `[audio] voice after mute` meter lines and the
  `[audio] voice bus 0x7CC88FD9 loud from` timeline next to the `voice post #N` lines, `[voice] counts` (`stopped N of M`).
  `nolog` checks that no post was refused as not one of Sam's events and that no stop call faulted. *(2026-11-18)* The other
  self-voice scenarios now `nolog \[voice\] an external-source post .* is not one of Sam's voice events`.
* `bb-answer-selfview.txt` (role solo, the `fragile_suit` self view, `self_voice=sam`, probe): `ReceivedLike` asked with
  `until ... queued 1 => action audio_probe 2 0`, then 15 s; the control for "BB's answer" (section 17.2).
* `two-games-audio.txt` (role host: host Sam, guest `fragile_suit` with self view; `self_voice=auto`, `voice_sync=1`,
  `sound_sync=1` on both, no probe: what the launcher writes by default) and `audio-keys-off.txt` (role solo, Sam, no
  audio key): the final runs of audio-research.md section 17. The first: the host's `ReceivedLike` (`self_voice 3 0`
  until the queue takes it) must play on the guest (`partner line seq ... = 1`), the guest's own lines are silenced and
  sent as kind 1 only, then (test) her lines as Sam must play on the host; then the two-games-sound steps. The second:
  `nolog` of `[psound]`, `[pvoice]`, `[audio]` and of any audio key in the `[config]` line.
* `sound-sync-volume.txt`: `sound-sync-echo` with `partner_volume=50` (`nolog ... SetGameObjectOutputBusVolume(our object
  N) failed`).
* `voice-sync-echo.txt` (role echo, `voice_sync=1`, `audio_probe=1`, a real Sam echo partner 1.5 m to the side, 2 s
  behind), `two-games-voice.txt` (role host: the host Sam, the guest `fragile_suit` with self view, `voice_sync=1`,
  `self_voice=auto` and the probe on both) and `two-games-voice-own.txt` (the same without the probe; the guest with
  `voice_subtitles=1`): docs/audio-research.md Phase 2 (section 15). Test lines (`voice_sync 1 <n>`), spoken
  situations through the game's queue (`audio_probe 2 <n>`, probe runs only), runs with jumps on each side; the
  guest's efforts must go out as kind 1 only (`nolog \[pvoice\] sent seq [0-9]+ kind 0` on the guest, `nolog
  \[pvoice\] partner line seq` on the host), then the guest sends as Sam (`voice_sync 2 1`, test only) and the host
  must play her lines. Evidence: the `[pvoice]` sent / received / resolved / `PlaySentence(...) = 1` / talking entity
  lines, and with the probe the `[audio] PlaySentence #N ... -> 1` and `voice post ... m from the partner voice
  entity` lines.
* `sound-sync-echo.txt` (role echo, `sound_sync=1`, own hooks, a real Sam echo partner 1.5 m to the side, 2 s behind),
  `two-games-sound.txt` (role host: the host Sam, the guest `fragile_suit` with self view, `voice_sync=1`,
  `self_voice=auto`, `sound_sync=1` and the probe on both) and `two-games-sound-own.txt` (the same without the probe):
  docs/audio-research.md Phase 3 (section 16). Each side walks, runs, jumps and fires the rifle while the other waits
  for `[psound] partner post steps|foley|weapon ... -> pid [1-9]...`; then each opens the cuff map while the other runs
  (`waitlog ... gate closed: ... (HandcuffDevice)`, closed again with A (the map's notice) and B until `gate open
  again`). Evidence: the `[psound]` mirror / partner post lines, the gate lines and the two `status` / `counts` lines.
* `weapons-solo.txt` (role solo, `my_character=fragile_suit`, self view, a debug Fragile with our gear) and

  `two-games-weapons.txt` (role host, the guest `fragile_suit` with self view): weapons in hand
  (docs/real-partner-body.md section 17). The 100% save's equipment wheel with the game's own inputs: D-pad right
  held, then the stick pushed, then centred, then the D-pad let go (`pad dpad_right 600 keep`, `pad dpad_right
  900 lx=.. ly=.. rx=.. ry=.. keep`, `pad dpad_right 400 keep`, `pad none 0`; the wheel keeps its highlighted item
  and the stick never turns the camera). Upper left: the assault rifle; top: the blood grenade; upper right: the
  electric grenade; right: empty hands. Aim `lt=255`, fire / throw `rt=255`. In two games the guest walks past
  the host and turns round, so both cameras look at the other player's front.
* `self-fit.txt` (role solo, `my_character=fragile_suit`, self view, the cap on) and `two-games-fit.txt` (role
  host, the guest `fragile_suit` with self view): the self view fit (docs/real-partner-body.md section 16). Each
  view with the fit on and off (`self_view 5 0/1`), the same camera: back, side and front solo, a running burst,
  Sam back after `self_view 0`; in two games the host's view of the guest front and back, the guest's fit on
  and off.
* `self-fit-head.txt` (role solo, the cap on): the fit's head lift at 0 / 50 / 75 / 100 % and the fit off, front
  and side (`self_view 7`, `self_view 5`); running with the same pose on and off (`self_view 6`), uncapped and at
  30 fps (`smooth 2 30`), and with the fit off (the leak check's comparison); last another character through
  the self view's body switch (`self_view 1 3`). `log <text>` marks each phase in the log for the `[self] fit`
  lines.
* `self-headgear.txt` (role solo, `fragile_suit` self view, the cap, then the glasses), `echo-boots-headgear.txt` (role
  echo: the same self view and a `fragile_suit` echo partner 1.2 m beside it), `echo-boots-sam.txt` (role echo, a
  partner Sam body) and `two-games-boots-headgear.txt` (role host: host Sam, guest `fragile_suit`; run it with a 1080p
  settings.cfg): headgear and boots (docs/real-partner-body.md sections 20 and 21). Each view "before" (v0.11: `self_view
  10 0` the head lift, `self_view 12 0` her feet kept, `gear 21 0` no boots item) and "after"; front, back and side
  close-ups, tuning variants (`self_view 8/9`), the first steps of a walk as a frame sequence, a run at 30 fps; her
  feet at 100 / 1 / 30 % (`self_view 11`), the partner's boots prop with its feet kept and scaled (`gear 20`). Evidence:
  the `[headgear] self ...` / `partner head prop ...` and `[boots] boots' feet vs the drawn feet ...` meter lines and
  the screenshots. (A 3840x2160 `-SettingsCfg` with only the resolution keys still gave 2560x1440 solo.) The meters run
  in hidden tests only (`gear 19` turns them on in play). In `self-headgear.txt` each tuning variant is followed by the
  shipped offsets again (cap `8 0 50` / `9 0 -12`, glasses `8 1 11`), so the walk and the 30 fps run use them. Those
  are v0.12-v0.18's values: since v0.19 each head item has its own (docs/real-partner-body.md section 26.3), and
  `self_view 8 0 <mm>` sets every item of the cap class at once.
* `fragile-attach.txt` (role echo, one game, `-SeedSaves complete-100`, a 1440p `-SettingsCfg` for detail): Fragile's
  accessories while she moves (docs/real-partner-body.md section 26). Our `fragile_suit` self view and a `fragile_suit`
  echo partner 0.3 s behind and 1.2 m aside (the other screen's view) in every picture, at 30 fps (`smooth 2 30`), the
  cap and glasses on: running across the camera's view with the self body's follow mode 1 (v0.18), 2 and 4 (this
  build), then walking, turning and moving crouched (B), follow 1 against 4. Evidence: the screenshots (the cap and
  glasses ahead of her face in follow 1 and 2, on her in 4) and the `[self] follow 4:` lines (predictions, the step).
* `two-games-fragile-cover.txt` (role host, `launcherini local-test`, `start`, `-SeedSaves complete-100 -GuestSeed
  profile-only`; docs/real-partner-body.md section 28): the user's "her cargo went after a ladder". Part A, clear weather:
  the guest takes a ladder from the real tools radial, holds LT, places it with RT and collapses it (Hold START), with
  screenshots of her back on both screens at every stage and `nolog` of any `rain cover is gone` line. Part B, heavy
  timefall: the 100% save's rain cover (4 %) wears out in about 96 s in each world and the game removes it; both sides
  log `wear: the backpack's rain cover broke`, `our gear: ... is gone` and `the partner's gear: ... is gone`. Run
  `20261122-090554` (pass).
* `fragile-caps.txt` (role solo, `fragile_suit` self view, 1440p): the four head items of the cap class one by one
  (`gear 14 <type> 1`: 15 the Bridges cap, 36 the Santa hat, 49 the headcrab, 50 the hair ornament), the camera kept
  still, front then back: this build's per-item offsets, then v0.18's 5.0 cm (`self_view 8 0 50`). The
  `[headgear] self cap (<item>)` meter names the item shown.
* `two-games-fragile-attach.txt` (role host, `launcherini local-test`, `-SeedSaves complete-100 -GuestSeed
  profile-only`): the same on the launcher's own Local test files in two games at 30 fps: the host looks back at the
  guest (Fragile, cap and glasses on), who runs towards and across the host's view (her own screen in follow 1, then
  4), walks, turns and moves crouched; then the Santa hat on both screens.
* `two-games-gear-twitch.txt` (role host, `launcherini local-test`, `-SeedSaves complete-100 -GuestSeed profile-only`):
  Fragile's accessories (docs/real-partner-body.md section 26.7). The drawn-vs-anchor meter on both games
  (`self_view 15 1`), then the same moves with v0.20's gear placement (`self_view 14 0`, A) and v0.21's (`self_view 14
  3`, B): the guest runs, stops and turns (screenshots of her own screen A1* / B1*, the host's A1 / B1), the host walks,
  then the guest drives the truck. Evidence: the `[gear] drawn vs anchor self|partner` lines per phase (self = the
  guest's BB pod on her own screen, partner = the host's view of her props). Run
  `20261120-195953-two-games-gear-twitch`: pod 9.15 / 16.95 cm -> 0.00 / 0.00 on foot, 29-35 cm -> 0.00 driving.
* `two-games-headgear.txt` and `two-games-headgear-vehicle.txt` (role host, `launcherini local-test`, `start`,
  `-SeedSaves complete-100 -GuestSeed profile-only`): Fragile's headgear (docs/real-partner-body.md section 26.8). The
  guest in the user's outfit (`gear 15`, `gear 23`), cap00 and glasses; both at `mknot-road` facing each other; heavy
  timefall with her hat in the rain on / off (`gear 22`, R1* / R2* on both screens), then on foot with v0.21's head items
  (`self_view 16 0`, A1*) and v0.22's (B1*), the Santa hat, the headcrab, eyewear0; the vehicle one drives the Kusanagi
  trike (TA* / TB*) and rides in the host's truck (CA* / CB*). Evidence: the `[headgear] drawn vs her drawn head` lines
  per phase (`self_view 15 1`). Runs `20261121-092819-two-games-headgear` (on foot 1.20 / 15.8 cm -> 0.00 / 0.00),
  `20261121-092558-two-games-headgear-vehicle` (trike 2.07 / 13.3 -> 0.00 / 0.17).
* `two-games-body-load-time.txt` and `two-games-body-load-v106.txt` (GitHub issue #33; role host, `launcherini local-test`,
  the host Continues from his title, `-SeedSaves story-pack -GuestSeed profile-only`; docs/real-partner-body.md section
  8.9): the self body after the world's load. The host plays Higgs, the guest the Prepper, both with the self view.
  `body-load-time` (the default `body_load_fast=1`): both self spawns wait for the load's end (`[self] '<body>' waits for the
  load to end before it spawns`), no load timeout, no refusal; `body-load-v106` pins `body_load_fast=0` (the v1.0.6 loads)
  and only measures. The number is each game's `[self] load timing: '<body>' shown X s after the load ended` line: v1.0.6
  7.89 s (the guest, `entity gone` + 10 s) and 0.47 s; fast 0.47-0.48 s on both (runs `20261209-232441`, `-232611`,
  `-232923`). `two-games-self-load-keep` and `two-games-self-stall` pin `@guest ini body_load_fast=0`: their issue #1 path
  is a self spawn inside the load, which the default no longer starts.
* `two-games-hood-suit.txt` (GitHub issue #34; role host, `launcherini local-test`, `start`, `-SeedSaves complete-100
  -GuestSeed profile-only`; docs/real-partner-body.md section 50): Sam's raised hood only on porter-suit bodies
  (`hood_suit_only`, default 1). The host plays Fragile in her porter suit, the guest Mama (`my_character`,
  `self_character=1`), both with Sam's cap and glasses; heavy timefall at `mknot-road` raises both Sams' real hoods.
  Required: the hood up on the host's own Fragile and on the guest's screen of her (`[exo-self]` / `[exo] carrier ... hood:
  up`), the `[hood] ... body 'mama' wears no porter suit` gate lines on both, no `hood: up` for Mama on either screen
  (nolog), Mama's cap staying on in the rain (`[headgear] Sam's hood is up ... stays on her`); the guest's self view
  swapped to Deadman and Die-Hardman; the control `gear 42 0` (the hood back on Mama on both screens) and `gear 42 1`
  (gone again). Stills R1* (both screens in the rain), S1 / S2 (Deadman, Die-Hardman), K0* (key off) and K1* (key on);
  the host's `-side` stills turn his camera so Mama shows beside his Fragile. Runs `20261209-225204` (by ini) and
  `20261209-230442` (the default), both PASS.
* `fragile-suit-colours.txt` and `fragile-suit-tune.txt` (role solo, `fragile_suit` self view, `start`): Fragile's porter
  suit in Sam's suit colours (docs/real-partner-body.md section 27) from the front: gold by herself (the 100% save), then
  `real_outfit 5 <c>` silver, 9, her own, 1, 4, 13, gold, then following our own Sam's byte (`real_outfit 4`); the tune
  one compares the metal variants (`real_outfit 8`). Run `20261121-141717-fragile-suit-colours`.
* `two-games-fragile-suit.txt` (role host, `launcherini local-test`, `start`, `-SeedSaves complete-100 -GuestSeed
  profile-only`): the guest's Fragile at `mknot-road` facing the host while the guest's own Sam's colour byte goes 16,
  15, 9, 1, 13, 0, 16 (`real_outfit 4`); both screens follow (`[suit] body ...: colour N on (#k` on each game; host
  `0N-host-sees-guest-*`, guest `0N-guest-self-*`); the host's own Sam stays gold (`07-*`). Run
  `20261121-142205-two-games-fragile-suit`.
* **Shared structures** (W1, docs/world-sync.md; `-SeedSaves complete-100`, two-game ones `-GuestSeed profile-only`):
  `world-census` (solo: the census, record round trips, the online gate and a minute of the game's own OTGC requests,
  reads only), `world-build-solo` (solo: `dev_build` with the build-up and printer, screenshots at +0.5 / 2 / 5 / 10 s,
  a watchtower without animation, a dismantle), `two-games-world-build` (`launcherini local-test`: a host build mirrored
  on the guest and a guest build held, created by the host and mirrored back, screenshots of both screens `H*` / `G*`,
  both dismantles `R*`), `two-games-world-persist` (`launcherini local-test`: one build each way, the host's save and
  an in-world load of it, each structure exactly once in both worlds afterwards), `two-games-world-off` (`ini` lines:
  the guest's byte site failed by `world_test_fail`, nothing shared), `world-pcc-probe` (solo calibration of the real
  PCC inputs; not a pass/fail test). Runs `20261121-150217`, `151253`, `152649`, `152057`, `153731`: all pass.
* **Shared contributions** (W2, docs/world-sync.md "Contributions"; same seeds): `world-contrib-solo` (solo: the game's
  own contribution machinery on a dev-built postbox: half of what level 2 needs, the rest and the terminal's level-up
  request, the level-up countdown in `00..03`, level 2, a decay and a repair), `two-games-world-contrib` (`launcherini
  local-test`: A the host's postbox, the host pays half, the guest the rest (MATS; her own level-up request swallowed),
  the level-up on both screens `A1..A3`; B the guest's watchtower at `road-holo`, she pays half, the host the rest (its
  own terminal step), `B1..B3`; C the host's durability drop reaches her (DUR) and her repair reaches the host (MATS
  repair)), `two-games-world-contrib-persist` (both pay the whole remainder in the same step: one shared total, one
  level-up per world; the host's save and an in-world load: level 2 and the same materials in both worlds, the guest's
  join `created 0`; a contribution after the load), `two-games-world-contrib-ui` (the GUEST pays through the game's own
  upgrade UI with her pad: X tap, START held, A, A, DPAD_RIGHT held, A, A held = 32 chiral crystals out of her
  inventory through the real terminal commit, screenshots `U1..U8`), `world-contrib-ui-probe` (solo calibration of that
  UI; not a pass/fail test). See docs/world-sync.md for the runs.
* **Shared ladders and climbing ropes** (W3, docs/world-sync.md "Ladders and climbing ropes"; same seeds; world sync is
  now on by default with `host_save=1`, so every two-game host_save scenario runs with it): `world-ladder-census` (solo:
  the save's own ladders / ropes, `dev_ladder` on the road and `dev_rope` at a cliff edge through the game's placement
  check, round trips EQUAL), `two-games-world-ladders` (`launcherini local-test`: a ladder each way, the fields equal in
  both worlds, the guest and then the host collapse theirs with the game's own prompt (`pad START 2600` near it): REMREQ
  / REM pickup, counts 0 / 0; a host rope mirrored and recovered by the guest at its anchor), `two-games-world-ladder-ui`
  (the GUEST places a real ladder through the game's UI at a cliff edge: `world_sync 15` aims her camera down the slope,
  `pad DPAD_RIGHT 1200 keep` + `pad DPAD_RIGHT 900 rx=18795 ry=-26840 keep` picks the ladder in the tools radial, LT held
  shows the hologram, an RT tap places it: her native commit held -> GBUILD -> created by the host; then the HOST does the
  same), `two-games-world-ladders-persist` (a rope and two ladders, the host's save and an in-world load: each exactly once
  in both worlds, the guest's join `created 0`), `two-games-world-ladder-probe` / `world-ladder-ui-probe` (calibration).
  New helpers: `world_sync 12 <id> [m]` (Sam next to a structure through `dev_goto`, then `waitworld 45 goto`),
  `world_sync 14` (a flag watch), `world_sync 15` (camera aim). Batch `round5-w3`: 10 / 10 pass.
* **Shared ziplines** (W4, docs/world-sync.md "Ziplines (W4)"; same seeds, `launcherini local-test`): `world-zipline-solo`
  (solo: the `zipline` byte checks, `dev_build 22 1 12` at `mknot-road`, its links (`world_sync 16`), round trip EQUAL,
  an upgrade to level 2 with `dev_build_mats`), `two-games-world-ziplines` (a zipline each way, counts and links equal in
  both worlds, the guest pays the host's zipline's upgrade (level 2 in both), a host ladder's durability set to 500 s
  reaches the guest (DUR), dismantles both ways), `two-games-world-ziplines-persist` (a zipline each way, the host's save
  and an in-world load: each exactly once in both worlds with the same ids and links, the guest's join `created 0`),
  `two-games-world-zipline-ui` (BOTH players build a zipline through the game's REAL PCC UI with the virtual pad: the
  PCC from the tools radial `pad DPAD_RIGHT 1200 keep` + `pad DPAD_RIGHT 900 rx=-26200 ry=-19700 keep`, the zipline from
  the structure radial `pad DPAD_DOWN 1200 keep` + `pad DPAD_DOWN 900 rx=25300 ry=-20800 keep` (10:30 = generator, 7:30
  = watchtower, up = timefall shelter, down = safe house, left = cargo catapult), LT held = the hologram, an RT tap =
  Build; at `-1195 320` (a road site, buildable) for the host, `-1260 250` for the guest: a zipline keeps its distance
  from other structures and the game builds one structure at a time), `world-pcc-ui-probe`..`world-pcc-ui-probe5` (solo
  calibration; the 100% save's Sam carries one PCC Lv. 2, which the build spends). Batch `round5-w4`: 11 / 11 pass.
* `two-games-self-vehicle.txt` (role host, `launcherini local-test`, `-SeedSaves complete-100 -GuestSeed profile-only`):
  the guest's self body on foot (run, stop, reverse, diagonal), driving the truck from a stop in v0.19's rule
  (`self_view 13 0`) then v0.20's, side views (S1*/S2*), the host watching (H1*/H2*); getting off (the guest waits on
  `[self] Sam out of the vehicle (#1)`: his Sam stays attached a few seconds after "got off"); carried in the host's
  truck (C*); driving the Kusanagi trike (T*). The `[self] follow 4 meter` lines (guest) and `[vdrive] partner body vs
  the seat` lines (host) carry the numbers (docs/real-partner-body.md section 26.6).
* `two-games-self-trike.txt` (the same setup): the guest drives the Kusanagi trike from a stop, side view, v0.19's rule
  (D1*) then v0.20's (D2*); then rides pillion behind the host (P1*, part throttle).
* `two-games-final.txt` (role host, the guest as the launcher writes it by default: `fragile_suit`, self view,
  fit and lift; the cap on): gear fit, boots and weapons (rifle drawn, aimed, fired, put away; the blood grenade)
  on both screens, the guest's back from the host, the self view off and on again, and the guest running with
  the fit on then off. Run it with a 1080p settings.cfg for detail: `-SettingsCfg <file>` with the `graphics
  low` preset's lines (`native/mod/sandbox.hpp` `LowGraphicsSettingsCfg`) but `rendering_width` /
  `window_right` 1920 and `rendering_height` / `window_bottom` 1080 gave 1920x1080 screenshots of both games at
  30 fps (run `20261117-220002`; the plain preset gives 1280x720).
* `gear-self.txt` (role solo, Fragile, self view) and `two-games-gear.txt` (role host, the guest Fragile with
  self view, `partner_collision=0`): the backpack and cargo on the bodies (docs/real-partner-body.md section
  12). Solo: the self view standing, walking and running, Sam with his real gear for comparison, a debug Fragile
  wearing our gear (`gear 4 1`, `real_spawn 3 1.6 1`) and a cargo change (`gear 3 3`, `1`, `0`: synthetic
  delivery cases). Two games: each side's own gear and the other screen's view of it, and the host's cargo
  change seen by the guest.
* `gear-full.txt` (role solo, Fragile, self view) and `two-games-full-gear.txt` (role host, the guest
  Fragile with self view): the full gear of v0.8 (docs/real-partner-body.md section 12). Solo: the self view
  with Sam's real gear, Sam for comparison, a debug Sam and a debug Fragile wearing copies of our gear
  entities and parts, a weapon from the equipment wheel (D-pad right held, stick up), mirror level 2, and
  G2's injected failures (`gear 5`, `gear 6`). Two games: each side's view of the other, many gear
  changes both ways (`gear 3 <n>` cycles, a prop respawn with injected start failures, props hidden
  behind the mod's back), then the guest takes a weapon from its equipment wheel.
* `two-games-gear-look.txt` (role host, the guest Fragile with self view, `partner_collision=0`): gear looks and
  the back cargo (docs/real-partner-body.md section 13). The guest walks up behind the host; the host's own back
  and the guest's view of it first with looks and the backpack pose off (the v0.8 view), then on; the cap put on
  through the host's accessory list (`gear 14 15 1`) gold, silver and colour 9 (`gear 15`), the suit colour
  (`real_outfit 4 9`), the host's side, synthetic stacks of 2, 5 and 9 cases on his back; then the guest walks
  past the host for her back on both screens, with 5 cases.
* `echo-gear-look.txt` (role echo, one game at full resolution, `echo_offset_m=1.4`, `echo_delay_s=0.3`): the same
  looks side by side: the echo partner (a Sam body wearing copies of our gear through every encoder and decoder)
  stands beside Sam, so each screenshot shows the real gear and the copies; looks off, then on; the cap gold, silver,
  colour 9; looks off again with fresh props (`gear 1 0` / `1`: the black cap of v0.8), then on; stacks of 3 and 9
  synthetic cases.
* `echo-hair.txt` (role echo, one game at full resolution, `echo_offset_m=0.9`): Sam's head on the partner Sam
  (docs/real-partner-body.md section 14). `gear 16 0` before the echo partner comes (the cutscene defaults),
  the camera round for both faces, then `gear 16 1`, the Bridges cap on (`gear 14 15 1`), the cap and the
  cyphead accessory off (`gear 14 53 0`); the camera a little each way for every state.
* `two-games-hair.txt` (role host, both players Sam, `partner_collision=0`): the same between two games, both
  directions. Each game pins its partner 1.6 m ahead (`collision 3 1.6`) and turns its camera a little, then
  round for its own Sam beside the partner. The host puts the gold cap on; the guest takes the cyphead off and
  puts a silver cap on, then off. Census of each game's own Sam and partner body at the end (`gear 9 0` / `1`):
  the head part flags must agree across the games.
* `two-games-looks-menu.txt` (role host Sam, the guest Fragile with self view, `partner_collision=0`): sections
  13-15 together between two games. The host walks ahead; on the guest's screen his partner body is pinned with
  its back to her (`collision 6 2.2`) and then facing her (`collision 3 1.6`), her camera turned a little for each
  shot and back. His back on both screens, the Bridges cap gold then silver (`gear 14 15 1`, `gear 15`) from
  behind and in front, the head census (host `gear 9 0`, guest `gear 9 1`), a stack of 5 synthetic cases; the guest
  walks past him for her back on both screens; then the guest opens Manage Cargo (START, A), must be shown as
  Fragile there (`[menu] showing 'fragile' in place of the menu's Sam figure`), turns the menu camera, closes it
  (B, START) and is Fragile in the field again.
* `outfit-probe.txt` (role solo, `pose_hook=1`): the partner Sam's outfit (docs/real-partner-body.md
  section 9). A debug Sam body 3 m ahead is dressed like our own Sam, then with explicit outfits. Then our
  own Sam's suit colour is changed (`real_outfit 4`) and the body follows.
* `two-games-outfit.txt` (role host): both players are Sam. Each game sees the other's Sam body in its gold
  suit. Then the host changes to colour 9, the guest to colour 0, the host to silver and back to colour 9
  (the guest's body must get colour 9 again after the variation change, `#2`); each time the other
  game's partner body follows.
* `name-tags.txt` (role echo, `name=TagEcho`, echo delay 6 s): name tags (docs/real-partner-body.md section
  10): the tag near, the self test above our own Sam, far (the echo offset puts the partner 40 m away; a
  camera sweep), none while the partner is behind the camera, none on the cuff map (START).
  `two-games-name-tags.txt` (role host): `two-games-real` with `name=TagPlayer` on both games: each shows
  the other's name with its role, `TagPlayer (host)` / `TagPlayer (guest)`.
* `two-games.txt`, `two-games-real.txt`, `two-games-real-fallback.txt` (role host): two games, see
  "Two games".
* `vehicle-echo.txt` (role echo, `echo_offset_m=4`, `vehicle_sync=1`): vehicle sync (docs/real-partner-body.md section
  22). `action vehicle_sync 9 -1094.4 276.9` places Sam beside the 100% save's parked purple roadster (where X got him on
  in `self-view-edges`; walking there with the stick missed it in two runs: the probe walk's length varies), then
  `until ... ours: roadster => pad X 150`; the echo copy (the roadster's hologram) with the echo Sam seated, a drive (hard
  left, straight, left: about 28 m, up to 13.7 m/s), stopped, looked at from four camera angles, off again (the copy stays
  parked), the copy override (`vehicle_sync 2 2` trike, `2 3` truck, `2 0`), and the mode switched off at run time.
  Evidence: `[vehicle] meter (5 s)` lines and the `vehicle_sync 3` trace (compare `trace tx` with `trace rx` + 4 m).
* `two-games-vehicle.txt` / `two-games-vehicle-guest.txt` (role host: host Sam, guest `fragile_suit` with self view,
  `partner_collision=0`): one player gets on its roadster and drives the same path, stops, gets off and is then placed
  more than 30 m from it (the copy goes); the other watches from `-1088.0 281.5` (about 5 m left of the parked roadster)
  with its camera untouched since the load, so the drive runs through the middle of its picture. The host drives in the
  first, the guest in the second (each watcher's camera must not have been turned by a drive of its own). Run with a
  1080p `-SettingsCfg`. The trace of both games is compared offline (the same QPC clock on one PC).
  `vehicle_sync=1` (the default) and `2` show the solid trike and truck copies (looks, packs; their collision turned off
  on each copy since section 22.11) with the roadster's hologram; `3` all three kinds as holograms (v0.13's default); `4`
  the roadster's only (the first milestone's default).
* `vehicle-garage-scout.txt` (role echo): the game's vehicle registry and the parking slots (`vehicle_sync 7`: the save
  holds trikes, a Kusanagi trike and trucks outside Mountain Knot City), then Sam on a grid over the garage lift and its
  buttons tried one at a time (none opened the garage menu; DPAD up opens photo mode).
* `vehicle-echo-trike.txt` (role echo, `echo_delay_s=0.5`, `echo_offset_m=4`): the roadster driven forward with the smooth
  mask 0 and back (LT) with 7, `vehicle_sync 13` at each segment's end (the frame-aligned meter); then
  `vehicle_sync 8 <side> <3 trike | 4 Kusanagi | 2 truck>` (beside the nearest of that kind, facing it) and X for each,
  a short drive, camera turns, off; the truck disposed of (hold START): the sender's "gone" path.
* `vehicle-echo-census.txt` (role echo): the census of the 100% save's vehicles (`vehicle_sync 19`: looks, carriers,
  child entities), then the truck and the trike ridden with the echo copy beside them (screenshots of both).
* `vehicle-echo-look.txt` (role echo, `echo_delay_s=0.5`, `echo_offset_m=4`): the gold truck and the purple / orange trike
  with the echo copy beside them, side views with looks and packs on, off (`vehicle_sync 14 0`, `15 0`: the copy in its
  own look, no packs) and on again; a short drive; the census of the copy (docs/real-partner-body.md section 22.7).
* `two-games-vehicle-look.txt` (role host, `graphics low`, `vehicle_sync=1`: the solid copies, the default since section
  22.11, which alone take looks and packs; also `vehicle-echo-look.txt`; host Sam, guest `fragile_suit` with self view): the host drives
  the gold truck, the guest the purple / orange trike, the host gets on the Kusanagi trike (its look not applied); the
  watcher's camera is turned onto its own vehicle before the drive (`vehicle_sync 18 2|3`) and onto the copy after the
  stop (`vehicle_sync 18 5`).
* `vehicle-echo-state.txt` (role echo, `echo_delay_s=0.5`, `echo_offset_m=4`, `vehicle_sync=1`; docs/real-partner-body.md
  section 22.12): the gold truck, the standard trike and the Kusanagi got on in turn; our vehicle's wear and lights
  (`our <key>'s state: wear ...`) on the echo copy (`wear / lights of the partner's ... on copy`, `... read back on copy
  ...`); side views with the looks on, off (`vehicle_sync 14 0`: the copy in its own look, the control) and on again;
  six synthetic cases on the truck's roof and three on the trike (`vehicle_sync 24`), then off; a short drive; the
  Kusanagi's wear and lights not applied (another model). Since section 22.13 also: on the trike, `vehicle_sync 1 3`
  (the hologram opt-in: `copy 'trike_hologram' shown`, screenshot `09b`) and `1 1` back (`09c`); the Kusanagi got on
  while the trike is still reported parked (`the partner's vehicle changed from trike to trike_kusanagi`: the copy comes
  back in its own look); then 64 s parked (`our parked vehicle ... still reported after 60 s`, `the partner's parked
  trike_kusanagi still shown after 60 s`, screenshot `11`). Final run `20261118-205413-vehicle-echo-state`.
* `two-games-vehicle-state.txt` (role host, `graphics low`, `vehicle_sync=1`, host Sam, guest `fragile_suit` with self
  view; section 22.12): the host's gold truck (rust-brown) with six synthetic cases, driven a few metres so the copy
  leaves the guest's own truck (overlap hiding), the guest's camera turned onto the copy (`vehicle_sync 18 5`); the
  guest's trike with three cases; the host's Kusanagi (not applied). The trike part's host views depend on the camera
  (run `20261118-202559`: rocks and another player's trike).
* `vehicle-echo-sound.txt` (role echo, `sound_sync=1`, `vehicle_sound=1`, `echo_delay_s=0.5`, `echo_offset_m=4`): our
  vehicle's sounds through STA1 v2 to our own Wwise objects at the echo copy (docs/real-partner-body.md section 22.9).
  The garage roadster: on, idle, forward, reverse (`sound_sync 3 30000`: the RTPC trace on both sides); the cuff map
  while seated (A, then B until `gate open again .*HandcuffDevice`); our sends held 3 s (`vehicle_sync 10 3000`);
  `sound_sync 4 0` / `4 1`; off; `vehicle_sync 1 0` (no vehicle reported). Then the standard trike (backed out with LT)
  and the truck. `sound_sync 0` after each step for the counters.
* `two-games-vehicle-sound.txt` (role host, `graphics low`, `sound_sync=1`, `vehicle_sound=1`, host Sam, guest
  `fragile_suit` with self view): the host's garage roadster with its own cuff map while seated (the sender's gate),
  the host's Kusanagi trike with the guest's cuff map while it drives (the receiver's gate) and its sends held 3 s and
  12 s, the guest's truck, the host's standard trike, got off, then `vehicle_sync 1 0` on the host. The watcher's camera
  is not aimed (the evidence is the `[psound]` lines; its screenshots may not show the copy). Since section 22.13 the
  truck step waits for `copy 'truck' shown` (the solid copy; run `20261118-211028` still waited for `truck_hologram`
  and failed there, games fine); final run `20261118-211341-two-games-vehicle-sound`.
* `vehicle-echo-collision.txt` (role echo): the copy override shows the truck's and the trike's solid copies, then their
  holograms, at the garage roadster's parked copy; `vehicle_sync 16` / `17` walk Sam into each from 1.5 m before its
  origin (from 5 m the walk drifted 2 m off the line, run 155304) and place him at its origin (`16 0.01`), and the same
  into our own roadster (the control); the roadster is got on and off again before the last part (its parked copy is
  reported for 60 s only before section 22.13; `vehicle_sync 8 1.2 1` turns Sam to face it first). Run `20261118-181155` (v0.13, the solid
  copies' collision still on): the solid truck stops him 2 m past its origin, he stands on the solid trike (1 m up); he
  walks straight through both holograms.
* `vehicle-echo-solid.txt` (role echo, `echo_delay_s=0.5`, `echo_offset_m=4`; docs/real-partner-body.md section 22.11):
  the solid copies with their collision off, at the garage roadster's parked copy (copy override `2 3` truck, `2 2`
  trike): `vehicle_sync 21` (their collision state), a view from 5-7 m, the centred walk from 1.5 m before the origin
  through it, Sam at its origin (`16 0.01`: dz must stay about 0.1 m) and 0.9 m before it (no Climb prompt). Then our
  own roadster got on, turned left out of its place, straightened (`lx=0`), and the solid truck copy pinned 8 m ahead of
  it (`vehicle_sync 22 8 0`) is driven through at full throttle; backed out with LT; the solid trike pinned 6 m ahead
  and driven through. The trace (`vehicle_sync 3`) shows the speed and height of our roadster along the pinned copy's
  axis (closest approach, speed before / in / after it, z steps). Final run `20261118-205827-vehicle-echo-solid`.
* `two-games-vehicle-trike.txt` (role host, `graphics low`, host Sam, guest `fragile_suit` with self view): the host's
  roadster in the garage (smooth mask 7 throughout since the review; until then 0 here, the baseline), the host's Kusanagi trike with its sends held 3 s and
  12 s (`vehicle_sync 10`), the guest's truck, the host's standard trike (backed out of its rocks with LT). The watcher
  stands 9-10 m beside its own copy of the vehicle and turns its camera onto it (`vehicle_sync 18` and `until ...
  camera aimed #n => pad none 200 rx=32767`). Note: `waitlog` / `until` search the whole log, so a regex must not match an
  earlier line (`ours: trike` matches `ours: trike_kusanagi`: `ours: trike (parked|getting|riding)`).
* `two-games-release.txt` (role host, the launcher's default keys: host Sam, guest `fragile_suit` with self view,
  `voice_sync=1`, `sound_sync=1`, `self_voice=auto`, partner collision on; the guest adds `audio_probe=1`): the release
  check of headgear, boots, the grunt mute and vehicle sync in one run. Her cap, then cap and glasses on both screens; her
  boots on the host's screen off, then on again with five frames right after (the boots prop must not show before it is
  posed and its parts mirrored); the first steps of her walk across his view; her walk, run and six jumps with the probe's
  bus meters and the `[voice]` counts; then the host's roadster drive seen by the guest (as `two-games-vehicle`), and
  the parked copy still there after he is placed away from it (`10-guest-after-host-left`; until section 22.13 it went
  beyond 30 m). Her camera faces the host for the mount (`06`) and is then turned back round
  (`@guest pad none 1300 rx=-32767`) to face his drive: without that turn (run `20261118-130121`) the copy left her view
  after the first drive frame. Run with a 1080p `-SettingsCfg`; final run `20261118-130839-two-games-release` (v0.11);
  after section 22.13 `20261118-211715-two-games-release` (default settings).
* `dev-tools-solo.txt` (role solo, `dev_tools=1`, `-SeedSaves complete-100`; docs/debug-actions.md "Dev tools"): the
  gates, the place list and two teleports, refill, heavy timefall then clear, all 14 vehicle kind / variant pairs (each 10 m
  ahead with its `[dev] vehicle check` line and a screenshot, then removed), repair, MULEs / BTs, boots, chiral crystals,
  infinite ammo, the real-save refusal (`dev_status 1 1`), the Dev tools page, last a 40 m fall with god mode 2 (Sam dies:
  god mode is no fall guard). Final run `20261120-041615-dev-tools-solo` (pass).
* `two-games-dev-tools.txt` (role host, `host_save=1`, `dev_tools=1`, `-GuestSeed profile-only`): the host's dev truck is
  shared (host ADD, guest mirror), the guest's dev trike is a dev request the host serves, the guest's remove is refused,
  the host's removal reaches the guest, the host's real-save override refuses the guest's request, the guest's world tools
  and its Dev tools page. Final run `20261120-041914-two-games-dev-tools` (pass).
* `story-points.txt` (role solo, `dev_tools=1`, `-SeedSaves story-pack`; docs/dev-tools.md "Story tools"; build the pack
  first with `tools\testenv\Story-Library.ps1 -Pack`): the story tools' byte checks, Continue, the probe's first state, the
  slot list, the Dev tools page's Story section, every story point of the pack loaded with `story_load` (its `[story] after
  the load of manualsave<N>` line and a screenshot each), the full mission list once, the real-save refusal (`dev_status 1
  1`, then `story 3`). `Story-Library.ps1 -Probe <run>` writes each entry's episode from that run. Final run
  `20261120-045106-story-points` (pass).
* `story-order-pick.txt` (round 37, G29; role solo, `dev_tools=1`, `-SeedSaves story-pack`): story points 11, 10, 13 and 12
  loaded in turn; at each `story 0` and `story_order 0 N` must name the same in-progress record (Order 2 id 20, Order 1 id 10,
  Order 5 id 60, Order 6 id 65), with `[story] order N record:` listing the DC nightmare records that share the Order No.
  (25320, 25130, 25610, 25630); `story 1` once (the full list); point 12: Order 4 is id 50, not 25500, then (optional steps)
  its start, `story 0` and `gear 0` (R3 on the right record). `nolog` fails the run if a nightmare record is ever picked.
  Final run `20261203-222930-story-order-pick` (pass, 142 s).
* `probe-body-bag.txt` (round 37, G26; role solo, `dev_tools=1`, `-SeedSaves story-pack`, `# select: probe`): can a hidden
  run make the body-bag seed? Point 11: `story 0` / `story 1`, `story_order 0 2` and `0 3`, `dev_places`, `gear 0`,
  `actor_census 1 4 300`, `story_cut 0` and `story_cut 4` on rows 6 / 9 / 10 / 11 (the cs01 scenes' origins); then (lab)
  `story_order 2 2`, `story_order 1 3` and the same reads. Run `20261203-233152-probe-body-bag` (46 steps, saves unchanged,
  0 game-server writes; its verdict is FAIL only because the optional `story_order 5 3` / `waitworld` failed: Order 3 has no
  order point): Order 3 ran (attempt 4) but no body bag appeared (35 world pieces before and after, carrier empty). The
  seed is captured by hand (docs/playthrough-plan.md "Seeds to capture").
* `story-seed-bodybag.txt` (round 37, G26; role solo, `dev_tools=1`, `-SeedSaves story-pack`, `# select: probe`): run it
  once `ep1-order03-pickup` is library entry 05: `story_load 15` must read Episode 1 with Order 3 (main, id 30) in
  progress, `story_order 0 3` attempt 4, `gear 0` at least one piece, `actor_census 1 4 5` a held order piece. Not run yet.
* `two-games-story.txt` (role host, `host_save=1`, `dev_tools=1`, `-SeedSaves story-pack -GuestSeed profile-only`): both
  probes read the same state after the host's Continue; the guest's load gate refuses, the host's allows; the host loads
  story point manualsave13 and the guest follows through M1; both probes then log the same Episode 2 state (crc equal).
  Final run `20261120-044929-two-games-story` (pass).
* `private-room-load.txt` / `private-room-load-vanilla.txt` (role solo, `dev_tools=1`, `-SeedSaves story-pack`; round 7,
  docs/real-partner-body.md section 33): `story_load 12` (Sam in the private room) with the self view on / off; screenshots
  and `log_status` every ~0.6 s, then `until` a screenshot named `room` is not black (mean 20 or more) within 9 s and the
  state is `PrivateRoom` with phase 0; the self-view one also waits for Fragile shown again (`waitnew`: the once-a-second
  `[self] shown=1` line after the room screenshot, not an older show line) and `nolog`s the stall guard.
  Final runs `20261122-185511` / `20261122-185557` (pass).
* `private-room-camera.txt` (role solo, `dev_tools=1`, `-SeedSaves story-pack`; round 12, docs/real-partner-body.md
  section 38): `story_load 12` with the self view on and the follow 4 trace on (`self_view 23 1`); 8 short full
  right-stick nudges (`pad none 200 rx=+-32767`: they pan the room camera) with screenshots; the room's Zoom In (the
  keyboard's T, or the pad's right stick press: `pad rs 300 keep`, held) with `zoom-*` screenshots; then `waitnew 60` for
  Sam's next camera reaction (`[gear] a new layout 292F (1 items,
  was <any>`, about 0.3 s before his world jumps 2.04 m toward the camera) and a burst of 6 screenshots; `until` a
  `[self] trace #N` block is logged. Checks: a `[self] follow 4 drawn root` line from a second with a world jump of
  1-9.99 m, a post-jump trace row with her drawn root under 1 cm from Sam's, and `nolog` of any post-jump trace row 10 cm
  or more off. Then (round 12 review) the same reaction drawn by the game itself: the trace and the self view off (Sam
  shown), `v00-sam`, then the Zoom In again (`pad rs 300 keep`) and timed bursts `vzoom-00..18` (vanilla Sam's reaction,
  seen directly; no wait on a log line: an optional step that fails fails the run, as the `?waitnew 60` of Prove run
  `20261123-145310` did, no reaction coming in 60 s without a zoom). Development runs `20261123-135612` (fail: checks of
  a rule since removed) / `20261123-140605` (pass); Prove `20261123-145727` (pass).
* `private-room-field.txt` / `private-room-field-vanilla.txt` (role solo, `-SeedSaves complete-100`): the user's way in:
  South Knot City's BRIDGES pad, hold B; ~23 s of screenshots + status, then the room drawn within 8 s more, playable
  within 30 s, `nolog \[gate\] OTGC WRITE` (the online gate's W3 drops the create-road request). The self-view one then
  needs `[self] shown=1` after the room screenshot (`waitnew`), the close-up hold's line and no stall guard. Final runs
  `20261122-185016` / `20261122-185201` (pass). With `action self_view 17 0` (v0.24) both kinds fail on the room check
  (black): the before runs.
* `two-games-private-room.txt` (role host, `launcherini local-test`, `-SeedSaves complete-100 -GuestSeed profile-only`):
  the guest (Fragile, self view) enters the private room from the BRIDGES pad with the same checks on her game, and
  `nolog \[gate\] OTGC WRITE` on both. Final run `20261122-190033-two-games-private-room` (pass).
* `boot.txt`: no input, a screenshot every 10-15 s for 80 s (title flow discovery).
* `alive.txt`: supervisor steps only (works with `-NoMod`): watch the game for 45 s.
* `fake-smoke.txt`: the ctest's fake game.

`-NoMod` (`--no-mod`) still deploys `winhttp.dll`, with a `session.ini` that has only
`automation=1`: the mod redirects the saves and does nothing else (no session, overlay,
automation channel or game hooks).

## Quickstart, go anywhere, inline steps, held sessions (v0.22)

### `start`: into the world with no menu steps

`start [continue | load <type> <index> | story <n>] [control <s>]` replaces the title flow every scenario carried (`waitready`,
`input attached`, a blind 20-25 s wait, `pad A`, `until ... local player entity => pad A`, `waitplayer`, the stick probe). The
supervisor writes `automation_quickstart=<spec>` into every game's session.ini (also into the launcher's own files of a
`launcherini` run; never an allow-listed `ini` key: scenarios cannot set it). The mod (`native/mod/quickstart.cpp`):

* only in a hidden run: `automation=1`, `ST_TESTENV_SUPERVISED` set, the saves redirected; otherwise one `[quick] ... REFUSED` line;
* skips the boot logos on every game (the splash page's own skip-all branch, `title_wait.cpp`, 6 byte checks: before only the
  host-held save guest had it) and watches the title page (`title_wait::InstallObserver`: the title menu's Update hook, observe
  only);
* once the title page has been up 3 s (the rule the guest's own title load uses) and the session global `[0x147BE6318]` is 0,
  calls on the game thread `Application.ContinueLastSave 0x142642A00` (`continue`: its full bytes, both RIP globals and its jump
  to the title load `0x142624A70` are checked) or the title load `0x142624A70(app [0x147BE6330], type, index)` itself (`load` /
  `story n` = `load 1 n`; entry `40 56` or a hook's `E9`, bytes from +6 checked). These are the calls the title menu's own
  CONTINUE / LOAD GAME end in, so a host-held save host's coop hook on the title load offers the save to the guest exactly as
  when A is pressed: `[coop] host: title Continue (type 0xF, index -1)`. A refused call (0) is tried again after 3 s, 3 times;
* makes no call on a host-held save guest (`[quick] ... this game is the host-held save guest`): the host's save loads it;
* logs `[quick] title Continue called (#1, the title page up 3.0 s, 10.0 s after ds.exe started) -> 1` and
  `[quick] in the world after 7.7 s from the call (17.7 s after ds.exe started)`.

A byte-check mismatch leaves the quickstart off with one line; the scenario's `waitworld` then fails (nothing is pressed blind).
Title-flow scenarios (the waiting title, W1, retries) keep their `pad A` steps.

Time to the world (supervisor clock, from the run's start to the step that proves Sam playable):

| | Before (menu steps) | `start` |
|---|---|---|
| One game, complete-100 | `waitplayer` ok at 36.6 / 37.9 s (`20261120-065135`, `121423-dev-tools-solo`), then a 6 s wait; the stick probe at 39.8 s (seat-pose) | playable and still at 18.3-18.8 s (`20261121-082732-quickstart-solo`, `082934-goto-places`, `083112-spawn-showcase`, `083403-dev-tools-solo`) |
| Two games, the launcher's Local test (`launcherini`, host_save) | `waitplayer` host 41-44 s, guest 50-54 s (`20261120-093802` .. `205445-two-games-launcher-local-test`); in control 59-61 s | both playable and still at 29.9-32.8 s (`20261121-083314-two-games-quickstart`, `083634-two-games-dev-tools`, `083901-steps-partner-goto`) |

Converted to `start`: `dev-tools-solo`, `two-games-dev-tools` (both pass, `20261121-083403`, `083634`). New: `quickstart-solo`,
`two-games-quickstart`, `goto-places`, `spawn-showcase`.

### `goto`: anywhere in the save's area

`goto <place>` reads `tools\testenv\places.txt` (`<name> <area> <x> <y> <z> # note`; the supervisor's `--places`, which
Start-TestRun.ps1 always passes). 20 places of area 200 (the central region: Mountain Knot / Lake Knot / South Knot City,
preppers, camps, the highway), all taken from the game's own delivery points (`dev_places`). The mod's `dev_goto`
(docs/dev-tools.md "Go anywhere") places Sam with the debug menu's teleport and watches the ground stream in; the step ends when
he stands there playable and still for 1.5 s. 4 km jumps settle in 3.8-8 s (`20261121-084610-goto-places`). Sandboxed saves
only (every hidden run). Only within the area the save is in: complete-100 is area 200 in every slot; other areas come from
other saves (`-SeedSaves story-pack`, `start story <n>`).

### Inline steps (`-Steps`): no scenario file

```powershell
pwsh -File tools\testenv\Start-TestRun.ps1 -SeedSaves complete-100 -Steps 'goto lake-knot ; screenshot lake'
pwsh -File tools\testenv\Start-TestRun.ps1 -SeedSaves complete-100 -LauncherIni -Steps '@guest goto mknot-road ; goto mknot-road ; screenshot a'
```

Start-TestRun.ps1 writes `<run>\steps.txt`: `role <-Role solo|host>` (or the Local test's `role host` / `graphics low` /
`launcherini local-test` with `-LauncherIni`), `timeout <-TimeoutSec>`, `start <-Start continue>` (none with `-NoStart`), the steps
(one per array element, per line, or separated by ` ; ` since `pwsh -File` hands an array over as one string), then `quit`.
`-Name` names the run folder (default `steps`). Proof: `20261121-083901-steps-partner-goto`.

### Held sessions (`Start-TestSession.ps1`, `Send-TestStep.ps1`, `Stop-TestSession.ps1`)

```powershell
$run = pwsh -File tools\testenv\Start-TestSession.ps1 -SeedSaves complete-100 -Steps 'goto weather-station' | Select-Object -Last 1
pwsh -File tools\testenv\Send-TestStep.ps1 -Run $run -Steps 'action dev_weather 2 ; wait 6000 ; screenshot rain'
pwsh -File tools\testenv\Stop-TestSession.ps1 -Run $run
```

The supervisor's `--hold`: after the scenario it takes step files from `<run>\inbox\NNNN.txt` (parsed as scenario lines of the
run's role; `start`, `ini`, `graphics`, `timeout`, `launcherini`, `guest`, `players` and `fakes <n>` are refused: the run is set up already) and answers
in `<run>\outbox\NNNN.json` (`ok` and every step's result). A failed required step skips the rest of that file; the session
goes on. It ends on `end` (Stop-TestSession.ps1), the run's time limit (`-TimeoutSec`, default 360 s: about 5 minutes from the
start; up to 1200 s, the lifetime cap follows), a game exit, or 60 s without a client heartbeat (`<run>\inbox\alive`, touched by Send-TestStep.ps1 while it
waits). Every end goes through the normal end of a run: final screenshot, quit, the game folder restored, the saves compared and
restored. Stop-TestSession.ps1 then checks `restored.txt` / `saves-restored.txt` as Start-TestRun.ps1 does and prints the
summary. Start-TestSession.ps1 starts the supervisor in the background (it has no window) and returns once
`<run>\session-ready.txt` appears; `<run>\session.json` holds its pid. Agents: Start, every Send and Stop in one foreground
command (one hidden run at a time still holds: the supervisor's mutex refuses a second one). Proof: `20261121-083749-session`.

### Smaller changes

* `waitnew <s> <regex>`: only lines written since the previous step started (each step records the logs' sizes when it starts).
* `<run>\progress.jsonl`: one JSON object a line, appended, never replaced (a reader may hold it open): `plan` (the step count,
  role, quickstart), `step` (index / total, line, ok, seconds, what, detail), `hold` (a held session's states), `end` (result,
  exit, failures, restored, saves_unchanged). For a task UI; `supervisor.log` stays the full record and keeps its format.
* `build-testenv\runs\current.txt`: the newest run's folder, when it started, `run` or `held session`.
* `<run>\fail-context.txt`: for every failed step, the step, the last 30 lines of each game's log and its `status.txt`.
* Start-TestRun.ps1 refuses to start while a run of the last 48 h was never restored (`restore.txt` without `restored.txt` =
  ok, or the saves' pair; checked while no other supervisor runs) and prints the Restore-TestRun.ps1 command for each. It never
  restores them itself: an old run's backup would put back files changed since. The supervisor refuses too while the game
  folder holds a hidden run's leftovers (`stranded_together\automation`, or a `session.ini` with `automation=1`): a backup then
  would record that run's DLL and files as the user's own.
* summary.json: `quickstart`, `held_session`.

## Outputs

`build-testenv\runs\<yyyyMMdd-HHmmss>-<scenario>\`: `summary.json` (result, end reason,
game exit code / seconds alive / CPU seconds, violation, windows seen on the private
desktop, restore notes, `saves_redirected` + `saves_evidence`, `saves_unchanged`,
`save_changes` (real tree, before restoring), `scratch_changes`, `cloud_uploads`,
`game_server_writes` (every `[gate] OTGC WRITE request` line of both games' logs: a request that writes to the game
 server; any fails the run), `online_blocked` (the online gate's dropped total, docs/world-sync.md) and `online_gate` /
`online_gate_ok` (round 5: each modded game's `[gate] online gate ON`; a game without it fails the run: without the gate
there is no OTGC logger and `game_server_writes` would mean nothing),
`exit_trace`, the last lines of the game's stdout, every step with its detail),
`supervisor.log`, `scenario.txt`, `game-stdout.txt` (ds.exe's own log), `game\`
(`stranded_together.log`, `saves-redirect.txt`, `exit-trace.txt`, ...),
`automation\*.png`, `automation\results.txt`, `automation\status.txt`,
`saves-before.txt` / `saves-backup\` / `saves-restore.txt` / `saves-after.txt` /
`saves-restored.txt`, `saves-scratch-after.txt` + `saves-scratch-changed\`,
`steam-cloud.txt`, `backup\` + `restore.txt` + `restored.txt`, `game-new\` (files that
appeared in stranded_together, e.g. the fake game's log).

Old runs are deleted automatically (`tools/testenv/Prune-TestRuns.ps1`, called by Start-TestRun.ps1 before each run;
every run keeps its screenshots, about 10 GB a day of testing): runs older than 3 days go, then the oldest while all
runs together are over 20 GB. Never deleted: the newest 25 runs and anything from the last 24 hours, a run whose restore
did not finish (`restore.txt` without `restored.txt` "ok", or `saves-restore.txt` without `saves-restored.txt` "ok"),
a run holding a `keep.txt` (pin a run by creating one), a protected run (one holding a `protect.txt`, or named in
`tools/testenv/protected-runs.txt`: runs that docs cite as evidence; an unreadable list stops the prune), links and
folders not named like a run. Nothing is deleted
while a supervisor runs. Each deletion is listed in `runs\prune.log`. `Prune-TestRuns.ps1 -DryRun` lists what would
go; `-KeepDays`, `-MaxGB`, `-KeepNewest` change the limits; `Start-TestRun.ps1 -NoPrune` skips it for one run and
`ST_TESTENV_KEEP_ALL=1` turns it off.

Exit codes: 0 pass, 1 scenario failed / game exited / save redirect not confirmed / real
saves changed / cloud upload / restore incomplete, 2 refused (preflight), 3 safety violation.

## Safety rules (enforced, not assumed)

* Refuses when any `ds.exe` runs, when Steam is not running, when `steam_appid.txt`
  exists, when `%LOCALAPPDATA%\KojimaProductions` and `%USERPROFILE%\AppData\Local\KojimaProductions`
  differ, and while another supervisor run is active (`Local\StrandedTogetherTestEnv`).
* Never `SwitchDesktop`, never system input (`SendInput`), never focus/foreground calls
  on the user's desktop. The children's job forbids desktop switching/creation.
* Kills only its own job. A window of the job on the user's desktop, a changed input
  desktop or a `ds.exe` outside the job ends the run at once (exit 3).
* Saves: backed up and hashed first, redirected by the mod (proven before any step,
  otherwise the game is killed or ends itself in DllMain), compared and restored after
  (see "Saves"). Every run, `-NoMod` included, deploys the redirecting `winhttp.dll`.
* The game folder is restored from `restore.txt` (also after a crash: `Restore-TestRun.ps1`,
  or Start-TestRun does it, up to 3 times, when `restored.txt` or `saves-restored.txt` is
  missing or says INCOMPLETE). The game-folder restore never touches paths outside the
  game folder; the saves restore only the save root recorded in `saves-restore.txt`.
* The game server: a hidden run's host plays signed in with the player's account, so the mod's online gate
  (docs/world-sync.md) is installed in every hidden run and drops the game's structure uploads, deletions, materials
  uploads, telemetry and likes (the likes manager's sendLike sender, W2) on both games; the supervisor fails a run whose
  logs show a write request (`game_server_writes`) and (round 5) a run whose modded game never logged `[gate] online gate
  ON` (`online_gate_ok`); the world-changing world tools refuse in a hidden run without the gate.
* 6 minutes of game lifetime per run at most (final screenshot, quit and kill included).
  Steam shows you as playing Death Stranding during a run.

## Test economy

Hidden runs are slow (a solo run about 2 minutes, two games about 4 to 7) and they share one machine with every other
agent's runs. Rounds 7 to 9 (v0.24.0 to v0.25.0) made 138 run folders, 108 of them passes, but only 74 distinct
scenario-and-build pairs: 34 passing runs repeated a scenario that had already passed on the same build (an implementer, a
prover, a fixer and a 25-run regression each running the same list). The rules:

1. **One run per changed behaviour.** The change's own scenario (new, or with changed steps) proves it once. A scenario is
   not run again unless the build or its steps changed.
2. **Before / after only for a fix.** A bug fix gets one run on the old behaviour (the `before` switch, a `-vanilla`
   baseline or the release build) and one after. A feature gets no before run.
3. **Reuse a passing run on an unchanged build.** `Select-Scenarios.ps1 -Reuse` finds it (below); an agent passing its
   work on says which runs passed on which build (`run-stamp.txt`) instead of asking the next agent to repeat them.
4. **No repeated regression stages.** Areas the change did not touch are not re-run "to be sure"; the selector's list is
   the regression set. A prover or a fixer runs only what its own change touched since the last pass.
5. **Release gate** = ctest (all of it) + `Select-Scenarios.ps1 -Base <last release> -Release` run once on the release
   build + one launcher Local test (`two-games-launcher-local-test`, which `-Release` always includes, last).
6. Probes (research, calibration) are capped by the round's rules (at most 2 per agent unless told otherwise) and are
   never part of a regression set.

### The selector (`tools/testenv/Select-Scenarios.ps1`)

```
pwsh -File tools\testenv\Select-Scenarios.ps1                                   # the working tree (and untracked files) vs HEAD
pwsh -File tools\testenv\Select-Scenarios.ps1 -Base v0.24.0 -Head v0.25.0 -Release -Explain
pwsh -File tools\testenv\Select-Scenarios.ps1 -Base HEAD~1 -Reuse                # leave out what already passed on this build
pwsh -File tools\testenv\Select-Scenarios.ps1 -Base v0.25.0 -Baselines           # a fix: add the touched areas' baselines
pwsh -File tools\testenv\Select-Scenarios.ps1 -Check                             # what ctest st_testenv_select_tests checks
```

It prints the scenario names (one per line, for a pipeline), the estimated time and the `Run-Batch.ps1` command lines,
one per seed set (the `-SeedSaves` / `-GuestSeed` / `-SandboxSession` its header's example command names; no seed named:
`complete-100`). `-Explain` shows each changed file's areas and the rule that gave them, each changed scenario, each
touched area's chosen scenario and the next cheapest ones. `-AsObject` returns all of it as one object.

How it chooses:

* **Areas.** `tools/testenv/test-areas.txt` declares the areas (self-view, partner-body, textures, texture-share,
  suit-defaults, gear, boots, held-items, private-room, world-sync, vehicles, vehicle-share, ride, voice, sound, launcher,
  host-save, save-guard, gate, ...) and maps paths to them: the first plain rule a path matches, plus every `~regex` rule
  whose regex matches a changed (added or removed) line of that file (lines over 200 characters, usage lists and log
  formats, are skipped). `real_body.cpp` always touches self-view and partner-body; its private-room code also
  private-room, its skeleton code skeleton. `no-run` areas (docs, unit tests, build files, research tooling, the launcher
  window) need no hidden run: ctest covers them. `implicit` areas (boot, saves, testenv) are covered by any run,
  `implicit-host` (link) by any two-game run.
* **Scenarios.** Every scenario's header names what it checks: `# covers: <area> ...` and, when it is not an ordinary
  proof, `# select: probe` (research, calibration, census, long or optional: never chosen), `# select: baseline` (vanilla
  or before runs: only with `-Baselines`), `# select: ctest` (`fake-smoke`) or `# select: release` (the Local test). A new
  scenario names the areas it asserts (waitlog / screenshot checks), not every area it merely passes through.
* **Cover.** Until every touched area is covered, the scenario with the lowest cost per newly covered area is added (ties:
  fewer areas, then the name). Cost = 60 s (build, backup, restore) + the median game time of its passing runs under
  `build-testenv\runs` (none: 60 % of its `timeout`), times 1.5 for two games. A scenario the change added or whose steps
  it changed costs half (the change's own proof is preferred); `-IncludeChanged` runs all of those.
* **Reuse.** `Start-TestRun.ps1` writes `<run>\run-stamp.txt`: the SHA-256 of the `winhttp.dll`, `StrandedTogether.exe`,
  `st_testenv_supervisor.exe` and `st_textool.exe` it ran. With `-Reuse`, a scenario whose newest clean pass (pass, no
  violation, saves unchanged, restored, online gate ok, no cloud upload, no game-server write) has the same stamp as the
  binaries in `build-testenv\Release` now, the same steps (its `scenario.txt`, comments ignored) and the same seed costs
  nothing and is listed as reused. Build before asking, so the binaries match the tree.
* **Keeping it honest.** `-Check` (ctest `st_testenv_select_tests`) fails when a scenario has no `# covers:` line or names
  an undeclared area, when an area has no scenario the selector may choose, when there is not exactly one release scenario,
  or when a tracked file matches no rule: a new source file needs a line in `test-areas.txt`, a new scenario its covers.

Example, the v0.25.0 release (`-Base v0.24.0 -Head v0.25.0 -Release`): 79 changed files, 42 of them no-run (docs, tests,
build files, the launcher window), 15 touched areas; selected: `fragile-suit-defaults-quick` (suit-defaults, textures,
self-view), `private-room-field` (private-room, gate), `skel-fragile` (skeleton, gear), `two-games-fragile-boots-own`
(texture-share), `echo-hair` (partner-body, outfit), `world-ladder-census` (world-sync: the gate's road rule) and the
Local test: 7 runs, about 25 minutes, instead of the 138.

## Tests (no game)

* `st_testenv_select_tests`: `Test-SelectScenarios.ps1`, the selector on a fake scenario folder, area map, runs folder and
  diffs (areas, `~regex` rules, the cover, `-Release`, `-Baselines`, changed scenarios, seeds, costs from history,
  `-Reuse`, `-Check`), then `-Check` on the repo.
* `st_testenv_tests`: command parser, scenario language (and every scenario file),
  session.ini text (incl. `automation_save_root`, `automation_foreign_saves`, the `--no-mod` file),
  the foreign-saves gate and byte check (incl. the site table against the installed ds.exe), the save
  redirect's path mapping (`saves::Map`: case, separators, `\\?\`, `.`/`..`, siblings,
  idempotence, log prefixes), backup/restore of a scratch game folder (incl. a tampered
  manifest), save manifests, the saves guard (backup, seed + probe, unchanged check,
  changed/removed/added files and folders restored, new files moved to `saves-added`,
  second check clean), Steam cloud_log filtering.
* `st_testenv_probe_private`: the probe through the supervisor (private desktop + job).
* `st_testenv_e2e`: `st_testenv_fakegame.exe` copied as `ds.exe` (imports winhttp like
  ds.exe, polls XInput through `xinput1_4` like ds.exe, D3D12 flip-discard), the real
  `winhttp.dll` and supervisor, `fake-smoke.txt`; checks decoded screenshots, the
  virtual pad reaching the game's own `XInputGetState`, `GetForegroundWindow`, quit,
  restore, and the save redirect: a scratch "real" save root (`--saves`), the fake game
  reads the seeded profile (also with `/`), writes a checkpoint through a temp file +
  `MoveFileExW`, creates a folder, copies, deletes, `MoveFileW`, `GetFileAttributesA`,
  enumerates (8/8 ok), the real root stays byte for byte identical, the writes are in
  the scratch copy, `saves=redirected` in the log. The fake game also keeps ds.exe's
  app-active rule (pads count only after `WM_ACTIVATEAPP(TRUE)`): it deactivates itself
  before the overlay attaches and again at frame 60; the e2e checks that the mod's post
  re-activates it, that the later `FALSE` reaches it as `TRUE`, and that the virtual pad's
  left stick (`pad none 300 ly=32767`) arrives. Skipped (77) while a ds.exe runs.
* `st_overlay_harness` section 10: the automation parts of the overlay.

## Using another save (`-SeedSaves`)

`Start-TestRun.ps1 -SeedSaves <folder or name under testenv-saves\>` replaces the save
*slots* (`autosave*`, `manualsave*`, `quicksave*`) in the run's scratch copy with the ones in
`<folder>\DeathStrandingDC\`. The user's `profile\`, `game_settings.cfg` and
`steam_autocloud.vdf` stay in the scratch copy, and the real saves are backed up, redirected away
from and verified exactly as in every run. `testenv-saves\` is git-ignored.

```powershell
pwsh -File tools\testenv\Start-TestRun.ps1 -Scenario echo-holo-100 -SeedSaves complete-100
```

**Why another account's save "is corrupted" (static, ds.exe).** The data part of
`checkpoint.dat` (after the `[Slot]` ini and the PNG; the three decimal sizes at the start of
the file give their lengths) and of `profile.dat` is: u32 magic `0xC0391E1D` (`0xC0391E55`
without the owner field), u32 seed, then everything XORed with one 16-byte key,
`MurmurHash3_x64_128(seed 42)` (`FUN_1418FE890`) of the seed plus 12 constant bytes (copied
from 0x143BA4460 to 0x14577B6B0 by a static initializer at 0x1417F3ED0). The key does not
depend on the account. Decrypted, the payload starts with the **owner**: u32 length +
`steam_<SteamID64>`; then the compressed save (`FUN_1418EC990`). The running account's owner is
the global string at 0x144598268, set by `FUN_1419FF950` as `"steam_%llu"` of
`ISteamUser::GetSteamID` (vtable +0x10); the writer `FUN_141A01B30` stores it into every save.
Three readers compare the two with the engine's string equality `FUN_14190B110`:

| Reader | Compare / branch | On a mismatch |
|---|---|---|
| `FUN_141A01ED0` (`sSaveDataAsynCallback`, mode 1: checkpoint loads, Continue / Load Game) | call 0x141A02932, `jne` at **0x141A02945** | `mov byte [r14+0x3A], 0x11`: the request is "broken", the menu shows *Save data is corrupted, and cannot be loaded.* (the data is still decompressed) |
| `FUN_1419FFA40` (synchronous read, e.g. the profile) | call 0x1419FFE3C, `jne` at **0x1419FFE4F** | returns false, `*mismatch = 1` |
| `FUN_1419FF5B0` (`SaveData: ImportDownloadedData`) | call 0x1419FF7DF, `jne` at **0x1419FF7F2** | state 0x11 |

`testenv-saves\complete-100` decrypts to the owner `epic_435f34e7...` (37 bytes): it was made by
the **Epic Games Store** build, not by another Steam account; the user's own saves say
`steam_<their SteamID64>`. Nothing else in the file is bound to the account, so the only thing in
the way is that comparison. A Cheat Engine "Disable Save Data Check" script almost certainly
patches exactly this (the `jne` after the compare, or the `mov [..+0x3A], 0x11`).

**The bypass (mod, `automation_foreign_saves=1`).** In `DllMain` (`st::automation::EarlyInit`),
after the save redirect is installed and its self-test passed, and only in a supervised
automation run (`foreign_saves::Decide`: key + `automation=1` + `ST_TESTENV_SUPERVISED` + redirect
active; otherwise nothing is written), the mod compares a 74-76 byte window at each of the three
sites with this ds.exe build (from the `mov rax,[0x144598268]` that loads the owner string,
through the call to `FUN_14190B110`, `test bl,bl`, the `jne` and the reject store). Only when all
three match does it turn each `jne rel8` (0x75) into `jmp rel8` (0xEB), one byte per site
(`VirtualProtect`, `FlushInstructionCache`); any difference installs nothing and logs where.
Nothing can fault: the image range is checked with `VirtualQuery` before it is read. Log line
(right after `[auto] saves=redirected`; also `foreign_saves=bypassed` in `saves-redirect.txt`):

```
[auto] foreign saves: check bypassed at 0x141A02945 (async checkpoint load FUN_141A01ED0), 0x1419FFE4F (sync read FUN_1419FFA40), 0x1419FF7F2 (ImportDownloadedData FUN_1419FF5B0)
```

The supervisor writes the key only with `--seed-saves` and the full mod (`te::WantForeignSaves`;
`--no-mod` installs no game patches) and records the log line in `summary.json`
(`foreign_saves`, `foreign_saves_evidence`). Normal play never sees the key (the launcher does
not write it; `config.cpp` only ignores it) and `Decide` returns `off`: ds.exe is not touched.
The redirect and the real-save check stay in force: a bypassed game only ever loads and writes
the scratch copy (its autosaves there carry the user's `steam_` owner). Tests:
`st_testenv_tests` (the gate, the supervisor rule, `session.ini`, the byte check with a
synthetic image, one differing byte, an already patched site, an unreadable image, and the site
table against the installed `ds.exe`), `st_testenv_e2e` (`--seed-saves` with the fake game: the
key is sent, the byte check refuses on a non-ds.exe image, the run goes on unpatched).

**What the 100% save does** (runs 14:34-14:44): Continue loads Episode 15 ("Pass the time until
the presidential inauguration") in a distribution centre's garage near Mountain Knot City, local
player at (-1100.2, 273.9, 352.5). The local player entity appears ~4 s after Continue but the
world keeps loading (black loading screen, 12-14% after 10 s) for another 5-20 s; then the player
entity is created again and Sam has free control (no scripted hold). Left idle for ~1.5 min Sam
sits down to rest. `echo-holo-100.txt` probes with 1 s pushes until Sam moves, walks 6 s
(16.8-16.9 m), turns the camera round and screenshots the hologram partner trailing
(`06-trailing-a`, `08-trailing-c`), then the debug menu (`10-debug-menu`).

Before the bypass: run 20261116-142026-seedload showed *Save data is corrupted* on Continue; with
the other account's `profile\` copied too, the game stalled before its first frame (run
20261116-141151-smoke: that `profile.dat` is `epic_`-owned too), which is why the user's
`profile\` stays.

## Two games (`role host`)

The launcher's local two-player test ([sandbox-and-local-test.md](sandbox-and-local-test.md)),
hidden: `Start-TestRun.ps1 -Scenario two-games -SeedSaves complete-100`.

* **Second game.** The supervisor starts the first ds.exe as before (`role=host`, UDP 27555 ->
  27556), waits for its save-redirect evidence, then starts a second ds.exe in the same job on the
  same private desktop with `ST_INSTANCE_DIR=automation\guest`: its mod folder
  `<mod>\automation\guest` (session.ini `role=guest`, 27556 -> 27555, `second_instance=1`,
  its own automation channel and scratch saves, removed with the automation tree), and the same
  evidence gate (`guest saves redirect: CONFIRMED`). `second_instance=1` renames ds.exe's
  single-instance mutex for that process only (`[mod] second instance: mutex=renamed (1 call(s)
  ...)`; without it the second ds.exe exits with code 1).
* **Guest seed (`-GuestSeed full|profile-only`, supervisor `--guest-seed`).** `full` (default): the guest's scratch
  is seeded like the host's (your saves, then `-SeedSaves`' slots). `profile-only`: the guest's scratch keeps only
  what is not a save slot (`profile\`, `game_settings.cfg`, `bindings.cfg`...): every `autosave*`/`manualsave*`/
  `quicksave*` folder is removed after seeding (`te::StripScratchSlots`, refused for a folder without the redirect
  probe, so never the real tree) and `-SeedSaves` is applied to the host only. That is the host-held save session's
  guest at a session start (docs/coop-session.md): it has no save of its own and gets the host's over the link.
  Logged as `guest seed: profile-only (N slot folder(s) removed ...)`; `summary.json` `"guest_seed"`; the guest's own
  "before" manifest is `saves-guest-scratch-before.txt` (so `guest_scratch_changes` lists only what the guest's game
  changed). Example:
  `Start-TestRun.ps1 -Scenario two-games-hostsave-continue -SeedSaves complete-100 -GuestSeed profile-only`. Ignored
  (logged) without a second game.
* **The host-held save scenarios** (`ini host_save=1`, docs/coop-session.md section 8): `two-games-hostsave-continue`,
  `-reload`, `-retry`, `-newgame`, `-linkloss`, `-late`, `-version` (all with `-GuestSeed profile-only`) and
  `guest-refuse-unredirected` (the `guest unredirected` directive); all pass (2026-11-19, docs/coop-session.md section
  9). `action coop_session 1 <ms>` drops every received datagram for ms on that game (hidden runs only; `@both` for an
  outage on both sides), `5 <type> <index>` / `6` / `7 [1|2]` make the host's in-world Load / QuitGame / checkpoint
  retry (`7 1` asks, `7 2` requests without a checkpoint), `8 3` gives the guest the game's own title menu back (the
  gate alone holds the title; `8 1` / `8 2` only touch the fallback panel, which the native title never shows),
  `two-games-hostsave-title-fallback` (`@guest ini coop_test_title_off=1`) proves the fallback panel,
  `two-games-guest-title-early` (GitHub issue #35, `launcherini local-test`, no quickstart: the host's logos play, so the
  guest reaches her title first) proves the waiting title from the title page's first update, before her first tick and
  before the host's title (pass: `20261209-223524`), `9 <type> <index>` lets a slot stand in
  for a New Game's first save. The title's New Game path for a pad: one DOWN from CONTINUE (on a title with a save), A,
  LEFT + A (the confirmation selects Cancel), A on the difficulty, LEFT + A, A on Change Text Size.
* **The shared real vehicles scenario** (`ini host_save=1`, docs/real-partner-body.md section 23):
  `two-games-veh-identity` (with `-GuestSeed profile-only`): the host's table, the guest's binding (all bound at 0.00 m),
  both pools dumped (`vehicle_dump`), then a guest `vehicle_summon 3` through its gate to the host and back (the exact-id
  mirror); passes (2026-11-19, section 23.9). `action vehicle_share 5 <0..3>` / `6 <kind> [m]` (hidden runs only) pick
  the guest's mirror path / set the removal bit on the nearest vehicle. Stage 2 (remote driving, ownership, state;
  section 23.19): `two-games-veh-summon`, `two-games-veh-drive` (host drives the truck, the guest's camera near it:
  `action vehicle_drive 9` puts the watcher beside the vehicle it follows, `vehicle_sync 18` aims the camera),
  `two-games-veh-drive-guest`, `-drive-trike`, `-drive-roadster`, `two-games-veh-handoff`, `two-games-veh-remove`,
  `two-games-veh-persist`, all with `-GuestSeed profile-only`. `vehicle_drive 1` logs each vehicle's owner, follower,
  placement error and corrections; `4`, `6`, `7`, `9` are hidden runs only. Smoke run 2026-11-19 (section 23.20); all
  nine pass in hidden runs on 2026-11-19 (section 23.22). The scenarios name counted log lines (`follower of ...
  attached #2`, `our Sam drives ... #2`, `got off ... (#2)`): `waitlog` matches the whole log, so a repeated event must
  name its count.
* **The riding together scenarios** (`ini host_save=1`, docs/real-partner-body.md section 24): `seat-measure` (one game,
  echo: the seats measured per kind and the solo carry), `two-games-ride-truck`, `two-games-ride-roadster`,
  `two-games-ride-trike` (the guest rides, then the swap: the host rides), `two-games-ride-forced` (link loss, crash,
  the game taking Sam, the driver getting off, a second hold that jumps off the reversing truck, a roll-over; the
  re-drive waits on the ride module's seat counter `our Sam is seated in the truck (#2)`, since part 1's blackout can
  start a new link session that numbers the drive and the attach again) and `two-games-ride-forced-host` (the same forced exits with
  the host as the passenger, without the roll-over), the two-game ones with `-GuestSeed profile-only`; all pass
  on 2026-11-19 (section 24.10). `ride_test 8` puts a game's Sam at the passenger door of the vehicle its partner drives;
  the boards and exits are counted in the log (`carried on the truck ... #2)`, `off the truck ... (#2, crash, forced)`).
  `two-games-ride-truck` ends with `ride_test 10` on the host (a request and the module's stop in one call: the late
  ACCEPT is ended, the host walks away). All re-run after the review fixes on 2026-11-19 (section 24.10). Since play
  test 2 their `pad X 800` at the door presses the game's own "Use Vehicle" (section 24.3). `two-games-ride-native`
  (`launcherini local-test`, `-SeedSaves complete-100` only) boards and gets off with real input only (the guest's and
  the host's X on the game's prompt, the host's F through `hookkey` to get off) and checks the ImGui fallback
  (`ride_test 12 0`); screenshots N1 / M1 (the prompt available), N2b / M2b (seated, both screens).
* **The vehicle sync and passenger safety scenarios** (play test 3 of v0.20.0; docs/real-partner-body.md sections 23.25
  and 24.13): `two-games-veh-route` (`launcherini local-test`, `-SeedSaves complete-100`): the guest's autopilot
  (`vehicle_drive 12`) drives play test 3's own road twice with the host carried as its passenger (getting off and on
  between the laps with F and X); the follower's per-second meter, every teleport with its reason, the health guard's
  lines at the big hologram, one odd drive frame (`vehicle_drive 10 9.8`: "not confirmed"). `two-games-veh-route-v020`
  is the same drive with v0.20's follower, landing check and crash rule switched back on (`vehicle_drive 13 1`,
  `ride_test 16 0`, `ride_test 17 0`): the "before" numbers (it fails nothing on an ejection).
  `two-games-veh-route-net` (`ini` files, `-GuestSeed profile-only`): the host drives, the guest rides and follows, both
  games' sends impaired (`ini test_net_latency_ms=60`, `test_net_jitter_ms=40`, `test_net_loss_permille=15`,
  `test_net_burst=2`: the UDP transport's lab impairment, hidden runs only, `[link] TEST impairment ...`). The
  autopilot's `[vdrive] autopilot: done (#n)` counts per game. Since v0.21 `two-games-ride-forced` expects the dead stop
  to be a confirmed crash the guest rides out in the cab (then gets off by choice), and no crash exit at all.
* **The passenger's pose and camera scenarios** (play test 3 of v0.20.0; docs/real-partner-body.md sections 24.14 and
  24.15): `seat-pose` (one game, `-SeedSaves complete-100`): seat-measure's route with the seated idle (the kept driving
  pose as the base, the IK arms), the passenger's ride camera at 1 s (`ride_test 21 1`) and close-ups with the ride camera
  off (`ride_test 20 0`). `two-games-ride-camera` (`launcherini local-test`, `-SeedSaves complete-100`): the guest's
  autopilot drives the truck on play test 3's road with a slalom (`vehicle_drive 21 0.45 2.5`) and the host rides; lap 1
  v0.21, lap 2 v0.20's pose and camera (`ride_test 22 0`, `20 0`, `25 0`); both games log `[ridecam] passenger|driver ...`
  every second and `[ride] hands (passenger|driver, ...)` every 10 s; screenshots C0 - C5 / V0 - V3 on both screens.
  `two-games-ride-pose`: the same on the trike's pillion (P / Q shots).
* **The passenger's boots** (v0.22, docs/real-partner-body.md section 24.17): `two-games-boots-ride` (`launcherini
  local-test`, `-SeedSaves complete-100 -GuestSeed profile-only`): the guest's Fragile stands 15 s (mark: unchanged) and
  walks 14 s (dropped), rides the host's truck down play test 3's road (the host's autopilot, 7 m/s, ~92 s) with the boots
  guard off (`ride_test 35 0`: the summary says LOST), gets fresh boots (`dev_boots 1 100`), rides it again with the guard
  on (`[ride] boots over the ride on the truck ...: unchanged; guard on, n wear ticks skipped`), walks again (dropped);
  the host drove both laps (its mark unchanged). `two-games-boots-ride-host`: the mirror, the guest drives, the host rides
  the trike's pillion and then the roadster (guard on: unchanged), the guest's own boots unchanged over the roadster lap,
  the host walks after (dropped). The Local test's host gets off with F (`hookkey 0x46 150`): its pad reads belong to the
  guest. A get-off step waits for `got off\)` (a save's own exit and seat back can come first). Both games run the meter
  (`ride_test 34 1`); `ride_test 34 2` takes the marks.
* **The seat back after a save** (v0.21, docs/real-partner-body.md section 24.16): `two-games-ride-save-resume`
  (`launcherini local-test`, `-SeedSaves complete-100`): the guest's autopilot drives the truck on play test 3's road, the
  host rides; 15 s in, at ~10 m/s, a save on the host (`save_guard 1 4 1`): held, the host's Sam put off for the capture,
  the save written, then `[ride] host: asking for the truck ...'s seat back after the save`, the guest's ACCEPT ("the
  seat back after a save") and `[ride] host: our Sam back on the truck's seat after the save`; carried to the end of the
  lap. `two-games-ride-save-host` turns the seat back off (`ride_test 29 0`): it checks where the save put him and loads
  it there.
* **The trike driver's back** (v0.23, docs/real-partner-body.md section 24.18; all `launcherini local-test`, `start`,
  `-SeedSaves complete-100`): `two-games-ride-trike-pack`: the host drives the Kusanagi, the guest rides the pillion,
  then the swap; `[ride] trike pillion: the driver's backpack and cargo hidden (... +0x4C7C 0x00 -> 0x03; #n)` on the
  driver, `[gear] the partner's backpack props hidden` on the passenger, `[gear] our carried cargo: 9 of 9 pieces hidden`
  and back to 0 after `shown again (the ride is over)`; P01-P03 / Q01-Q03 on both screens (before, seated, after); both
  games' `[smooth] fps` about 60 with `cap 60` (the launcher's rate). `two-games-ride-trike-pack-exits`: a crash
  (`ride_test 4`), the roll (`ride_test 5`) and the module's emergency stop with the hide held (`ride_test 36 1`, then
  `ride_test 9`: `shown again (the mod stopped)`); `ride_state`'s `trike pillion hide on, held 0 (N hide(s), N release(s))`
  after each. `two-games-ride-trike-pack-save`: a save asked of the game while the driver's hide is held is refused by
  the game itself (`refusal reasons 0x00000200`: Sam on a vehicle); on foot with the hide forced on, a save is written,
  the hide given back and that save loaded: the loaded inventory byte is 0x00 (never in the save).
* **The save guard scenarios** (`ini host_save=1`, `-GuestSeed profile-only`, docs/real-partner-body.md section 24.12):
  `two-games-ride-save-host` (a save on foot runs at once; a save while the host rides is held, the ride ends, Sam is
  put beside the truck, then the save is written; the host loads it and stands where he was put),
  `two-games-ride-save-guest` (the same with the guest carried; no boarding while a save is pending; the hold off: the
  ride's last-resort exit), `two-games-ride-save-none` (nobody rides: no hold, no delay) and `two-games-ride-save-break`
  (the guest carried: a second DSCreateSaveGame while the first is held (`save_guard 1 4 2`: the holder keeps one
  request); a save while the truck drives at 8 m/s or more (`save_guard 6 40 2`); a link blackout on both games with a
  save; a save pending while the guest boards (`save_guard 6`); a save posted while the boarding request is on its way (a
  1 s blackout on the host delays the REQUEST: the ACCEPT finds the save pending, the carry is refused, END to the
  driver); finally no request lost, dropped or not written (`save_guard 0`'s counters)). `save_guard 1 4` forces a
  save through the game's own DSCreateSaveGame into the run's scratch copy (hidden runs only); the game's post refuses
  one now and then while Sam is carried (reason `0x400`), so the scenarios ask with `until ... => action save_guard 1 4 1`.
  Each save is named in the log (`#N (forced save Fn)`) and its `issued` / `finished ok` lines say how it ran (`at once`,
  `after the hold`, `the hold was off`): `waitlog` matches the whole log, so the checks name the forced save's number
  (and `save_guard 2 <n>` logs `where (check n)`, so the reload's check matches its own line, not the one before the load).
  The game's autosave cooldown (7 s after an autosave) refuses a second forced autosave sooner. All pass on 2026-11-19.
  Round 33: a host-save guest's game refuses its own saves (`guest_save_refuse`, docs/coop-session.md "The guest never
  has a save"); `two-games-ride-save-guest`, `-none` and `-break` force saves on the guest on purpose, so they set
  `@guest ini guest_save_refuse=0` (`-host` and `-resume` save on the host only and need nothing).
* **The vehicle hit scenarios** (`ini host_save=1`, docs/real-partner-body.md section 25): `two-games-vehicle-hit` (the
  host's truck into the guest at ~28 km/h, the guest's truck into the host, the host's Kusanagi trike into the guest at
  40 km/h), `two-games-vehicle-hit-fast` (the truck and the trike at 40 km/h: knocked down, not killed; the passenger
  thrown off in a crash, D3-3), `two-games-vehicle-hit-off` (`@guest ini partner_vehicle_damage=0`: the guest is not hit,
  the host still is), `two-games-vehicle-hit-roadster` (the roadster both ways at ~35 km/h, the direct path with 0x158) and
  `two-games-vehicle-bump` (the guest's truck rams the host's parked trike, a head-on, the partner capsule's vehicle
  rule), all with `-GuestSeed profile-only`; all pass on 2026-11-19 (section 25.9). `vehicle_hit 8 <m>` puts a game's Sam
  in front of the vehicle its partner drives; `vehicle_hit 12 3 -22` puts the Kusanagi trike onto the trucks' straight
  road (its own spot faces rocks), `vehicle_hit 12 1 8` the roadster 8 m ahead of the truck (22 m behind it, it faces the
  road's raised edge). Each hit is numbered in the victim's log (`hit Sam (#2)`) and in the
  driver's (`reports (#2)`).
* **Steps.** `@guest <step>` sends a mod command / `waitready` / `waitlog` / `until` to the guest;
  `@both` a mod command to both. Each game's log is matched separately. A guest that exits after
  `@guest quit` does not end the run; otherwise either game exiting does.
* **`@guest relaunch` (round 50, r14): her cold start.** After `@guest quit`: waits up to 90 s for her game to exit (else ends
  that process alone and the step fails), writes her session.ini again (the mod takes it once at its start), starts ds.exe
  again with the same folder, environment and automation channel (stdout `guest-stdout-2.txt`), and confirms its save
  redirect as at the run's start (else it is ended and the step fails). A new process: nothing of the first one's memory. Her
  log starts over (the first one becomes `stranded_together.prev.log`, collected too; `waitnew` counts from the new log). Follow
  it with `@guest waitready <s>`. Only as `@guest relaunch`, no arguments. Scenarios: `two-games-guest-state-rejoin`
  (complete-100) and `two-games-guest-state-earlier` (story-pack; the host loads point 11 while she is away).
* **The second login.** The guest signs in to the game server with the same Steam account: the
  server refuses it and the game waits behind *"Unable to log in to Death Stranding game server.
  Launching in Offline Mode... Error Code: 50000"* until OK (run 20261116-155336, `zz-final-guest`).
  `two-games.txt` presses A on the guest until its partner spawns.
* **Real bodies.** `two-games-real.txt` (both `partner_body=real`, guest `my_character=fragile`) and
  `two-games-real-fallback.txt` (host real, guest hologram: the host falls back to the hologram) use
  `@host ini` / `@guest ini` for per-game session.ini lines. See docs/real-partner-body.md section 5.
  Behind the offline-mode notice the guest animates nothing, so it sends no joint frames: both scenarios
  press A on the guest first (run 20261116-192744 waited on the host first and failed).
* **Load.** Hidden games are never vsynced (`Present` answers OCCLUDED, the mod reports S_OK), so
  the first game rendered at ~1000 fps and starved the second (run 154851: the guest read its pad
  0 times for 40 s). `graphics low` writes `frame_cap=30` (the mod waits on the game thread once
  per presented frame): the host's CPU time per second alive fell from 8.1 s (run 154851) to 1.9 s (run 161556).
* **Frame rates.** `graphics low` also writes `"fps" "30"` and `"limit_fps" "30"` into the redirected
  settings.cfg (v0.23: a `launcherini` run without `graphics low <fps>` writes the launcher's Local test rate instead,
  60 by default: both games 58-61 fps, median 60.0, runs `20261121-133753`, `-133938`, `-134423`; the plain `graphics
  low` of the `ini`-file scenarios stays at 30, run `20261121-134129`: median 30.0; these are not the same code path:
  the launcher's choice reaches the hidden env only through its host.ini),
  and that limit wins over any frame cap: run 20261117-144836 stayed at 30.0 fps with the cap
  off. For other rates in two games write `graphics low 120` (the same preset with `"fps" "120"` and
  `"limit_fps" "120"`; run 20261117-154136: 64-69 fps each uncapped on this PC; earlier the same through
  `-SettingsCfg`, run 20261117-145300: about 80 fps), then `ini frame_cap=<n>` or, at run time,
  `action smooth 2 <fps>` (0 = off; docs/debug-actions.md "Smooth animation"). One game without
  `graphics low` runs uncapped (about 110 fps at 2560x1440 with two bodies, run 20261117-144357). The cap
  is loose: 30 gave 37-39 fps and 60 gave 73-78 fps; read the real rate from the `[smooth]` lines or
  `automation\out\status.txt`.
* **Windows (not working yet).** `local_window=left|right` (as the launcher writes): each game
  window gets a title bar and half of the monitor (`[overlay] local test: game window placed on the
  left half (0,309 1280x750, client 1264x711)`), and the subclass keeps that size when ds.exe asks
  for a full-monitor window (`kept the game window at 1280x750`). Still, at the end of runs 162418
  and 162635 both windows were back at `[0,0 2560x1440]` (`summary.json` `private_desktop_titles`
  now lists each window's rect): ds.exe resizes its window by a path the subclass does not see.
  The supported way today is the game's own Windowed option, set once per test window.
* **Graphics settings.** `graphics low` / `--settings-cfg <file>` redirect the game folder's
  `settings.cfg` to `automation\settings.cfg` (`appdir_settings=1`); `--game-settings <file>`
  merges `"Key" "Value"` lines into the scratch profiles' `game_settings.cfg`. Neither changed the
  boot resolution in runs 153540 .. 154718 (2560x1440 screenshots, see sandbox-and-local-test.md
  "Graphics"): kept as experiment tools.
* **Resources.** Every 2 s the supervisor samples each game: working set and private bytes
  (`GetProcessMemoryInfo`), CPU (process times, % of all logical CPUs), GPU dedicated/shared memory
  and 3D engine use (`\GPU Process Memory(*)`, `\GPU Engine(*)` performance counters, per
  `pid_<pid>` instance): `resources.csv` and `summary.json` `"resources"`.

Run 20261116-161556 (RTX 5080 16 GB, 64 GB RAM; both at 2560x1440 internally, 30 fps cap,
100% save, Episode 15 garage), whole run including boot and loading:

| | peak working set | avg working set | peak private | peak GPU dedicated | avg GPU dedicated | peak CPU | avg CPU |
|---|---|---|---|---|---|---|---|
| host | 4844 MB | 2934 MB | 10250 MB | 4880 MB | 2692 MB | 19.6 % | 6.0 % |
| guest | 4758 MB | 2756 MB | 10182 MB | 4875 MB | 2548 MB | 17.3 % | 5.8 % |
| both | 9582 MB (peak sum) | | 20407 MB | 9750 MB | | 36.9 % | |

System RAM never went below 17.2 GB free. Without the frame cap (run 154851) the GPU memory was
similar (host 4880 MB, guest 2861 MB while still loading) but the host used 25 % CPU on average
and the guest could not keep up. Two games need about 10 GB of VRAM and 10 GB of RAM on this
machine; a GPU with 8 GB will likely page.

| Run | Outcome |
|---|---|
| `20261116-154851-two-games` | both started, mutex renamed, linked; the guest never spawned the partner: it sat behind the offline-mode notice (found from `zz-final-guest`), and the host rendered uncapped |
| `20261116-155336-two-games` | frame cap on: both at ~30 fps; guest still behind the notice (screenshot shows it) |
| `20261116-155723-two-games` | **pass**: A dismisses the notice; both `partner=visible`, `link=connected`; screenshots of both |
| `20261116-160909-two-games` | window placement from the render thread: both games stopped presenting (deadlock); fixed by moving it to the window thread |
| `20261116-161556-two-games` | **pass** with side-by-side windows; the resource table above |
| `20261116-162226-two-games` | **pass** (same, final build) |
| `20261116-192744-two-games-real` | **fail**: the scenario waited on the host before the guest pressed A; the guest, behind its notice, sent no joint frames and the host's fallback to the hologram was permanent (both fixed) |
| `20261116-193151-two-games-real` | **pass**: guest sees a solid Sam, host sees a solid Fragile (hologram first while the guest was behind its notice, then back to the real body); 565 B per datagram |
| `20261116-193451-two-games-real-fallback` | **pass**: the host waits 3 s, falls back to the hologram and stays on it |
| `20261116-193649-two-games-real-cliff` | **pass**: a scratch copy of `two-games-real` with the guest as Cliff (not in the repo) |
| (runs above) | built before the Heartman leg latch (19:57) and ids 6-16 offered (20:05); see docs/real-partner-body.md section 6 item 1 for which build each run used |
| `20261116-202426-two-games-real` | **pass** on the final build (after the review fixes): guest sees a solid Sam walking, host sees a solid Fragile standing and running; 300/300 joint frames per 10 s, 565 B per datagram. `two-games-real-fallback` was not rerun on this build. |

## The launcher's own session.ini (`launcherini`, `-LauncherIni`)

The hidden two-game scenarios used to write their own session.ini (`ini host_save=1` ...), so they never ran the file
the launcher's Local test button writes: v0.18.0's button wrote no `host_save`, every scenario passed, and the user's
play test had none of the session's features. A scenario with the line `launcherini local-test` (role host, `graphics
low`, no `ini` lines) runs both games on the launcher's own files:

* `Start-TestRun.ps1` sees the line (or `-LauncherIni`), builds `st_launcher` too and runs `StrandedTogether.exe
  --write-session local-test --out <run>\launcher-ini --game-dir <game>`: `host.ini` and `guest.ini` from
  `core::MakeLocalTestInis` with the Debug options read from the game folder's launcher settings (read only).
* The supervisor (`--launcher-ini <dir>`, refused without the scenario line and the other way round) keeps every line of
  each file and swaps only where the saves are: `sandbox_saves` / `sandbox_foreign_saves` become the run's automation
  redirect (`automation=1`, `automation_foreign_saves=1` with a seed) and the launcher's header comment goes
  (`te::HiddenIniFromLauncher`; supervisor.log names the replaced lines). The launcher's `textures_dir` (the player's
  own Fragile's textures folder, round 6) is dropped the same way: a hidden game never reads the player's Documents
  (`two-games-launcher-local-test` checks `[config] textures_dir=- (none)` in both games). The deployed files are kept as
  `session-host-deployed.ini` / `session-guest-deployed.ini` in the run folder, `summary.json` has `"launcher_ini":
  true`. A guest file with `host_save=1` makes the guest's scratch profile-only (as the launcher's `local-guest`).

`two-games-launcher-local-test` (`-SeedSaves complete-100`): every session feature ON in both games from the
launcher's file (`[config] host_save=1`, the input split, coop, vshare, vdrive, ride, vhit), the guest's waiting
screen (W1), the save transfer, the start garage's roadster bound and driven by the host with the guest's follower
attached (G1), a summon each way mirrored within seconds without anyone getting on (S1 truck by the host, S2 trike by
the guest), the guest riding as the host's passenger (R1..R3), no `[coop] notice`, no FAULT. Run
`20261120-015937-two-games-launcher-local-test`: **pass** (22 vehicles bound 22; summons mirrored by the exact-id path;
ACCEPTED, Sam vs the seat mean 0.003 m; real tree unchanged, 0 uploads, both games exit 0).
Its screenshots are not aimed: the host's S1 / S2 face the roadster, and in R1 the garage pillar pushed the host's
camera into the truck's body, so the truck is not drawn around him (the guest's R1 shows both in the cab).

**A release package instead of the build (`-PackageDir`, round 49, M15 G130).** `Start-TestRun.ps1 -PackageDir <folder>`
(through Run-Batch: `-StartTestRunArgs @('-PackageDir', '<folder>')` from PowerShell) takes a folder holding an extracted
`StrandedTogether-<version>.zip`, checks every file against its `stranded_together\package.json` (missing or different:
refused), then deploys THAT `winhttp.dll` (the supervisor's `--mod`) and has THAT `StrandedTogether.exe` write the
`launcherini` files; the supervisor itself still comes from `-BuildDir`. `run-stamp.txt` hashes the package's two
binaries. Scenario `two-games-package-local-test` (`-SeedSaves complete-100 -GuestSeed profile-only`, `launcherini
local-test`, `start control 200`): both games' `[session] mod Stranded Together <build>` (compare it with package.json's
`build_id` in supervisor.log's matched lines), `[session] role host|guest, host_save 1, transport udp`, `[link]
CONNECTED`, `[session] peer: mod build ... the same`, the host's title Continue, the guest's save #1 written and her
world, both `[vshare] world ready`, both `[sync] partner body: real '...'`, no `[coop] notice`, no `FAULT`. Run
`20261206-194359-two-games-package-local-test`: **pass** (28 steps, 57 s; the package DLL d9f50943..., both games'
build 0.51.0+3f0a51-87 = package.json; saves unchanged, 0 game-server writes, stats guard on). The install, uninstall and
update checks that need no game: `tools\Test-Package.ps1` (docs/packaging.md "Checking a package").

`two-games-launcher-f9` (`-SeedSaves complete-100`, the launcher's file): the F9 debug menu and the mouse lock (play
test 2, v0.19.0: F9 never opened the menu in either game; the cursor walked out of the focused window). Root cause of
F9: ds.exe's message pump (`FUN_141A19350`) peeks with `PM_NOREMOVE` before `GetMessage`, so every key reaches
`WH_KEYBOARD` hooks first with `HC_NOREMOVE`; our hook ate F9 there (a nonzero answer removes the message) but toggled
only at `HC_ACTION`, which therefore never came. Every key is now handled at its first sighting (overlay_input.cpp
`KeyboardProc`). A physical key is impossible in a hidden run, so the scenario drives the two closest paths and says
which: `hookkey` (our installed hook procedure in ds.exe's call order) and `key` (a posted F9 through ds.exe's own pump
to our window procedure). Pass: `mouse_lock=1` from the launcher's files in both games, `[mouse] lock ON (local test)`,
the lock's decisions logged as "would hold" (never applied), F10 finds the other game's window both ways at the title
("would switch", nothing moved or activated), the startup hint names F10 in the world (H1), F9 opens the menu in both
games in the world (F1, screenshots) and a typed key reaches it ("the menu got 2 key(s), 1 character(s)"), F9 closes it,
the posted F9 opens it (F2) and Esc closes it. Runs `20261120-093235` and (final build) `20261120-094019-two-games-launcher-f9`: **pass** (both games exit 0,
real tree unchanged, 0 uploads). Run `20261120-092454` (same build, an earlier order of the scenario) also opened and
closed the menu at the host's title and over the guest's waiting screen with both paths; its only failure was the hint
check (the hint is not shown once the menu was opened), which led to the hint now waiting until the player is in the
world (it used to start during the loading screen). The physical proof is the user's next Local test: `[overlay]
keyboard hook: first key seen (vk 0x78, HC_NOREMOVE)`, `menu opened by F9 (keyboard hook, HC_NOREMOVE)` and, after
30 s of keys, the `HC_NOREMOVE / HC_ACTION` counts (no `HC_ACTION` at all means ds.exe's own hook sits above ours).

`two-games-launcher-views` (`-SeedSaves complete-100`, the launcher's file): what each player SEES, every screenshot with
that game's camera aimed at the vehicle (`vehicle_sync 18 <kind>`): V1 the guest's summoned trike standing in the
host's world and its own, V2 the host's summoned truck standing in the guest's world and his own, V3 the host driving
it (the guest placed 4 m beside it, `vehicle_drive 9 4 1`), V4 / V5 the guest riding as the passenger (standing,
moving), V7 the guest off. Run `20261120-060338-two-games-launcher-views`: **pass**, all of them on both screens.

`two-games-veh-block` (`-SeedSaves complete-100 -GuestSeed profile-only`, `partner_collision=0`): is the partner's real
vehicle solid for Sam on foot? On the start garage's floor, ten 300 ms steps of full stick at the vehicle's middle with
`log_positions` after each (the camera turned onto it within 6 deg: `vehicle_sync 18 <kind> 6`). Run
`20261120-021803-two-games-veh-block` **pass**: the roadster nobody drives (control) stops her 1.09 m from its centre
line; the truck the host sits on (her unit is the follower) 1.66 m, then she slides along its side at 1.57-1.62 m for
the remaining 2.5 s; the same truck parked after the host got off 1.66 / 1.59 m; the host creeping into her from 3.4 m
pushes her 2.7 m ahead of its front (never inside). Earlier run `20261120-020541` placed her on a road's lower
shoulder (she pressed into the slope) and `20261120-021010` had the same 1.67 / 1.69 m stops (there the creep then
carried her up onto the truck's front).

`two-games-features-off` (`-SeedSaves complete-100`, no `host_save` line in the scenario: what v0.18.0's Local test wrote;
since round 33 the guest's file says `host_save=0`, written by the supervisor, as the launcher writes it):
both games log `[coop] host_save=0 (...)` and `[coop] notice shown: co-op features OFF: host_save=0 ...`, the amber
banner was on both title screens (F1) and over the load into the world (F2) (round 40: no banner any more, nor an
info-log line: the text is in the log and the F9 menu header only; F1 / F2 now show no box, the log waits still apply),
`link-status.json` carries
`"features_off"`. Run `20261120-022427-two-games-features-off`: **pass** (real tree unchanged, 0 uploads). The
launcher-ini run's `link-status.json` has no `features_off` (everything on).

### Three games (`players 3`, `@guest2`; more than two players, stage 0)

`players 3` (with `role host` and `launcherini local-test` only) adds a third game, guest2: Start-TestRun.ps1 sees the
line and runs `StrandedTogether.exe --write-session local-test --second-guest`, which writes `guest2.ini` too (role
guest, `host_save=1`, UDP port 27557 to the host's 27555, `second_instance=1 instance_number=3`: its own mutex name
`...-StrandedTogether-3`) and gives the host `max_players=3`. The supervisor deploys it in `<mod>\automation\guest2`
(`ST_INSTANCE_DIR=automation\guest2`, its own scratch saves, always profile-only, `session-guest2-deployed.ini` in the
run), starts it once the guest's redirect is proven, waits for its own redirect, and collects it into `<run>\guest2\`
(log, automation, `saves-scratch-after.txt`); its game-server writes, online gate and stats guard are checked like the
others; `summary.json` gets `three_games`, `guest2_exit_code`, `guest2_saves_redirected`, `guest2_scratch_changes`;
`resources.csv` a `guest2` row. `@guest2 <step>` sends a step to it (`waitready`, `waitlog`, `waitnew`, `nolog`,
`until`, mod commands); `@both` stays host + guest. At the end the guests quit first. Scenario: `three-games-link`.

Stage 1 (presence): `three-games-presence` (seed `story-pack`, guest seed `profile-only`). The host's title Continue goes
to both guests (P1: `[coop] host: guest 2: offer #1`, both guests write the save and load in, the second guest's RESULT
ok); every screen draws both partners (P2: `[sync] partner body: real` and `[players] second partner body: real ... is
live`, `[tags] second partner label`; all three walk; every screen's `[players] second partner 10s` line must show poses,
joint frames and pose writes arriving, the body under 3 m from the newest pose and `torn +0 rejects +0 aba +0 wpm +0
faults 0`); the host's story follow reaches both guests (P3: `story_follow 9` + `story_save 1`, `STORY for guest 2's
offer #2`, both guests load save #2 and verify the host's story). Since stage 1 the second guest writes the host's save
too, so `three-games-link`'s old "guest2 never writes the host's save" line is gone.

Vehicles (v1.5.0): `three-games-vehicles` (seed `complete-100`). The host, then the first guest drive the truck while the second guest's game
follows it; the second guest claims it meanwhile and is refused; the host goes 3 km away and the second guest still sees it driven; she gets on
the parked truck herself and is put off with a line in the info log; the first guest quits and the host drives on. In the second guest's log every
`[vdrive] truck ... followed: placement error` line of the driving must stay under 0.5 m (mean).
### Fake guests (`players 4`..`8`, `fakes <n>`, `@fakes`; v1.5.0)

A PC runs two or three copies of the game, not eight. The rest of a session's players can be `st_fakepeer`'s fake guests
([testing.md](testing.md) "Fake guests"): each has a link session of its own, takes the host's save, has a name and a character,
and moves with the host's own animation, so every real game gives it a body.

```
role host
graphics low
launcherini local-test
players 5                      everybody: the host's max_players (the supervisor adds it to the launcher's file)
fakes 3 --path walk --radius 6 the last three of them, with st_fakepeer's options
start
fakes start 2                  (optional) when they come: two now, `fakes start` later for the rest
@fakes waitlog 60 2 of 2 in the world
@fakes @2 hide 5               an action for fake 2; without @2 for all of them
fakes stop
```

* The real games are `players` minus `fakes`: 1 (the host alone, the cheapest way to look at several bodies), 2, or 3 with `@guest2`.
  With the host alone fake 1 is guest 1, his ordinary partner: wait for `[sync] partner body: real 'sam'`, not for a `[players]` line.
* With no `fakes start` line they start right after the `start` line. `fakes start` first waits until every real guest is linked: a
  host gives his places in the order guests come, and the real guest must be guest 1. Fake 1 is then guest 2 (player 2), and so on.
* `@fakes waitlog` / `waitnew` / `nolog` read `<run>\fakes.log`, what they print: a line a second for each (where it is, what it
  sends, what it hears from whom and the longest wait), the counts of every message kind, `[fakes] 3 of 3 in the world`. Any other
  `@fakes` step is an action; it is done when each fake answered `done`.
* The supervisor starts the program from its own folder, in the run's job, and ends only that. It gives them the port and the secret
  through the deployed session.ini's copy, not on a command line. A fakes process that ends by itself fails the run.
* `resources.csv` gets `fakes` rows, `summary.json` `players` and `fakes`.
* Inline steps: `Start-TestRun.ps1 -LauncherIni -Players 5 -Fakes 3 -FakeArgs '--path walk' -Steps '...'`. A held session takes
  `@fakes` steps too.

**The load gate.** `players-load-8` puts 0, 2, 4 and then 6 fakes (two minutes) in a row 6 m before the host, with no frame cap, and
`python tools\testenv\players-load.py <run>` sets the phases side by side: the mod's tick (median and p99, `[perf] 60 s spread`, a line
only hidden runs write), the frame times, the host's upload, GPU and private memory, the bodies. It says whether the gate holds: a median
at most 2.0 ms above no fakes, a p99 under 8 ms, at most 1.5 GB more GPU memory, every body live and clean, no player's body taken for a
story NPC, nobody lost. The run takes about 9 minutes. The last phase was five minutes long and is two now: some five minutes into it the
host's world progress changed, every guest loaded his save (all bodies are gone for that long), and the game wrote its player profile to its
server, which a hidden run drops and counts as a failure (`20261222-204121` and `20261223-001345`, both FAIL). `players-fakes-4` proves the tools themselves with two fakes. `action perf 2` starts a new window for the cost line.

Proof: `20261222-172612-players-fakes-4` (two real games and two fakes, seed `complete-100`): both fakes took the host's save and were in his
world 14 s after they started; Fake 1's body live on both screens, 0 torn / rejected / failed writes; hide, leave and join, a new
character, the way behind him; the Fun state of both on both games. The host's tick 1.5 ms (p99 5.3) without fakes, 1.6 (6.2) with two; his upload
187 KB/s for four players. `20261222-173235-steps` (the inline options, the host alone and two fakes that walk): both bodies live; it counts
as failed for its own wait line (fake 1 is guest 1 there). `players-load-8`: the numbers are in docs/open-work.md "More than two players".

## Fragile's textures: the extraction check (`Test-TextureExtract.ps1`, round 6)

The launcher's "Extract textures" (docs/textures.md) starts no game, so it has no scenario file: the check is a script
that takes Start-TestRun.ps1's arguments and runs as Run-Batch's `-RunScript` (one at a time with every other run, posted
to devdash):

```
pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios textures-extract -RunScript tools\testenv\Test-TextureExtract.ps1 -Id r6-tex -Title 'Extract textures'
pwsh -File tools\testenv\Test-TextureExtract.ps1 [-KeepTextures]          # alone (refuses while ds.exe runs)
```

It runs `StrandedTogether.exe --extract-textures --out <run>\textures --allow-out-under <run>` (the build folder's
launcher; the game folder read only) and checks: exit 0 and a `done` line; all 31 sets extracted or skipped with a reason
(the sea otter hood's three BC6H normals are skipped by design); her suit (S0-S3) and boots (B0-B2) maps in `Original`;
every manifest row's file there with its size; the manifest hidden with the slot rows; `Original` read-only; all 81
seeds byte copies of their `Original`; her Colour's mean about (67, 71, 81); Sam's gold Reflectance's metal pixels about
(220, 176, 112) and his silver's grey-white; her Normal a tangent-space map; the sizes (2048 / 1024); a second run keeps
an edited seed byte-identical and says `kept`, and seeds a deleted one again; `--check-textures` names the edit; a run
ended in the middle of set 10 (`--cancel-after-sets 10`, a `.partial` left) followed by a full run leaves no `.partial`;
the game's `data` folder and `oo2core_7_win64.dll` (size + time of all 145 files) unchanged. Output:
`<run>\summary.json` (the usual verdict fields: no game, so `saves_unchanged` / `restored` are trivially true),
`supervisor.log` (one ok / FAIL line per check, `run PASSED (exit 0)`), `extract-*.log` (the extractor's lines),
`listing-before.txt` / `listing-after.txt`. The extracted pictures are game data: they are deleted at the end unless
`-KeepTextures`, and never copied anywhere else.

Run `20261122-095029-textures-extract` (batch `round6-t1`): **pass**, 19 checks, 18 s (the extraction itself 7.5 s for
284 pictures, 272 MB). Regressions with the launcher now writing `textures_dir`: `20261122-095109-two-games-launcher-local-test`
and `20261122-095328-two-games-fragile-suit` (batch `round6-t1-reg`): **pass**.


## Fragile's textures in the game (round 6 T2)

**Directive** `textures` (docs/textures.md): the run gets its own textures folder `<run>\textures`; every game's
session.ini then names it (`textures_dir=`, also on a `launcherini` run, where the launcher's own `textures_dir` is
dropped) and the run folder (`automation_run_dir=`; a hidden run's mod reads a textures folder only inside it). The
mod caches its built textures in `<run>\textures-cache`; the supervisor deletes both folders at the run's end
(`textures: the run's built-textures cache deleted (N entries)`).
- `textures extract`: the launcher's own extractor (`StrandedTogether.exe --extract-textures --no-previews
  --allow-out-under <runs>`, next to the supervisor) reads the installed game read-only into it (about 7 s).
- `textures pattern <checker|stripes|metal> <NN folder>`: `st_textool pattern` paints a bold generated pattern (no game
  data) over that colour folder's (or `Fragile boots` folder's, when the name says boots) editable pictures, as a user's
  edit would be. A boots folder's `Worn`, `Gold` or `Silver` subfolder too: `textures pattern metal 09 Chiral boots\Worn`
  (round 6 T3; nothing deeper, no other subfolder).
- `textures v024` (round 8): `st_textool v024` turns the run's extracted folder back into what v0.24's extractor left
  (Original's three Suit pictures copied over every colour folder 00..16, their seed rows set to Original's hashes, the
  manifest's `extract` 1): the upgrade case of the ready-made colours.
- `textures reset <NN colour folder>` (round 8): `st_textool reset` deletes that colour folder's three Suit pictures (the
  mod then wears the ready-made colour again; with the game running: the hot reload).
- `textures gen1` (round 9): `st_textool gen1` puts round 8's untouched gold and silver back into `15 Silver` / `16 Gold`
  (generator 1's satin metal, metal variant 3 today), their seed rows and the manifest's `extract` 2: a folder of the
  previous version (the next extraction replaces those 6 pictures; the mod wears the current colour meanwhile).
- `textures extract` as a step after `start` (round 9): the extraction while the game runs, as when the launcher's
  automatic extraction finishes after the game started (with no `textures` line before `start` the run's folder is
  created empty, so the game starts without a manifest).
- `textures extract-start` / `textures extract-wait` (round 9 review; after `start` only): the same extraction in the
  background while the next steps run (the launcher's automatic extraction while a game runs), then waited for and
  reported like `textures extract`; one still running at the run's end is waited for before the folder is deleted.
- `textures copy <NN folder>\<Suit - X.png | Boots - X.png> from <full path of a picture file>` (round 7):
  `st_textool copy` copies that file byte for byte (only read; any format, e.g. an image tool's JPEG) under one of the
  names the mod reads, in the run's textures folder only. The source is a full local path, so such a scenario lives
  outside the repo (a user's own pictures never go into it).
- `textures none`: nothing.
Lines before `start` run before the games start (a failure stops the run: "setup failed: textures ..."); later lines are
steps (a mid-run save: the mod's hot reload). Output in `<run>\textures-<n>.log`. The pictures (game data) live in the
run folder only while the run lasts: the supervisor deletes `<run>\textures` at the end ("textures: the run's textures
folder deleted"); nothing is copied anywhere else.

**launcherini and test switches**: a `launcherini` scenario may still add `ini` / `@host ini` / `@guest ini` lines for
`fragile_suit_colour`, `fragile_textures`, `textures_send`, `textures_receive`, `textures_hot_reload`, `textures_free`,
`textures_defaults` (round 8), `boots_look`, `boots_own_porter`, `held_items` (round 6), `room_outfit`, `fragile_hood`,
`hood_hair` (round 11), `hood_colour` and `hood_fold_hide` (round 12) (appended after the launcher's file under a "# testenv:" comment); any other key is refused as before. Since round 13 `hood_fold_hide` defaults to 1 and `two-games-fragile-skeleton` no longer sets it (its fold checks run on the Local test files as the launcher writes them; real-partner-body.md 37.8). The v0.23 tint scenarios
(`fragile-suit-colours`, `fragile-suit-tune`, `two-games-fragile-suit`, `two-games-fragile-suit-remember`) add
`ini fragile_suit_colour=1` (the tint is off by default now).

**Scenarios**:
- `fragile-textures-probe` (solo): `tex 9 1` (an in-memory checker), `tex 5 2` + `tex 2` (every slot, dumped), then
  `tex 5 0` (her suit's slots only); screenshots keep-all / filtered / after walking.
- `fragile-textures-solo` (solo): `textures extract`, a checker in `16 Gold`; gold = checker, silver = her own suit, a
  stripes picture saved mid-run (reload), `tex 4 0` / `1`.
- `two-games-fragile-textures` (`launcherini`, `-GuestSeed profile-only`): checker in `16 Gold`, stripes in `09 Mustard`;
  the host receives the guest's look over the link (about a minute per 2048 texture) and shows it; colours 9, 0, 16 (the
  last one from the host's cache); the host's own Sam stays gold. About 3 min 15 s.
- `two-games-fragile-textures-reload` (`launcherini`): the guest picks 9, the host saves and loads in the world, the
  guest follows; both re-dress the new bodies from the textures they have.
- Round 8, the ready-made colours (docs/textures.md "Ready-made colours"). The round-6 scenarios above
  (`fragile-textures-solo`, `two-games-fragile-textures`, `two-games-fragile-textures-reload`, `two-games-fragile-boots-own`)
  prove the v0.24 rule and set `ini textures_defaults=0`. `action real_outfit 4 <c>` changes our own Sam's suit colour
  byte on the redirected scratch save (docs/debug-actions.md), so Fragile follows it as she does in a real session.
  - `fragile-suit-defaults-quick` (solo, `-SeedSaves complete-100`): a fresh extraction, nothing painted but `05 Light
    grey` (a checker); the self view's Fragile in the ready-made gold (16: `ready-made (S0 S1)`), sky blue (13: `ready-made
    (S0)`), her own suit (0), gold again; round 12: her exo carrier dressed for each of those colours (`dressed for her
    colour 16 / 13 / 0`, the hood's colour: docs/real-partner-body.md 37.5); round 12 review: her colour apart from Sam's
    gold (`real_outfit 5`): the ready-made pink (`dressed for her colour 14 (... his colour 16)`, the user's case) and the
    painted 05 (`[tex] colour 5: her suit's fabric (the folder's Colour) averages (r, g, b): her hood in palette row N`, the
    carrier in that row; `nolog` of `her hood's colour row not measured`). About 65 s of game.
  - `fragile-suit-defaults` (solo): noon on the knot road, a debug Fragile (`real_spawn 16 -1.1 0`) next to Sam, both
    facing the camera; every colour 16, 0..15 (`c00`..`c16`, the contact sheet's cells); `09 Mustard` painted (a checker:
    `yours: 1 slot(s) (S0)`, `c09-painted`), then `textures reset 09 Mustard` mid-run (the hot reload back to the
    ready-made mustard, `c09`); the polished metal variant (`tex 11 3`, `c15-v3`, `c16-v3`); a second pass from the built
    cache. The `[tex] ready: manifest table` line comes only once a Fragile body wants textures: wait for it after
    `real_spawn`, never right after `waitplayer`.
  - `fragile-suit-defaults-rules` (solo): which pictures a painted folder wears. `textures extract`, `textures v024`,
    `textures pattern checker 16 Gold`, `textures extract` (the upgrade keeps 16 as the user's), then `textures pattern
    checker 15 Silver` and `textures pattern ao 05 Light grey` (only a painted Ambient occlusion). 16: `yours: 1 slot(s)
    (S0)` (S1 her own: the folder's Reflectance is v0.24's copy of her Original, never the ready-made shine); 15: `yours:
    1 slot(s) (S0), ready-made S1` (the unedited ready-made silver, byte for byte); 05: `yours: 1 slot(s) (S1),
    ready-made S0`; 13 ready-made.
  - `fragile-suit-defaults-upgrade` (solo): `textures extract`, `textures v024` (no re-extraction): the v0.24 folder already
    shows the ready-made gold and light grey.
  - `two-games-fragile-defaults` (`launcherini`, `-GuestSeed profile-only`): the host's camera on the guest pinned ahead
    (`collision 3`). The guest's ready-made gold and mustard travel as a RECIPE (`... (2 ready-made: recipe sent)`; the
    host `made here`, `complete ... made here 2`); a quick run of colour changes 1, 2, 3, 4, 14 on a slow host (`tex 12 3`:
    each make 2 s slower) drops the older looks' makes (`... no longer made here`) and shows 14 without waiting for them;
    `tex 12 4` makes the host's next make throw (as out of memory): the request still reports and the sky blue comes over
    the link (`not made here (out of memory while making it): asking the guest for it`, `received S0 ... valid`); gold
    again from the host's partner cache (`cache hit 2`).
  - `fragile-suit-metal-tune` (solo): the contact sheet's framing; gold and silver in the metal variants 0, 1, 2, 3
    (`tex 11`; round 9: 0 is the polished metal, 3 the round-7 prototype), and a second angle of 0 and 3.
  - `fragile-suit-defaults-auto` (solo, round 9): the game starts on an empty textures folder (`[tex] no .manifest.txt
    ...`, her own suit, `g16-own-before`); `textures extract` while it runs: the folder watch picks the manifest up
    (`[tex] ready: manifest table`, `look ... for colour 16 ...: ready-made (S0 S1)`), no restart; the polished gold and
    silver (variant 0: `g16-v0`, `s15-v0`, orbits) beside the round-7 prototype (`tex 11 3`: `g16-v3-prototype`,
    `s15-v3-prototype`); `textures gen1` while it runs: still `ready-made (S0 S1)` with the same look id
    (`s15-after-gen1`).
  - `fragile-suit-defaults-late` (solo, round 9 review): the game starts on an empty folder (`late-16-own-before`);
    `textures extract-start`, then 09 Mustard while it runs: the mod waits for the extraction's lock (`[tex] the launcher
    is extracting the textures: her looks wait for it to end`, no look of 09 built meanwhile, `late-09-during`), then
    builds 09 from the new index (`ready-made (S0 S1)`, `late-09-after`) and 16 (`late-16-after`), no restart.
  - `textures pattern ao <NN colour folder>` (round 8): st_textool writes only that suit folder's
    `Suit - Ambient occlusion.png` (a grey checker, no game data).
  - `tools/testenv/Test-TextureExtract.ps1` (no game): also the ready-made pictures of a first extraction
    (`defaults 48 0 0`) and the upgrade of a v0.24 folder with `16 Gold` painted and a subfolder of the user's in it
    (`defaults 0 17 1`, 00..15 byte-identical to the first extraction, `16 Gold` untouched).
  The supervisor also deletes the games' partner caches (`<run>\automation\cache\partner-textures`, the guest's under
  `<run>\guest\`) at the end: blobs received from or made for the other game are game-derived pictures too.
Pass also needs no `[tex] ... FAULTED`, no `[tex] refused`, no `NOT valid`.

## Held items (round 6)

docs/real-partner-body.md section 31: anything in a player's hand drawn on the other screen as a held clone of the item's
own resource, with its own skinned pose.
- `held-items-solo` (solo; a debug Fragile that mirrors us and wears our gear, `gear 4 1`, `real_spawn 16 3.0 1`; about
  2 min): from the tools radial (D-pad right held + right stick) the ladder (5 o'clock), the PCC (7:30), the climbing anchor
  (down), each equipped and with LT held; the ladder again (the 60 s spare); from the weapon wheel the spray (left) and the
  rifle (upper left, the cutscene-prop control); empty hands; then it waits for a put-away clone's removal after 60 s.
  `waitlog` on each `[gear] held clone '...'`, `gear 26 9` status lines, `nolog` of a held-clone fault or a byte check.
  Batch `round6-h`.
- `two-games-held-items` (`launcherini`, `-GuestSeed profile-only`; about 2 min 20 s): the guest equips and aims the
  ladder, PCC, anchor, spray and rifle (host screenshots `0N-host-sees-guest-*`, her own `0N-guest-self-*`), then the
  guest turns her camera round and the host does the ladder and the PCC (`1N-guest-sees-host-*`). `waitlog` on the
  receiver's `held clone <i> '<path>' shown` per item.

## Shots and the enemy freeze probe (round 15)

docs/enemy-sync.md section 7: the players' shots on the other screen (ship A) and the P1-0 freeze probe.
- `shots-probe` (solo, `-SeedSaves complete-100`; about 1 min): on the road by Mountain Knot City, the rifle from the wheel,
  our own shots echoed 2.5 m to the right through the whole replay path (`shots_echo 1 2.5`; stills `01-burst-echo-a..d`,
  `02-impacts`), then `shots_test 6 1` (a replay at our own Sam, the filter keeps it, `dev_god 0`) and `shots_test 6 0` (the
  filter drops it), then the leak test (`shots_test 0 16 200`). `waitlog` on the byte checks, the registry, `sent n=`,
  `replayed n=.. (muzzle [1-9]`, the leak line; `waitnew` on each test's own outcome (`ref match=1 .*kept \(nofilter\)`,
  then `ref match=1 .*dropped by the filter \(ref match\)`; as run, both steps were `waitlog ... ref match=[01]`, which
  the first test's line met twice); `nolog` of a shots FAULT or byte check failure. A probe (`# select: probe`): the shots
  proof is `two-games-shots`. Run `20261123-204732-shots-probe` (pass; its log has both outcome lines).
- `enemy-freeze-probe` (solo, `pose_hook=1`, `shots_sync=1`; about 3 min): at the MULE Camp Southwest of Lake Knot City, every
  MULE resurrected, our Sam 12 m from the nearest realized MULE (`enemy_probe 4 12`), a burst into the air, then each lever 8 s
  with the release and a 15 s watch (`enemy_probe 1 <lever> <mode>`), the 1 m/s driving test with the pose step. Run
  `20261123-204901-enemy-freeze-probe` (FAIL at its last teleport: our Sam had fainted; the results are in enemy-sync.md 7.2).
  Since the review (not run): `# select: probe`; Sam walked 3 s into the camp before the control; `?action dev_refill` before
  every lever; each lever waits for its own `done:` line (`waitnew`); lever 1 / mode 1 must log `hold=PASS ... release=PASS`;
  `nolog \[enemy\] probe lever=1 .*ABANDONED`.
- `two-games-shots` (`launcherini local-test`, no switch since round 16 (`shots_sync` on by default), `-GuestSeed
  profile-only`; about 2 min 30 s): A: the guest 7 m at the host's right side (`shots 3 7 90`; round 15: 8 m behind his right
  shoulder), her camera steered at him 15 deg off centre (`shots 9 15 0`, `shots 4 4 1`), the host fires a burst. B: the reverse (the host 7 m at
  her right), then an exact on / off pair from the host's camera (`action shots 2`: his beacon drops the fire bit and she
  stops sending, `02-pair-off`; `action shots 1`, `02-pair-on`). C (required): the guest 4 m in front of the host
  (`shots 3 4 0`), aimed within 2 deg (`shots 4 2`), fires at him (`dev_god 0` on the host); the host's status line (`action
  shots 0`, `waitnew`) must count `replay hits dropped: our Sam [1-9]...` with `kept 0`. `waitlog` on `combat parts: ours
  0x04 theirs 0x04: fire on` on both, the shooter's `sent n=` and the watcher's `replayed n=.. (muzzle [1-9]`. Run
  `20261123-205837-two-games-shots` (**FAIL**: the optional C line did not come, and a failed optional step fails the run:
  her camera stopped 7.4 deg off at 6 m, so no replay hit the host; before the review's changes). Round 16 adds D (the host's
  dev truck and postbox under her replays, `shots 5 1 6` / `shots 5 106 6`: dropped at the bullet, values unchanged) and E
  (the host alone at the MULE camp: the probe's MULE `shots 5 4 6` dropped as npc, the control `shots 5 4 -6`, and a cargo
  piece on the ground, `shots 6` / `shots 5 3 4`). Runs `20261124-093441` (FAIL only on an optional vehicle removal with no
  vehicle: removed; C passed: 6 dropped on his Sam, kept 0) and `20261124-093844` (FAIL at E's cargo line: the 4 replays hit
  nothing; everything before passed: C 4 dropped, kept 0; D truck and postbox dropped 6 each, unchanged; E MULE dropped 12).
  A's still still shows a rock between her and the host (he stands on an outcrop there); B's stills show her replayed burst.
  The guest-side visual (the host's shots on her screen) was unproven then (shown since run 112720; the pass below). Review fixes:
  A to D now on the flat road (`@both goto mknot-road`; the probe built its truck and postbox there); E's cargo piece is out
  of the gate (no replay hit it, and a failed optional step fails the run too); the start line is checked to its end
  (`(BT reaction off); muzzle 1, magazine effect 1`) and `nolog \[shots\] byte check FAILED` on both games; the status
  lines want `BT off` (`shots_bt_drop=0` by default). D's "unchanged" proves nothing alone: the non-lethal rifle wears neither
  target even in a control; the class counters are the evidence. Runs `20261124-112720` / `-114027` (FAIL at B: at
  `mknot-road`, beside the road rebuilder, her LT + RT fired nothing, HUD 30/222, no `sent` line; cause not known), so B to D
  now run on the outcrop (after A: `@guest pad none 0`, `@both goto -1153.4 338.0`, the guest 8 m behind his right shoulder,
  `shots 3 8 135`, her camera steered at him again, `camera aimed #2`; C waits for `#3`), where 093441 / 093844 passed them.
  Run `20261124-120631-two-games-shots` **passed** (A to E; stills: her view of his flash cloud, his view of her muzzle flash,
  the pair off / on; C our Sam 4 dropped, kept 0; D truck and postbox 6 each; E MULE 12).
- `shots-hit-drop` (solo, `-SeedSaves complete-100`, `audio_probe=1`, `dev_tools=1`; round 16, a probe): the sound windows
  (our own burst, then `shots_echo` replays with the muzzle only / with the magazine effect / with neither, `shots 8`, the
  audio probe's dump after each), then the aimed test (`shots 5`) on a dev truck, a dev postbox (`106`), at the MULE camp the
  probe's MULE and a cargo piece, each with its control. Runs `20261124-092442` (FAIL at the MULE line: classed "other",
  fixed) and `20261124-093019` (FAIL at the postbox line: classed "other", fixed); not run since the fixes (the two-game run
  093844 ran the same targets). Its optional cargo steps are gone (round 16): no replay ever hit the piece `shots 6` picks
  (46-47 m off at the camp, runs 093844 / 115147: its stored place is likely not the realized piece's), and a failed optional
  step fails the run (docs/enemy-sync.md 7.5). Run `20261124-121151-shots-hit-drop` **passed** (truck, postbox and MULE with
  their controls). A probe, never selected.

### Round 15 prove (2026-11-24)

Every run: game exit 0 (and guest exit 0), saves unchanged, restored, no violation, 0 cloud uploads, 0 game-server writes,
online gate ok.

| Run (`build-testenv\runs\`) | Result and cause |
|---|---|
| `20261124-080210-gear-self` | FAIL: `layout .* prop\(s\) removed`: the layout line reads `n prop(s) kept (m moved to another item), k removed` since abf5863 (2026-11-17); now `waitnew` on that form |
| `20261124-080431-gear-self` | pass (`cargo 3`: the three synthetic cases; the old `cargo 4` counted the waist weapon case, a white case before section 13) |
| `20261124-080635-two-games-all` | pass (`cargo 2` / `1`: the old `3` / `2` counted "the waist case each") |
| `20261124-080816-two-games-gear` | pass (`cargo 3`; the second check `waitnew`) |
| `20261124-081004-two-games-shots` | FAIL at C: the new steered aim stalled at 11 deg yaw / 6 deg pitch (stick 13000-15000 / 9000 in the aim stance) |
| `20261124-081347-two-games-shots` | pass: C aimed (`yaw -1.8, pitch 0.2 deg off`), `replay hits dropped: our Sam 7 ... kept 0`, health 1000 |
| `20261124-081606-two-games-vehicle-hit` | pass (the `waitworld 40` after A; three hits through the shared Sam damage detour) |
| `20261124-081850-enemy-freeze-probe` | FAIL: our Sam fainted after the decision lever (`snap refused: game state: Faint`) |
| `20261124-082211-enemy-freeze-probe` | pass with the shield (`enemy_probe 5 1`, 417 messages dropped); lever 1 / mode 1 `hold=PASS silent=FAIL release=PASS` (the held MULE hit him twice) |
| `20261124-082534-two-games-wardrobe-colour` | pass (14 written back, closed on 14 her pick, 16 not a pick, then 16 her new pick, remembered; the host's `colour 14 on` / `colour 16 on`) |
| `20261124-082721-two-games-ride-trike-pack` | pass with `waist_cargo=1` (the pillion hides all 9 pieces, hip pieces sent 0 meanwhile) |
| `20261124-082923-two-games-full-gear` | pass (final counts `cargo 3` / `2`: run 220107 had passed `4` / `3` on older lines of G2) |

The failed runs of 2026-11-23 (all safe): `215932-gear-self`, `220341-two-games-all`, `220511-two-games-gear` (stale counts:
the waist weapon case had not been drawn since section 13 and these scenarios had not run since), `221121-two-games-shots`
(C: her camera aimed in yaw only, by 120 ms pulses that went on after "aimed"; the shots went past his left foot into the
ground: `shots 4 <deg> 1` now steers yaw and pitch at his chest), `221339-two-games-vehicle-hit` (the offline-mode notice held
the host's load in Setup|SystemPause; `world ready` and `waitplayer` pass behind it), `215644-enemy-freeze-probe` (Faint).

## Enemy mirrors and the enemy shots (round 16)

docs/enemy-sync.md section 8: P1a, the host owning every enemy.

- `two-games-enemy-mirror` (`launcherini local-test`, no `ini` line since round 16b: enemy sync on by its `host_save=1`
  default; about 5 min):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-enemy-mirror -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`.
  Both at the MULE Camp Southwest of Lake Knot City, every MULE resurrected, both Sams invulnerable and shielded; the gate on
  both (`sync on (host|guest): ... (equal`), mirrors on the guest; census tags 1-4; the same MULE framed on both screens (01,
  02); the host fires into the air and the camp comes at him; round 16b: at a MULE's 10th replayed round the host faces his
  newest sent shooter (`enemy_look -2`, 12 m), the guest 3 m to his right then 10 m from the mirror he faces (`enemy_look -1`),
  both cameras steered at it and following it (hers `shots 9 12 0`: the MULE right of her body), then 16 pairs of stills
  `03-host-alert-x` / `03-guest-sees-alert-x` in turn; the damage policy (`enemy_shot_test` nohurt, then kept with a health
  drop: `health 1000.0 -> [0-9]{1,3}.` and `dev_god 0` required; its rounds level from 2 m since 16b); the guard (round 16b:
  the guest's own rifle at the nearest mirror, `enemy_look 0 5 1.0` and `shots 4 2 2` twice, stills `04-guest-fires-at-mirror`
  and `-b`; required: the log line `a bullet hit on a frozen mirror dropped (... our Sam's own round` and `mirror attacks
  (status): ... dropped at the bullet n (our Sam's own rounds [1-9]`: the replays' drops no longer count); the lease (the guest
  teleported to the Craftsman, 8 s, no settle wait since 16b: `mirrors n=0 frozen=0`). Also required since
  the review: a driver error window with p95 under 1 m, a posed mirror (`sync: ... posed=[1-9]`), and the enemy shots' `enemy
  sent n=[1-9]` (host) and `enemy replayed n=.. (muzzle [1-9]` (guest).
- After a run: `python -I tools\testenv\enemy-compare.py build-testenv\runs\<run>`: per census tag, the enemies realized on
  the guest within 250 m of her against the host's places (by GUID; the gate wants p95 within 1 m) and the unrealized ones
  within 1000 m (the far placement). It FAILS (exit 1) when the logs share no census tag or a tag has no mirrored enemy.
- Round 16: eight runs; `20261124-102741`, `-103118` and `-104304` (the final code) passed; the others failed on the scenario's
  own steps (fixed). Every run: saves unchanged, restored, 0 game-server writes, 0 cloud uploads, the online gate on. The
  muzzle of a replayed MULE round was never caught in a still (enemy-sync.md 8.3).
- Round 16b (enemy-sync.md 8.9): four runs; `20261124-124658` passed on the final code and the launcher's own files (pair a:
  the same MULE firing at the host on both screens, its tracer leaving its rifle on his, its round in flight on hers); the
  others failed on a shot test, two optional steps and a missed guard burst (each fixed). Each enemy replay's first hit is
  logged (`enemy replay #n's first hit`): the partner body. `two-games-launcher-local-test` (`20261124-125108`) passed with
  enemy sync on by default.

## Enemy hits (round 17)

docs/enemy-sync.md section 9: P2, her hits on the enemies the host owns and their outcomes.

- `enemy-hit-probe` (solo, `ini enemy_hits=1`, `# select: probe`; about 2 min 10 s):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios enemy-hit-probe -SeedSaves complete-100 -Id <id>`. At the MULE camp,
  resurrected, shielded: A the probe's MULE dumped and eight attacks' registry entries; B attack contexts owned by Sam / none /
  a Fragile body (`real_spawn 3 15 0`); C her rifle at the pick (steered, `shots 4 2 2` twice; optional: her burst can miss)
  with every DamageInfo on it logged (`enemy_hit_watch`); E the query (M2) at the head and the chest, then direct hits (M1) at
  the chest and the head; D direct hits until `OUTCOME ... none -> faint`, still `03-fainted`, dump 2; H a burst into the air
  and dump 5 (P1b-0); G 0x18 until `none -> sleep` and, optional (`?until`), 0x102 until `none -> restrained` (the bola never
  restrains through the apply: run `20261124-141609` failed only there).
- `two-games-enemy-hit` (`launcherini local-test`, no `ini` line: enemy sync and enemy hits on by default; about 4 min):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-enemy-hit -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`.
  Both at the camp, resurrected, shielded; the gate, mirrors and `combat parts: ... hits on` on both; A one test HIT (`HIT sent
  #1`, `HIT applied #1`, `HIT effect ... stamina`, `HITRES #1 ... applied`: a `waitlog`, the answer comes within ~60 ms);
  both rifles drawn and both cameras steered at the HIT's MULE (stills 01); her rifle at it (`shots 4 2 2`) until her
  `OUTCOME ... -> faint`, the host's `none -> faint (... cause guest` (stills 02); each 5 m from the lying MULE, the camera
  steered down at it (0.3 m up) for 03-a/b and 04 8 s later; the counters (`hits on mirrors at OnHit`, `hits: rx .. applied`),
  her outcome table (`faint`, and her own copy's stamina still `1000.0`: her world never applied her rounds); the lease
  (`mirrors n=0 frozen=0`). Afterwards `python -I tools\testenv\enemy-hits.py build-testenv\runs\<run>` (every HIT once on
  the host, none applied twice, no fault / receiver / world refusal, the fainted id her target, her mirror not released before
  her table showed the faint). **The gate is PASS only when Run-Batch's PASS and the script's PASS both hold**: Run-Batch does
  not run the script.
- `two-games-enemy-hits-off` (`launcherini local-test`, `@host ini enemy_hits=0`: a partner without the hits, as an older
  build): the host's `hits OFF: enemy_hits=0`, her `combat parts: ... hits off (the partner has not`; her rifle at the nearest
  frozen mirror (as the mirror gate's guard step); her own rounds dropped AT THE BULLET (`a bullet hit on a frozen mirror
  dropped (... our Sam's own round`, `bullet hits on mirrors dropped at the bullet [1-9] (our Sam's own rounds [1-9]`), `sent 0
  (hits off`; no HIT sent, applied or refused, no round passed to Entity OnHit. Area `enemy-compat`.
- Test areas (test-areas.txt, review round 17): `enemies` (the census, the freeze probe), `enemy-mirror` (P1a:
  `two-games-enemy-mirror`), `enemy-hits` (P2: `two-games-enemy-hit`), `enemy-compat` (`two-games-enemy-hits-off`) and
  `enemy-own` (P1b / P1c: an auto run area since round 21, its gate `two-games-enemy-camp`; the old P1b probe
  `two-games-enemy-own` stays `select: probe`).
- `two-games-enemy-mirror`'s guard step accepts, since round 17, her own round dropped at the bullet OR passed to Entity OnHit
  (dropped there and sent as a HIT: `hits on mirrors at OnHit [1-9] (ours [1-9]`); not rerun this round: it must run before
  the release (the pose slots, the enemy-shots mask and the bullet rule changed under it).
- Round 17: the probe three times (`141105`: her rifle never fired, LT and RT pressed together; `141352`: her burst went over a
  crouched MULE from 19.5 m and no test hit ran in solo (the world gate needed a session: fixed); `141609`: every step but the
  optional restraint), the gate three times (`142051`: the HITRES `waitnew` raced; `142244` PASS with stills from 8-10 m that
  showed grass; `142649` PASS, the stills on the contact sheet), then `two-games-launcher-local-test` (`142959`) PASS with hits on
  by default. Every run: saves unchanged, restored, 0 game-server writes, 0 cloud uploads, the online gate on.


## Enemy ownership (round 17, P1b)

docs/enemy-sync.md section 10: ownership by proximity (`enemy_owner`, off by default).

- `two-games-enemy-own` (`launcherini local-test`, `ini enemy_owner=1`, `# select: probe`: never chosen by Select-Scenarios
  until it passes; about 3 min 20 s when it runs through):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-enemy-own -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`.
  At the MULE camp, both shielded; `own on` on both; A the take (the guest 12 m from the nearest frozen mirror, the host at the
  camp spot: `OWN id=.. -> guest (proximity`, `taken here`), both framing it (stills 01), census tag 1, `owned here: n=[1-9]`;
  B back while calm (the guest 40 m behind the host's body, before her owned MULE notices her: `-> host (far`, `back here`,
  `given back here`, a mirror again; stills 02); C taken again at 0202F (the camp's rifleman), her burst into the air, `enemy
  sent` (guest), `enemy replayed .. (muzzle` (host), the host's followers' error, stills 03 (16 pairs), census tag 3; D the
  guest to the Craftsman (forced back by range, the phase raised); E the status counters (`waitnew` after `enemy_sync 0`),
  `enemy_sync 8 0`, `enemy_sync 2`;
  last, an enemy replay's first hit on the host being the partner body. Afterwards `python -I tools\testenv\enemy-compare.py
  build-testenv\runs\<run>`.
- Round 17: 8 runs, none passed: `150947` / `151238` (the camp phase rule), `151458` (the save step: the game refuses a save in
  the camp), `151701` / `151942` (her owned MULEs alerted before the calm back), `152417` (her owned MULEs carried no gun),
  `152731` (all of A, B, C but the first-hit line: 0 of the replays' first hits the partner body; the contact sheet),
  `153216` (the rifleman did not fire within 45 s). D and E never ran.


## Enemy ownership per camp (round 21, P1c)

docs/enemy-sync.md section 13: a MULE camp changes owner as a whole (`enemy_owner`, on by default with `enemy_hits` since this
gate passed).

- `two-games-enemy-camp` (`launcherini local-test`, `ini enemy_owner=1`; about 3 min; area `enemy-own`, also covers
  `enemy-hits` and `shots`):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-enemy-camp -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`.
  At the MULE Camp Southwest of Lake Knot City (cp 04004: 10 MULEs, spread 120 m, so its margin is 40 m), every MULE resurrected,
  both Sams invulnerable, her body shielded. A the proximity take (the guest 15 m from her nearest mirror, the host at the camp
  spot: `camp cp 04004 -> guest (proximity: n=10`; stills 01, census tag 1); B the calm back (the guest west at 1350 1050:
  `-> host (the host nearer`; stills 02); C an outcome carried (a forced take, `enemy_camp 3 0 0` faints her nearest owned MULE,
  a forced back: `outcome carried: her faint -> faint here (k 0)`; stills 04 both framing the fainted MULE); D a fight (a
  forced take, her rifle burst, her owned MULEs' phase 0 -> 3..5, `kept by the guest .. alerted on her side` with the host 6 m
  from one, the host's test HIT relayed `relayed HIT #.. attack 0x47 from the host: applied to hers`, `enemy sent` /
  `enemy replayed`, stills 03 (8 pairs), census tag 3, then the guest to the Craftsman: a forced back by range); E the counters
  (`no-owner>1s 0`, `two-thinking 0`, `camp rows .. carried [1-9]`); U the unloaded take (the host at Mama's Lab, the guest at
  the camp: `-> guest (not loaded on the host`, `no mirror here: it ran here already`; still 05). Afterwards
  `python -I tools\testenv\enemy-compare.py build-testenv\runs\<run>` (tag 1 is the check; tag 3 is mid-chase, recorded).
- The P1a / M0 / P2 regressions that stand the guest near a camp (`two-games-enemy-hit`, `two-games-enemy-mirror`,
  `two-games-enemy-statues`) pin `ini enemy_owner=0`: they test the host-owned mirrors they were written for; the camp gate
  covers ownership on. `two-games-enemy-hits-off` keeps the defaults (the host's `enemy_hits=0` turns ownership off there).
- Round 21: 6 gate runs (`081930` the geometry: the camp's 120 m spread made the host only 34 m farther; `082221` a regex
  (`camp \S+` cannot match `cp 04004`); `082412` / `082644` `waitnew` raced lines logged before the step: `waitlog`; `082959`
  U: the unloaded camp's stale caution phase blocked the take (rule fixed: the phases count only on a loaded camp);
  **`083424` PASS** (204 steps, 173 s)). Regressions on the final code: `two-games-enemy-hit` `084302` PASS (and
  `enemy-hits.py` PASS), `two-games-enemy-statues` `084534` PASS, `two-games-enemy-hits-off` `084753` PASS.
- `two-games-enemy-demens` (round 45, M11 G87 + G88; `launcherini local-test`; about 2 min; areas `enemy-own`, `enemy-hits`,
  `shots`; [enemy-sync.md](enemy-sync.md) 34):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-enemy-demens -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`.
  Both games at the Terrorist Camp Northwest of Mountain Knot City (`terrorist-camp-nw`, Demens), every enemy resurrected, both
  Sams invulnerable. The id table: both say `kCap2EnemyIdtab`, the host sends its {id, GUID} pairs, she adopts his print, sync on
  with `idtab: bound only on the same GUID`. G87 A: `enemy_sync 10 1 -1` makes her GUID for one mirror's id differ: released and
  refused (`ANOTHER GUID`), cleared: bound 150 again. G88: ownership off (`enemy_sync 8 0`), the host's test HIT 0x47 on a
  Demens (`HIT applied`, her `HITRES ... applied`), his rifle in the air (`[shots] enemy sent`, her `enemy replayed (muzzle`);
  ownership on, a forced take of the camp (`enemy_own 0 2`) and a forced give-back (`enemy_own -5 1`). The reinforce guard's
  check (`enemy_sync 10 2`: refused). G87 B: `dev_enemies 1` on the host only after sync is on, 15 s, her `enemy_sync 10`:
  `every one the same GUID in both worlds`; nolog `NOT the same GUID in both worlds`. Round 45 runs: `231041` (a regex: `frozen
  mirror here`), `231227` (`waitnew` raced the `own on` line logged in the action's tick: `waitlog`), **`231448` PASS** (112
  steps, 106 s), **`231931` PASS** on the final build (123 s). Round 45 review fix, G87 G: `enemy_sync 10 3 1` (her test: the
  host's world counter read as moved on): `the host's world moved on without hers`, `print dropped`, `sync off: the host's
  per-GUID id table is not here yet`, her status `HIS WORLD MOVED ON WITHOUT HERS`; `enemy_sync 10 3 0`: adopted again (`bound n
  of host`), frozen mirrors `every one the same GUID` ([enemy-sync.md](enemy-sync.md) 34.5): **`20261206-024901` PASS** (123
  steps, 236 s). Review fix (waitlog lines a line from before their cause could satisfy): the `[shots] enemy sent` / `enemy
  replayed` checks are `waitnew` (the camp fires from the HIT legs on; in `024901` both matched lines 15-17 s before his rifle
  leg), and after each forced ownership change her line comes first as a `waitnew` right after the action, then his (`back here`
  as a `waitnew`; the forced camp line, the only one of its kind, as a `waitlog`): **`20261206-031024` PASS** (123 steps).
- `two-games-enemy-corpse` (round 45, M11 G90 + G89; `launcherini local-test`; about 100 s; areas `enemy-hits`, `enemy-own`;
  [enemy-sync.md](enemy-sync.md) 35):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-enemy-corpse -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`.
  Both at the Demens camp, every enemy resurrected, both Sams invulnerable and shielded (`enemy_probe 5 1`: dev_god 2 alone let
  the camp knock her down). Both say `kCap2EnemyCorpse`. Ownership off; her test HIT 0x47 on the Demens she faces; her lethal
  test HIT 0x01: refused and the one native line (`lethal notice "Co-op: lethal rounds have no effect`). The host's lethal test
  hits (`enemy_hit 0x01 12 0`) kill it: his `on the host: ... -> lying`, hers `the host's is lying`, `its lying frame is kept
  here`, `kept lying`. She goes 398 m away and back: `frozen again lying`. The host's test states (`enemy_sync 11 2|1|5 0`):
  hers `hidden here (kept frozen) (the host's carried`, `kept lying (the host's lying`, `released hidden (the host's gone`;
  his `dev_enemies 1`: `the host's is alive again`. Round 45 runs: `235054` (0x0D does nothing on a Demens; she was knocked
  down), `235321` (8 hits short), `235454` (a regex), `235634` (`waitnew` missed the re-entry logged in the goto's own step),
  **`235925` PASS** (90 steps, 97 s). Review fix: its re-entry `kept lying` waitlog matched the line of the first kill (before
  she left); now `nolog` before she leaves (no corpse entry yet), then `frozen again lying: ... (corpse entry #1)` and `kept
  lying (the host's ...) (corpse entry #1)` (the code tags the first act line after a corpse entry): **`20261206-030400` PASS**
  (92 steps). Since 2026-12-06 (`enemy_hits_lethal=1` by default, the user's decision) her lethal test HITs (`enemy_hit_send
  0x01 14 0`) are applied on the host until his OUTCOME dead (`cause guest`), with no lethal notice: **`20261206-085122` PASS**.
- `two-games-enemy-own-lethal` (round 47, M13 D1; `launcherini local-test`, `ini enemy_owner=1`; about 135 s; areas `enemy-own`,
  `enemy-hits`; [enemy-sync.md](enemy-sync.md) 35.4):
  `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-enemy-own-lethal -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`.
  MULE Camp Southwest of Lake Knot City, every MULE resurrected, both Sams invulnerable and shielded, `lethal 1` in both games'
  `hits on` lines. The host hands her the nearest camp (`enemy_own 0 2`); her `enemy_hit 0x01 40 0` on the nearest she owns
  (`enemy_look -7`, `enemy_hit_mode -1 3 0`: her Sam the attacker) kills it in her world (`hit test: X is dead here (state 3):
  ... (an enemy she owns: her kill)`); the host: `dead on her side (her kill #1 ...): carried as dead (k 3)` (a `nolog` before
  the hits, so no older line can pass). The forced back (`enemy_own -5 1`): hers `given back here (... dead here: left lying, not
  frozen;`, his `outcome carried: her dead -> dead here (k 3)`, `readback: k 3 -> now dead`, `OUTCOME ... -> dead (state 3`,
  `corpse id=X on the host: new -> lying`; hers `mirror entry ...: mirrored as his corpse`, `kept lying (the host's lying`. No
  HIT applied on the host, no second kill or carry, no revive; the camp table `her kills seen 1`. She goes 463 m away and back
  (`nolog (corpse entry #` before): `frozen again lying: ... (corpse entry #1)`. Runs: `20261206-100320` (FAIL: the range back
  carried k 3 and read back dead through the kept kill, but her game thread stopped in the 464 m teleport's load while she still
  owned the camp: no OWNACK, nothing logged after; the back is forced by the op since), `100745` (FAIL: her corpse was mirrored
  before his OUTCOME dead, the entity's dead bit clear: `erules::HerCorpseRefused`), **`20261206-101234` PASS** (95 steps).
- `two-games-enemy-own-lethal-off` (round 47, M13 D1; as above plus `ini enemy_hits_lethal=0`; about 90 s): the opt-out. Her ten
  0x01 test hits on her owned MULE are dropped by `enemy_owned_lethal_guard` (`her lethal round on X (an enemy she owns) dropped
  here`), the native line posted once, `her owned ones dropped 10 (guard on)`; the forced back carries nothing, no corpse on the
  host, nothing dead on her side. **`20261206-101527` PASS** (73 steps).
- `two-games-enemy-restrain-real` (round 45, M11 G91 + G100; `launcherini local-test`, `ini enemy_owner=0`; about 140 s; areas
  `enemy-restrain`, `enemy-hits`; [enemy-sync.md](enemy-sync.md) 36):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-enemy-restrain-real -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`.
  MULE Camp Southwest of Lake Knot City, every MULE resurrected, both Sams invulnerable and shielded. Both games: `tie keep: byte
  checks 3/3 ok`, `carried down MULEs: on`; the host: `the partner takes them (kCap2EnemyCarry)`. B: her `enemy_restrain 0 3` (a
  synthetic bola HIT) on 02029 1.5 m away: watch, HIT sent `bola (test)`, his setter k 2, readback restrained, `tie keep id=02029
  on`, the gauge fill line (it names the type's decay flag and rate). C (inside B's 60 s): `enemy_sync 12 2 0` on the host: hers
  `hidden here while the host's Sam carries it`; `enemy_sync 12 1 0`: `shown again at the drop`; her status `hides 1, shown again
  1`; then a real carry try (stills only). B again: `t=60 s: still restrained`, her OUTCOME table still restrained, `the keep is
  over after 6x.x s`, the status `untied in the game 0, lost 0, faults 0`. A: the Bola Gun Lv2 given to her (dev_give, logged).
  Runs: `20261206-003015` (FAIL only on optional real-input steps: the game offers "Kick" next to a tied MULE, no pick-up; her
  equipment wheel showed the tools page, the gun never came to her hands; those steps are stills-only / dropped now),
  **`20261206-003427` PASS** (104 steps, 138 s; tied 60.5 s).
- `two-games-enemy-melee` (round 45, M11 G92 + G93 + G97; `launcherini local-test`, `ini enemy_owner=0`; about 110 s; areas
  `enemy-hits`, `enemy-melee`; [enemy-sync.md](enemy-sync.md) 37):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-enemy-melee -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`.
  MULE Camp Southwest of Lake Knot City, every MULE resurrected, both Sams invulnerable and shielded. Her attack entries (0x117,
  0x106, 0x157, 0x158); G97: her test HIT 0x47 applied, `hit feedback played`; G92: the capture tests `enemy_hit_send 0x117 -1`,
  `0x106 -2`, `0x157 -3` (`the same ram`), then her real pad X at 0.8 m from the mirror until a real punch is sent as melee
  (0x117 with part >= 0; her body's push 0x15E there is contact, dropped: see review fix 2 below), her copy's health and stamina
  still 1000; G93: unshielded, the host's forced
  strikes `enemy_tgt 14 9` 0x16D, 0x15E, 0x17B, 0 (a grab) and 0x171, each applied on her Sam; the relay status lines and the
  hits-by-source line. Runs: `20261206-010032` (FAIL: the 4 OnHit lines were spent on the snap's pushes; it did send 10 real
  0x117 punches), `20261206-010508` (FAIL: a
  `waitnew` opened after the grab line came), **`20261206-010709` PASS** (119 steps, 107 s). Review fix: its pad X step was a
  whole-log `until` that ended at once on the capture test's `HIT sent .. 0x117 .. (melee)` (no X pressed); now `untilnew`:
  **`20261206-030559` PASS** (119 steps; `after 1 x 'pad X 120'`: a real punch 0x117 sent as melee through OnHit). The OnHit
  line stays a `waitlog` (only the first 4 of a session are logged; the 0.8 m placement's push can be one of them).
  Review fix 2 (the push, [enemy-sync.md](enemy-sync.md) 37.1 / 37.4): 0x15E with her Sam the attacker is her body against the
  mirror, never a HIT (review 2: not even in her punch's frame; the scenario now has `nolog` on any 0x15E HIT sent or applied). Before the press: no
  `her body contact` / pad X line before the snap, then (2 s after it) no `HIT sent .. 0x15E` (guest), no `HIT applied .. 0x15E`
  (host), no OnHit melee line. The press: `untilnew 30 1200 .. HIT sent .. attack 0x(11[7-9]|..) kind sphere/job (melee) part
  [0-9]+ amount => pad X 120` (no capture-test HIT: part -1), then `waitnew` on the detour's `her hit on mirror .. melee):
  attack 0x117..`, the pad X line, the host's `HIT applied .. 0x117 kind 2 part [0-9]+`, her `body contact` line and the status
  `her pushes 0x15E: body contact dropped [1-9]..`. **`20261206-032042` PASS** (127 steps, 127 s; 1 press; 3 contact lines at
  the snap, nothing sent; contact dropped 220, with a punch 15).
  `two-games-enemy-attacks`: its guest relay-key line now accepts the puppet Higgs's sphere / capsule detours (on by default
  since round 35): `20261206-010917` FAIL on that stale regex, **`20261206-011034` PASS** (109 steps, 101 s). Review fix (not
  rerun: the line is logged by the action itself, checked in `011034`'s host log): `tgt melee face 64` is a `waitnew` right after
  `enemy_tgt 8` (the old `waitlog` matched the periodic line from 11.5 s, before any arm).
- `two-games-enemy-melee-diag` (GitHub issue #30; `launcherini local-test`, `ini enemy_owner=0`; about 140 s; areas
  `enemy-mirror`, `enemy-hits`, `enemy-melee`; [enemy-sync.md](enemy-sync.md) 40):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-enemy-melee-diag -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`.
  MULE Camp Southwest of Lake Knot City (the complete-100 seed: the camp is in area 200), the melee diagnostic (`enemy_sync
  14`) on each game: H the host's own pad X punches at his own MULE (the vanilla reference), A her pad X punches at the mirror
  she faces with the separation off (`enemy_sync 15 0`), B with it on (`enemy_sync 15 1`): B passes with her Sam never inside
  0.5 m of a mirror's pelvis at her queries and at least one separation push; her real punches still sent as HITs and applied
  on the host; no FAULT, no OTGC write. Runs: `20261209-170716` PASS (B: 69 pushes, p05 0.60 m), `20261209-171719` PASS (the
  default on; B: 248 pushes, never inside; 3 HITs sent, 3 applied).
- `two-games-enemy-pause` (round 45, M11 G94 + G95; `launcherini local-test`, the defaults; about 100 s; areas `enemy-pause`,
  `enemy-own`, `partner-body`; [enemy-sync.md](enemy-sync.md) 38):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-enemy-pause -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`.
  MULE Camp Southwest of Lake Knot City, every MULE resurrected, both Sams invulnerable and shielded. A forced take of her
  nearest camp (cp 04004); her START (the cuff map) for 10 s+: her `this game stopped`, the host's `partner stopped`, `pause keep
  on ... (n>0 members`, the native `pause notice posted`, guest-owned n>0 after 10 s, `keep ON` in `enemy_sync 13`; A, B, B
  closes her map (it can open with a "new ranked event" notice): `runs again`, `pause keep over ... her game runs again`, still
  hers; a forced back and her TEST ALERT (`enemy_sync 13 1 3`): `camp alert from the guest (a TEST) ... raised [1-9]`. No
  silence / range / unrealized back, no "partner silent for 10 s". A load or teleport also stops a game (SystemPause), so the
  keep lines with n=0 before the take are those. Runs: `20261206-014253`, `-014714`, `-015010` (FAIL: a `waitnew` opened after
  its line came; now `waitlog`), `20261206-014500` (FAIL: B alone left her map open under the ranked-event notice),
  **`20261206-015208` PASS** (87 steps, 100 s).
  `two-games-shots` step E: now also waits for `[shots] replay noise: dropped (... byte checks 2/2 ok)` and, optionally, the
  status line's `replay noise dropped: dropped [1-9]` (G98; not run this round).
- `two-games-truck-ram` (round 45, M11 G99; `launcherini local-test`, the defaults; about 120 s; areas `vehicle-hit`,
  `vehicle-mule`; [enemy-sync.md](enemy-sync.md) 39):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-truck-ram -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`.
  MULE Camp Southwest of Lake Knot City, V3 live, the patrol boards its truck. Her `MULE truck rams (G99) ON (guest)`, the host's
  `OFF: the host`; `vehicle_hit 13 6` / `13 7` put her Sam in front of the followed truck, facing it; real rams `MULE truck 0x..
  (the host's MULE drives it) hit Sam (#n, ram #n)`, the host's `the partner's game reports (#n, ram #n)`; a forced `vehicle_hit 3`;
  the `[vhit] rams:` counters. Runs: `20261206-021328` (PASS, but only the forced ram: the MULE braked 9 m short; it also showed
  the stale MULE exit, now the got-out rule), **`20261206-022239` PASS** (2 real rams at 22.9 and 29.4 km/h, the forced one, 4
  MULEs got out, 0 releases "in a vehicle"). Review fix: the forced ram's two checks matched ram #1's lines; now the guest's
  needs the forced call's own `seen by the test (one call)` and the host's report is a `waitnew` from there:
  **`20261206-030758` PASS** (66 steps; real ram #1, forced #2 reported as `(#2, ram #2)`).
- `two-games-truck-board` (round 45, M11 G99; `launcherini local-test`; about 90 s; areas `vehicle-mule`, `truck-hold`):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-truck-board -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`.
  Her Sam at a parked MULE truck (1578.7, 1052.0); `our Sam drives truck`, the host's follower attaches, `placement error`, she
  gets off: `detached #1 (the partner stopped driving it)`, `driver none owner guest (... got out; shared)`, `kept shared` on
  both games; census before and after. Runs: `20261206-021847` (FAIL: a `waitnew` opened after its line came; now `waitlog`),
  **`20261206-022105` PASS** (CLAIM / GRANT owner guest epoch 1, follow mean 0.022 m max 0.257 m, GRANT back to host epoch 2).

## The round 23 M1 gates (tie-up, player down, MULE trucks)

docs/enemy-sync.md section 14.12. Each gate is PASS only when Run-Batch and its checker both say PASS (Run-Batch does not run
the checker). All three use `launcherini local-test`, `-SeedSaves complete-100 -GuestSeed profile-only`, about 2-3 min each.

- `two-games-enemy-tie` (`ini enemy_owner=0`; areas `enemy-restrain`, `enemy-down`): the host alerts the camp, the guest ties
  up the newest replayed shooter (`enemy_look -2`, `enemy_restrain 0 1`), then the host's Sam test-down (`enemy_sync 9 1 1`)
  and back; round 23 B's mirror summary. Afterwards `python -I tools\testenv\enemy-tie.py build-testenv\runs\<run>`.
- `two-games-enemy-tie-host` (ownership on, the default; same areas): her proximity take of the camp, the host ties up his
  follower of 02029 (`enemy_restrain 0x2029 1`), her Fragile test-down (`enemy_sync 9 2 1`) and back. Afterwards
  `enemy-tie.py <run> --reverse`.
- `two-games-truck-hold` (area `vehicle-mule`): the truck census twice 60 s apart, the round 23 D counters, the guest's table
  fully bound. Afterwards `python -I tools\testenv\truck-hold.py build-testenv\runs\<run>`. It does not use `dev_enemies`:
  that made her vehicle share drop and fail to rebind 3 trucks (runs `163148`, `163342`).
- Round 23 F runs: tie `161556`, `161850`, `162358` (the required steps and the checker passed; only an optional step, since
  removed, failed); tie-host `162718`, **`162918` PASS**; trucks `163148`, `163342`, **`163849` PASS**.
- Optional steps (`?`) still count as failures in Run-Batch's result when they fail; the gates keep only the ones that cannot
  fail on a normal run (`dev_god`, the camera-aimed wait).
- The final batch on the final code (docs/enemy-sync.md 14.15), all PASS: tie **`170739`** (`enemy-tie.py` PASS), tie-host
  **`170948`** (`--reverse` PASS), trucks **`171219`** (`truck-hold.py` PASS), and the regressions `two-games-enemy-camp`
  **`172205`**, `two-games-enemy-hit` **`172553`**, `dev-give-solo` **`172815`**, `two-games-launcher-local-test`
  **`172923`**. The camp gate first failed (`171500`): `enemy_camp 4 0 1` picked a copy Sam's rifle had knocked down. The test
  action now picks the nearest standing owned copy.
- The other round 23 scenarios: `trucks-census-solo` (solo, the truck census before and at the camp; `150038` PASS) and
  `two-games-mule-trucks` (two games at the camp, both hold the MULE trucks; `150449` PASS) for round 23 D;
  `two-games-enemy-probe` (P0-P5; `154710` PASS, after `154534` failed on two `enemy_look` teleports within 0.5 s, so a `wait
  700` now sits between them) and `trucks-m2-probe-solo` (P0, P1, P5, P6; `155517` PASS) for the M2 probes, with
  `ini enemy_m2_probes=1`. Since that run, `two-games-enemy-probe` puts her Sam behind the copy for P2 (`enemy_look -8 -10`);
  that version has not run.

## Hip crates (round 14, round 15)

- `two-games-hip-cargo` (`launcherini`, `-GuestSeed profile-only`; about 1 min 50 s): the launcher's own ini
  (`waist_cargo=1`, the default since round 15), both games at the same spot; `waitlog` on `our carried cargo: 2 hip
  piece(s) sent`, the gear lines (`cargo 2: 0 approximate, 2 the game's own model`) on both sides, `baggage model ... of
  the config's model 15 / 14`, the byte checks, `reps: ... SkinnedModel rep handlers 0 -> n` (round 15) on both sides;
  `gear 36 2` status lines (`waitnew`: `ours sent 2, the partner's 2; baggage model props 2 live, 2 shown`, `stencil yes
  (extras mask 7)`). Shots (she is pinned 2.6 m ahead, `collision 6 2.6`; the host's camera turns about his own Sam, so
  she is framed at behind-left, `pad none 400 rx=-32767`): A1..A3 the host's view of her (behind-left, behind-right, her
  left side) and her own screen at the same turns; B1 / B2 the guest's `gear 36 0` / `1` from A1's camera (the host's
  props go and come back); D1 / D2 the host's props remade with `gear 36 5 0` (the rep handlers left unbound, round 14's
  form) and `gear 36 5 1`, the same camera; C1..C4 / C1b..C4b the guest's view of the host's Sam at four turns, each an
  exact on / off pair (the host's `gear 36 0`, then `1`): her camera frames him differently from run to run. At the end
  `waitlog` of `model rep: n handler(s) bound, n mesh entr...` (n > 0) on both sides (the game side of "drawn"), `nolog`
  of a baggage model fault or refusal. Verdict: B1 against B2 and D1 against D2 cropped to her hips (nothing, then the dark
  caged weapon case at her left thigh and the brown folded ladder at her right), and one C pair showing his.
- The scenarios that count complete-100's cargo exactly (`two-games-all`, `two-games-gear`, `two-games-full-gear`,
  `gear-self`) start with `gear 36 0` since round 15, so the 2 hip pieces do not change their delivery counts. Since the
  review each waits for the switch on every game that sends (`our carried cargo: 0 hip piece(s) sent as the game's own
  baggage model (waist_cargo off)`: logged when the count or the switch changes) and each count regex ends in `cargo N: [0-9]+
  approximate, 0 the game's own model`, so a frame logged before the switch (2 own models) cannot meet it. Not run.
- `two-games-hip-cargo`'s B1 waits for the host's new `cargo 0: ...` line (`waitnew`): the first partner frame of a run
  already logs that text.

## Her suit colour and the colour menu (round 15)

- `two-games-wardrobe-colour` (`launcherini`, `-SeedSaves story-pack -GuestSeed profile-only`; docs/real-partner-body.md
  section 40): the host loads the story pack's private room (manualsave12) with `story_load 12` and the guest follows. The
  guest's pick 14 (`real_outfit 4 14`), her Sam's byte set back to 16 without a pick (`real_outfit 4 16 1`): `waitnew` of
  `byte 16 -> 14 (her pick) written`. The game's colour menu opened with the room's own call (`real_outfit 11`; no pad path
  to the room's menu point was found): `staging 14`, `wardrobe: 'fragile' -> 'fragile_suit'`, `showing 'fragile_suit' in
  place of the menu's Sam figure`, `her self body shows colour 14` (`real_outfit 9 3` first: Fragile on the menu's figure
  is off by default since the review); closed with B, pressed `until` the close's own `[suit] guest: the wardrobe closed
  with` line (the review: `[wardrobe] menu closed` is logged on the first tick and on every byte change, so it met the loop
  at once and B was never pressed): `closed with her Sam's suit colour 14: her pick`; her porter suit forced (`self_view 18
  3`) for the stills of both screens; the host's `colour 14 on`. Then the step that tells the fix from round 5: the
  alignment off (`real_outfit 9 2`), her Sam's byte 16 again; the menu opened on 16 and closed with no suit colour
  previewed: `16: not a pick`; opened again, a preview noted (`real_outfit 12`: this save lists no suit colour), closed on
  16: `16: her new pick`, `remembered`, the host's `colour 16 on` (`waitnew`), stills `d1-after-pick16-*` (gold on both
  screens; round 5's rule keeps pink 14). Proved in part as a held session (run `20261123-195909-tg`, steps 1-3 after
  `start story 12 control 10`); this file is not run. Note: `start story 12` cannot be a scenario's start into the private
  room: its waitworld never accepts the room (PrivateRoom counts as a scripted scene).

## Sam's starting suit (GitHub issue #6)

- `two-games-start-suit` (`launcherini local-test`, `textures extract`, `-SeedSaves story-pack -GuestSeed profile-only`;
  docs/real-partner-body.md sections 9.5, 27.2, 37.5): the story pack's point 15 (prologue-rain), both Sams in the starting
  suit, the defaults. (1) The host's `our Sam's suit: start` and `sending 'sam_mule'`, the guest's `partner body: real
  'sam_mule'`, her `Fragile in row 5 (no pick`, her look sent and the host's copy in colour 5, both raised hoods
  (`gear 32 6 0` on both) tinted (`dressed for her colour 5`, row 5 on her carrier, row 0 on his); stills of both screens.
  (2) `real_outfit 4 16` (a pick) in the starting suit: `pick 16 kept for the porter suit`; her Sam's byte back to 0
  without a pick (`real_outfit 4 0 1`) and no alignment write of 16. (3) `real_outfit 5 16` (gold on her, the shared look
  follows): the host's `gold (16) has no exos here ...: palette row 9 instead` and `suit colour 9 set`. (4) `self_view 19
  0` on both (the porter suit): `sending 'sam' (was 'sam_mule')`, the guest's `partner character now 'sam'`, her Fragile in
  her pick 16, the host's carrier of her hood with the real gold exos (`exos variation 29 ... added`); `self_view 19 2`
  back to the starting suit and `sam_mule`.

    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-start-suit -SeedSaves story-pack -GuestSeed profile-only -Id i6-start-suit

  PASS `20261207-161948-two-games-start-suit` (96 steps; the colours seen: docs/real-partner-body.md section 9.5).
- `two-games-start-suit-story` (`launcherini local-test`, `textures extract`, the same seeds): story point 11 (both Sams in
  the starting suit, `sam_mule`, her row 5), a gold pick kept for the porter suit, then the host's `story_load 13`: his
  `sending 'sam' (was 'sam_mule')`, her partner body respawned as `sam` with the new world (`partner body: real 'sam'`:
  a load respawns it, no live swap line), her `porter suit: Fragile in colour 16 (her pick)`, the host's copy of her look
  `colour 16`, no pick forgotten. PASS `20261207-162915-two-games-start-suit-story` (48 steps). Without `textures
  extract` her gold look is never made and the shared look stays on row 5 (`20261207-162602`).

    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-start-suit-story -SeedSaves story-pack -GuestSeed profile-only -Id i6-start-suit-story

## Her boots (round 6 T3)

docs/real-partner-body.md section 30. `dev_boots 3 <type>` equips a boot type (the game's SetShoesForcibly; sandboxed
saves only), `gear 25 2` logs the boots style's state.
- `two-games-fragile-boots-own` (`launcherini`, `-GuestSeed profile-only`; about 2 min 30 s): `textures extract`, a
  checker in `09 Chiral boots`, the dark "metal" pattern in `09 Chiral boots\Worn`, stripes in `03 Porter boots`. Her own
  boots on both screens (Sam's boots entity hidden under the guest's self view, no boots prop on the host, her feet never
  scaled): Chiral = the checker, worn (`dev_boots 1 5`) = Worn, porter (`dev_boots 3 3`) = the stripes, standing, walking
  and on the Kusanagi trike the guest drives (the host 5 m beside it, its camera turned round). `nolog` of the prop, the
  feet scaling and `Sam's boots on her feet`.
- `two-games-boots-prop` (`launcherini` + `ini boots_look=prop`): the host barefoot (`dev_boots 3 0`); the guest's Chiral
  = the prop on both screens; All-terrain Lv1 (`3 4`) and sole grass (`3 2`) = her own boots; porter (`3 3`) = the prop
  again (its parts mirrored onto the prop's own on the barefoot host); `nolog` of a look setting the boots prop's parts.
- `fragile-boots-types` (solo, `boots_look=prop boots_own_porter=0`): every boot type in turn, the parts it shows and a
  screenshot (section 30.2's table).

## Test-save session (`--sandbox-session`)

`Start-TestRun.ps1 -Scenario sandbox-alive -SandboxSession -SeedSaves complete-100` deploys the
session.ini the launcher writes for **Play with test save** (`role=solo`, loopback, `debug_menu=0`,
`sandbox_saves=testenv-<pid>`, `sandbox_foreign_saves=1` with a seed; no `automation=1`) and seeds
`<mod>\sandbox\testenv-<pid>\saves` from the saves backup (the sandbox folder is recorded in
`restore.txt` before it exists and removed afterwards). The saves gate waits for
`<mod>\sandbox-active.txt` and `[sandbox] saves=redirected`. There is no automation channel (no
screenshots, input or mute): the scenario only waits for the log lines and the supervisor ends the
game ~15 s after start, before the title music. Run 20261116-161912: redirect confirmed after
2.64 s, foreign saves bypassed at the 3 sites, real tree unchanged, 0 uploads.

## A launcher window open during a run

The testenv's `session.ini` used to start with the launcher's own header (`# Generated by
Stranded Together`). An open launcher window (v0.2.3) tidies a session.ini with that header when
no game runs and no session is active (`StaleSessionPending`), so in runs 153757 and 154109 it
deleted the run's session.ini in the ~16 ms between deploy and the game start: the game started
**without** the redirect and ran 10 s at the title until the supervisor's evidence gate killed it
(the real tree was unchanged: the title only reads). Fixed twice: the testenv header is now
`# Stranded Together testenv: ...` (launchers leave it alone), and a ds.exe that carries
`ST_TESTENV_SUPERVISED` now ends in DllMain when it finds no automation (or sandbox) session.

## Round 31: the BT sync gates ([enemy-sync.md](enemy-sync.md) section 26)

Each feature module has its own gate scenarios. Run them one at a time (`pwsh -File tools\testenv\Run-Batch.ps1
-Scenarios <name> -SeedSaves complete-100 -GuestSeed profile-only -Id round31-bt-<x>`), in this order, and flip a
feature's default only after its gate passed. The two-game ones use `launcherini local-test` (a host_save=1, sandboxed
guest); their host_save=0 legs use `@guest ini bt_test_real_save=1` or a module's own stand-in op.

The order (the build spec's "Order"; each line: the scenario, then the default to flip once it passes):
1. `two-games-bt-weather` (-Id round31-bt-wx): flip bt_weather 1 -> 2 (config.hpp `int bt_weather = 1;` and its comment).
2. `two-games-bt-weather-realsave` (bt_test_real_save on the guest): no flip; it must pass before 2 ships.
3. `two-games-bt-trouble` (legs 1-2, the test HUNT both ways): no flip (HUNT is on with bt_sync and cap 0x400).
4. `two-games-bt-trouble-dry` (-Id round31-bt-hunt, leg D and the real-save rehearsal): flip bt_rain 0 -> 1; if it fails, RS
   is DROPPED and HUNT ships with the markers only.
5. `tar-feel-echo` (role echo): no flip alone.
6. `two-games-bt-trouble-tar`: with 5 passed, flip bt_tar 0 -> 1 (config.hpp). kRealSaveOk (bt_tar_rules.hpp) goes true only
   if a record-out / not-felt line shows `cargo d 0.000 (N>=1 pieces)`.
7. `two-games-bt-trouble-tar-realsave`: no flip.
8. `two-games-bt-void` (-Id round31-bt-void, legs 1 and 4): no flip (bt_void=1 already plays the blast); the real-save 300 m
   floor stays (leg 4's vehicle and cargo part is not built).
9. `two-games-bt-void-crater` (leg 2): no flip. CR is DROPPED this round (a crater was followed by a game-server write); the
   gate now checks that bt_void=2 stays harmless (acts as 1).
10. `two-games-bt-void-realsave` (leg 3): no flip.
11. `two-games-bt-trouble-catcher` (-Id round31-bt-catcher, leg C): no flip (bt_catcher=1 already; bt_crystals stays 0).
12. `two-games-bt-gazer` (-Id round31-bt-mirror): flip bt_gazer_mirror 0 -> 1 after reading the shots (the gazer in frame,
    agitated, turned to the host); set kAgitOnHost = false first if "Lou's stress level is increasing" shows only in 02-*.
    Round 42 (M8 G64): run the other way round as `two-games-bt-gazer-bb` (the host mirrors, his BB watched in both legs):
    no effect on his BB, kAgitOnHost stays true ("Round 42 G64" below).
13. `two-games-bt-gazer-realsave`: no flip.
14. `two-games-bt-kill-look` (-Id round31-bt-extra, leg K): flip bt_kill_look 0 -> 1 only if 03 / 04 / 05 show the realized
    gazer's death; else the kill look is DROPPED.
15. `two-games-bt-kill-respawn` (leg R): flip bt_respawn 0 -> 1 once it passes and a gate run's host has logged a `(natural)`
    respawn.
16. `two-games-bt-kill-respawn-realsave`: no flip.
17. `bt-sky-sun` (solo): flip bt_sky 0 -> 1 together with kSkyRealSaveOk = true (bt_extra_rules.hpp) only if the mean colour
    moves by more than 10 in a channel and returns; else SKY is DROPPED and its code removed.

### Weather (WX: the host's forecast on a sandboxed guest; bt_wx)

**`two-games-bt-weather`** (round 31 stage 2, legs 1-3).

`pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-bt-weather -SeedSaves complete-100 -GuestSeed profile-only -Id round31-bt-wx`

The ini is `launcherini local-test`: the launcher's own Local test, with host_save=1, so the guest is sandboxed. The scenario
adds `bt_sync=2` and `bt_weather=2`. Both games are at bt-field-mknot-s, the guest 2 m off.
* Setup: both games log `wx: partner hello`, `wx: byte checks ... wx ok, the pre-job ok` and `wx: hooks in`. Then:
  * the host logs `wx sent: ... (3 messages)`;
  * the guest logs `the host's forecast in`, then `wx applied: slot [1-3] gen [0-9]+ crc [0-9A-F]{8} \(first: instant\)`
    and `own rows saved before the first write (eff0 E at Sam's region R)`. The first apply can come on the load's tail,
    before her region at Sam is read; the saved line then waits for the region (at most 10 s), so E is a number.
* Leg 1: the host runs `dev_weather 1`. Within 40 s the guest logs
  `wx compare: schedule equal; rain host -x at host, here -y at Sam`, with both values below -0.5.
* Leg 2: the host runs `dev_weather 0`. Within 40 s the guest logs `schedule equal` with her raw rain above 0.
* Leg 3: `@both action coop_session 1 20000`. Within 30 s the guest logs
  `wx restored: link lost \(own rows written back: eff0 [0-3]\)`. Within 90 s it logs
  `wx applied: ... (first: instant)` again.
  * Check by eye that the restore's eff0 equals the E in the `own rows saved` line.
  * After the reconnect, the guest logs no `partner gone` line: with no beacon yet on the new link session, bt_sync waits 12 s
    from the partner's hello (before, run 20261128-010942 logged `wx: not applied: partner gone (held for 10 s)` 16 ms after
    `[link] CONNECTED`, and the re-apply came 10 s late).
  * The first edge names the restore. With every datagram dropped, the link counts as down about 2 s in (run
    20261128-010942), before the 10 s WXBEAT stale and the 12 s partner beacon, so the why is "link lost".
* nolog on both games: FATAL-GUARD, FAULTED, `wx: r31 byte check FAILED` and guarded writes failed. Also nolog:
  * on the host, `wx applied`;
  * on the guest, `own rows dropped` and `EmergencyStop: the own rows NOT written back`.

**`two-games-bt-weather-realsave`** (leg 4: a guest on her own real save).
* The pass: the guest logs `wx: hooks in: ... this guest plays on her own real save: compared only, never written`, then
  `wx: not applied: this game plays on its own real save \(host_save=0\)`. The host logs `wx: partner hello ... the guest
  compares only`.
* After the host's `dev_weather 1`, the guest's compare line comes. nolog: `wx applied` on both games, and `own rows saved` and
  `wx restored` on the guest.
* The real save is the stand-in `@guest ini bt_test_real_save=1` (hidden runs only): launcherini local-test writes
  host_save=1, testenv refuses an added host_save line, and a hidden run always redirects the saves. With the key, bt_sync's
  SandboxedHere() is false on the guest, so TickCtx.real_save and I::RealSave() say "her own real save" and her hello leaves
  out kCapResetApply. Her saves stay redirected: the key only takes writes away. The guest first logs
  `[bt] sync: bt_test_real_save=1: this guest counts as on her own real save`.

### Partner hunts and rain spots (HUNT, PULLED, RS and the tar marker; bt_hunt)

**two-games-bt-trouble (extended for round 31 stage 3).**
`pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-bt-trouble -SeedSaves complete-100 -GuestSeed profile-only`.
The scenario runs `ini bt_rain=1` on both games. Legs 1-2 run under sun at the field, before dev_weather, so no gazer is ARMED and
the spot is not held. Leg 1 is the host's `bt_sync 8 14`; leg 2 is the guest's, mirrored.

The receiver's pass lines:

* `\[bt\] hunt: partner hunt UP at .* r 12 m.*test`
* `\[bt\] hunt: rain spot on: hunt at .* r 50 m`
* `\[bt\] hunt: partner PULLED level 1\.10`
* `\[bt\] partner trouble: PULLED \(episode`
* `\[bt\] hunt: partner hunt CLEAR \(episode`
* `\[bt\] hunt: rain spot off: the hunt ended`
* within 12 s, `\[bt\] hunt: rain spot gone: slot [0-7] \(spots 0\)`

The sender's pass lines:

* `\[bt\] hunt: test HUNT: episode`
* `\[bt\] hunt: HUNT sent \(test\): UP`
* `\[bt\] TROUBLE sent: PULLED \(episode`
* `\[bt\] hunt: HUNT sent \(test\): CLEAR`

Round 30's legs follow in the rain, as before. Its old `nolog ... partner trouble: PULLED` is gone, since PULLED is expected now.
New nologs: `hunt: byte check FAILED`, `rain spot call FAULTED`, `rain spot (still listed|gone unverified)`, `HUNT NOT sent`,
`a bad HUNT`.

**two-games-bt-trouble-dry (leg D: decides RS).**
`pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-bt-trouble-dry -SeedSaves complete-100 -GuestSeed profile-only`.
The run is under sun (no dev_weather). The host stands at bt-field-mknot-s and the guest at -1046 36 0, inside the spot, with the
gazer census on (`bt_probe 1`). The host runs `bt_sync 8 20`. The guest's pass lines:

* `\[bt\] hunt: rain spot check -0 s: raw (-0\.[0-5][0-9]*|0\.[0-9]+|[1-9][0-9.]*) at the spot` (dry before the spot: region 43 under sun reads about -0.5)
* `\[bt\] hunt: rain spot on: hunt at .* r 50 m`
* within 15 s, the census change line (ARMED 0x80000 set): the group form `\[bt\] [0-9]+ gazers \(390B7DE4 bt211_01\) flags ...`
  or, for 3 gazers or fewer, the per-gazer form `\[bt\] gazer loc ... 390B7DE4 bt211_01\) flags ...`. In both forms the flags
  end with `->[0-9A-F]{3}[89A-F][0-9A-F]{4}`.
* `\[bt\] hunt: rain spot check \+10 s: raw (-0\.[89][0-9]*|-1\.[0-9]+) at the spot` (the rain level: the kind-2 spot reads about -1.0)
* the CLEAR, `rain spot off: the hunt ended`, and within 12 s `rain spot gone: slot [0-7] \(spots 0\)`

Then comes the real-save leg, as a rehearsal. The guest turns it on with `bt_sync 8 -1 1`, and the host runs `bt_sync 8 12`. The
guest's pass lines:

* `\[bt\] hunt: partner hunt UP at .*rain spot: none \(this game plays on its own real save \(host_save=0\): a rain spot is
  timefall there \(bt_sync 8 -1 1: the test's real-save stand-in\)\)`: no slot is booked at any distance (review, safety 1: a
  rain spot is timefall there, world state in her save). A `nolog` cannot scope this, because leg D's spot logged "rain spot on"
  earlier.
* `@guest waitnew 16 \[bt\] hunt: partner hunt CLEAR \(episode` (the rehearsal's hunt ends).

Pass: `bt_rain` defaults to 1. Fail: RS is dropped (the code stays behind bt_rain 0), and HUNT ships with the markers only.

### The partner's tar, felt here (TF; bt_tar)

**Config key.** `bt_tar` (0 off, 1 on; built 0). It goes to 1 after tar-feel-echo and two-games-bt-trouble-tar pass.

**Gates.**
- **tar-feel-echo** (role echo, complete-100). Sam stands at -1032 40. `bt_sync 12 -1040 40` puts the record in
  (`record in (hm+0xD0 1/10) ... r 6.0 m h 2.0`). `dev_goto -1040 40` walks Sam in (`Sam in it (+0x844 0.5..1.0`). The test's
  CLEAR takes the record out (`removed yes, count 0; ... hm140 0x0; health X -> X; game G -> G; cargo d <d> (N>=1 pieces)`).
  Leg B: a second `bt_sync 12 -1040 40` on Sam where he stands (no move in it): record in, `Sam in it`, record out with the
  same line (the clean cargo read). Leg C, the control: `bt_sync 12 0 1` and a third test give `not felt: this game plays on its
  own real save` and `not felt (episode ..., ended: the partner's hunt ended (CLEAR)): cargo d 0.000 (N>=1 pieces)`.
  Changed after run `20261128-020913` (every feel line passed; the record-out read `cargo d -632.983 (22 pieces)` across an
  episode in which dev_goto moved Sam 8 m into a record 7 m above him): cargo d is the read that decides kRealSaveOk (build
  spec stage 4), so legs A and B require the read (pieces carried, none lost), not its value; the control must read 0.
- **two-games-bt-trouble-tar** (host + sandboxed guest, launcherini local-test). The host is at bt-field-mknot-s, the guest at
  -1046 36. The host's `bt_sync 8` (bt_hunt's test HUNT, r 12 m, 20 s) gives, on the guest, `record in ... r 12.0 m h 2.0`,
  then `Sam in it`, then `record out ((CLEAR)|no HUNT for 3 s): removed yes, count 0; ... hm140 0x0; health X -> X ...
  cargo d <d> (N>=1 pieces)` (the guest stands still: a clean read). The host gets no `record in`. The guest's `byte checks
  8/8 ok` comes right after its hello line. The guest's UP line comes 15-60 ms after the host's `bt_sync 8`, while that action
  step's ack still runs (0.2 s in run `20261128-021023`), and the record-in / not-felt lines in the same ms, so all three are
  `waitlog` steps (a `waitnew` after the host's own step cannot see them).
- **two-games-bt-trouble-tar-realsave**: the same with `@guest bt_sync 12 0 1` first. The guest gives `not felt: ...` and
  `not felt (episode ...): cargo d 0.000 (N>=1 pieces)`, with no record (the control). After `bt_sync 12 0 2`, a second HUNT
  is felt again. This is
  the sandboxed simulation; `@guest ini bt_test_real_save=1` would give the bt_sync-wide stand-in (not used here yet).
- **Not to use in these gates:** no dev_god (Sam's health is evidence) and no dev_weather (timefall would wear the cargo).
  `cargo d 0.000 (n pieces)` with n >= 1 on a clean record-out read (Sam still: tar-feel-echo leg B, the two-game guest), with
  the no-record control at 0 too, is the read that decides kRealSaveOk; 0 pieces decides nothing; any wear keeps it false.

**Log lines** (all `[bt] tar: ...`, 6 lines per 10 s per kind):
- `bt_tar=1: the partner's hunt (HUNT) felt here as tar, list 0 (a real-save guest: refused until the gate's cargo read)`
- `byte checks 8/8 ok (list 0 hm+0xC0 / +0xD0 under hm+0x130; cargo read ok|off)`, or `byte check FAILED: <site>` and
  `off: n/8 byte checks ok (...)`
- `the partner's hello: bt_sync 2, role 1, HUNT cap yes (the tar feel can run here)`
- `record in (hm+0xD0 n/10) at (x y z) r R m h 2.0, Sam d m from its centre (episode e[, test]); health H, cargo ...`
- `Sam in it (+0x844 v after t s; 2D d m vs r, z z vs top t)`, once each time Sam goes in
- `+t s: Sam inside yes|no (...), +0x844 v (+0x848 v), count n, hm140 0x.., health H, game 0x..; so far cargo d ...[; worn k
  of n, the most #i a -> b], Sam moved m m`, every 2 s for 20 s, then every 30 s (when the wear comes: at a move, or with
  +0x844)
- `record out (<why>): removed yes|no|..., count n; t s in; +0x844 max inside .. (n samples), outside .. (n samples), now ..;
  hm140 0x..; health a -> b; game a -> b; cargo d ... (episode e[, test])[; worn k of n, the most #i a -> b]; Sam moved m m
  while it was in` (the worn tail only when a piece's life fell)
- `record out (the game took it out of the list): count n (in again in 1 s if the gate lets it)`
- `record out (EmergencyStop): removed ..., count n`
- `not felt: this game plays on its own real save (host_save=0)[ (bt_sync 12 0 1: ...)]: the partner's tar at (...) r R m is
  d m from Sam (episode e); no record goes in (kRealSaveOk false)`, then `not felt (episode e, t s, ended: <why>): cargo d ...`
- `test HUNT (bt_sync 12): UP at (x y z) r 6.0 m for 20 s (episode e), Sam d m from it` and `test HUNT (bt_sync 12): CLEAR
  after 20 s (episode e)`
- `list full (10): not added`, and `off: the list edit faulted (the tar feel stays off this session)`

### Gazer reactions (GM: the gazer mirror, realized copies 25-60 m; bt_mirror)

* `two-games-bt-gazer.txt` (round 31 stage 5 gate, bt_mirror):
  * Run: `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-bt-gazer -SeedSaves complete-100 -GuestSeed
    profile-only -Id round31-bt-mirror`.
  * Setup: launcherini local-test (a host_save=1 guest), `ini bt_gazer_mirror=1`, both in rain (`dev_weather 1`), god mode.
  * Control leg: the host at (-1090, 40), beyond 100 m from gazer 40AB1A93; the guest at (-1026, 40), 48 m from it (realized),
    for 20 s; shots 01-*. It checks `nolog \[bt\] mirror: on: loc 40AB1A93`.
  * Mirror leg: the host at (-978, 58), 9.3 m from the gazer (NEAR). The guest goes to (-1010, 40), then to (-1026, 40), and
    aims her camera at the host's body (`shots 4 10 1`). Shots 02-* on both at 0 / 2 / 5 / 10 s. The guest's pass lines:
    * `\[bt\] mirror: on: loc 40AB1A93 kind [0-9]+ .*you (2[5-9]|[3-5][0-9])\.[0-9] m`;
    * `\[bt\] mirror: turn loc 40AB1A93: yaw -?[0-9.]+ -> -?[0-9.]+`;
    * `\[bt\] mirror: \+[0-9]+ loc 40AB1A93: .*agit (0\.[5-9]|1\.0)`.
  * Then the host leaves: `\[bt\] mirror: off: loc 40AB1A93 \(no GZST2 for 2 s\)`, then
    `\[bt\] mirror: back loc 40AB1A93 .*back yes`.
  * Host-side diagnostics (the sender's reach filter): `\[bt\] mirror: sending loc 40AB1A93` after the host's goto to
    (-978, 58), and `\[bt\] mirror: not sent: loc 40AB1A93:` after its goto to (-1090, 40). ds.exe leaves the NEAR bit set
    after the player leaves, so without the filter GZST2 went on and the guest's `off` never came (first gate batch).
  * Negative leg: the host NEAR again, the guest at (-1046, 36), 66 m: `\[bt\] mirror: held: loc 40AB1A93 not realized here`.
  * nologs: `byte check FAILED`, `hm140 0x[1-9A-F]` in a status line, `off: .*GameOver yes`, `back NO` (both games),
    `refused: loc 40AB1A93`.
  * Read in the shots that the gazer is in frame in 02-guest-mirror-*, agitated and turned toward the host. BB stress: if
    "Lou's stress level is increasing" shows in 02-* and not in 01-*, set bt_mirror_rules.hpp `kAgitOnHost = false` before the
    default flips. If both or neither show it, nothing changes.
* `two-games-bt-gazer-realsave.txt` (the host_save=0 leg): the same legs, with `@guest action bt_sync 13 1` first.
  * Pass lines: `\[bt\] mirror: on: loc 40AB1A93 kind [0-9]+ .*you ... m .*\(real save: turn only\)`, the turn line,
    `\[bt\] mirror: \+[0-9]+ loc 40AB1A93: .*writes 0, yaw writes [1-9]`, and
    `off: loc 40AB1A93 \(no GZST2 for 2 s\)` followed by `off: loc 40AB1A93 .*writes 0, .*the pair never written`.
  * nologs: `\+0x7C 10\.0` and `, writes [1-9]` in its status lines, and `drop hooks in` on the guest.
  * It ends with `bt_sync 13 2` (`test: back to normal`).

### Voidout blasts and craters (VB: the faded flash, CR: the crater record; bt_void)

All three run on the launcher-generated ini (local-test: host_save=1, a sandboxed guest) plus bt_sync=2. Both games wait for
`[bt] void: partner hello: VOID2 yes`. Every one ends with nolog checks on these, on both games:
* `[bt] void: .*FAULTED`
* `[bt] void: byte check FAILED`
* `NOT sent`
* the guest's `flash window closed .*(changed|FAILED|did not finish)`
* `\[gate\] OTGC WRITE` (no game-server write)

The guest's line right after a host action (the blast at a distance, a refused crater, a dropped blast) is a `waitlog`, not a
`waitnew`: the guest can log it in the tick the VOID2 arrives, before the host's own wait step starts. Each regex is unique in
its run (by its distance or kind).

**two-games-bt-void** (stage 6 gate, legs 1 and 4):
`pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-bt-void -SeedSaves complete-100 -GuestSeed profile-only -Id round31-bt-void`

Leg 1 runs at the start spot (no BT field), both dev_god 2.
* The host runs `bt_sync 9 600 1`. The guest must log:
  * `partner voidout blast at .* (59[5-9]|60[0-5]) m from you: far resource, flash fade 150/450 m`
  * `voidout flash window closed \(9 s\): fade restored \((already )?FadeStart 11500 FadeRange 11800\)`
  * `partner blast near check \+12 s .*: unchanged`
  * `partner voidout blast done \(16 s\): ref released`
* Then `bt_sync 9 150 1`: the same at `(14[5-9]|15[0-5]) m`, far or near resource.
* After the 150 m leg, `nolog \[gate\] OTGC WRITE` on both games: the crater run's write came after a 150 m blast plus its
  crater, so this tells the blast alone apart. The run stops there, before the near leg, so at most one write. The same nologs
  run again at the end.
* Screenshots 01a-d (600 m) and 02a-d (150 m) at 0 / 2 / 5 / about 7.5 s (`01d-guest-600m-7s`, `02d-guest-150m-7s`: before
  the 9 s close line, which the next waitnew must see). The reviewer checks that 01c's mean luminance is under 200 (faded out)
  and 02c's is over 200 (full).

Leg 4, the guest mortal (dev_god 0): blasts at 0, 30 and 90 m from the guest. Each must log the near check `unchanged`
(health, GameOver flow, hm+0x140, GameOver bit) and `blast done`. The guest must log no `near check .*CHANGED` and no
`blast dropped`. The vehicle and cargo part of leg 4 is not in it yet (no vehicle hp or cargo reader).

**two-games-bt-void-crater** (leg 2, ini bt_void=2):
`pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-bt-void-crater -SeedSaves complete-100 -GuestSeed profile-only -Id round31-bt-void`

CR is DROPPED this round (enemy-sync.md 26.5): the first batch's crater on the guest was followed 1.2 s later by a
game-server write (`urn:otgc_set_mission_progress`). The gate now checks that bt_void=2 stays off and harmless:
* Both games log `\[bt\] void: bt_void=2, flash fade 150/450 m: the partner blast; the crater record DROPPED this round` and
  `partner hello: VOID2 yes, craters applied there no`.
* The host runs `bt_sync 9 600 3` (a catcher-flagged test, crater wanted, 600 m: the blast alone made no write there). The
  guest plays the far blast and logs `crater not added: CR dropped this round`; then `blast done \(16 s\)`.
* The guest runs the same test; the host plays it and logs `crater not added: .*\(VOID2 #n\)`.
* nologs on both: `crater record added`, and the usual ones (`OTGC WRITE` among them). The run's game_server_writes must be
  empty. The load leg is gone: there is no record left to test.

**two-games-bt-void-realsave** (leg 3, ini bt_void=2): the guest turns on the stand-in (`bt_sync 9 1 4`).
`pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-bt-void-realsave -SeedSaves complete-100 -GuestSeed profile-only -Id round31-bt-void`

* The host runs `bt_sync 9 600 3`. The guest must log the far blast at 600 m, then `crater not added: this game plays on its
  own real save \(host_save=0\): no crater record`.
* The host runs `bt_sync 9 150 1`. The guest must log `partner voidout blast dropped: within 300 m of you or at an unknown
  distance \(real save: the near blast is untested\)`.
* The guest must log no `crater record added` and neither game an `OTGC WRITE`. The stand-in goes off at the end.

**After the gate:** bt_void stays 1 (CR is DROPPED; bt_void=2 acts as 1). The real-save 300 m
floor (kBlastRealMinM) stays until leg 4 passes with its vehicle and cargo part.

### Catchers (CS: the partner's catcher state and edges; RW crystals DROPPED; bt_catcher)

**two-games-bt-trouble-catcher** (stage 7 gate, leg C):
`pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-bt-trouble-catcher -SeedSaves complete-100 -GuestSeed profile-only -Id round31-bt-catcher`

It runs on the launcher-generated ini (local-test: host_save=1, a sandboxed guest) plus bt_sync=2. Both games wait for the
byte checks (`records ok`) and the partner's CATCH cap, then the host runs `bt_sync 10`.

Pass lines on the guest:
* `\[bt\] partner catcher: Quad \(lion\) SPAWN at`;
* `\[bt\] partner catcher: Quad \(lion\) hp 60%`;
* `\[bt\] partner catcher: Quad \(lion\) GONE`.

On the host: `\[bt\] catcher: test catcher [0-9A-F]{8} done`.

Then the same runs the other way: the guest runs `bt_sync 10` and the host logs the three lines. Neither game may log
`\[bt\] catcher: byte check FAILED`. Screenshot 01 shows the guest's catcher marker. With bt_rain=1 (only if stage 3 leg D
passed) the guest also logs `rain spot on: catcher at .* r 130 m`; that is not gated here.

Natural check (not gated): the host runs bt_sync 33 at bt-field-mknot-s. The guest logs `partner catcher: <class> SPAWN`,
then GONE 10-25 s later (12-16 s expected). A GONE before 10 s, or none by 25 s, fails.

### Kill look, respawn and sky (bt_extra)

All four scenarios are new, `covers: bt-extra`. The two-game ones use `launcherini local-test`, which gives a host_save=1
(sandboxed) guest.

**two-games-bt-kill-look** (leg K, `ini bt_kill_look=1`):
`pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-bt-kill-look -SeedSaves complete-100 -GuestSeed profile-only -Id round31-bt-extra`
* Setup: both run dev_god 2 and dev_weather 1. The host stands at bt-field-mknot-s (59 m from gazer 40AB1A93); the guest at
  -1010 40 0 (29.6 m, so her copy realizes).
* She waits for `\[bt\] gz dump loc 40AB1A93 \([0-9]+ m\): .* state 2 .* entity 0x[1-9A-F]` (bt_probe 20 every 3 s), then takes
  screenshot 01.
* The host runs `bt_sync 7 0x40AB 0x1A93`.
* Guest pass lines:
  * `\[bt\] extra: kill look armed: reason 0x5414860D`
  * `\[bt\] extra: kill applied: loc 40AB1A93 .* reason 0x5414860D .*realized yes \(state 2, entity 0x[1-9A-F]`
  * `\[bt\] partner kill applied loc 40AB1A93 .*death edge seen`
  * `\[bt\] extra: kill look \(5 s after the last applied kill\): [1-9][0-9]* applied \(realized [1-9][0-9]*\), stats d 0 / 0`
  * the status `kill look on \(.. stats d 0/0\)`
* Screenshots 03 / 04 / 05 at +0.5, +2 and +5 s must show the gazer's death; the GO is the visual.
* nolog: `FAULTED`, `\[bt\] extra: byte check FAILED`.
* KillGuard takes the realized copy only with the kill look on (`allow_realized`); this leg is the first time the update's
  kill path runs on a state-2 gazer.

**two-games-bt-kill-respawn** (leg R, `ini bt_respawn=1`):
* Setup: the host at bt-field-mknot-s, the guest at -1046 36 0, field compares equal.
* The host runs `bt_sync 11 0 0x390B7DE4`.
* Pass lines:
  * host: `\[bt\] extra: respawn on \(host\): field 390B7DE4 \(test, bt_sync 11\): .*sent to the guest`
  * guest: `\[bt\] extra: RESPAWN received: field 390B7DE4 .*\(scene hash 390B7DE4\)`
  * guest: `\[bt\] extra: respawn applied: field 390B7DE4 \(EnableRespawnGazers 0x1429A76D0 on scene 0x[1-9A-F]`
  * guest: `\[bt\] extra: respawn after 2 s: field 390B7DE4: the respawn flag 0x4000000 on [0-9]+ of [1-9][0-9]* gazers here`
  * the statuses `respawn hooked \(tx [1-9]` (host) and `respawn on \(tx 0 rx 1 ok 1 no 0` (guest)
* nolog: `FAULTED`.
* The natural respawn is read from any gate run's host log: `\[bt\] extra: respawn on \(host\): field [0-9A-F]{8} \(natural\)`.

**two-games-bt-kill-respawn-realsave** (the host_save=0 leg, with a stand-in):
* Hidden runs always redirect saves, and local-test is host_save=1, so the guest runs `bt_sync 11 2 1` first.
* The host runs `bt_sync 11 0 0x390B7DE4`.
* Guest pass line:
  `\[bt\] extra: respawn not applied: field 390B7DE4: this game plays on its own real save \(host_save=0\): no respawn \(bt_sync 11 2: the test's real-save stand-in\)`
* Guest nolog: `\[bt\] extra: respawn applied`.
* A true host_save=0 guest (the launcher's Online ini) stays a manual check.

**bt-sky-sun** (solo, `ini bt_sky=1`, no dev_weather):
`pwsh -File tools\testenv\Start-TestRun.ps1 -Scenario bt-sky-sun -SeedSaves complete-100`
* Setup: bt-field-mknot-s, dev_god 2, bt_probe 1 (the census). `bt_probe 15` must read `6508 0`.
* Leg 1 is the spec's: shot 01, `bt_probe 34 10`, shot 02 at +5 s, `waitnew 15 sky done`, shot 03 2 s later.
  * `\[bt\] sky \+[0-9]: 6508 1 6518 0x1`
  * `\[bt\] sky done \(time\): [0-9]+ calls, \+0x6518 bit 0 cleared yes, 6508 [01]` (read in the tick of the clear, before
    the weather update zeroes +0x6508 at 0x142E1D66F: 1 by construction)
  * the fall-back is the next `bt_probe 15` dump, after each leg:
    `\[bt\] wx2: .* 6508 0 650A [0-9]+ 650B [0-9]+ 6515 [0-9]+ 6518 0x[0-9A-F]*[02468ACE] rainw`
  * shots: 00 (5 s before 01, no write: the drift baseline), and 03b / 06b 10 s after each stop
* Leg 2 is the module's own call: shot 04, `bt_sync 11 1 10`, shot 05, shot 06.
  * `\[bt\] extra: sky \+[0-9]+: 6508 1 6518 0x1`
  * `\[bt\] extra: sky test done \(time\)`
  * `\[bt\] extra: sky after 1 s: 6508 0 6518 0x0 \(bit 0 cleared by the game\)`
* nolog: `\[bt\] gazer loc [0-9A-F]{8} .*flags 00010004 ->` (no census change during the write), `FAULTED`.
* Manual checks:
  * "wx2 here" raw and mgr238 are equal in the three bt_probe 15 dumps;
  * the mean colour of 02 / 05 moves by more than 10 in some channel against 01 / 04 (more than the 00 -> 01 drift with no
    write), and returns in 03 / 06 or at the latest in 03b / 06b (10 s after the stop).
* Pass: bt_sky goes to 1 and kSkyRealSaveOk to true. Fail: SKY is DROPPED.

## Round 35 P: Cliff in WW1 (fight, boss lever; [enemy-sync.md](enemy-sync.md) section 30)

Both are solo, `# select: probe`, from the story pack (`pwsh -File tools\testenv\Story-Library.ps1 -Pack` once), story point 13,
about 5 min each:

    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios boss-fight-ww1 -SeedSaves story-pack -Id r35-boss-fight
    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios boss-freeze-ww1 -SeedSaves story-pack -Id r35-boss-freeze

Both start with a 1.5 s walk (`pad none 1500 ly=32761`) to wake the pad: in run b35b (20261129-082923) every `pad` step read
0 times (`device=1`), so the wheel never opened and no round fired.

- `boss-fight-ww1` (`boss_probe=1`, `boss_buff=0`, `shots_sync=1`): gear in area 100 (`dev_give 1`, `dev_give 5`, `dev_ammo
  1`), order 39 (id 320) started, `story_area 500` with the intro skipped (scene 2, scene 4), the shield (`enemy_probe 5 1`) and
  `dev_god 2`, the weapon wheel's upper-left slot (`pad dpad_right ...`) and `shots 0`, `dev_goto -4.9 -65.9 87.4` (the
  arrival marker) then `dev_goto 11.6 -80.77 86.9` (18 m short of Cliff at 24.97 -92.82 86.44), `anim_census -13 351` (his
  skeleton), `enemy_look -13 18 1.4`, three `shots 4 2 2`. Required: the wheel's `pad dpad_right` step read by the game
  (`-> ok: ... the game read the pad [1-9]`, before the bursts), a new `[shots] enqueue: ... => ours (1)` and his life
  (+0x160) below 14000 in a new `[boss] vitals DSCliffGameActor ... life <l>/...` or `[boss] census (solo): cliff:<id>:<l>/...`
  line. If the pad read fails, the pad is the problem; if `=> ours (1)` is missing, the weapon is (the wheel screenshot
  `00-wheel` and `shots 0` show it), not the aim.
- `boss-freeze-ww1`: the same reach and one burst, then (optional) Cliff alerted, `waitworld 30`, the control `enemy_probe 20
  4 15`, then `enemy_probe 20 1 15`, `20 2 15`, `20 3 15`. Required: `byte checks: 7/7 ok`, each lever's `on for 15 s`, 1 Hz
  `drift` (`from his start` for 1 and 4, `since the last set` for 2 and 3) and `released:` lines, and each of 1-3's `after
  release: moved` line. Optional: `lever 2 ... released: max drift 0.[0-4]x m`. nolog: the lever's byte check FAILED, its
  FAULT, ABANDONED, released early and refused lines.
- The order sweep has no scenario: b35b logged every order (16 -> 20130 area 1100, 46 -> 20430 area 1200, 54 -> 500 area 510,
  64 -> 20610 area 1400, 65 -> 615 area 600, 67 -> 630 area 520, 68 -> 20640 area 100, 69 -> 650 area 600).
- `boss-buff-ww1` takes the same gear, reach and bursts as optional steps, so its optional scaled-hit lines can pass.

## Round 35 puppet Higgs: probe 1 ([enemy-sync.md](enemy-sync.md) section 33)

`# select: probe`, solo, from the story pack's story point 14 (postgame-ep15), by the rematch's route (the section below):

    pwsh -File tools\testenv\Story-Library.ps1 -Pack
    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios boss-puppet-probe-higgs -SeedSaves story-pack -Id r35-puppet-probe

- `boss-puppet-probe-higgs` (solo; `dev_tools=1`, `boss_probe=1`, `boss_probe_zero_amount=1`, `enemy_phit_probe=1`, `enemy_hits=1`,
  `pose_hook=1`; timeout 360 s): the rematch's required steps and gates up to the scene (`dev_god 2`, the probe's byte checks, the
  baseline, `story_area 600 b01`, `story_order_id 1 20615` started with attempt 4 and BossBattle 1, still so 10 s later,
  `story_scene 1 20615`), plus `[config] boss_probe=1 boss_probe_zero_amount=1`, `[boss] zero amount on (boss_probe_zero_amount=1)`
  and `[enemy] hits installed` (enemy_ctx needs the hits). Then required: `[boss] census (solo): ...higgs:<id>:` (boss_sync's census
  has him; about 4 s after the scene in the rematch run) and `boss_puppet 0`'s `[bpup] his model: actor <id> entity`. Then
  `enemy_tgt 14 1 30` (the attack probe for 30 s), `enemy_attack 0x58`, optional `enemy_ctx 0x58 3` (owner Sam; made and
  inspected, nothing delivered), optional `real_spawn 12 4 1` (body 12, demo_hgs_body_def_new, 4 m ahead of Sam mirroring him;
  real_spawn places by Sam, not by Higgs) and, once it is live, optional `enemy_ctx 0x58 1` (owner the body), a screenshot, 40 s of
  the fight and a screenshot. Optional (each a question): `[shots] boss round diag on`; the fit `[bpup] his model: ...: 77 joints,
  layout BE39C83F, names match, order 0` and `[bpup] model check: fit for the puppet`; `[bpup] ground under him: <gap> m`; `[phit]
  hooks: sphere on capsule on grab on`; `[enemy] ctx attack 0x58 owner sam` and `owner body`; the body's `is live` line (`waitnew`);
  `[shots] boss round: owner` and `[shots] boss rounds:` (his rounds' weapon, magazine, speed, origin and rec+0x5C); a `[phit]` line
  with an attacker id (does he also melee; read the id against the census' higgs id, 28000 in the rematch run); `[boss] zero
  amount: attack 0x58`. nolog: Sam's death (`bit42 1`), any boss / census / story byte check FAILED, a probe / zero amount / shots
  diag / bpup / PHIT FAULT, a story FAULTED, `[seh] absorbed` (a fault inside the mod's guards). Ends with `quit` (no story_scene
  2, no return, no save). The `[boss] amount site 0x14271C0A1` summaries count the amounts before the zero (80 a hit), not what
  Sam took.
- Read: `names differ` or `order` above 0 means body 12's pose cannot be written by index (Build 1's check refuses him); the
  `[shots] boss round:` lines answer U1s (his weapon / magazine for the relay), a `[phit]` line with his attacker id (the census'
  higgs id) answers U1m.

## Round 35 puppet Higgs: Build 1, the solo loopback ([enemy-sync.md](enemy-sync.md) section 33 "Build 1")

`# select: probe`, solo, from the story pack's story point 14 (postgame-ep15), by probe 1's route:

    pwsh -File tools\testenv\Story-Library.ps1 -Pack
    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios boss-puppet-loopback-higgs -SeedSaves story-pack -Id r35-puppet-b1

- `boss-puppet-loopback-higgs` (solo; `dev_tools=1`, `boss_probe=1`, `boss_probe_zero_amount=1`, `pose_hook=1`; timeout 360 s): the
  rematch's required steps and gates up to the scene as in probe 1 (`dev_god 2`, the probe's byte checks, the zero amount on, the
  baseline, `story_area 600 b01`, `story_order_id 1 20615` started with attempt 4 and BossBattle 1, `story_scene 1 20615`), then
  required: `[boss] census (solo): ...higgs:<id>:`, `boss_puppet 0`'s `[bpup] his model: actor <id> entity ...: 77 joints, layout
  BE39C83F, names match, order 0` and `[bpup] model check: fit for the puppet`, `boss_puppet 1 3`'s `[bpup] loopback on: Higgs <id>
  entity`, `[bpup] puppet live: body 12 entity` (60 s), `[bpup] puppet shown` (30 s); after 20 s `boss_puppet 4` asked each second
  for up to 15 s (`untilnew`) until `[bpup] status: state live visible 1 applies <1..> place err 0.<..> m (sets <1..>, jumps <n>)
  pose slot <0..6> pushes <1..> forced <n> game-drove <n> faults 0 absorbed 0`, then its `[bpup]   loopback on: <1..> SBS1 built
  ... lag err <0..4>.<..> m` (`waitnew`: the puppet within 5 m of his live place moved 3 m sideways); a screenshot (the puppet 3 m
  to his side); `boss_puppet 3`'s `[bpup] puppet removed: boss_puppet 3` (`waitnew`) and a screenshot. Optional: `[bpup] loopback:
  his pose captured in enemy pose slot <k>`, `[bpup] spawning body 12`. nolog: Sam's death (`bit42 1`), any boss / census / story
  byte check FAILED, a probe / zero amount FAULT, `[bpup] .*faults [1-9]`, `[bpup] puppet off`, `[bpup] body 12 refused`, any
  `[bpup] puppet removed:` but `boss_puppet 3`'s (no SBS1 10 s, Sam asleep, a load timeout, the entity gone, a forget), `[bpup]
  spawn refused|failed`, a second or third spawn (`spawning body 12 ... (spawn 2|3 of 3`), `[bpup] orphan`, a `spawner LEAKED`,
  `[phit] PHIT FAULT`, a story FAULTED, `[seh] absorbed`. Ends with `quit` (no story_scene 2, no return, no save).
- `boss-puppet-loopback-higgs-body12` (design 9.1's second run: two body 12 instances at once): the same steps to the status and
  its screenshot, then `real_spawn 12 4 1` (required `[real] 'higgs' is live: entity`, 60 s), 5 s, the status again (`untilnew`,
  live, visible 1, faults 0), a screenshot of both, `real_remove` (required `[real] teardown (debug remove): body 'higgs': entity
  removed; spawner released`), 5 s, the status and the loopback line again (the puppet unharmed by the other instance's teardown),
  a screenshot, then `boss_puppet 3` as above; the same nologs plus `[real] ... spawner LEAKED`.
- Read: `game-drove` 0 with `forced` counting means the game stopped updating body 12 and the forced update drove it; a large
  `place err` means the game moves the body between our sets; `jumps` above 0 is his teleports (or an offset change); `applies` 0
  with `pushes` counting means the slot's model is not animated at all; `lag err` is the distance from his live place moved the
  offset, including the 150 ms render delay (his speed times 0.15 s while he walks). The body12 variant answers whether two body
  12 instances share the spawner and resource counts cleanly (the debug real body takes the partner body's path, as the phase-2
  guest's `partner_body=12` would).

## Round 35 puppet Higgs: phase 2, two games ([enemy-sync.md](enemy-sync.md) section 33 "Phase 2")

`# select: probe`, two games, from the story pack's story point 14 (postgame-ep15), by the rematch's two-games route
(`two-games-boss-probe-higgs-rematch`): the host jumps to the Beach at b01 (the guest follows by section follow), starts the
order 20615 and turns its large scene on; the guest never runs a story tool:

    pwsh -File tools\testenv\Story-Library.ps1 -Pack
    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-boss-puppet-higgs,two-games-boss-puppet-fallback -SeedSaves story-pack -GuestSeed profile-only -Id round35
    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-boss-puppet-leave,two-games-boss-puppet-host-dies,two-games-boss-puppet-intro -SeedSaves story-pack -GuestSeed profile-only -Id round35

Every one of them requires the guest's game-state watcher alive (`@guest waitlog [boss] gs bits now BossBattle 0`, its first
line) and nologs, on the guest: game state BossBattle / BeatBoss / HiggsFight / bit42 set, `[story] order id` / `scene id`, a
cut played or followed (`[story] cut play ... set`, a network `... asked to start`, `[scene] cut follow: this game starts the
same network` / `teleported to the ground at the scene`); on either game a boss byte check FAILED, a probe FAULT or `probe
stopped after a fault`, a share FAULTED, `[seh] absorbed`, `[phit] PHIT FAULT`. A missed optional (`?`) step still marks the
run failed, so only steps that this route reaches are optional.

- `two-games-boss-puppet-higgs` (role host, `launcherini local-test`; both games `boss_shared_classes=cliff,higgs`,
  `boss_puppet_classes=higgs`, `boss_probe=1`, `shots_sync=1`; the host `boss_probe_zero_amount=1`; the guest
  `section_intro_link=0`; timeout 360 s): required: both games' `[config] boss_puppet_classes=higgs`, the guest's `[bpup] phase 2
  on (the guest)`, the host's zero amount on (Sam lives through the run), the rematch's host steps (`story_order_id 1 20615`
  started with attempt 4, `story_scene 1 20615` on), the host's census with Higgs, `[boss] mode puppet id 28000 higgs` on both
  games, the guest's `[bpup] life line: ...Higgs: N%|down` (15 s) with a screenshot while the notice is up, then on the guest
  `[bpup] puppet live: body 12 entity` (60 s), `[bpup] puppet shown` (30 s), after 10 s `boss_puppet 4` asked each second for up
  to 15 s (`untilnew`) until `[bpup] status: state live visible 1 applies <1..> place err 0.<..> m`, and the life line again; a
  screenshot of each game. Optional: `[boss] status: puppet mask none -> higgs (can feed)`, `[bpup] link: can show higgs`, the
  host's BossBattle 1, her census none, `[boss] share: host sending higgs 28000 for her puppet`, `[bpup] link: puppet mode on
  for the host's Higgs 28000`, the status's `[bpup]   link: mode puppet (host's Higgs 28000, same area 1), can show higgs, <1..>
  SBS1 fed`. nolog on the guest also: `[bpup] puppet off|removed`, `[bpup] link: puppet mode off` (a mode flap),
  `[bpup] puppet hidden: host down`, `[bpup] spawn refused|failed`, `[bpup] ...faults [1-9]`, any `[bpup] ...FAULT`; on the
  host Sam's death (`bit42 1`), a zero amount FAULT and a story FAULTED. (The cut follow's boss-fight hold is not on this route:
  the rematch's network 20615 is not catalogued; `two-games-boss-puppet-intro` tests it.)
- `two-games-boss-puppet-fallback`: the same route with the guest's `boss_puppet_classes=none` (her BST1 byte 18 stays 0, as an
  older guest's): required `[config] boss_puppet_classes=higgs` (host) / `=none` (guest), the host's zero amount on and his
  `[boss] status: puppet mask none -> higgs (can feed)` (he offers: the fallback is hers), and `[boss] mode host_only id 28000
  higgs` on both games; nolog `[boss] mode puppet` on both, the host's `share: host sending ... for her puppet`, and on the guest
  `[bpup] puppet live`, `[bpup] phase 2 on` and `[boss] status: puppet mask` (her byte 18 never set).
- `two-games-boss-puppet-leave` (design 9.5): the higgs route to the puppet shown, then a 20 s link outage (`@both action
  coop_session 1 20000`) stands for the host leaving: required on the guest `[coop] guest: the link to the host is lost`,
  `[bpup] puppet hidden: no SBS1 for 1 s`, `[bpup] puppet removed: no SBS1 for 10 s|the mode is not puppet for 2 s`, `[bpup]
  link: puppet mode off`, then `[coop] guest: the link is back after`; screenshots before, during and after.
- `two-games-boss-puppet-host-dies` (design 9.6): the higgs route without the host's zero amount and god mode: required the
  host's `[boss] share: host down: SBS1 of higgs 28000 sent hidden` (120 s) and the guest's `[bpup] puppet hidden: host down`.
  A probe: if Sam dies before her puppet is live the hide line may not come (read the log). Phase 3's hit refusal and the Retry
  check (no two Higgs after it) are not in this phase.
- `two-games-boss-puppet-intro` (design 9.7, the prerequisite): story point 14 at b01, the host to the `cs07_00800` scene origin
  (`story_cut 5 36`), the guest teleported to him, the host plays row 36 (`story_cut 1 36`; his `[scene] cut follow: host
  started network ...: CUTPLAN sent` required); required on the guest `[scene] cut follow: held: refused: cs07_00800 is mission
  615's boss-fight cutscene`; nolog on the guest `[story] cut play|follow: the host` and `[story] cut follow refused` (the second
  guard never needed).
- Read: the status's `place err` over the link (the host's frames are 10 Hz with the link's delay: a larger error than the
  loopback's means the render delay is short for the link); `filtered` counts frames of another boss and the frames that came
  before her mode turned puppet (the host already sends in his own puppet mode), so a small count is normal; the life line's text
  and how often it changed are in `[bpup] life line:` (the notice itself is in the guest's `01-guest-life-line` screenshot).

## Round 35 puppet Higgs: phase 3, her hits ([enemy-sync.md](enemy-sync.md) section 33 "Phase 3")

`# select: probe`, two games, phase 2's route and setup (`two-games-boss-puppet-higgs`), `boss_puppet_hits` at its default 1:

    pwsh -File tools\testenv\Story-Library.ps1 -Pack
    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-boss-puppet-hits -SeedSaves story-pack -GuestSeed profile-only -Id round35

- `two-games-boss-puppet-hits` (role host, `launcherini local-test`; the same ini lines as `two-games-boss-puppet-higgs`; timeout
  360 s): everything `two-games-boss-puppet-higgs` requires up to the status line and the second life line, then on the guest
  `[phit] puppet hits on (the guest): sphere on capsule on` (the detours went in at start-up), `boss_puppet 2 0x117 3` (three
  test hits of her punch at the puppet's chest) with `[bpup] hits test: 3 hit(s) of attack 0x117 ...`, `[bpup] hits test 3/3:
  ... sent` and `[boss] her hit #<n> on higgs 28000 attack 0x117: sent (BHT1, a test, <m> m from his puppet's root)`; on the host
  `[boss] her hit #<n> on the puppet's higgs 28000 attack 0x117: from her puppet` and `[boss] her hit #<n> on higgs 28000 attack
  0x117: applied|no change`; back on the guest `... applied|no change on the host` and `[bpup] life line: ...Higgs: N%|down - hit`
  (a screenshot, `02-guest-life-line-hit`). Then six pad X punches (her real queries) with optional `[bpup] her swing missed|hit on
  the puppet: attack 0x117` (only while armed: the puppet shown within 30 m; it stands where his Higgs is, so a miss or nothing is
  the expected answer) and the status's `[bpup]   hits: ...` line. Optional also: `[bpup] hits armed (the puppet <d> m away`,
  the host's `[boss] share: host sending higgs 28000 for her puppet (SBS1 10 Hz; her hits on it taken`. nolog: the template's,
  plus on the guest `[bpup] boss_puppet 2 refused`, `[bpup] hits test stopped`, `[phit] puppet hits off`, `[boss] her hit #<n> on
  higgs 28000 attack 0x117: not an attack|NOT sent|refused on the host`, and on the host `... on the puppet's higgs ... refused
  here` (boss_puppet_hits=0 on his side).
- Read: `no change` (his handler takes the amount from the attack's entry: 0x117 may not hurt him) against `applied` (life a ->
  b); the gap in her miss lines (how far her punch was from the 0.45 x 1.90 m capsule); the status's queries tested and lost.
- `two-games-boss-puppet-defaults` (v0.50.0): `two-games-boss-puppet-hits` without the `boss_shared_classes` and
  `boss_puppet_classes` lines, so the defaults decide (cliff shared, higgs puppet, hits on, life line off). Also required on the
  guest: `[config] boss_puppet_classes=higgs boss_puppet_hits=1 boss_puppet_life_line=0` and a life line logged `(not shown:
  boss_puppet_life_line=0)`.

## Round 35 rematch: the post-game Higgs by route 1 (area, order, mission scene)

`# select: probe`, solo, from the story pack's story point 14 (postgame-ep15). The order-id run (`boss-probe-higgs-order-id`,
run 20261129-133903) started 20615 but landed 600 m from the arena with BossBattle dropped at the area jump and no Higgs; this
one jumps first, at the arena's own arrival, then starts the order there and turns the mission's large scene on with the
game's own command (docs/debug-actions.md `story_area <area> <preset>`, `story_scene`):

    pwsh -File tools\testenv\Story-Library.ps1 -Pack
    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios boss-probe-higgs-rematch -SeedSaves story-pack -Id r35-higgs-rematch

- `boss-probe-higgs-rematch` (solo; `dev_tools=1`, `boss_probe=1`; timeout 360 s): required: `dev_god 2` (Sam invulnerable,
  `[dev] god mode: ... -> 2`), the boss probe's byte checks, a
  baseline census (tag 150), `story_order_id 0 20615` with the story jump tools' summary line and `[story] order id 20615:`;
  `story_area 600 b01` with `[story] area jump: arrival set to ch_area_locator_b01_from_04_m00610`, `area jump N -> 600
  requested` and `area jump: in area 600 after`; then in area 600 the order's gates (`untilnew` on `order id 20615: ...; start
  gate free`, so the baseline's line from area 200 never counts; `story_order_id 1 20615` with `start requested`, `started:
  attempt 4`, the boss probe's `gs bits now BossBattle 1`; after 10 s `story_order_id 0` with `attempt 0x2C=4` (or 2048) and
  `story_scene 0` with `BossBattle 1` and `order attempt 4`), then `story_scene 1 20615` (`scene id 20615 on:
  ActivateMissionLargeScene(...) called; scene fact F0 -> F1 ...`; it refuses by itself unless the order runs in area 600 with
  BossBattle): a failed gate ends the run (quit) before any scene write; the censuses at 5 / 15 / 30 s after the scene (tags 151-153) and at the fight
  scene's origin (tag 154), each with `story_cut 4 36` before it. Optional (each a question): the summary's `scene on`,
  `story_scene 0 20615` (`[story] scene id 20615 now:`) before the jump, after it, before and after the scene goes on and at
  the origin; the landing check `5 s later in area 600 ... - standing`; `scene watch id 20615: 1 Hz for 60
  s` (the watch's 1 Hz lines say whether BossBattle holds, the scene runs and the order moves); `cut row 36: cs07_00800`;
  `DSHiggsGameActor` in the census's class line, `[boss] vitals DSHiggsGameActor actor` and `HiggsFight 1`; `story_cut 5 36`
  (`cut go cs07_00800 (row 36)`); at the end `quit` (no `story_scene 2`: it would unload the scene under the order or the
  fight, and refuses there; no return, no save). nolog: Sam's death (`gs bits now ... bit42 1`), any boss / census / story
  byte check FAILED, a probe FAULT, a story FAULTED.
- Never in it: Sam's death, a kill, a complete or a fail (no `story_order 2` / `4`, never NotifyBeatBoss / NotifyBossBattle).
  Read the scene facts against route.md section 3: the scene fact 1 with `running 0` for the whole watch means the mission
  scene entry is not there in an area entered without a mission (route 2: start before the load); row 36's condition still
  false with the scene running means the second ConditionGraph's facts (`ldfn_00615_check_mission_scene_active`,
  `ldfp_00610_success`) are missing.

## Round 35 S2: the profile table and the shared Higgs ([enemy-sync.md](enemy-sync.md) section 32)

Both are `# select: probe` (they answer questions; neither is a gate), from the story pack's story point 14 (postgame-ep15, the
only pack point past the Beach fight), by the post-game Higgs mission's id (route C, `story_order_id`, never a complete or a
fail):

    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios boss-probe-higgs-order-id -SeedSaves story-pack -Id r35-higgs-order-id
    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-boss-share-higgs -SeedSaves story-pack -GuestSeed profile-only -Id r35-boss-share-higgs

- `boss-probe-higgs-order-id` (solo; `dev_tools=1`, `boss_probe=1`): a baseline census (tag 140), `story_order_id 0 20615`
  (required: `[story] order id 20615: `, the line that says whether it is in the Order list, its info and its start gate), then
  optional: the gate free, `story_order_id 5 20615` (its order point, when in this area), `story_order_id 1 20615` with `start
  requested` and `started: attempt 4`, and after the censuses at 5 / 15 / 30 s (tags 141-143) a `[boss] vitals DSHiggsGameActor`
  line and gs `HiggsFight 1`. nolog: any boss / census / story byte check FAILED, a probe FAULT, a story FAULTED.
- `two-games-boss-share-higgs` (two games, the launcher's Local test files plus `boss_shared_classes=higgs` and `shots_sync=1` on
  both, `section_intro_link=0` on the guest): required on both `[boss] share Higgs byte checks: 15/15 ok` and `[boss] share on
  (<role>): higgs is in boss_shared_classes, byte checks ok, his applier detour in`; the host's `story_order_id 0 20615` line;
  Higgs in both censuses; `[boss] share higgs <id>: on` on both, the host's `mode shared ... higgs` and `share: host sending
  higgs`, the guest's `share: her Higgs <id> frozen` and `SBS1 received from the host (higgs`; the host's `boss_hit 0 3 2`
  (`hit test #1 higgs <id> attack 0x104: applied (life` or `refused (immune`); the guest's `boss_hit_send 0x104 3` (`sent
  (BHT1`, the host's `applied (life` or `refused (`, her `applied|refused on the host`). Optional: the order start and its intro
  skip, her pose slot, her copy's life lines, `her local damage on the mirror not applied` (X8), the hidden follow's lines, the
  host's sender stopping after the guest quits. nolog (both): `NOT frozen`, `FAULT in the boss apply`, `share: .*FAULTED`, `share
  Higgs byte check FAILED`, a bad SBS1 / BHT1 / BST1, `[enemy] boss fallback:`, the census byte check, and on the guest `not an
  attack Higgs takes`.

## Round 35 S1: the shared Cliff ([enemy-sync.md](enemy-sync.md) "Round 35 S1: shared Cliff")

Both are `# select: probe` until they pass once, from the story pack, story point 13, WW1 (order 39, `story_area 500`, the
intro skipped):

    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios boss-hit-ww1 -SeedSaves story-pack -Id r35-boss-hit
    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-boss-share-ww1 -SeedSaves story-pack -GuestSeed profile-only -Id r35-boss-share

- `boss-hit-ww1` (solo; `enemy_hits=1`, `boss_buff_when=2`, `boss_buff_test_partner=1`, `dev_tools=1`): near Cliff
  (`dev_goto -4.9 -65.9 87.4`, optional `enemy_look -13 18 1.4`), then `boss_hit 0 3`. Required: `[boss] hit test #1 cliff
  <id> attack 0x47: applied (life a -> b)` or `refused (<why>)` (the solo credit id and his waking are unproven: the reason is the
  answer). Optional (`waitlog`: these lines can be written before the step starts): an applied line, the buff's `boss scale id`
  line, a census life below max. nolog: `[boss] FAULT in the boss
  apply`, the buff's FAULT / OFF lines.
- `two-games-boss-share-ww1` (two games, the launcher's Local test files with `boss_shared_classes` at its default `cliff`, `shots_sync=1` on
  both, `section_intro_link=0` on the guest): the host goes near Cliff; required on both `[boss] share on (<role>): cliff is in
  boss_shared_classes, byte checks ok` and `[boss] share cliff <id>: on`; the host's `mode shared` and `share: host sending
  cliff`; the guest's `share: her Cliff <id> frozen` and `SBS1 received from the host`; the host's `boss_hit 0 3` with
  `hit test #1 ... applied (life` and the guest's `her copy's life a -> b`; the guest's `boss_hit_send 0x47 3` with her `sent
  (BHT1`, the host's `her hit #n on cliff ...: applied (life` and her `applied on the host`; back (`story_area -1`): her `her
  Cliff <id> released (` and the host's `host stopped sending cliff`. Optional: her pose slot's `applies the host's pose`
  (logged at the freeze when a pose slot was free). Her Cliff is frozen only while neither Cliff is hidden or asleep and her
  +0x1F8 has no Occupied of the game's own (else `her Cliff <id>: none (<why>)` and the pair stays local).
  nolog (both): `NOT frozen`, `FAULT in the boss apply`, `share: .*FAULTED`, `gauge byte check FAILED`, a bad SBS1 / BHT1 /
  BST1, `[enemy] boss fallback:` and the census byte check. Guest screenshots `00-guest-copy`, `01-guest-after-hits`,
  `02-guest-back`.
- `two-games-boss-share-ww2` / `two-games-boss-share-vietnam` (round 35 S1b copies of `-ww1` for WW2 and Vietnam; probe-selected):
  round 35 S0 puts the guest's goto at the host's own spot (`?@guest action enemy_look -13 18 1.4`, then `?@guest waitworld 45
  goto`); her old 25 m spot left her hanging over no ground in run `20261129-110523` (below). WW2 plays no intro cutscene
  (`20261129-110200`: its two optional intro waits were the run's only failures), so `-ww2` has no intro skip steps. The
  Vietnam guest's way back is optional and waits up to 150 s for either her area change (`[story] area jump: in area <not 520>
  after`) or the host's story-follow save of his return (`[coop] guest: in the world after ... the host's save #n`, n >= 2).

## Round 35 S0: the guest down in a section, dev_goto's ground ([coop-session.md](coop-session.md) "The guest down in a section")

Run `20261129-110523-two-games-boss-share-vietnam`: the guest's `enemy_look -13 25` goto put her at Cliff's z (144.52) with no
ground under her. PlaceOn's +-2 m probe hit nothing, so she hung at exactly z + 0.5 (dz 0.00), and the tracker called that
`settled` after 1.5 s of hanging still. She then fell about 1000 m in 8 s and went down (gs bit 42 PlayerDied, then KnotSpace;
dev_god 2 does not stop that state). Her section follow then waited forever (`Sam is not free: game state: KnotSpace|bit42`), and
so did the host's story-follow save (`[coop] guest: story follow waits (KnotSpace)`). The new lines:

* dev_goto (any game; docs/debug-actions.md "dev_goto"): before `settled`, one static-layer ray under Sam (2 m above his feet to
  300 m below):
  * `[dev] goto #n: no ground under (x, y) at z Z (Sam hangs where PlaceOn put him; target z T): the ground is D m below,
    placed again on it (#k): <teleport text>`
  * `[dev] goto #n: no ground under (x, y): Sam hangs at z Z where PlaceOn put him after S s (the ray finds nothing within 300 m
    below|no placement left for the ground below; k placement(s))`, then the return to his start. The goto reports failed:
    `no ground under x y`, or `...; and no ground under his start either`.
  * A `settled` line may end in `; the ground unchecked (no ray)` (the ray's byte checks or no physics world) or `; the static
    ray sees no ground under his feet (a structure?)` (he stands off the placement height on something the static layer does
    not hold). Both still count as settled.
  * The fall watch, 10 s after `settled`: `[dev] goto #n: Sam is falling S s after it settled at (x, y, z): D m in F s, now z Z;
    putting him back at his start`, then the usual return lines. The goto then reports failed (`Sam fell D m after it settled`).
* `enemy_look -13`: the target's z is the ground under the target spot (a ray from 20 m above the slope's z to 200 m below it).
  The look line's Sam part ends with `the ground there`, `the ground unchecked (ray r): the slope's z` or `no ground found
  there: the slope's z`.
* The guest (a host_save=1 guest with section follow, `section_rescue=1` by default): `[config] section_rescue=N`; `[scene]
  section rescue on: a fall out of a section is caught, and 20 s down there moves her game on (section_rescue=1)` / `... off:
  host_save=0|section follow is off (...)` / `... off (...)`.
  * `[rescue] fall rescue #n: she fell D m in S s in <section> (from (x, y), now z Z, the host at z H[, no ground under her]):
    placed at the host's position (x, y, z): <teleport text>`; with no fresh host position on foot in her area: `... placed at
    the game's safe position: <unstuck text>`. Refused: `[rescue] fall rescue to the host|to the safe position refused: <why>`,
    once per reason.
  * `[rescue] death guard on: she falls in <section> (a lethal health write is dropped)` / `[rescue] death guard off` /
    `[rescue] death guard unavailable: the health setter hook is off (ride_together=0 or its byte check)`; a dropped write:
    `[rescue] death guard: her health kept at H (the game set V, called from ds.exe+0x...)` (the first 8), then `[rescue] death
    guard: N lethal writes dropped so far` every 8 more.
  * `[rescue] down: she is down (KnotSpace|bit42) in <section> for 20 s: her game is moved on (the host's save, else the forced
    follow)`, and `[rescue] down: she is up again (or out of the section)` when that ends.
  * With a story-follow save of the host's here or arriving: `[rescue] down: she is down in <section> for S s: the host's
    story-follow save loads in the Seam`, and from coop `[coop] guest: story follow: she is down in a section for 20 s: a
    story-follow save of the host's loads even in the Seam (KnotSpace)`, then `[coop] guest: story follow: loading the host's
    save #n after S s: she is down in a section (KnotSpace) for 20 s and the Seam never loads a save of hers`. When it ends with
    a save waiting: `[coop] guest: story follow: she is up again (or out of the section): the Seam holds a story-follow save again`.
  * With the host fresh in another area she can follow into: `[rescue] down: she is down (KnotSpace|bit42) in <section> for S
    s: forcing the follow to <area> (area N, the host's position|the area's arrival point, try k): <story jump text>`, or
    `...: REFUSED: <why>`; tried again every 10 s while she stays down.
  * With the host in her own section and no save on its way: `[rescue] down: she is down in <section> for S s and the host is
    in her section: nothing to follow (she waits for his next save or her own input)`, once.
* Unproven (no hidden run yet): that an area change or a save load started from the Seam completes; that `game::Unstuck`'s safe
  position is good in a section; that the static layer holds every section's ground (a structure there reads `unseen`, which
  still counts as settled). A fall that kills her outside the health setter (the 0x1428FD570 death state takes no god check)
  is not stopped by the death guard; the fall rescue is the fix for it.

## Round 37 G27: dev_cargo, solo (`dev-cargo-solo`; docs/debug-actions.md "Dev cargo")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios dev-cargo-solo -SeedSaves complete-100 -Id round37-cargo`.
* Steps: the byte checks name `cargo`; `dev_cargo 5` (the catalogue, read only); `dev_cargo 1 1` (one Normal M case) and
  `[dev] cargo Order 1 cargo ...: 1/1 arrived`; `dev_cargo 2` and `[dev] cargo drop: piece #i: ...: on the ground`; `dev_cargo 3`
  and `[dev] cargo pick-up: piece #i: ...: on Sam`; `dev_cargo 4` between them; the world tools' gate under the real-save
  override; no FAULT, no failed byte check, no faulted call.
* **`20261203-225142-dev-cargo-solo` PASS** (37 steps, 152 s): 72/72 byte checks; piece #837 on Sam -> on the ground (entity index 123,
  the game's "Carry on Back" prompt in `02-dropped.png`) -> on Sam; saves unchanged; game server: 0 write requests, 0 blocked
  kinds; Steam stats 0.
* Not covered: delivery at a terminal (a dev_cargo piece belongs to no order; docs/debug-actions.md "Dev cargo").

## Round 37 G28: the actor census on two games (`two-games-actor-census`; docs/debug-actions.md "Actor census")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-actor-census -SeedSaves complete-100
  -GuestSeed profile-only -Id <id>` (a probe: `# select: probe`, area `research`).
* Steps: both Sams at the MULE camp SW of Lake Knot City (the guest 4 m beside the host); `@both action actor_census 1 0 0`,
  the byte checks `bots and carts ok, cargo ok` and the three summary lines (cargo non-zero) on both; 20 s later tag 2; no
  failed byte check, no OTGC write.
* Afterwards: `python -I tools\testenv\actor-census-compare.py build-testenv\runs\<run> [--tol 2] [--list N]`: per tag and kind
  the counts, the matched keys (exact, then within `--tol` metres for the place keys of one class or code: the 1 m grid's
  edges), the rate (matched / the larger count), the CRCs, the GUID-matched place difference, and the unmatched cargo by its
  `+0x80` holder kind. Exit 1 when the logs share no tag. `--self-test` checks the matcher (no game).
* **`20261203-231138-two-games-actor-census` PASS** (33 steps, 109 s) and **`20261203-231551-two-games-actor-census` PASS**
  (33 steps, 86 s; the build with the per-holder-kind baggage line). 12/12 byte checks, 3/3 classes on both games; a census
  takes 15-32 ms. The second run:

  | Tag | Bots (GUID) | Carts (no locator: place keys) | Cargo |
  |---|---|---|---|
  | 1 (+0 s) | 1 / 1, 100 %, CRC same | 17 / 17, 100 %, CRC same | host 1571, guest 1576: 1534 matched (3 within 2 m) = 97.3 % |
  | 2 (+20 s) | 1 / 1, 100 %, CRC same | 17 / 17, 100 %, CRC same | host 1571, guest 1589: 1533 matched (4 within 2 m) = 96.5 % |

  The first run read the same except carts 17 / 18: the guest had one more `DSCartGameActor` at (0, 0, 0) (94.4 %). The
  unmatched cargo is 37-38 pieces per world on holder kind 8, at places 10-20 m apart in the two worlds and moving between
  the tags (the same codes in groups: something carries them), plus the guest's own pieces of kinds 6 / 7 that appear after
  her load (1576 -> 1589 in 20 s). The 22 pieces on Sam match by slot. None of the 17 carts has a locator; the one bot does.

## Round 38 G31: the guest down in the open world (`two-games-guest-down-open`; [coop-session.md](coop-session.md) "The guest down in the open world")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-guest-down-open -SeedSaves complete-100
  -GuestSeed profile-only -Id <id>` (two games, the launcher-written ini: `launcherini local-test`; `# covers: section-follow
  story-follow`).
* Config key `down_rejoin` (session.ini, default 1; allowed in scenario `config` lines). Logs: `[config] down_rejoin=N`;
  guest `[scene] down rejoin on: down 3 s in the open world she loads the host's save waiting for her, else asks for his newest
  save, then goes to him (down_rejoin=1)`, host `[scene] down rejoin on: the guest's DOWN shows '<guest> is down' and her ask
  offers your newest save (down_rejoin=1)`, or `... off: ...`.
* New op `dev_kill` (sandboxed saves only; docs/debug-actions.md "dev_kill"): `[dev] kill #n: Sam's health 1000.0 -> 0.0 /
  1000.0 (the game's health setter 0x1427400F0): he dies`.
* Guest lines: `[rescue] down: she is down (died) in the open world (Central) for 3 s: her game is moved on (the host's save
  here, else his newest save; then to him)`; `[coop] guest: story follow: she is down in the open world for 3 s: a story-follow
  save of the host's loads even in the Seam (KnotSpace)`; at 6 s `[rescue] down: she is down (in the Seam) in the open world
  (Central) for 6 s: asking the host for his newest save (ask #1, try 1)` (`...: NOT sent: the host's game takes no DOWN (...)` for a peer
  without `kCapDown`); `[coop] guest: story follow: loading the host's save #N after S s: she is down in the open world
  (KnotSpace) and the Seam never loads a save of hers`; then the usual `in the host's world #W again`, `verified` and
  `teleport to the host` lines; `[rescue] down: she is up again (or out of the section)`.
* Host lines: `[scene] the guest is down (died|in the Seam|Game Over, <area>, S s): '<guest> is down' on your screen`; `[scene]
  the guest asks for your newest save (ask #n, down S s, <area>): coop offers it`; `[coop] host: the partner is down (ask #n):
  offering your newest save as a story follow (load #L, world #W): she loads it and comes to you` (or `... the save on its way
  to her answers it` / `... your story save waiting to be offered answers it` / a wait line while she cannot load);
  `[scene] the guest is up again`, or `[scene] the guest's down state went stale (no DOWN for 6 s): the banner ends`.
* Steps: both at `road-holo` (Central, the guest 4 m beside the host). A: `@guest action dev_kill`; the guest's 3 s and ask
  lines; the host's down, ask and offer lines (load #2) and screenshot `01-host-guest-down` (the banner "<guest> is down (in
  the Seam): she rejoins you at your newest save"); the guest's load, verify and teleport within 30 s; `log_positions`. B: the
  host's `story_follow 9` then `story_save 1` (a real story-follow offer, load #3); then the guest's second `dev_kill`; the
  guest must load save #3 from the Seam within 25 s and teleport. `nologs`: a second ask, load #4, a new world, a story
  MISMATCH, a FAULT.
* **`20261204-003245-two-games-guest-down-open` PASS** (59 steps; the first build): the same timings as below, but the host's
  screenshot showed "Your partner is in a cutscene (2 s)" (her death and Seam count as a cutscene for the mirror). The down
  banner now overrides it.
* **`20261204-003528-two-games-guest-down-open` PASS** (59 steps, 112 s). A: kill at 35.89 s (guest clock), the 3 s line at
  38.92, ask #1 at 41.91; host: down at +0 s, ask taken and load #2 offered at once; the save's transfer took about 9 s; the
  load at 51.39 (0.0 s at the gate), in the host's world at 57.47, verified at 58.49, teleport at 59.49: **23.6 s from her
  death to beside him**; `log_positions` after: the guest at (-1448.20, 403.10, 334.77), the host's own position (0 m). B: kill
  at 69.91, the story save (load #3) already on its way; the gate waited on her death cutscene (`waits (Cutscene)`) and the
  Seam, loaded at 84.91 (**15.0 s after her death**), teleport at 92.67. No second ask, no load #4. Banner verified in
  `01-host-guest-down.png`. Host saves unchanged, game server: 0 write requests, Steam stats guard on (both), cloud uploads 0.
* Not covered by a run: her Game Over screen and Retry / Continue (G32), a voidout in her world (G32 / G35), a real lethal
  Demens round or fall in the open world (the same down path; only `dev_kill` was used), the 30 s re-ask (`try 2`), a
  `down_rejoin=0` run, and a host that cannot offer (in a menu, not in the world).

## Round 38 G32: the guest's Game Over (`two-games-guest-gameover`; [coop-session.md](coop-session.md) "The guest's Game Over")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-guest-gameover -SeedSaves complete-100
  -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: host-save story-follow`).
* Guest install line: `[coop] guest: in-world load redirect ON (0x14362D750; 5 callers byte-checked): ...` (or `... OFF: ...`).
* New op `dev_gameover` (sandboxed saves only; docs/debug-actions.md "dev_gameover"); `coop_session 7 2` on the guest is her
  Retry (`TEST: retry`).
* Guest lines: `[coop] guest: in-world load request #n (<Continue|Retry|Load|mission retry|TEST: retry>: type 0xT, index I,
  reason R) -> the host's newest save #N (manualsaveS, it was waiting for you | the one you are in) loads instead
  (0x142636990); then the teleport to the host`; `[coop] guest: in-world load request #n (<kind>): the host's save #N is
  loaded instead; the teleport to the host follows`; `[coop] guest: Game Over: teleport to the host (debug action #k: Teleport
  to partner)`. For the Load page also `[coop] guest: the load page's decision in the world: ...`. Failure lines (`nolog`):
  `... (FAULTED|MISSING|no host save)`, `no position of the host within 15 s`.
* Steps: both at `road-holo`. A: `@guest action coop_session 7 2` 12 s after her fresh load (no checkpoint): the redirect to
  the save she is in, the new world, the teleport, `log_positions`. B: `@guest action dev_gameover`; pad A every 4 s
  (`untilnew 180 4000 ... => pad A 150`) until the redirect line; the new world, the teleport, `log_positions`, screenshots.
* **`20261204-011014-two-games-guest-gameover` PASS** (41 steps, 190 s). A: the request at 36.58 s (guest clock) -> host save
  #1 (manualsave5, the one she is in), in the world at 42.42 (5.8 s), teleport at 44.44; `log_positions`: the guest at the
  host's position (0 m; the save put her 370 m away). B: dev_gameover at 54.72; her G31 down ask (6 s in the Seam) had the
  host offer save #2, held at the gate (`story follow waits (GameOver)`); the Game Over menu took input after ~95 s; pad A
  opened its Load page, the next pad A chose manualsave5 -> `in-world load request #2 (Load: type 0x1, index 5, reason 1) ->
  the host's newest save #2 (manualsave6, it was waiting for you)` at 153.61, in the world at 159.47, verified, teleport at
  161.47, 0.01 m from him; `03-guest-after-pad` / `04-guest-back-b` in the world (not stuck). Host saves unchanged, 0
  game-server writes, Steam stats guard on (both), no quick-save file in her folder.
* `20261204-010541-two-games-guest-gameover` FAIL: the same behaviour (redirect #2 at 154.09, teleport at 161.97); only the
  scenario's regex expected save #1 (it was the waiting #2).
* Not covered by a run: the Game Over menu's Continue item (pad A landed on Load), a Retry with a real checkpoint, a mission
  Game Over (body bag, timers), the quick-save sweep removing a real file.

## Round 38 G35: a faint (`two-games-host-faint`; [coop-session.md](coop-session.md) "A faint")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-host-faint -SeedSaves complete-100
  -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: section-follow`).
* Config key `faint_regroup` (session.ini, default 1; allowed in scenario `config` lines). Logs: `[config] faint_regroup=N`;
  host `[scene] faint regroup on: his faint is a banner and a regroup offer on the guest's screen; hers a banner here
  (faint_regroup=1)`, guest `[scene] faint regroup on: her faint that moves her over 200 m takes her back to the host; his opens
  a one-time offer (hold F or the pad's X) (faint_regroup=1)`, or `... on: the faint's banner only (host_save=0: no regroup)` /
  `... off: cutscene_sync=0` / `... off`.
* New op `dev_faint [x y [z]]` (sandboxed saves only; docs/debug-actions.md "dev_faint"): `[dev] faint #n: the game's Faint
  request (0x14341F3D0) posted at (...): wake at the explicit point (...), D m away (the game's own wake point: ...)`, then
  `[dev] faint #n: the loading screen waited for Accept 2.5 s: OnPressAccept called for the hidden player (gs ...)`. New op
  `scene 10` (the guest accepts the open offer).
* Lines of the fainted game: `[enemy] our Sam fainted: told the partner in our beacon (code 5, no hold)`, `[scene] faint #n:
  this game's Sam (his Sam | her Fragile) fainted (gs bit 14) at (...)`, `[enemy] our Sam faint over: told the partner`,
  `[scene] faint #n over: this game's Sam woke D m from where he fainted (moved; S s fainted; now (...)): ...`.
* The partner's lines: guest `[enemy] host Sam fainted (its beacon, code 5): no hold ...`, `[scene] host faint: banner only
  (...)`, `[scene] faint: the host fainted (his AREA, gs bit 14) at (...)`, `[scene] faint over: the host woke D m ...: the
  regroup offer opens`, `[scene] regroup offer #n: '...'`, `[scene] regroup offer #n accepted (...)`, `[scene] regroup #n (the
  regroup offer | her faint): placed at the host's position (...)`, `[scene] regroup #n check: she is D m from the host`; host
  `[scene] the guest fainted (<area>, S s): '<guest> fainted (knocked out)' on your screen`. Failure lines (`nolog`): `FAULT`,
  `regroup ... NOT placed`.
* Steps: both at `road-holo` (Central, the guest 4 m beside the host). A: `action dev_faint -1741.90 2037.95 226.17` (outside
  Distribution Center North, about 1.7 km); both sides' faint lines, screenshot `01-guest-host-fainted`; his faint over; her
  offer, screenshot `02-guest-offer`; `@guest pad X 1500`; accepted, placed, the check; `log_positions`. B: `@guest action
  dev_faint -1448.20 403.10 334.70` (back to the highway); the host's `the guest fainted` line and screenshot
  `04-host-guest-fainted`; her faint over with `she is taken back to him`, regroup #2 placed, the check.
* `20261204-014549-two-games-host-faint` FAIL (the first build): the faint posted, both banners and the guest's lines came,
  but the host's game stood on the loading screen's "Resume Game" (gs Faint | Renovation | Setup | SystemPause | bit 41) until
  the end: nobody pressed it. The dev op now presses it.
* **`20261204-015347-two-games-host-faint` PASS** (52 steps, 131 s). A: faint at 43.70 s (host clock), wake 1661 m away (the
  game's own wake point: his own position, 0 m); Accept pressed at 61.34; his faint over at 67.50 (21.2 s fainted, woke 1662 m
  away); on the guest: beacon code 5 and the AREA's bit at +0.5 s, the offer at 60.11 (guest clock), the pad's X accepted it
  after 1.4 s, placed at 61.53 (1663 m), check 0.1 m from him. B: her faint at 70.89, Accept at 88.89, over at 95.69 (22.2 s,
  1662 m, 1663 m from him), taken back at once (placed at 95.69), check 0.3 m; the host's banner "Your partner fainted
  (knocked out)" in `04-host-guest-fainted.png`, her offer in `02-guest-offer.png`. Host saves unchanged, game server: 0 write
  requests, Steam stats guard on (both), cloud uploads 0.
* Not covered by a run: a real MULE knock-out (the game's own wake point), the F key, the offer's expiry and its nearby /
  cancel closes, a peer without `kCapFaint`, `faint_regroup=0` and `host_save=0`.

## Round 38 G36: partner status (`two-games-partner-status`; [real-partner-body.md](real-partner-body.md) section 10.7)

* **Reverted at the user's request (2026-12-04): native UI only; the nametag shows the name only.** The vitals block, the
  tag's bar and line, the partner status banner and `name_tags 4` / `5` are gone; `two-games-partner-status` is retired (its
  scenario file removed); the runs below stay as history (`20261204-022352` protected).
* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-partner-status -SeedSaves complete-100
  -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: name-tags`).
* New ops: `name_tags 4` (log both sides' vitals and the banner), `name_tags 5 <code> [s]` (hidden runs only: fake our down
  code in the vitals block), `dev_kill <h>` (sandboxed saves only: his health to `h`, he lives). docs/debug-actions.md.
* Steps: both at `road-holo` (the guest 4 m beside the host). A: both games' `[tags] vitals: 13 byte checks: ...` and `the
  partner takes our vitals block`, each logs the other's vitals. B: `@guest action dev_kill 400`; the host's `[tags] partner
  vitals: health NN%` under 90%; screenshot `01-host-tag-vitals`. C: `@guest action name_tags 5 2 15`; the host's `partner
  vitals: ..., in the Seam`, `[scene] partner status '... is in the Seam': on your screen` (screenshot
  `02-host-guest-in-seam`), then `... up`, `'... is back'` (`03-host-guest-back`) and `partner status banner ended`. D: `action
  name_tags 5 4 10` on the host; the guest's `'... fainted (knocked out)'` (`04-guest-host-fainted`), back, ended. `nolog`:
  `FAULT`, `vitals: byte check failed`, `partner vitals: stale`, the guest's `[rescue] down:` (the fake must not start a
  rejoin).
* The banner lines are written in the same tick as the vitals line a `waitnew` just matched: they are `waitlog` (each is the
  first of its kind in its game's log); `20261204-022201` FAILED on that race.
* `20261204-021840-two-games-partner-status` FAIL: neither game sent STN1 (no `name=` and no Steam persona in a hidden run,
  so no name to send), so neither took the block. STN1 now goes with an empty name when the block is sent.
* **`20261204-022352-two-games-partner-status` PASS** (57 steps, 104 s). Guest `damage #1: Sam's health 1000.0 -> 400.0 /
  1000.0`; 1.6 s later the host's `partner vitals: health 42%, blood 100%, stamina 100%, battery 100%, boots 31%, up`, then
  49%, 54%, ... (the game's regeneration). Her faked Seam: the host's banner "Your partner is in the Seam" and her tag "DOWN:
  in the Seam" with a half health bar in `02-host-guest-in-seam.png`; "Your partner is back" 15 s later; ended 6 s after.
  His faked faint on her screen: "Your partner fainted (knocked out)", back, ended. Host saves unchanged, game server: 0
  write requests, Steam stats guard on (both).
* Not covered by a run: a real death / Seam / faint feeding the block (the down code is read from the same game state bits
  as SCN1 DOWN, proven by the G31 / G35 runs), a peer without the capability bit (unit test only), two PCs over Steam.

## Round 38 G34 / G37: a real death in a camp fight (`two-games-enemy-camp-host-death`; [coop-session.md](coop-session.md) "The host's death and Retry", [enemy-sync.md](enemy-sync.md) 14.9)

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-enemy-camp-host-death -SeedSaves complete-100
  -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: enemy-own host-save story-follow
  section-follow`).
* Steps (round 38, passing): S the checkpoint (`coop_session 7 1`) before and after a host `story_save 1` on `road-holo`.
  A both at the MULE camp SW of Lake Knot City, MULEs resurrected, sync on, a mirror on; the host's `dev_kill`; his `[scene]
  down #1`; her `[enemy] host Sam down (...): holding [1-9][0-9]* mirrors` (G37 A), `[scene] down: the host is down`, `host
  Knot Space: banner only`; `untilnew 90 5500 [self] cutscene ... [Cutscene|KnotSpace => pad none 5000 ly=32767` (his death's
  cutscene needs his input in the Seam); her `host cutscene kind N (...): banner only (the host is down in the open world)`
  (G33); his `[self] cutscene over`; pad A every 4 s until his `down #1 over`; her `down over: ... no load here; the regroup
  offer opens (his repatriation)` and the offer's text; `scene 10` every 3 s until accepted; `regroup #n (the regroup
  offer): placed`, `check: she is <20 m`; `@guest nolog` both `guest held` forms. Both back to the camp (her first), a mirror
  on again. B the forced take (`enemy_own 0 2`), her 5 s `owned here: n=[1-9]`, her `dev_kill`, the host's `guest Fragile
  down (...): holding`, her G31 ask, her `sync on (guest)` and a mirror on after her reload, the host's `partner is down (ask
  #1)` and `guest Fragile back: resuming`, her story-follow teleport. `nolog`: FAULT, byte check FAILED, OTGC WRITE,
  MISMATCH, `regroup ... NOT placed`. The Retry (R) is now `two-games-host-retry` (below).
* Window lessons: `waitnew` sees only lines since the previous step STARTED, and a failed optional (`?`) step fails the
  run; lines that two games write within ~0.1 s of each other (her hold vs his kill, her take vs his forced line, her mirror
  vs her sync on) use `waitlog` with a first-time pattern or a periodic status line (`owned here: n=`).
* The game refuses every save at the MULE camp: `[story] save here: refused: ... refusal reasons 0x00000002` for an autosave
  (`20261204-025209`) and a manual save (`20261204-025604`); the scenario saves on the highway.
* **`20261204-025829-two-games-enemy-camp-host-death` FAIL** (46 steps, 129 s; kept for its measurement): no checkpoint before
  or after the manual save. His death: `kill #1: Sam's health 1000.0 -> 0.0` at 57.9 s, `game state bit42`, `[scene] down #1:
  this game's Sam (his Sam) is down (died (bit 42)) at (1517.9, 992.0, 172.2)`; `KnotSpace|bit42` 4.1 s later with `[enemy]
  our Sam down (KnotSpace ...): told the partner`; a 13 s cutscene (`Cutscene|KnotSpace|bit42`; the guest `host cutscene
  kind 1: guest held`, released after it); the Seam (`KnotSpace`; `pad none 5000 ly=32767` moved him 0.00 m); 1.1 s after a
  `pad A`: `KnotSpace|Loading|SystemPause`, `Setup`, `bit41` (Resume Game), then `[scene] down #1 over after 53.8 s: this
  game's Sam is back 3024 m from where he went down (moved; now (-1447.9, 403.5, 336.8)); ... this game loaded meanwhile`:
  his last save's place on the highway, with no `[coop] host:` line (no 0x14362D750 call). The guest: `mirror refused
  id=02029..0202C: hidden or asleep on the host` 0.02 s before `[enemy] host Sam down (KnotSpace: ...; its beacon): holding 0
  mirrors`, `host Knot Space: banner only`, `host Sam back: resuming 0 (... down 50.7 s)`, `[scene] down over: the host is
  back after 49.8 s, 3023 m from where he went down (...; 3028 m from her); seen: Knot Space (bit 9); no load here`; nothing
  else (she stayed at the camp). Then `enemy_own 0 2` failed: `no candidate` (the host 3 km away). Host saves unchanged,
  game server: 0 write requests, Steam stats guard on (all three runs).
* **`20261204-033942` FAIL** (line 67): no death cutscene within 60 s of his Knot Space without input (the first
  measurement's came during its forward sticks); the hold held 6 mirrors (bit 42).
* **`20261204-034301` FAIL** (line 81): everything up to the regroup placement; her `regroup #1 check: she is 0.0 m` came
  before its `waitnew` window opened (now `waitlog`).
* **`20261204-034632` FAIL** (0 required steps failed; two optional steps, `guest Fragile back` and her mirror after her
  reload, watched a window that opened after their lines: both lines are in the logs). The same path as the pass.
* **`20261204-035230-two-games-enemy-camp-host-death` PASS** (97 steps, 198 s; protected): no checkpoint before or after
  the save. A: kill at 59.8 s, her hold `holding 6 mirrors, hiding 0 (4 far ...)` at the death (4.1 s before his Knot
  Space; the 4 far ones released `host hidden` on the Knot Space tick, the 6 near held 53.2 s, `host Sam back: resuming 6`);
  his death's cutscene after 3 sticks (10.4 s), her `host cutscene kind 1 (guid 0000...): banner only (the host is down in
  the open world)` at 81.1 s and again for his wake-up's at 104.6 s, no `guest held`; 4 pad A to his `down #1 over after
  52.2 s ... 3024 m ... (moved; now (-1447.9, 403.5, 336.8))`; her `down over: the host is back after 48.1 s, 3024 m ...
  no load here; the regroup offer opens (his repatriation)`, offer #1 'The host died and was repatriated 3.0 km away: hold
  F or the pad's X to join them (60 s)'; `scene 10` x4, accepted after 12.5 s (the earlier presses were dropped while his
  wake-up cutscene ran), placed 3028 m, check 0.0 m; back at the camp, mirrors on again. B: `camp cp 04004 -> guest
  (forced: n=10 of 10`, her `owned here: n=10`, her kill: the host's `guest Fragile down (...): holding 6 followers, hiding
  3`, her ask #1 at 6 s, his newest save (load #2, manualsave1) offered, received, loaded from the Seam (in the world after
  7.3 s), verified, teleported; her `sync on (guest)` 5.0 s after the load, mirrors on; the host's `sync off: fingerprints
  not ready` at her reload gave every guest-owned MULE back to him (`OWN ... back here (epoch 3; mirroring off`), `guest
  Fragile back: resuming 0`, `sync on (host)` 12.5 s later. Host saves unchanged, 0 game-server writes, Steam stats guard
  on (both); screenshots 01..06.
* Not covered: a Retry with a checkpoint, the host's reload after one, a death in a real fight (dev_kill, idle MULEs), a
  host death inside a linear section.

## Round 38 G34: the host's Retry (`two-games-host-retry`; [coop-session.md](coop-session.md) "The host's death and Retry")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-host-retry -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: host-save story-follow`; both on `road-holo`: the
  MULE camp refuses every save).
* Steps: `coop_session 7 2` (no checkpoint: the game ignores it, the detection and her path run): the host's `repatriation
  (load #n): your Retry` and `TEST: the Retry without a checkpoint is ignored`; her `repatriation: the host's Retry (save #n,
  <slot>, approx) is loaded`, `repatriation (the host's Retry): teleport to the host, back in the world,` (or the 60 s
  `late`), the host's `story follow: repatriation (load #n): back in the world after your Retry`; `@guest nolog` the generic
  `teleport to the host (debug action`; his `story_save 1`, `story follow offer (manualsaveN, repatriation)`, her `story
  follow verified`, her story-follow teleport; log_positions after each teleport (gate: within 20 m).
* Not run yet (round 38: the run budget went to the death run above).

## Round 39 G40: the host's orders on the guest's screen (`two-games-host-orders`; [coop-session.md](coop-session.md) "The host's orders relayed to the guest")

* **Reverted at the user's request (2026-12-04): native UI only; the orders panel is gone, ORD1 stays for logs and follow.**
  The scenario no longer waits for `panel shown` (it now refuses any `[orders] guest: panel` line) and, since G42, follows
  the host's save after the order start; see "Round 39 G40 revert" below. The runs in this section are history.
* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-host-orders -SeedSaves story-pack
  -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: orders story`; new area `orders` in
  tools/testenv/test-areas.txt).
* Config key `order_relay` (session.ini, default 1, both games; needs `cutscene_sync=1`; allowed in scenario `ini` /
  `config` lines; round 40 adds `order_track_mirror`, default 1, the same way). Logs: `[config] order_relay=N
  order_track_mirror=N`; `[orders] host's orders relay on: ... (role host|guest, order_relay=1, order_track_mirror=1)` or
  `... off: cutscene_sync=0` / `... off`. The story tools' line gains `order names on|OFF` (32 checks: 27 + 5 for the names).
* Steps: `start story 13 control 200` (the host loads story point 13; the guest gets it). The guest's `[orders] host: Order 5
  (main, id 60), Order 6 (sub, id 65)` must be in her log within 3 s of `[coop] guest: in the world after`; the host's `the
  guest takes ORD1`, his byte checks (`the order pieces Sam carries are read`), `sent ORD1 #n`; her `host's pieces:`,
  `panel shown`, `order names on`; screenshots `01-*-point13`. Then the host alone: `story_order 0 39` until `start gate
  free`, `story_order 1 39`, `order 39 started`; his `host's own: ...Order 39 (main, id 320)` and her new line `[orders] host:
  ...Order 39 (main, id 320)` within 10 s; screenshots `02-*-order39`. `nolog`: `a bad ORD1`, `ORD1 not sent`, `[orders]
  byte check FAILED`, `[story] byte check FAILED` (both games).
* `20261204-042915-two-games-host-orders` FAIL (the first build): only the scenario's regex for the `relay on` line; the rest
  of the log showed the list in the mission list's order ("Order 6 (sub), Order 5 (main)"): the list is now sorted (main
  first, then the Order No.).
* `20261204-043103-two-games-host-orders` PASS (41 steps): the panel was drawn while her title still had a player entity (before
  `in the world`); it now waits for the session's world-ready test, and the panel's rows wrapped over each other (fixed).
* **`20261204-043243-two-games-host-orders` PASS** (41 steps, 58 s), the final build. Host: `sent ORD1 #1 (80 bytes): Order 5
  (main, id 60), Order 6 (sub, id 65); 6 piece(s)` (six 0x516B8D6D for id 60, the rare metals); guest (her clock): the list at
  12.52 s (at the title, before the load), `in the world after` at 24.19, the names and `panel shown (3 rows)` at 24.38
  ("Rare Metal Delivery: Distribution Center West of Capital Knot City", "Construction: Postbox"); `order 39 started` on the
  host, ORD1 #17 0.25 s later, her line with Order 39 and its name "Escape the Battlefield" (`02-guest-order39.png`: four
  rows, Order 5 "- carrying 6"). Host saves unchanged, game server: 0 write requests, Steam stats guard on (both).
* Not covered by a run: Sam's pieces changing (pick-up / drop / delivery), a completed or failed order, more than 6 orders, a
  peer without `kCapOrders`, `order_relay=0`.

## Round 39 G41: the guest lock (`two-games-guest-lock`; [coop-session.md](coop-session.md) "The guest lock")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-guest-lock -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`: the launcher writes `story_guest_lock=3` into the guest's
  file; `# covers: story-follow orders`).
* Steps: `start story 13 control 200`; the guest's `[config] ... story_guest_lock=3` and `[story] guest lock on
  (story_guest_lock=3: main and sub orders)`; her world and the host's ORD1 list (Order 5 main id 60, Order 6 sub id 65).
  A: `story_order 0 5` (attempt 4), `until ... order 5 complete: refused by the guest lock (id 60, attempt 4) => action
  story_order 2 5` (the lab complete, the stand-in for her terminal delivery: the same success call), the lock's refusal
  line, the relay line, the banner line, `02-guest-main-refused`, the 5 s check (`still in progress here, done crc ..
  unchanged`), a pad walk (`03-guest-walked`). B: the same for sub Order 6 (`04-guest-sub-refused`), then `story_order 0 5`
  (still attempt 4) and a pad walk back (`05-guest-walked-back`). `nolog`: `CHANGED`, `guest lock OFF`, `[story] byte check
  FAILED` (guest), `[story] guest lock on` (host).
* Supervisor change for it: an `until` whose command fails looks at the log once more (300 ms) before failing, so a refused
  command that itself writes the awaited line passes (the lab complete FAILS when the lock refuses it).
* `20261204-045533-two-games-guest-lock` FAIL at the `until` step: the refusal line was written, but the failed action ended the step.
* **`20261204-045759-two-games-guest-lock` PASS** (42 steps, 74 s). Guest: `guest lock on` at 9.7 s; Order 5: the refusal at 28.45 s, the relay
  line `the order pieces her Sam carries for it: 6: 0x516B8D6D (id 60) x6; her done crc 0xD841EB8A, 4 completed`, the
  banner `Deliveries count on the host's game; relay comes later` (shown in `02-guest-main-refused.png` at the top; Order 5
  still in her HUD), 5 s later `still in progress here, done crc 0xD841EB8A unchanged (4 completed)`; her pad walk moved her.
  Order 6: the same (pieces 0), banner in `04-guest-sub-refused.png` (Orders 5 and 6 both still in her HUD), crc unchanged.
  No hang. Host saves unchanged, game server: 0 write requests, Steam stats guard on (both).
* Not covered by a run: a real terminal walk (the delivery menu, her cargo after a refused delivery), story point 11, a main
  order accept by pad (the start refusal), `story_guest_lock=1|2`, the terminal note.

## Round 39 G42: the host's follow save after an order change (`two-games-follow-save`; [coop-session.md](coop-session.md) "Order changes and the host's follow save")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-follow-save -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`: the launcher writes `story_follow_quicksave=1` into the
  host's file; `# covers: story-follow orders host-save`). Config key `story_follow_quicksave` (allowed in scenario `ini` /
  `config` lines).
* Steps: `start story 13 control 200`; the host's `[config] ... story_follow_quicksave=1` and `story follow on: ...
  story_follow_quicksave=1: ...`; her world and ORD1 (Order 5, Order 6). The host alone: `story_order 0 39` until `start
  gate free`, `story_order 1 39`, `order 39 started`; then his `Order 39 (main, id 320) started (...): story follow armed(
  already)?; follow save: ...`; her `[orders] host: waiting for his save ... (banner shown)` and
  `02-guest-waiting-banner`; within 30 s her `story follow verified (...); orders in progress here: ...Order 39 (main, id
  320)`. Then the host's lines (already written): `follow save: asking the game for its own autosave (request 1, ...):
  pending (holder type 4, id 0x01D0D8B5)`, `your save autosave<n> has the new story`, `follow save: done after ...: ... (1
  request(s) of ours`, `story follow offer (autosave<n>)`, the ORD1 flag cleared on both sides, her teleport to the host;
  `story_follow 0` on both: `follow save idle (1 request(s), 0 refused`. `nolog`: a second request, `follow save OFF`,
  `given up`, `a new world`, her `MISMATCH` / `not verified` / `a bad ORD1`, `[save]` / `[story]` byte check FAILED,
  `[story]` FAULT.
* Saves: the game's own autosave goes to the run's redirected copy; the real saves' check stays `UNCHANGED` (no scenario
  allowance). The host's `[save] finished ok` lines show the saves his game made in the run.
* `20261204-052531-two-games-follow-save` FAIL (25 steps): the regex wanted `story follow armed;` but the line said `story
  follow armed already` (the game's own type-2 save at the order start had armed it a moment before). Everything else ran.
* `20261204-052752-two-games-follow-save` FAIL (39 steps, step 58 only): the status line reported the finished request as
  still "in the game's hands" (the rules did not clear it on done: fixed, unit test added); the scenario step was also
  moved to the status's own line (the action reply is 160 characters).
* **`20261204-053009-two-games-follow-save` PASS** (56 steps, 74 s). Host: order 39 started at 34.313 s; at 34.31 the game
  itself wrote quicksave0 (type 2; it armed the trigger at its start, `not the new story's`); `Order 39 (main, id 320)
  started (3 in progress now, episode 4, 4 completed): story follow armed already; follow save: ...`; `waiting: a save of
  the game's own runs`; `asking the game for its own autosave (request 1, 3.0 s after the order change): pending (holder
  type 4, id 0x01D0D8B5)` at 37.391; `[save] finished ok: #2 (... slot type 4 ...) autosave0` at 37.485; `follow save:
  done after 3.1 s: your save autosave0 has the new story (1 request(s) of ours, 0 refused by the game)`; `story follow
  offer (autosave0): load #2, world #1`. Guest: the waiting banner (`02-guest-waiting-banner.png`: "Waiting for the host
  to save: you follow their story then" at the top, the Host's orders panel with Order 39), then `story follow verified
  (episode 4, main 4, sub 0 done, done crc 0xD841EB8A); orders in progress here: Order 5 (main, id 60), Order 39 (main,
  id 320), Order 6 (sub, id 65)` about 18 s after the order start (supervisor clock: start seen at 38.28, verify at 56.19),
  the teleport to the host. The host's saves in the run: those two only (quicksave0 by the game's order start, autosave0
  by our request). Real saves UNCHANGED, game server: 0 write requests, Steam stats guard on (both).
* Not covered by a run: an order fail / cancel or completion edge (unit tests only), a refusal by the game's reasons
  (enemy territory, combat, the MULE camps), a blocked safe point (boss fight, ride, menu), `story_follow_quicksave=0`.
  `two-games-host-orders` (G40) now also arms the follow save after its order start (its guest reloads): re-run after the UI
  revert, `20261204-080256-two-games-host-orders` PASS (her follow verified with Order 39, the teleport; see "Round 39 G40
  revert").

## Round 39 G43: the story-follow cap never cuts into a menu and counts down first (`two-games-story-cap`; [coop-session.md](coop-session.md) "Story follow")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-story-cap -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, two-games-story-follow-gate's session: `ini host_save=1`, `ini dev_tools=1`, the guest
  `ini story_follow_wait_s=10`; `launcherini local-test` refuses `story_follow_wait_s`, it is not a test switch; `# covers:
  story-follow host-save`).
* Steps: her `[config] ... story_follow_wait_s=10` and the gate's start-up line `wait cap 10 s, then a 10 s countdown; ...
  combat reason on (the game's in-danger flags ...`; `story_follow 0`: `combat reason on (combat 0, BT catcher 0)`. She opens
  the cuff map (START; `log_status` until HandcuffDevice or PauseMenu); the host `story_follow 9` + `story_save 1`, the offer;
  her `story follow waits (HandcuffDevice|PauseMenu)`, then `past the 10 s wait cap, but a load never cuts into ...`
  (`02-guest-menu-past-cap`); 20 s more with no load and no countdown, `story_follow 0` still `WAITING ... (HandcuffDevice`
  (`03-guest-menu-still`). She closes the map (A for the notice's OK, START): `clear again`, `the 10 s wait cap is over: the
  host's save #L loads in 10 s (countdown banner`, 3.5 s later `04-guest-countdown-banner`, no load yet, then `loading the
  host's save #L after T s (the wait cap and its 10 s countdown; still clear)`, written, in the host's world, verified.
  `nolog`: a `(clear for 3 s)` load, `MISMATCH`, `[coop] byte check FAILED`, the host's `a new world`, `[story]` FAULT.
* **`20261204-054907-two-games-story-cap` PASS** (72 steps, 138 s). Guest: the offer at 53.5 s while the map was open
  (`game state: 0x20 [HandcuffDevice]`); `story follow waits (HandcuffDevice)` at 62.6; `past the 10 s wait cap, but a load
  never cuts into HandcuffDevice` at 72.6 (screenshot 02: the map with the banner "Syncing story with the host: once you
  are clear (HandcuffDevice)"); still WAITING at 93.1; `clear again` and `the 10 s wait cap is over ... loads in 10 s` at
  95.2; screenshot 04 the banner "Syncing story with the host in 6 s: their save loads then"; `loading the host's save #2
  after 42.6 s (the wait cap and its 10 s countdown; still clear)` at 105.2 (10.0 s after the countdown started); in the
  host's world at 111.1, verified at 112.1, teleported to the host. Host saves UNCHANGED, game server: 0 write requests,
  Steam stats guard on (both).
* `20261204-054820-two-games-story-cap` REFUSED by the supervisor before the games started (the scenario used
  `launcherini local-test` with `story_follow_wait_s`; changed to plain `ini` lines).
* Not covered by a run: riding, driving, a terminal, the private room, a boss fight or the result screen at the cap (unit
  tests per bit: st_save_xfer_tests), the combat / BT catcher reason in a real fight, the down load's hard set.

## Round 39 G44: the world progress arms a low-priority story follow (`two-games-world-progress`; [coop-session.md](coop-session.md) "World progress")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-world-progress -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`; `story_progress_gap_s` is the default 120; `# covers: story
  story-follow orders host-save`).
* Steps:
  * The config line ends with `story_progress_gap_s=120`. The story tools line says `world progress on, level raise on`.
  * The host's first read: `[coop] host: world progress (world #1): ...; a change of it alone arms a low-priority story
    follow (min gap 120 s)`. The guest's `[orders] host's world progress: crc ...` (ORD1 flag 16).
  * `story 4` on both games. The host's `story_follow 0`: `world progress ...; no low-priority follow`.
  * The host's `story 5 0`: `level raise: place N ...: level L -> L+1`, `world progress <before> -> <after>`, then
    `[coop] host: world progress changed (... -> ...) with done crc unchanged (...): low-priority story follow armed (min
    gap 120 s; none is forced)`. The guest gets the new crc (`waitnew`). `story_follow 0`: `a low-priority follow ARMED`.
  * The host's `story_save 4`: `your save autosave<n> has the new story (...): it is offered to the partner (low priority:
    ...)` and `story follow offer (autosave<n>, world progress, low priority)`.
  * The guest's `story follow verified` and `story follow: world progress matches the host's (...)`, the teleport, then
    `story 4` on both games again.
  * `nolog`:
    * any follow-save request, and either side's "waits for your save" / "waiting for his save" line (low priority asks
      for no save and shows no banner)
    * the host's `story changed` (nothing else may arm) and `a new world`
    * the guest's `MISMATCH`, `not verified` and `world progress differs`
    * a bad ORD1, `[save]` / `[story]` byte check FAILED, and a `[story]` FAULT
* **`20261204-061841-two-games-world-progress` PASS** (65 steps, 81 s).
  * Host: first read at 22.4 s: `stars 16 at 73 places (5 connected), points 686; Q-pid 44 units, 2 joined (2 UCA); crc
    0x653400AF`.
  * `story 5 0` at 35.2 raised place 1 (household id 446232431) from level 2 to 3, points 197 -> 325. The crc went to
    0xE0870F4C; done crc stayed 0xD841EB8A.
  * The low-priority arm came at 35.5. `story_save 4` at 41.3 wrote autosave0, which was offered as `world progress, low
    priority` (load #2) at 41.4.
  * Guest: the new crc in ORD1 at 28.7 (her clock). She loaded the save at 42.5, verified at 49.1 with `world progress
    matches the host's (stars 17 ... crc 0xE0870F4C)`, then teleported.
  * The 73 `[story] place` lines of the last `story 4` are identical on the two games (place 1: level 3, points 325).
  * Host saves UNCHANGED, game server: 0 write kinds, Steam stats guard on (both), 0 cloud uploads.
* `20261204-061648-two-games-world-progress` FAIL at line 26: a bug of ours, fixed. The feature bits `kFProgress` /
  `kFRaise` were not in the initial feature set, so the line said `world progress OFF` with 45/45 checks ok.
* Not covered by a run:
  * a real standard-order delivery, a prepper joining or a network area connecting (a level raise was the only change)
  * the 120 s gap after an earlier story offer, and a story change joining a low arm (both unit tests only:
    st_save_xfer_tests `TestStoryLowRules`)
  * `story_progress_gap_s=0`.

## Round 39 G45: mission steps and the guest's hold (`two-games-mission-hold`; [coop-session.md](coop-session.md) "Mission steps and the guest's hold")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-mission-hold -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, story point 13; `# covers: story-follow`).
* Steps: both watch-on lines and the guest's `[config] mission_watch=1 mission_hold=1` (the scenario sets `@guest ini mission_hold=1`: off by default since the review); the host's `the guest takes NODE`, her
  `host's world #n announced` and `NODE feed is on`; 30 s later `mission 0` must say `settled 1, feed 1, 2 order(s) he leads`.
  Then a dev_cargo give / drop / pick-up, her teleport to Order 5's destination (DC West, `dev_goto -441.22 264.47 0`) and a
  pad walk, and (since run 3) the host's sandbox start of Order 39. The node, REFUSED and banner waits are optional (`?`)
  until a step is seen; `nolog` for `watch OFF` (both) and a host REFUSED.
* Runs (all three end FAIL only on the optional steps, 0 required steps failed; host saves unchanged, 0 game-server writes,
  Steam stats guard on, saves restored):
  * `20261204-070104-two-games-mission-hold`: hook on both games, feed on, settled. 0 handler runs on either game (her
    arrival at DC West included).
  * `20261204-070715-two-games-mission-hold`: adds the service line (DSMissionGraphService, 18 of 32 map slots, both globals
    the same object) and the dev_cargo give / drop / pick-up: still 0 runs.
  * `20261204-071319-two-games-mission-hold` (59 steps, 194 s): adds the host's Order 39 start (`order 39 started: attempt 4`);
    the guest followed into world #2 with Order 39 in progress. Still 0 handler runs on both games.
* So the message-driven handler run is not where these steps happen; no node line and no refusal have been seen. Not covered:
  a step that does go through it (a graph message), the refusal, the banner, a cutscene start line.

## Round 39 G46: order timers (`two-games-host-orders`, `order-timers-probe`; [coop-session.md](coop-session.md) "Order timers")

Her game's own copy of the host's order timer follows his (`timer_sync=1`) and her end waits for his (`timer_hold=1`).

* Probe: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios order-timers-probe -SeedSaves story-pack -Id g46-probe`
  (solo; `timers 0` at points 11, 12 after the sandbox `story_order 1 4`, and 13). **`20261204-103147-order-timers-probe`
  PASS**: no listed timed order has a RUNNING timer at a reachable point. Point 11 (Order 2, id 20): no mission timer.
  Point 12 after Order 4's start (id 50): #2 20 s and #3 2 s, both in stand-by. Point 13: Order 5 (id 60) #1 3 s and #2 60 s
  in stand-by. All with DisplayMethodType 0 (no HUD countdown). So the two-game proof starts Order 5's 60 s timer with the
  hidden-run op `timers 3 60 2` (the timer's own Start).
* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-host-orders -SeedSaves story-pack
  -GuestSeed profile-only -Id g46-timers` (the launcher's Local test files). The G46 steps follow the round 40 steps: the host
  starts his timer, ORD1 carries it, the guest starts hers about 3 s later, her sync sets hers to his and logs the match;
  `timers 0` on both games reads each one's own timer from its own game (with the wall-clock end); the test op puts hers 34 s
  off and the sync sets it back; then with her sync off (`timers 4 0`) her copy is put 5 s from its end and must be HELD
  until his time is up.
* `20261204-103723-two-games-host-orders` FAIL (scenario: a `waitnew` placed two steps after its action; `waitnew` reads only
  the lines since the previous step started). `20261204-103945-two-games-host-orders` FAIL (the test op `timers 1` took the
  first started timer, #1 3 s, not the running #2: FindOwn now prefers a running timer).
* `20261204-104151-two-games-host-orders` PASS (the same steps; before a log-text fix of the "sync off" line).
* **`20261204-104533-two-games-host-orders` PASS** (124 steps, 158 s; final build). Her copy started 3.4 s after his: `her
  timer id 60 #2 set to the host's: 59.80 s left -> 56.36 s left of 60 s (diff -3.44 s; its SetCurTime; set #1, ORD1 186 ms
  old)`, then `match: hers 55.36 s left (running), his 55.36 s left (running), diff +0.00 s (within 1 s)`. Her `timers 0`, read
  from her game's timer manager: `compare id 60 #2: hers 54.72 s left (running), his 54.72 s left (running), diff +0.00 s
  (within 1 s): match`. Cross-check from each game's own `timers 0` line: his timer ends 16:47:49.169 UTC, hers 16:47:49.202
  UTC (33 ms apart). Put to 20 s left by the test op: `set #2 ... diff +34.16 s`, then a match at +0.01 s. Sync off, hers 5 s
  from its end: `reached its end: HELD #1 (timer_hold=1; Order 5 is the host's, his copy running, 44.0 s left)`, released
  `his copy ended` at his end (his ORD1: id 60 #2 ended). `06-guest-timer60-held.png`: her info log reads "<host> runs Order
  5's timer: yours waits for theirs" (no banner, no panel). No HUD countdown in `05-*-timer60` (the timer's display type is
  none). No `NOT set` and no `order timers OFF` line. Host real saves unchanged, 0 game-server writes, Steam stats guard on
  (both).
* Not run: a real timed order (none reachable: the G26 timed seed is still to capture), a HUD countdown, her graph after a
  held end in a real order, a host fail by his own timer (the follow on a fail is G42's, unit tests), the count timers' values
  (logged only), two PCs.

## Round 39 G40 revert: native UI only (`two-games-host-orders`; [coop-session.md](coop-session.md) "The host's orders relayed to the guest")

The user's rule (2026-12-04): native game UI wherever possible, no custom UI but the partner's name tag, and the tag shows
the name only. Reverted: the G36 partner status (the tag's bar and line, the banner, the STN1 vitals block) and the G40
"Host's orders" panel (with the G46 timer rows in it). ORD1 stays for the `[orders]` logs, the follow-wait flag, the world
progress and the order list.

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-host-orders -SeedSaves story-pack
  -GuestSeed profile-only -Id ui-revert`. The scenario no longer waits for `panel shown`; it refuses `[orders] guest: panel`
  and `[overlay] the host's orders panel`, and since G42 waits after the Order 39 start for the guest's follow of the host's
  save (`story follow verified ... Order 39 (main, id 320)`, `teleport to the host`) before the `02-*` screenshots.
* **`20261204-080256-two-games-host-orders` PASS** (45 steps, 170 s). Her `[orders] host: Order 5 (main, id 60), Order 6
  (sub, id 65)` at 16.3 s (before she was in the world at 24.2 s), the names in her log at 24.4 s; the host's ORD1 #5 (88
  bytes, 6 pieces); his `order 39 started: attempt 4` and her `[orders] host: ... Order 39 (main, id 320) ...` with its name
  "Escape the Battlefield"; she followed his save (`story follow verified (episode 4 ...)` 17.3 s after) and was teleported
  to him. `01-guest-point13.png` and `02-guest-order39.png`: the "Host" tag alone above his head (no bar, no status line) and
  no panel; in `02-guest-order39.png` the game's own order HUD reads "[Order No. 39] Escape the Battlefield" after the
  follow. No `panel` / `vitals` / `partner status` line in either log. Host real saves unchanged, 0 game-server writes, Steam
  stats guard on (both).

## Round 40: the native info log (`native-infolog-solo`; [coop-session.md](coop-session.md) "Native UI")

The mod's notices through the game's own info log (the user's native-UI-only rule). Solo, sandboxed, dev tools on.

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios native-infolog-solo -SeedSaves complete-100 -Id
  round40-infolog`. Steps: the 9 byte checks; the status; a test line posted at once (optionally `held` by the Continue's
  episode title, then posted or dropped after 15 s); a test line `#1`, the localized 'Order undertaken: "{0}."' with
  "Stranded Together test order", screenshots `01-infolog` / `02-infolog-later`; the status's entry flags; the same line
  `#7` twice (the second dropped), `03-infolog-dedup`; the status `posted 3|4, duplicates 1`; no `notices OFF` / `refused`.
* `20261204-082856-native-infolog-solo` (steps pass, **the lines not on screen**): every post reached the ring (count 2 ->
  3 -> 4 -> 5, the text read back), but the screenshots showed none: the posts came while the Continue's episode title held
  the info log (the HUD's suppression `0x2`, reason 1; the `{0}` item's show mask `0x8001` excludes it). Found the hold;
  added the suppression and the entry flags to the status and the `held` queue logic.
* `20261204-083347-native-infolog-solo` PASS (a 15 s wait before the posts, before the hold logic): the game's own entries
  went from flags `0x1` (held) to `0x3` / `0x7` once the suppression cleared; ring 2 -> 3 -> 4 -> 5; entries `#3` / `#4` flags
  `0x3` (handed to the HUD); `#7` posted once, its repeat dropped. Screenshots `01`, `03`: "Stranded Together: native info
  log test #1", 'Order undertaken: "Stranded Together test order."' and "test #7" once, in the game's info log.
* **`20261204-083614-native-infolog-solo` PASS** (final code, 31 steps, the 2 optional ones ok too): `#2` posted at 18.5 s
  under the hold logged `held: the HUD's suppression 0x2 (reason 1) hides item 0x3F549218 (show mask 0x8001)`, was posted
  at 27.6 s once the hold ended (ring 2 -> 3); then `#1` 3 -> 4, the order line 4 -> 5, `#7` 5 -> 6 and its repeat dropped;
  status: 572-item table, 6/6 items found, posted 4, duplicates 1, stale 0, refused 0, faults 0, our entries flags `0x3`.
  `03-infolog-dedup.png` (looked at): the three lines `#1`, the order line and `#7` once, with the game's info icon, at the
  left of the screen. Saves unchanged.
* Not covered: a post during a cutscene, the private room or Game Over (the optional part of the task: not run), the 15 s
  stale drop, the burst wait, `native_notices=0`. The two-games runs with co-op events: the next section.

## Round 40: co-op notices as info-log lines ([coop-session.md](coop-session.md) "Notices as info-log lines")

The co-op banners as one-shot events in the game's info log; no banner box (`overlay_banners=0`, the default). Two runs,
both PASS; every screenshot named below was looked at.

* `two-games-guest-lock` (story-pack, profile-only) gained: `[notice] session started: "Deliveries count on .*'s game; relay
  comes later" (queued for the info log)` and its `[nativeui] post: text 0x3F549218 "...": ring count`; nologs `[nativeui]
  notices OFF` and `[config] native_notices=1 overlay_banners=1`.
  **`20261204-090934-two-games-guest-lock` PASS** (46 steps): the guest's line was queued at 28.9 s, held by the HUD's
  suppression `0x2` and posted at 34.2 s (ring 1 -> 2). The sub order's refusal 13 s later had the same text: `again within
  30 s: not posted again` (the event rule). `02-guest-main-refused.png`: the line typing in under the game's "Connected to
  chiral network." at the left; `03-guest-walked.png`: "Deliveries count on the host's game; relay comes later" in full; no
  box at the top in either. The host's own lines: "Your partner is joining: sending your save", "Your partner is in your
  world" (posted).
* `two-games-host-down-banner` (complete-100, profile-only) gained the `[notice] scene started` / `[nativeui] post` pair for
  "<host> is in Knot Space" (before `01`) and "<host>'s game is over" (before the new `03a`), and the nolog.
  **`20261204-091121-two-games-host-down-banner` PASS** (51 steps): Knot Space posted at 45.1 s (ring 3 -> 4), Game Over at
  85.9 s (4 -> 5), one line each. `01-guest-banner-knot-space.png`: "The host is in Knot Sp_" typing in at the left;
  `03-guest-banner-game-over.png`: "The host's game is over" in full at the left; no box at the top in either. `03a` was taken
  110 ms after the post, before the line appeared (a `wait 2500` was added before it afterwards; not rerun).
* Not covered: the end lines (cutscene over, link back), the late-join hold accept, the ride prompt line, the boss health
  steps, the BT lines, `overlay_banners=1`, `startup_hint=1` outside the Local test.

## Round 40: orders in her native order list (`two-games-host-orders`; [coop-session.md](coop-session.md) "The host's orders in her native order list")

The host's show / hide of an order reaches her copy through the game's own setter, and her game posts its own localized
order notices; nothing drawn by the mod. Two runs, both PASS; every screenshot named below was looked at.

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-host-orders -SeedSaves story-pack
  -GuestSeed profile-only -Id <id>`. Added to the round 39 steps: her `order notices on: the host's orders already running
  are not posted (Order 5 (main, id 60), Order 6 (sub, id 65))`, `notice Order undertaken: ".+" (the host's Order 39, id
  320) (queued for the info log)` and its `[nativeui] post: order undertaken 0x2E4BD2BB`, then `02a` / `02b-guest-undertaken`
  (2.5 s apart: the info log types its lines out one after another); after the follow both games' `order list show / hide:
  n/n byte checks ok`, `order_track 0` (the status) on both, the host's `order_track 1 65 1` (`track test: id 65: hidden 0 ->
  1`, his `host's own: ...Order 6 (sub, id 65, hidden)`), her `track: Order 6 host hidden=1 guest hidden=0 -> set (id 65);
  now hidden=1` and the 2 s recount, `03-*-order6-hidden`; then `order_track 1 65 0` and the same back, `04-*-order6-shown`.
  `nolog`: `the hidden setter faulted`, `track: ...FAILED`, `track: ...given up` (the guest).
* **`20261204-093939-two-games-host-orders` PASS** (73 steps, 156 s). Byte checks 5/5 (the show / hide sites) and 4/4 (the
  marker count). Her baseline Orders 5 and 6; Order 39's notice queued at 30.0 s, `held` by the HUD's suppression `0x2`, posted
  at 34.2 s (ring 1 -> 2, read back `Order undertaken: "Escape the Battlefield."`). Her mirror: Order 6 (sub, kind 1) set
  hidden within a second of the host's (flags `0x0000014C` -> `0x0008014C`), shown again the same way. `03-guest-order6-hidden`
  / `03-host-order6-hidden`: Order 6's diamond destination marker ("1 m", the postbox beside them) is gone on both screens;
  `04-*-order6-shown`: it is back on both. `02a-guest-undertaken` (0.6 s after the post) showed only the game's own
  "Connected to chiral netw_" still typing: the notice was not yet on screen (hence the waits).
* **`20261204-094441-two-games-host-orders` PASS** (76 steps, 86 s), the same build with the waits. Posted at 35.6 s;
  `02a-guest-undertaken.png` (3.1 s after) and `02b` (5.9 s after): the info log at the left reads "Connected to chiral
  network.", **"Order undertaken: "Escape the Battlefield.""**, then the co-op lines "Waiting for the host to save: you follow
  their story then", "The host loaded another save: you follow them" (02b: "Syncing story with the host: ..."). The hide /
  show again followed within a second each way, and `03-*` / `04-*` again show the diamond marker gone / back on both games.
  Both runs: host real saves unchanged, 0 game-server writes, 0 cloud uploads, Steam stats guard on (both).
* The destination marker count the log gives (the user-marker pool, marker manager `+0x5EF8`, type 9) was 0 before and
  after every set on both games: mission destinations are not in that pool (the mission marker builder 0x1433C4230 writes its
  own array), so the count proves nothing; the screenshots are the marker proof.
* Order 39 (main, kind 0) is `not in progress here` on her side until the follow; a main order is never hidden by the mirror
  (the cuff cannot hide one either).
* Not covered by a run: 'Order completed' (ORD1's done block; unit tests only), the bit across her save and reload, a
  reconnect (the dedupe; unit tests only), `order_track_mirror=0`.
* **Round 40 review** (the mirror and the order notices gated on a host_save=1 guest; the info log's manager lock checked
  before each post and released after a fault): **`20261204-100654-two-games-host-orders` PASS** (76 steps, 147 s; the
  launcher's local-test ini, host_save=1): her `[orders] guest (host_save=1): her order list follows his show / hide: on; his
  order changes in her info log: on`, the baseline, `notice Order undertaken: "Escape the Battlefield"` and its `[nativeui]
  post` (ring 1 -> 2), `track: Order 6 host hidden=1 guest hidden=0 -> set (id 65); now hidden=1` and back to 0; no
  `faulted` / `FAILED`, no `[nativeui] busy` line (the lock was free at every post). Screenshots not re-inspected (the log
  is the proof here). The host_save=0 gate: **`20261204-100840-two-games-features-off` PASS** (29 steps, 67 s; the guest's
  host_save=0): her `[orders] guest (host_save=0): her order list follows his show / hide: off (host_save=0: she plays her
  own save); his order changes in her info log: off (...)` and the Check's `the setter on (the mirror is off: host_save=0)`;
  no `track: ... -> set` and no `notice Order` line (that scenario hides no order, so this proves the gate's wiring; the
  rule itself is `st_order_rules_tests` `TestGuestOrderGate`). The fault path of the lock release is not run (no fault).
  The Install line's guest wording was shortened after these runs (log text only, rebuilt, unit tests pass).

## Round 39 G48: the host's subtitles in the guest's own subtitles (`two-games-sub-relay`, `sub-relay-probe`; [coop-session.md](coop-session.md) "The host's subtitles on the guest")

His cutscene's lines reach her over SUB1 and her game's own subtitle request draws them; nothing drawn by the mod. Every
screenshot named below was looked at.

* Probe: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios sub-relay-probe -SeedSaves story-pack -Id <id>`
  (solo). **`20261204-110259-sub-relay-probe` PASS**: story point 13, P-Cut's cs02_s00850 started with the sandbox
  `story_cut` ops; its 4 lines went through the request `0x14361A6C0` (game times 51.8, 53.3, 55.8 and 61.5 s after the play
  fact at 39.3 s; the cutscene ended at 69.2 s), the speaker a LocalizedTextResource too.
* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-sub-relay -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>`. The Local test's switches as plain ini lines (host_save=1, dev_tools=1, voice_sync=1,
  world_sync=1) because the guest needs `cut_follow=0` (launcherini takes only test switches): her game does not follow his
  cutscene, as for one it does not know, so she is held. Steps: both games' `[config] sub_relay=1`, `[sub] native subtitle
  path: 9 byte checks ok`, the host's removal hook, `subtitle relay on (host|guest)`; her test line `sub_relay 1 8` and
  `00-guest-test-line`; the host's `story_cut 5 16`, `4 16`, `1 16`; her `host cutscene kind N ...: guest held`; his `[sub]
  tx line N (cutscene`; her `[sub] rx n: line N (host: cutscene ...) -> shown in her game's own subtitles` twice (`waitnew`
  for the second), `01-*` and `02-*` right after each; her `line N removed (the host's removal)`; `nolog` for `[sub].*FAULTED`
  (both), `bad SUB1`, a failed test-line removal, `tx line N NOT sent`, `[story].*FAULT`.
* **`20261204-113438-two-games-sub-relay` PASS** (63 steps, 122 s). `00-guest-test-line`: "Stranded Together: subtitle test
  #1" in her game's subtitle place (bottom centre), removed 8 s later. The host sent 4 lines and 4 removals; she received,
  showed and removed all 4 in order (slots 1..4, 1 line up at a time, held 1, her cutscene 0, not shown 0, faults 0):
  "Something wrong, Sam?", "I dunno... kid doesn't look so hot.", "Nothing to worry about. / Its functions ...", "I can
  perform the necessary maintenance ...". `01-guest-line-1`: "Something wrong, Sam?" at the bottom of her screen, her Sam in
  the distribution center (she never saw his cutscene). Her `host cutscene over (30.0 s): guest released`. Host real saves
  unchanged, 0 game-server writes, Steam stats guard on (both).
* Not covered by a run: a radio call (SUB1's radio context: unit tests only), telops, a host in another language, a line
  he never removes (the 15 s expiry: unit tests only), a link drop with a line up, a guest without the path (no kCapSub).

## Round 39 G47: the guest's diff around a followed cutscene (`two-games-cutscene-follow-mission`; [coop-session.md](coop-session.md) "After a followed cutscene")

What her own copy of the mission graph does around a cutscene she follows (cut_follow): her story, Sam's baggage and her
chiral crystals before the scene, at its end and 30 s after, and the wide guest lock for 30 s after its end.

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-follow-mission -SeedSaves story-pack
  -GuestSeed profile-only -Id <id>` (launcherini local-test, so the guest's `story_guest_lock=3`). The round 33 steps (the
  host's `story_cut 1 16 1` sets cs02_s00850's play fact as a mission does; the guest starts the same network; linked; the
  host's skip ends both), plus: her `[config] cut_diff=1 cut_diff_lock_s=30`, `guest lock on (story_guest_lock=3`, `cut diff
  on (... crystals read)`; `cut diff: before the followed cutscene (host cut #N, cs02_s00850; #1 here): Episode 2, ... Order 6
  (sub, id 65) ...; Sam holds ...; chiral crystals ...`; `cut diff: the followed cutscene is over (...): at its end: ...; the
  wide lock: every order's start and success refused for 30 s`; in the window her lab completion `story_order 2 6` (the G41
  stand-in for a delivery) refused, its lock line naming the wide lock too; `cut diff: 30 s after the followed cutscene (...):
  unchanged (progress and done crc unchanged` or `MOVED (not her story: progress and done crc unchanged`; `the wide lock is
  over (...; its time is up): K order call(s) refused in it`; `nolog` for `cut diff: .*MOVED \(her story\)`, the crystals'
  byte check, `order 6 complete requested`, `guest lock OFF`.
* **`20261204-115808-two-games-cutscene-follow-mission` PASS** (94 steps, 226 s): before `Episode 2, done crc 0xD841EB8A (4
  completed), in progress: Order 6 (sub, id 65), Order 5 (main, id 60), 1 main started, 95 available, state crc 0x41CFDF14;
  Sam holds 11 (6 order pieces, crc 0x21531030); chiral crystals 0`; at its end (9.8 s) `unchanged`; the refusal 3 s into the
  window (`... (story_guest_lock=3); the wide lock after a followed cutscene too (27 s more)`, her done crc unchanged 5 s
  later); 30 s after: `unchanged`; `the wide lock is over (host cut #1; its time is up): 1 order call(s) refused in it, 0 of
  them by it alone`. 0 OTGC write requests while the scene ran; 0 game-server writes, host saves unchanged, Steam stats guard
  on (both).
* Not covered by a run: a refusal by the wide lock alone (`story_guest_lock` below 3 is not a launcherini test switch: unit
  tests only), a moved diff and the window's extension, a real mission's cutscene (the play fact is set by `story_cut`),
  crystals above 0.

## Round 39 G49: build orders and the guest's mirrors (`two-games-world-build-orders`; [world-sync.md](world-sync.md) "Build orders (G49)")

The host keeps 645 (his builds and the guest's GBUILDs post 'structure created' in his world); the guest creates every
mirror 'loaded' (+0x644) and drops her mirrors' 'level-up started' / 'level reached'.

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-world-build-orders -SeedSaves complete-100
  -GuestSeed profile-only -Id <id>` (launcherini local-test). Steps: world sync ON on both, the message post hook on both,
  her `mirrors are created 'loaded'` line, the snapshot; both at mknot-road; the host's `dev_build 6 1 10` (his 'structure
  created' line: `the build orders' event`; her mirror `anim 0 printer 0 mode loaded (the host's build)`); her `dev_build 15
  1 14` (held, GBUILD; the host's 'structure created' for the generator; her mirror `mode loaded (our build)`); 20 s later
  her postbox `level reached ... DROPPED`, his `level reached` posted, `world_sync 10 6 60` level 1 on both, `world_sync 3`
  (host `dropped 0`; guest `structure created 0`, `645 0`, dropped 2 or more); `nolog` for any 'structure created' or
  undropped level message in her world, FAULT, a byte check failure, OTGC WRITE, a mirror FAIL.
* **`20261204-122833-two-games-world-build-orders` PASS** (55 steps, 98 s): host `counters G49: created loaded 0, 645 2,
  off 0; game messages for them (watch on): structure created 2, level-up started 2, level reached 2, state 0, other 0;
  dropped 0`; guest `mirror hid 10166 -> gid 10166 (exact) type 6 (postbox) anim 0 printer 0 mode loaded (the host's
  build)`, `mirror hid 10167 ... type 15 (generator) ... mode loaded (our build)`, both `ok: ... state 2 level 0 offline 1
  server id empty`, her four level messages DROPPED, `counters G49: created loaded 2, 645 0, off 0; ... structure created
  0, level-up started 2, level reached 2, state 0, other 0; dropped 4`; `check: type 6 within 60 m: 1 ... level 1` on both;
  each gate `dropped register 2`, 0 game-server writes, host saves unchanged, Steam stats guard on (both). Screenshot
  `guest/automation/G1-guest-mirrors.png`: the postbox and the generator in her world.
* Earlier: `20261204-121905` PASS before the drop existed: it showed her loaded mirrors still posting 'level-up started'
  at creation and 'level reached' at the end of the build timer (the reason for the drop); `20261204-122635` FAIL on a
  scenario regex only (a LogLater line ends in ` (at ..., thread ...)`).
* Not covered by a run: a real "build X" order (no build-tutorial seed), `world_mirror_loaded=0`, the W1-W4 scenarios
  re-run with their regexes updated to `mode loaded`.

## Round 40 G50: her copy of the host's order cargo (`two-games-order-cargo`, `two-games-order-cargo-off`; [coop-session.md](coop-session.md) "Order cargo is the host's")

Story-pack point 11 (Order 2 "Morphine Delivery: Isolation Ward", id 20, in progress; the host's Sam carries its morphine,
NameCode 709475486 = `0x2A49BC9E`, and his Porter Boots), launcherini local-test (the launcher writes `strip_order_cargo=1`
into the guest's file):

    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-order-cargo -SeedSaves story-pack -GuestSeed profile-only -Id g50-strip
    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-order-cargo-off -SeedSaves story-pack -GuestSeed profile-only -Id g50-off

* `20261204-131359-two-games-order-cargo` **PASS** (47 steps, 79 s). Her pass 4 s after her world was ready: 2 held pieces,
  `#7 0x14F8583F attr 1` (the boots: personal, kept) and `#34 0x2A49BC9E attr 0 case 0 order 20 state 2` (order cargo ->
  stripped). 2.5 s later: "the order cargo gone 1/1, everything else kept 1/1 (ok)"; her census: 1 piece, 0 order cargo. Her
  Order 2: state 4 -> 4 at +3 s and +15 s, and 'story 0' still lists Order 2 (main, id 20) in progress. Her info log: "The host
  carries the order cargo" (held behind the HUD's suppression, then posted). The host's census still lists his morphine.
  Screenshot `02-guest-cargo-menu`: Carried on Back x0, Equipped: Porter Boots. 15/15 byte checks on both games. Host saves
  unchanged, 0 game-server writes, Steam stats guard ok.
* `20261204-131920-two-games-order-cargo-off` **PASS** (the control, `@guest ini strip_order_cargo=0`): the morphine logged
  "LEFT (the duplicate)", and her census 10 s later still lists it (2 pieces, 1 order cargo); no note. Same safety results.
* An earlier try of each (`20261204-131219-two-games-order-cargo`, `20261204-131535-two-games-order-cargo-off`) failed on the scenario only (two `waitnew` steps in a row for
  lines of one action); the mod's lines were the same.
* Not run: `two-games-order-cargo-bodybag` (no post-pickup seed for the body bag, Order 3 id 30, or a bomb).

## Round 40 G54: every carried piece with the game's own model (`two-games-cargo-exact`; [real-partner-body.md](real-partner-body.md) 39.10)

complete-100 (his Sam carries weapon cases S / M on the back and at the hip and the folding ladder), guest profile-only,
launcherini local-test (both `cargo_exact=1` by default):

    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cargo-exact -SeedSaves complete-100 -GuestSeed profile-only -Id g54-exact

Steps: both frames carry `kGearCargoExactCap` and the chooser check passes on both; `dev_cargo 5` (the catalogue by case and
volume, with each model); `dev_cargo 1 1` (Normal M) and `dev_cargo 1 7` (ToxicGas, case 18 volume 3); `gear 0` on the host
names the models sent; the guest's log names `model 30 ('PoisonGas')` and `model 2 ('NormalMiddle')`; her `gear 36 2` lists his
pieces `(own model) ... shown`, 0 on the fallback; stills A1-A3 (his back and side, pinned 2.6 m ahead of her); then 12 small
cases more (`dev_cargo 1 2 4`, `1 3 4`, `1 4 4`), `gear 0`'s slot lines (where the game put them), H1 (his own view) and
B1-B3 (hers).

* `20261204-135740-two-games-cargo-exact` **PASS** (77 steps, 118 s). Host: `7 piece(s) sent ...: back 5, arms 0, hips 2, hands 0: 15 weapon
  case S (wsm0), 15 weapon case S (wsm0), 16 weapon case M (wmd0), 2 NormalMiddle, 30 PoisonGas, 15 weapon case S (wsm0), 14
  folding ladder (flad)`. Guest: `the partner's 7 cargo piece(s), 7 as their own model, 0 on the cutscene fallback`, later 19
  of 19. Stills: the yellow PoisonGas cylinder across his backpack (A3 from the side, A1 / A2 its end cap from behind), and
  the stack of small cases above it in B1-B3, as on his own H1. Host saves unchanged, 0 game-server writes, Steam stats guard
  ok.
* Earlier tries: `20261204-135152` failed (the SmallDelicate example landed in the world 1262 m from Sam, not on him: taken
  off the list); `20261204-135441` failed only on two optional `gear 0` slot steps for the arms and hands (a failed optional
  step fails the run): all 12 more pieces went onto the back (19 on slot type 1), the arm slots hold equipment (case 4).
* Not proven: cargo on the arms or hands, and Delicate (case 13: no non-Personal list item) - unit-tested only
  (`st_cargo_rules_tests`).

## Round 40 G55: the cargo condition between two games (`two-games-cargo-cond`; [real-partner-body.md](real-partner-body.md) 39.11)

complete-100, guest profile-only, launcherini local-test (both `cargo_cond=1` by default):

    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cargo-cond -SeedSaves complete-100 -GuestSeed profile-only -Id g55-cond

Steps: both games check the two rate getters and announce `kGearCargoCondCap`; each logs the other's frames `carry the cargo
condition flag and carry its cargo's condition`; `dev_cargo 1 1` gives the host a Normal M case; `dev_cargo 7 60` wears it
to 60 % (its `+0x34` / `+0x30`, as a fall would); the host reads `1 worn`; the guest's log shows that piece's life falling and
her `gear 36 2` lists `life 60% coat 60%` on it; `dev_cargo 7 25` and the guest sees `60.0% -> 25.0%`.

* `20261204-142624-two-games-cargo-cond` **PASS** (40 steps, 74 s). Host: `cargo wear: piece #837 (Order 1 cargo (Normal M,
  15.0 kg)) to 60%: contents life 900.0 -> 540.0 of 900, coating 900.0 -> 540.0 of 900`. Guest, 0.6 s later: `partner cargo
  condition: piece #23 (NormalMiddle): life 100.0% -> 60.0%, coating 100.0% -> 60.0%`, then `life 60.0% -> 25.0%` 1.0 s after
  the second wear. His weapon cases and ladder: `life 100%`, coating unknown (no CaseDurability). Host saves unchanged, 0
  game-server writes, Steam stats guard ok.
* Earlier tries (scenario steps only, the build was the same): `20261204-142255` (a `waitnew` for the guest's 6-piece layout
  line that came before the step) and `20261204-142450` (a `waitnew` for the host's `1 worn` line, 30 ms after the action);
  in the second the guest already logged `life 100.0% -> 60.0%`.
* Not run: `bt_rain_cargo=0` (unit-tested), a real fall or timefall wearing the case (the dev op writes the same fields).

## Round 40 G51-G53: the story cargo (`two-games-cargo-story`; seeds: `two-games-cargo-body-bag`, `two-games-cargo-bomb`; [coop-session.md](coop-session.md) "The host's story cargo")

complete-100, guest profile-only, launcherini local-test:

    pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cargo-story -SeedSaves complete-100 -GuestSeed profile-only -Id g51-story

Steps: both games check the chooser and read the body bag model (`[gear] baggage models: the body bag
(DeadBodyBagModelResources[0], config +0x258): ok (1 model(s) ...)`); the catalogue's story cargo lines; living cargo
(`dev_cargo 8 3`) on the host, relayed carried, `gear 36 2` and stills A1 / A2; `dev_cargo 9` deletes it, relayed gone; a
bomb (`dev_cargo 8 2`), drawn as 22 BombBarrel, disposed (her 'disposed' line, C2); a body bag (`dev_cargo 8 1`), asked onto
Sam by id (`dev_cargo 3 1`), drawn as 31 DeadBodyBag, disposed (D1-D3). The bomb and body bag lines are optional.

* `20261204-145322-two-games-cargo-story` FAIL (24 steps; an earlier version of the scenario that gave the body bag first): the catalogue: 10
  body bags -> 31 'DeadBodyBag', 2 bombs (case 1 vol 3 contents 3, 80 kg) -> 22 'BombBarrel', 7 living cargo -> 3
  'NormalLarge', 0 NameCode overrides. The given body bag (code 272622779, 55 kg) did not reach Sam: `1/1 new (baggage #1117:
  +0x21 1, 1262.0 m from Sam, holder 0)` (where the SmallDelicate example went in `20261204-135152`), with a 0.3 s
  `Loading|SystemPause` flash and a partner-body respawn on the host. Saves unchanged, 0 game-server writes, stats guard ok.
* `20261204-145740-two-games-cargo-story` FAIL (49 steps, 104 s; first failure line 70, the second `dev_cargo 9`). Host: `living cargo 1 of 7
  (code 11886701, 28.0 kg)` on Sam (`+0x21 2, 1.2 m from Sam`); `[orders] host's own story cargo: living cargo 11886701
  (#1117, order 0) carried`; `dev_cargo 9` -> `deleted with the game's DeleteBaggage` -> `1 story cargo piece(s) gone from
  the baggage array` -> `... gone`. Guest: `host's story cargo: living cargo 11886701 (#1117, order 0) carried`, then `...
  gone`; her `gear 36 2`: 6 of 6 own model. Bomb `911769584` (80 kg) on Sam; guest: `baggage model ... of the config's model
  22 ('BombBarrel')`, `partner hip prop 23 'BombBarrel': live, shown`, `host's story cargo: bomb 911769584 (#1117, order 0)
  carried`; still C1 (the barrel on his partner body). The second dispose was refused (`no piece given by dev_cargo is in
  the game any more`): the bomb took the deleted living cargo's slot #1117 and dev_cargo kept the old entry (fixed: a reused
  slot is the new piece; not re-run, the 2-run budget). Saves unchanged, 0 game-server writes, stats guard ok.
* Not run: `two-games-cargo-body-bag` (needs the `ep1-order03-pickup` seed, entry 05) and `two-games-cargo-bomb` (needs the
  `ep3-bomb` seed; `start story 16` is a placeholder): the after-load strip of a real body bag / bomb copy, the bag on the
  host by the story's own pickup, the nuke's timer in ORD1, the 'disposed' line from a real disposal.

## Round 41 G58: arrival points (`two-games-region-follow-ft`, `two-games-frange-follow`, `probe-region-places`; [coop-session.md](coop-session.md) "Section follow", "Arrival points")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-region-follow-ft -SeedSaves complete-100
  -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: section-follow host-save`). Fast travel is
  not used (G57's `dev_fasttravel` leaves the host black in a private room); `story_area` changes his area, as
  `two-games-region-follow` does. `scene 11` (hidden runs only) makes her follow wait while the host gets ready (no hold).
* Steps: A: `scene 11 120 1` on the guest; the host's `story_area 100` (it lands him at the region's default spawn, 0 6.5
  -17), `goto 1443.41 699.63 136.48` (Capital Knot City's arrival); `scene 11 0`: her follow `at the facility nearest the host:
  Capital Knot City`, `arrival: landed ... N s after her request` (under 30 s), `arrival: done (at the facility nearest the host)
  ... she is <20 m from the host`. Back to Central (she follows at his position). B: `scene 11 180`; the host's `story_area
  100`, the same goto, `dev_vehicle 2 0 10`, `vehicle_sync 8 1.8 2`, X until `[vdrive] host: our Sam drives truck`, RT held;
  `scene 11 0`: her follow `beside the host's vehicle`; he brakes; `arrival: landed beside the host's vehicle ... s after her
  request` (30 s), `arrival: done (beside the host's vehicle) ... she is <20 m`. No `section hold on`, no `guest held`.
* `20261204-164141-two-games-region-follow-ft` FAIL (43 steps, line 68): part A passed (Capital Knot City, 4.0 m from the
  host); part B's `waitlog` for the host's second `in area 100` matched the first one, so the goto ran mid-load (`no local
  player`). Fixed with `waitnew` and kind-named arrival lines.
* `20261204-164442-two-games-region-follow-ft` PASS (76 steps, 163 s): A: `(area 200 -> 100, at the facility nearest the host:
  Capital Knot City (2 m from the host's last position (1445.6, 699.8), the game's arrival))`, landed 8.6 s after her request,
  `done ... she is 3.9 m from the host; 0 snaps`, `arrival check ... 3.8 m ... he on foot`. B: `(area 200 -> 100, beside the
  host's vehicle: 3 m beside the host's vehicle at (1443.0, 700.4, 138.4))`, landed 8.3 s after her request, `done ... she is
  10.4 m from the host; 0 snaps`, `arrival check ... 10.4 m (10.3 m flat, dz -1.9; he rides)`. Saves unchanged, 0 game-server
  writes, stats guard ok. Not seen live: the snap's placements (to him, to the ground); the truck only moved ~10 m.
* `probe-region-places` (solo, complete-100, `# select: probe`): `dev_places` in Central, then `story_area 400` and `story_area
  100` with `dev_places` in each: the delivery points behind `storyrules::kFacilities`. `20261204-162244-probe-region-places`
  PASS (25 steps, 87 s).
* `two-games-frange-follow`: a seed only, not run (the host's `story_area 700`; she must log `not followed (Frange is not
  followed (frange_follow=0` and post "... is in Frange (the firing range): you stay here", never `section hold on`).

## Round 41 G57: fast travel (`two-games-fasttravel-follow`; [coop-session.md](coop-session.md) "Fast travel (round 41, M7 G57)")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-fasttravel-follow -SeedSaves complete-100
  -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: section-follow`).
* Config key `ft_follow` (session.ini, default 1; the launcher does not write it). Logs: `[config] ft_follow=N`; host `[scene]
  fast travel follow on: his fast travel over 500 m takes the guest to him; hers is never refused, a line in his info log
  (ft_follow=1)`, guest `[scene] fast travel follow on: the host's fast travel over 500 m takes her to him once his pose is
  fresh and he is on foot (90 s, then hold F or the pad's X); her own is never refused, the host's info log says so
  (ft_follow=1)`.
* New op `dev_fasttravel [id] [1]` (sandboxed saves only; docs/debug-actions.md "dev_fasttravel"). From the open world it is
  refused without the `1` (see the runs).
* Steps: both on the highway west of Mountain Knot City (area 200, 4 m apart); A: the host's `dev_fasttravel 0 1`, his `FAST
  start sent`, her `the host began a fast travel (FAST #1`, his `fast travel #1 over: ... moved ... FAST end sent`, her info-log
  line "<host> fast-travelled <d>: you are taken to them" (`[notice] scene started: ...`), her `follow #1: placed` within 20 s
  and `check: she is <10 m`; B: her own `dev_fasttravel 0 1`, never refused, his info-log line "<guest> fast-travelled <d> away".

* `20261204-155036-two-games-fasttravel-follow` FAIL (22 steps; line 36, the host's FAST end, 90 s): `dev_fasttravel 0` took
  point 592 'Terrorist Camp Northwest of Mountain Knot City', 1052 m away. Host: `[scene] fast travel #1: this game's Sam (his
  Sam) began a fast travel (gs bit 12) at (-1448.2, 403.1, 334.8): FAST start sent`; 30 ms later gs
  `PrivateRoom|FastTravel|Loading|SystemPause|DirectIntoPrivateRoom`, from 47 s `PrivateRoom|FastTravel|Setup|DirectIntoPrivateRoom`
  to the end (screen black, mean 0.0). Guest: `[scene] fast travel: the host began a fast travel (FAST #1, gs bit 12, from
  (-1448.2, 403.1, 334.8)): ...` 0.5 s after the step. Saves unchanged, 0 game-server writes, stats guard on.
* `20261204-160842-two-games-fasttravel-follow` FAIL (25 steps; line 41, the host's FAST end, 120 s): after the fix that takes
  only a point with a private room (`+0xC0`) and a base / shelter: point 216 'Evo-devo Biologist', 1172 m away. The same:
  FAST start sent and received (the guest's line within 0.1 s), then `PrivateRoom|FastTravel|Setup|DirectIntoPrivateRoom`
  (phase 2, setup) for 140 s, black (`01b-host-after-15s.png`), `teleport: blocked`. Saves unchanged, 0 game-server writes,
  stats guard on.
* Result: the follow (FAST end, her placement, her distance) and part B are not proven; the mission script's FastTravel is not
  usable from the open world (`dev_fasttravel` now refuses it without the `1`). Next: a fast travel from a private room's
  terminal (a seed in a room, or the room's own menu) and a scripted room exit (G65).

## Round 41 G59: the host on her map (`two-games-partner-map`; [coop-session.md](coop-session.md) "The host on her map")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-partner-map -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: partner-map host-save`).
* Steps: both in Central at Mountain Knot City; the host's `dev_marker 0` (his pool) and her `partner_map 0` (0 partner
  markers). A: the host's `goto heartman` (508 m): `[pmap] guest: partner marker E0 (id n) placed at the host` (waitlog: it
  comes within the goto's settle), the notice line, her pool 1 partner marker; her cuff map (START) screenshots `02-guest-map`,
  `03-guest-map-after-a` (A dismisses the ranked-event popup), `03b-guest-map-south` (the cursor 450 ms down: the E marker at
  Heartman's Lab). B: `goto doctor`, 2 s later her status `[0-3].n m from the host's pose` and her pool still 1 partner marker
  (each `waitnew` right after its own `partner_map 0`: a second `waitnew` after one action can miss lines written before it
  started); screenshots `04-guest-map-moved` (the E marker at the Doctor), `05-...-after-a`. C: `partner_map 1 0` (removed:
  switched off for now, 0 in her pool), `partner_map 1 1` (placed again). D: the host's Teleport to partner: removed (the host
  is near), 0 in her pool; his `dev_marker 0` again. No `[pmap] guest` line on the host, no FAILED / FAULT lines.
* `20261204-170616-two-games-partner-map` FAIL (20 steps, line 38): the marker was placed (E0, 508 m, pose 0.0 s old) during
  the goto's settle, before the step's `waitnew` started. Fixed with `waitlog`.
* `20261204-170926-two-games-partner-map` FAIL (43 steps, line 61): the B pool line was written with the status line, before
  the second `waitnew`. Fixed (a `partner_map 0` before each).
* `20261204-171238-two-games-partner-map` FAIL only on an optional (`?`) negative check that counts as a failure (removed);
  all other 84 steps passed; screenshots: the E marker at Heartman's Lab (`03b`) and at the Doctor (`04`; absent there in `03`).
* `20261204-171541-two-games-partner-map` PASS (81 steps, 100 s): placed 0.9 s after the host's teleport (the supervisor's
  clock), moved to the Doctor 1.0 s after his second teleport, 1.6 m from his pose; her pool 8 (her save's 7 + 1) at every
  check, 7 after the off and the near removal; the host's pool 7 at the start and the end. Saves unchanged, 0 game-server
  writes, Steam stats guard on.
* Not run: a save + reload of hers with the marker (her quick save into the dummy folder; the adoption path), the game's
  'reached' removal (Sam walking to it), her own removal on the map, a host in another region or a section.

## Round 41 G60: pings (`two-games-ping`; [coop-session.md](coop-session.md) "Pings")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-ping -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: ping host-save`).
* Steps: both in Central at Mountain Knot City; `ping 0` on both (`partner takes PNG1: yes`). A: the host's `dev_marker 1 0 60`
  (the game's own add, as the map screen's): `[ping] host: sent #1`, her rx, `[ping] guest: ping marker E0 ... 0.x m from the
  ping's spot`, her notice line, her pool 1 ping marker; screenshots `01-guest-world`, then her map (START, A dismisses the
  save's ranked-event popup) `02-guest-map`; with the map open the removal `shown 15 s (15.x s after it was placed)`,
  `03-guest-map-after-15s`; B, B; her pool 0 ping markers, `03b-guest-world-after`. B: her `dev_marker 1 -60 0`: her `sent`
  line ("60 m west of Sam"), the host's rx, `[ping] host: no marker on the host's map`, his notice "... 60 m west of you";
  `04-host-infolog`. No `[ping] guest:` line on the host, no FAILED / NOT sent / bad PNG1 / FAULT lines.
* `20261204-174154-two-games-ping` FAIL (scenario): a `@guest waitnew` for her status line written before the step started.
  Unique lines now use `waitlog`.
* `20261204-174349-two-games-ping` FAIL in part B only: her map stayed open behind the save's ranked-event popup, so her
  `dev_marker` was refused ("a menu ... is running"). Part A passed (0.00 m, removed 15.2 s after it was placed; the E marker on
  her map, then none). Fixed: A after START, B twice after the shots.
* `20261204-174554-two-games-ping` PASS (64 steps, 91 s): sent 0.56 s after the host's add, placed 0.00 m from the spot 0.0 s
  after it came (E0, her pool 7 -> 8), "The host marked a spot 60 m north of you: route E, 15 s"; removed 15.2 s after it was
  placed with her map open, pool 7; the host's notice "Your partner marked a spot 60 m west of you", his pool only his own
  test marker (0 ping markers). Saves unchanged, 0 game-server writes, Steam stats guard on both.
* Not run: a real map-screen pin, a ping during a load / area change (the 30 s queue), a `host_save=0` guest, her save with the
  marker shown, the Hey (voice_sync=1).

## Round 41 G61: far apart (`two-games-far-apart`; [coop-session.md](coop-session.md) "Far apart")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-far-apart -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: far-apart vehicle-share enemy-mirror host-save`).
* Steps: `[far] guest: far notice on`, `[far] host: far notice off on the host`; both to the MULE camp southwest of Lake Knot
  City (`dev_god 2`, `dev_enemies 1`), her `mirror on id=`, her binding, `far_apart 0` (in range). B: her `goto craftsman`
  (438 m): `in range -> far`, her notice (far) and its `[nativeui] post:`; the host's `dev_vehicle 2 0 12`; `far_apart 0` (far).
  C: her Teleport to partner: `far -> in range`, her notice (back in range), `back in range: enemy mirrors n now`, the vshare
  regroup ask and `the host's table came [0-4].x s after the ask`, the `[nativeui] post:` of the back line, `5 s after back in
  range: enemy mirrors [1-9]... the host's table came after the return`, `far_apart 0` (far 1, back 1). No `[far] guest` line
  on the host, no FAULT lines. Screenshots `01-guest-together`, `02-guest-far`, `03-guest-back` (the back line on her info log).
* `20261204-180505-two-games-far-apart` PASS (62 steps, 160 s, the first run): far decided 439 m away 7.0 s after her goto
  (5.8 s of it her load); back 1.9 s after her placement next to him; her 10 frozen mirrors on 0.0 - 0.6 s after it (n=0 while
  she was far); the host's vehicle table 2.1 s after it (23 vehicles, 20 bound; the host's truck made while she was far was
  mirrored then, so nothing to re-place); 5 s later 10 mirrors, 20 bound. Saves unchanged, 0 game-server writes, Steam stats
  guard on both.
* Not run: another open region (section_follow_area=0 and a cross-region move), a regroup that re-places a moved vehicle, the
  2 min repost window in a game.

## Round 42 G62: her own kit across loads (`two-games-guest-kit`; [coop-session.md](coop-session.md) "Her own kit across loads")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-guest-kit -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, story-pack point 11; `# covers: guest-kit order-cargo
  story-follow`).
* Steps: `[kit] host: her kit is not kept across loads`, her `[config] guest_kit=1` (the launcher's file) and `restore
  (guest_kit=1)`; her first world: `[kit] byte checks: ... 12/12 (ok)` and `no snapshot yet`. Her `dev_give 0 446870126 1`
  (Sticky Gun) and `dev_give 0 1354087217 2` (Hematic Grenade Lv. 1), the host's `dev_give 0 336212924 2` (Blood Bag); her
  `guest_kit 0` census. The host's `story_follow 9` + `story_save 1`: her `snapshot before the load (story_follow)`, `in the
  host's world #1 again`, G50's `after the strip ... the order cargo gone 1/1 ... (ok)`, then her pass `3 to add (... kg), 2
  surplus consumable(s) to remove, 0 surplus kept`, `+ Sticky Gun x1`, `+ Hematic Grenade (Lv. 1) x2`, `- Blood Bag x2`, `3
  piece(s) given through CreateAndAddBaggageToPlayer, 2 deleted through DeleteBaggage (0 not)`, `after the restore ... (ok)`;
  her `guest_kit 0` and `order_cargo 0` censuses (0 order cargo); the host's census (1 order cargo, his). No byte-check
  failure, FAULTED, NOT restored, NOT added or not removed line; no `[kit] guest:` line on the host. Screenshots
  `01-guest-before-follow`, `02-guest-after-follow`.
* `20261204-184827-two-games-guest-kit` PASS (58 steps, 197 s, the first run): her first world's kit Porter Boots x1; after
  the gives 4 pieces (Porter Boots, Sticky Gun x1, Hematic Grenade (Lv. 1) x2); the follow load #2 put the host's copy on her
  Sam (boots, morphine, 2 blood bags), G50 stripped the morphine (+2.5 s), her pass at +2.5 s more added the 3 pieces and
  deleted the blood bags #36 / #35; at +3.0 s her Sam carried 4 pieces, her kit equal to the snapshot (ok); 0 order cargo on
  her, the host kept his morphine. Saves unchanged, 0 game-server writes, Steam stats guard on both.
* Not run: the guest_kit=2 control, a late join / rejoin / Game Over reload, a surplus weapon (kept and logged; unit tests
  only), ammo / PCC charges / wear (not kept: pieces come back new).

## Round 42 G63: the host pays for what she spends (`two-games-host-pays`; [coop-session.md](coop-session.md) "The host pays for what she spends")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-host-pays -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`: the launcher writes `resource_ledger=1` into both files; `#
  covers: host-pays world-sync story-follow`).
* Steps: both `[config] resource_ledger=1` and `[kit] resource ledger (host|guest): ...`; both at mknot-road, her dev-built
  watchtower (held, created by the host, confirmed). Both `resource_ledger 0` (the partner takes it, 0 spends, the crystal
  counts). Her pad pays 32 crystals through the game's upgrade UI (as `two-games-world-contrib-ui`): her `[world] ... 32/0/0/0/0/0
  -> MATS` and `[kit] guest: spend #1, a contribution: chiral crystals 32 ...`; the host's `[kit] host paid for ...: spend #1
  ... he paid chiral crystals 32 (his chiral crystals A -> A-32 ...); short nothing; session total 1 spend(s) ...`; her
  `answered by the host: applied`. The host's status (1 spend paid, his count). Her `resource_ledger 1`: the host's `seen
  before (a resend): not debited again`, her `seen before (not debited again) ... (a resend's answer)`, the host's status (1
  paid, 1 resend answered seen before, 0 refused, 0 faults). The host's `story_follow 9` + `story_save 1`, her follow load,
  then her `after load #N her chiral crystals X, the host's after spend #1 X: equal (her stock follows his)` and her status
  (1 sent, 1 answered, 0 open). No ledger byte-check failure, no host fault / not read / not deleted / refused, no guest
  DIFFER / dropped / lost / not sent, no `[world]` FAULT, no OTGC WRITE.
* `20261204-192259-two-games-host-pays` PASS (79 steps, 230 s, the first run): byte checks 10/10 and AddChiralCrystalCount ok on both;
  his chiral crystals 18753 before; her spend #1 (32 crystals, 0 pieces) at +67.0 s, answered at +67.1 s; the host's debit
  18753 -> 18721 (exactly 32), his status 18721; her resend at +77.6 s answered seen before, his count still 18721 (LDG1
  received 2); after her story-follow load #2 her crystals 18721 = his 18721 (equal). Real saves unchanged (the host's scratch
  copy: the scenario's own `story_save 1` manualsave1 and the profile; the debit is the only inventory change the mod made),
  0 game-server writes, Steam stats guard on both.
* Not run: material pieces (unit tests only: the read, the match and the DeleteBaggage debit), a repair, a PCC build with
  guest_kit=0, a shortfall (his stock below her spend), an old peer (no kCapLedger), resource_ledger=0, a link drop between
  her spend and his answer (the resend), two PCs.

## Round 42 G64: the partner's BB and the kAgitOnHost gate (`two-games-bt-gazer-bb`; [coop-session.md](coop-session.md) "The partner's BB")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-bt-gazer-bb -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test` plus `bt_sync=2`, `bt_gazer_mirror=1`; `# covers: bb-state
  bt-mirror`).
* Steps: both games' `[bb] <role>: byte checks: the BB reads ok` and `partner BB: stress ...`; `bb_state 1` (the probe) on
  both. The guest `dev_god 2` (she stands next to the gazer), rain on both; the host has no god mode. Control leg: the guest
  113 m from gazer 40AB1A93, the host to (-1010, 40) then (-1026, 40) and `waitworld`; `bb_state 2 20 1` with shots
  `01-host-control-0s/5s/10s`; no mirror may start. Mirror leg: the guest 9.3 m from the gazer (`mirror: sending loc
  40AB1A93`), the host to (-1010, 40) until his `[bt] mirror: on: loc 40AB1A93 ... you 25-59 m`, then (-1026, 40) and
  `waitworld`; `bb_state 2 20 2` with shots `02-host-mirror-*` and his `mirror: +n ... agit 0.5-1.0`. `bb_state 5 1`: the
  verdict. The pod: the guest beside the host; the host's calm look applied and read back; her `bb_state 3 90` (her
  sandbox): her `own BB: stress 85-100 % (stressed)`, his `partner BB: ... (stressed)` and `partner pod look: stressed:
  applied ... read back yes`; `shots 3 3 0` + `shots 4 10 1`, shot `04-host-sees-guest-pod-stressed`; her `bb_state 3 0` and
  his calm look again, shot `05-...`. No `[bb]` byte-check failure or FAULT, no `[bt] mirror: back ... back NO`.
* `20261204-200306-two-games-bt-gazer-bb` PASS (87 steps, the host's game 136 s; the third run): reads 7/7 and the stress set ok on both;
  the probe on both (stress 0 / max 1000, `+0x4C81 0x06` pod black 0, the pod entity with its DSBBPodComponent, no light
  variables on the real pod). Control leg (the host returned to (-1010, 40) by dev goto's fall guard after a 9 m fall from
  the (-1026, 40) ledge, health 1000 -> 872): stress 10 -> 12 (rising 5 samples, the fall's tail). Mirror leg: on at 29.4 m
  (agit 0.1-1.0, `+0x80 1 +0x7C 10.0`, 40 s, 2348 writes, written back at the end), the same fall before the watch (health 1000
  -> 859, stress 12 -> 24), then 21 samples flat at 24 % (rise 0, danger 0, rising 0). Verdict: `no effect on the host's BB:
  kAgitOnHost may stay true`. The pod: calm applied + read back at +35.6 s; her 90 % reached his game at +123.4 s, the
  stressed look applied and read back 0.2 s later; calm again at +129.2 s. Real saves unchanged, 0 game-server writes, 0
  cloud uploads, Steam stats guard on both.
* Development runs: `20261204-195619` (all checks passed but the scenario's own `nolog \[bb\] host: dev: stress set` matched
  the host's refusal line; control: two falls, stress 0 -> 24 and the "Lou's stress leve..." notice in
  `01-host-control-10s`, Sam sliding with health 829; mirror leg flat at 24, `02-host-mirror-*` no notice; verdict no
  effect), `20261204-200016` (the same verdict, control rise 2 / mirror 0; failed only on the scenario's optional refused
  `bb_state 3 50` on the host, which counts as a failure: that step is gone, the refusal is unit-tested).
* What the shots show: in 01 / 02 no gazer in frame (the realized copy is 30 m off in the fog); the pod shots 04 / 05 frame
  her body from above and behind, so her pod's light is not visible: the look is proven by the read-back only.
* Not run: a pod that is blacked out, the game's own danger flag, a real stress source on the guest (her god mode kept her
  at 0 next to the gazer), bb_state=0, an old peer (no kCapBb), the light from a real pod (`bb_state 4 1`: complete-100's pod
  carries no light variables), two PCs.

## Round 42 G65: the private room and the partner (`two-games-room-hide`; [coop-session.md](coop-session.md) "The private room and the partner")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-room-hide -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: private-room partner-body`).
* Steps: the config lines (`partner_room_hide=1` on both); the guest to South Knot's BRIDGES pad (walk off and on), the host
  `teleport_to_partner` and a step back until his status says her body is visible (shots h00 / g00). She holds B: her
  `[room] this player is in the private room`, `sending hidden poses with the private room's flag`; his `[room] partner in
  the private room (visit #1)`, `[sync] partner in the private room: body removed`, `[room] notice: "... is in the private
  room" (queued for the info log) (visit #1, line #1)`. Once her state is the playable `[PrivateRoom|bit39]`: his status
  `partner=0 state=none` twice 5 s apart (shots h01 / h02), no line #2 / visit #2. Then a probe that never fails the run:
  five right-stick nudges to "Fragile Jump", A held 1.5 s, A tapped, A held, her status and shots g10..g14. At the end no
  `partner body NOT back`, no OTGC write on either game.
* `20261204-204535-two-games-room-hide` PASS (81 steps, 184 s): the first room pose at her 53.9 s (state
  `PrivateRoom|bit35`); his visit #1 at 62.297, the body removed at 62.500 (hidden poses for 0.2 s), the line "Your partner
  is in the private room" queued at 63.297, once; his status `partner=0 state=none` at 107.0, 112.4 and 165.8 s (h01 / h02:
  the empty pad). The A presses at "Fragile Jump" did nothing: she stayed in `PrivateRoom|bit39`. Real saves unchanged, 0
  game-server writes, 0 cloud uploads.
* Development runs: `20261204-202701` (failed at `@guest waitnew` for lines printed during her 2.5 s B hold: now `waitlog`),
  `20261204-202912` (every hide check passed; failed on optional room-exit waits: B tapped, D-pad left / right, LT, RT, LS,
  View held 3 s, none left the room), `20261204-203446` (the camera sweep: 8 nudges right, 10 left, 3 up, shots s / t / u:
  the room's prompts follow the camera, no exit prompt), `20261204-203938` (A tapped four times at "Fragile Jump": nothing;
  failed on its optional exit waits).
* Not run: a room exit (none scriptable found), so the body's return (0.3 s respawn, `[room] partner body back`) is built
  only; the host in the room; the line in a shot; a fast travel from the room's terminal; two PCs.

## Round 42 G66: the Player tab's Heal and time rows (`two-games-player-rows`; [debug-actions.md](debug-actions.md) "The Player tab in a co-op session")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-player-rows -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: overlay dev-tools`).
* Steps: her `[config] bt_weather=2` and `bt_sync=2`; the host's status until her body is visible. A. The host under the
  real-save override (`dev_status 1 1`): `[dev] status: time of day: refused ...`, `[dev] status: heal: off on the host's real
  save (a host_save session) ...`, `log_status`'s `health row (Heal): off ...` and `time rows ...: refused ...`; `heal` and
  `set_time_of_day 12` refused (read with `untilnew ... => action ...`: a refused action fails a plain step);
  `teleport_to_partner` ok; the Player tab (shot h01); override off: `heal: allowed`, `heal` ok. B. The guest:
  `[dev] status: time of day: off on the guest while weather sync applies the host's sky (bt_weather=2)`, `heal: allowed`,
  `log_status`'s rows, `heal` ok, `set_time_of_day 6` and `freeze_time 0` refused with the weather reason,
  `teleport_to_partner` ok; her Player tab (shot g01).
* `20261204-210627-two-games-player-rows` PASS (50 steps, 69 s): every line above; the host's `action #5 Heal: FAILED: heal off on the host's real
  save (a host_save session) ...`, the guest's `action #4 Set time of day: FAILED: time of day off on the guest while weather
  sync ...` and `action #5 Freeze time: FAILED: day/night cycle off ...`; Teleport to partner placed each at the other's spot.
  Real saves unchanged, 0 game-server writes, 0 cloud uploads, the Steam stats guard on in both games.
* Development runs: `20261204-210302` (every required step passed; failed only on the optional `?action` steps that were
  refused as expected: now `untilnew`), `20261204-210458` (`log_status` read the published snapshot, up to 0.5 s old, and
  still said Heal allowed right after the override: `log_status` now reads the rows live).
* Not run: a real (non-override) host save, a guest with `bt_weather=1` (unit tests only), the off rows' reason text in a
  shot (the 720p menu clips below the Time of day block; h01 / g01 show the time controls greyed), two PCs.

## Round 42 G60 follow-up: the Hey relay (`two-games-hey`; [coop-session.md](coop-session.md) "The Hey relay")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-hey -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`: `voice_sync=1` on both, the guest Fragile; `# covers: hey voice`).
* Steps: both `[config] hey_relay=1`, `[hey] <role>: the Hey relay on: ... on foot yes, on a zipline yes; voice_sync=1`, the
  CAPS both ways (`[scene] partner caps (caps2 0x1)`), the partner bodies, `hey 0` (`partner takes HEY1: yes`). A. The host's
  `hey 1 0`: his dev shout, `this player's shout #1 ... queued by the game`, `sent #1 (seq 1) ... flags 0xF`; on the guest her
  HEY1 verdict `not played here: voice_sync=1 on both games` under 0.5 s after the shout, her STS1 `[pvoice] partner line ... =
  1`, `the host's shout (seq 1, situation 0x62F7EBFD) was heard once, as the partner's talk (STS1)`. B. The guest's `hey 1 1`:
  sent with flags 0x8, the host's `not played: the partner's character is not Sam`; `hey 2 1`, `hey 1 2` (flags 0xA): the
  host's `[pvoice] partner shout seq 2 ... = 1` and `the guest's shout (seq 2, ...) played from the partner body` under 0.5 s;
  `hey 2 0`. Both statuses' counts; no FAULT / FAILED / NOT sent / NOT played / NOT watched / NOT heard / bad HEY1 line, no
  `partner shout` on the guest (not twice). C. A probe only: RS, LS, Y on the guest's pad.
* `20261204-220410-two-games-hey` PASS (68 steps, 93 s): host -> guest: sent 13 ms after the game queued it, her STS1 played
  the shout's sentence from his body 1.59 m from her in the same tick her HEY1 came (41 ms after the shout), heard once; guest
  -> host (sent as Sam): played from her body 1.53 m from Sam 35 ms after her shout. The probe: none of RS, LS, Y is the call
  (no shout line). Real saves unchanged, 0 game-server writes, 0 cloud uploads, the Steam stats guard on in both games.
* Development run: `20261204-215708-two-games-hey` FAIL: the on-foot byte check read the situation tables as u32 arrays (they
  are pointer tables), and the scenario expected `voice_sync=0` (the launcher's Local test writes 1).
* Not run: the pad's call button, the zipline / 0x6F / gesture calls, the host -> guest HEY1 play with `voice_sync=0` (unit
  tests only: launcherini may not change `voice_sync`), two PCs.
* Round 45 (the user's decision (d): a Fragile-suit guest's Hey plays Fragile's line "Hey Sam."): step B now expects, on the
  host, `rx #1 from the guest ... Fragile's line "Hey Sam." (the partner body is Fragile's porter suit); loading it`, the
  StreamingRef registered (load 1), `Fragile's line "Hey Sam." loaded after ... s: SentenceResource`, `[pvoice] partner shout
  (Fragile's line) seq 1 sentence E2369193-9B86-EB43-9D75-4DE548A3CE94 ... = 1` and `played as Fragile's line ... (Fragile plays
  1)`; on the guest her muted Sam call (`[voice] counts: self_voice=auto ... local player talks muted [1-9]`). Her second call
  (`hey 2 1`, flags 0xA) plays the same line from the held reference (`held: plays now`, Fragile plays 2, no `(load 2)`), then
  `Fragile's line released 15 s after its last play (played 2, loads 1, releases 1)`; the host's status `2 played, 0 not played,
  ... 0 not Sam ... Fragile's line: on, 2 call(s), 2 played, ...`; no `[pvoice] partner shout seq` (a Sam shout) on the host and
  no ` OFF` line. The host first waits for `[real] 'fragile_suit' loaded after`.
* `20261205-212538-two-games-hey` PASS (77 steps, 198 s): her call reached the host 42 ms after it, the line loaded in 0.05 s,
  PlaySentence = 1 on the talking entity 1.52 m from her body's root, 73 ms after her shout, with his game's own subtitle
  `Fragile: "Hey Sam."`; the second call 25 ms after the shout from the held reference; released 15 s later; host -> guest as in
  round 42. Real saves unchanged, 0 game-server writes, the Steam stats guard on in both games.

## Round 43 M9 G70 + G72 phase 1: lockers, posts and recycling refused for the guest (`two-games-store-guard`; [coop-session.md](coop-session.md) "Lockers, posts and recycling")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-store-guard -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: store-guard`).
* Steps: `[config] store_guard=1` in both; the host `store guard off (the host: ...)`, the guest `store guard on (2/2 byte
  checks ok ...)`. A. Both censuses (`store_guard 1`). B. Her moves through the game's own menu move `0x142D1A590` (through the
  detour; `store_guard 2 1..4`): a private locker take, a store into it, a recycle, a postbox take; each `returned 3 (refused);
  the piece did not move; census fingerprint ... (unchanged)` and its line in her info log `(queued)`. C. Both to the MULE camp SW
  of Lake Knot City: her census (Sam and private locker unchanged since her first), `store_guard 2 5` (a MULE post take). D. Her
  status `refused 5 (3 take, 1 store, 1 recycle) ... 5 dev move(s)`, his `refused 0`, his census `since the first census:
  unchanged`. No `[store]` FAULT / FAILED line, no `(CHANGED)`, no OTGC WRITE.
* `20261205-015608-two-games-store-guard` PASS (70 steps, 91 s): every move with a real piece and a real slot: #0 NameCode 0x40323CD4 (carrier 7 slot 0x13) ->
  Sam's backpack (carrier 1 slot 1); #446 (carrier 1 slot 2) -> carrier 7 slot 0x13; #446 -> the recycle slot (carrier 0xE slot
  0x1E); #116 (carrier 6 slot 0x14) -> Sam; #135 NameCode 0x140A33BC (carrier 9 slot 0x13, a MULE post) -> Sam; each returned 3,
  nothing moved, her fingerprint 0x8E054E38 throughout; the five lines in her game's info log ring (`[nativeui] post`). The host:
  Sam 22, private locker 701, shared 251, postbox 183 before and after (MULE posts 262 -> 292: the camp streamed in), his
  fingerprint unchanged, `refused 0`. Real saves unchanged, 0 game-server writes, the Steam stats guard and the online gate on
  in both games.
* `20261205-014847-two-games-store-guard` PASS (the first run: the MULE take used a piece on a MULE itself, carrier 8 slot 3; the host's whole-box fingerprint
  changed with the camp's MULE posts streaming in, so the fingerprint is now Sam and the private locker) and `20261205-015355-two-games-store-guard` PASS (the
  host's fingerprint compared: unchanged). Both: saves unchanged, 0 writes, stats guard on.
* Not run: the pad-driven menu (her terminal's Private Locker and Recycle screens, a postbox or MULE post opened by hand); cargo
  picked up off the ground in a camp (not the menu, not refused).

## Round 43 M9 G71: cargo in shared vehicles (`two-games-vehicle-cargo`; [coop-session.md](coop-session.md) "Vehicle cargo")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-vehicle-cargo -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, story point 11; `# covers: vehicle-cargo handover world-cargo`).
* Steps: `[config] vehicle_cargo=1` and `[vcargo] <role>: vehicle cargo on` in both; `partner caps (caps2 0x1F)` and `the partner
  takes VCAR` both ways. A. The host's truck 6 m ahead (`dev_vehicle 2 0 6`, shared: `[vshare] host: ADD truck`, her mirror);
  her census binds her copy of it (`her copy of the host's truck 0x...: 0 piece(s) in it`); `vehicle_cargo 1` in both (his
  `1 shared vehicle(s) read, 0 with cargo`, hers `1 shared vehicle(s) of the host's bound here`). B. His morphine put down
  (`dev_cargo 10` + `2`), her pick-up request (`world_cargo 2`), his hand-over grants it: her proxy on her Sam. C. Her proxy's load
  into his truck (`vehicle_cargo 4`, through the store guard's detour): `refused a load of a host-owned piece into his vehicle`,
  her info-log line `(queued)`, `returned 3; the piece did not move`; her count 1 (on Sam). No `[vcargo]` / `[hand]` NOT / FAULT /
  FAILED line, no OTGC WRITE.
* `20261205-024802-two-games-vehicle-cargo` PASS (71 steps, 81 s): truck 0x20000 shared and mirrored (exact id), her carrier
  bound with 0 pieces, his census `1 shared vehicle(s) read`, VCAR #1..#8 received (0 bad), her proxy #34 -> the truck refused
  (3), nothing moved, one line queued in her info log; her status `refused 1 load(s) ... 1 info-log line(s)`. Real saves
  unchanged, 0 game-server writes, the Steam stats guard and the online gate on in both games.
* Earlier runs of the same day (`g71a`..`g71d`) failed on the host's dev load (`vehicle_cargo 3`): the cargo menu's move on the
  truck's Default slot (carrier type 3, slot 0) returned 0 and nothing moved (the vehicle branch `0x142CE30A0` is a capacity
  check only; the real load runs elsewhere), its PassengerSeat (69) returned 3; and once on her byte check of the detoured move
  (fixed: the guest trusts the store guard's own check). So the run proves the refusal and the carriers' census only.
* Not run: a piece in his truck (no safe call found), so no prop of real truck cargo, no clearing of her copy (his save with
  cargo in a vehicle, then her follow load), no unload grant from a vehicle; an old-build peer (the "does not take VCAR" line is
  CAPS-gated only).

## Round 43 M9 G73: MULE cargo theft (`two-games-mule-theft`; [coop-session.md](coop-session.md) "MULE cargo theft")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-mule-theft -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, story point 11; `# covers: mule-theft handover world-cargo`).
* The theft is opt-in since the round 43 review fix (`mule_theft=0` by default): the scenario turns it on with `ini mule_theft=1`
  (both games; an allow-listed key on top of `launcherini`).
* Steps: `[config] mule_theft=1` / `mule_guard=1` and `MULE theft on (5/5 byte checks ok; mule_theft=1, opt-in` (host) / `MULE theft
  on (THEFT removes her proxy); MULE guard on (2/2` (guest; r21); `relay key on: ... grab on`; caps2 `0x3F`. A. / B.
  as `two-games-handover` (his morphine down, her request, her proxy on her Sam). C. The guest's guard status (r21; the
  old `mule_theft 3` check with a stand-in slot is gone). D. `mule_theft 1` and `2` on the host: his piece into his nearest MULE post (`verified`), the
  hold's end (`a MULE stole it from her`), THEFT, both info-log lines, her proxy deleted (DeleteBaggage). E. Counts (his 1
  elsewhere, hers 0), the hand-over status `1 stolen`, a second `mule_theft 2` (an `untilnew ... => action`: a refused dev op
  fails a plain step): `her own pack ... (log only)`, the status lines. F. His forced save (`untilnew`, then `waitnew` for its
  `finished ok`), `save_guard 3` reload: his count still 1 elsewhere. No `[mtheft]` NOT / FAULT line. Waits: `waitnew` for a line
  logged during or after the step before it; `waitlog` only for lines logged once per run (D's burst after the request).
* `20261205-033214-two-games-mule-theft` FAIL (line 99), but A-D happened in both games: her check refused (3); his morphine #34
  (state 1) in MULE post #540 (303 m) after 15 ms, the post 0 -> 1 piece, his world 1 piece (1 elsewhere), the hold ended once,
  THEFT sent and received, her proxy deleted, both lines queued; saves unchanged, 0 game-server writes, the Steam stats guard on.
  The failing step waited (`waitnew`) for a line logged in the same burst as the previous step's line; steps 99-105 are `waitlog`
  now. Not re-run (lean budget), so E and F are unproven.
* Review fix re-runs: `20261205-043453-two-games-mule-theft` FAIL (line 125, A-E's counts passed): the second `mule_theft 2`
  answered `no theft: she carries no piece of his ... (log only)` as expected, but a refused action fails a plain step; now read
  with `untilnew`. `20261205-043657-two-games-mule-theft` **PASS** (127 steps, 91 s): A-D as before (his morphine #34 into MULE post
  #540, 303 m, after 15 ms; THEFT; her proxy deleted; both info-log lines); E: his 1 elsewhere, hers 0, `1 stolen`, the second grab
  her own pack (log only), host status thefts 1 / refused 0 / her own pack 1 / moves failed 0, guest refused moves 1 / THEFT rx 1
  (1 stolen); F: forced save F1 (autosave0), reload (load #2, the guest followed: save #2, RESULT ok), his morphine still 1
  elsewhere (her copy: 1 elsewhere too); saves unchanged, 0 game-server writes, the Steam stats guard on in both games.
* Earlier: `20261205-032127` FAIL (a `waitnew` for the guest's refusal line, which was already there; her check passed);
  `20261205-032306` FAIL: the first build called 0x142CD21D0, which is the game's can-move check, not a move (returned 1, the piece
  stayed on the ground; nothing changed, fail-safe). The move is now the AddBaggageToDeliveryPoint request.
* Not run: a real MULE grab (none can be forced), her sandbox MULEs inside his camp, an old-build peer (CAPS-gated only).

## Round 44 M10 G76: floating carriers (`two-games-carrier-pull`; [coop-session.md](coop-session.md) "Floating carriers")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-carrier-pull -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: carriers`).
* Steps: A. `carrier sync on (12/12 byte checks ok)` both games; the census (`carriers 1 3000`: 17 carriers in both worlds, all
  unrealized far away). The guest stands at `mknot-road`, the host 4 m east. B. Her `carriers 2 3000` (the nearest carrier, 0x012011,
  918 m off, put beside her), `carriers 3 1` (the game's cart attach: her Sam its puller; the dev tow on); her CLAIM; his grant; her
  `granted: hers`; his `mirror of carrier .. started`. C. She walks (`pad none 16500 ly=32767`); `carriers 3 0` (`moved` 40 m or
  more); `carriers 5 0` on both (his: `moved n m while mirrored`, 30 m or more); his `carriers 4` (the place error). No FAULTED /
  FAILED / OTGC WRITE line. D (round 45, the review fix: the host's stale-view cases): after her RELEASE / his BACK she pulls
  again (granted); his `carriers 6 0` (his ownership records start over, host / epoch 0, as his world reload does): his `BACK again`
  to her next frame, she takes his lower epoch (his BACK or his frame) and re-claims (`granted (epoch 1)`); his `carriers 6 1` (his
  take-back as a link drop does): `BACK to the guest after the take-back she did not hear (epoch 2)`, she re-claims (`granted
  (epoch 3)`); her pull off: `RELEASE ... epoch 3; try 1` answered (`the host's again (epoch 4)`); no `RELEASE ... unanswered`.
  A real link outage (`coop_session 1`) keeps the link session (no new generation: the partner's world is not forgotten), so
  neither case shows without the dev op.
* Results: run 1 FAIL (a `waitnew` for her census line logged before the step); run 2 FAIL (her deploy took only carriers she owned:
  every one is the host's; it now takes any carrier not mirrored here); run 3 FAIL (at the bot run's guest place her walk met the
  terminal's wall: 1.88 m). `20261205-061726-two-games-carrier-pull` PASS (97 s): carrier 0x012011 claimed and granted (epoch 1),
  matched by id + home (0.00 m), she walked 47.8 m, it moved 46.5 m in both worlds (32 dev tow steps; the game's own pull 0.0 m);
  place error p50 0.00 / p95 2.29 / max 3.22 m (198); she quit before her RELEASE (his mirror ended 3 s after her last frame; run 3 logged her RELEASE and his `the host's again
  (epoch 2)`); saves unchanged, 0
  game-server writes, the Steam stats guard on.
  Round 45: run 1 FAIL (step D's `waitnew` for her line written before the host-side step; now `waitlog` on D-only lines);
  `20261205-192138-two-games-carrier-pull` PASS (106 s, 80 steps): A-C as before (she walked, it moved 46.6 m in both worlds; place error p50 0.00 / p95
  2.37 / max 3.50 m (190)); D: her RELEASE (epoch 1) -> his BACK (epoch 2); re-claim granted (epoch 3); `carriers 6 0` -> his
  `BACK again` to her epoch-3 frame, she took his epoch-0 frame (`the host's frame of carrier 0x012011 (epoch 0; hers was 3): the
  host's again`; the old rule dropped it) and was granted epoch 1 within 0.2 s; `carriers 6 1` -> his BACK (epoch 2) the next
  tick, granted epoch 3; her RELEASE (epoch 3, try 1) -> epoch 4; saves unchanged, 0 game-server writes, the Steam stats guard on.
* Not run: a pull by the game's own controls, riding a carrier, a trike tow, cargo on a carrier, a fresh deploy, an older peer, a
  real host world reload or a link reconnect with a new link session (the dev op stands in for both).

## Carrier ride (`two-games-carrier-ride`, `carrier-ride-probe`; [coop-session.md](coop-session.md) "Carrier ride")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-carrier-ride -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, `ini carrier_ride=1`; `# covers: carriers`).
* Steps: A. `[config] carrier_sync=1 carrier_ride=1` and `carrier ride on (` both; the partner's CAPS3. B. His dev deploy and pull
  (`carriers 2 3000`, `carriers 3 1`); her mirror (`the host's frames: pulled by Sam`); she stands beside it (`carriers 7 0`) and
  pulls her copy (`carriers 3 1`): `not claimed (the puller owns it)`, no CLAIM for 3 s. C. His `carriers 3 0`: her CLAIM, his
  grant, her `granted: hers`, his mirror. D. His pull of his copy while hers: `the puller owns it, her frames move it`, no
  take-over; both let go: her RELEASE, his `the host's again`. E. Her `carriers 8 1`, his `carriers 2 3000 1` (marked new):
  `drawn with our spare carrier .. her sandbox only`, `a spare carrier of hers`, the spare's mirror. No FAULTED / FAILED / OTGC
  WRITE.
* Results: run 1 FAIL (her copy not yet realized at her pull: the dev tow held it; the line now takes either hold); run 2 FAIL (a
  `waitnew` for a line written 47 ms after the step before began; now `waitlog`); run 3 FAIL (a `sed -i` edit left the file
  unchanged); `20261209-104802-two-games-carrier-ride` PASS (90 s) and, on the final build (17/17 byte checks),
  `20261209-110429-two-games-carrier-ride` PASS: as the steps; the spare 0x012009 (unrealized, 4162 m off) drew his 0x012011;
  saves unchanged, 0 game-server writes.
* Regression: `two-games-carrier-pull` with the key at 0: runs `20261209-105005` and `20261209-105209` FAIL on step D's races (his
  epoch-0 frame reached her before her stale frame reached him, so no `BACK again`; her grant before a `waitnew` began); the
  scenario now takes either order and `waitlog`s her epoch-3 grant: `20261209-105428-two-games-carrier-pull` PASS.
* Probe (`carrier-ride-probe`, `# select: probe`): the game's own ride. Runs `20261209-101215` .. `103339` FAIL on its last check
  (`our Sam rides`): X / Y taps and holds beside his own dev-placed carrier, her mirrored copy (asleep, then awake with
  `carriers 10 1`) and the save's carrier never mounted; `cart targeting: candidates 0` beside each (her awake copy was a
  candidate for 2 s while his pull moved it); the dev-placed carrier is not drawn (screenshots); the 100% save's carriers are
  all stored (the nearest is in the start terminal's garage); its Sam carries none (the tools radial, both pages).
* Not run: a ride (SEAT, the partner body on the seat and its error, the seat's drift, her stick against the mirror, the detach
  after a ride, the slide after a let-go on a slope), a real deploy from the cargo menu, a towed carrier's rank.

## Carrier guard and carrier sled (round 50, r14: `two-games-carrier-guard`, `two-games-carrier-sled`; [coop-session.md](coop-session.md) "Floating carriers")

* The 100% save's 17 carriers are all stored as cargo (the cart actor's place mode +0x108 = 2). The dev realize `carriers 11`
  calls the game's place mode setter 0x14265A0B0 with mode 1 (into the world) and toggles the sleep bit: the carrier is drawn,
  targeted and rideable. `carriers 2 <radius> <id>` picks that id (the game itself put another carrier, not in her save, into the
  host's world at load in run `20261213-175044`).
* The game's own ride: the ride prompt (ride action slot 1, icon 11) shows only while Sam pulls the carrier. Its buttons: X
  "Detach Carrier", held X "Open Cargo Menu", A "Ride Carrier" (screenshot of run `20261213-174122`). The game's pad X attach builds
  an OTGC `set_mission_progress` write (dropped by the gate, but it fails the run's 0-writes check: run `20261213-174414`), so the
  scenarios attach with the dev pull (`carriers 3 1`, the cart attach without the mission notify).
* Guard run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-carrier-guard -SeedSaves complete-100
  -GuestSeed profile-only -Id <id>` (`launcherini local-test`, `ini carrier_guard=1`, carrier_ride 0). Legs: A. his 0x012011
  realized; her copy `stored as cargo here: not posed`. B. her own 0x012001 (stored on his side) pulled: `DENIED (the host's copy
  is stored as cargo on his side)`. C. her copy realized at his frame's place (`carriers 11 0 0`), her mirror; his `carriers 12`
  (the place mode setter, mode 2): `left our world (stored as cargo (put away)) ... GONE sent`, her mirror ends. D. his again; his
  forged 900 m frame (`carriers 13 1`): `jumps 900.0 m ... refused`; his 900 m teleport (`carriers 13 0`): `GONE sent` (a jump).
  E. her claim granted, her `carriers 12`: her GONE, his `left her world ... BACK sent`, his mirror ends, his own pull works.
  `20261213-182720-two-games-carrier-guard` PASS (108 s): every leg; saves unchanged, 0 game-server writes. Not run: the take-back
  after her frames stop (`carriers 14` mutes CAR1), the apart deny (both unit-tested).
* Sled run: `two-games-carrier-sled` (`ini carrier_ride=1`, `ini carrier_guard=1`). A. his realize, the dev pull, the prompt. B. pad
  A: `our Sam rides carrier`; her stored copy refuses his seat (`the partner body is not seated on it`) until her realize, then
  mirrors him (`ridden by Sam`) with his body seated; he holds the stick: the carrier slides down the slope. C. pad A: off, SEAT off.
  D. she sleds her own 0x012001 (stored on his side: DENIED; his game does not seat her body on his stored copy).
  Results: X / Y / RB / LB / B / A (not pulling), triggers, d-pad and stick presses never mounted (runs `20261213-172943` ..
  `174122`); pad A while pulling mounts (run `20261213-174414`); `20261213-174731` PASS (an earlier version): he sled 39.9 m, she
  saw it (her mirror, his body seated), her ride on that mirrored copy ended after 0.9 s. Then D never passed: no carrier moves
  under her once his body was seated on her copy (runs `20261213-175456` .. `181534`), on the slope or the flat, mirrored or her own,
  re-realized or not. The temporary experiments (deleted scenarios): her own carrier slides with no partner seat before
  (`20261213-180759-zz-r14-guest-solo`, `20261213-182000-zz-r14-noseat`, `20261213-182258-zz-r14-mirror`: all PASS). So carrier
  ride's seat (the partner body placed on her carrier) breaks the sledding of the world it is placed in: carrier_ride stays 0.
* Regression: `20261213-183455-two-games-carrier-ride` PASS (the guard pinned off: the dev deploy only teleports a stored carrier;
  the spares on their own key `carrier_spares=1`). `two-games-carrier-pull` now pins `carrier_guard=0` too (not rerun: nothing
  else of it changed).

## The passenger's pack and the cargo menu while riding (round 50, r14: `two-games-ride-truck-pack`; [real-partner-body.md](real-partner-body.md) 24.18.1, [coop-session.md](coop-session.md) "The driver's own pack in the seat")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-ride-truck-pack -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (`launcherini local-test`, no ini key: it checks the shipped defaults vehicle_cargo_seat=1,
  ride_pass_pack=1, ride_cargo_guard=1).
* T (the reported case): the guest drives the truck, the host boards and rides. `passenger: our Sam's backpack and cargo hidden
  while carried on the truck ... #1`; `store_guard 3 1..3` (the game's own menu move 0x142D1A590 through the detour, on the host):
  the put-down to the ground, the move onto the truck (its real slot type 69) and a stand-in take from the truck each `returned 3
  (refused); the piece did not move`, one native info-log line; `store_guard 3 4` (inside his pack) `not refused (allowed)`. After
  the ride: `shown again (the ride is over)` and the same put-down `not refused (allowed) (carried 0)`.
* R (the roadster, the swap): the host drives; his census `0 piece(s) listed ...; 5 seat piece(s) left out (slot type 69 ...)`;
  the guest rides with her pack hidden and her put-down refused.
* Results: `20261213-191238` FAIL (at the get-off step; the scenario now gets off with the F key), `20261213-191549` PASS (the keys in the ini),
  `20261213-211035` PASS on the defaults with a fresh build (the ride guard's read moved to `mem::Rd`, only while carried); saves
  unchanged and 0 game-server writes in both. (`20261213-210527` PASS too, but `-NoBuild` deployed the 19:22 testenv build.)
  Regression `20261213-192245-two-games-ride-truck` PASS.
* The screenshots do not show the passenger well (he sits inside the truck's cab); the proof is the log lines.
* Not covered: a cargo menu opened by hand (the dev op drives the menu's move), the grab / throw / put-down actions outside the
  menu (not guarded), a DualSense / Steam Input pad, the tumble spill, the driver's pack drawn in the seat.

## Odradek guest R1 (round 50, r14: `two-games-odradek-guest-r1`, `two-games-odradek-guest-r1-sam`; [enemy-sync.md](enemy-sync.md) 19.1)

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-odradek-guest-r1 -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (`launcherini local-test`: the guest is the launcher's default Fragile with the self view;
  `ini odradek_scan_watch=1`). `-sam` adds `@guest ini my_character=sam` and `self_character=0`.
* Every earlier guest scan in a hidden run was `odra 2` (the trigger's writes made directly). Here the guest presses the real RB on
  the virtual XInput pad: the XInput hook, the game's input, the native trigger 0x142805CE0 and its gates, the scan machine.
* Legs: A. her RB: `R1 press #1: own scan started ~160 ms after it`, `own scan pulse (3 -> 4)`, `partner scan sent`, the host
  `partner scan shown`, her `own marks shown (state 5)`. B. the host's RB while her marks are up: she shows his scan (`own marks:
  the partner's scan seq=1 was started over our own marks (state 5, visual)` was logged in both runs), then her second RB scans
  and is sent. C. she walks 15 m and scans a third time. Op 7: `3 own scan(s) started; R1 presses 3: 3 scanned, 0 without a scan`.
* Results: `20261213-192611-two-games-odradek-guest-r1` PASS (Fragile, self view) and `20261213-192755-two-games-odradek-guest-r1-sam`
  PASS (Sam): her real RB scanned 3 of 3 times in each, sent and shown on the host; screenshots A1 / A2 / B1 / B2 show her grid and
  marks. Saves unchanged, 0 game-server writes. No cause of the Discord report shows in a hidden run, so `odradek_scan_watch`
  ships on (default 1) for the testers' log bundles.
* Not covered: a DualSense / Steam Input pad (hidden runs only have the virtual XInput pad; the R1 probe reads XInput only), the
  keyboard scan key, the tester's story state (a BB pod blacked out disables the scanner in vanilla), the two players apart when
  his scan lands over her marks (here they stood together, so the restart drew the same grid).

## Round 44 M10 G82 + G85: garages and online vehicles (`two-games-garage`; [coop-session.md](coop-session.md) "Garages and online vehicles")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-garage -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: garage vehicle-share`).
* Steps: A. `[config] garage_sync=1 garage_guard=1 vehicle_online_share=1`; `garages in co-op: census on ... (6/6 byte checks ok)`
  both games (the guest's store guard on); the partner's CAPS; the host's online admission line; her binding; his `PARK sent`; her
  `census vs the host:`; `garage 1` both, her `garage 2` -> EQUAL (`waitnew`); `vehicle_dump 1` both. B. Her `vehicle_summon 3 8`
  (REQ, his ADD, her mirror), 6 s, her `garage 2` -> EQUAL; `vehicle_dump 2`. C. Her `garage 3 30` -> `REFUSED (a shared vehicle`
  and the native line (`waitlog`: written by the same action); his `garage 3 30` -> `passes (the host's own garage)`. D (round 45).
  His `garage 4 2 12` (a truck request shaped like an online producer's, flags `0x0C0E`) -> `dev online request: ADMITTED at the
  enqueue (online admitted 1`, his `ADD truck 0x.. (our spawn, entry, ONLINE (another player's))`, her mirror (`waitnew` from the host
  ADD step's start, since her mirror lands within 50 ms of her ADD line) and her `ADD from the host: ... ONLINE (another player's;
  mirrored as LOCAL in our sandbox)`. Then `garage 0` both: his `admitted [1-9] announced [1-9]`, her `admitted 0 announced 0
  mirrored [1-9]`, and `vehicle_dump 3`. No [garage] FAULT / FAILED, no OTGC WRITE, no `dev online request: .*FAULTED`, no truck
  mirror FAILED. Round 45: A waits for `admitted (the guest mirrors them)`, which is logged once her CAPS arrived. The old wait on
  `online vehicles admitted` matched the start-up line `(no partner known yet)`. That line was logged once, and the admission was
  logged again only when it changed.
* Results: `20261205-073315-two-games-garage` FAIL at C (a `waitnew` for the native line the previous step's action had already written: now `waitlog`);
  the host announced the save's 9 online trucks (ONLINE) and she mirrored them (DIFFER truck 10 -> EQUAL truck 16).
  `20261205-073603-two-games-garage` FAIL at C (the host's store test read "the guard is off"; `garage 3` now decides with the
  guard on wherever the byte checks passed). `20261205-073817-two-games-garage` PASS (92 s): counts EQUAL before (22 units) and after her trike (23, both
  dumps 23 bound), her refusal with the native line, his pass; saves unchanged, 0 game-server writes, the Steam stats guard on.
  Round 45 review: that PASS was a false pass for G85. Its admission wait matched the start-up line, and its counters read
  `admitted 0, dropped 0`: no request reached `Gate::admit_online`. The 9 online trucks of 073315 came from the save load. They were
  mirrored by the exact-id path, which existed before round 44 (only the `ONLINE` tag in the log lines is new).
  `20261205-193212-two-games-garage` FAIL at D (the mirror `waitnew` started after her mirror lines; reordered). It is still
  evidence: admitted 1, `ADD truck 0x020000 (our spawn, entry, ONLINE ...)`, and her exact-id mirror, a complete vehicle 0.00 m from
  his spot. `20261205-193424-two-games-garage` PASS (64 steps, 78 s). The admission line came at 19.2 s, after her CAPS. In D: flags
  `0x0004 -> 0x0C0E`, `ADMITTED (online admitted 1, dropped 0)`, his ADD ... ONLINE, her ADD ... mirrored as LOCAL, and her exact-id
  mirror OK (0.01 m, life 15000). `garage 0`: his admitted 1, announced >= 1; her mirrored >= 1. `vehicle_dump 3`: 24 units, 24
  bound in both games. Saves unchanged, 0 game-server writes, Steam stats guard on in both games.
* Not run: the real garage menu (store / take out), a facility's slot compare, a runtime online request made by the game itself
  (only the dev-shaped one of D), G84's long trip (its own scenario since round 45, below), an older peer. Seen in D: the host's admitted unit has no
  actor (state 0, life -1000, 6 s later). The dev request carries no online handle (a real producer copies one to unit `+0x1C0`),
  so his world holds an unbuilt unit while her LOCAL mirror is a complete truck.

## Round 46 M12 G105: open-world catcher fights shared by life (`two-games-catcher-link`, `boss-probe-catcher`; [coop-session.md](coop-session.md) "Catcher fights after a capture")

* `boss-probe-catcher` (the probe first; one game, complete-100, `bt_probe 33 0` brings the open-world catchers; nolog `[gate]
  OTGC WRITE` added this round). **`20261206-052553-boss-probe-catcher` PASS** (44 steps): three Quads, catcher record type 1
  (so class1 = type + 1 = 2, Quad), life 100 / 100, each entity with a QuadDamage component and a DSCatcherBaseComponent; the
  records were 0 again by +21 s (they retreat by distance: Sam about 177 m away); 0 game-server writes.
* `two-games-catcher-link`: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-catcher-link -SeedSaves
  complete-100 -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`, `ini bt_sync=2`, `ini catcher_link=1`,
  `dev_god 2` on both, both at bt-field-mknot-s; `# covers: bt-catlink bt-catcher`). Legs: A both bring their open-world catchers
  (`catcher_link 3 0`, the game's catcher command 0 without a hook) and dump them (100 / 100). B her pair lines and the measure
  detour going in. C `@guest catcher_link 2 5 3`: three measured test hits (kind 4) applied once each on the host's paired
  catcher (100 -> 95 -> 90 -> 85), the results back to her, her paired catcher following to 85, both dumps at 85 / 100, the host's
  status `applied 3 refused 0 dup 0`, and `nolog unpaired Quad` (the sticky pairing). D `@guest catcher_link 4`: her paired
  catchers told to retreat, a dump with `dismiss 1`, GONE on both sides; nologs: `FAULTED`, `byte check FAILED`, `refused`, `NOT
  retreated`, `[gate] OTGC WRITE`.
* **`20261206-054245-two-games-catcher-link` PASS** (69 steps, 77 s): `byte checks 8/8 ok; measure ok, retreat ok, command ok`
  on both; `pair Quad host 0E001 <-> hers 0E001 (0.0 m apart)` (and 0E002, 0E003); `measure detour on the catcher apply
  0x142A68DA0 in` (0 calls: no real hit in the run); the host's `her hit #1 on quad 0E001 (kind 4 test, 5.0 measured): applied
  (life 100.0 -> 95.0)` through #3 `(90.0 -> 85.0)`; her `follows the host's 0E001: life 100.0 -> 90.0 (his 90%; follow #1)`,
  then `90.0 -> 85.0 (follow #2)`; `her catcher 0E001 told to retreat (catcher_link 4 (test)): the single-target DsNotify
  0x3DC0213F` (and 0E002, 0E003); her dump `dismiss 1` on all three, while the host's catchers, retreating by distance, showed
  `retreat 1 dismiss 0` (so dismiss came only from our call). Real saves unchanged, 0 game-server writes, the Steam stats guard
  on both.
* **`20261206-054022-two-games-catcher-link` FAIL** (an earlier build): the host's record `waitnew` came after a `waitnew` that had
  matched the status line of the same dump tick (fixed: the record first, then a `waitlog` of a line only that dump has); and
  with three catchers in one place the greedy pairing swapped partners each tick, so her lives jumped between 85 and 100 (fixed:
  `KeepPairs`, unit-tested, and the `unpaired` nolog).
* Not run: a real hit of hers through the detour (needs a blood weapon or hematic hit in a hidden run), the automatic retreat
  when the host's catcher ends by itself (only op 4's path ran), a one-sided case (his catcher only; no puppet is built), a
  real capture (a BT catch leading to the catcher).

## Round 47 M13 D3: a real hunt from her body in the host's world (`two-games-bt-sense-hunt`; [coop-session.md](coop-session.md) "A real hunt from her body")

* `two-games-bt-sense-hunt`: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-bt-sense-hunt -SeedSaves
  complete-100 -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`, `ini bt_sync=2`, `@guest ini
  bt_gazer_mirror=0`, `dev_god 2` and `dev_weather 1` on both; `# covers: bt-sense bt-mirror bt-tar`; the bt-field-mknot-s
  place of `two-games-bt-sense`). Setup: `[config] ... bt_sense_hunt=1`, the host's `hunt from her body on`, kCap2BtHunt in
  both games' caps2 (`0x[0-9A-F]*[2367ABEF][0-9A-F]{6}`: that bit's own digit, lesson 9). A control (the host 48 m from gazer
  40AB1A93, the guest far west): nologs for an episode, a HUNT START, `HUNT sent: UP`, her `partner hunt UP`. B she stands
  9.3 m from the gazer, the host 47 m away: `waitnew` the rise, `waitlog` `sensing episode #1` (logged in the rise's own tick),
  `waitnew` `HUNT START #1 ... hm+0x140 0x0 -> 0x<nonzero>`, his `notice: "BTs found`, `bt_sense 0` -> `starts 1`. C she goes
  back west: `waitlog` the fall (it comes inside the goto step) and `episode #1 ended`. D the host at (-957, 58), she at (-973,
  58): `sensing episode #2`, `HUNT START #2` (the 60 s gap held it first), `starts 2`, her status `his hunts at her`; nologs:
  `HUNT START #3`, `FAULTED`, `byte check FAILED`, a bad HGZ, a tar fault.
* **`20261206-112456-two-games-bt-sense-hunt` PASS** (65 steps): `hunt start byte checks 5/5 ok`; A nothing. B `HUNT START #1
  from her body (episode #1): gazer loc 40AB1A93 (field 390B7DE4 bt211_01) found her: it sensed her 5 s in a row (5.2 s, her
  body 9.3 m from it, trigger 20.0 m, you 47.2 m from it); the game's own hunt start FUN_1429B8D60 at her body (-978.0, 58.0,
  485.4) gold 0 arg 0 returned 0x60C07548880, hm+0x140 0x0 -> 0x60C075488A0`, then `hunt #1 from her body: down after 0.3 s
  (hm+0x140 none: the game ended it)`. D `not now: within 60 s of the last hunt start`, then `HUNT START #2 ... (39.2 s, her
  body 13.8 m from it, trigger 20.0 m, you 29.9 m from it) ... hm+0x140 0x0 -> 0x60C0754C0A0` and `down after 0.3 s` again.
  What it proves: the byte-checked start through the game's own function, the guards (control, one per episode, the 60 s gap),
  the info-log line, no fault. What it shows: the game ends that hunt itself at once (its crowd targets his Sam, 16-50 m from
  her body here), so no `HUNT sent: UP` and no tar on her side. Saves unchanged, 0 game-server writes.
* Earlier runs of the same scenario (scenario fixes, no code change): `20261206-111604` FAIL (a `waitnew` missed `sensing
  episode #1`, logged in the rise's own tick; her side DID log `the host's world hunts at your body (#1 ...)` and its
  info-log line, then `down there` 0.2 s later: the kHfHunt relay worked), `20261206-112048` FAIL (leg D put her 21.5 m from
  the gazer: no sensing), `20261206-112245` FAIL (a `waitnew` missed the fall inside the goto step).
* `two-games-bt-sense` now sets `ini bt_sense_hunt=0` (its sensing-only proof); not rerun this round.
* Not run: a hunt that lasts (his Sam within the crowd's reach of her body), her tar from it, a real-save guest (refused:
  unit-tested in `HuntDecide`), an older peer without `kCap2BtHunt`, a hunt start from a FOUND the mirror dropped.

## Round 48 M14 G123: the guest's likes shown on the host (`two-games-like-relay`; [coop-session.md](coop-session.md) "Likes from the guest")

* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-like-relay -SeedSaves complete-100 -GuestSeed profile-only
  -Id like3` (launcherini local-test: a sandboxed guest; `like_relay` at its default 1; no ini lines; both in Central, area 200).
* Legs: the control (both `like_relay=1`, both sides' byte checks ok, her `partner caps` with the kCap2Like bit, matched as one hex
  digit of 8..F in its place, never a fixed-width value; both status lines); A `like_relay 1 1` on the guest (her test like through
  the real outbox and LIKE send): her `sent #1`, his `rx 1 (..., rx #1 from the guest, N ms after she sent it): taken`, `shown #1`
  with ReceivedLike `check 1, queued 1` and the info-log line queued, `pop #1: the counter C + 1 (HUD queue a -> b)`, the
  `[nativeui] post` of the line, two screenshots, `3 s after pop #1: ... (unchanged: presentation only)`; B `like_relay 1 2`: `rx
  2`, `shown #2` with no second ReceivedLike (30 s gap) and no second info-log line, `3 s after pop #2`; both final status lines
  (2 rx, 3 likes shown, 1 ReceivedLike, 1 info-log line, `counter after the pop: 2 unchanged, 0 changed`; hers 2 sent, 3 likes);
  nologs for `FAULT|FAILED|NOT|CHANGED| OFF` on both and for any `[like] rx` on the guest. Each pop and its 3 s check carry `#n`, so
  B's lines cannot be matched by A's.
* **`20261206-131847-two-games-like-relay` PASS** (50 steps, 73 s): `rx 1 (id 0x48C00001, her test like, rx #1 from the guest, 23 ms
  after she sent it): taken`; `shown #1: 1 like(s) from your partner (test): the like counter pop queued; Sam's ReceivedLike:
  situation 0 ReceivedLike hash 0x3440E578: check 1, queued 1; the info-log line queued`; `pop #1: the counter 476762 + 1 (HUD queue
  0 -> 1, settings value 15)`; `3 s after pop #1: the likes manager's counter 476762 (unchanged: presentation only), the HUD queue 1
  -> 1`; `rx 2 (..., 10 ms after she sent it)`, `pop #2: the counter 476762 + 2 (HUD queue 1 -> 2)`, `3 s after pop #2: ... 476762
  (unchanged ...)`. Screenshots: 01 Sam's "Feels good." (his ReceivedLike line), 02 the info-log line and the game's own like
  counter at the lower right with `+1` over 476762, 03 (right after pop #2) the info-log line. The HUD queue still at 1 / 2 after 3 s
  is the widget still showing: `0x143093B50` steps a read index (`+0x424`) through the records and `0x143087190` clears the queue
  once it reaches the count. Saves unchanged, 0 game-server writes, Steam stats guard on for both games.
* Earlier runs: `20261206-131535` FAIL (the guest's first status line was logged before its `waitnew` opened: now a `waitlog` with
  her line's own content), `20261206-131716` FAIL (only `rx 1`: her send time was never set, `-1 ms after she sent it`; LIKE now
  carries it, and an unknown time reads `her send time unknown here`).
* Not run: a real like of hers through the gate's drop (her game gives no like to the host's mirrored structures, which are her
  own in her world; a like reaches the drop only for another player's structure, which a two-game local run has none of: the read
  path is byte-checked, not run), a full HUD queue, an older peer without `kCap2Like`, `like_relay=0` on one side, two PCs.
* G117 (pickups): no run. Nothing built (docs/coop-session.md "Pickups (G117 ...)": the collected state is not decoded and no seed
  has a known crystal cluster).

## Round 48 M14 G24 + G25: the sealed save transfer, the guest pin, log redaction (`two-games-link-seal`; [coop-session.md](coop-session.md) "Link security and Steam invites")

* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-link-seal -SeedSaves complete-100 -GuestSeed profile-only
  -Id seal1` (launcherini local-test: the launcher's Local test files as they are, UDP on 127.0.0.1, host_save=1; no ini lines;
  area 200).
* Legs: both games' redaction sample line read back masked (`a SteamID 7656119XXXXXX7930 and a public address 203.0.x.x`) and the
  `[config] pin_guest=1 log_redact=1 steam_invite=1` line; both `UDP: the save transfer (channel 4) is sealed with AES-256-GCM`
  lines; CONNECTED on both (the loopback peer shown in full: redaction keeps loopback and private addresses); both `channel 4 ...
  sealed with AES-256-GCM (CNG) for session N: keys fresh for this session`; the host's `first sealed message sent` and the
  guest's `first sealed message opened`; then the transfer as before (her `received ... sha256 equal, checkpoint.dat valid`, his
  `xfer ... sent completely`), her `in the world after`, his world ready, a screenshot, both status lines; nologs on both games for
  `did not open`, `could not be sealed`, `the seal did not start` and any full SteamID64 (`7656119` + 10 digits).
* **`20261206-135440-two-games-link-seal` PASS** (33 steps, 198 s): the seal started on both games for the session; the host's
  1762768 B save went in 1792 sealed chunks (984 B each at most, 24 B of seal each) in 4.9 s, her sha256 equal; the redaction
  sample masked on both; no full SteamID in either log. Saves unchanged, 0 game-server writes, Steam stats guard on for both games.
* Unit tests: `st_link_security_tests` (145 checks: AES-256-GCM vectors TC13-16, the channel seal (nonce per direction,
  counter order, replay and tag refusals), the key schedule, the pin, redaction, the invite rules) and `st_launcher_core_tests`
  (join-request.txt and the Join tab).
* Not run (two PCs, the user's hardware): the Steam pin (a second account refused with REJECT pinned), the rich presence on a
  friend's list, Steam Join Game with the game closed (the command line to the launcher's Join tab) and with it running (337).

## Round 48 M14 G115: the host's clock of day (`two-games-time-sync`; [coop-session.md](coop-session.md) "The host's clock of day")

* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-time-sync -SeedSaves complete-100 -GuestSeed profile-only
  -Id round48-time` (launcherini local-test: a sandboxed guest; `time_sync` and `bt_sync` at their defaults; no ini lines).
* Legs: A the link (WXCLK sent to a guest who takes it, her first WXCLK, no `NOT sent`, no bad message); B the host sets 04:45
  (`set_time_of_day 4.75`; the seed starts at 12:00, cycle off): her step (either way: the seed decides), her check 1.5 s later; C
  04:15 (a step back: the hours written, `day N -> N`); E 05:00 (a step forward through SetTimeOfDay); F `freeze_time 1` on the
  host (his cycle on): hers follows, his rate is measured, her `in step` line with both clocks running; D her own
  `set_time_of_day 12` refused (the weather reason, bt_weather=2 being the default), no step FAILED, no check NO, both 60 s
  status lines. Each leg's times are odd on purpose (04:4x, 04:1x, 05:0x appear in no line before their set), and each step is
  read with `waitnew` opened by the host's action.
* **`20261206-124739-two-games-time-sync` PASS** (44 steps): B `step #1 back: here 12:00 (12.000 h) -> the host's 04:45`, `check
  #1: here 4.750 h, the host 4.750 h, drift +0.000 h, 1.7 s after the host's change #1: within 0.05 h in 5 s: yes`; C `step #2 back
  ... (back; day 1 -> 1)`, check 1.6 s after, drift +0.000 h; E `step #3 forward: here 04:15 -> the host's 05:00`, check 1.6 s
  after, drift +0.000 h; the host's set to an earlier hour moved HIS day on (SetTimeOfDay's own rule), and hers followed 3 s later
  (`day #1: her day counter 0 -> the host's 1`, `day #2: 1 -> 2`); F `his day/night cycle on; WXCLK at once`, hers on 0.4 s later
  (`her own off kept`), `his clock runs at 0.01301 h/s (46.8 game minutes per real minute)`, `in step #2: here 5.065 h day 2, the
  host 5.061 h day 2, drift -0.004 h (... the last one 11.3 s ago; her cycle on, his on)`; the 60 s status: `steps 3 (fwd 1 back 2
  fail 0), days 2, checks 3 ok 3; cycle 1`, no step between 45 s and 74 s with both clocks running (0.3 h). Saves unchanged, 0
  game-server writes, Steam stats guard on for both games.
* Earlier runs: `20261206-123903` PASS (the first build: A-E only, no day following; it showed the days apart: the host at day 2,
  hers 0), `20261206-124459` FAIL (F's first build: her check after the cycle-on catch-up step was read against the host's old
  change, `11.7 s after ... NO`: a step now answers each host change once, later ones are drift steps; the host also sends a cycle
  change at once now).
* Not run: the 10-minute drift soak, a mission's own time set or a rest on the host, a guest on her own real save (compare only),
  an older peer without `kCap2Time`, two PCs.

## Round 48 (the M13 D3 carry-over): the hunt from her body lasts (`two-games-bt-sense-hunt` extended; [coop-session.md](coop-session.md) "A real hunt from her body", the hold)

* `two-games-bt-sense-hunt` (same command and setup as round 47) now also checks `hunt hold on (bt_sense_hunt_hold=1)`, adds
  guest nologs in the control (`tar: record in`, `the host's world hunts at your body`) and in B, after `HUNT START #1`:
  `waitlog` the crowd listed (`kind [012], target actor 0x.. (type 0: the player)`) and `HOLD on at +t s ... -> 0x1FFFFF`
  (both logged in the start's own tick: the control's nologs say no hunt came before), a nolog `started and ended by the game`,
  `waitnew` `it has lasted [3-9].[0-9] s (held round her body)` and his `notice: "BTs found`; her `the host's world hunts at
  your body (#1:` and `notice: "BTs in .*'s world found you"`, `partner hunt UP`, `tar: record in ... (episode 1)`; `waitnew`
  his watch line `+([5-9]|[1-9][0-9]).[0-9] s up ...; hold on` and her `tar: +([6-9]|[1-9][0-9]).[0-9] s: Sam inside`; nologs:
  his `down after`, `HUNT sent: CLEAR (episode 1,`, her `partner hunt CLEAR (episode 1,`; `bt_sense 0` -> `lasted 3 s 1,
  short 0; hold on (checks ok): holds 1, let go 0, dropped 0, fail 0, held now`. C: `HOLD off after t s (she left the crowd's
  reach|her pose is over 3 s old)` with the player id written back, `down after t s (hm+0x140 none: the game ended it; after
  the hold let go)`, her CLEAR, the fall, the episode's end. D: `HUNT START #2`, `HOLD on`, `it has lasted`, `+5 s up ...; hold
  on`, her `(#2:`, `bt_sense 0` -> `lasted 3 s 2, short 0; hold on (checks ok): holds 2`. Nologs: a failed HOLD write, a release
  `NOT written back`.
* **`20261206-120809-two-games-bt-sense-hunt` PASS** (88 steps, 246 s): `hunt hold byte checks 9/9 ok`; B `HUNT START #1`
  (her body 9.1 m from the gazer, he 46.7 m from it), `its crowd listed at +0.00 s: kind 0, target actor 0x0 (type 0: the
  player), radius 3.0 m`, `HOLD on at +0.00 s`, the watch lines `+1.0 / +2.1 / +3.1 / +4.1 / +9.2 s up ... target 0x1FFFFF,
  +0x228 0; hold on` (radius 3 -> 12.5 -> 15 m, members 1 then 0, he 55.1 m from its centre), `it has lasted 3.1 s (held round
  her body)`, `BTs found your partner`; her side `partner hunt UP at (-978.0 58.0 485.4) r 3 m`, `tar: record in (hm+0xD0 1/10)
  ... (episode 1)`, the record growing to r 14.1 m, `Sam in it (+0x844 0.507 after 5.4 s)`, `+12.3 s: Sam inside yes ... +0x844
  0.985`, `the host's world hunts at your body (#1: ...)` and `BTs in the host's world found you`. C `HOLD off after 13.2 s (she
  left the crowd's reach): its crowd's target 0x1FFFFF -> 0x0 (the player id, as the game wrote it)`, `down after 13.3 s
  (...; after the hold let go)` 0.14 s later, `HUNT sent: CLEAR (episode 1, 13.3 s)`, her `partner hunt CLEAR (episode 1, 13.3
  s)` and `record out ... 13.3 s in; +0x844 max inside 0.989`. D `HUNT START #2` (he 16.2 m from her body), kind 1, `HOLD on at
  +0.00 s`, radius 3 -> 30 m, `+14.4 s up ...; hold on` when the run ended; `holds 2, let go 1, dropped 0, fail 0, held now`.
  Saves unchanged, 0 game-server writes, the Steam stats guard on (host and guest). Every passing step's line was read
  against its cause's time.
* `two-games-bt-sense` rerun with this build: **`20261206-121135-two-games-bt-sense` PASS** (75 steps; `bt_sense_hunt=0`: the
  hunt and the hold never run, `hold on (checks not run)`); saves unchanged, 0 game-server writes, the Steam stats guard on.
* Not run: the game ending a held hunt by its other rules (the plain crowds' gazer query 0x80001, members), his Sam inside a
  held crowd (its player-only steps are skipped while held), a gold crowd, the 2 min cap, a link drop / bt_sync 0 while held,
  a real-save guest, an older peer.

## Round 48 M14 G121 + G122 + G124 + G129: the partner's activity, the tag's gates, the lift, the name in her subtitles, doubles (`presence-echo`, `two-games-presence`; [coop-session.md](coop-session.md) "Partner activity, the tag's gates, lifts and doubles")

* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios presence-echo -SeedSaves complete-100 -Id presence-echo` (echo,
  partner `sam`, player name `Tag テスト`, `voice_sync=1`, `voice_subtitles=1`). Legs: A the tag's label with CJK glyphs (the
  game's Japanese font merged, screenshot 01); C photo mode (DPAD_UP): `[tags] photo mode ON`, `our activity: photo mode (..., code
  6)` and `[tags] hidden: photo mode` on the same tick (a `waitlog`, not a `waitnew`), screenshot 03, B out (`untilnew`); D START ->
  `our activity: map (..., code 3)`, screenshot 04, A for the game's "new ranked event" box on a first START, B out (`untilnew`); E
  `voice_sync 1 700` -> `[pvoice] subtitle with the partner's name: "Tag テスト: ..."`, screenshot 05. The weapon selector is not
  driven (RB held did not open it in the knot cities; unit-tested only).
* **`20261206-152013-presence-echo` PASS** (51 steps, 75 s): `[tags] the game's Japanese font 'SSTJpPro Regular' (7170 glyphs,
  read from the installed game in 109 ms, memory only) merged into the tag font`; `[tags] photo mode read from [0x147BFCFC0]+0x10 (2
  byte checks ok)`; `photo mode ON` -> `our activity: photo mode (sent to the partner on the poses, code 6)` -> `hidden: photo mode`,
  `photo mode off` 2.2 s later; `our activity: map (..., code 3)`; `subtitle with the partner's name: "Tag テスト: ...got it
  tough!?" (#1)`. Screenshots: 01 the tag `Tag テスト` in Japanese glyphs, 03 photo mode with no tag, 04 the map, 05 the line in the
  game's own subtitles with the name before it.
* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-presence -SeedSaves complete-100 -GuestSeed profile-only
  -Id presence` (launcherini local-test: the launcher's own files, her `voice_sync=1 voice_subtitles=1` from them; partners `sam` /
  `fragile_suit`). Legs: A his START / map / cargo menu -> her `partner activity: <name> (on its live poses|its keepalive) (#n)` and
  `playing`; B his voice line -> her `subtitle with the partner's name: "Host: ..."` (Local test has no player names: the tag's
  "Host"); C on his game `npc_double 2` (scan), `0` (guard off, entries 0), `1 10` (test double 10 m: guard on, her body the porter
  body, screenshot h03), `1 -1` (guard off 5 s later, `fragile_suit` back, h04; an `untilnew` on the status, not an old line); D he
  walks onto the South Knot terminal's pad and holds B: his `[room] this player is in the private room ... hidden poses`, her
  `[room] partner in the private room (visit #1): its body is taken away` and the body removed; her screenshots g09-g16. Nologs on
  his game only: `[double] status: .*faults [1-9]`, `guard on \(#2\)` (the hologram stack must not count; her log is not
  checked for them); on both: any game-server write (`[gate] OTGC WRITE`).
* **`20261206-151738-two-games-presence` PASS** (93 steps, 140 s): hers `partner activity: map (on its live poses) (#3)`, `cargo
  menu (#4)`, `map (its keepalive) (#5)`, `playing (#6)`; `subtitle with the partner's name: "Host: ...got it tough!?" (#1)`; his
  `[double] guard on (#1): a story NPC of the partner's character ('fgl') 10.0 m from the partner body: (test double, action
  npc_double 1) ...; the partner shows as the porter body meanwhile`, `guard off after 9.1 s: no 'fgl' within 40 m for 5 s; the
  partner's own body comes back`; his room from the B press (88.3 s), hers `partner in the private room: body removed (hidden poses
  for 0.2 s)`, `teardown ... entity removed`, the info-log line `The host is in the private room`. Screenshots: h03 her body as the
  porter, h04 her Fragile body back, g01 his START, g02 the subtitle `Host: ...`, g09 him on the pad, g10-g14 the lift going down
  (no body below the floor, no tag), g15-g16 the pad empty. Saves unchanged, 0 game-server writes, Steam stats guard on (0
  SetAchievement) for both games.
* Earlier runs: `20261206-144321`, `144444` (photo mode also sets SystemPause: photo now dominates the code and the tag's own gate
  runs before the stop mask's), `145255`, `145431`, `145621` (the map's first START box; the photo wait moved after the world was
  in), `150140`, `150333`, `150559` (the subtitle showed boxes: the game's text is UTF-8, the encoder rewritten), `150852`,
  `151055` (a false guard on at the Mountain Knot terminal: its stack of hidden character holograms; now only a shown entity
  counts, never the mod's own hologram or its parts), `151245`, `151446` (a `nolog` on `fault` matched `faults 0`; old lines
  matched by `until`) all FAIL; `150005` PASS on an earlier build.
* Not run: the weapon selector (RB held did not open it at the Mountain Knot or the South Knot pad), the lift hold coming up (no
  scripted room exit), facility gates (not built), a real story NPC double in gameplay (no seed with Fragile in gameplay known; the
  guard proven with the test double), a Japanese game (its translated notices), Korean / Chinese / Arabic names,
  `partner_activity_notice=1` (30 s), two PCs.

## Round 48 M14 G120 + G128 + G86: the partner's look, the skeleton's light, the host's scan on her screen (`look-probe-echo`, `two-games-look`; [coop-session.md](coop-session.md) "The partner's look: dirt, wet, the skeleton's light")

* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios look-probe-echo -SeedSaves complete-100 -Id round48-look-probe`
  (echo, a real Sam partner body 0.5 s late, 1.5 m aside; `odradek_probe=1`). Legs: A dry, `look_sync 1` (the probe: paint
  object, every shader variable of Sam and the partner body), shot 01; B heavy timefall (`dev_weather 2`) 45 s, shots 02 / 02b,
  the probe again; C `look_sync 2 0` (our suit battery 0), the probe, shot 03, back to full; D a test partner scan 25 m ahead
  (`odra 5 25`), shots 10-*.
* **`20261206-154536-look-probe-echo` PASS:** `[plook] solo: look_sync=1; byte checks: the look reads ok`; `probe: Sam ..., paint
  object ... (DSPlayerPaintEffectComponent): blood 0.0000, mud 0.0000, tar 0.0000; battery 1700.0 / 1700.0`; 100 shader variables
  on Sam (the wear 0x32D5AE44 on all parts, the skeleton's light parts); in the rain both bodies wet alike (shot 02: the wetness is
  global, nothing to send); battery 0 -> the gauge entry follows, the game's own skeleton light stays lit within 4 s.
  Earlier: `20261206-154430` (dev_goto refused while the game was still loading: the goto moved after the "player moved" step).
* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-look -SeedSaves complete-100 -GuestSeed profile-only
  -Id round48-look` (launcherini local-test; partners `sam` / `fragile_suit`, both with a speed skeleton). Legs: A both looks
  arrive and are put on (lit, read back yes), shot 01; B her `look_sync 4 0` (test: her lights sent at intensity 0) -> his
  carrier DARK, read back yes, shot 02, `look_sync 4 -1` -> lit again, shot 02b; C her `look_sync 2 0` -> her LOOK 0 % and his rx
  0 %, both status lines, back to full; D his `odra 2` -> her `partner scan shown`, her shots 09-12. Nologs on both: `[look]
  ... FAULTED`, `[plook] ... NOT set`. The caps step matches one bit (`caps2 0x[0-9A-F]*[13579BDF][0-9A-F]{7}\)`, kCap2Look
  0x10000000), not a fixed width.
* **`20261206-161536-two-games-look` PASS** (73 steps, 100 s): his `the partner's look on the exo carrier ... (a new apply #2): 8
  variable(s) set; read back yes; ... skeleton light lit`, hers `on the body ... (a new apply #1): 8 variable(s) set; read back
  yes`; her test -> his `rx #12: ... skeleton light DARK: part 33 (0.025 0.700 0.500) x 0.0 ... (test)` and `apply #7: 7
  variable(s) set; read back yes; ... DARK`; her battery -> his `rx #14: battery 0.0 % (gauge 0.0)`; his status `sent 15 (0 test,
  0 not sent), rx 17 (1 test); carrier: 10 applies (0 failed), read back ok 10 / bad 0`; hers `body: 3 applies (0 failed), read
  back ok 3 / bad 0`; her `[odra] partner scan shown origin=-1216.08 292.42 362.36 seq=1 mode=full steps=0x7F dist=5.3 m`.
  Screenshots: 01 / 02 / 02b her skeleton's teal hip and knee glow lit / off / lit on his screen (small at this distance; a crop
  shows it); her 10-12 his scan's wave, ground dots and footprint marks drawn by her own game (no cargo or BT in reach, so no
  such marks). His own light blue (0.010 0.100 1.000), hers teal (0.025 0.700 0.500): the game's own colours go across. Saves
  unchanged, 0 game-server writes, the Steam stats guard on (both games).
* Earlier runs: `20261206-160051` (the first two-game run: steps up to C passed, the battery step expected the wrong value),
  `160350` (the game did not reach the world: a start flake), `161017` and `161215` (two `waitnew` steps opened after the line
  they waited for: the op logs and the next tick sends 15-50 ms later; the lines that exist only after the op are now
  `waitlog`).
* **Not run:** a real drained skeleton (her game kept its light lit at battery 0), a broken skeleton, snow (no trench is built),
  paint on the partner (logged only), the glide and the hologram device (not built).

## Round 48: M14 review fixes (`two-games-like-relay`, `two-games-link-seal` reruns)

* Fixes: the mod's log redaction masks every individual SteamID64 (`(id >> 32) == 0x01100001`, so `765612...` accounts too; unit
  cases in `st_link_security_tests`, 151 checks); the whole-mod emergency stop clears the Steam rich presence (`invite::EmergencyStop`);
  the guest's like read reports only each key's growth (`likerules::NewLikes`, `st_like_rules_tests` 192 checks: 5 then 0 for the
  same key at given 5 / in flight 0, then given 6 / in flight 1). Docs: the two G120 commands above had a TAB for `\t`; the
  presence section's `[double]` nologs are his game's only.
* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-like-relay -SeedSaves complete-100 -GuestSeed profile-only
  -Id m14r-fix`: **`20261206-172156-two-games-like-relay` PASS** (50 steps, 75 s; her read path's byte checks ok, `sent #1` 1 like,
  `sent #2` 2 likes, shown on the host; the test op does not pass `NoteGameLike`, so the new per-key table is proven by the unit
  test only).
* `... -Scenarios two-games-link-seal ... -Id m14r-fix`: **`20261206-172308-two-games-link-seal` PASS** (33 steps, 58 s; the
  redaction sample masked on both games, no full SteamID64 in either mod log; the game's own stdout still prints its breakpad
  `Caching Steam ID` line, not the mod's).
* Not run: the emergency stop's presence take-down (the Steam transport and a forced tick fault), a real like of hers through
  the gate's drop, a `765612...` account's log (unit-tested only).

## Round 48 M14 G126: the difficulty between the two games (`two-games-settings`; [coop-session.md](coop-session.md) "Difficulty between the two games")

* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-settings -SeedSaves complete-100 -GuestSeed profile-only
  -Id round48-settings` (launcherini local-test; `settings_match=1`, `difficulty_follow=0`, the defaults). The test op
  `settings_match 1 <d>` stands in for the options menu (it writes the profile byte the menu writes; both profiles are scratch copies
  in a hidden run). Legs: 0 both on Easy (the guest first), both status lines `compare the same`; A the guest to Hard -> both
  `MISMATCH`, one info-log line on each game (`mismatch line #1 queued`, the `[nativeui] post`), shots 01; B the guest back to Easy
  -> `the same`, `match again (no line posted)`; C the opt-in follow (`settings_match 2 1` on the guest): the host to Very Easy ->
  her follow #1, her own change to Hard set back (follow #2), follow off -> her own Easy back; D both back to their own values
  (`-3`). The caps steps match one bit (`caps2 0x[0-9A-F]*[2367ABEF][0-9A-F]{7}\)`, kCap2Settings 0x20000000), not a fixed width.
* **`20261206-164534-two-games-settings` PASS** (95 steps, 85 s): both profiles start at Very Hard (profile byte 4); caps2 his
  0x377FFFDF, hers 0x3F7FFBDF (both with 0x20000000); the guest sets Hard, his compare `ours Easy, the partner's Hard: MISMATCH`,
  his line #1 posted after the 3 s hold, hers at once after hers; the shots show the whole line in the game's own info log: his
  "Difficulty differs: you play on Easy, your partner on Hard. Shared fights use each game's own setting.", hers "... you play on
  Hard, the host on Easy. ...". Her `difficulty follow #1: Easy -> Very Easy (the host's); read back yes`, `#2: Hard -> Very Easy`,
  `follow stopped (settings_match 2 0): her own Easy back`; final status on both `info-log lines 1 queued, 0 not`, hers `follow off
  (2 write(s), 0 failed)`: the passing mismatches of leg 0 and of the follow's round trip posted nothing. Saves unchanged, 0
  game-server writes, the Steam stats guard on (both games), the online gate on for both.
* Earlier: `20261206-164251` (passed before the 3 s hold was added; its leg-0 passing mismatch would have posted a line on a slower
  run, so the hold went in and the run was repeated; its screenshots caught the line mid-typing, hence the `wait 1500`).
* Not run: the options menu itself (the test op writes the same byte), two PCs, a forced difficulty (`+0x614` never seen set).

## Round 47 M13 F0: review fixes (the catcher area gate, the boss tar's end, `boss_hits_lethal`'s default)

* The catcher pass compares his CATCH places with hers only in the same area (`AreaMatchOf`, `PickPuppetsIn`, `KeepPairsIn`; boss_sync's
  link mode too); the boss tar ends with its view (`BossTarHolds`: expired, replaced, a load) and boss_puppet sends its CLEAR when it
  stops feeding. Unit tests: st_bt_catlink_rules_tests (TestArea), st_bt_tar_tests (TestBossTarHolds).
* `two-games-catcher-puppet` gained two guest nologs: no puppet removed and no pair ended for an area mismatch (`removed: the
  host('s area is unknown| is in another area)`, `unpaired .*\(the host('s area is unknown| is in another area)\)`): both games
  stand at bt-field-mknot-s all through.
* **`20261206-094818-two-games-catcher-puppet` PASS** (77 steps, 0 failed, 88 s): census, the puppet shown 177 m from her and removed
  when hers came near, her test hits applied, the pair, the retreat, as before; no area-mismatch line. Saves unchanged, 0 game-server
  writes, the Steam stats guard on both.
* **`20261206-094951-two-games-boss-puppet-story` PASS** (134 steps, 0 failed, 152 s): the tar mirror UP (episode 57344) and its
  CLEAR on the fistfight as before; no "boss tar: down" (no spurious expiry). Saves unchanged, 0 game-server writes, the guard on both.
* Not run: an area mismatch with a live catcher (the guest in another area while his catchers stand: unit-tested only), the boss
  tar's expiry or load clear in a live run (the feed always ended with its CLEAR here).
* `boss_hits_lethal` is 1 by default since 2026-12-06 (the user's decision); the G110 / G114 lines below now say so.

## Round 47 M13 D2: her hit finishes his catcher (`two-games-catcher-finish`, `boss-catcher-finish`; [coop-session.md](coop-session.md) "Her hit may finish his catcher")

* The user decided (2026-12-06): `catcher_link=1` and `boss_hits_lethal=1` by default. With lethal, a hit that would end the
  host's catcher writes 0.01 and the host hands one real hematic DamageInfo (0x168, no owner) to it through the game's OnHit, so
  the game's own apply 0x142A68DA0 ends it (its killed flag, death action and DEFEAT).
* `two-games-catcher-finish` (new): `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-catcher-finish
  -SeedSaves complete-100 -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`, no catcher_link or lethal ini
  line). A the defaults from the launcher ini. B the pair and the measure detour. C two REAL game hits in her world
  (`@guest catcher_link 6 360 1`: a DamageInfo through her game's OnHit, not her weapon), measured with their attack and relayed
  (kind 3), applied on the host once. D her test hits of 25 to 0.01, the host's game hit, FINISHED, the host's DEFEAT, her
  partner DEFEAT, her pair's end; op 0's finishes lines in both games.
* **`20261206-104925-two-games-catcher-finish` PASS** (66 steps, 98 s). Re-read against the times: her real hit #1 measured
  4.17 (attack 0x168, her life 100.0 kept) at guest 43.89 s, the host's `(kind 3 her hit, attack 0x168, 4.2 measured): applied
  (life 100.0 -> 95.8)` at host 50.56 s (guest clock ~6.7 s behind); her finishes line: real test hits 2, detour calls 2,
  measured 2 relayed 2. Her test hit #6: `applied (life 16.7 -> 0.0) (boss_hits_lethal=1: ...)` at 53.171, the game hit
  (attack 0x168, 100) at 53.171, `FINISHED by the game's own apply (life 0.00 after 1 game hit(s), 34 ms; her hit #6)` at 53.187;
  the game's own `notify id 0000E001 hash 0x4C8F5A9D (DEFEAT)` and `DEFEAT key 0000E001 Quad (lion) ... hp 0%` at 63.812 (10.6 s
  later: the death action's anim event; the other two Quads went GONE by themselves at 61.3 / 62.1 s); her `partner catcher: Quad
  (lion) DEFEAT (key 0000E001 ...)` at guest 57.2 s (~host 63.9 s), her `unpaired Quad host 0E001 <-> hers 0E001 (hers is gone)`
  at guest 53.39 s (~host 60.1 s, after the finish). Host finishes: started 1, done 1, gone 0, spent 0, game hits 1 (not delivered
  0). Saves unchanged, 0 game-server writes, the Steam stats guard on in both games.
* Development run: `20261206-104549-two-games-catcher-finish` FAIL: her real hits reached the detour but did no damage (the owner
  was her Sam 177 m away: the blast falloff of FUN_14298C7E0). Fixed with no owner in `catcher_link 6` and in the host's finish.
* `boss-catcher-finish` (new, solo, `ini dev_tools=1`, `ini enemy_hits=1`): `20261206-104248` FAIL only at the optional DEFEAT
  notify step (that notify hook is a two-game hook, not in solo; the step is dropped since); every finish step passed there (the
  4th test apply 25 -> 0.0 "it ends it", the game hit, FINISHED in 67 ms, 0E001 at 0/100 in the census then out of it by 34.3 s, finishes started 1 done 1; saves
  unchanged, 0 writes, the stats guard on). An earlier run failed at once on "hits OFF: enemy_hits=0" (solo needs the key). Not
  rerun after the step was dropped (lean testing).
* Unit tests: st_bt_catlink_rules_tests 321 checks (`TestFinish`: `HostPlanOf`, `FinishNext`, `FinishAttackOf`, the gate's
  `finishing` / `finish_spent`, `TitanGameHitDue`; `TestHost`'s lethal life 0.01 now applied).
* Not run: a blood grenade or a blood bullet thrown by her own Sam (no op throws one), the Titan game hit (no seed reaches a
  Titan), any story catcher.

## Round 47 M13 D1: she kills every enemy (`two-games-enemy-own-lethal`, `two-games-enemy-own-lethal-off`; [enemy-sync.md](enemy-sync.md) 35.4)

* The user decided (2026-12-06): `enemy_hits_lethal=1` by default. Her lethal HIT on a host-owned Demens: `two-games-enemy-corpse`
  **`20261206-085122` PASS**. Her kill of a MULE she owns carried to the host as dead (k 3), his corpse, her corpse mirrored as his
  only once his is dead: **`20261206-101234-two-games-enemy-own-lethal` PASS**. The opt-out (`enemy_hits_lethal=0`): her lethal
  hits on her owned MULE dropped, nothing carried: **`20261206-101527-two-games-enemy-own-lethal-off` PASS**. Saves unchanged, 0
  game-server writes, the Steam stats guard on in all three.
* Unit tests: st_enemy_rules_tests (`TestLethalRounds`: the defaults and the opt-outs together, `HerDeadSticky`,
  `HerCorpseRefused` with `CorpseEntry`).
* Not run: a real weapon kill (no op equips a lethal weapon on her; her seed's pad rifle is the non-lethal one), the stagger
  opt-in. Seen once and not again: her game thread stopped in a 464 m teleport's load while she owned a camp with her corpse
  (`20261206-100320`; cause unknown).

## Round 47 M13 G112 + G113: story content, rematches, the post-game return (`two-games-postgame-follow`, `two-games-rematch-content`; [coop-session.md](coop-session.md) "Story content and rematches")

* `two-games-postgame-follow` (new, covers `section-content story-follow host-save`): `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1
  -Scenarios two-games-postgame-follow -SeedSaves story-pack -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`).
  Story point 13. The host's stand-in staff roll `section_content 2 1` (`the staff roll started (roll #1) (the test stand-in)`),
  its status, `section_content 2 0` (`the staff roll ended (roll #1)`), then `post-game return #1 (5.0 s ...)`, coop_session's
  `story follow: post-game return (...): armed whatever the story`, the follow save (`request 1`, `autosaveN has the new story`,
  `done`), `story follow offer (autosaveN, post-game return): load #n`, her `story follow verified` and `teleport to the host`, and
  the status `1 return(s)`. Nologs: a second request, `given up`, notices on the guest.
* **`20261206-092009-two-games-postgame-follow` PASS** (58 steps, 0 failed, 92 s): the roll started at 40.5 s and ended at 44.3 s;
  the return came at 49.3 s (5.0 s after); the follow save asked at 52.3 s and `autosave0` was done after 3.1 s; offer `load #2`;
  she verified at 59.5 s (her clock) and was teleported. Saves unchanged, 0 game-server writes, 0 SetAchievement calls. Evidence
  (FAIL): `091637` (the status reply was cut at 160 characters; the full line is now logged) and `091831` (the offer regex).
* `two-games-rematch-content` (new, covers `section-content enemies story section-follow`): `pwsh -NoProfile -File
  tools\testenv\Run-Batch.ps1 -Scenarios two-games-rematch-content -SeedSaves story-pack -GuestSeed profile-only -Id <id>` (two
  games, `launcherini local-test`, the guest `section_intro_link=0 section_follow=0`). Story point 14. Both games' catalogue row for
  20615 (`co-op path here: puppet`) and the guest's `mission id 60 is not catalogued`. The host jumps to area 600 at b01 (she stays)
  and starts 20615 (`story_order_id 1 20615`). Then the host's `your rematch started: id 20615 ...`, her `the host's rematch started:
  ...`, her `notice #1: "... started the Higgs rematch (20615): you see the boss there and your hits count" (queued for the info
  log)`, `[nativeui] post: ...` and her status `in progress: 20615 (1 starts, 0 ends); notices 1 (1 queued)`. Nologs: `notice #2`,
  `not posted`, a baseline `in progress (at the first read)` on either game, her area jump to 600.
* **`20261206-092817-two-games-rematch-content` PASS** (51 steps, 0 failed, 88 s): the order started on the host at 76 s; her edge
  came 0.1 s after her `Order undertaken: "Elimination: Higgs."` line, and her notice was posted 4.0 s later (ring 4 -> 5, the HUD's
  suppression 0x0). Saves unchanged, 0 SetAchievement calls. Her screenshot `01-guest-notice` shows the order line and the new row
  still drawing. Evidence (FAIL) `20261206-092310`: she had followed him into the fight, so the game's HUD held her line
  (suppression reason 6) and dropped it after 15 s. Fixed: the line waits 4 s and is not posted in his synced fight.

## Round 47 M13 G111: war-section gimmicks (`two-games-war-gimmicks-ww1`; [coop-session.md](coop-session.md) "War-section gimmicks")

* `two-games-war-gimmicks-ww1` (new, covers `war-gimmicks`): `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios
  two-games-war-gimmicks-ww1 -SeedSaves story-pack -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`: the
  launcher's Local test files, `war_gimmicks` and `throw_sync` at their default 1). The host loads story point 13, starts Order 39
  (`story_order 1 39`) and jumps into WW1 (`story_area 500`); the guest follows by section follow; both skip their intro. Required:
  both census lines with launchers, her `her launchers frozen in WW1 (entry #1; the host is in WW1 too)`, natural shelling (the
  host's `war shell #n: a DSMortarShell from launcher N ...: tracked, sent to the guest`, her `the host's #n began: war shell`,
  `prop 'w_grenade' ... shown`, `ended`), the host's test burst `action war_gimmicks 1 4 380` (`test burst fire #1..#4 ... fired`,
  his `(the test burst's)` shells sent), her test burst (`held, no shell made in this world` x4), her status `fires 0, held n`,
  then `story_area -1`: `stay frozen ... held` while she follows, `her launchers released: not frozen (not in a war section)`,
  `out of WW1`. Nologs: her `launcher fire #` / `a launcher fired in her world`, `[war] byte check FAILED`, `NOT watched`, bad THR1.
* **`20261206-084847-two-games-war-gimmicks-ww1` PASS** (94 steps, 0 failed, 219 s): both censuses `launchers 37 (enabled 7,
  bursting 0, aimed at this Sam 0), airplanes 13, fixed guns 3` 20 s after the jump; her launchers frozen at 47.4 s (entry #1); her
  status `fires 0, held 5` (natural: her 7 enabled launchers tried 5 times and made nothing), after her test burst on launcher 22000
  (40 m, mode 1) `held` x4 and `fires 0, held 13`; the host's status `fires 8` then `fires 17`, his test burst on launcher 22009 (40
  m) `fired` x4, 16 numbered `war shell #n: a DSMortarShell from launcher 220xx ... sent to the guest` (logged at most one per 2 s,
  the burst's always); she drew them (`the host's #1 began: war shell` at 71.3 s, `prop 'w_grenade' loading ... a stand-in`, shown,
  ended, 21 began/ended lines). After `story_area -1`: `stay frozen in WW1: ... held` at 123.0 s, `released: not frozen (not in a
  war section) (area 100)` at 125.3 s. Her world made no DSShell. Real saves unchanged, 0 game-server writes, 0 Steam stat writes,
  the Steam stats guard and the online gate on in both games.
* FAILs of this round (scenario versions; all three: saves unchanged, 0 game-server writes): `20261206-083619` (a prop preload
  step waited for `'w_grenade' ready`, already logged earlier: the preload is gone, natural-shelling checks instead),
  `20261206-083925` (the host's throw status `waitnew` came after a guest action, so the line of the previous step's tick was
  missed: steps reordered), `20261206-084211` (the host left WW1 first and her release said `the host is not in this section`
  while she was still in WW1: `Freeze::held` keeps her launchers frozen until she leaves the section; unit-tested).
* Not run: WW2 and Vietnam (`story_area 510` / `520`); her airplanes' bombs and the fixed guns (counted, not frozen); the shell's
  blast on her screen (only the stand-in prop is drawn; the blast and its damage stay in the host's world); the wave soldiers'
  20-60 m spread (G111's second half, not built).

## Round 47 M13 G110 / G114: Cliff to his defeat (`two-games-boss-defeat-ww2`; [coop-session.md](coop-session.md) "Cliff to his defeat")

* `two-games-boss-defeat-ww2` (new, `# select: probe`): `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios
  two-games-boss-defeat-ww2 -SeedSaves story-pack -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`,
  `boss_shared_classes=cliff`, `boss_hits_lethal=1` (set explicitly; the default since 2026-12-06), `boss_probe=1` on both for the gs bits). The
  `two-games-boss-share-ww2` set-up (point 13, Order 54 id 500, `story_area 510`, the guest's follow, both 18 m from their
  Cliff, the pair shared, her copy frozen), then one `@guest until 150 8000 <her defeat hold line> => action boss_hit_send 0x47
  50 400`; required: the host's `defeated (state 2`, the host's `applied (life a -> 0)` and her `applied on the host (life a ->
  0)`, her `defeat hold ... her copy's own life a -> 1 (never killed`, `gauge a -> 0`; then `story_area -1` (a `story_area`
  section has no mission: no end of its own): the host's sender stops, her copy `hidden (the defeat hold: no frame ... for 3.0
  s)`, `released (the area changed|the world unloads`, both back in area 100. Nologs on the guest: `gs bits now .*BeatBoss 1`,
  `NOT frozen`, `released (not shared|no SBS1|the SBS1 frames are late|the link is down)`, `boss fallback`, faults and bad
  messages. Every step is required: an optional step that fails fails the run (the supervisor counts it).
* **`20261206-080545-two-games-boss-defeat-ww2` PASS** (86 steps, 0 failed, 199 s): her hits #1.. from 75.3 s (host clock;
  `21000 -> 20798`), 10 batches of 50, his escapes at 15750 / 10500 / 5250 (2 hits `refused (phase 3)`), her hit #495 `applied
  (life 18 -> 0)` and `host's cliff 2E000 defeated (state 2, life 0/21000, phase 0)` at 156.1 s; the guest (her clock, about 8 s
  behind) `applied on the host (life 18 -> 0)` and `defeat hold ... her copy's own life 18 -> 1`, `gauge 18 -> 0` at 148.0 s; after
  `story_area -1` the host's sender stopped (`the world unloads`, 890 SBS1 sent, 889 with his pose), her copy `hidden (the defeat
  hold: no frame of the host's 2E000 for 3.0 s)` at 155.5 s and `released (the world unloads; Occupied{0} pending ...)` at 162.0 s;
  both back in area 100. Her gs bits never left `BeatBoss 0`. Real saves unchanged, 0 game-server writes, 0 Steam stat writes,
  the guard on both.
* FAILs of this round (earlier builds or scenario versions): `20261206-074722` (the defeat hold logged her copy's life before
  writing it: `own life 38`; fixed), `20261206-075143` (waited 170 s for an end cutscene, BeatBoss or section end that a `story_area`
  section never has; the end is now `story_area -1`), `20261206-075804` (the boss watch's B2 `two bosses` on the held copy forced
  the pair local: `MirrorWatch` now reports the hold; fixed), `20261206-080135` (every required step passed; 3 optional steps
  failed and an optional failure fails the run: the hit blocks are now one required `until`). All four: saves unchanged, 0
  game-server writes.
* Not run: Vietnam (`story_order 1 67`, `story_area 520`) and WW1 to the defeat; the opt-out `boss_hits_lethal=0` to the defeat
  (his own rounds must finish him: `shots 4` aims at the partner body in a two-game run); the end cutscene (no mission in a
  `story_area` section).

## Round 47 G109: the puppet through the story fight (`two-games-boss-puppet-story`; [coop-session.md](coop-session.md) "The Higgs story fight for her puppet")

* `two-games-boss-puppet-story` (new): `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-boss-puppet-story
  -SeedSaves story-pack -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`; the `two-games-boss-puppet-hits`
  set-up: story 14, area 600, the rematch 20615, the puppet shown). Then `boss_puppet 5` on the guest stands in for his frames:
  `3 9` (the reset frame: shown), `2 9` (the tar phase: the tar mirror on, bt_tar's boss source UP at episode 57344, the byte
  checks line, `record in ... boss: the host's Higgs tar`, `Sam in it`), `3 9` (the tar stays), `2 1` (the fistfight: on, the tar
  off, `record out ... (episode 57344, boss)`, her hits disarmed, `visible 1`), `9 9` (his own frames: fistfight over, phase
  `2 -> 0`, shown). Then the host drives his real Higgs (`boss_hit 0 50 2` twice) to `higgs:28000:0/12000 (m158 0 s154 0)` and
  her status must read `his phase 0 (the first phase) ... fistfight off ... boss_puppet 5 off`. Nologs on the guest include
  `[bpup] puppet hidden: .*phase`, `tar mirror (dropped|not taken)`, `[bt] tar: (not added|off: )`, `boss_puppet 5 refused`,
  the byte checks and faults.
* **`20261206-072913-two-games-boss-puppet-story` PASS** (134 steps, 0 failed, 151 s; the guest's clock): `his phase 0 -> 3 ... (change #1, boss_puppet 5):
  the puppet stays shown` (81.8 s); `3 -> 2 (the tar phase)` and `tar mirror on (#1) ... (-693.1, 147.8, 102.9)` (86.3 s); bt_tar
  `boss tar ... UP ... r 30.0 m (episode 57344), Sam 18.1 m from it`, `the locomotion's tar read needs only the manager (2/2 byte
  checks ok)`, `record in (hm+0xD0 1/10) ... (episode 57344, boss: the host's Higgs tar)`, `Sam in it (+0x844 0.521 after 1.5 s)`
  (87.8 s); the reset frame keeps it; `fistfight on (#1)`, `tar mirror off (#1): the fistfight (no tar)`, `record out ... removed
  yes ... +0x844 max inside 0.996`, `hits disarmed: the host's fistfight (show only: boss_puppet_fight_hits=0)` (97.4 s); `fistfight
  over (#1)`, `2 -> 0 (the first phase) (change #5): the puppet stays shown` (103.7 s). Health 1000 -> 1000. Real saves unchanged on
  both, 0 game-server writes, 0 cloud uploads, the Steam stats guard on both.
* `20261206-072132-two-games-boss-puppet-story` FAIL (9 optional steps; saves unchanged, 0 game-server writes): the forced phases
  and the fistfight passed, but `boss tar held out (the hunter manager is not ready (+0x138); ... count 0; Sam 18.1 m from it)`
  (fixed: the boss source needs only a sane manager, enemy-sync.md "Round 47: the story fight"), and the host's real drive took
  his life to 0 with his phase byte at 0 and no HiggsFight in 90 s (the drive is now only a check that her puppet reads his own
  frames). `20261206-071836` FAIL: the same, before the held-out line existed.
* Not run: a real m615 fight (phase 2 in the tar, the reset frame, the fistfight) with his own frames. It needs a seed past m610
  (G26). The intro (cs07_00800) still fails.

## Round 47 M13 G108: the Titan link (`two-games-titan-link`, `boss-probe-titan-rematch`; [coop-session.md](coop-session.md) "The Titan link")

* `two-games-titan-link` (new): `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-titan-link -SeedSaves
  complete-100 -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`, `bt_sync=2`, `catcher_link=1`,
  `catcher_link_types=quad,titan` on both; `# covers: bt-catlink`). No hidden run reaches a Titan, so it proves what can be
  proven without one: A both games `Titan byte checks 5/5 ok`, `Titan link on`, the puppet's mask `quad,titan`, the scene CAPS
  `caps sent` / `partner caps` with caps2 `0x[C-F].....` both ways (kCap2TitanLink 0x800000 with kCap2LinkCensus 0x400000) and her
  `the host takes the Titan link (scene CAPS kCap2TitanLink)`; B the host's bring at bt-field-mknot-s, her Quad puppet, her two
  test hits through the changed host apply (HostApplyKey branches to the Titan path by the record's type) applied once each,
  his status 90 to her, his retreat removes her puppet. Nologs: `FAULTED`, `(Titan )?byte check FAILED`, `host: .*refused`,
  `test hit for the host's Titan`, `[gate] OTGC WRITE`.
* **`20261206-065750-two-games-titan-link` PASS** (57 steps, 76 s): host caps2 0xFFFBDF, guest 0xFFFFDF (both with 0x800000), her
  `the host takes the Titan link` at 12.6 s (her clock), the bring at 44.6 s (host clock) and `quad:0E001..0E003:100/100`,
  her puppet shown 177 m off, `her hit #1 on quad 0E001 (kind 4 test, 5.0 measured): applied (life 100.0 -> 95.0)` at 48.9 s and
  #2 `(95.0 -> 90.0)` at 49.2 s (both after the 48.8 s action), her status `health 90/100`, the puppet removed `the host's catcher
  is gone` after his command 1. Real saves unchanged on both, 0 game-server writes, the Steam stats guard on both.
* `boss-probe-titan-rematch` (new, probe, solo, story-pack): point 14, `story_area 1400`, `story_order_id 1 20610` (Order 64's
  nightmare), `story_scene 1 20610`, the enemy census (flags 13) and `catcher_link 0` at +5 / +15 / +30 s, then `?catcher_link 1 5
  2` (the Titan apply when the nearest record is a Titan). **`20261206-065410-boss-probe-titan-rematch` FAIL (a probe answer)**:
  the jump lands at (0.1, 6.6, -15.7) in an empty nightmare 4, the order starts (attempt 4, `BossBattle 1`), the scene call runs,
  but no catcher record, no Titan component and 0 enemies at +5 / +15 / +30 s; `catcher_link 1`: `no live catcher in this
  world`. Saves unchanged, 0 game-server writes.
* Route T-A (point 12, `story_order 1 69`, `story_area 600`), run once as `boss-probe-titan` (removed): **`20261206-065202` FAIL**:
  Order 69 reads id 650 and starts (the episode set 2 -> 13, attempt 4), but `story_area 600` is refused: `Sam is not free: game
  state: PrivateRoom` (point 12 opens in the private room; no scripted room exit, G65). Saves unchanged, 0 game-server writes.
* Not run: anything on a live Titan (the apply, the phase floor, its puppet). Needs a seed inside Episode 9 or 13 (G26).

## Round 47 M13 G106 / G107: catcher types, the S3-0 census and the one-sided puppet (`two-games-catcher-puppet`, `boss-probe-catcher`; [coop-session.md](coop-session.md) "Catcher types, the boss census and the one-sided puppet")

* `boss-probe-catcher` gained the S3-0 census steps after the bring: `[bt] catlink: census: record 0E00[1-3] Quad (type 1):
  components base, quad damage; life 100.0 / 100.0 (base +0x13C)` and `[boss] census \(solo\): ... quad:0E00[1-3]:100/100 (Quad
  record, base +0x13C)` (`waitlog` is safe: no catcher exists before the bring); `# covers:` now adds `bt-catlink`.
  **`20261206-063103-boss-probe-catcher` PASS** (46 steps, 61 s): the bring at 26.8 s, the three census record lines and the census
  line `quad:0E001:100/100 ...; quad:0E002 ...; quad:0E003 ...` at 28.0 s (before it, at 9.7 s: `census (solo): none`); real
  saves unchanged, 0 game-server writes, the Steam stats guard on.
* `two-games-catcher-puppet` (new): `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-catcher-puppet
  -SeedSaves complete-100 -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`, `bt_sync=2`, `catcher_link=1`,
  both at bt-field-mknot-s; `# covers: bt-catlink bt-catcher`). Legs: A the host alone brings his catchers (`catcher_link 3 0`):
  his census lists them, her `[boss] status from host: quad ...` (BST1 with kCap2LinkCensus), link mode host_only. B her
  puppet: `puppet #1: the host's quad ... has none in her world`, the body `demo_ctq_main_def` ready, then shown, link mode
  puppet, `catcher_link 5`. C `@guest catcher_link 2 5 2`: two test hits applied on his catcher from the one-sided state (100 ->
  95 -> 90) and his status 90 to her. D her bring: the pair, the puppet removed `paired with hers now (the link)`, link modes pair
  (her) / local (him). E `catcher_link 3 1` on the host: his catchers GONE, her paired catcher told to retreat by itself (`the
  host's catcher is gone`), link mode none. Nologs: `FAULTED`, `byte check FAILED`, `[gate] OTGC WRITE`.
* **`20261206-062813-two-games-catcher-puppet` PASS** (75 steps, 188 s): the host's census `quad:0E001:100/100 (Quad record, base
  +0x13C)` (x3), her BST1 entries, link mode host_only -> puppet, the body loaded in about 0.5 s and `puppet quad shown for the
  host's 0E001 at (-896.7 -36.1 535.0)` 177 m from her; `her hit #1 on quad 0E001 (kind 4 test, 5.0 measured): applied (life
  100.0 -> 95.0)` and #2 `(95.0 -> 90.0)`; her bring paired `host 0E002 <-> hers 0E001`, the puppet removed; after his command 1
  her `catcher 0E003 told to retreat (the host's catcher is gone)`: the automatic retreat (round 46's open item) ran without a
  test op. Guest clock about 6 s behind the host's; the order was checked across both logs. Real saves unchanged on both, 0
  game-server writes, the Steam stats guard on both. Screenshots: the puppet is 177 m off in fog and not visible in
  `01-guest-puppet.png` (the logs prove its place and show).
* Not run: a real hit (blood weapon / hematic grenade) through the detour, hits on the puppet, any Octopus / Whale / Titan / Ghost
  record (no seed brings one; G107 has no story seed at Orders 16, 46, 68).

## Round 46 M12 G103 + G104: the host's gazers sense her body, host-only gazers on her side (`two-games-bt-sense`; [coop-session.md](coop-session.md) "BTs that sense the partner")

* `two-games-bt-sense`: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-bt-sense -SeedSaves
  complete-100 -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`, `ini bt_sync=2`, `@guest ini
  bt_gazer_mirror=0`: her game sends no GZST2, so the host's copy can react only from his own sensing; `start control 200`,
  `dev_god 2`, `dev_weather 1` on both; `# covers: bt-sense bt-mirror`). Legs: A control (the host at (-1026, 40), 48 m from
  gazer 40AB1A93; the guest at (-1090, 40)): no rise, no mirror. B (bt-field-mknot-s) the guest alone at (-978, 58), 9 m from
  40AB1A93: `waitnew` the host's rise, `mirror: on: ... (source: this game's own gazer senses the partner's body)`, the turn,
  the pair `(+0x80 1 +0x7C 10.0)`, his notice, `HGZ sent` with `sense her`, her `live in your world too; it senses you in his
  world` and her line or `no line`. C she goes back west: the fall, `mirror: off ... (no GZST2 for 2 s)`, `back yes`, `HGZ end
  sent`. D `action bt_sense 1 20` (the host's test host-only entry, loc 7E570001): her `NOT in your world (host only)`, her
  notice, `host-only episode #1`, `host-only marker [A-E]0 ... placed`, `BTs in ... not in yours: route X`, her ping pool with
  0 ping markers, status `added 1`, the removal 12-29 s after placement, `episode #1 ended`; nologs: a ping sent / received,
  `FAILED`, `back NO`, `GameOver yes`.
* **`20261206-051339-two-games-bt-sense` PASS** (75 steps, 86 s; final build): A no rise. B: `rise #1: this game's gazer loc
  40AB1A93 (field 390B7DE4 bt211_01) senses the partner's body 9.1 m from it (trigger 20.0 m, state 2, flags 0x90A01), you
  46.7 m from it`; `mirror: on: loc 40AB1A93 kind 0 agit 1.00 ... you 46.7 m from it (trigger 20.0 m) ... (source: this
  game's own gazer senses the partner's body)`; `turn ... yaw 90.0 -> 87.0 (toward the partner's body ...)`; `+0 loc
  40AB1A93: ... (+0x80 1 +0x7C 10.0)`; `notice: "A BT senses your partner"`; `HGZ sent #1: 2 of his 2 live gazers within 60
  m of her body (1 sense her)`; hers: `live in your world too; it senses you in his world` and `no line for loc 40AB1A93: your
  own copy of it senses you` (her own copy's NEAR bit: the first run to show it). C: the fall, the mirror off after 2 s, `back
  yes`, `HGZ end sent`. D: her episode #1, marker D0 placed at the test entry (-1090, 60, 428), both info-log lines, removed
  15.1 s after placement (the test's 10 s plus the 5 s hold), the episode ended; no ping either way. Real saves unchanged, 0
  game-server writes, the Steam stats guard on both. Seen once on the host's still: "Lou's stress level is increasing." next to
  his line (unattributed; the round 42 BB gate tied such steps to falls from that ledge).
* **`20261206-051114-two-games-bt-sense` PASS** (an earlier build, the test HGZ sent every 250 ms): the same legs; the marker
  was removed 3.0 s after placement on the end message (the cadence and the 5 s hold were fixed for 051339).
* Not run: a real mission-only field (story points 10 / 11, the first BT encounter censused on both: not cheap this round), a
  gazer with 0x400000 (never sensed: the game's own rule), a real-save guest (no marker: unit-tested in `MarkDecide`), an
  older peer without `kCap2BtSense`.

## Round 46 M12 G102: held items the receiver does not own, the maser gun's classification (`two-games-held-stream`, `two-games-maser-shots`; [coop-session.md](coop-session.md) "Held items the receiver does not own")

* `two-games-held-stream`: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-held-stream -SeedSaves
  story-pack -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`, `start story 11`: early game, the host owns
  no sticky gun and no maser gun; `# covers: held-items weapons shots`). Steps: `[config] held_stream=1` on both, `dev_god 2`;
  her `dev_give 0 446870126 1` (Sticky Gun) and `dev_give 0 1643247843 1` (Maser Gun) on her sandbox; the host 4 m behind her
  (`shots 3 4 160`); her wheel's eight slots in turn (each: `pad dpad_right` + the stick, a still on both, LT 1.5 s, LT + RT
  0.6 s). Required at the end (no sticky gun exists in either world before her give): the host's `held items:
  'ds/entities/weapons/sticky_gun' streamed in`, `held clone ... (streamed by GUID: an item we do not own)`, `held clone n
  'ds/entities/weapons/sticky_gun' shown`; no stream FAULT, byte check FAILED, `held clones off` or OTGC WRITE.
* **`20261206-043748-two-games-held-stream` PASS** (132 steps, 215 s; run with the first cut of the scenario, whose stream lines
  were optional, all present in its logs): her wheel's down slot took the sticky gun, its left slot the maser gun. The host
  streamed each by its STR1 GUID (`'ds/entities/weapons/sticky_gun' streamed in 0.00 s: DSWeaponEntityResource ...`, the same
  for `maser_gun`), made the held clone from it (5 components kept, the sound and `DSLaserBeamComponentResource` /
  `DSElectricDischargeComponentResource` dropped) and showed it 0 ms after the layout (`held clone 5
  'ds/entities/weapons/sticky_gun' shown`); `gear 26`: `2 entities created (0 approximate, 2 streamed), 0 not owned`. Stills
  `14-host-sees-guest-down` / `16-host-sees-guest-left`: the black and orange gun in her right hand. Her LT + RT fired nothing
  at point 11 (no round, no throwable: the sticky gun needs ammo there; `dev_ammo` was not used), so this run classifies
  nothing. Real saves unchanged, 0 game-server writes, the Steam stats guard on.
* `two-games-maser-shots`: `... -Scenarios two-games-maser-shots -SeedSaves complete-100 -GuestSeed profile-only -Id <id>`
  (`start control 200`, `goto mknot-road`; her `dev_ammo 1`, the two gives; the host `gear 26 4 1`: his own resources ignored,
  every clone streamed). Her first slot with the host on `gear 26 5 2` (the class fallback only), then `gear 26 5 1`; seven
  slots, then empty hands. Required: her `our hand weapon 'assault_rifle' (weapon id 45, long gun) put away after ...: [1-9]
  round(s) captured, [1-9] sent while held` (the control), her `our hand weapon 'maser_gun' (weapon id 90, maser gun) ... [the
  maser gun's classification]`, the host's `(streamed by GUID: an item we do not own)`; optional: the host's `drawn as its class
  fallback prop 'w_hand_gun'` and `weapon prop n 'w_hand_gun' shown`.
* **`20261206-044209-two-games-maser-shots` PASS** (131 steps) and **`20261206-044552-two-games-maser-shots` PASS** (137
  steps, 155 s; with the fallback step): her maser gun (top slot) fired with LT + RT (its arc and `Maser Gun 29/102` in her
  still `10-guest-fire-top`) put `0 round(s) captured, 0 sent while held: no round through the bullet Enqueue` in 9.2 s; the
  rifle (upper left) `6 round(s) captured, 6 sent`; the coating spray `10 round(s) captured, 0 sent` (attack 0, shot sync's
  filter); the blood grenade, the climbing anchor and the PCC none. The host drew the maser as `w_hand_gun` on `held_stream=2`
  (`no held clone here (...; held_stream 2): drawn as its class fallback prop 'w_hand_gun'`, shown 48 ms after its layout),
  then, after `gear 26 5 1`, streamed it and drew the held clone; the anchor and the spray streamed too (forced). Real saves
  unchanged, 0 game-server writes, the Steam stats guard on.
* Not run: a stream that times out or a wrong object (unit-tested only: `heldrules::StreamStep`), a peer at another mirror
  level, two PCs. The host's stills of `two-games-maser-shots` show his own Sam in front of her (the logs carry that run's proof).

## Round 46 M12 G101: throws (`two-games-grenades`; [coop-session.md](coop-session.md) "Throws")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-grenades -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, `ini enemy_owner=0` and the round-25 keys pinned as
  `two-games-enemy-melee`; about 90 s in the world; `# covers: throws enemy-hits`).
* Steps: both `[config] throw_sync=1` and `[throw] <role>: throw sync on: ... watched (DSThrowable's MsgEntityInit
  0x14292CB20): yes`; MULE Camp Southwest of Lake Knot City, every MULE resurrected, enemy sync and hits on; `throw_sync 2 0` on
  both (the props ready, hidden); her attack entries 0x11 and 0x0D. The control: facing the mirror at 8 m before any throw of
  hers, `enemy_hit_send 0x11 -4 0` is `NOT hers (dropped)`. Her `throw_sync 1 3` (electric) with the host's camera behind her
  (`shots 3 6 150`): `waitnew` on the host's `the guest's #n (electric grenade, test): prop 'w_electric_grenade' shown at`,
  screenshots, her `sent to the host`, the host's `ended (burst) ... drawn at n place(s), highest h m above its start`. Then
  `enemy_hit_send 0x11 -4 0`: `as a grenade's blast: hers (the capture's rules) [her throw's blast rule]`, `HIT sent`, the host's
  `HIT applied ... attack 0x11 kind 2`. The host's `throw_sync 1 1` drawn on hers as `w_grenade` (the same lines); her smoke
  (`w_smoke_grenade`). Both statuses (`partner takes THR1: yes`, sent, drawn, 0 bad), her `hits by source` with `her throws'
  blasts by the throw rule [1-9]`; no throw / enemy FAULT, `NOT watched`, props off, byte check FAILED or OTGC WRITE.
* **`20261206-040844-two-games-grenades` PASS** (91 steps, 208 s): her electric test throw drawn on the host 6.7 m from him, 109
  placements, 3.17 m apex, burst at the landing; his grenade on hers (107 placements); her smoke on his. The blast: NOT hers
  before her throw; after it hers by the throw rule, `HIT sent #1 ... attack 0x11 ... her distance 15.0 m`, the host's `HIT
  applied #1 id=02029 attack 0x11 kind 2`, `HIT effect id=02029 (#1): ... stamina 1000.0 -> 423.1 ... state 1 -> 2`, her `HITRES
  #1 ... applied`. The attack entries: 0x11 damage 0, stun 750 (non-lethal); 0x0D damage 2000 (lethal: refused by the default).
  A real DSJavelin (a MULE's spear, ~5 s after the blast) was seen by the detour on the host and NOT sent: its thrower is a
  `DSControlledEntity`, not a Humanoid (`20261206-041133` PASS, the same run with the thrower's class in the log).
* **`20261206-041413-two-games-grenades` PASS** (91 steps; the final build: an enemy is also an entity with
  `DSNpcWeaponComponent` / `DSMuleComponent`): the same, plus `an enemy's #1: a DSJavelin (weapon 0, spear, ...; thrown by a
  DSControlledEntity)` sent and drawn on the guest as `w_multi_rod` 12.1 m from her. Real saves unchanged, 0 game-server
  writes, 0 cloud uploads, the Steam stats guard on in both games.
* The screenshots are taken at the first placement (the grenade in the thrower's hand) and do not clearly show the small
  prop; the logs carry the proof (every placement through `TrySetTransform` on our own prop).
* Not run: a real grenade thrown from the pad (no pad path to a throw was found in earlier rounds), the spear's flight to its
  end (the run quits ~2 s after it), a hematic kill in both worlds, smoke against the host's MULEs, an old-build peer (the CAPS
  gate is unit-tested only), two PCs.

## Round 45 M10 G84: the long trip (`two-games-long-trip`; [coop-session.md](coop-session.md) "Garages and online vehicles")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-long-trip -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, `timeout 1200` since the M11 carry-over (900 before): a scenario over
  360 s, the user's decision of 2026-12-05; `# covers: vehicle-share save-guard`). Run-Batch.ps1 passes no `-TimeoutSec` unless
  given, so the scenario's own line decides. One `waitlog` still waits 360 s at most: the trip's wait is two steps.
* Steps: A. The host gets on the save's truck (`vehicle_sync 8`, X); her follower attaches. B (since the M11 carry-over). `vehicle_drive 25 1`, `vehicle_drive
  22 -370 2170` (the long trip through route 1's 76 via points, 4.1 km): a via 40+ or the end within 360 s, then `ARRIVED` within
  25 m of the target; he gets off (`save_guard 2 1`: his Sam there); `vehicle_dump 2` both; her per-id compare
  before the save (optional, informational). C. `vehicle_share 10 0.5 1` (his mark), `vehicle_share 8 2 60` (the truck's
  persisted entry at the far place), `save_guard 1 4 1` until `finished ok`. D. `save_guard 3` (his in-world load of that save),
  her follow (offer #2, written, in the world, RESULT ok), `world ready (#2+)` both. E. `vehicle_share 10 0.5 2` on the host until
  `EQUAL` (farther 0, missing 0, duplicates 0 / 0, extra 0); her `vehicle_share 3` and the snapshot, then `vehicle_share 10 0.5`
  until `EQUAL` with the same counts; the truck at the far place in both `vehicle_dump 3`. No long trip FAILED / STOPPED, no
  `[vshare]` / `[vdrive]` / `[save]` FAULT, no truck mirror FAILED, no OTGC write.
* Results: `20261205-205155-two-games-long-trip` FAIL at B (104 s): leg 1 (100 m hops on the straight line) arrived 742 m away on
  a 700 m summit in 45 s; the first hop of leg 2 went 45 m down its far side, the game ruined the truck ("Ruined: Truck:
  Defensive.", zz-final) and the host's Sam was off it (`STOPPED: our Sam no longer drives`). The vehicle_drive 22 hops now follow
  the terrain (60 m, 7 bearings, grade 0.3) and keep the truck's life whole. `20261205-205941-two-games-long-trip` FAIL at B (357
  s): leg 1 swung +-60 deg around the steep waypoint (-750, 500), 86 hops without arriving, until the 300 s wait ran out. This run
  is the first past the old cap (steps limit 855 s, game lifetime cap 900 s, steps up to 357 s). Fixed since: only a bearing that
  brings the truck a quarter hop nearer counts (`TripPick`, unit-tested), and the life write runs only before a hop. Not run
  again (the round's limit of two runs). Both runs: saves unchanged, 0 game-server writes, the Steam stats guard on (host and
  guest), the online gate on.
* Results (M11 carry-over, the fixes in coop-session.md "Long trips"): `20261205-215809-long-trip-survey` PASS (solo,
  complete-100, 28 steps, 203 s; scenario `long-trip-survey`: Sam at five points, `vehicle_drive 23 600 20` at each: 3338-3372 of
  3721 points with ground per square, 16 ms a square): the ground route 1 comes from. `20261205-221233` refused at once (a
  `waitlog 660`: the parser takes 360 s at most). `20261205-221303` FAIL at E: ARRIVED (116 hops, 290 s, 1.0 m from the
  target), C and D passed, his compare DIFFER: six unowned vehicles at Mountain Knot City (the save's writer drops them beyond
  150 m of the player) missing after his reload. `20261205-222306` FAIL at E: ARRIVED (108 hops, 250 s), the mark left them out,
  an area-100 trike the writer also refused came back (extra 1). `20261205-223049` FAIL at B: stalled on the route's zig-zag vias
  up the pass (slope 1.1 there). `20261205-223509` FAIL at E: ARRIVED (105 hops, 240 s), his compare EQUAL, its result text cut
  before `extra`. `20261205-224132-two-games-long-trip` **PASS** (83 steps, 353 s): ARRIVED 0.9 m from the target after 105 hops
  in 243 s (0 vias skipped, the largest drop 7.9 m, 2069 m from the start); persisted entry at the far place 0.00 m; `[save]
  finished ok: #1 (forced save F1)`; load #2 RESULT ok; his `per-id compare vs the mark: EQUAL: 17 reference, 17 ours ... worst
  0.15 m ... extra 0` (5 the save does not write left out); hers `EQUAL: 18 reference, 18 ours ... worst 0.00 m`; truck 0x020005
  at (-369.05, 2169.83, 217.44) in both `vehicle_dump 3`. All runs: saves unchanged, 0 game-server writes, Steam stats guard on
  (both games), the online gate on.
* Not run: the guest-parks-far case of the roadmap's test (she drives away and parks, he saves and reloads).

## Round 44 M10 G83: vehicle battery (`two-games-vehicle-battery`; [coop-session.md](coop-session.md) "Vehicle battery")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-vehicle-battery -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: vehicle-battery vehicle-share`).
* Steps: A. `vehicle battery copy on (2/2 byte checks ok)` both games; the partner's CAPS. B. Both Sams beside the save's truck
  (`vehicle_sync 8`); his `vehicle_battery 2 0.2 15` (`dev set: truck .. -> 20.0 %`); her `battery from the host (periodic ...)
  -> 20.0 %`; her `vehicle_battery 1 15` (`battery 20.0 % ... VOWN owner host`). C. She gets on (X); his grant; his `handed to the
  guest ... our battery 20.0 %`; her handoff line; her read (19.5-20.9 %, `VOWN owner guest`). D (round 45, her charge: the user's
  decision 2026-12-05): `[config] ... vehicle_battery_guest_charge=1` (the default; the launcher writes none); her
  `vehicle_battery 2 0.6 15` in her sandbox while she owns it; his `battery from the guest (periodic ...) -> 59.6-60.5 % ... applied
  (her charge, once)`; both reads 59.6-60.5 % (within 1 %), `VOWN owner guest`; his status `her charge applied [1-9] (... refused
  0)`; no `her charge is not applied` line. No FAULT / FAILED / OTGC WRITE line.
* Results: `20261205-060936-two-games-vehicle-battery` FAIL only at the last read's range (20.1 %: the truck's own trickle; the
  range was 19.5-20.0). `20261205-061927-two-games-vehicle-battery` PASS (81 s): truck 0x020005 drained 100 % -> 20.0 % (4500 -> 900
  / 4500); her copy 100 % -> 20.0 % by his periodic; his grant at epoch 1 with the handoff (20.0 %, hers already, nothing written);
  her read 20.1 % as the owner; saves unchanged, 0 game-server writes, the Steam stats guard on. Round 45: `20261205-195623-two-games-vehicle-battery`
  PASS (57 steps, 134 s): A-C as before; D her dev charge 20.1 % -> 60.0 % in her sandbox; his world applied it once (20.1 % -> 60.0 %,
  902.9 -> 2700.1 / 4500); both read 60.0 % (2701.0 / 4500); his status `her charge applied 1 (again skipped 0, refused 0)`; saves
  unchanged, 0 game-server writes, the Steam stats guard on (host and guest).
* Not run: her handback's battery on the host after a drive, her charge by the game's own path (a generator), an older peer.

## Round 44 M10 G80 + G81: roads and signs (`two-games-road-follow`; [coop-session.md](coop-session.md) "Roads and signs")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-road-follow -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, story point 13; `# covers: story-follow world-sync host-save`).
* Steps: A. `[config] road_follow=1`; `byte checks: ok (... roads ok, signs ok)` both games; the host's road baseline
  (`roads (world #1): 52 auto-pavers, 0 complete`). B. Both games' `world_sync 18 -1` (every paver) and `world_sync 19 1` (every
  sign). C. The host's `world_sync 20 0`: the nearest unfinished paver's AddOwn + QueueLevelUp (`dev road: ... status 0, level-up
  requested`); his watch `road completed (auto-paver id N ...): story follow armed; follow save: ...`; her `[orders] host: waiting
  for his save`; his save offered; her `story follow verified`, the teleport. D. Both censuses again (`waitnew`); `world_sync 13`.
  No FAULT / byte check FAILED / MISMATCH / OTGC WRITE line.
* Results: `20261205-064939-two-games-road-follow` PASS (174 s; the sign line then said "placed" for kind 0).
  `20261205-065601-two-games-road-follow` PASS (98 s, the final build): paver 2051 (road 165989191) level 1 -> 2 in 0.8 s; the follow
  armed at once, autosave0 offered 3.1 s later; she verified it 4 s after the offer and her census read `52 auto-pavers, 1 complete, 1
  worn, crc 0x3DE2214A` (the host's); the sign census crc 0x512B9440 in both games (own 1, saved 9; online 18 / 19); the gate
  dropped one telemetry of the host's (hidden run), 0 OTGC writes; saves unchanged, the Steam stats guard on in both games.
* Not run: the roadmap's `two-games-sign-gate` and `two-games-sign-share` (no sign can be placed by the mod or a hidden run yet: the
  create call 0x1434660F0 takes the sign menu's resource objects); the ride-truck along the road before and after; road_follow=0;
  her road contribution (round 45: built and proven, next section).

## Round 45 M10 G80 phase B: her road devote, applied and paid by the host (`two-games-road-devote`; [coop-session.md](coop-session.md) "Roads and signs")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-road-devote -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, story point 13: all 52 auto-pavers at level 1 of 2; complete-100
  has all 52 built; `# covers: host-pays world-sync story-follow host-save`).
* Steps: A. Both `[config] road_follow=1 road_contrib=1`, `[kit] road contributions (host|guest): ...`, the world byte checks
  (contrib, roads ok); both `resource_ledger 0` (road devotes 0, the partner takes them yes). B. Both `resource_ledger 3`, then
  `dev_cargo 11 2 1` (the game's first metals list item, 1/1 arrived) and `resource_ledger 3` again (metals 1 piece). C. Her
  `world_sync 20 0 2` (`dev road devote: auto-paver id N ... metals n (k piece(s) taken off her Sam)`); her `spend #1, a road
  contribution (...) -> the host pays`; the host's `the guest's road contribution (spend #1) on auto-paver id N ... applied
  0/0/n/0/0/0, excess 0/...; his paver invested A -> B`, the contributor line, `host paid for ...: spend #1 (a road
  contribution, a dev test spend): she spent metals n; he paid metals n (... k piece(s) deleted ...); short nothing` (a
  back-reference: the same n), `k of k deleted piece(s) gone from his Sam`; her `answered by the host: applied` and `applied to
  the host's auto-paver id N: his paver invested ...`. D. Her `resource_ledger 1`: the host's `seen before (a resend): not debited
  again`; his status (1 paid, 1 resend seen before, 0 refused, road devotes applied 1). E. The host's `world_sync 21 1`; her
  second piece and devote; his `... (spend #2, ...) ... REFUSED: his game does not take road contributions now (test: world_sync
  21); nothing applied` and the ledger's `REFUSED: ...; nothing applied, not debited`; her `REFUSED by the host ... native info
  log: "Road contribution not taken by <host>'s world: not possible now"` and its `[nativeui] post`; his status (1 refused, road
  devotes refused 1). F. His `story_follow 9` + `story_save 1`, her follow load, then her `after load #n her auto-paver id N
  invested ... level 1/2, the host's after spend #1 ... level 1: equal (her paver follows his)`; her road census and status (2
  sent, answered 2, 0 open, applied 1, refused 1, unsent 0). No ledger byte-check failure, no host fault / not read / not deleted,
  no guest DIFFER / lost / not sent, no `[world]` FAULT or byte check FAILED, no OTGC WRITE.
* Results: `20261205-202101-two-games-road-devote` FAIL at C (the host's answer buffer was the old 76-byte size: the road answer
  is 108 bytes, so it was never sent; the apply and the payment were already right and happened once, the resends were answered
  seen before). `20261205-202251-two-games-road-devote` PASS (93 steps, 97 s, after the fix): both Sams got metals piece
  NameCode 28921446 (200); her devote of 200 at auto-paver 2051 (road 165989191, level 1/2); his paver invested 0/0/0/0/0/0 ->
  0/0/200/0/0/0 (AddOthers, status 1: more needed); he paid metals 200 (1 piece deleted, an exact match by index, NameCode and
  amount; his metals 200 -> 0 by `resource_ledger 3`); her resend answered seen before; spend #2 refused, her native line
  posted (the info log's ring 3 -> 4); after his manualsave and her follow load her paver read 0/0/200/0/0/0 = his (her own
  refused 200 went with the load: the save carries the paver's others' share). Saves unchanged, 0 game-server writes, 0
  SetAchievement, the Steam stats guard on in both games.
* Not run: a devote through the real paver terminal (the AddOwn detour's road branch; the dev op stands in), a devote that
  completes the road (the level-up and its follow are phase A's), an older host (no kCap2Roads), a shortfall, crystals (her and
  his crystals read 0 at story point 13).

## Round 44 M10 G77 + G78 + G79: structures (`two-games-world-structures`, `world-pod-probe-solo`; [coop-session.md](coop-session.md) "Structure leftovers")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-world-structures -SeedSaves complete-100
  -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`, Mountain Knot road; `# covers: world-sync gate`).
  The probe: `-Scenarios world-pod-probe-solo -SeedSaves complete-100` (one game).
* Steps: 1. The host's `dev_build` of catapult, jump ramp, chiral bridge, bridge 30 m, bridge 45 m and safe house: each ADD,
  her mirror by the host's id ('loaded'), equal counts per type. 2. DUR (`dev_build_decay`). 3. REM manual for all six. 4.
  Her dev shelter (GBUILD) created `printer 1 (dev)`, level 1 within 30 s, the contributor line (log only). 4b. `world_sync
  30 1`: her build #2 REFUSED, her refund step once (`a dev build took no tool`). 5. Decay: DUR 0, `dev_build_remove 0 2`,
  the host's `removed (decay)`, her `REM ... decay`. 6. The host's `dev_build 37`: nothing ADDed, no copy in hers (nolog).
  No FAULT / byte check FAILED / OTGC WRITE / mirror FAIL line.
* Results: `20261205-185411-two-games-world-structures` PASS (167 s): the six ADDs and REMs; level 1 for all six; the
  catapult's DUR 359975 -> 596 s in hers; her shelter hid 10172 level 1 26 s after its GBUILD; REJ 1; decay REM 1 s after
  the removal bits; counters ADD 7 / REM 7 / STATE 7 / DUR 9, mirrors 7 exact, FAIL 0; saves unchanged, 0 writes, the stats
  guard on in both games. `20261205-185138-world-pod-probe-solo` PASS (the finding: an empty dev pod gets the removal bits
  at once and is gone in 2 s). Failed runs kept as evidence: `20261205-081623` (no printer queue: her shelter stays at level
  0; the default is now 1), `20261205-184246` (durability 0: no removal within 40 s; now the removal-bits stand-in),
  `20261205-184751` (the dev pod was never ADDed).
* Not run: a real catapult launch (the pod mirror, her pod kept local), a real PCC refund, the both-at-once pick-up, an
  eviction, a reload per type, a jump-ramp vehicle run, the PCC UI build of each type.
* Round 45 (G77 review fix: her pods are hers only with positive evidence): the scenario also waits for her
  `cargo pods at world load (the copied save, the host's): N` line and, after `world_sync 3`, her counters with
  `hers kept local 0`. `20261205-194726-two-games-world-structures` PASS (173 steps, 258 s): all round-44 steps again;
  world-load pods 0 (complete-100 has no Player pods in the census; the net census's 2 pods are other players' online
  ones), so the equal-bucket case with real host pods is unit-tested only; saves unchanged, 0 writes, the stats guard on.

## Round 44 M10 G75: bots (`two-games-bot-follow`; [coop-session.md](coop-session.md) "Bots")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-bot-follow -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: bots`).
* The complete-100 seed has one delivery bot in both worlds, in the hangar of Lake Knot City (id 0x042000, GUID AA5AC99E...).
  Lake Knot is indoors (the host could not walk there: run 2), so both Sams stand on the road by Mountain Knot City (`mknot-road`).
* Steps: A. `bot sync on` both games; the census (`bots 1`). A2. The guest's `bots 4 5000`: her bot launched beside her, the next
  scan `her dispatch is REFUSED`, the native info-log line, the census `HELD` with a88 0x3. B. The host's `bots 2 5000`: his bot
  launched beside him, Follow; `BOT1 #n: 1`; her copy `mirrors the host's bot id` (by GUID). He walks (`pad none 16500
  ly=32767`). C. `bots 1`, `bots 0` (her status `after hold 0 (max 0)`), `bots 3` (the place error). No FAILED / FAULTED / AWAKE /
  OTGC WRITE line.
* Results: run 1 (lake-knot) FAIL: a `waitnew` for her census line logged before the step, and her game dropped BOT1 while her
  world was not ready (it now drains and discards); the seed's bot is in the hangar. Run 2 PASS but the host did not walk (indoors;
  moved 0.01 m). `20261205-052411-two-games-bot-follow` PASS (no A2): his bot launched beside him, he walked 47.7 m, it followed
  (6.0 m from his Sam); her hangar copy launched and mirrored at his place; place error p50 0.09 / p95 0.65 / max 1.28 m (127).
  `20261205-052729-two-games-bot-follow` PASS (the full proof, 96 s): her dispatch refused (one info-log line, held 1.1 m from her);
  his walk 51.0 m; her mirror at his bot's place 52.1 m from her Sam; p50 0.06 / p95 0.48 / max 1.00 m (112); wrong_sam found 1
  (before the hold), after hold 0; 1358 poses, 0 faults; BOT1 rx 146, 0 dropped; saves unchanged, 0 game-server writes, the Steam
  stats guard on.
* Not run: the release on unlink, an older peer (CAPS-gated only), several bots, a bot already out at link time, a real terminal
  dispatch, riding a bot, bot cargo.

## Round 43 M9 G67 + G74: deliveries (`two-games-delivery`, `probe-delivery-orders`; [coop-session.md](coop-session.md) "Deliveries")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-delivery -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, story point 13: Order 5, id 60 "Rare Metal Delivery", delivery
  point 105, his Sam carries its 6 rare metals, NameCode 0x516B8D6D; `# covers: delivery handover world-cargo order-cargo`).
* Steps: both `delivery on (10/10 byte checks ok ...)`, the CAPS both ways (`caps2 0xF`), `the partner takes the delivery`.
  A. / B. as `two-games-handover`: he puts one rare metal down, she takes it over (G69), her proxy on her Sam. C. `delivery 2`
  (her game's own terminal path for her proxy, her sandbox; logged only), then `delivery 1` (her DLV1 request without a
  terminal, a dev request): his check, his game's own terminal path at point 105 (builder 0x1433BD3B0, evaluation, post), the
  terminal's end (the result's order success 0x1433B79D0 / 0x1433B8C80, the list resets 0x1433A1760 / 0x1433A1500, the leave's
  deletion of the pieces taken 0x1433B55E0), `COMPLETED in his world`, her proxy deleted on his answer, one G74 info-log line in
  each game; the game's own quick save after it. D. `delivery 4` (her request again, same id, try 200): answered from his
  ledger, NOT run again; counts his 0, hers 0. E. The mission system's lists `counts 0 0 0 0 0 0`, his forced autosave loaded
  in the world (the guest follows): order 60 completed in both worlds, 0 rare metals in both. No FAULT / FAILED line.
* Review fix (round 43): C. is now `delivery 2` only (her game's own terminal path: her proxy, made his order 60's cargo slot in
  her sandbox, is in Order 5's entry; her detour takes it out and asks his game: a dev request), and the checks are strict:
  `is COMPLETED in his world`, `answered completed`, his status `1 completed, 0 delivered`, her `the host's game completed`, her
  order 60 `not completed` before the delivery and after his completion (D), `state 4 (completed)` in both games after the
  reload (E), no guest-lock refusal, no `answered refused`, no proxy deselected in another order's entry.
  `20261205-042007-two-games-delivery` PASS (158 steps, 107 s, first run): his HAND `his cargo slot 5 of the order`; her proxy
  `made his order 60's cargo slot 5 in her sandbox (order key 0 -> 60, cargo id 0xFFFFFE0000000044 -> 0x500000000003C, +0xC0
  0)`; `delivery 2`: `her order's entry built, partial ...; the detour took 1 entry out; afterwards her proxy is still on her`,
  entry 0 `order key 60, 6 piece(s) (the delivered piece among them), selected 0, partial 1`, `taken out of her delivery of
  order 60 at point 105`, delivery #39ADCF9E asked; his check `(... her point 105, her order 60) ... his game delivers it now`,
  order 60 COMPLETED, answered completed, her proxy removed; her order 60 state 2 after it, state 4 in both after his save
  loaded; saves unchanged, 0 game-server writes, the Steam stats guard on.
* `20261205-010608-two-games-delivery` PASS (152 steps, 77 s of steps): delivery #2057AA72 (piece sid 3, his slot #48) at 53.83 s
  (his clock): the request 1 entry, Order 5's entry partial with his 5 carried rare metals joined (the dev request on a
  sandboxed host only), the lists after the post `0 0 1 1 0 0` (order 60 in the completed list), the result's success refused
  at once (0x1433B0BC0 returned 0) and queued by the leave step (`event 0: key 60 kind 1`), the lists then `1 0 0 0 0 0`, his
  order 60 completed (state 4) 0.0 s after; her proxy removed (DeleteBaggage); "The guest delivered the cargo for the host's
  order" queued in both games. The game's quick save #1 and autosave #2 written at once (before the fix every save was
  dropped); the resend answered from the ledger; counts 0 / 0; his forced save #3 loaded: order 60 completed in both worlds, 0
  pieces in both. Real saves unchanged, 0 game-server writes, the Steam stats guard on in both games.
* `20261205-010822-probe-delivery-orders` PASS (solo, `-SeedSaves story-pack`): points 13, 10, 11: every story order resource
  kind 4; Order 5 (60) point 105, Order 1 (10) point 101, Order 2 (20) and Order 6 (65) none (a scene of their own); at point
  10 two standard orders (kind 2, bit-62 keys) wait at point 101. Saves unchanged, 0 writes, stats guard on. (First run
  `20261205-002835-probe-delivery-orders`.)
* Development runs (FAIL at a scenario step, diagnostic): `20261205-001346` to `-004008` (the order and the builder found:
  Order 2 has no delivery point, her builder leaves her proxy out), `-004143`, `-004558`, `-005009`, `-005437` (his saves
  dropped after the delivery: the mission system's lists left non-empty, RE'd from the save processor 0x14341C350), `-005858`
  (the order's success refused before the leave; the 0x81540 deletion queued later), `-010345` (his 5 carried pieces
  unselected and deleted by the leave: the join now selects them, `cargo elsewhere` refuses, the leave waits). Every one kept
  the real saves unchanged with 0 game-server writes and the stats guard on.
* Not run: her real terminal reaching the detour (her builder does not put her proxy into Order 5's entry: `delivery 2` logs
  `NOT built`), a real (non-dev) request, a one-piece order, a link drop or a crash between his run and her answer (the ledger
  is in memory), a standard order, two PCs, an old-build peer (the CAPS gate is unit-tested; `st_delivery_rules_tests` 125
  checks).

## Round 43 M9 G69: hand-over (`two-games-handover`; [coop-session.md](coop-session.md) "Hand-over")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-handover -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, story point 11; `# covers: handover world-cargo order-cargo`).
* Steps: both `[config] handover=1`, `hand-over on`, the CAPS both ways (`caps2 0x7`; `0xF` since G67), `the partner takes the hand-over`, G50
  strips her copy of Order 2's morphine (NameCode 0x2A49BC9E, order 20); counts (his 1 on Sam). A. He puts his morphine down
  (`dev_cargo 10 709475486`, `dev_cargo 2`): his table adds it, she draws its prop. B. Her request (`world_cargo 2`): his grant
  (order cargo, on the ground), HAND, her proxy by the game's CreateAndAddBaggageToPlayer with his condition, PROXY made, one
  native info-log line each, her prop removed; counts (hers 1 on Sam, his 1 on the ground); B1-B4 his stills of her body. C.
  A 6 s link drop (`coop_session 1 6000` both): her proxy deleted (DeleteBaggage), his return logged exactly once with his
  count 1 on the ground. D. Counts again (his 1 on the ground, hers 0); his status `1 handed, 1 returned, 0 cancelled`. E. His
  forced auto save after the return, loaded in the world (`save_guard 1 4 1`, `save_guard 3`; the guest follows): his count 1
  on the ground, hers 1 on the ground (his save's piece). No `[hand] ... NOT` / FAULT / wcargo FAILED / OTGC WRITE line.
* `20261204-233043-two-games-handover` PASS (109 steps, 215 s), first run: his piece sid 1 (slot #34, contents 100%, coating 100%) granted at
  49.25 s and handed over; her proxy on her Sam at 40.33 s (her clock; slot #34, condition set, 2 fields) and "The host handed
  you the cargo"; his game "The guest carries your cargo" and her partner body's new gear layout (cargo 1, the game's own model;
  B1 shows the case on her back); counts during: hers 1 on Sam, his 1 on the ground. Link drop: her proxy removed with
  DeleteBaggage, his `returned to the host (the link went): exactly once (this hand-over's return 1 of 1, 1 in all)` with 1 on
  the ground; after the link came back his gear line for her cargo 0. His save afterwards, loaded: 1 piece on the ground in his
  world, 1 on the ground in hers. Real saves unchanged, 0 game-server writes, the Steam stats guard on in both games.
* `20261204-233708-two-games-world-cargo` PASS (104 steps, 114 s): G68's scenario with caps2 `0x7` and the new refusal text
  (a case without an order is not carried by the hand-over); saves unchanged, 0 game-server writes, stats guard on.
* Not run: her pick-up from the pad (no native trigger yet), her drop / delivery of the proxy, her death's reload with the
  proxy, his own pick-up during the grant (unit-tested: `HostPickedUp` revokes, `CensusRevokes`), two PCs, an old-build peer
  (CAPS gate unit-tested).
* Review fixes (round 43; both scenarios now also check `@guest nolog` for a second answer to an answered request):
  `20261205-040245-two-games-handover` PASS (110 steps, 114 s): her request #1347813377 (a nonce id) processed once by the host,
  granted from the live read ("the host's piece read now: on the ground"), the link drop cleared the answers and returned his
  piece once, his save after: 1 piece; `20261205-040452-two-games-world-cargo` PASS (105 steps, 112 s): requests #1749549057 /
  #1749549058 each processed once, one info-log line each; in the race the live read said "on his Sam" (one owner). Saves
  unchanged, 0 game-server writes, stats guard on in both.

## GitHub issue #32: the net probe (`two-games-net-probe`; [world-sync.md](world-sync.md) "The connecting icon (#32)")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-net-probe -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, `ini net_probe=1` (a launcher ini test switch; the review fix
  took `ini gate_host_vanilla=1` out: that key is back to default 0, never exercised by this run), `start story 14 control
  200`: postgame Episode 15; `# covers: gate world-sync`).
* Steps: both games `net probe ON (<role>)` and the gate on; the login state logged once read; `world_sync 13` on each game
  (one at a time: `waitnew` counts from the previous step); the host walks 6 s, turns, walks 6 s, `?action
  teleport_to_partner` (optional: refused in a cutscene) and both stand 20 s; `world_sync 13`: `mirroring leaks 0` on both and
  the host's `net probe gate (host): icon off`. nolog: `still ON`, `mirroring flag leaked`, `net probe OFF`, `OTGC WRITE`.
* `20261209-182507-two-games-net-probe` PASS (45 steps, 92 s): host login 1 -> 2 -> 5 -> 7 with the icon ON 0.4 s (cause: a login
  attempt) and OFF at 7; guest 0 -> 2 -> 5 -> 6 -> 7, ON 0.4 s; then the host's login 7 -> 3 when she joined (one account for
  both test games), no new attempt, the icon stays off; no still-on, mirroring leaks 0 on both; saves unchanged, 0 writes.
  `20261209-182130` FAIL (the scenario: both `waitnew` after one `@both` action), `20261209-182316` FAIL (the prologue save:
  the walk ran into a cutscene and the teleport was refused). Not covered: a real safe-house exit (the room exit is not
  scriptable) and a vanilla structure call inside a mod scope (`gate_host_vanilla`: ctest only, so it stays default 0).
  This run proves the probe, not a fix: #32 is instrumented (the probe names the cause in a user's log), not fixed.

## GitHub issue #32, round 12: the login ticket guard (`two-games-login-stuck`, `two-games-login-ticket`; [world-sync.md](world-sync.md) "The connecting icon (#32)")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-login-stuck|two-games-login-ticket -SeedSaves
  story-pack -GuestSeed profile-only -Id <id>` (two games, `launcherini local-test`, `ini net_probe=1`, `ini login_ticket_guard=0`
  (the reproduction) or `=1` (the fix), `start story 14 control 200`; `# covers: gate`).
* Steps: both games in the world; the host's login state 7 -> 3 at the guest's login (reproduction), or the guest's ticket
  answer ignored on the host (`[gate] login: ignored a Steam ticket answer (this game is not waiting for a ticket: ... login
  state 7 stays`), with each game's own answer taken; a 100 s wait (the game's login retry delay since the last attempt;
  `20261211-183008` teleported 31 s after the login and started no attempt); the host's `dev_place 1 -1` (1878 m to the
  Distribution Center North of Mountain Knot City: a load and another region) and `?dev_place 0 -1`; then the icon.
* `20261211-184017-two-games-login-stuck` PASS (35 steps, 212 s; guard off): host login 0 -> 2 -> 5 -> 6 -> 7 (task 3) at 15.2 s,
  7 -> 3 at 24.0 s (the guest's login, task still 3); the region change at 134.8 s started an attempt at 136.5 s that hung:
  `icon ON ... login state 3, attempt 1, login task 3`, `still ON after 60 s ... gate dropped 0, ticket answers ignored 0`
  (the user's 2026-12-10 15:41 pattern); the guest stayed 7, icon off. Saves unchanged, 0 game-server writes.
  `20261211-183008-two-games-login-stuck` FAIL (the 31 s teleport above: no attempt, so no icon; it showed the 7 -> 3 with task 3).
* `20261211-184405-two-games-login-ticket` PASS (43 steps, 187 s; guard on): both `login ticket guard ON`; host takes his own
  answer (handle 6, state 2), the guest hers (handle 7); at 22.4 s the host ignored handle 7 (ours 6, login state 7 stays);
  after the same teleports no attempt, `net probe gate (host): icon off ... login state 7 ... ticket guard on (taken 1,
  ignored 1)`, the guest's icon off (ignored 0: the host's answer came before she started). No 7 -> 3, no still-on, no
  guard OFF, no OTGC write; saves unchanged, 0 game-server writes. The key's default flipped to 1 on this run.
* Not covered: a game alone on its Steam account (the Discord report, two PCs), and the guest receiving the host's answer
  (the host always logged in first here; the same guard runs on her game). An already stuck attempt is not cleared.

## GitHub issue #31: her copy follows his piece (`two-games-cargo-follow`; [coop-session.md](coop-session.md) "Her copy follows his piece")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cargo-follow -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, `@guest ini cargo_follow=1` (a launcher ini test switch);
  `# covers: world-cargo`). complete-100, not story-pack: the piece is a MaterialSmall (NameCode 0x0E3E8A4D = 238979661) lying in
  complete-100's world at (-1259.25, 353.36, 353.27), so in both worlds.
* Steps: the guest at `mknot-road` (about 75 m away), the host 2.6 m from the piece; `world_cargo 4`: its first place known, 1
  piece of hers there. A. The host's `dev_cargo 10 238979661 1` (the nearest on the ground) + `dev_cargo 3`: her copy found
  where his first lay and hidden there. B. He goes 4 m east of her and drops it (`dev_cargo 2`): her copy moved there, read
  back within 1 m; B1-B4 screenshots. C. Her `dev_cargo 10 238979661 1` + `dev_cargo 3` (within 10 m) and `dev_cargo 4`: on her
  Sam; the follow says hers. D. At the first place `world_cargo 4`: 0 pieces of that NameCode. No FAILED / NOT / `MORE than
  1 m` lines, no prop of his piece by her, no "cannot be handed over" line in her info log.
* `20261209-174850-two-games-cargo-follow` PASS (87 steps, 94 s): her slot #1505 hidden at (-1259.25, 353.36, 353.27), moved to
  (-1212.82, 292.01, 360.91), read back 0.000 m (the entity too, 3.5 m from her Sam); hers on her Sam; 0 left at the first place;
  saves unchanged, 0 writes, stats guard on. `20261209-174515` / `174658` FAIL at step A's ground adopt (the scenario: `+0x80`
  of a ground piece is not 0; then a wrong decimal NameCode), nothing of the follow.

## The v1.0.6 Local test report: a piece with no copy of hers (`two-games-cargo-spawn`; [coop-session.md](coop-session.md) "A piece with no copy of hers")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cargo-spawn -SeedSaves story-pack -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`, `@guest ini cargo_spawn=1`, story point 11; `# covers:
  world-cargo handover`).
* Steps: A. The host's morphine (Order 2, NameCode 0x2A49BC9E) from his back (`dev_cargo 10 709475486` + `dev_cargo 2`), he
  steps away: her `a piece of that NameCode asked there`, `made in her world`, read back within 1 m; his table sees it lie in
  both worlds; her count 1 on the ground. B. `world_cargo 5 709475486` + `waitworld 45 goto`, then `until ... => pad Y 400`
  (the game's Carry on Back) until `follow: she picked up her copy`; the host grants it, her proxy (`made in her world: no
  order key of its own`), his order's cargo slot (optional step), counts: hers 1 on Sam, his 1 on the ground. C. His
  `dev_cargo 3`: revoked, her proxy deleted, her follow `not in her world any more`, her count 0. D. He walks on and drops it
  again: made again. E. He picks it up: her made copy deleted, her count 0. F. Dropped a third time: `world_cargo 5`,
  `untilnew ... => pad Y 400`, her proxy, counts; the status lines (`3 asked, 3 made, 0 late, 0 refused, 1 deleted`; his
  owners 1 the guest). No FAILED / NOT / `MORE than 1 m` lines, no prop of his morphine for her, no OTGC write.
* `20261209-220552-two-games-cargo-spawn` PASS (127 steps, 87 s) and `20261209-221243-two-games-cargo-spawn` PASS on the final
  build (default 1): made about 260 ms after each ask, 0.000 m from his piece; each pad pick-up took one press; saves
  unchanged, 0 game-server writes. `20261209-220104` FAIL: pad X (not the pick-up; the B1 screenshot shows the game's own
  prompts on her made copy); `20261209-220334` FAIL at F: `until` matched B's line (now `untilnew`).
* With `cargo_spawn` default 1 the scenarios that test her request for a prop (`two-games-handover`, `-handover-net`,
  `-delivery`, `-mule-theft`, `-vehicle-cargo`, `-world-cargo`) pin `@guest ini cargo_spawn=0`; `20261209-221411-two-games-handover`
  PASS with it.

## Round 43 M9 G68: world cargo (`two-games-world-cargo`; [coop-session.md](coop-session.md) "World cargo")

* Run: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-world-cargo -SeedSaves complete-100 -GuestSeed
  profile-only -Id <id>` (two games, `launcherini local-test`; `# covers: world-cargo`).
* Steps: both `[config] world_cargo=1`, `[wcargo] <role>: world cargo on`, the CAPS both ways (`caps2 0x3`; `0x7` since G69, `0xF` since G67), `partner takes
  BAG1`. A. The host is given a Normal M case (`dev_cargo 1 1`) and drops it (`dev_cargo 2`): his table adds it, the guest
  makes its prop and reads it back within 1 m; she goes 3.5 m from it and takes four screenshots (A1-A4, the camera turned a
  quarter each). B. The guest's own case (`dev_cargo 1 2`, another NameCode) dropped: the host makes its prop (within 1 m),
  his table adds it from her world; B1-B4. C. Her request for his piece (`world_cargo 2`) is refused (`not possible`; a Normal M case without an order: G69 grants order cargo only)
  with her info-log line. D. The race: `world_cargo 3 1` on the host, her request and his `dev_cargo 3` pick-up back to back;
  at the end exactly one owner (the host), her prop of it removed. No FAILED / NOT / `MORE than 1 m` / props-off line.
* `20261204-224851-two-games-world-cargo` PASS (93 s): the guest's prop of his piece #837 (NameCode 0x486B35A7, sid 14,
  NormalMiddle) read back 0.000 m from his game's piece; the host's prop of her piece 0.000 m; the pieces near
  (-1153, 338) that lie in both saves matched as the same piece and not drawn; her request granted (test grant) and revoked
  0.4 s later by his pick-up: owners 1 the host / 0 the guest. Real saves unchanged, 0 game-server writes, the Steam stats
  guard on in both games.
* `20261204-225129-two-games-world-cargo` PASS (104 steps, 102 s; the screenshots added): the same, 0.000 m both ways (her
  prop 13.3 m then 3.8 m from her Sam, his 6.1 m from his), the refusal and her info-log line "The host's cargo cannot be
  handed over yet" (queued), granted at 86.78 s and revoked at 86.88 s, final owners 1 / 0 / 14 on the ground. Saves
  unchanged, 0 game-server writes, stats guard on. In the stills cases stand near the players (A3: one left of the host's
  body; B4: a standing case beside the host); which case in a still is the drawn prop is not marked (no pin, the native-UI
  rule).
* Development run: `20261204-224644-two-games-world-cargo` FAIL at scenario line 76 only: the refusal regex lacked the
  `(no proxy carry: G69)` text; A, B and C had worked.
* Not run: a real drop / throw / spill from the pad, a river or fall spill, lost cargo found by one player, a reload with
  pieces on the ground, two PCs, an old-build peer (the log line is unit-tested via the CAPS gate only).

### Round 46: M12 review fixes

`20261206-060247-two-games-grenades` PASS (91 steps): the smoke-prop step now matched `(smoke grenade, test): prop 'w_smoke_grenade' shown at`, not just any end of the throw; throw props are liveness-checked (PollProps) before DrawTick. `20261206-060419-two-games-catcher-link` PASS (69 steps): the catcher test paths still run in a hidden run after their new real-save gate, and the three Quads paired by place with the retreated list keyed by record key and component.

## Round 49 M15 G132 + M2 G13: logs, the session header and crash dumps (`two-games-crash-test`; [coop-session.md](coop-session.md) "Logs, session header and crash dumps")

* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-crash-test -Id g132-crash` (the launcher's Local
  test files as they are; covers `logs host-save`). The supervisor now also collects `stranded_together.prev.log` of both games.
* **`20261206-180202-two-games-crash-test` PASS** (47 steps, 89 s): both session headers (the host's `log rotations at start 1 (the last run's log:
  stranded_together.prev.log)`, `role host|guest, host_save 1`, Windows and GPU lines), `[crash] minidumps on` in both (the
  host's under `automation\out\crash`, the guest's under its instance's `automation\out\crash`), the peer lines on both
  (`mod build ... the same`, `scene hello caps 0xFFEF`); the guest's test dump `crash-...-test.dmp (522 KB): no exception (a
  test dump)`; the forced tick fault on the guest (`crash_test 1`): `[crash] test: the per-frame tick faults now`, `[mod]
  EXCEPTION in the per-frame sync`, `[coop] host-held save session STOPPED (guest)`, `[seh] absorbed 1 fault(s) ... passed to
  the game's report 0`, no real dump; 30 s later both games render (screenshots `01-*-30s-after-the-fault`), the host's link
  still up, both exit 0 by WM_CLOSE. `game\stranded_together.prev.log` is the previous log (the user's 0.5.1 run of Nov 16),
  moved back out of the game folder by the restore (`game-new\`). Saves unchanged, 0 game-server writes, stats guard on in both.
* Two earlier runs failed on the scenario, not the mod: a regex for the test dump's text, and a `waitnew` for a line logged in
  the same millisecond as the previous step's (now `waitlog`). The first run found two real bugs, fixed before the PASS: the
  dumps went to the real mod folder (crash::Init ran before automation::Start set its out folder; the stray empty `crash\`
  of that run was removed by hand) and ds.exe's own exit fault (after WM_CLOSE, exit code 0) left an empty `.dmp` and would
  have held the exit 20 s (now: nothing during the process exit; written as `.partial` and renamed; the launcher ignores
  empty dumps).
* Collect logs on that run (never on the real game folder): a scratch copy (`stranded_together\` with the host's log, .prev
  log, session.last.ini, link-status.json and a package.json; `instances\guest\` with the guest's files and its `crash\`
  test dump; the game's settings.cfg), then `build\Release\StrandedTogether.exe --collect-logs --game-dir <scratch> --out
  <scratch\out>`: `stranded-together-logs-local-<stamp>.zip` with 13 entries (mod/ 5, instances/guest/ 4 incl. the dump's
  note, game/settings.cfg, manifest.txt, saves.txt, summary.txt), missing `mod/launcher.log`, the dump listed and not packed.
  `Collect-Logs.ps1` (Windows PowerShell 5.1) on the same copy: the same 13 entries. No full SteamID, Windows user name,
  secret or join code in either zip.

## Round 49 M15 G131 (+ M2 G07 / G15): link stats and the one-PC Steam proofs (`two-games-link-stats`; [coop-session.md](coop-session.md) "Steam networking")

* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-link-stats -Id g131-stats` (the launcher's Local
  test files as they are, `launcherini local-test`, UDP on loopback; covers `link`).
* **`20261206-185010-two-games-link-stats` PASS** (30 steps, 71 s): `[config] steam_send_rate_min_kbs=256 steam_send_rate_max_kbs=1024
  steam_send_buffer_kb=1024` in both; both games' `[link] stats 10s: connected over udp, rtt 0-1 ms, jitter 0 ms, loss 0.0 %, ...,
  tx 29.7 KB/s (frames 28.6, ..., combat 0.9), rx 25.8 KB/s` (no Steam suffix on UDP); the host's link-status.json `"net":{...}`
  (loss_permille, jitter_ms, retransmits_per_s, tx_kbs, rx_kbs, the per-channel kbs, connecting_s 0, reject "", restarts 0).
  The host's `steam_selftest 1` in that UDP game: Steam ready; `steam=config; ...; result=ok` (SetConfigValue on the real
  steamclient); P the in-process socket pair: handshake 47 ms, frames 500/500, reliable 64/64, released 519/519; M
  SendMessageToUser(self) result 1, delivered at once in the same process; E our Messages-leg transports through our own
  SteamID: handshake 1906 ms, frames 300/300, reliable 32/32, released 837/837, the quick status read (loopback: ping -1,
  send rate 100 MB/s); verdict pass; the UDP link ran on (the next stats line). Saves unchanged, 0 game-server writes, the
  steam stats guard on in both.
* Three earlier attempts failed on the scenario, not the mod: no `start control` (the host never left the title), a
  `waitnew` after lines logged in the same 200 ms, the send config first applied on the Messages leg only (the pair is the
  connection leg; now both legs).
* Not provable on one PC: two processes on one account (one identity), relay / direct routes, NAT, real loss, the send-rate
  clamp on a real route, reconnect after a host relaunch over Steam (two PCs, two accounts).

## Round 49 M15 G131 impairment part (+ M2 G08): the -net profile (`two-games-*-net`; [coop-session.md](coop-session.md) "Steam networking")

* **The -net profile.** Both games' sends go through the UDP transport's lab impairment (session.ini `test_net_*`, hidden
  runs only; `[link] TEST impairment on this game's sends: +100 ms, jitter 0..60 ms, loss 30 per mille (bursts)` in each
  log): `ini test_net_latency_ms=100`, `ini test_net_jitter_ms=60`, `ini test_net_loss_permille=30`, `ini test_net_burst=2`.
  Each direction is +100 ms with a uniform 0..60 ms jitter and 3 % Gilbert-Elliott loss in bursts of 2 (mean), so the round
  trip is 200..320 ms (the 10 s `[link] stats` lines measured 227-257 ms) and both directions lose 3 %. The keys are allowed
  on top of `launcherini local-test` since round 49 (testenv_core LauncherIniOverrideAllowed); every -net scenario checks
  both TEST lines and one `[link] stats` line with an rtt of 150 ms or more. The Steam transport ignores the keys.
* The five -net scenarios: four copies of a clean scenario plus the profile (no regex loosened, no timeout raised) and a camp
  scenario built from `two-games-enemy-camp`'s steps:
  `two-games-launcher-local-test-net` (join, the save transfer, the shared vehicles, riding together; `-SeedSaves
  complete-100 -GuestSeed profile-only`), `two-games-follow-save-net` (the story follow save; `story-pack`),
  `two-games-hostsave-linkloss-net` (a 20 s and a 75 s link pull and the reconnects; `ini` files as the original;
  `complete-100`), `two-games-enemy-camp-net` (camp ownership: A, a 60 s dwell, B of `two-games-enemy-camp` with its pins;
  `complete-100`) and `two-games-handover-net` (the delivery hand-over and its link-drop return; `story-pack`).
  `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios <name> -SeedSaves <seed> -GuestSeed profile-only -Id g08-net`.
* **`20261206-190300-two-games-launcher-local-test-net` PASS** (106 steps, 185 s): the host's save (1792 chunks, 1762768
  bytes) received in 25.2 s (68 KB/s; the host's `sent completely .. in 25.5 s`; RESULT 35.4 s after the offer, her 9.3 s
  load included); the roadster bound and driven, both summons mirrored, the ride ACCEPTED and over; 311 link retransmits.
* **`20261206-191042-two-games-enemy-camp-net` FAIL** (scenario): the dwell put her 18 m from a MULE; her camp noticed her at
  once (phase 0 -> 5), stayed hers (as the rules say: a camp fighting her is hers) and fainted her, so B's goto was refused.
  Fixed in the scenario (she stays 25 m or more away). A and the dwell had held: 1 change, no silence back.
* **`20261206-191350-two-games-enemy-camp-net` PASS** (88 steps, 173 s): the proximity take `change #1, 1 in the last
  minute`; a 60 s dwell with the camp hers (the host's test HIT relayed and applied; `own changes 1, most in a minute 1`; no
  camp back, no silence back; no-owner>1s 0 and two-thinking 0 on both games); the calm back `(the host nearer ...); change
  #2, 1 in the last minute`; `own changes 2, most in a minute 1`; no `FLIP-FLOP` line. Three members were given back one by
  one during the dwell, each found in a MULE truck there (`follower .. in a vehicle .. given back`: by design, not network).
  After the run B's member steps were pinned to the look's member 02029 (the bare id pattern matched those older lines;
  this run's 02029 lines are at B: host 140.6 s, guest 133.7 s).
* **`20261206-191728-two-games-follow-save-net` PASS** (61 steps, 80 s): his order start to her verified follow 20.2 s
  (17.9 s unimpaired, `20261204-053009`); the follow save (138 KB) received in 2.5 s.
* **`20261206-191902-two-games-hostsave-linkloss-net` PASS** (53 steps, 259 s): the first save received in 25.9 s; the 20 s
  pull: `the link is back after 18.2 s`, 0.2 s after the pull ended; the 75 s pull: her QuitGame at 60 s, CONNECTED 0.4 s
  after the pull ended, the late-join offer 0.3 s later, the save (1774952 bytes) received in 28.0 s, she was in the world
  37 s after the pull ended.
* **`20261206-192336-two-games-handover-net` PASS** (114 steps, 102 s): his morphine granted to her, the link drop returned
  it exactly once, one piece in his world after his save.
* Every run: saves unchanged, 0 game-server writes, the Steam stats guard on in both games.
* The save transfer's bound: the reliable channel keeps at most 32 messages of 1 KB in flight (link_protocol.hpp
  kReliableWindow), about 32 KB per round trip. st_net_tests' save transfer simulation (the link's own sender, receiver,
  RTT estimator and the lab loss chain) gives 9.0 s on loopback, 15.6 s at +40 ms each way, 25.1 s at this profile (the run:
  25.2 s) and 38.4 s at +200 ms each way. Earlier loss detection (a RACK-style early retransmit on the sender) gained about
  1 s in that simulation and was not kept; a wider window is a protocol change (the RELACK's 32-bit map).

## Round 49 M15 G134: the final lean regression (`Run-Batch -Id m15-g134-regression`; [friend-test.md](friend-test.md))

Before the two-PC test: nine protected two-game scenarios of M1 and M4-M14, each run once, unchanged (no step, regex or
timeout touched), every one with the launcher-generated ini (`launcherini local-test`), on build `0.51.0+3f0a51-87` (the
working tree of round 49, after G130-G133). One batch id, one call per item (`-From k -Count 1`), the seed per item:

```
pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-launcher-local-test,two-games-gate-writes,two-games-enemy-camp,two-games-catcher-finish,two-games-host-pays,two-games-guest-gameover,two-games-follow-save,two-games-delivery,two-games-boss-puppet-story -Id m15-g134-regression -SeedSaves complete-100 -GuestSeed profile-only -From 1 -Count 1
# items 2-6 the same with -From 2..6; items 7-9 with -SeedSaves story-pack
```

| Run | Covers | Result |
|---|---|---|
| `20261206-200931-two-games-launcher-local-test` | join, the save transfer, vehicles, riding together (M10, M14) | PASS, 100 steps, 150 s |
| `20261206-201200-two-games-gate-writes` | the guest's game-server writes failed locally (M1) | PASS, 43 steps, 177 s |
| `20261206-201457-two-games-enemy-camp` | camp ownership take, dwell, give-back (M11) | PASS, 219 steps, 190 s |
| `20261206-201808-two-games-catcher-finish` | her hit finishing his catcher (M12, M13) | PASS, 66 steps, 80 s |
| `20261206-201928-two-games-host-pays` | her spend taken from his stock (M8) | PASS, 79 steps, 130 s |
| `20261206-202139-two-games-guest-gameover` | her Game Over, reload and teleport (M4) | PASS, 41 steps, 193 s |
| `20261206-202453-two-games-follow-save` | his order start, her story follow (M5) | PASS, 56 steps, 74 s |
| `20261206-202608-two-games-delivery` | her delivery of his order cargo, the porter loop (M9) | PASS, 158 steps, 96 s |
| `20261206-202745-two-games-boss-puppet-story` | the puppet Higgs story fight (M13) | PASS, 134 steps, 149 s |

9 of 9 passed on the first run; nothing needed fixing. Every run: the host's saves UNCHANGED (hash manifest), 0 game-server
write requests built (gate-writes: its 1 write kind failed locally, as designed), the Steam stats guard on in both games,
and no `EXCEPTION`, `session STOPPED`, `FLIP-FLOP` or byte-check mismatch line in either game's log. The M14 features and
the -net profile were proven earlier in round 49 and round 48 and were not rerun (lean testing). Build and unit tests on
the same tree: a clean full rebuild of every target (`--clean-first`: no compiler warning; the two known LNK4104 notes on
the proxy's `DllCanUnloadNow` / `DllGetClassObject` exports), `ctest -C Release -E "e2e|probe_private"` 109/109.

## Round 49 M15 G135: the README screenshot (`two-games-readme-shot`; [README](../README.md))

The README's two pictures come from a hidden two-game run on the launcher's own Local test files (`launcherini
local-test`), at 1920x1080 through two run options (the scenario itself keeps `graphics low`; the options replace its
settings):

```
pwsh -NoProfile -Command "& .\tools\testenv\Run-Batch.ps1 -Scenarios two-games-readme-shot -SeedSaves complete-100 -GuestSeed profile-only -Id m15-g135-shot -StartTestRunArgs @('-SettingsCfg','tools\testenv\settings-readme-shot.cfg','-GameSettings','tools\testenv\game-settings-readme-shot.cfg')"
```

`settings-readme-shot.cfg` is `LowGraphicsSettingsCfg` with `rendering_width` / `window_right` 1920, `rendering_height` /
`window_bottom` 1080, AO and SSR on and the shadow map size left to the game; `game-settings-readme-shot.cfg` sets the
graphics menu's `GraphicQuality` 3 (both games, scratch profiles only). (`--` before Start-TestRun's switches does not
survive `pwsh -File` from bash; pass them through `-StartTestRunArgs` as above.)

The scenario: both into the world (`start control 200`), the host's sky cleared (`dev_weather 0`) and his clock at 10:00
(`set_time_of_day 10`; her sky and clock follow through `bt_weather 2` and `time_sync`), the host to the river south-west of
Lake Knot City (`goto 1350 1050`), the guest 2.4 m to his left (`goto 1348.18 1051.25`: the complete-100 spawn faces
forward (0.566, 0.825), right (0.825, -0.566), and a goto keeps the facing, so both face the same way). Both cameras go
round (`pad none 1300 rx=32767`, about 180 degrees) to their fronts; frames standing and while both walk slowly towards
their cameras (`pad none 1 ly=-14000 keep`). No F9 menu, no dev overlay; the name tags read the role ("Guest" / "Host"),
as two games on one Steam account always do in the Local test. The game's own HUD stays (its blood gauge shows beside a
Sam who stands still, and also while walking).

| Run | What | Result |
|---|---|---|
| `20261206-203616-two-games-readme-shot` | exploration: 4 places (river SW of Lake Knot City, beside Lake Knot City, south of the Craftsman, the snow field west of the Weather Station), camera steps of 330 ms | PASS, 103 steps; the river (place A) chosen: the rock pillar, the tarred bridge and the snowy range behind both |
| `20261206-204037-two-games-readme-shot` | the guest 2.4 m to his RIGHT | FAIL on an optional `?waitnew` for the body line (it had come during the goto's own step); the pictures were taken: her view good, his had her at the frame's edge (the over-the-shoulder camera sits on the player's right) |
| `20261206-204432-two-games-readme-shot` | the guest on his LEFT (the scenario as it is now) | PASS, 64 steps, 94 s |

Chosen (looked at, at full size): `docs/images/readme-two-players.png` = the host's `02-host-front` (Sam left, Fragile right,
"Guest" over her; scaled to 1600x900) and `docs/images/readme-both-views.png` = `06-host-walk-b` and `06-guest-walk-b` of the
same moment side by side (each 960x540). All three runs: host saves UNCHANGED, 0 game-server write requests, the Steam stats
guard on in both games, both games exit 0.

## Round 49: M15 review fixes (`Run-Batch -Id m15r-fix`)

The M15 review's seven fixes (docs/coop-roadmap.md M14 "Status (round 49, M15 review)"). Only the scenarios whose code changed were rerun, once each, with `-SeedSaves complete-100 -GuestSeed profile-only`:

| Run | What it covers | Result |
|---|---|---|
| `20261206-213020-two-games-hostsave-continue` | coop_session.cpp's account line now logs only the last 4 digits (`the game runs as Steam account ...NNNN: its save folder is DeathStrandingDC\<account>` in both games); the host save path unchanged | PASS, 86 steps, 143 s |
| `20261206-213232-two-games-link-stats` | steam_owner.cpp's acquisition (the fault latch on the faulted paths) through the Steam selftest, the UDP link stats | PASS, 30 steps, 71 s |

Also: `tools\Test-Package.ps1` on a scratch package (`tools\package.ps1 -NoBuild -OutputRoot <scratch>`) with `-OldZip dist\StrandedTogether-0.50.0.zip`: 21/21, including the new check that neither Collect logs zip holds a fake account number (in a mod log line, a `DeathStrandingDC/<n>` path and launcher-settings.json) and the update test with a settings file the launcher accepts. The acquisition-fault restart limit is not provable in a hidden run (steamclient cannot be made to fault). Unrelated to these fixes: `st_road_rules_tests` (an untracked file of later work) fails one check on a name string.

## GitHub issue #2 part A: the pull (`cutscene-pull-probe`, `two-games-cutscene-follow-prologue`; [coop-session.md](coop-session.md) "Cutscenes together")

* The probe (solo, story pack point 15): `goto prologue-rain-cargo`, then place-mode `goto`s A..D across the rain
  shelter's trigger. **`20261207-152347-cutscene-pull-probe`**: B (199.56 170.73) starts the in-game cutscene; the later
  optional steps fail only because that cutscene runs (`goto refused: a menu, cutscene or scripted scene is running`). So
  a placement fires the trigger: the pull uses place mode, no virtual walk.
* Host first (two games, launcher inis, the guest stays at her spawn):
  `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-follow-prologue -SeedSaves story-pack
  -GuestSeed profile-only -Id i2-pull-host-first`. Checks: the guest's `cut pull: the host's cut #1 (kind 2) began`,
  `teleported to its trigger place`, `this game's own trigger fired`; the host's CUTPLAN; her set held for his plan or made
  into it at once (no CUTASK); linked on both; his skip; nologs: the host pulled, CUTASK sent, the host's "guest waits",
  `did not land`, `Sam is in the air`, the usual held / released / dropped / FAULT lines.
* **`20261207-152803`** FAIL at line 58 (`made into his plan at once`): pulled 105 m, fired after 0.1 s, but her set came
  1 s before his plan and sent CUTASK #1 (the host answered wait); linked all the same. Fixed: no CUTASK when the pull put
  her into his running cut; the step takes either order.
* **`20261207-153649`** PASS (84 steps, 190 s): pulled, fired after 0.1 s, `held here for the host's plan (the pull put her
  into his cut #1: he leads; no CUTASK)`, linked on both, `skipped here too`; the host logged `not for the guest's cut #1:
  the partner's cutscene follows this game's own`; saves UNCHANGED, 0 game server writes, 0 Steam Cloud uploads.
* Not run: guest first (the host pulled to her), the put-back, the far pull, the CUTASK fallback, 3a with his plan first.

## GitHub issue #2 part B: guest first (`two-games-cutscene-pull-guest-first`, `two-games-cutscene-relay-guest-first`; [coop-session.md](coop-session.md) "Cutscenes together")

* Guest first (two games, launcher inis, the host stays at his spawn):
  `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-pull-guest-first,two-games-cutscene-relay-guest-first
  -SeedSaves story-pack -GuestSeed profile-only -Id i2-pull-guest-first` (two parts: `-From 1 -Count 1`, then `-From 2
  -Count 1`). Checks: the host's `cut pull: the guest's cut #1 (kind 2) began`, `teleported to its trigger place`, `this
  game's own trigger fired`; her set held with CUTASK #1 or made into his plan at once (no CUTASK); his CUTPLAN; her held set
  released at his plan; linked on both; his skip; nologs: she is pulled, his reply refused, a put-back, `did not land`,
  `Sam is in the air`, the usual held / released / dropped / FAULT lines.
* **`20261207-155138`** FAIL only at two optional steps (the host's `reply wait: his copy runs for his own cutscene: he
  leads` and her answer line): his lead-in was 0.6 s shorter than hers, so his plan came first and she sent no CUTASK. A
  failed optional step fails the run, so those steps are gone; 3b is covered by `st_scene_rules_tests` (`TestCutRelayLead`).
* **`20261207-155359`** PASS (79 steps): the host pulled 105 m at her begin, fired after 0.1 s, his CUTPLAN, her set `made
  into his plan at once (no CUTASK)` (the plan 0.6 s old: she waited 0 s), linked on both, `skipped here too`; saves
  UNCHANGED, 0 game server writes, 0 Steam Cloud uploads.
* `two-games-cutscene-relay-guest-first` now runs with `ini cut_pull=0` (phase 1 stays covered as the path with the pull
  off; with it on the host is pulled first, which the scenario above covers). **`20261207-155533`** PASS (71 steps): held,
  CUTASK #1, `wait (his copy: absent)`, his own walk-in 32 s later, her held set released at his plan, linked, the skip.
* Not run: the CUTASK order after a pull (3b's `he leads` on the wire), the 3c extension past `cut_relay_wait_s`, the 3d
  drop, the put-back, the far pull, the CUTASK fallback (and its take-over of a waiting begin pull).

## GitHub issue #2 stage 3: the kind 1 pull (`two-games-cutscene-pull-kind1`, `-relay-kind1`, `-follow-kind1`; [coop-session.md](coop-session.md) "The kind 1 pull")

* Two games, launcher inis, story pack point 13 (cs02_s00850, row 16): one player's `dev_goto -215.7 375.1 0` from the spawn
  begins the demo there once its scene has streamed in (a kind 1 cut, no lead-in); the other stays at the spawn, 942 m away.
  `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-pull-kind1,two-games-cutscene-relay-kind1,
  two-games-cutscene-follow-kind1,two-games-cutscene-pull-guest-first -SeedSaves story-pack -GuestSeed profile-only -Id i2-stage3`
  (one part per call: `-From k -Count 1`).
* **`20261207-210835-two-games-cutscene-pull-kind1`** (H2, `ini cut_rows=0`, guest first) PASS (75 steps): the host's pull by
  her root sqCs02S00850 (it came 45 ms after her begin; teleported in the same tick), his trigger fired 1.2 s later, linked on
  both, his skip reached her. `20261207-205935` FAIL: the guest's game never reached the world (an environment stall, an
  `ERROR` window on the private desktop, a crash at its quit); `210510` FAIL: the scenario's own goto near the place began her
  demo (the pull worked as in 210835).
* **`20261207-211309-two-games-cutscene-relay-kind1`** (H3 a, default keys, guest first) PASS (80 steps): her armed row's set
  was not held (her kind 1 began first; the walk script's set never reached the bool set detour), so the host pulled for her
  unheld kind 1, linked, and his CUTPLAN found her copy linked (`already plays linked with his`). `211007` FAIL: the same, ending
  `held: not startable within 3 s: this game plays a cutscene of its own` (before that line existed).
* **`20261207-211632-two-games-cutscene-follow-kind1`** (H3 b, default keys, host first) PASS (81 steps): her pull deferred
  (`the host's plan leads it`), CUTPLAN 0.17 s after his begin, her follow's teleport 4 m behind his trigger place, her own
  trigger there began her copy, linked, never put back. `211444` FAIL only at the scenario's expectation of the follow's own start.
* **`20261207-211757-two-games-cutscene-pull-guest-first`** (H4, the `20261207-180955` regression) PASS (79 steps).
* **`20261207-215502-two-games-cutscene-follow-kind1`** (H3 b again after the stage 3 review fixes, batch `i2-review-h3b`) PASS
  (81 steps): her gate now waited for his CUTPLAN (`the host's plan leads it (waiting for his CUTPLAN)` 0 ms after the root),
  the plan came 47 ms later and the next gate said `the host's plan leads it (a followable row)`; the follow teleported her
  4 m behind his trigger place (859 m; the follow's new mission check passed as unknown: `no story summary read` on the
  guest), her own trigger began her copy, and the plan was dropped as `already plays linked` (her linked root's network is the
  plan's). Saves UNCHANGED, 0 game server writes.
* All: saves unchanged, 0 game server writes. Not run: the guest's pull against the plan (`the follow owns Sam`: unit tests
  only), the held CUTASK path on a kind 1 row (cs02_s00850's hold does not catch its set), a root waited past
  `cut_pull_root_ms`, the played-roots refusal in a game.

## GitHub issue #2: the cut_rows=3 proof and the default 3 (`two-games-cutscene-follow-rows3`; [coop-session.md](coop-session.md) "More followable demo rows")

* Two games, launcher inis, story pack point 13, `ini cut_rows=3`: the host `story_cut 5 59` to the scene of cs02_s01910
  (row 59, a scanned row, mission 60, play fact setter `script`: bound only at 3; its own network 3cde4883, trigger node: no
  walk-in), the guest `teleport_to_partner`, then the host's `story_cut 1 59 1` sets the play fact as the mission does, so his
  play fact watch plans it and her follow sets that script-set fact in her world.
  `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-follow-rows3,two-games-cutscene-pull-guest-first,
  two-games-cutscene-pull-kind1 -SeedSaves story-pack -GuestSeed profile-only -Id i2-rows3 -NoBuild` (one part per call:
  `-From k -Count 1`).
* **`20261207-220443-two-games-cutscene-follow-rows3`** FAIL (scenario, 60 steps): CUTPLAN 0.25 s after his set (`root not in the
  root table`), her follow set the fact (`0 -> 1`, wait loop left 0.26 s later, back to 0), both ran 14.4 s with no root
  (guid 0), then each game's own mission set row 48 cs67_s00100's play fact and both linked by its root sqCs67S00100; the cut
  ended 3 s later, before the scenario's skip. It also showed a mod gap: the host's plan for row 48 came as the next network
  of the followed cut, her own copy already played it, and the plan ended `held: not startable within 3 s: a cutscene is
  playing`; the chain plan had reset the follow, so her `followed cutscene is over`, end diff and wide lock never came. Fixed
  in cut_follow.cpp: a chain plan of a started follow keeps that run's end watch (`chain_end`, `ChainBackToEnd`), and the
  `already plays linked` drop also takes a chain plan.
* **`20261207-220921-two-games-cutscene-follow-rows3`** PASS (103 steps, 137 s): his CUTPLAN for row 59, her `this game starts
  the same network 3cde4883 ...: the play fact set; watching`, `the host's play fact back to 0 (past the wait loop): ok`; at
  +14.3 s both games' missions set row 48's fact by themselves, linked on both by sqCs67S00100; his chain CUTPLAN for row 48
  dropped on her as `already plays linked with his (its own copy): nothing to start`; his skip `SKIP sent`, hers `skipping here
  too`; her `followed cutscene is over (0 OTGC write requests)`, end diff and 30 s diff `unchanged`, the wide lock over with 0
  refusals; one cut begin on each game (no replay); row 59's network gone from both registries afterwards; her story 0 the
  same as his (Episode 2, crc 0x41CFDF14). Saves UNCHANGED, 0 game server writes.
* Regression of the kind 2 review fixes (default ini): **`20261207-221219-two-games-cutscene-pull-guest-first`** PASS (79 steps:
  host pulled 105 m, fired 0.1 s, her set made into his plan, linked, skip) and **`20261207-221359-two-games-cutscene-pull-kind1`**
  PASS (75 steps, its own `ini cut_rows=0`: pulled 942 m, fired 1.5 s, linked, skip). Saves UNCHANGED, 0 game server writes.
* The default is now `cut_rows=3`. Not run: a network-set scanned row (rows 51 / 52 share their network with hand-kept rows 1 / 5
  and start only after them; no other one is in the story pack's points), a persistent (`ldfp_`) scanned row, a follow that
  teleports her to a scanned row's scene, a walk-in scanned row (none in points 10-15).

## GitHub issue #2 r5 stage 0: catalogue data (`story-cut-census`; [coop-session.md](coop-session.md) "Stage 0 catalogue columns")

* Solo, read only, story pack points 10-13, the default ini (`cut_rows=3`): `story_cut 0` (the census, whose known list is
  now logged in parts so the whole list is in the log) and, at points 11-13, `story_cut 4` for the rows whose Scene came from
  the stage 0 scan (20, 24, 64, 110, 133) and the X2 rows 195, 196. `launcherini local-test` is not used: it needs role host.
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios story-cut-census -SeedSaves story-pack -Id i2-s0-census`
* **`20261207-233615-story-cut-census`** PASS (46 steps, 85 s; before the census split): the known list was cut at 1900 chars,
  but it already showed the X2 row 195 cs76_s02450 at points 11-13.
* **`20261207-233910-story-cut-census`** PASS (67 steps, 86 s): 72/72 story jump byte checks ok; census 26 known scenes at the
  start and point 10, 83 at points 11, 12 and 13. 82 of the 83 are rows whose Scene GUID is the same as before stage 0 (only
  rows 20, 24, 64, 110 and 133 changed, and none of them was among the loaded scenes); the 83rd is the new row 195, whose Scene
  abbb0936 resolves (`loaded, started` at 11-12, `loaded, activated` at point 13, 291 m from Sam; its network cca2f852 not in
  the registry). Rows 20, 24, 64, 110, 133 and 196 are `not loaded` at points 10-13 (their areas come later in the story).
  No FAULTED, no byte check failure, no crash dump; saves restored (only the scratch profile.dat changed, as in every story run).
* Not run: the new Scene GUIDs of rows 20, 24, 64, 110, 133 and 196 in a world that loads them (no story pack point has them),
  an X1 sub-root network in the registry (the sub-roots are unit-tested in `tests/story_rules_tests.cpp`), `cut_rows=4`
  in a game (stage 8 flips it).

## GitHub issue #2 r5 stage 1: Scene conditions, R1 or R2 (`two-games-cut-conditions-probe`, `story-cut-force`; [coop-session.md](coop-session.md) "Scene conditions: the stage 1 probe")

* Run 1, two games, launcher inis, story pack point 13: `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios
  two-games-cut-conditions-probe -SeedSaves story-pack -GuestSeed profile-only -Id i2-s1-cond`. Both probe rows 17 and 18
  first (critic C5), then 16, 40, 59, 62, and list the allow-list; the guest (lab tier, hidden run) sets fact #33
  `ldfp_00060_Cs02S01300_end` with the host at the spawn; then the host goes to row 40 and sets it too. `cut_follow=0` is not a
  launcherini switch, so the host stays away instead (C5's other choice).
* **`20261208-001502-two-games-cut-conditions-probe`** result FAIL from one optional step only (97 steps, 99 s): the
  `?waitlog 10 \[scene\] cut begin` after the host's set found no line (his row 40 Scene was activated and spawned at 9 m,
  its play fact 0: its area trigger did not fire within 10 s). The step is dropped from the scenario since (an optional step
  that fails still fails the run). Everything else passed: 110/110 story jump byte checks on both; both worlds resolve the
  same (877 scenes, 949 conditions, 283 distinct facts, 63 of the 153 allow-list facts). **R1:** the guest's set moved all
  three of her row 40 Scene copies (three distinct objects at three origins) from caches `0 1 0` / activated 0 to caches
  `1 1 1` / activated 1 within 0.1 s, as predicted; her row 18's `+0x271` went 0 -> 1 (still inactive: private room parent).
  Rows 17 and 18: `mirror would: never (parent private room ...); force would: refuse: parent private room` on both. Rows 16
  and 59: already activated. Row 62: present, inactive, `partly` (4 of 5 facts listed). No FAULT, no byte check failure, no
  OTGC write, 0 game-server writes, saves unchanged, both exit 0.
* Run 2, solo (launcherini needs role host): `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios story-cut-force -SeedSaves
  story-pack -Id i2-s1-force`. Rows 44 (critic C6's proof first) and 40: `story_cut 6`, `5`, `7`, 35 s, `story_cut 2`, the
  restore lines; row 17's refusal through `story_cut 6`; row 62 read only.
* Earlier tries (not cited as passes): `20261208-001820` (row 44 forced, played and restored; then `story_cut 2` with nothing
  to stop failed its step: it now answers ok), `20261208-002148` and `20261208-002441` (rows 44 and 40 forced, played and
  restored; row 62's force refused with no byte written: `story_cut 5 62` lands on ground 536 m above its origin, out of its
  285 m reach), `20261208-002751` and `20261208-003130` (a goto to z 200 / z 182 over row 62's origin: Sam fell to z
  ~149 and died, `root c100 (death)`). All of them: saves unchanged, 0 game-server writes, no violation, exit 0.
* **`20261208-003446-story-cut-force`** PASS (54 steps, 137 s): 110/110 byte checks. **R2:** row 44 cs56_s50120 `+0x260 0->1,
  +0x271 0->1; SetForcedActivation ok; activated 0 -> 1`, its network spawned 0.3 s later, played (bound, 8.4 s, no gs 0x40),
  AutoDestroy, `caches restored (2 of 2 bytes put back, 0 left as the game set them); re-asserted 0 time(s)`, forced state back
  to 0. Row 40 cs50_s01010 the same (1 of 3 copies, the one in reach), a real cutscene (gs 0x40, frames 0..1054, 17.9 s).
  Row 17 refused by the gate; row 62 `force would: ok` from afar. No FAULT, no OTGC write, 0 game-server writes, saves
  unchanged, exit 0.
* Not run: R2 on row 62 (no stand point at point 13), the guest's `story_cut 7` (lab tier) and `story_fact 1` on an int fact,
  the X2 rows' `_after` networks (not rows: `story_cut 6` cannot name them).

## GitHub issue #2 r5 stage 2: the activation gate and the put-back (`two-games-cutscene-follow-inactive`, `two-games-cutscene-follow-active`; [coop-session.md](coop-session.md) "The activation gate and the put-back")

* Two games, launcher inis, story pack point 13, `-GuestSeed profile-only`, `ini cut_active_gate=1` / `cut_follow_back=1`:
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-follow-inactive -SeedSaves story-pack -GuestSeed
  profile-only -Id i2-s2-inactive`, then `-Scenarios two-games-cutscene-follow-active ... -Id i2-s2-active`. The host goes to
  row 40 cs50_s01010 (`story_cut 5 40`), sets its gate fact #33 (sandbox tier) and plays it (`story_cut 1 40`: it does not
  begin by itself, stage 1); the guest stays at the spawn, 2815 m away.
* **`20261208-010301-two-games-cutscene-follow-inactive`** PASS (80 steps, 93 s): her three row 40 copies inactive (fact #33
  0 in her world): `cut follow: held: its Scene's condition is false here (activated 0): no teleport; network 50d50257... is
  not in this game's registry (23 networks); cs50_s01010 (row 40), origin -1986.0 -476.4, radius 30 m, activated 0 (3 copies)`
  in the same tick as his plan; `host cutscene kind 1 ...: guest held` (the presence as before); Sam at 305.86 1158.07 162.12
  before, during and after; no teleport, no put-back line; 110/110 byte checks, no FAULT, 0 OTGC writes, saves unchanged.
* Put-back tries (FAIL, not cited as passes; `two-games-cutscene-follow-back`, since replaced): `20261208-010503` (C7 shown:
  her copies activated by her own fact set, mission 75 not in progress, `teleported ... activated 1 (3 copies) ...; Sam is
  outside its scene's radius (its Scene is activated here)`, her copy started by its play fact 3.6 s later; the scenario's
  teleport regex expected the other target text), `20261208-010646` and `20261208-010823` (the clear of her fact #33 right
  after the teleport, to make the follow hold, is refused: `story fact #33 ... set refused: the game is loading`; `until`
  stops at a failed command). The put-back is not reachable this way: her game loads the teleport's stream ~1.8-3.6 s and
  her network spawns in that load. cut_follow_back stays 0.
* `20261208-011106-two-games-cutscene-follow-active` FAIL: teleported (C7 path), then `this game starts the same network ...
  (idle start; the host's play fact not needed here)` 1.8 s later: the AutoStart network had just spawned and was still idle,
  the idle start only ran its wait loop (gs 0x40, no root, `bound no`), never linked. Fixed: with the gate on, FollowCutscene
  waits up to 3 s for such a network's wait loop and sets the play fact there.
* **`20261208-011424-two-games-cutscene-follow-active`** PASS (88 steps, 102 s): her fact set (lab), her copies activated;
  his plan; `teleported 4 m behind the host's trigger place (...; activated 1 (3 copies); 2815 m away) ...; Sam is outside its
  scene's radius (its Scene is activated here)`; 1.8 s later `this game starts the same network ... (play fact ...)`,
  `linked (guid eecf297b...)` 31 ms after; his skip reached her (`skipped here too`); `the followed cutscene is over here (...;
  0 OTGC write requests while it ran)`. No FAULT, no byte check failure, saves unchanged. cut_active_gate defaults to 1 from here.
* Regressions with the new default (cut_active_gate=1, cut_follow_back=0): **`20261208-012033-two-games-cutscene-follow-kind1`**
  PASS (81 steps; row 16: `teleported 4 m behind the host's trigger place (...; activated 1 (1 copy); 859 m away)`, linked by
  her own trigger) and **`20261208-012204-two-games-cutscene-follow-rows3`** PASS (103 steps; row 59 followed, linked, row 48
  chained).
* Not run: the put-back in a game (unit tests only); a room_parent row's follow (rows 17 / 18 are not followable at point 13);
  the pull's activation refusal (no kind 1 pull of an inactive row was set up).

## GitHub issue #2 r5 stage 3: containment and resync (`two-games-cutscene-resync`, `two-games-cutscene-stuck`; [coop-session.md](coop-session.md) "Containment and resync")

* Two games, launcher inis, story pack point 13, `-GuestSeed profile-only`, `ini cut_resync=1` (+ a test key):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-resync -SeedSaves story-pack -GuestSeed profile-only
  -Id i2-s3-resync`, then `-Scenarios two-games-cutscene-stuck ... -Id i2-s3-stuck`. Both: row 16 cs02_s00850, the host at
  its scene (`story_cut 5 16`), the guest teleported to him, the host plays it by its play fact (`story_cut 1 16 1`), the
  guest's follow starts the same network, linked.
* **`20261208-015736-two-games-cutscene-resync`** PASS (109 steps, 120 s; `cut_resync_all=1`): her copy contained from its
  start (`containment on (host cut #1: cut_resync_all ...)`, `[stats] resync window on`), his skip reached her, at her copy's
  end `asked (host cut #1): reason 6`, the window opened (`at most 300 s`); the host `cut resync asked by the guest`, `armed
  (...; 3.0 s after her ask)`, the follow save `autosave0` 3.1 s later, `story follow offer (autosave0, cut resync): load #2`;
  her relays went again 10 s after her end; `the resync window is over (host cut #1): the host's save loaded here (world #1
  -> #2)`, `[stats] resync window over (...): 0 call(s) blocked in it`, `story follow verified (episode 2, main 4 ...)`. No
  FAULT, no byte check failure, saves unchanged.
* **`20261208-015950-two-games-cutscene-stuck`** PASS (93 steps, 134 s; `cut_skip_relay_test=1`): the host's skip `not sent
  (cut_skip_relay_test=1 ...)`; her copy still ran: `her copy of host cut #1 still runs 15.1 s after his ended (his cut 8.9 s,
  her start 0.1 s after his, not linked): skipped here (stuck-copy escape)`, `OnSkip called here`, the cutscene ended within
  3 s; containment from that moment, `asked (host cut #1): reason 5`; the host's offer `(autosave0, cut resync)`; her window
  over at the load (world #1 -> #2); verified. No FAULT, saves unchanged. cut_resync defaults to 1 from here.
* Regression with the new default (cut_resync=1, no test key): **`20261208-020442-two-games-cutscene-follow-mission`** PASS
  (94 steps, 130 s): `cut resync: none for host cut #1 (nothing of her copy diverged: no resync)`, no containment, no load.
* Not run: reasons 3 (teleport to a mission not in progress) and 4 (end diff moved) in a game (unit tests; the follow-mission
  regression did not diverge); the cap end of the window (a host whose follow save is given up); the unskippable stuck copy;
  a followed cutscene inside an open window (C9: unit tests only).

## GitHub issue #2 r5 stage 4: the fact mirror (`two-games-cutscene-mirror`, `two-games-cutscene-mirror-missed`; [coop-session.md](coop-session.md) "The fact mirror")

* Two games, launcher inis, story pack, `-GuestSeed profile-only`, `ini cut_mirror=2` (the default was 1, log only, until
  these passed):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-mirror -SeedSaves story-pack -GuestSeed profile-only
  -Id i2-s4-mirror`, then `-Scenarios two-games-cutscene-mirror-missed ... -Id i2-s4-missed`.
* **`20261208-025751-two-games-cutscene-mirror`** PASS (105 steps, 124 s; point 13, the guest sets nothing herself). Both
  sent `caps3 0x3`. Her `FACTREQ sent (the host takes FACTREQ)` was answered with `FACTS sent (the guest's FACTREQ; 64 of
  158 facts known in your world)`, and she resolved 64 of 158 (877 Scenes, 83 demo row Scenes). Her world equalled his, so
  nothing was applied at the start. The host went to row 40 (`story_cut 5 40`) and set `story_fact 1 38 1`. His mirror logged
  `your ldfp_00060_Cs02S01300_end 0 -> 1`, and 0.5 s later hers logged `applied ldfp_00060_Cs02S01300_end 0 -> 1 [F demo
  flag] (read by row 18 cs02_s01250, row 40 cs50_s01010; owner row 17 cs02_s01200 (not played by the host this session),
  row 58 cs02_s01300 (...))`. The `before` / `after` scene fields show her three row 40 copies going from `activated 0`
  (streaming condition false) to `activated 1`. His `FACTS sent (before the CUTPLAN ...)` came, then the CUTPLAN. She was
  `teleported 4 m behind the host's trigger place (...; activated 1 (3 copies); 2815 m away) ...`, `this game starts the
  same network 50d50257...`, the two linked and his skip reached her. Then `cut resync: asked (host cut #1): reason 3`,
  `the resync window is over ... (world #1 -> #2)`, `story follow verified`, and after that load `FACTREQ sent (a new world
  here)`. No FAULT, no byte check failure, no CUTASK, 0 OTGC writes, saves unchanged.
* **`20261208-030936-two-games-cutscene-mirror-missed`** PASS (92 steps, 143 s; point 15, the prologue rain; `cut_pull=0`,
  guest `cut_rows=0`). The host walked into the shelter and played cs00_s00200. His CUTPLAN was held on her side (`its network
  is not a catalogued demo scene's`). His cut ran on into cs00_s00220 (row 51) as the same cut #1, and when his root moved on
  the guest logged `deferred ldf_00010_Cs00S00200_AlreadyPlaying (hers 0, the host's 1): the host's cut of its row ended
  less than 2 s ago`, then `applied ... (the host's cut ended 2.2 s ago)`. Her row 1 Scene went from `activated 1` to
  `activated 0` (its streaming condition false), and `story_cut 6 1` showed `AlreadyPlaying 1` and `force would: refuse:
  AlreadyPlaying is set here`. He skipped cs00_s00220 too: `deferred ldf_00010_Cs00S00220_AlreadyPlaying ... runs`, then
  `applied ... (the host's cut ended 2.0 s ago)`, and her cutscene hold ended (`host cutscene over (31.5 s): guest
  released`). She went to `prologue-rain-cargo` and walked 11.3 m into the shelter with four pad pushes. No cutscene began
  on her side (no `[mission] cutscene start`, no root sqCs00S00200), and there was no resync (critic C8). No FAULT, saves
  unchanged. cut_mirror defaults to 2 from here.
* Fixes before the pass. Run `20261208-030019` failed on a deferral check placed before the host's skip: his flag rises only
  when his row 1 demo is over. Run `20261208-030214` had no apply, because his cut #1 ran on into cs00_s00220 and the mirror
  still counted row 1 as running; since then a row's part ends when his CUT's root moves to another row. Run
  `20261208-030529` applied the flag but its optional `until` walk failed the run: the guest was frozen by her 60 s
  cutscene hold behind his ongoing cut, and an optional step that fails still fails the run. The scenario now skips his
  second demo too and waits for her release.
* Regressions with the new default (cut_mirror=2), `-Id i2-s4-reg`: **`20261208-031631-two-games-cutscene-follow-rows3`**
  PASS (103 steps) and **`20261208-031847-two-games-cutscene-follow-prologue`** PASS (84 steps). The mirror was on with
  nothing applied or deferred.
* Not run in a game: the C14 falling-edge / force-fact deferral, the C15 success refusal, the C16 mirror-nested hold (no
  listener set an armed play fact) and the C17 CUTPLAN wait (in run 1 the fact came 14 s before the plan). These are covered
  by unit tests only (`tests/cut_mirror_rules_tests.cpp`).

## GitHub issue #2 r5 stage 5: the Scene override in the follow (`two-games-cutscene-force-follow`; [coop-session.md](coop-session.md) "The Scene override")

* Two games, launcher inis, story pack, `-GuestSeed profile-only`, `ini cut_mirror=0` (so nothing but the override can
  activate her Scene) and `ini cut_force=1` (the default was 0 until this passed):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-force-follow -SeedSaves story-pack -GuestSeed
  profile-only -Id i2-s5-force`.
* **`20261208-035444-two-games-cutscene-force-follow`** PASS (110 steps, 190 s; point 13, row 40 cs50_s01010). 110/110 byte
  checks on both (`force on`), both sent `caps3 0x6`. Her probe of row 17 logged `force would: refuse: parent private room
  (the room's instances Scene is per player)` (critic C20's negative case; read only). The host went to row 40, set
  `story_fact 1 38 1` in his world and played it (`story_cut 1 40`): `CUTPLAN sent`. Her follow logged `teleported 4 m
  behind the host's trigger place (...; activated 0 (3 copies); 2815 m away) ...: ok; Sam is outside its scene's radius (its
  Scene is to be forced active here)`. 3.1 s later: `cut force follow cs50_s01010 (row 40): +0x260 0->1, +0x271 0->1;
  SetForcedActivation ok; activated 0 -> 1, content 3, caches 1 1 1 (Scene ..., 1 of 3 copies; ok: the Scene)` and `forced its
  Scene active (...): its network has 30 s to stream in (host cut #1)`. 0.6 s after that, `this game starts the same network
  50d50257... (play fact ...): the play fact set; watching`, the containment came on (`her Scene forced active`), `cut begin
  #1`, and the two linked. His skip reached her, and `the followed cutscene is over here (host cut #1; at most 220 frames
  behind the host; 0 OTGC write requests while it ran)`. Then `cut resync: asked (host cut #1): reason 2, her Scene was
  forced active (the override)`. 0.9 s later: `cut force row 40: ended (her chain and his are over (host cut #1, 7.3 s after
  the override)): its forced state back to 0: ok; re-asserted 0 time(s); its condition caches are left for the resync
  load`. The host armed his follow (`cut resync: armed`) and offered autosave0. At her load (world #1 -> #2) the override was
  forgotten (`the override of cs50_s01010 (row 40) is gone (this world was replaced ...)`), then `story follow verified`.
  She went to the spawn (2816 m) and back to his place (`settled at (-1984.20, -475.00, 138.85)`) and waited 60 s: no `cut
  begin #2`. No hold, no FAULT, no byte check failure, no CUTASK, 0 OTGC writes, saves unchanged, both exited 0.
  cut_force defaults to 1 from here.
* Regressions with the new default (cut_force=1), `-Id i2-s5-reg`: **`20261208-040512-two-games-cutscene-mirror`** PASS (106
  steps; caps3 0x7; the mirror activated her Scene first, so the follow took the activated path and no override was made:
  `nolog cut follow: forced its Scene`) and **`20261208-040703-two-games-cutscene-follow-kind1`** PASS (81 steps, row 16).
* Scenario changes for the new default: `two-games-cutscene-follow-inactive` now sets `ini cut_force=0` (it tests stage 2's
  hold). The `partner caps3` checks in `two-games-cutscene-mirror` / `-mirror-missed` accept `0x[37]`, and those in
  `two-games-cutscene-resync` / `-stuck` accept `0x[2367]` (they still expected stage 3's `0x2`, which the mirror's default
  2 had already made `0x3`).
* Not run: the plan's row 62 (no place to stand within its streaming reach at point 13, stage 1) and a second row (row 44
  forces and plays but raises no gs 0x40, so the host sends no CUTPLAN for it). Covered by unit tests only
  (`TestForceFollow`, `TestForceFollowGate`): the 30 s no-network restore and hold, the cache restore when no resync came or
  it gave up, the 240 s cap, a busy network of the same Scene, and the re-assert.

## GitHub issue #2 r5 stage 6: area-arrival cuts (`two-games-cutscene-force-area`, `story-cut-census-14`; [coop-session.md](coop-session.md) "Area-arrival cuts")

* Two games, launcher inis, story pack, `-GuestSeed profile-only`, `ini cut_follow_area_s=60` (the default was 0 until this
  passed): `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-force-area -SeedSaves story-pack -GuestSeed
  profile-only -Id i2-s6-area`.
* Failed attempts on the plan's route (WW1 arrival at point 13), each restored, saves unchanged:
  * `20261208-043440-two-games-cutscene-force-area` FAIL: WW1's arrival intro (guid 0) ran 112 s, then cs04_s00310 (row 78)
    started with an episode change; the host's `area jump: in area 500` wait timed out.
  * `20261208-044046-two-games-cutscene-force-area` FAIL: both skipped the intro; her intro cutscene state stayed on and her
    area jump never completed. The host's s00310 plan waited with `an area change is under way` (her FollowBusy) and was
    held correctly: `his cut for this plan is over`. The early section follow linked the section intro 0.2 s apart.
  * `20261208-044631-two-games-cutscene-force-area` FAIL: with order 39 started, s00310 linked as her own copy 4.6 s after his
    (beyond the old 3 s); the story change then made her load the host's autosave and go to area 100. Not a clean round trip.
  * `20261208-045341-two-games-cutscene-force-area` FAIL: point 14, row 34 (activated at point 14 per the census): Scene
    activated, but `0 of the 17 in the registry`: no network spawns.
* **`20261208-045120-story-cut-census-14`** PASS (126 steps, solo, point 14): `story_cut 6` on the 56 area-200 rows.
  Activated at point 14: rows 34, 66, 102. Force ok: 22, 23, 24, 27, 33, 65, 69, 74. Private room refused: 25, 26, 28, 70, 71.
  Row 63 has no Scene GUID. Data for stage 8.
* **`20261208-045656-two-games-cutscene-force-area`** PASS (113 steps, 158 s; point 13, row 40, Central round trip). The host
  went to Central (200) and she followed; `@guest scene 11 120` held her next follow. The host went back to area 100, set
  `story_fact 1 38 1` and played row 40 (`CUTPLAN sent`). Her log at 93.7 s: `cut follow (area): the host's plan for his cut
  #1 (cs50_s01010, area 100) is waiting for her area (the host is in another area; this game in area 200): open up to 60 s
  while his cut runs (cut_follow_area_s)`. The mirror applied #38 at 91.3 s, still in Central. Hold released at 99.5 s: she
  landed by `facility nearest the host: Port Knot City`, `in area 100 with the host after 31.1 s`, then `this game is in his
  area (area 100) 16.0 s after his plan for cut #1 (cs50_s01010): his cut still runs: the follow goes on (a late link, no
  frame seek)`. Her network started and linked at 109.7 s, 948 frames behind; his skip ended hers (`the followed cutscene is
  over here`, 0 OTGC writes). `cut resync: none for host cut #1 (the fact mirror alone moved her facts...)`. No FAULT, no byte
  check failure, saves unchanged, both exited 0. cut_follow_area_s defaults to 60 from here.
* Regressions with the new default (`-Id i2-s6-reg`):
  * `20261208-050840-two-games-section-follow` FAIL: the scenario expected the old 2 s settle; the early follow landed her
    first (`not held (WW1, section #1: this game is in the same section)`). Scenario updated to accept it.
  * **`20261208-051104-two-games-section-follow`** PASS (66 steps): the early follow into WW1, she landed 5.8-5.9 s after the
    host (8-14 s in earlier records). The way back followed after the settle (the host's AREA while leaving carries no
    pending area, so the early way back was not exercised).
  * `20261208-050953-two-games-story-follow` FAIL: a stale regex (`story_guest_lock=0`, the default is 3); not stage 6.
    Replaced by:
  * **`20261208-051301-two-games-cutscene-follow-kind1`** PASS (81 steps, row 16).
* Not run: a cut that plays on arrival in a section with no intro of its own (critic C21: the plan's row 30 is unreachable
  from the story pack), R2 on an area arrival, and the host's late-link window on its own. Covered by unit tests only
  (`TestAreaArrival`).

## GitHub issue #2 r5 stage 7: script-set rows, guest first (`two-games-cutscene-relay-script`, `two-games-cutscene-relay-script-alone`; [coop-session.md](coop-session.md) "Script-set rows, guest first")

* Two games, launcher inis, story pack point 13, `-GuestSeed profile-only`, `ini cut_arm_script=1` (the default was 0 until
  these passed): `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-relay-script -SeedSaves story-pack
  -GuestSeed profile-only -Id i2-s7-relay59`, and the same with `two-games-cutscene-relay-script-alone` and `-Id
  i2-s7-alone59`. Row 59 cs02_s01910 (setter script, trigger node: critic C22): the guest goes to its scene origin
  (`@guest goto 255.6 863.5 0`), the host stays at the spawn 299 m off (inside the scene's 380 m radius, his copy waiting);
  her mission's set is the lab op `story_cut 1 59 2`.
* **`20261208-054416-two-games-cutscene-relay-script`** PASS (94 steps, 107 s). Her set held (`0 -> 0 (held back: her cut
  relay holds it)`), `CUTASK #1 sent to the host; a script-set row: held up to 20 s (cut_relay_script_s)`; the host answered
  wait (his copy present) and was pulled 300 m to her position at once. His `story_cut 1 59 1` there: `this game's own
  trigger fired at its place: cut #1 kind 1 after 2.4 s`, his CUTPLAN, and her held set made at it 2.5 s after the hold
  (`her held play fact set released at the host's plan`). Linked on sqCs67S00100 (the chain); his skip ended hers, `at most
  0 frames behind`, 0 OTGC writes, `cut resync: none`.
* **`20261208-054620-two-games-cutscene-relay-script-alone`** PASS (66 steps, 116 s). The same hold and pull; the host fired
  nothing, so his pull went back after 5 s (`she waits as before`). Her hold was released 20.0 s after it: `released: the
  host did not reach it within cut_relay_script_s (a script-set row's short hold); she plays cs02_s01910 (row 59) alone (...
  the fact read 0 before, 1 after)`; her cut #1 began and the network left its wait loop in the same tick; the chain's set of
  cs67_s00100 14.3 s in was not held (`her own demo triggers play alone (her released cutscene runs alone (its chain plays
  alone too))`); the gate opened again at its end 17.7 s after the release. The host's kind 1 pull for her cut was refused
  (no root within cut_pull_root_ms).
* Regressions with the new default `cut_arm_script=1` (`-Id i2-s7-reg`): **`20261208-055236-two-games-cutscene-follow-rows3`**
  PASS (103 steps; row 59 host first, now armed on her side) and **`20261208-055459-two-games-cutscene-relay-guest-first`**
  PASS (71 steps; a graph-set row's hold).
* All four: saves unchanged, no violation, no FAULT, no byte check failure, both games exit 0. cut_arm_script defaults to 1
  from here.
* Not run: rows 102, 109, 180 (no seed reaches missions 510, 590, 660 in their state) and a real script set (the lab op
  stands in for her mission and `story_cut 1 59 1` for his). Unit tests: `TestScriptArm` (tests/story_rules_tests.cpp).

## GitHub issue #2 r5 stage 8: the cut_rows=4 rows (`story-cut-force-14`, `story-cut-x2-probe`; [coop-session.md](coop-session.md) "Stage 8: the cut_rows=4 rows")

* Solo, story pack, `ini dev_tools=1` (the supervisor's launcherini needs role host, as `story-cut-force`):
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios story-cut-force-14 -SeedSaves story-pack -Id i2-s8-rev` and
  `pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios story-cut-x2-probe -SeedSaves story-pack -Id i2-s8-x2probe`. The rows
  were picked from the point-14 census `20261208-045120-story-cut-census-14` (critic C23).
* **`20261208-060600-story-cut-force-14`** FAIL (32 steps): row 24 cs03_s00150 forced at its origin (`+0x271 0->1;
  SetForcedActivation ok; activated 0 -> 1`), its network a99afbc5 spawned 0.3 s later and ran its wait loop, the play fact
  was taken and the wait node left 0.26 s later, but the step waiting for its cutscene root timed out: no gs 0x40.
* **`20261208-061101-story-cut-force-14`** PASS (57 steps, 88 s), the same with that finding as the pass line: the network
  stays busy past its wait node for 29.5 s without a cutscene (`story_cut 4 24`: `1 of the 38 in the registry`, busy), then
  `story_cut 2` (network Stop), `caches restored (1 of 1 bytes put back ...)`, `the scene's forced state back to 0: ok`. After
  it the Scene reads `activated 1 (predicted 1)`, caches 0 1 0, `+0x29B 1`. Refusals: rows 64, 110 `not force_safe`, row 126
  `parent private room`; rows 20, 133, 195, 196 `not loaded` at point 14. Cause of no cutscene (the archive): past its wait
  node the network runs node graphs that read mission 140's script `lds_00140`, finished long before point 14.
* **`20261208-061304-story-cut-x2-probe`** PASS (25 steps, a read): point 13, row 195 cs76_s02450's Scene activated
  (`ldfp_00065_progress`=1); `story_cut 5 195` put Sam at its origin; the Scene's content spawned (content 1, `+0x29B` 1) but
  `network cca2f852-17a6-1740-854e-63d2e5ad685c: 0 of the 0 in the registry` 3, 13 and 34 s after; no cutscene. The Scene's
  script spawns that network at Order 6's delivery (`MsgMissionSceneFromSequence`, a `BuildingPostId`), and its sequence ends
  on a result screen: no idle start can bring it up in the guest's world.
* All three: saves unchanged, no violation, no FAULT, no byte check failure, the game exits 0. Not run:
  `two-games-cutscene-row24` (the host cannot begin row 24 at point 14, so there is no CUTPLAN; no seed has mission 140 in
  progress) and `two-games-cutscene-x2-76s02450` (see the probe). `cut_rows` stays 3 by default. No unit test change beyond
  `TestCutRows4Proof` (tests/story_rules_tests.cpp: the row 24 / row 195 data the runs read).

## GitHub issue #2 r5 review fixes (`two-games-cutscene-force-follow` again; [coop-session.md](coop-session.md) "Review fixes")

* The one re-run for the review fixes: the override's world checks (GUID per Scene, the player entity and area, the busy
  skip) change the path stage 5's run proved. Two games, story pack, `-GuestSeed profile-only`, launcher ini local-test,
  `ini cut_mirror=0 cut_force=1` (the scenario's own):
  `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-force-follow -SeedSaves story-pack
  -GuestSeed profile-only -Id i2-review-force`.
* **`20261208-070006-two-games-cutscene-force-follow`** FAIL (73 steps): forced (`+0x260 0->1, +0x271 0->1;
  SetForcedActivation ok; activated 0 -> 1`), contained, reason 2 asked, `ended ... its forced state back to 0: ok`, the
  host's autosave loaded and story follow verified; the step waiting for `the override ... is gone (this world was
  replaced` failed: the new check forgot the override at the load's start (76.2 s, before the world serial moved at
  81.2 s), so the follow logged `(restored, or the override went off)`. Fixed: `storyjump::ForceFollowWorldGone`.
* **`20261208-070304-two-games-cutscene-force-follow`** PASS (110 steps, 185 s): the same, her copy at most 218 frames
  behind with 0 OTGC writes, `the world changed: the override is forgotten` then `is gone (this world was replaced: the
  load took its bytes with it)`, no replay after going away and back, row 17's probe refused (parent private room).
* Both: saves unchanged, no violation, no FAULT, no byte check failure.

## GitHub issue #2 extra D4: mission beats both ways (`two-games-cutscene-pull-beat`; [coop-session.md](coop-session.md) "Mission beats both ways")

* Two games, story pack point 13, launcher ini local-test, `-GuestSeed profile-only`, `ini cut_pull_beats=1` (the default
  was 0 until this passed) and `@guest ini cut_relay=0` (row 40 is a hand-kept row her relay arms; with the relay off her set
  is not held, so the kind 1 pull by its root is what is tested):
  `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-pull-beat -SeedSaves story-pack
  -GuestSeed profile-only -Id i2-d4-beat -NoBuild`. The host sets row 40's gate fact #38 at the spawn (the mirror applies it
  in her world), goes to the row's scene origin (`story_cut 5 40`); she goes 15 m east of it; her `story_cut 1 40 2` begins
  her copy; his pull; his `story_cut 1 40` at her place; linked; his skip.
* `20261208-080027-two-games-cutscene-pull-beat` FAIL (91 steps): every functional step passed (pulled 14 m, his copy 1.4 s
  later, linked on both, his skip ended hers); the `nolog [game] teleport: Sam is in the air` check tripped on the host's
  own 2.8 km `story_cut 5 40` goto from the spawn (snapped to z 500, landed at +2 s). The check is dropped (the pull's own
  landing is `did not land`).
* **`20261208-080230-two-games-cutscene-pull-beat`** PASS (101 steps, 90 s): her `0 -> 1 (made: not held)`, her `cut begin
  #1 ... (kind 1; area 100)` with root sqCs50S01010 (story, mission 75, row 40); the host's `cut pull: the guest's cut #1:
  its Scene (cs50_s01010, row 40) is activated 1 here`, `teleported to its trigger place (... 14 m from here ...)`, his
  `this game's own trigger fired at its place: cut #1 kind 1 after 1.3 s`, his CUTPLAN, hers `already plays linked with his
  (its own copy): nothing to start`, `linked (guid eecf297b...)` on both, `SKIP sent` / `skipping here too` / `skipped here
  too`. No `mission beat` refusal, no teleport of hers, no put-back of his, no FAULT, no byte check failure. Saves
  UNCHANGED, 0 game server write requests. `cut_pull_beats` defaults to 1 from here.
* Regression with the new default (`-Id i2-d4-reg`): **`20261208-080735-two-games-cutscene-force-follow`** PASS (110 steps,
  184 s; row 40 host first): her pull for his beat now reaches the activation gate (`not for the host's cut #1: its Scene's
  condition is false here (activated 0)`), and the follow forces her Scene, links and resyncs as in stage 5.
* Not run: rows 189-194's hold in a game (no story pack point reaches missions 1010-1030; `TestBeatArm` only), a beat's real
  walk-in (rows 41-47's Scenes are inactive at points 10-13), the guest's pull for a beat the plan does not bind.

## GitHub issue #2 extra D2: the host's order start mirrored (`two-games-order-mirror`; [coop-session.md](coop-session.md) "The host's order start mirrored")

* Two games, story pack point 11, launcher ini local-test, `-GuestSeed profile-only`, `ini story_follow_quicksave=0` (his
  automatic follow save off, so her world is not reloaded before the reads) and `@guest ini story_guest_order_mirror=3`:
  `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-order-mirror -SeedSaves story-pack -GuestSeed
  profile-only -NoBuild -Id d2-order-mirror`. The host completes his Order 2 by request (`story_order 2 2`) and starts Order 3
  (`story_order 1 3`, id 30). Point 13's Order 39 is not usable for this: it needs episode 4, her world is in episode 2 and
  the mirror never sets an episode.
* `20261208-083410-two-games-order-mirror` FAIL (36 steps): the mirror worked (`start requested here` 1.1 s after his ORD1,
  `started here: attempt 4 after 0.5 s`), but +3 s found one new piece of order 30 in her world (`held 0, other 1`:
  `DUPLICATE`): Order 3's start makes the President's body bag in both worlds. Her copy's delete was built from this
  (`cargostrip::MirrorDelete`, strip_order_cargo=1).
* `20261208-084219-two-games-order-mirror` PASS (73 steps, 86 s): the same with the delete: `#34: 0x770C1626 attr 0 case 6
  order 30 state 1 holder 0: deleted (DeleteBaggage)`, +15 s `no duplicate`, her Order 3 still running.
* **`20261208-084511-two-games-order-mirror`** PASS (86 steps, 109 s; the scenario with the follow-save phase): her ORD1
  `Order 3 (main, id 30)`, `start requested here (her attempt 1, episode 1 / hers 1; her pieces of it: 0)` 1.1 s later,
  `attempt 1 -> 4 here (0.5 s)`, `started here`; +3 s: her copy of the body bag deleted; +15 s: `0 (held by her Sam 0), 0 at
  the start request: no duplicate (1 copy(ies) of the host's order cargo deleted here)`, `her copy attempt 4 (still
  running)`; her `story 0` lists Order 3; her Order 2 still attempt 4; her `story_order 2 3` refused by the guest lock, `5 s
  after the refusal of Order 3 (id 30): still in progress here, done crc ... unchanged`; his `story_save 1` offered, her
  `story follow verified ...; orders in progress here: Order 3 (main, id 30)`, then `not mirrored: already in progress
  here`. No MISMATCH, no cut resync, no `[story] order mirror` line on the host. Saves UNCHANGED, 0 game server write
  requests, Steam stats guard on (both), no crash dump. `story_guest_order_mirror` defaults to 2 from here.
* Regressions with the new default (`-Id d2-regress`): **`20261208-085336-two-games-follow-save`** PASS (56 steps; his Order
  39 `not mirrored: it needs a later episode than hers (never set here: his follow save brings it)`, then `waits: a
  story-follow save of the host's is arriving`; his follow save, her verify and teleport unchanged; one follow-save
  request) and **`20261208-085501-two-games-guest-lock`** PASS (46 steps; her Order 5 / 6 completions refused as before;
  Order 5 `not mirrored: already in progress here`).
* Not run: value 3's pass-through of her own graph's start (no seed has her graph start his order), a walk-in cut of a
  mirrored order or the kind 1 pull on it (no order-start cut seed in the story pack; Order 3 has none at point 11), the
  cut_diff discount (unit tests), a mirrored order's fail in her world.

## GitHub issue #2 extra D1: the private room together (`room-together-wakeup`; [coop-session.md](coop-session.md) "Private room together (D1)")

**Removed for GitHub issue #27**: the feature, its keys, `dev_room` and the `room-together-*` scenarios are gone (the runs
below are the record; `20261208-093321` / `20261208-094509` stay in protected-runs.txt).

* R1, solo, story pack point 13 (Episode 2, area 100, Orders 5 and 6 running; Sam in a distribution centre's terminal room,
  2 m from room point 104): `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios room-together-wakeup -SeedSaves
  story-pack -NoBuild -Id d1-room-wakeup`. `dev_room -1` (the status), then `dev_room 0` (the nearest room point).
* `20261208-093321-room-together-wakeup` FAIL (line 37, 87 s): 9/9 byte checks ok; area 100: 46 room points, the nearest
  104 at 2 m; 6 story room rows pending (the first row 14 cs02_s00320). `WakeupPrivateRoomStateById(104) called (... the
  room flow's flags now 0x1)`, game state `PrivateRoom|bit35` then `PrivateRoom (0x8)`, and then nothing: no Loading or
  Setup in 40 s, Sam still drawn in the terminal room, the HUD gone (`zz-final.png`). The watch's stall rule then needed a
  black screen or its 300 s cap, so it did not flag it.
* `20261208-094509-room-together-wakeup` FAIL (the same step), with the record dump and the 30 s no-progress stall
  (`kNoProgressMs`): the record's vtable 0x143ED5140 and its bytes unchanged but a timer; `STALL: +30.1 s ... the room entry
  is off for this session`. Static RE of that vtable (room_together.cpp): record 1 is the room's own 3-state flow (enter:
  the room sound and the point's facts; idle: a queued room event; leave). It never loads the room or moves Sam; the lift's
  area change does that before it starts. So the command cannot carry her in from the field: `cut_room_together` stays 0
  and R2 (`two-games-room-together`) was not written or run.
* Both runs: saves unchanged, no `[gate] OTGC WRITE` (an OTGC read only), no crash dump. The game stays in PrivateRoom
  until the run ends (in a product session the watch's stall asks the resync, the session's own load).
* 2026-12-08 resume, all with `-Id issue-2-room`, `launcherini local-test`, saves unchanged, no `[gate] OTGC WRITE`:
  * `room-together-route-t` (story-pack, Route T): `20261208-160524` FAIL (PrivateRoom, nothing drawn, STALL +30 s).
  * `room-together-route-s` (story-pack): `20261208-161420` FAIL (Route S, the request alone), `20261208-162632` FAIL
    (bit 0: the flow never started), `20261208-162241` FAIL (bits 3: Sam at the origin in a grey void). The scenario now
    runs Route S2 (`dev_room 0 2 4`, the room Scene's facts first); not run yet:
    `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios room-together-route-s -SeedSaves story-pack -GuestSeed
    profile-only -Id issue-2-room`.
  * `room-together-probe` (complete-100, `-GuestSeed profile-only`): the guest's own lift entry on South Knot City's pad
    with the probe (`dev_room -3`), then the scripted exit (`dev_room -2`). R0 (the probe) worked every time; the exit
    FAILED and crashed her game about 3 s after the post (a minidump each time; the scenario's `nolog [crash] minidump
    written` guard): `20261208-162947` (exit v1), `20261208-182428`, `20261208-182930` (`@guest ini self_character=0`)
    and `20261208-183911` (`@guest ini room_outfit=suit`) (exit v2). No run is protected: none passed.

## GitHub issue #27: fewer teleports (`two-games-cutscene-pull-far`, `two-games-cutscene-short`, `two-games-move-fade`; [coop-session.md](coop-session.md) "Fewer teleports (issue #27)")

All with `-Id issue-27-teleport`, story pack, `-GuestSeed profile-only`, `launcherini local-test`; saves unchanged, no
`[gate] OTGC WRITE`, 0 game-server writes in each.

* `two-games-cutscene-pull-far` (the default keys, `ini cut_rows=0`): the host walks in on row 16 cs02_s00850 (30 s) with
  the guest at the spawn. `20261209-115622` PASS: `cut pull: not for the host's cut #1: the place is farther than
  cut_pull_max_m (the place 942 m from here, the cutscene 30 s)`, no teleport of hers. Before it, the host's `move_fade 1`
  test cover: 23/23 byte checks, the game's fade state 1 -> 2 (black, +0.03 s) -> 3 (fading in, +0.73 s) -> 0 (+1.76 s).
* `two-games-cutscene-short` (`ini cut_short_s=60`, so the 30 s row counts as short): `20261209-115800` FAIL (scenario only:
  the held line's distance is to the scene origin, 859 m), `20261209-115917` PASS: `cut follow: held: a short cutscene
  (under cut_short_s): no teleport, she plays it only when near (cs02_s00850, 30 s; 859 m away)`, no pull, no teleport.
* `two-games-move-fade` (two-games-story-follow with `ini move_fade=1`, `ini story_follow_near_m=0`): `20261209-120532`
  PASS: `[move] fade: cover #1 (story follow): FadeOutScreen(Black, Immediately)`, the teleport, `FadeInScreen(Black,
  Middle) 0.70 s after the move`; the guest's screenshot `02-guest-covered` is the game's own black (its HUD lines stay).
* Regressions: `20261209-120032-two-games-story-follow` PASS (`story follow: no teleport to the host: she is 0.0 m from him
  already`; the story scenarios now accept that line or the teleport), `20261209-120204-two-games-cutscene-follow-kind1`
  PASS (the 859 m plan teleport of the 30 s row kept), `20261209-121038-two-games-cutscene-follow-kind1` PASS (the same
  with `move_fade=1`: covered, faded in 0.72 s later, linked), `20261209-120318-two-games-flashback-follow` PASS (now also
  the move guard's lines: refused in either room and 10 s after leaving, then allowed again, on both games).
* The scenarios whose config line said `cut_pull_max_m=0` now accept any value; the far pulls
  (`two-games-cutscene-pull-kind1`, `-pull-beat`, `-relay-kind1`, `-relay-script`, `-relay-script-alone`) set
  `ini cut_pull_max_m=0` (not rerun for this issue).
* **Follow-ups (2026-12-10, `-Id b-open`)**, the reruns the note listed, all on the current build:
  `20261209-235221-two-games-cutscene-pull-kind1`, `-235329-...-pull-beat`, `-235455-...-relay-kind1`,
  `-235844-...-pull-guest-first`, `20261210-000006-...-follow-prologue`, `-000126-...-fragile`, `-000241-...-fragile-host`,
  `-000349-...-follow-rows3`, `-000556-two-games-section-follow` PASS. `-relay-script` and `-relay-script-alone` FAILED
  (`20261209-235606` / `-235726`): their row 59 (cs02_s01910) is 14 s, under the default `cut_short_s` 15, so `cut pull: not
  for CUTASK #1 ...: a short cutscene (under cut_short_s): nobody is moved`. Both now set `ini cut_short_s=0` too (the pull's
  mechanics, as with `cut_pull_max_m=0`): `20261210-000820` / `-000954` PASS. `two-games-guest-gameover` (complete-100):
  `20261209-234502` PASS, the Game Over teleport under `[move] fade: cover #1 (Game Over)`, faded in 0.70 s after.
  `two-games-host-faint` (complete-100) now also checks the fade over the regroup's teleport: `20261210-001146` and
  `-001323` FAIL on a scenario line (`this game's Sam \(his Sam\)`: the launcher's Local test files carry the launcher's
  character choice, here `Mama (variant)`; the own-Sam lines of it and `two-games-fasttravel-follow` now take any name),
  `20261210-001451` PASS: `cover #1 (the regroup)` over the offer's teleport and `cover #2 (the regroup)` over her faint's,
  each faded in 0.71 s after; she ended 0.1 / 0.3 m from him. Not seen: the fade over the fast travel follow (no hidden fast
  travel ends) and over the section arrival's snap (none happened in the section-follow run: she landed at his position).

## GitHub issue #2 extra D3: flashback movies together (`flashback-lab`, `two-games-flashback-follow`; [coop-session.md](coop-session.md) "Flashback movies together (D3)")

* P1, solo, story pack: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios flashback-lab -SeedSaves story-pack
  -NoBuild -Id d3-flashback-lab`. Point 13 (field): `dev_flashback -1` logs the network NOT registered; point 12 (the room):
  `dev_flashback 2 0` (req_sq_cs01_s00750, 480 frames), then point 12 again and `dev_flashback 6 0` (req_sq_cs03_s00400,
  1170 frames) skipped by `scene 2` / `scene 4`.
* P2, two games, story pack + `launcherini local-test`, `ini cut_movie_follow=1`: `pwsh -NoProfile -File
  tools\testenv\Run-Batch.ps1 -Scenarios two-games-flashback-follow -SeedSaves story-pack -GuestSeed profile-only -NoBuild
  -Id d3-flashback-follow`. The host loads point 12, the guest's story follow brings her into her own room, the host's lab
  op `dev_flashback 6 0` makes his flashback; his read-only watch sends MOVIE; the host pauses and skips.
* `20261208-102148-flashback-lab` FAIL: the movie ended after 8.1 s where the step waited for 16 s: sequence frames are 60
  per second (480 frames = 8 s). `MovieMs` and the regexes fixed.
* `20261208-102717-flashback-lab` PASS: 22/22 byte checks; both flashbacks began 0.1 s after the facts were set (game state
  Movie 0x40000), the GameMovie +0x10 MovieResource GUID the table row's (bddd3a49 for cs03_s00400); the first played to
  its end (8.1 s), the second was skipped through the cutscene pause at 6.2 s of 19.5 s. About 18 s after the first one
  the room's own graph lifted Sam out (cut-in sqCs50S00911, Loading); the vanilla room keeps him 44 s+ (run
  20261204-103147), so the lift-out follows the flashback, not the mod. Saves unchanged, 0 game-server writes.
* `20261208-103056-two-games-flashback-follow` FAIL: scenario only (`@both` status action: the guest's line predated the
  host's `waitnew` step); split into one action per game.
* `20261208-103230-two-games-flashback-follow` PASS: host `his flashback #1 req_sq_cs03_s00400 began ... MOVIE sent`; the
  guest played it 0.0 s in, the same movie bddd3a49, linked on root ad298577 `sq_cs03_s00400_SequenceNode_Sequence`
  (kind 3, private room); his PAUSE relayed (her Skip item hidden), his SKIP relayed (`skipped here too`), MOVIE end
  reached her. Both saves unchanged, 0 game-server writes.
* `20261208-104318-two-games-flashback-follow` PASS (81 steps, 108 s): the same with the guest's new gate (her room
  playable: StayPrivateRoom bit 39, seen as 0x8000000008 in both earlier runs; no menu or terminal bit). `cut_movie_follow`
  defaults to 1 from this run (until the D1-D4 review below put it back to 0).

### 2026-12-08: the set gate and the default back to 1 (devdash `issue-2-flashback`)

A vanilla flashback plays only as Sam leaves the room, and the room's own exit tail lifts him out after it (scratchpad r8
`flashback.md`); the crash of run 20261208-111900 (ds.exe+0x282D327) is a flashback set while Sam's SequenceComponent was
bound to that exit tail. Built: the set gate (Sam bound, or the room's exit facts), the exit-path op
`dev_flashback <row> <cliff> 1`, the after-movie log lines. Runs, one at a time:
`pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios <name> -SeedSaves story-pack [-GuestSeed profile-only] -Id issue-2-flashback`.

| Run (`build-testenv\runs\`) | Result and cause |
|---|---|
| `20261208-190514-flashback-lab` | FAIL: 29/29 byte checks, but the idle room's Sam has NO SequenceComponent (read as unreadable, so the gate was shut) and `sqn_common_change_clothes` is not registered in the idle room (the exit-path op cannot run there). Fixed: no component is free (event 2's own test starts with it); the exit op refuses without the network. |
| `20261208-190750-flashback-lab` | FAIL on the scenario only: a `waitnew` missed a status line logged in the same tick as the one before it. |
| **`20261208-190903-flashback-lab`** | **PASS** (46 steps, 77 s): Sam free in the idle room (gate open); `dev_flashback 6 0 1` refused (no change-clothes network); `dev_flashback 2 0` played 8.1 s; Sam bound during the movie and again from +1.3 s after it (+0x50 set, +0x78 0) until the lift; the second `dev_flashback` refused by the gate (`her Sam is bound to a sequence`); `term_exitprivateroom` 1 and the lift at +18.1 s. Saves unchanged. |
| **`20261208-191626-two-games-flashback-follow`** | **PASS** (90 steps, 204 s), NO `ini cut_movie_follow` (the default 1 through the launcher ini): her follow 0.0 s in, the same movie bddd3a49, his skip relayed; both Sams bound from +1.3 s after the movie; his second `dev_flashback` refused by the gate; both left their rooms by their own lift 17.9 s after the movie; no crash dump; saves unchanged, 0 OTGC writes. `cut_movie_follow` defaults to 1 from this run. |
| **`20261208-191919-two-games-story-follow`** | **PASS** (55 steps, 87 s): regression with the default 1; the scenario now uses `launcherini local-test` (the launcher's ini writes the `host_save=1` and `dev_tools=1` it set by hand). |

Not proven: the host's REAL leaving flashback (his exit prompt; no hidden run can press it, and the change-clothes network the
exit-path op needs is not registered in the idle room), so his side is proven on the play path only.

## GitHub issue #2 D1-D4 review fixes (final runs; [coop-session.md](coop-session.md) "Review fixes (D1-D4)")

Batch `issue2-review-final` (devdash), all two-game, story pack seeds, `-GuestSeed profile-only`, launcherini local-test,
one scenario per call: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-flashback-follow,
two-games-order-mirror,two-games-cutscene-follow-kind1,two-games-cutscene-pull-guest-first,two-games-story-follow,
two-games-cutscene-mirror,two-games-cutscene-force-follow -SeedSaves story-pack -GuestSeed profile-only -NoBuild -Id
issue2-review-final -From N -Count 1`.

| Run (`build-testenv\runs\`) | Result and cause |
|---|---|
| `20261208-111900-two-games-flashback-follow` | **FAIL**: the scenario then had a second host lab flashback (row 2, played whole) 2.5 s after the first ended. The guest's follow played it 0.0 s in while her room was at 0x8000000048 (the `RoomBlock` fix works), but at its end BOTH games crashed at ds.exe+0x282D327 (a worker thread, read 0x100; the host's crash is on the lab path, no follow code). A flashback set in the room's after-flashback flow is unsafe: the 45 s after-flashback window was added. Saves unchanged, 0 game-server writes. |
| `20261208-112527-two-games-flashback-follow` | FAIL on the scenario only: the expected refusal of the second `dev_flashback` as an optional action fails the run (a failed optional step does); the refusal was logged, no crash. The step is now an `untilnew` on the refusal line. |
| **`20261208-112746-two-games-flashback-follow`** | **PASS** (89 steps, 103 s): P2 with all D3 review fixes; the host's req_sq_cs03_s00400 played in her room 0.0 s in, skipped by his skip; his second `dev_flashback` refused by the window; no crash dump; she was lifted out of her room 17.9 s after her followed flashback ended (the reason `cut_movie_follow` stays 0). |
| **`20261208-112935-two-games-order-mirror`** | **PASS** (88 steps): D2 with the delete gate: the pass ran at +3.1 s in a clean world, `#34 ... order 30 state 1 holder 0: deleted`, `no duplicate` at +15 s, her Order 3 still running; no `waits` / `DROPPED` / `kept`. |
| **`20261208-113129-two-games-cutscene-follow-kind1`** | **PASS** (81 steps), regression. |
| **`20261208-113248-two-games-cutscene-pull-guest-first`** | **PASS** (79 steps), regression. |
| **`20261208-113419-two-games-story-follow`** | **PASS** (55 steps), regression. |
| **`20261208-113553-two-games-cutscene-mirror`** | **PASS** (106 steps), regression. |
| **`20261208-113749-two-games-cutscene-force-follow`** | **PASS** (110 steps), regression with `cut_arm_beats=0`. |

Every run: saves unchanged, 0 game-server write requests, no `OTGC WRITE`. The D4 pull-beat run was not repeated: the review
changed only the arming of rows 189-194 (now `cut_arm_beats`, default 0), which its run (`cut_relay=0`) never used.

## Character choice: either player Sam or Fragile (`two-games-chars-swap`, `two-games-chars-same`; [real-partner-body.md](real-partner-body.md) section 5)

* Two games on the launcher's own Local test files, story pack point 15 (the prologue rain, the starting suit), the picks
  named in the scenario (`@host ini my_character=...`, `self_character=1` for a Fragile pick: the Local test's pickers
  live in the launcher's settings, which a hidden run only reads; `LauncherIniOverrideAllowed` takes both keys):
  `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-chars-swap,two-games-chars-same -SeedSaves
  story-pack -GuestSeed profile-only -Id chars-mod` (two parts: `-From 1 -Count 1`, then `-From 2 -Count 1`).
* **`20261207-165221-two-games-chars-swap`** PASS (50 steps): host Fragile with the self view, guest Sam. Each game sends
  its pick (`'fragile_suit' (body_id 16)` / `'sam' (body_id 1)`), no `my_character=... ignored`; the host is the texture
  sender (`look #1 sent: colour 5`, `guest has 1 of the look's blob(s) cached`), the guest the receiver (`partner look
  ca322fc6: complete for colour 5 (... made here 1)`); the Sam guest has no remembered suit colour pick; his voice is
  muted, hers plays. Screens: the host sees his own Fragile (light grey, blue piping) and the guest's Sam in the
  starting suit; the guest sees her own Sam and the host's Fragile.
* **`20261207-165416-two-games-chars-same`** PASS (55 steps): both Fragile with the self view; textures both ways at once
  (texture_share's one dispatcher), no refusal or malformed message; gold on the guest reaches the host as colour 16
  while his own look stays colour 5. Screens: two Fragiles on each; after the gold her Fragile is gold and his light
  grey on both screens.
* Both: saves unchanged, 0 game server writes, no violation, both games exit 0.

## Character choice D5: cutscenes never show Fragile in place of Sam (`two-games-cutscene-fragile`; [real-partner-body.md](real-partner-body.md) sections 43.4-43.5)

* `two-games-cutscene-pull-guest-first`'s route on the launcher's Local test files with both players `fragile_suit` and the
  self view: `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-cutscene-fragile -SeedSaves story-pack
  -GuestSeed profile-only -Id d5`. Both games wait for `[self] cutscene: Sam shown` and the immediate partner hide
  (`[sync] a cutscene here: the partner body hidden at once` or `[sync] partner in a cutscene: its body hidden at once`); the
  host's line is the pull's forced one. `nolog` has no window, so "no `[self] showing` while the cut runs" is read from the
  logs after the run.
* **`20261207-172347-two-games-cutscene-fragile`** PASS (75 steps): Sam shown and the partner hidden in the cutscene's first
  tick on both games, no `[self] showing` after either cut began; screenshots `02*` / `03*` of both windows show one Sam each
  and no Fragile. `20261207-172155` failed first (the host's `waitnew` window opened after the pull had already happened, and a
  boot-time "state cannot be read" false alarm): both fixed.
* **`20261207-172546-self-view-edges`** PASS (79 steps, the gameplay regression with the bound signal on for Fragile): no
  cutscene edge in play, Fragile shown throughout. The trike was not mounted on this route, ladders and ziplines not run.
* All: saves unchanged, 0 game server writes, no violation, every game exit 0.
* **`20261207-173330-two-games-cutscene-fragile-host`** PASS (`two-games-cutscene-fragile-host`: the host Fragile with the
  self view walks in, the Sam guest is pulled; `two-games-cutscene-follow-prologue`'s route): host `[self] cutscene: Sam shown
  (state 0x800080000 ...)` and the guest's Sam body hidden at once in the same tick; guest: his Fragile body hidden at his first
  hidden pose, then the pull's forced rule (`... the self view is off (the mod started this game's copy of a cutscene: the pull
  ...)`). Screenshots `02` / `03` of both windows: Sams only. The host's self_voice let a cutscene talk through (`passed 1`).

## Friendly fire (`two-games-ff-shots`, `two-games-ff-off`, `two-games-ff-melee`, probe `two-games-ff-probe`; [coop-session.md](coop-session.md) "Friendly fire")

The host's launcher toggle: `@host ini friendly_fire=1` is the line the launcher's **Friendly fire** box writes (the launcher
side is `launcher_core_tests` FriendlyFireSettings). All four on the 100% save:
`pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios <name> -SeedSaves complete-100 -GuestSeed profile-only -Id friendly-fire`
(complete-100, not story-pack: the assault rifle and two-games-shots' outcrop). Area `friendly-fire` in test-areas.txt.

* `two-games-ff-shots`: the rule on in both games over CAPS3; on the outcrop at -1153.4, 338.0 placed as two-games-shots
  places them (at `mknot-road` her rifle does not fire, as two-games-shots found); C her rounds kept on his Sam, C' his on
  hers (his stamina is gone after C: `dev_refill`, B, the rifle again); then apply tests 0x117 / 0x10B / 0x16D (logs only).
  Round 13: the re-aimed rounds go to her chest, where the gear she carries takes most of them (`a replay hit a part of our
  Sam: kept (friendly fire)`). The builder's C' accepted those alone; after the fixer's review C' fires two bursts and needs
  at least one round kept on her Sam herself (`replay hit on our Sam: kept (friendly fire)`, the status's `kept` >= 1: that
  count is the Sam filter's, her Sam only). `20261212-023818` PASS: 4 on her, 8 on her gear.
* `two-games-ff-off`: no key for the host, `@guest ini friendly_fire=1` (ignored); both `rule off`, her rounds dropped.
* `two-games-ff-shots-oldpicks` (round 13 A/B, not in a lean set): two-games-ff-shots with `@host ini my_character=sam`,
  `self_character=0`, `@guest ini my_character=fragile_suit`, `self_character=1` over the launcher's picks (the picks of the
  2026-12-08 passes).
* `two-games-ff-melee`: `ff_melee=1` on both (now the default); A his real pad X at 1.5 m from her body (the query lane's
  hit, FHIT, her stamina), B hers on his (he stands 3 m in front of her first, so she is placed on the road), C a test FHIT
  6 m off: dodged.
* `two-games-ff-probe` (`# select: probe`, `@host ini enemy_phit_probe=1`): pad X at 3 / 1.5 / 0.8 m, RT, B and X with LT,
  the ephit watch and the ff probe on.

| Run (`build-testenv\runs\`) | Result and cause |
|---|---|
| `20261208-195440-two-games-ff-shots` | FAIL: the probe's pad X at the outcrop's edge took a rope down the cliff; her rounds went into the ground. The apply tests struck our Sam (kept 1) with no health drop: 0x117 / 0x10B are stun attacks. |
| `20261208-200132-two-games-ff-shots` | FAIL: the stamina watch shows the apply: 0x117 -16 stamina per strike with any owner, 0x10B -7.3, a MULE punch 0x16D -0.7; the host's punches at 1 m reached no OnHit on her body (no `[ff] probe:` line); the goto put him on a rock 10 m above her. |
| `20261208-200722-two-games-ff-melee` | FAIL: the new query lane saw no query: pad X at 1 m from her body made no punch. |
| **`20261208-201135-two-games-ff-probe`** | **PASS** (probe): X at 3 m a punch in the air (lane misses, gap 1.8-2.5 m); at 1.5 m the punch steps in and hits (gap -0.18 m), FHIT sent, her stamina 1000 -> 984; at 0.8 m, RT and B no punch query; X with LT punches (misses at 0.26 m+). |
| `20261208-201337-two-games-ff-melee` | FAIL at B: A passed; her placement after his punches put her on a structure above him. |
| **`20261208-201606-two-games-ff-melee`** | **PASS** (70 steps): his punch caught (gap -0.15 m), FHIT #1, her stamina 1000 -> 984; her punch (gap -0.03 m), his stamina 999.8 -> 983.8 -> 967.8; a strike 6 m off refused as dodged. `ff_melee` defaults to 1 from this run. |
| `20261208-201958`, `-202238-two-games-ff-shots` | FAIL: at `mknot-road` her rifle never fired (captured 0). |
| `20261208-202520-two-games-ff-shots` | FAIL on the scenario: C passed (kept 6) but a `waitnew` missed the status line the action had already written. |
| `20261208-202725`, `-202956-two-games-ff-shots` | FAIL at C': C passed (his stamina 1000 -> 941.8); he sat down / caught his breath and could not fire. |
| **`20261208-203228-two-games-ff-shots`** | **PASS** (100 steps): the rule on in both (`[ff] friendly fire on (the host's setting; the partner's CAPS3)`), her rounds kept on his Sam (kept 7, stamina 1000 -> 941.8), his on hers (kept 5, stamina -> 956.3). |
| `20261208-203547-two-games-ff-off` | FAIL on the scenario: the guest's status shows `key 0` (the guest's key is never the rule; its start line says it was ignored). |
| **`20261208-203750-two-games-ff-off`** | **PASS** (59 steps): `[ff] start (guest): this game's own friendly_fire key is ignored`, both `rule off`, her rounds dropped on his Sam (our Sam 7, kept 0). |
| `20261211-223805-two-games-ff-shots`, `20261211-223536-two-games-ff-off` | FAIL at C: her 8-10 replays reach his game, none at his Sam (`seen 0`, impact noise 8). The launcher's Local test picks had become host Fragile / guest porter. A v1.0.7 build the same (`r13\v107` worktree run 20261211-224505). |
| `20261212-010541-two-games-ff-shots` | FAIL at C (round 13, the current tree, the self body's collision off): not the self body's collision. The porter body uses Sam's own skeleton (the hand anchor is right). |
| `20261212-011012-two-games-ff-shots` | FAIL at C with `[shots] geometry` lines: her rounds pass the partner body's chest 0.61-0.78 m off the line at 3 m, his Sam the same on his side. |
| **`20261212-011455-two-games-ff-shots-oldpicks`** | **PASS** (the A/B, before the fix): with her partner body the Sam body (17 physics shapes) her rounds meet the camera ray at it (6.87 m, the chest 6.84 m); the cause: Fragile / porter bodies have no shape the reticle's ray hits. |
| `20261212-012713-two-games-ff-shots` | FAIL at C' (`shots_partner_aim=1`): C passed (8 re-aimed, 8 kept on his Sam); his 8 re-aimed rounds reached her, 7 on a part of her Sam, 0 on her. |
| `20261212-013053-two-games-ff-shots` | FAIL at C' the same: the part named, a plain Entity child of her Sam (the status later named such parts `ds/entities/player/ds_player_inventory`). |
| **`20261212-013428-two-games-ff-shots`** | **PASS** (100 steps; `shots_partner_aim=1` pinned, C' accepting a part): host kept 7; her game 1 on her Sam + 8 on `ds_player_inventory`, all kept. `shots_partner_aim` defaults to 1 from this run (and works with friendly fire off too). |
| **`20261212-013949-two-games-ff-off`** | **PASS** (59 steps, the default): her 9 rounds re-aimed, our Sam 8 dropped, kept 0. |
| **`20261212-014155-two-games-shots`** | **PASS** (134 steps, the default; 9 of her rounds re-aimed). |
| **`20261212-014508-two-games-ff-melee`** | **PASS** (70 steps). |
| **`20261212-014647-two-games-ff-shots`** | **PASS** (100 steps, the default, no ini line): host kept 9 (6 re-aimed, 2 not at the partner as the recoil climbed); her game 2 on her Sam + 6 on the carried item. |

All runs: saves unchanged, 0 game-server writes (OTGC reads only), the Steam stats guard on.

## GitHub issue #28: her skeleton and accessories against her body (`two-games-exo-track`; [real-partner-body.md](real-partner-body.md) section 49)

`pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-exo-track -SeedSaves complete-100 -GuestSeed profile-only -Id issue-28-accessories`
(the launcher's Local test files; the host plays Cliff with the self view on, the guest Fragile). complete-100, not the
story pack: its Sam wears the speed skeleton, the story pack's Sam is not in the porter suit, so there is no skeleton to
read. Both games put on the cap and glasses (`gear 14`), turn the meters on (`self_view 15 1`), then run and turn on
`mknot-road` in phases: `exo_track` 0, 15, 8, 1, then 15 with the all-terrain, power and support skeletons (`gear 28`),
then the guest's self view as the porter and the host's as Deadman. Read the `[exo-meter]` and `[gear] drawn vs anchor`
lines a phase (between the scenario's phase markers).

| Run | Result |
|---|---|
| `20261209-160710-two-games-exo-track` | FAIL on the scenario: the host had no self view (`self_character=1` added). |
| **`20261209-160915-two-games-exo-track`** | **PASS** (228 steps), the measurement: the partner carrier 0.00 cm; the self carrier's pose 0.00 cm but its placement 14-28 cm off in 3-23% of moving frames, every spike the tick's placement (fixes 1, 2 and 4 alone do not change it). |
| **`20261209-161955-two-games-exo-track`** | **PASS** (206 steps), before / after: the self carrier at exo_track 0 max 15.3 / 23.8 cm (host / guest), 56 / 72 frames over 3 cm; at 15 and at 8 alone max 1.9-2.1 cm, none over 3 cm; the same with every skeleton type and the porter and Deadman self views. |

Both passes: saves unchanged, 0 game-server writes; exo_track=15 is the default from here (config.hpp cites the run).

## GitHub issue #29: her own cosmetics across loads (`two-games-guest-cosmetics`, `two-games-guest-cosmetics-body`; [coop-session.md](coop-session.md) "Her own cosmetics across loads")

`pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-guest-cosmetics,two-games-guest-cosmetics-body -SeedSaves story-pack -GuestSeed profile-only -Id issue-29-cosmetics`
(the launcher's Local test files; the second names the guest's pick `my_character=fragile` as the launcher writes it). The
guest sets her look with the hidden-test writes into her own sandboxed Sam's inventory (`gear 23`, `gear 15`, `gear 14 13 1`,
`real_outfit 4 7 0`), the host fakes a story change and saves (`story_follow 9`, `story_save 1`): her story follow loads his
save, which gives her Sam his look; then Teleport to partner.

| Run | Result |
|---|---|
| `20261209-123622` / `20261209-124728-two-games-guest-cosmetics` | FAIL on the scenario: the host's STJ1 copy was awaited after her restore (it came before), and the cap put-on step (no cap entry at story point 11). Her restore itself was right (`3 of 3 written`, `(ok)`). |
| `20261209-124957-two-games-guest-cosmetics` | interrupted (the session ended); restored with Restore-TestRun.ps1, saves unchanged. |
| `20261209-153734-two-games-guest-cosmetics` | FAIL only on the optional cap put-on step (an optional step's miss fails the run); now it accepts `no entry of that type`. |
| **`20261209-154121-two-games-guest-cosmetics`** | **PASS** (69 steps): `byte checks ... 6/6 (ok)`; world #1 `no look of hers yet: this world's is taken as hers`; her look `glasses A lens 5 frame 3 ... cap colour 9 ... worn: glasses A` in the 2 s snapshot and right before the load (`snapshot (before the load (story_follow))`); world #2 `her look restored (round 1): glasses A lens 5, cap colour 9, glasses A on: 3 of 3 written into her Sam's inventory (her sandbox only)`, `after the restore (round 1): her look is back ... (ok)`; the memory read `now matches her snapshot`; the host's `[outfit] the partner's outfit` from `cap 0 glasses A lens 0` (his look, the load) to `cap 9 glasses A lens 5` (hers); after Teleport to partner still `now matches her snapshot`. Fragile's pick kept `suit colour 5` on the host's copy before and after. |
| **`20261209-154246-two-games-guest-cosmetics-body`** | **PASS** (63 steps): a Fragile id 3 guest (`[suit] guest: her character is 'fragile', not Fragile: no remembered suit colour pick (her Sam's own suit colour is kept across the host's loads by guest_cosmetics=1 ...)`); `her look restored (round 1): glasses A lens 5, cap colour 9, suit colour 7, glasses A on: 4 of 4 written`, back `(ok)`; the host's copy `suit colour 0 cap 0` after the load, then `suit colour 7 cap 9 glasses A lens 5`; the teleport keeps it. |

Both: saves unchanged, 0 game-server writes, the guest's saves redirected; guest_cosmetics=1 is the default from here
(config.hpp cites both runs).

## Friendly visits, first half (`visit-lobby-selftest`, `two-games-visit-lifecycle`; [coop-session.md](coop-session.md) "Friendly visits")

* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios visit-lobby-selftest -SeedSaves story-pack -GuestSeed profile-only -Id b-v1`
  (the launcher's Local test files; the host's "Visit selftest" 1 at its title). **`20261210-020900-visit-lobby-selftest`
  PASS** (21 steps, 128 s): `SteamMatchMaking009` and `SteamUtils009` acquired, 20 flat exports byte-checked; the lobby
  created (EResult 1), its data read back, members 1 (us, the owner), our chat line read back; RequestLobbyList with the
  selftest filter answered **0 lobbies: Steam does not list the account's own lobby**; left. Saves unchanged, 0 game-server
  writes.
* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-visit-lifecycle -SeedSaves story-pack -GuestSeed profile-only -Id b-v1`
  (the launcher's Local test files plus `@host ini visits=1 visit_len_s=60 visit_cooldown_s=0 visit_test_broker=1`,
  `@guest ini visit=1 visit_ep_max=15 visit_test_broker=1`; the host Continues by pad A, the visitor waits at its title).
  **`20261210-022316-two-games-visit-lifecycle` PASS** (65 steps, 151 s): the host open at episode 1 (the story-pack save's
  episode facts are not set yet: no main order done counts as episode 1), the visitor found it and joined, the code and the
  per-visit key and pin, the fresh autosave written, the late join (autosave0), the visitor in the world, the move next to
  the host (the move fade), the 60 s timer, VIS1 END, the visitor's QuitGame to the title "Visit over", the link parked,
  the host's session cut, unpinned, the friends' code back, the partner body torn down, open again; screenshots
  V0-visitor-searching ("Looking for someone to visit..." in the title menu), V3-host-with-visitor,
  V4-visitor-title-visit-over. Saves unchanged, 0 game-server writes, the stats guard on in both games.
* Earlier runs of the same day: `20261210-020955` and `20261210-021322` (the host never opened: the episode unknown at
  the story's start, fixed), `20261210-021644` and the next (scenario patterns: the end reason's text, the reopen check).
* Not provable on one PC: a real lobby search and join between two accounts.

## Friendly visits, second half (`two-games-visit-rules`, `two-games-visit-like`; [coop-session.md](coop-session.md) "Friendly visits")

Both use the launcher's Local test files plus the test broker as `two-games-visit-lifecycle`; the visitor's config line
`[config] visit=1 (a visitor): the visit ruleset forced here: ...` is checked in both.

* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-visit-rules -SeedSaves story-pack -GuestSeed profile-only -Id b-v2`
  (`visit_len_s=300`). **`20261210-031102-two-games-visit-rules` PASS** (70 steps, 386 s): the info-log lines ("<visitor>
  has come to help you" on the host, "You are helping Taylor: 5 minutes" on the visitor, screenshot R0-visitor-helping);
  Visit selftest 3: all counts 0, rules on; the visitor's rule probe (Visit selftest 2): the host refused the forged LDG1
  spend (not debited), the lethal HIT (not applied), the VOWN CLAIM (DENIED) and the CUTASK (answered refused); the host's
  postbox (dev_build 6) dismantled by her: `refused (remreq) ... REFUSED, ADD again (anim 0)` and no removal on the host
  (screenshots R2-host-postbox-kept, R2-visitor-postbox-back); her generator (dev_build 15, `the visitor built hid 10002
  during this visit (1 so far)`) dismantled by her: removed on the host; counts remreq 1, ledger 1, lethal 1, claim 1,
  cutask 1; the timer's end: the thank-you 10 likes (4 min, 1 build), shown on her HUD, the refusal totals, `helper 4` /
  `helped 5` in the tally. Saves unchanged, 0 game-server writes.
* `pwsh -NoProfile -File tools\testenv\Run-Batch.ps1 -Scenarios two-games-visit-like -SeedSaves story-pack -GuestSeed profile-only -Id b-v2`
  (`visit_len_s=60`). **`20261210-031752-two-games-visit-like` PASS** (43 steps, 146 s): her show path's byte checks ok
  (kCap3VisitLike), the 60 s visit, the thank-you 5 likes sent and received, `shown #1: 5 like(s) from Taylor: the like
  counter pop queued` (screenshot L2-visitor-thank-you-pop: +5 on the counter), the 6 s linger, Quit Game, the tally lines.
  Saves unchanged, 0 game-server writes; the tally file was collected and removed by the restore.
* Earlier runs of the same day (`20261210-030301`, `-030651`, `-030905`): the probe's HIT went into her FlushHits (only
  while enemies are mirrored) and then failed the encoder (not a human-enemy key); the CLAIM's key had the kind in the
  wrong bits; `goto mknot-road` did not settle from the story-pack save. All fixed in the probe / the scenario.
* `two-games-visit-lifecycle`'s END wait for the visitor is 20 s now (she lingers 6 s for the thank-you).
* Review fixes (round 11): `two-games-visit-rules` also checks `the other player's name is shown as "A porter" (name tag
  and info log) until FilterText answers` on both games, and after the finish `the visit's rules hold until the link's next
  session` plus Visit selftest 3 still `(rules on)` (and no `rules are lifted`: no new session came).
  **`20261210-035521-two-games-visit-rules` PASS** (76 steps, 387 s); **`20261210-035214-two-games-visit-lifecycle` PASS**;
  **`20261210-040159-visit-lobby-selftest` PASS** (lobby data through `TSetData`'s new key / value check).

## Round 11 final regressions (2026-12-10, `-Id b-fix`; the final defaults, one run each, all PASS)

`three-games-presence` 20261210-035013 (guest tags now "Taylor (guest)"), `two-games-story-follow` 20261210-040240,
`two-games-cutscene-mirror` 20261210-040420, `two-games-cargo-spawn` 20261210-040605, `two-games-handover` 20261210-040739,
`two-games-body-load-time` 20261210-040914 (#33: 0.48 s both), `two-games-hood-suit` 20261210-041030 (#34; `-SeedSaves
complete-100`), `two-games-guest-title-early` 20261210-041256 (#35), `two-games-visit-lifecycle` 20261210-035214,
`two-games-visit-rules` 20261210-035521. All: saves unchanged, 0 game-server writes, 0 Steam Cloud uploads, games exit 0.
All are in tools/testenv/protected-runs.txt.

## Round 12 cargo: GitHub #36 and #37 (`two-games-cargo-give`, `two-games-order-once`; devdash `r12-cargo`)

* **`two-games-cargo-give`** (#36; [coop-session.md](coop-session.md) "Her drop, a real piece for the host"): point 11, both
  games `cargo_give=1`, the guest `cargo_spawn=1`. Part A: her `dev_give` ladder (`0x56F625EC`) dropped; the host's game makes a
  real ladder there; `world_cargo 6` takes the host next to it; his pad Y pick-up; TAKE answered "her piece deleted"; counts host
  1 on Sam, guest 0. Part B: his morphine (`0x2A49BC9E`) dropped by him, picked up by her (her proxy), dropped by her; his real
  morphine moved to her place; his pad Y pick-up revokes her grant, her proxy removed; counts host 1, guest 0. Status: 1 made, 1
  moved, 2 taken by him, 2 answered, 0 made deleted. **`20261211-200053-two-games-cargo-give` PASS** (129 steps, 100 s).
  Earlier runs of the day: `-192058` refused (the key not in the scenario allow list), `-192156` wrong ladder hex in the
  scenario, `-192323` `waitnew` missed a guest line (now `waitlog`), the next one a second ladder made from her stale census
  after the TAKE and deleted again (fixed: a piece he just ended is not made again for 4 s, `kGiveQuietMs`).
* **`two-games-order-once`** (#37; [coop-session.md](coop-session.md) "Order cargo exists once", "Her own pack across loads",
  "Order changes and the host's follow save"): point 11, the guest `strip_order_cargo=0` (so the duplicate survives her load),
  `order_cargo_once=1`, `follow_keep_pack=1`, `story_guest_order_mirror=0`; the host `story_follow_quicksave=0` (his
  `story_save 1` is the follow save), `follow_skip_order_start=1`. A: her copy of his morphine deleted by the guard at +5 s, her
  Order 2 still running, counts host 1 / guest 0. B: her Normal M case and metals, his Normal L case and ceramics; he completes
  Order 2 and saves; after her follow load: 2 of hers added, 2 of his deleted, `hers again (ok)`. C: his Order 3 start: `no story
  follow for an order start alone`; her `story_order 1 3` refused by the hook (`order cargo once: the game's start of main Order 3
  (id 30) refused`), her Order 3 not started. **`20261211-195859-two-games-order-once` PASS** (87 steps, 106 s). Earlier runs:
  scenario fixes only (regexes, `[dev] give` for materials) and one code fix (her once-test start passes the guest's gate as the
  lab tier, as `story_order 2`'s lock test).
* **With the new defaults (all 1):** `20261211-200527-two-games-guest-kit` PASS, `20261211-200707-two-games-handover` PASS.
* All: saves unchanged, 0 game-server writes. In tools/testenv/protected-runs.txt.

## Round 12 review fixes and final regressions (2026-12-11, devdash `r12-fixer`; the final defaults, one run each)

* **`two-games-cargo-give`** gained step A3 (round 12 review fixes, #36): after the ladder's TAKE her guest_kit logs `[kit] guest:
  NameCode 0x56F625EC went to the host`, then she gets a Normal M case (`dev_cargo 1 1`, not gear) and puts it down near him:
  the host logs `no real piece in his world: not gear from her kit`, and the status still says `1 made, 1 moved`.
  `20261211-215001` FAIL (scenario: `dev_cargo 11` materials are not a `dev_cargo` given piece, so `dev_cargo 2` refused; A3
  now uses `dev_cargo 1 1`); **`20261211-215159-two-games-cargo-give` PASS** (138 steps).
* **`two-games-order-once`** after the #37 review fixes (hers-first tracking, the new skip wording, the cancel fix):
  **`20261211-215420-two-games-order-once` PASS** (no false `accepted it first`; the new log line matched).
* **Final regressions, all PASS:** `20261211-215648-two-games-story-follow`, `20261211-215818-two-games-cargo-spawn`,
  `20261211-220000-two-games-handover`, `20261211-220143-two-games-login-ticket` (#32), `20261211-220516-two-games-enemy-vitals`,
  `20261211-220705-two-games-bt-hp` (complete-100), `20261211-221349-two-games-enemy-hit` (enemy sync, `enemy_vitals=0` pinned;
  `enemy-hits.py` PASS), `20261211-221055-two-games-bt-kill` (BT sync). The enemy-hit run before it, `20261211-220858`, lost
  both games at once at a screenshot step (both exit -1, no crash report, no mod fault line, the guest's GPU memory gone a moment
  later; first such exit in 536 runs); the rerun passed. The cause was not found.
* Not run (unit-tested only): the carrier pick-up TAKE, a refused / failed / unanswered TAKE with the given mark, a link drop
  with a give open, her reload with a made piece lying, the drop guard's snapshot fix with 3+ kit pieces, hers-first order
  cargo, his cancel of a skipped order start.
* All: saves unchanged, 0 game-server writes. In tools/testenv/protected-runs.txt.

## Round 13: the hologram report (`two-games-body-recover`, `two-games-body-recover-off`, `two-games-late-room`; devdash `r13-holo`)

The Discord report "the guest appears as the hologram object and not a character" (docs/real-partner-body.md section 53). All
three use `launcherini local-test`, `-SeedSaves story-pack -GuestSeed profile-only`, and the `body_chain` debug op
(debug-actions.md "Body chain") to make each state deterministic: `2` (her poses stopped with no joint frames), `3` (the host
forgets her character), `1` (the next loads fail as a timeout), `5` (this game counts as stopped for the partner body).

* **`two-games-body-recover-off`** (the three keys pinned 0, `# select: probe`): the repro. **`20261211-233237` PASS** (48
  steps): the hologram at her start-up stop (`its activity system pause, stopped now`) and 3 s into the simulated pause, the
  real body only after it; the cascade ends at the marker, still there 75 s later with no climb; a load during the simulated
  stop.
* **`two-games-body-recover`**: **`20261211-233542` PASS** (keys pinned 1, 49 steps; the default flip cites it): no hologram at
  her start-up stop nor in the simulated pause (`no body until its first joint frame (not the hologram)`, the body chain status
  `present 0`), the real body after; the cascade (3 failed loads per real body, then the hologram twice, then the second
  item) reaches the marker and climbs back (`trying the real body again (from 'marker', try 1 of 5)`) 58 s later; during the
  simulated stop `not loading while this game is stopped`, the real body 0.1 s after it. **`20261211-234104` PASS** with the
  ini lines removed (the defaults on the launcher's ini).
* **`two-games-late-room`** (`# select: probe`): the report's order. The host loads his private-room save (`story_load 12`), the
  link drops for 75 s, the guest quits to her title, the link comes back and she takes his room save at her title.
  `20261211-230622` FAIL (scenario: it waited for the late-join offer line; with the link session kept the host announces his
  in-world Load offer again); **`20261211-234423` PASS** (64 steps): her system pause lasted 5.2 s, she played in her room; no
  hologram.
* Not run: a real pause menu (no pad route), so neither a real streaming stall under a pause nor the held load clock (unit
  test `st_body_chain_rules_tests`); a real 20 s load timeout; the 611 s pause itself.
* All: saves unchanged, 0 game-server writes. In tools/testenv/protected-runs.txt.

## Round 13: the flying guest (`self-body-fling`, `self-body-fling-fix`, `self-body-fling-guard`, `two-games-self-body-reload`; devdash `r13-fly`)

The Discord report "the guest is flying in the air infinitely even after reloading save" (docs/real-partner-body.md section
54). The three solo scenarios share one leg list and differ only in their keys and end checks (each leg: `self_view 0`, the road west of Mountain Knot, the
body turned on with its follow mode, `waitnew` for its show, 2.5 s standing, a 3 s walk with the stick full forward, the
census `self_view 27`): A cliff_tar (follow 4, the control with the same fit), B cliff_fbk (follow 4, the reporter's setup),
C cliff_fbk (follow 2: no prediction), D cliff_fbk (the fit off), E security_v02, F security_v01 (control). Solo on
`-SeedSaves complete-100`, the game at 30 fps.

* **`self-body-fling`** (keys 0, guard 1, `# select: baseline`): the repro. **`20261212-001655`** (FAIL on 4 optional `goto`s while
  Sam was being thrown, 0 required failures; it ran the first version of the scenario, whose `?waitlog` show checks matched
  old lines): cliff_fbk threw Sam in B, C and D (11-16 gated steps a second, the walks 18-27 m), security_v02 lifted him 8 m
  and 16 m in E (34 m walk); cliff_tar and security_v01 calm. The realize census: cliff_fbk 17 of 35 physics instances,
  security_v02 17 of 19, cliff_tar 18 of 23, security_v01 0 of 2, no child entities.
* **`self-body-fling-fix`** (body_collision_off pinned 1, guard 1): **`20261212-002421` PASS** (105 steps): every body's census
  17-18 -> 0 at the realize, 0 at the show and at each leg's end; no gate skip, no bad throw window; the walks 4.7-9.2 m at
  4.4-6.1 m/s for every body (the same as the controls); screenshots: each body on the road with its gear. (Its `throw watch`
  nolog gained `drag` after the run; the run logged no drag window.)
* **`self-body-fling-guard`** (body_collision_off pinned 0, guard 2): **`20261212-003420` PASS** (103 steps): trips for
  cliff_fbk in B (drag 19.6 m/s, 2 s after its show: refused until a new world, the info-log notice queued), C and D (its
  second trip: for the session; a manual `self_view 1` clears it for the next leg) and security_v02 in E (shake 25 m/s); none
  for cliff_tar or security_v01; Sam standing still after each trip.
* **`two-games-self-body-reload`** (`launcherini local-test`, `-SeedSaves complete-100 -GuestSeed profile-only`, 240 fps; the
  guest cliff_fbk with the self view, the host the porter, keys pinned 1 / 2, stand and walk after the start and after each of
  two Retries: `coop_session 7 2`, the host's save loaded instead, the teleport to the host): `20261212-004048` FAIL (line 54:
  no show after the second Retry: the load destroyed the self body's entity first and the collision check refused it for the
  session; fixed in real_body.cpp `SelfCollCheckable`); **`20261212-004656` PASS** (0 failed): the collision off at each of
  her body's three realizes, the walks 11.6-14.4 m in 4 s, calm windows only, no trip, no `[scene] down #`; the host's
  census of her body `partner slot: kept`.
* **`self-view-edges`** on the new defaults (no pins): **`20261212-005646` PASS** (0 failed): no guard trip on the trike ride,
  sitting, in the private room or a nap; the Fragile body's collision off at its realize.
* Not run: her 118-194 fps solo (the solo game runs at 30 fps here), other cinematic bodies, a false trip on a real fast move
  on foot (unit cases only: `st_self_throw_rules_tests`), a two-PC session.
* All: saves unchanged, 0 game-server writes. In tools/testenv/protected-runs.txt.

## Round 13: the fixer's review runs (devdash `r13-fixer`)

The review fixes: the throw guard's jerk test on velocities, with uneven frame times skipped (`self_throw_rules.hpp`); a
partner slot's failed load falls back at once under `body_recover` (`body_chain_rules.hpp OnLoadFailed`); the self body's
collision-lost respawns bounded per world (`g_self_coll_lost`) and its own use of the collision switch (`vsync::SelfCollision*`);
the `not loading while this game is stopped` line once per stop or load; two-games-ff-shots C' needs a round on her Sam.
Targeted runs, then the final regressions on the final build (one each, foreground):

| Run | Result |
|---|---|
| `20261212-022711-self-body-fling-guard` | PASS (103 steps): the guard still trips for cliff_fbk (shake; world, then session) and security_v02; never for the controls. |
| `20261212-022935-two-games-body-recover` | PASS (49): each real body refused at its first failed load ('porter', 'sam'), the hologram twice, the marker, the climb back 58 s later. |
| `20261212-023233-two-games-self-body-reload` | FAIL kept as evidence: after Retry 2 her new player entity came back at the same address (`0000041AA3524000`), so coop_session's `wait_world` (it needs a different player pointer or guid) never logged "in the world" and the teleport did not follow; the self body was fine (collision off at the realize). A pre-existing gap, in docs/open-work.md. |
| `20261212-023621-two-games-self-body-reload` | PASS (55): the same, the Retry's player at a new address; the defer line once per load. |
| `20261212-023818-two-games-ff-shots` | PASS (105): C' 4 rounds kept on her Sam, 8 on her gear; C 9 on his Sam. |
| `20261212-024122-two-games-real` | FAIL: run with `-GuestSeed profile-only` by mistake: the guest had no save to continue (the scenario predates host_save). |
| `20261212-024652-two-games-real` | PASS (69): with the guest's full seed, as its header says. |
| `20261212-024834-two-games-collision` | PASS (67). |
| `20261212-025022-two-games-story-follow` | PASS (55). |
| `20261212-025154-three-games-presence` | PASS (90). |
| `20261212-025354-two-games-ff-melee` | PASS (70). |
| `20261212-025529-self-body-fling-fix` | PASS (105): census 17-18 -> 0 through the self body's own switch. |

two-games-real and two-games-collision predate `launcherini local-test` and were run as they are (their `my_character` lines are
not launcher overrides). All: saves unchanged, 0 game-server writes. The passing runs are in tools/testenv/protected-runs.txt.

## Round 50 r14: the Discord reports on likes, lost cargo and prepper deliverables (devdash `r14-delivery`)

| run | scenario | result |
|---|---|---|
| `20261213-213528-two-games-delivery` | two-games-delivery (the likes probe, logs only) | FAIL at line 142: the "again (her try 200)" waitnew raced the host's line (fixed: waitlog). Its data: his completion of her delivery awarded 592 Likes, counted silently (the counter 1087 -> 1679, the result record 592, bonus 64); the result record left in his results list. |
| `20261213-214513-two-games-delivery-likes` | **two-games-delivery-likes** (new; story 13, story-pack, `delivery_likes_show=1` both) | PASS (141 steps): his count shown (the like pop queued, the G74 line with "592 Likes"); her receipt (LIKE with the delivery flag) received, shown, one native line. The default flip of `delivery_likes_show`. |
| `20261213-221453-two-games-lost-take` | **two-games-lost-take** (new; complete-100, `lost_take=1` both) | PASS (91 steps): D far hold (the far search; NormalSmall 0x1929C0AE, he at mknot 190 m away), A near hold (NormalMiddle 0x07F1BC97), C her drop moves his piece (read back 0.00 m), his pad pick-up TAKEs hers, B his pick-up of a held piece refused by the can-move detour (asked every frame while he stands by it); her pieces gain an order key at her pick-up. `lost_take` stays 0 (the user decides). Earlier tries: `220648` (her copy's order key made the host leave it to the hand-over: the decision now reads HIS piece's key), `220933` (an old DLL: `-NoBuild` deploys build-testenv's), `221136` (the status line cut: the buffer grew; the refusal line rate-limited). |
| `20261213-221743-two-games-cargo-give` | two-games-cargo-give | PASS (regression; lost_take in the build, off). |
| `20261213-221953-two-games-cargo-follow` | two-games-cargo-follow | PASS (regression). |
| `20261213-222623-probe-deliverable-hud` | **probe-deliverable-hud** (new; solo, story 13) | PASS: a teleport into order 60's destination area (point 105) raises the game's own outline on the carried rare metals (at the waystation, point 104, none); the destination object is a DSDeliveryPointInfoResource at (-441.22, 264.47, 136.53). The first version `222433` compared the waystation with itself. |
| `20261213-223857-two-games-deliverable` | **two-games-deliverable** (new; story 13, story-pack, `deliverable_notice=1` both) | PASS (89 steps): her line at point 105 for his 6 rare metals; after the hand-over his line for her proxy. The default flip of `deliverable_notice` (`223137` passed on the build before the 64-bit key match). |

All with `launcherini local-test`: saves unchanged, 0 game-server writes. The passing runs are in tools/testenv/protected-runs.txt.

## Round 50 r14: the fixer's review runs and the final regressions (2026-12-14, devdash `r14-fixer`; the final defaults, one run each)

The review's confirmed findings were fixed in code (unit tests for the pure rules: `st_guest_state_rules_tests` PutPace /
HostAnswer / HostOverwrite / HeldInPack / LivePlaytime, `st_carrier_rules_tests` ApartDrop / ResumesOwnership,
`st_delivery_rules_tests` NoticeNotPosted) and the touched paths rerun. Scenario changes: `two-games-guest-state-rejoin` leg B2
(a periodic PUT after the forced one: `sent (changed, the first since a forced send`), `two-games-guest-state-earlier` leg E (the
host loads story point 11 again while she plays: `the host loaded an earlier save (N s of play, was M s)`), and
`two-games-carrier-guard` leg D waits for her mirror right after the realize (a race: it can start within 0.2 s).

| run | scenario | result |
|---|---|---|
| `20261214-004041-two-games-guest-state-rejoin` | two-games-guest-state-rejoin (+B2) | PASS (78 steps): rev 4 forced (debug action), rev 5 `changed, the first since a forced send` (battery 0.35); her state put back after the relaunch. |
| `20261214-004350-two-games-guest-state-earlier` | two-games-guest-state-earlier (+E) | PASS (71 steps): the earlier save held as before; E: `the host loaded an earlier save (3373 s of play, was 610458 s): her state is from this world now`. |
| `20261214-004758-two-games-carrier-guard` | two-games-carrier-guard | FAIL kept as evidence: the leg D race above (her mirror had started before the waitnew step began). |
| `20261214-005042-two-games-carrier-guard` | two-games-carrier-guard (leg D fixed) | PASS (110 steps): every guard leg with the apart-resume change. |
| `20261214-005242-two-games-lost-take` | two-games-lost-take (`lost_take=1` in the scenario) | PASS (91 steps): the can-move detour with fault-free list reads refused 2452 moves; holds, drop move and TAKE as before. |
| `20261214-005505-two-games-deliverable` | two-games-deliverable | PASS (89 steps) with the limited-retry change. |
| `20261214-005652-two-games-delivery-likes` | two-games-delivery-likes | PASS (141 steps). |
| `20261214-010115-two-games-ride-truck-pack` | two-games-ride-truck-pack + a host `vehicle_cargo 3` | FAIL kept as evidence: every step passed; the host's dev load got past its byte checks with the ride guard's detour on (`no such piece on Sam`: the `storeguard::Hooked` fix), but a refused optional action fails a run, so the step was taken out. |
| `20261214-010352-two-games-ride-truck-pack` | two-games-ride-truck-pack | FAIL: the host's pad X did not mount the roadster in 5 tries (an input flake). |
| `20261214-010607-two-games-ride-truck-pack` | two-games-ride-truck-pack | PASS (107 steps). |
| `20261214-010819-two-games-odradek-guest-r1` | two-games-odradek-guest-r1 | PASS (68 steps): 3/3 RB scans; `0 start(s) by the partner's scan on this Odradek (not counted as hers)`. |
| `20261214-011002-two-games-real` | two-games-real (guest seed full, as its header) | PASS (69 steps). |
| `20261214-011146-two-games-collision` | two-games-collision | PASS (67 steps). |
| `20261214-011326-two-games-story-follow` | two-games-story-follow | PASS (55 steps). |
| `20261214-011506-three-games-presence` | three-games-presence | PASS (90 steps). |
| `20261214-011712-two-games-hostsave-late` | two-games-hostsave-late | PASS (45 steps). |

Not run in a game: the RETRY answer (the host's account not known yet at her ASK), a damaged state file kept as `.bad`, the held
pack rule with a same-code pack piece, the carrier apart resume after a stall (no leg mutes her CAR1 while she pulls 20 m), two
orders arriving at one facility within 10 s. two-games-real and two-games-collision predate `launcherini local-test` and were run
as they are. All: saves unchanged, 0 game-server writes. The passing runs are in tools/testenv/protected-runs.txt.

## r15: lost_take on by default (devdash `r15`, builder B1; the launcher's Local test files with no ini lines)

`lost_take`, `cargo_give`, `cargo_follow` and `cargo_spawn` at their defaults: the scenarios' `ini lost_take=1` /
`ini cargo_give=1` / `@guest ini cargo_follow=1` lines were removed (the `[config] lost_take=1` waitlogs stay). Code: the case
fix (only story cargo is refused), CARRY (BAG1 type 17, CAPS3 kCap3CargoCarry 0x8000), the world epoch re-check, 32 holds, the
second guest's CAPS3 mask (coop-session.md "Lost cargo: her pick-up holds his piece", r15). New debug ops: `world_cargo 8`
(pieces of one NameCode), `9` (her world epoch without a reload), `10` (the newest CARRY), and the `world_cargo 7` fallback to
a piece shown again after its hold (debug-actions.md). `two-games-lost-take` gained legs E2 (`world_cargo 9`: the hold kept),
E (her Retry, `coop_session 7 2`: the host's newest save loads in her game; his piece shown again, picked up by him, her copy
hidden by the follow) and F (five more holds at once, ToxicGas case 18 among them; she walks 250 m away for 20 s);
`two-games-cargo-follow` step C now expects `HELD for her` and a new step E her drop moving his piece.

| run | scenario | result |
|---|---|---|
| `20261214-114102-two-games-lost-take` | two-games-lost-take | FAIL kept as evidence: E2's guest line was logged in the same millisecond as the `world_cargo 9` line, before the next `waitnew` began (a scenario race; `waitlog` now). The host kept the hold as it should (`1 hold(s) kept ..., 0 shown again`). |
| `20261214-114342-two-games-lost-take` | two-games-lost-take | FAIL kept as evidence: E passed (her reload: `1 held piece(s) of his shown again`, his pad pick-up, her copy hidden); in F her `dev_cargo 3` picked up the nearest remembered piece, her NormalSmall copy lying there again since her reload, instead of the metals copy (test tooling: leg F now starts 15 m away). |
| `20261214-114802-two-games-lost-take` | two-games-lost-take | FAIL kept as evidence: all five F holds (`5 held now`); the `world_cargo 10` regex wanted a piece count from 5 (her CARRY listed 27 pieces: her kit too). |
| `20261214-115201-two-games-lost-take` | two-games-lost-take | PASS (217 steps): D far hold, A near hold, C her drop moves his piece and his pad pick-up sends TAKE, B 67189 can-move refusals; E2 `her world changed (serial 1, epoch 2): 1 hold(s) kept`; E `her world was loaded again: 1 held piece(s) of his shown again where they lay (her first CARRY after it, serial 2 epoch 3 ...)`, 1 piece lying in each world, his pad pick-up; F five more holds (cases 0, 0, 0, 18, 0), still `5 held now, 7 held, 1 far, 1 moved to her drop, 1 shown again` after her 250 m walk; her CARRY 27 pieces, 5 held for her. |
| `20261214-115631-two-games-cargo-follow` | two-games-cargo-follow | PASS (99 steps): her copy follows his piece as before; her pick-up of the MaterialSmall (case 9: refused in r14) `HELD for her`; her drop at the first place moves his piece there (read back 0.00 m). |

Not run in a game: the carrier code 5 (vehicle and cart carrier types not known; no carrier type line was logged in these runs:
her pieces were all on Sam), a held piece in her own vehicle, a natural world-ready edge without a reload (only `world_cargo 9`
stood in), WorldReady on a native death retry, a second guest receiving the masked CAPS3 (unit-tested only), her sandbox
delivery of a held copy (B3's run `20261214-153928-two-games-delivery-lost` covers it: his held piece deleted). two-games-cargo-give was not rerun (its owner reruns it). All passing runs:
saves unchanged, 0 game-server writes; they are in tools/testenv/protected-runs.txt.

## r24: the Prologue's end replayed for the guest (devdash `r24`; v1.5.0; the launcher's Local test files with no ini lines)

A player's report: at the start of the game the host "finished the cutscene and now I'm seeing it while he's in the private room". New
scenario two-games-prologue-end (`# select: probe`; story-pack point 10, `-GuestSeed profile-only`). It delivers Order 1 by pad at the
real terminal of Central Knot City: `goto -128.3 -330 131`, hold X 1.5 s, A ("Make Delivery"), A ("Deliver Requested Cargo"), hold A
1.5 s ("Confirm"). The runs below up to 093305 are v1.5.0 and **assert the fault** (her second cs00_s00300); since the fix
(`down_story_seam=1`, docs/coop-session.md "A scripted Seam (r24)") the scenario asserts that it does not come.

What happens: his game writes its quick save ("Order Completed: No. 1") at the moment cs00_s00300 begins, with the scene's persistent
play fact set, so the save starts the scene again when it is loaded. cs00_s00300 to s00500 play linked and end in the scripted Seam. Six
seconds into it `down_rejoin` takes that Seam for a death and asks for his newest save (`the partner is down (ask #1)`): that quick
save. She loads it and gets the scene again, alone, while he goes on to sq_cs00_s00600 and his private room. Two testers' logs
(v1.0.13, v1.0.14) show the same ask and the same replay.

| run | scenario | result |
|---|---|---|
| `20261224-085406-two-games-prologue-end` | he walks to the place with Order 1 still open | FAIL (scenario): the scene does not start before the delivery. |
| `20261224-085816-two-games-prologue-end`, `20261224-090220-two-games-prologue-end` | Order 1 completed by the dev delivery | FAIL (scenario): the order completes but not the terminal's scene, so the mission never starts cs00_s00300. In the second one `story_cut 1 2 1` started it; she then loaded a save written before the scene and nothing replayed. |
| `20261224-091248-r24-terminal-explore`, `20261224-091452-r24-terminal-explore` | solo held sessions | The terminal's pad route found. |
| `20261224-091726-two-games-prologue-end` | the real delivery | FAIL on one line (it waited for "story follow offer"; the save is offered by the down ask). Reproduced: her replay began at 228.6 s and still ran at the run's end over 200 s later; he was in his private room meanwhile. |
| `20261224-092616-two-games-prologue-end` | the line corrected | PASS (94 steps). Reproduced again. She then skips cs00_s00300 and cs00_s00400: her screen stays black (`black screen seen ... not lifted`) for the last 40 s of the run: cs00_s00450's mirrored AlreadyPlaying ends the chain there. |
| `20261224-093305-prologue-end-nodown` | a control outside the repo: the same with `@guest ini down_rejoin=0` | PASS. No load and no replay: her own Seam ends after 70 s without input, she stands free at the crater and is told that he is in the private room. |
| `20261224-101552-two-games-prologue-end` | the fix, the launcher's defaults | FAIL on the last step only (scenario): the game refuses a save in his private room (`Sam is not free: ... PrivateRoom`), and no script leaves that room. All before it held: `the story's own Seam ...`, no ask, no load, no second cs00_s00300, her Seam over after 70 s, she walks. |
| `20261224-102201-two-games-prologue-end` | without that step | **PASS** (91 steps), the launcher's defaults. The chain once, linked; her Seam 190.6 s to 260.7 s, no ask, no load. Its walk step came while a scene of hers still ran and proves nothing; the pad moved her 0.47 m later (307.5 s), while he was in his private room. |
| `20261224-105804-two-games-prologue-end` | the walk step waits for that scene's end; the reviewed build | **PASS** (92 steps), the launcher's defaults. The chain once; her Seam 188.5 s to 258.6 s, no ask, no load; then a scene of her own until 281.7 s; the pad moves her 0.98 m, and 1.28 m 34 s later. |

Not run: what follows on her side at his next save (Order 2); a real New Game up to here.

## r24: her boss state after the host's boss (devdash `r24`; `boss_end_follow`; the launcher's Local test files with no ini lines)

A tester's guest could not move or open a menu after the first boss: docs/coop-session.md "Her boss state after the host's boss (r24)". New
scenarios (story-pack, `-GuestSeed profile-only`; story point 13, Order 5 = id 60): two-games-boss-end-off (`# select: probe`, `@guest ini
boss_end_follow=0`: **asserts the old fault**) and two-games-boss-end (the fix). The boss is not fought: `boss_state` (docs/debug-actions.md)
asks for the game's own state on the guest, `story_order 2 5` completes the order on the host and is refused on the guest. So these runs show
the gate, not why the state stays up in the real game. Two rows are scratch scenarios outside the repo that show the review's findings on the
first version; both cases are in two-games-boss-end since.

| run | scenario | result |
|---|---|---|
| `20261224-095529-two-games-boss-end-off` | the key off | **PASS** (47 steps), the fault: pad forward moves her 0.00 m and START opens nothing; her completion is refused; his save with the completed order waits (`BossBattle`), past the 120 s cap too; 0.00 m again at the end. |
| `20261224-095921-two-games-boss-end` | the fix, first version | FAIL, a real fault of the fix: the save that had come during the live fight still waited, and the host sends one save at a time, so the newer one never came. |
| `20261224-100355-two-games-boss-end` | the old save given up with RESULT load_refused | FAIL, worse: she counts as waiting for him, he sends the same old save again as a late join and drops the newer one. |
| `20261224-100832-two-games-boss-end` | RESULT ok instead | FAIL on one line of the scenario (it expected world #1; she had joined late, world #2). The guest's log shows the whole fix working. |
| `20261224-101248-two-games-boss-end` | that line corrected | **PASS** (73 steps), the launcher's defaults. A live fight: his save waits 25 s, nothing loads. Beaten: 0.00 m, no menu; refused; while he still has the order the save waits on. He completes it: the old save is given up, the new one comes, `clear for 3 s`, loaded, verified; the state is gone, she walks 2.37 m, START opens the map. |
| `20261224-104849-old-presave` | the first version; the host completes Order 6 (sub) during her live fight, then Order 5 (scratch) | PASS, it asserts the fault: the save from before the fight's end is ahead of her story by Order 6, and she loads it once Order 5 is done. |
| `20261224-105052-old-livefight` | the first version; her own Order 6 refused in the live fight (scratch) | PASS, it asserts the fault: the host's save loads into BossBattle. |
| `20261224-105553-two-games-boss-end` | the reviewed fix, both cases added | **PASS** (77 steps), the launcher's defaults. Live fight, her Order 6 refused: the save waits. Beaten: 0.00 m, no menu. He completes Order 5: the old save is given up though ahead, the new one loads (`clear for 3 s`) and is verified, she walks 2.42 m, START opens a menu. |
| `20261224-110517-two-games-boss-end-off` | the key off, the reviewed build | **PASS** (47 steps), the fault as before. |
| `20261224-110346-two-games-story-follow` | an ordinary story follow, the reviewed build | **PASS** (55 steps). |
| `20261224-102739-two-games-story-follow` | an ordinary story follow, the first version | **PASS** (55 steps). |
| `20261224-102911-two-games-guest-down-open` | a real death in the open world (complete-100) | FAIL (scenario, not run since 2026-12-04): it expected the teleport line of before r16. The ask came at 6 s, the save loaded, she stood 1.5 m from him. |
| `20261224-103543-two-games-guest-down-open` | that line corrected in the scenario | **PASS** (59 steps): a real death still asks after 6 s, and a story save on its way still loads in her Seam. |
| `20261224-111304-two-games-guest-down-open` | the same on the final build | **PASS** (59 steps). |

## r23: a lost job's leftovers (v1.0.19; `delivery_lost=3`; the launcher's Local test files with no ini lines)

docs/coop-session.md "A lost job's leftovers (r23)": a tester's host crashed on the results screen at ds.exe+0x3250844 (once) and
ds.exe+0x3409FEB (three times). New scenario two-games-delivery-lost-results (complete-100, `-GuestSeed profile-only`; covers `delivery`,
`world-cargo`); two-games-delivery-likes has a new leg E. The first ten rows have DLL ed83557afb2f5e0d (the control runs: the same DLL with the
fixes off, `delivery 7 3 0`); the last four have the final one, c1cbd603e826587e (after the review: the record's key stays armed over an area
change, no route erase while a world loads).

| run | scenario | result |
|---|---|---|
| `20261222-164003-r23-control-results` | fixes off: a lost job, then his results screen | **the tester's first crash**: the list holds 1 record of a freed order (key 0), its route is left as [1194, 1194) closed; the results screen: access violation at ds.exe+0x3250844, main thread, read 0x74. |
| `20261222-164505-r23-control-route` | fixes off: a closed route with the range 0x80338E70 planted, another one erased, in one of the recorder's own jobs | **the tester's second crash**: access violation at ds.exe+0x3409FEB, a Worker, the tester's call chain (0x14341D07A, 0x14341097C, 0x143409FEB). The bad range is planted, not grown from the empty one. |
| `20261222-164938-two-games-delivery-lost-results` | first version | FAIL (scenario: two `waitnew` for lines written together). Both leftovers were gone. |
| `20261222-165502-two-games-delivery-lost-results` | | FAIL at the start: the guest's game had not loaded the mod after 10 s (27 MB, no log); the same in `20261222-165754-two-games-delivery-lost`. Cause not found; the same DLL started in every other run. |
| `20261222-170140-two-games-delivery-lost-results` | the shipped defaults | **PASS** (103 steps): 60 Likes and the native line as before; 0 records, 1 kept out; the lost order's route erased, the three others unchanged by the game's real erase; the results screen asked for: nothing, no crash; the planted range left out by the guard (one log line with its values), the game goes on. |
| `20261222-170613-two-games-delivery-lost` | unchanged | **PASS** (93 steps). |
| `20261222-165608-two-games-delivery-likes` | story-pack; leg E: his results screen after a delivery of a real order of his | **PASS** (149 steps): that record is kept (order 60, 592 Likes) and the real results screen shows it. |
| `20261222-170338`, `-170810`, `-171151-two-games-delivery-likes` | leg E also closes the screen with the pad | FAIL (scenario): too few presses twice; the third closed it (list empty, back in the world) but expected the order's route to be erased. |
| `20261222-171849-two-games-delivery-likes` | leg E, final | **PASS**: the screen closed with the pad, the list empty, back in the world. |
| `20261222-173646-two-games-vehicle-cargo` | story-pack, unchanged (the selector's pick) | **PASS**. |
| `20261222-175055-two-games-delivery-lost-results` | final DLL | **PASS** (103 steps): the same results as 170140. |
| `20261222-175541-two-games-delivery-lost` | final DLL | **PASS** (93 steps). |
| `20261222-175739-two-games-delivery-likes` | final DLL, story-pack | **PASS** (203 steps, leg E with the results screen opened and closed). |
| `20261222-180451-two-games-delivery-group` | final DLL, story-pack | **PASS**: a group delivery with the push detour in. The run before it, `-180051`, FAILED at step 15: the scenario still expected `delivery_lost=2` (the default is 3 since r16); its four lines were corrected. |

Found by leg E: his results screen did **not** erase the delivered order's route. 0x1433A5030 skips an order that is running (attempt +0x2C 4), and
this one, delivered as the game's partial delivery, ran again 0.5 s after it had completed. So an empty closed entry can stay for a while without a
lost job; the guard is for that one too. A relayed delivery whose order stays finished was not observed up to its results screen.

Not run: a bad range growing from an empty entry over several deliveries in the game (the game's code did it offline, and the rule tests do); a save
that holds one, loaded (the tester's save was not in the bundle); a lost job while his terminal is open; his own delivery at a real terminal;
the guard on the guest or alone (its byte checks passed on the guest); an older guest; an area change or a load right after a lost job (the
rules for it are unit-tested only). two-games-vehicle-cargo and the control runs were not repeated on the final DLL.

## r22: a lost package beside his cargo menu (devdash `r22`; `lost_take`, `cargo_drop`, `cargo_hold_menu`; the launcher's Local test files with no ini lines)

docs/coop-session.md "A lost package beside his cargo menu (r22)". The faults were found in r20's logs: `20261221-203738` (his menu gave
the package an order, her pick-up's claim refused), `20261221-204502` (her pick-up under his menu: "hers only"), `20261221-205901` (no
menu: her census dropped her slot just before her PICK). New scenario two-games-menu-lost-pick (complete-100, `-GuestSeed
profile-only`; covers `world-cargo`, `delivery`). It counts each package in both worlds (`world_cargo 8`) and asserts the counts. The
real menu again, two more buttons known: DPAD_UP from the first row goes to the last one ("Not Carried", the package on the ground),
its first command is "Carry on Back", and holding A 1.8 s confirms the changes and closes the menu.

| run | scenario | result |
|---|---|---|
| `20261222-102259-two-games-menu-lost-pick` | first version | FAIL at its last count (scenario): `delivery 5 -1` delivered the package of leg A, not the one counted. A and B passed. |
| `20261222-103118-two-games-menu-lost-pick` | leg C on leg A's package | FAIL at her count (scenario): after the debug op her Sam keeps the piece, marked delivered. The count now takes that or none. |
| `20261222-104043-two-games-menu-lost-pick` | with leg D, he takes it in the menu | FAIL (scenario): the confirm had closed the menu and START opened it again. His-first and TAKE had worked. |
| `20261222-104941-two-games-menu-lost-pick` | A to D | **PASS** (172 steps), DLL fe93089f81237b18. |
| `20261222-112344-two-games-menu-lost-pick` | A to E, the final scenario | **PASS** (219 steps). A: key 0x200000000098EDA8 on his piece, HELD; his 1 (hidden), hers 1 on her Sam. B: HELD under his menu at its place before it, a DROP and a second pick-up under it, hidden at the close; his 1, hers 1, none made, no TAKE. C: `has its lost-cargo order ... already`, one completion, one line of 40 Likes; his 0. D: he takes it with real buttons: his 1 on his Sam, hers 0. E: the same with her DROP waiting: REFUSED, TAKE deletes hers where she put it; his 1, hers 0. |
| `20261222-105446-two-games-hold-menu` | two-games-hold-menu | **PASS** (269 steps), scenario unchanged. |
| `20261222-110155-two-games-lost-take` | two-games-lost-take | **PASS** (255 steps), scenario unchanged. |
| `20261222-110653-two-games-cargo-drop` | two-games-cargo-drop | **PASS** (161 steps), scenario unchanged. |
| `20261222-111309-two-games-delivery-lost` | two-games-delivery-lost | **PASS** (93 steps), scenario unchanged: his piece had no order here, made once by the job. |
| `20261222-111517-two-games-cargo-story-lock` | two-games-cargo-story-lock (`-SeedSaves story-pack`) | FAIL at its first cargo step: the line it waits for (`1/1 arrived`) is in the guest's log 3 s after the ask, but the test runner did not see it within 15 s. Cause not found, nothing of r22 had run yet. |
| `20261222-113314-two-games-cargo-story-lock` | the same | **PASS** (44 steps), scenario unchanged. |
| `20261222-114921-two-games-cargo-menudrop` | two-games-cargo-menudrop | **PASS** (216 steps), scenario unchanged. |
| `20261222-113554-two-games-cargo-spawn` | two-games-cargo-spawn | FAIL, started with the wrong seed (complete-100): never reached the world. |
| `20261222-115656-two-games-cargo-spawn` | the same (`-SeedSaves story-pack`) | FAIL (scenario out of date): it waited for a table line that her PICK replaced in r15 (last run 2026-12-11). Now it waits for the claim's line. |
| `20261222-120148-two-games-cargo-spawn` | the same | **PASS** (127 steps): real order cargo (order key 0x14) still goes through the hand-over's claim and is granted. |

The runs above from hold-menu on have DLL cef8d96ed1058072, the build before the review. After the A-to-D pass one condition changed (a
made piece under a menu is not held). The rule tests fail with the new rules taken out (checked once with changed copies of the headers).

**After the review** (her rolled copy under or after his menu, state 9, a TAKE refused before her DROP, order cargo under his menu as
before, a DROP or GONE waiting for a piece his menu used up). New scenario two-games-menu-lost-roll (complete-100, `-GuestSeed
profile-only`; covers `world-cargo`); the roll is `world_cargo 18`, a stand-in. All runs from
20261222-125046 on have the final DLL 9f172c8ac8c397db.

| run | scenario | result |
|---|---|---|
| `20261222-122651-two-games-menu-lost-roll` | first version, DLL 812690a3a8342169 | **PASS** (95 steps). After it only a log line changed (one per menu, not one per piece). |
| `20261222-123100-two-games-menu-lost-pick` | | stopped while the games started, for that change; restored, saves unchanged. |
| `20261222-125046-two-games-menu-lost-roll` | final | **PASS** (97 steps). A: her copy 5.9 m from his, picked up under his menu: found by its session id, HELD; his 1 (hidden), hers 1. B: rolled, his menu opened and closed: his piece keeps its entry (sid 10, both slots); her later pick-up HELD; his 1, hers 1. No TAKE, none made. |
| `20261222-125406-two-games-menu-lost-pick` | A to E, unchanged | **PASS** (219 steps), the same counts as before the review. |
| `20261222-125923-two-games-hold-menu` | unchanged | **PASS** (269 steps). |
| `20261222-130622-two-games-lost-take` | unchanged | **PASS** (255 steps). |
| `20261222-131143-two-games-cargo-drop` | unchanged | **PASS** (161 steps). |
| `20261222-132155-two-games-delivery-lost` | unchanged | **PASS** (93 steps). |
| `20261222-132353-two-games-cargo-menudrop` | unchanged | FAIL at its last checks only: `nolog [wcargo].* NOT` found two periodic censuses the link turned away while his save went to her (32.6 s and 33.6 s; sent again a second later; 16 other runs since 2026-12-21, passing ones and ones from before r22 too, have the same line). Every cargo step passed. The check now leaves that line out. |
| `20261222-132917-two-games-cargo-story-lock` | story-pack, unchanged | **PASS** (44 steps). |
| `20261222-133049-two-games-cargo-spawn` | story-pack, unchanged | **PASS** (127 steps). |
| `20261222-133313-two-games-cargo-menudrop` | the old, stricter check | **PASS** (216 steps). |

Not run: her DROP settling while TAKE is refused, and a DROP or GONE beside a piece his menu used up (the first has rule tests in part,
the second is read in code); his menu putting the package into a carrier or delivering it at a terminal; a MULE postbox's or terminal's menu; C, F and G of
the coop-session.md section by themselves; his game deleting a held package; an older partner; a load, a lost link or his autosave while
a package is held under a menu; she puts hers into a vehicle while he takes his in the menu (known: both keep one).

## r21: the guest's MULE guard (devdash `r21`; `mule_guard`; the launcher's Local test files)

The guard was off in every guest log from v1.0.11 to v1.0.16 (its byte check read this mod's own jump). It now sits on the MULE's own
question 0x142AA48E0 and answers no for a frozen host mirror only: docs/coop-session.md "The guard's place (r21)". New scenario
two-games-mule-guard (complete-100, `-GuestSeed profile-only`, no ini lines; covers `mule-theft`): the install lines, the pieces of both
worlds before and after the camp loads (`store_guard 1`, `mule_theft 4`), a real piece of hers 8 m from a mirror for 20 s, the game's
question for a mirror and for a MULE she owns (`mule_theft 3`), her own pick-up and drop. The first six runs are on the builder's build
(DLL 39a43413387200d6), the last three on the final one (DLL 789c9361a60d6e04): since the first, only comments, one debug row's
text and an unused variable changed, so only the guard scenario was run again.

| run | scenario | result |
|---|---|---|
| `20261222-075215-two-games-mule-guard` | two-games-mule-guard | **PASS** (89 steps, first try). Guard and story lock both on, no failed byte check. Ten mirrors frozen: **0 questions from any MULE by itself** until the debug op, 20 s of it with her piece beside one. Debug op: for mirror 02029 and piece #183 the game says 1, with the guard 0, nothing moved; for the same MULE once she owns it 1 and 1. Her camp then asked 131 times by itself in about 10 s (the status says 132: the debug op's question counts too), all left to the game. Her pieces against his, before / camp loaded / end: on MULEs 183 / 176 / 175 in both, MULE posts 79 / 120 / 125 in both, no slot and no entity 94 / 84 / 80 in both. |
| `20261222-082131-two-games-mule-theft` | two-games-mule-theft (`-SeedSaves story-pack`), changed: leg C reads the guard's status, `@guest ini cargo_story_lock=0` | **PASS** (127 steps): the guard on with the story lock off; the theft as before. |
| `20261222-082344-two-games-cargo-story-lock` | two-games-cargo-story-lock (`-SeedSaves story-pack`) | FAIL before the first step (the PC): two Unreal Editors were starting, the guest had not loaded the mod after 10 s and the supervisor ended both games. Not relied on. |
| `20261222-090642-two-games-cargo-story-lock` | the same | **PASS** (44 steps): the story lock refuses her pick-up as before, the guard on beside it. |
| `20261222-085609-two-games-hold-menu` | two-games-hold-menu | **PASS** (269 steps), scenario unchanged. |
| `20261222-090243-two-games-enemy-camp` | two-games-enemy-camp | **PASS** (219 steps), scenario unchanged: its last `nolog byte check FAILED` holds again. The camp changed hands several times (36 takes by her); no mirror was refused anything. |
| `20261222-092914-two-games-mule-guard` | two-games-mule-guard, now strict on the mirrors' count (0 before the debug op, 1 after) and on her own MULEs asking by themselves | FAIL on that last new step: only five MULEs became hers, calm at first, and asked 0 times in 8 s. Every guard step passed. Posts 118 against his 120 with the camp loaded, nothing asked or refused. |
| `20261222-093317-two-games-mule-guard` | the same with a test ALERT before D and up to 90 s for that step | FAIL on the same step: alerted, but still 0 questions by themselves. 0 from the mirrors also 15 s after the alert. Not a fault of the guard: the step asked for something that varies, so it was taken out. |
| `20261222-093750-two-games-mule-guard` | the final scenario (her Sam 4 m from a MULE she owns for 15 s; its own questions only read) | **PASS** (95 steps): mirrors 0 before the debug op, 1 (refused) after; the MULE she owns left to the game; again 0 questions by themselves. Her pieces against his, before / camp loaded / end: on MULEs 183 / 176 / 176 in both, posts 79 / 120 / 124 against 79 / 119 / 122, no slot and no entity 94 / 84 / 79 against 94 / 84 / 80. |

A PASS does not cover the piece counts nor how often her own MULEs ask: both were read by hand (the scenario's header says so).

Not run: a mirror that asks by itself (none did), a MULE that becomes a mirror in the middle of a pick-up, the question asked with the
piece out of its post (0x142ACC050: let through, code-read), a MULE postbox's menu, `mule_guard=0`, the old guard switched on as it was (that
it would have starved a camp is read in the code and fits the older logs), the guard installed before the story lock (not the shipped
order; the two have a site each). tests/mule_theft_rules_tests.cpp TestSite tests the detour-site rule only, not the installers.

## r20: B1 held pieces in his cargo menu (devdash `r20`, builder B1; `cargo_hold_menu`; the launcher's Local test files with no ini lines)

A tester's host crashed twice at ds.exe+0x3124365 grabbing cargo at a MULE postbox (docs/coop-session.md "Cargo menus and held
pieces (r20)"). Scenario two-games-hold-menu (complete-100, `-GuestSeed profile-only`): the first cargo run that drives the real
cargo menu (START, A) with the pad: START opens the map, A its cargo screen; A on an item opens its command list (a snapshot restore),
DPAD_RIGHT the next command, A picks it, B with a pending change asks "Changes will be undone. Are you sure?" with Cancel
selected (DPAD_LEFT, A: OK). Covers `world-cargo`.

| run | scenario | result |
|---|---|---|
| `20261221-201743-two-games-hold-menu-before` | two-games-hold-menu's M1 and M2 with `ini cargo_hold_menu=0` (not kept as a scenario) | FAIL as expected, **the crash reproduced**: his held NormalMiddle in the menu's ground column (3 pieces, 1 held), the first press of A on an Oxygen Mask: access violation at ds.exe+0x3124365, read 0x28, the tester's address. |
| `20261221-202206-two-games-hold-menu` | two-games-hold-menu (first version) | FAIL at the row count (`0 baggage row(s)` in an open menu): the press of A that crashed went through, but the scan passed the row count next to the call that reads it (argument order), so it was always 0 and the row guard F never looked at a row. Fixed. Not relied on. |
| `20261221-202803`, `203310`, `203738`, `204502`, `205246` `-two-games-hold-menu-probe` | the same with optional steps | FAIL, probes only (the menu's close by pad; which pieces she can pick up). They showed the three older gaps in docs/open-work.md. Not relied on. |
| `20261221-205901-two-games-hold-menu` | two-games-hold-menu | FAIL at M5 (scenario): her Sam landed on the lost NormalSmall and kicked it 5.5 m down the slope, so her PICK's place matched no piece of his. She now lands 2.5 m beside it. Not relied on. |
| `20261221-210404-two-games-hold-menu` | two-games-hold-menu | **PASS** (234 steps). M2: 24 baggage rows, 2 pieces in the column, the held one kept out; A, Attach to Suit, a place, world_cargo 17: 0 rows without a slot. M3: her DROP waited 70 s under his menu, no hold ended. M4: "Changes will be undone" / OK, the menu closed, her DROP carried out, 1 piece there. M5: his menu 190 m away: still held. M6: a held piece put into the column past the filter: the restore's re-add left to the game, 0 rows without a slot, still held. M7: on foot his pick-up refused. |
| `20261221-210948-two-games-cargo-menudrop` | two-games-cargo-menudrop | FAIL (debug op): `world_cargo 14` asked the menu's take 0x142D1A590 for the piece just kept out of the column; that function reads the piece's slot and faulted. The op now asks only for a piece in the column. Not relied on. |
| `20261221-211400-two-games-cargo-menudrop` | two-games-cargo-menudrop | **PASS** (216 steps). H5 changed (his held piece is kept out of the column; put into it past the filter, its take is refused), H6 as before. |
| `20261221-211920-two-games-lost-take` | two-games-lost-take | **PASS** (255 steps), scenario unchanged. |
| `20261221-213150-two-games-cargo-story-lock` | two-games-cargo-story-lock (`-SeedSaves story-pack`) | **PASS** (44 steps), scenario unchanged. (`20261221-212418` was started with the wrong seed, complete-100, and never reached the world.) |

Not run: a MULE postbox's and a delivery terminal's own menu (no pad route), the row guard hiding a row (nothing to hide with A and B
on), a take into another carrier's slot, the menu's direct take of a held piece under the real menu, the guest's side of A and B.
They are unit-tested (tests/cargo_rules_tests.cpp TestHoldMenu,
tests/lost_take_rules_tests.cpp TestHoldMenuSteps, world_cargo_rules_tests.cpp, cargo_drop_rules_tests.cpp TestHoldMenu) or code-read.
The runs after the hold-menu one have one line of a debug op more than its build (the `14` fix above); no rule changed.

## r20: B2 both players' damage on BTs (devdash `r20`, builder B2; `bt_damage`, `bt_kill_near`, `catcher_end`, Octopus; the launcher's Local test files with no ini lines)

The user: "BTs health isnt synced between players" (docs/enemy-sync.md 41.4; docs/coop-session.md "Catcher fights after a capture").
Scenarios: two-games-bt-damage (new), two-games-octopus-link (new, `-SeedSaves story-pack`), two-games-catcher-finish and two-games-bt-hp
(changed); all `-GuestSeed profile-only`, complete-100 unless said. Covers `bt-hp`, `bt-catlink`.

| run | scenario | result |
|---|---|---|
| `20261221-192213-two-games-octopus-link` | two-games-octopus-link (investigation: `ini catcher_link_types=quad,octopus`, before the change) | PASS. The Octopus pairs, two real hits of hers count on his (100 -> 90.5 -> 81), his end is real; **hers stood on at 1 % and annihilated her Sam 9 s later** (the fault `catcher_end` fixes). |
| `20261221-192913-two-games-bt-realhit` | investigation probe | FAIL, proves nothing (its op was refused and no gazer was realized). Not relied on. |
| `20261221-220821`, `222153`, `223031`, `223527` `-two-games-bt-damage` | first versions with optional steps | Probes: a gazer reached by a goto inside its 20 m trigger never wakes; 0x168 kills it in one hit; the hand gun's 0x2A has no attack resource there, 0x2B has (7.5 % a hit). Not relied on. |
| `20261221-224627`, `225251`, `225714` `-two-games-bt-damage` | two-games-bt-damage | FAIL (scenario): the two hurts of D5 were 0.2 s apart (now `bt_sync 18`); a hunt dragged the host into a scripted scene while D3..D5 ran next to live gazers (now away from them); a line asked of both games that only the first to add it up logs. Not relied on. |
| `20261221-230217`, `231051` `-two-games-bt-damage` | two-games-bt-damage | FAIL by two optional steps (a failed optional step fails the run); every required step passed. Not relied on. |
| `20261221-231631-two-games-bt-damage` | two-games-bt-damage | **PASS** (94 steps). D1..D5 and K: the table in enemy-sync.md 41.4. |
| `20261221-232822-two-games-octopus-link` | two-games-octopus-link, defaults | **PASS** (71 steps). His ended by the game's hit; hers left the link 0.5 s after his life read 0, one game hit, life 0.00; DEFEAT in both games, no ANNIHILATE, no retreat. |
| `20261221-233034-two-games-catcher-finish` | two-games-catcher-finish | **PASS** (70 steps). The same for one Quad of three; the other two stay paired. |
| `20261221-233209-two-games-bt-hp` | two-games-bt-hp (`@guest ini bt_damage=0`: an older partner) | **PASS** (57 steps). BTHP both ways, no BTDM. |
| `20261221-233419-two-games-bt-kill` | two-games-bt-kill | **PASS** (77 steps), scenario unchanged. |
| `20261221-233619-two-games-bt-kill-respawn` | two-games-bt-kill-respawn | **PASS** (44 steps), scenario unchanged. |

Several starts that evening ended after 10 s with "saves not redirected ... (mod not loaded?)" (`220637`, `221629`, `221805`, `221929`, `222034`,
`222904`, `224408`, `224526`): other programs kept the PC's processor busy and a game took longer than 10 s to load the mod. No step ran.

Real hits (the game's own damage call, from a debug op; no gun fired): D1, D2 and K on the gazer, the guest's two 0x168 hits on each
catcher. Test writes of the health or life: D3, D3b and D5 (so the crossing hits and the combined kill), the host's 20 % on the
Octopus and the hits that brought both catchers down. `20261221-231631` ran on a build before `catcher_end` and the Octopus default
(bt_sync.cpp and bt_rules.hpp unchanged since); it was run again on the final build, "r20: fixes" below.

Not run: a fired gun, a real host hit on a catcher reaching the guest, a combined kill by real hits, KILL again, two difficulties, a
level change (unit-tested in tests/bt_rules_tests.cpp TestBtDamage, which also plays 1500 random fights with late messages; since the
review 1000 of them with loads and with link drops one or both sides notice); her retreat after 3 hits that end nothing; an Octopus against a host
without `kCap3OctopusLink` (tests/bt_catlink_rules_tests.cpp); a second guest.

## r20: fixes (devdash `r20`, the review's findings; the launcher's Local test files with no ini lines)

Fixed: a link drop only one side noticed made a player's own BT damage count twice (`btrules::DmDecide`: a gazer hurt 60 % died in
both games with no hit; the old rule fails 709 checks of the new test); her GONE of a held piece now waits for his cargo menu, as her
DROP does, and so do a lost job's fallback, the five-minute link loss and her world's re-check; room for 64 waiting messages of each
kind (16 before). docs/enemy-sync.md 41.4, docs/coop-session.md "Cargo menus and held pieces (r20)" E.

| run | scenario | result |
|---|---|---|
| `20261222-000739-two-games-hold-menu` | two-games-hold-menu, new leg M8 | PASS (269 steps), superseded: the build before the last edit (a GONE decided from her resend ran a second time from the kept copy: harmless, now forgotten). |
| `20261222-005304-two-games-hold-menu` | two-games-hold-menu | **PASS** (269 steps), final build. M8: her copy destroyed under his open menu: her GONE waited 25 s, the hold stayed; after the close his piece shown again where it lay, one there. |
| `20261222-001436-two-games-bt-damage` | two-games-bt-damage | **PASS** (94 steps), every default of the round on. BT code as in the final build. |
| `20261222-003826-two-games-bt-kill` | two-games-bt-kill | **PASS** (77 steps), final build. |
| `20261222-005935-two-games-bt-kill-respawn` | two-games-bt-kill-respawn | **PASS** (44 steps), final build. |
| `20261222-004012-two-games-cargo-menudrop` | two-games-cargo-menudrop | **PASS** (216 steps), final build; one `waitnew` is a `waitlog` now. |
| `20261222-004517-two-games-lost-take` | two-games-lost-take | **PASS** (255 steps), final build. |
| `20261222-005004-two-games-cargo-drop` | two-games-cargo-drop | **PASS** (161 steps), final build: GONE destroyed deletes his held piece (`cargo_gone_delete=1`). |
| `20261222-003549-two-games-delivery-lost` | two-games-delivery-lost | **PASS** (93 steps), final build: GONE delivered, the lost job delivers his held piece. |
| `20261222-010105-two-games-cargo-story-lock` | two-games-cargo-story-lock (`-SeedSaves story-pack`) | **PASS** (44 steps), final build. |

Failed and run again, all on the final build, none in a step about the changes: `20261222-002012-two-games-bt-kill` (`unsent 2`, wanted 0:
the link refused sends while the save went over), `20261222-002234-two-games-cargo-menudrop` (the guest's answer line came
milliseconds before its `waitnew` began), `20261222-002812-two-games-lost-take` (the Game Over teleport was refused, "the game is
loading/suspended"), `20261222-003140-two-games-cargo-drop` (every leg passed; its last `nolog` found four vehicle messages the link
refused right after the start). The PC was busy and the games started slowly.

Not run again: two-games-octopus-link, two-games-catcher-finish and two-games-bt-hp (their code did not change after their PASS; only a
comment in bt_catlink_rules.hpp did). Not run: the one-sided link drop, more than one waiting message of a kind, a GONE overtaken by her next
pick-up, and the lost job's fallback, the link loss and the re-check under an open menu (unit-tested or code-read).

## r19: the host's chained sequence, the investigation (devdash `r19`, chain investigation; no code change)

The same tester's v1.0.14 bundle: after the knot arrival she watched row 11 cs01_s00800 and then had about 150 s of black with no
sound while the host watched the rest (his results, the private room, row 12 cs02_s00100). The cause: her own copy of the chain
reached the end of sqCs01S00810 (network sqn_sqcs01s00800_after), whose graph calls RequestDSMissionSuccess (0x1433C9C80 ->
0x1433B82D0). The guest lock refused it (`the game's completion of main Order 3 (id 30) refused`), and her game stayed in
Cutscene with no root and request 0x0015DF5D (ref 0, owner none) plus a black fade. The host's next CUTPLAN (row 12) was then held
by WorldGate's `a cutscene is playing`, and only the stuck-copy escape freed her after his whole cut ended. Scenario
two-games-cutscene-chain-knot (story pack point 11, the host's `story_order 2 2` / `1 3`, `story_fact` #28 and #30 on both, both
at Capital Knot City, `story_cut 1 11 1` on the host, no skip; the launcher's Local test ini, `-GuestSeed profile-only`). Covers
`cut-follow cutscene story host-save story-follow orders`. Probe only: every step after her first follow is optional.

| run | scenario | result |
|---|---|---|
| `20261220-102857-two-games-cutscene-chain-knot` | two-games-cutscene-chain-knot (first version) | FAIL at step 61: the host's `story_fact 1 30 1` came 0.1 s after #28, and **a P-order-state fact write makes the game load for 0.3 s** (`Loading\|SystemPause` 63.000-63.328), so the set was refused (`the game is loading`). Each write now waits 4 s. Not relied on except for that finding. |
| `20261220-103209-two-games-cutscene-chain-knot` | two-games-cutscene-chain-knot | FAIL by its optional probe steps only (5 of 131: the lab host never got past his results screen, so no row 12 plan). **Reproduced the stall:** her copy followed row 11 (linked), her own chain played s00900 and sqCs01S00810, her success was refused at 223.672 (`guest lock: the game's completion of main Order 3 (id 30) refused`, 0 frames behind the host), then `cut requests: Cutscene 1 (0x0015DF5D ref 0 owner none); gs cur 0x40 req 0x40` at 223.8 and still at 391.5 (the same id as the tester's), screenshot 05 black. The host's skip at 397.5 (guest clock) acted as the stuck-copy escape: `died ... dropped`, `[fade] lifted (the dead copy)`, `dead copy cleared ... 0.0 s after the drop`. 175 s black. The host stayed in `Cutscene\|Result` with a black screen through 28 `pad A` presses (a lab limit). The host's `urn:otgc_set_player_profile` write was built at his results and dropped by the gate (hidden run): 0 game-server writes sent; saves unchanged, restored ok. |

Not run: the host's results / private room / row 12 in the lab (his results screen did not take the pad), the tester's v1.0.13
Order 2 terminal chain (no CUTPLAN from the host; the host's log is needed).

## r19: B1 the baggage-edit gate (devdash `r19`, builder B1; `bag_edit_gate`; the launcher's Local test files with no ini lines)

The same tester's guest crashed at ds.exe+0x319A0C0 (v1.0.14, read 0x3E on the game thread) when a story-follow load of the
host's terminal-entry autosave put her back inside his terminal with her copy of his Order 4 cargo on her Sam: the hand-over
screen came up and the after-load strip deleted that piece 0.9 s later; the hand-over menu keeps raw slot pointers and read the
cleared slot (docs/coop-session.md "The baggage-edit gate (r19)"). Now no mod DeleteBaggage while a screen that lists cargo slots
is up (TerminalOperation, TerminalOperationSimple, PauseMenu, BaggageSelect, HandcuffDevice, RelocateBaggage) or for 1.5 s after
it closed; the after-load pass, its retry, order_cargo_once and the kit pass also wait for a cutscene / load / Game Over.
Scenario two-games-cargo-strip-terminal (story pack point 13: Order 5, id 60, the host's 6 rare metals; the host's
`story_follow 9` + `story_save 1` give her a story-follow load; she opens her map (`pad START`, HandcuffDevice) right as she is in
the world, keeps it up 30 s, closes it). Covers `order-cargo story-follow host-save guest-kit delivery`. A deterministic stand-in
for the tester's terminal (the hand-over's pad route is not calibrated in hidden runs; the gate keys on the game-state bits).

| run | scenario | result |
|---|---|---|
| `20261220-113224-two-games-cargo-strip-terminal` | two-games-cargo-strip-terminal (first version) | FAIL at step 51 by the scenario's own regex only (`nolog \[crash\] minidump` matched the boot line `[crash] minidumps on: ...`; now `minidump written`). Behaviour as designed up to there: `load #2: the pass waits: a terminal or cargo menu is up in this game (gs 0x20)`, `the kit pass waits`. Not relied on. |
| `20261220-113451-two-games-cargo-strip-terminal` | two-games-cargo-strip-terminal | **PASS** (62 steps). Her load #2 (story follow): map up at 48.4 s, `the pass waits: a terminal or cargo menu is up in this game (gs 0x20)` at 51.5 (when it would have run), `the kit pass waits` at 52.5; her census 27 s later still 6 order pieces; `playing again after 30.6 s of map` at 79.0, `the pass runs: the screen closed 5.5 s ago` at 84.5 (the 1.5 s settle + the pass's 4 s), 6 stripped, `the order cargo gone 6/6 ... (ok)`, then the kit pass (`G50's strip settled`; its 20 s fallback did not run inside the map). The gate line: 1 wait, 0 refused, 0 deferred. No crash, FAULT or refusal; saves unchanged, 0 game-server writes, restored. |

Not run: the real hand-over screen (its pad route is not calibrated; debug-actions "Not proven: delivery at a terminal"), so
the crash itself is proven by the tester's log and RE only, and the optional control run (`bag_edit_gate=0` under the
hand-over: expected crash) was not made: under the map it would prove nothing. The deferred deletes (G3: ProxyDelete /
KitDelete / CarrierDelete under a screen, drained once it closes; delivery's Filter and res_ledger's spend check treating a
pending piece as pending), the private-room exception, `order_cargo 2` and `bag_edit_gate=0` are unit-tested
(tests/cargo_rules_tests.cpp TestBagEdit / TestDefer) or code-read only.

## r19: B2 the stall rescue (devdash `r19`, builder B2; `cut_stall_rescue`; the launcher's Local test files)

The same tester's v1.0.14 black screen after the knot arrival (docs/coop-session.md "The host's chained sequence (r19)"): her own
copy of the chain played on to the end of sqCs01S00810, its Order 3 completion was refused by the guest lock, and her game stalled
(gs 0x40, no root, request 0x0015DF5D, black) until the stuck-copy escape after the host's whole cut. Now the stall rescue drops
what her game was left holding 8 s after the refusal (S3), or when the host's next plan meets the stall of a copy that played (S4),
lifts the fade, never quits to the title, and starts that plan. Scenarios: two-games-cutscene-chain-knot (the investigation's
probe, its refusal and rescue now required; covers `cut-follow cutscene story host-save story-follow orders`) and
two-games-cutscene-next-plan (story point 13, `@guest ini cut_resync_stuck_s=0`, `cut_req 2`'s stand-in 0x5354DEAD; covers
`cut-follow cutscene story host-save`). Defaults, the launcher's Local test ini, `-SeedSaves story-pack -GuestSeed profile-only`.

| run | scenario | result |
|---|---|---|
| `20261220-121336-two-games-cutscene-chain-knot` | two-games-cutscene-chain-knot (first B2 version) | FAIL by the scenario only: its `nolog back to the title` matched the boot line of the dead-copy escape (now `back to the title \(the fallback\)`), and 47 extra `pad A` on the host's stuck results screen built his `urn:otgc_set_player_profile` write at 619 s (dropped by the hidden-run gate; a built write fails a run): that pad loop is gone. **The rescue behaved**: refusal at 222.031, `refused during her copy of host cut #1 (the host has not completed it): the stall rescue watches her game (8 s)` at 222.047, `died ... (trigger: her game's refused order completion): ids 0x0015DF5D (ref 0, owner none) dropped (1 call(s))` at 230.047 (**8.0 s**), `[fade] lifted (the dead copy)`, `dead copy cleared ... 0.0 s after the drop ...; her line not posted (the stall rescue: the host's next part follows here)`, `cut_req 0` Cutscene 0, screenshot 06 mean 124 (the world; 05 at the refusal: mean 0.0). |
| `20261220-123045-two-games-cutscene-next-plan` | two-games-cutscene-next-plan (first version: row 59, stand-in 4 s into her copy) | FAIL, and a **design finding**: row 59 cs02_s01910's network runs ~14 s with gs 0x40 and no root by design; the host's row 48 chain plan came 14.2 s into her copy and met it at wait point (c) (`the last followed cutscene is still being watched; stalled 14.2 s`), and the rescue stopped her healthy network and dropped its own request 0x526F3468 with the stand-in. The S4 path itself worked end to end (her follow started row 48 0.3 s later at frame 1, linked, released), but on a copy that was not stalled. Fixed: S4 (and the host-moved path) need a copy that played (a root, a binding or a frame), and wait point (c) waits 15 s (`kCutDeadChainHoldMs`); unit tests from this timeline. Not relied on except for the finding. |
| `20261220-124550-two-games-cutscene-next-plan` | two-games-cutscene-next-plan (row 59, stand-in right after her row 48 link) | FAIL at step 87 (lab): her copy linked on row 48, the stand-in raised (`gs cur 0x40 req 0x40`), and after row 48 ended her game stayed in Cutscene with `0x5354DEAD ref 0 owner none` (a stall after a played copy) **with no false rescue** (no `meets her stalled copy` during row 59: the fix holds). Then the host's row 19 network was no longer spawned (`its network is not spawned ... content 3 (none)`), so no host network came after her stall. |
| `20261220-125059-two-games-cutscene-next-plan` | two-games-cutscene-next-plan (row 19 first, stand-in after her sqCs02S01900 link) | FAIL at step 84 (lab): row 19 chains straight into row 48 in both games (her own copy of row 48 linked: `already plays linked with his`), then row 59 is not spawned either; her stall after row 48 held with no host network to meet it. The scenario keeps this shape for a seed with two rows in one place that do not chain. |
| `20261220-125712-two-games-cutscene-chain-knot` | two-games-cutscene-chain-knot (final DLL, the S4 played rule in) | FAIL by its optional row 12 steps only (6, the lab host's results screen: no row 12 plan; every failed optional step fails a run), **every required step ok**: refusal 227.547, `died ... (trigger: her game's refused order completion): ids 0x0015DF5D (ref 0, owner none) dropped` at 235.562 (8.0 s), fade lifted, cleared 0.0 s after, her line not posted, Cutscene 0, screenshot 06 mean 124; 0 game-server writes, saves unchanged. The row 12 steps are now comments. |
| `20261220-130833-two-games-cutscene-chain-knot` | two-games-cutscene-chain-knot (row 12 steps as comments) | FAIL by the optional skip of row 12 only (`scene 4: the cutscene pause is not open`: his results screen; the block is gone), every required step ok: refusal 226.672, dropped 234.672 (8.0 s), cleared 0.0 s after; 0 game-server writes, saves unchanged. |
| `20261220-131439-two-games-cutscene-chain-knot` | two-games-cutscene-chain-knot (final; final DLL) | **PASS** (137 steps, 0 failed). Her copy of row 11 followed and linked, her own chain played s00900 and sqCs01S00810; her Order 3 completion refused at 229.469 (`cut requests: Cutscene 1 (0x0015DF5D ref 0 owner none); gs cur 0x40` at 229.9, screenshot 05 mean 0.0: the black); `refused during her copy of host cut #1 (the host has not completed it): the stall rescue watches her game (8 s)`; at 237.500 (**8.0 s**) `died: ... (bound yes, frames 4549, root seen) ... (trigger: her game's refused order completion): ids 0x0015DF5D (ref 0, owner none) dropped (1 call(s)); 0 kept`, `[fade] lifted (the dead copy): state 2 black -> fading in`, `dead copy cleared: ... 0.0 s after the drop (host cut #1); her line not posted (the stall rescue: the host's next part follows here)`, resync asked (reason 5); `cut_req 0` Cutscene 0, gs 0x800000000; screenshot 06 mean 124.1 (her Sam in the world; before: about 150 s of black in the tester's log, 175 s in run 103209). No held plan, no stuck-copy line, no fallback, no FAULT; 0 game-server writes, saves unchanged, restored. |

Not run: S4 with a real host plan after a played copy's stall (wait points (a) / (b); only the pre-fix (c) case of run 123045
ran the act + start end to end), S5 (the re-open of a held plan), the DeadTick host-moved path, `cut_stall_rescue=0`, `cut_req 3`
and the row 12 half of the tester's chain (the lab host's results screen): unit-tested (tests/scene_rules_tests.cpp
`TestCutStall`) and code-read only. The tester's own row 12 path (her held plan) is covered by S3 here: freed 8 s after the
refusal, before his results screen ends, so his row 12 plan finds her free.

## r19: B3 the host's lines over her stalled cutscene state (devdash `r19`, builder B3; `sub_stall_show`; the launcher's Local test files)

The same tester's "sometimes there were subtitles from the current cutscene ... sometimes I see them, sometimes I don't": in
their v1.0.14 log every relayed line during the 150 s black was refused `her own game is in a cutscene` (14 of 14; host cut #2),
because `subrules::Decide` refused any line while her cutscene kind was non-zero and her stalled rootless Cutscene state (no root,
Sam not bound, nothing drawn) is kind 1; held with kind 0 (cuts #3, #4, #6) 30 were shown. Now her cutscene state refuses a line
only while something of hers plays (`subrules::HerLive`: a movie or in-game cutscene, a root, Sam bound, linked, her own line under
4 s ago, her followed copy under 6 s old, or the rootless state under 3 s old); docs/coop-session.md "The host's subtitles on the
guest". Scenario two-games-sub-relay-stall (as two-games-sub-relay: story point 13, the host plays row 16 cs02_s00850 with its 4
lines; the guest's `@guest ini cut_follow=0` is the only override, so she is held behind it: `cut_follow` is allowed on the
launcher's files since this round (critique K18); once she is held, B2's `cut_req 2 1` raises the stand-in 0x5354DEAD with the
test black: the tester's state). Covers `subtitles cutscene`. Defaults, `launcherini local-test`, `-SeedSaves story-pack
-GuestSeed profile-only`.

| run | scenario | result |
|---|---|---|
| `20261220-134153-two-games-sub-relay-stall` | two-games-sub-relay-stall | **PASS** (75 steps, 0 failed). Held at 41.5 s (`host cutscene kind 1 ...: guest held; root sqCs02S00850`), `cut_req 2 1` at 41.7 (`test request 0x5354DEAD raised ...; the test black made`; `cut_req 0`: `Cutscene 1 (0x5354DEAD ref 0 owner none); gs cur 0x40`); the host's line 1 at 54.0 (12.3 s into the stall) `-> shown in her game's own subtitles`, `held 1, her cutscene 1, nothing of hers plays`, line 2 at 55.4 the same; screenshots 01 / 02 (mean 0.3 / 0.4: "Something wrong, Sam?" in her native subtitles on the black); `cut_req 3` at 56.4 dropped it and lifted the fade; lines 3 and 4 shown with `her cutscene 0`. Status: shown 4, not shown 0, `shown over her stalled cutscene state 2`. No `not shown: her own game is in a cutscene`, no FAULT, no dead-copy act; 0 game-server writes, saves unchanged, restored. |

Not run: `sub_stall_show=0` (unit-tested: the default `ShowIn` keeps the v1.0.14 refusal), her own in-game cutscene or movie with
a host line arriving (K17's live cases: unit-tested in `TestStallShow`, no lab seed plays one on her side while the host relays),
the gap between two of her own chained networks (the 3 s rootless age: unit-tested), a stall made by her refused completion (B2's
run shows that state; with the rescue it now lasts about 8 s, under which the first 3 s keep refusing).

## r19: fixes (devdash `r19`, the fixer; no new key)

The round's review findings fixed in code (docs/coop-session.md "The baggage-edit gate (r19)", "The host's chained sequence
(r19)", "Her stalled cutscene state"; docs/open-work.md "the review fixes"): B1: a deferred delete is never aged out while the
screen stays up (`DeferDecide` has no age, `DeferLong` logs once past 120 s; only a new world drops it), the drain waits through a
load / area change / Game Over / faint / movie / in-game cutscene too (`BagDrainBlock`, `kBagDrainGs`), an unreadable game state
refuses a caller's delete instead of queueing it (`BagEditDefers`), world cargo's ignore of her just-deleted copy lasts while its
delete waits; B2: an in-game cutscene (bit 19) is never a stall (`CutStallCounts`), S4 waits 15 s for any chain plan
(`CutStallIn.chain`), S5 remembers a hold only while her copy was stalled or rescued (`CutHoldRemembered`) and forgets a plan
started by another path or a row she already watched (`HeldForget`, `CutReopenIn.followed`); B3: "linked" is live only while the
rootless state is under 8 s (`kLinkedLiveMs`) and the rootless age is stamped linked or not; `sub_relay 0` adds the guest's
`her cutscene now` verdict line; two-games-cutscene-next-plan is `select: probe`. Unit tests: cargo_rules_tests `TestDefer`,
scene_rules_tests `TestCutStall`, sub_rules_tests `TestStallShow`. Same seeds and ini as B1-B3 (story pack, `launcherini
local-test`, `-GuestSeed profile-only`, defaults; the sub-relay-stall run keeps its only override `@guest ini cut_follow=0`). The
DLL: 141629 and 142335 on the fixed code (winhttp.dll 464e3c18...); 142859 on the final DLL (ccd913d1...), whose only source
change since is comment text in config.hpp. All three: 0 game-server writes, saves unchanged, restored ok.

| run | scenario | result |
|---|---|---|
| `20261220-141629-two-games-cutscene-chain-knot` | two-games-cutscene-chain-knot | **PASS** (139 steps, 0 failed, 397 s). Her refused Order 3 at 222.734, the stall rescue's drop of 0x0015DF5D at 230.734 (8.0 s, trigger "her game's refused order completion"), cleared 0.0 s after, her line not posted, screenshot after the rescue mean 124.1 (the world). New step: `sub_relay 0` 3.4 s into the stall: `[sub] status: her cutscene now: kind 1, linked, rootless 3.4 s: linked with the host's, rootless under 8 s`: the presence IS linked in the real stall (the finding's latch) and the rootless age is now stamped while linked (before the fix it stayed unknown, i.e. live for good). No false rescue, no soft_none / soft_failed. |
| `20261220-142335-two-games-sub-relay-stall` | two-games-sub-relay-stall | **PASS** (75 steps, 0 failed, 106 s). As 134153: lines 1-2 shown on her rootless stand-in stall with `held 1, her cutscene 1, nothing of hers plays`, 3-4 after the drop; the new status line at the end `her cutscene now: kind 0: no cutscene state`. |
| `20261220-142859-two-games-cargo-strip-terminal` | two-games-cargo-strip-terminal | **PASS** (62 steps, 0 failed, 199 s). As 113451: load #2's pass waited under her map (`the pass waits: a terminal or cargo menu is up in this game (gs 0x20)` at 51.8, the kit pass at 52.8), `the pass runs: the screen closed 5.5 s ago` at 84.9, 6 stripped, gone 6/6 (ok), then the kit pass; no refusal, no deferred delete, no crash. |

Not run: a host line shown over a LINKED stall (the lab host sends no line during the chain-knot stall; `TestStallShow` replays
the tester's timeline with linked: shown from 824.53 s), a real in-game cutscene of hers during an open follow run (unit test:
60 s of 0x800080000 never starts a stall), S4 / S5 in game (no lab seed has a host network after a played copy's stall), a
deferred delete (G3) at all, the drain's transition wait, the unreadable-state refusal, and world cargo's extended ignore.

## r18: the review fixes (devdash `r18`, the fixer; no new key)

The round's review findings fixed in code: the dead-copy state keyed on the run (`g_rs.gen`) and its copy (`g_rs.copies`)
instead of the host's cut number (`DeadSync` / `DeadOfRun`, cut_follow.cpp; a new run also for a new link session); the quiet
trigger's chain hold (`kCutDeadChainHoldMs` 15 s while a plan of the same cut waits to start here or the host has no root yet;
trigger `quiet 15 s (...)`; unit-tested in `TestCutDead`); the black lift's plan wait (`kBlackPlanWaitMs`, `TestBlackLift`) and
its guards (no local player, an excluded state, the fallback's QuitGame pending: nothing; `movefade::CallState` reads the fade
object first); the cremation probe's end (no kept-fact call once the network left, no game call without a player or in a
load); `CallNotifyStartObj`'s mission-system check; a later guest's SETS without its language (`players::MaskSetsForLaterGuest`,
unit-tested in players_rules_tests, no three-player run); the launcher's profile refresh never deleting the only old copy
(code-read; no unit test can make a move fail). Same seeds and ini as B1 / B2 (story pack, `launcherini local-test`,
`-GuestSeed profile-only`). The DLL: runs 212546 to 213508 on the fixes before the last two log-text changes (the stand-in's
end text, from 212920 on, and the `quiet 15 s` trigger name); 214734 on, the final DLL. All passing runs: 0 game-server
writes, saves unchanged, restored ok.

| run | scenario | result |
|---|---|---|
| `20261219-212546-two-games-cutscene-dead-copy` | two-games-cutscene-dead-copy | PASS (90 steps). `died: ... (trigger: quiet 2 s): ids 0x5354DEAD ... dropped`, `dead copy cleared ... 0.1 s after the drop`, reason 5, `story follow verified`. No chain hold (his root was seen), no "new copy" line. |
| `20261219-212920-two-games-cutscene-dead-skip` | two-games-cutscene-dead-skip | PASS (88 steps). The host's skip on her rootless running copy 9.7 s in: dropped, cleared 0.0 s after. |
| `20261219-213134-two-games-cutscene-dead-quit` | two-games-cutscene-dead-quit | PASS (75 steps). The stand-in's new end text; `dead copy NOT cleared 3.0 s after the drop`, QuitGame, the title 0.5 s later, `in the world again 10.5 s after`; no `black screen` line during the quit (the lift's QuitGame guard). |
| `20261219-213323-two-games-cutscene-black-lift` | two-games-cutscene-black-lift | PASS (84 steps). `black screen lifted: black 5.2 s ...`; her end probe `ldfn_00060_Cs02S00850_play gone (network left)` (the start's fact not re-used once the network left). |
| `20261219-213508-two-games-cutscene-follow-cremation` | two-games-cutscene-follow-cremation | PASS (124 steps). Her real dead copy of row 10 ended at 81.6 s and was dropped at 96.6 s: the chain hold (the host's own copy has no root in this lab), then `dropped (2 call(s))`, cleared 0.0 s after (the trigger still named `quiet 2 s` in this DLL). |
| `20261219-214734-two-games-cutscene-follow-cremation-bag` | two-games-cutscene-follow-cremation-bag | FAIL by one optional step (`died:` within 8 s of her copy): the chain hold moved her drop to the host's skip 12.7 s after her copy ended (`trigger: the host's skip`, dropped, cleared). The step was removed (step 5 waits for the drop). Not relied on. |
| `20261219-215111-two-games-cutscene-follow-cremation-bag` | two-games-cutscene-follow-cremation-bag (the step removed) | PASS (123 steps, final DLL). The host's skip dropped her real dead copy 11.3 s after it ended, cleared 0.0 s after; his dev copy dropped and cleared 0.3 s after. |
| `20261219-215427-two-games-cutscene-stuck` | two-games-cutscene-stuck (regression) | PASS (93 steps, final DLL): `still runs 15.0 s after his ended ... skipped here (stuck-copy escape)`, reason 5; no dead-copy line. |
| `20261219-215707-two-games-cutscene-follow-cremation` | two-games-cutscene-follow-cremation | PASS (124 steps, final DLL). Her copy ended at 90.0 s, dropped at 105.0 s `(trigger: quiet 15 s (a plan of that cut pending, or the host's root not seen))`, cleared 0.0 s after. |

Not rerun (their code is unchanged since their PASS): two-games-sub-relay-language (settings_match and sub_relay untouched; the
SETS mask only acts on a later guest's slot). Not run: a chained cut whose first network dies and whose second plays (the
per-copy reset: code-read and unit-tested rule only); a plan that arrives while her screen is black (the plan wait: unit-tested
only); a three-player session (the SETS mask); a failed profile swap (the launcher).

## r18: B3 the guest's language and the host's subtitles in his language (devdash `r18`, builder B3; `sub_lang`, `sub_lang_test`)

The same tester: their host played in Russian, they in English; their co-op game stayed English whatever they set. B3a (the
launcher refreshes `coop-guest`'s profile copy when her real one changed, `profile-source.txt`) is unit-tested only
(st_launcher_core_tests: first copy, kept, the real profile changed -> refreshed, no record -> refreshed once, an interrupted
refresh's leftovers, a link in the real profile -> failed with the old copy kept and no refusal, no real profile -> kept): the
testenv seeds the guest scratch itself, so no hidden run goes through SeedSessionGuest. B3b: the written language in SETS
(`kSetsLanguage`, CAPS3 `kCap3SetsLang` 0x800000), the guest's log line and one native line, the host's mirror line, the
relay's UTF-8 log text; the scenario two-games-sub-relay-language (story pack point 13, the launcher's Local test ini, the
host's `sub_lang_test=16` = a Japanese game, `-GuestSeed profile-only`; `sub_relay 9` on the host relays one synthetic Kana +
Han cutscene line). Covers `subtitles settings native-ui host-save`.

| run | scenario | result |
|---|---|---|
| `20261219-203854-two-games-sub-relay-language` | two-games-sub-relay-language (first version: `ini sub_lang_test=16` without `@host`) | FAIL by the scenario (step 23: the test key went to both games, so both reported Japanese: `[sub] host's language Japanese (16), ours Japanese (16): the same text language`). The SETS language and CAPS3 bit worked (`partner caps3 (caps3 0x95BF1F)`). Not relied on. |
| `20261219-204028-two-games-sub-relay-language` | two-games-sub-relay-language (with the design's font check, `sub_lang=1` logging it) | PASS (48 steps). Guest: `[sub] host's language Japanese (16), ours English (1): his relayed subtitles show in his language`, `[nativeui] the host's language line (try 1) queued: <host>'s game is in Japanese: ...` (posted to the ring, suppression 0); the synthetic line `would not be shown: the host's text needs the Japanese font her game (English) has not loaded (sub_lang=2 skips it); shown` and `shown in her game's own subtitles`. **Screenshot `02-guest-kana-subtitle`: "サムです。テストの字幕 #1" drawn as glyphs in her English game** (critique C11): the font check / skip was then removed. |
| `20261219-205013-two-games-sub-relay-language` | two-games-sub-relay-language (final code: no font check) | PASS (47 steps, 158 s). The same SETS / note / mirror lines; the Kana + Han line shown and removed by the host's removal; `[sub] status: ... shown 1, removed 1 (+0 after 15 s), not shown 0`; settings status `language (sub_lang 1) ours 1, the partner's 16, partner takes it yes, note posted` (host: ours 16, the partner's 1); no "would not be shown", no FAULT. 0 game-server writes, saves unchanged. Basis of `sub_lang=1`. |

Not run: a real Join through the launcher's refresh (B3a; check `profile=refreshed-no-record` in the next guest bundle), a real
host in another language (the test key stands in), Hangul / Arabic lines on a Latin-script game, the native line on a
screenshot (it was posted; the screenshot came 8 s later), a v1.0.13 partner (no kCap3SetsLang: unit-tested by the codec's
strictness only), a second guest.

## r18: B2 the cremation probe, the dev-copy drop and the black-screen lift (devdash `r18`, builder B2; `cut_black_lift`, `cut_black_test`)

The same tester as B1. B2a: the real Order 3 cremation (row 10 cs01_s00700, network d80ceca7) with read-only probes at each
copy's start and end (docs/coop-session.md "The cremation probe (r18)"). B2b: the dead-copy drop for a dev `story_cut` copy
(story_jump's `DevDeadTick`, rides `cut_dead_escape`). B2c: the black-screen lift (`scenerules::BlackLift`, unit-tested;
cut_follow's `BlackTick`; coop-session.md "The black screen of a sequence (r18)"). Three new scenarios, all on the launcher's
Local test ini with `-GuestSeed profile-only`: two-games-cutscene-black-lift (story pack point 13, row 16, the guest's
`cut_black_test=1`), two-games-cutscene-follow-cremation (story pack point 11, the host's `story_order 2 2` / `1 3` into
Order 3, both teleported to the cremator, `story_cut 1 10 1` on the host so the cut follow sends it; after his skip,
`story_cut 2`), two-games-cutscene-follow-cremation-bag (the same with the guest's `strip_order_cargo=0`: her world keeps the
body bag). Covers `cut-follow cutscene story host-save` (+ `story-follow orders` for the cremation pair).

| run | scenario | result |
|---|---|---|
| `20261219-194502-two-games-cutscene-black-lift` | two-games-cutscene-black-lift (`cut_black_test=1`: a black fade when her followed copy ends) | PASS (84 steps, 266 s). Her copy of row 16 played (probes at start and end); `cut_black_test` black at 60.8 s (state 1), `[scene] black screen lifted: black 5.3 s with no cutscene here (... her last copy ended 5.9 s ago ...; fade 2)` and `[fade] lifted (a black screen with no cutscene here): state 2 black -> fading in`; screenshots 02 black, 03 her world. No `black screen seen`, no dev-copy line, no FAULT. Basis of `cut_black_lift=1`. |
| `20261219-194954-two-games-cutscene-follow-cremation` | two-games-cutscene-follow-cremation (first version: waits 90 s for the host's end probe) | FAIL by the scenario (step 110: the host's copy of row 10 never ended: his network left its wait node 0.02 s after the fact and hung busy with no root, gs 0x40; his skip with guid 0 did nothing). **The tester's bug reproduced on the guest**: her copy left its wait node 0.26 s after the play fact, AutoDestroyed 1.4 s in, unbound; end probe `Cutscene 1 (0x28018AA5 ref 1) ... new since the start: 0x28018AA5 (owner none)`; B1's escape (quiet 2 s): `ids 0x28018AA5 (ref 1, owner none) dropped (2 call(s))`, `dead copy cleared ... 0.0 s after the drop`, `cut_req 0`: Cutscene 0; resync reason 5; released after his 60 s hold. C13: outcome (a) (a real leak in the Cutscene map, dropped and cleared) and (c) (the owner walk does not match the real id). Probe facts at the start, both sides: play fact 1, model type equal 1, MenuCameraHold 0, s00750 0; Order 3 attempt 4 state 2; her pieces 0 (stripped), his 1 (on Sam 0). |
| `20261219-195730-two-games-cutscene-follow-cremation` | two-games-cutscene-follow-cremation (his `story_cut 2` after the skip; the dev-copy drop expected on him) | PASS (124 steps, 156 s). Hers as in the run above (`died ... (trigger: quiet 2 s): ids 0x28018AA5 (ref 1, owner none) dropped (2 call(s)); 0 kept`, cleared 0.0 s after, `cut_req 0` Cutscene 0, resync verified with his autosave). His: `stopped by request (network Stop) after 13.8 s`, end probe `Cutscene 1 (0x28018AA5 ref 0) ... (owner none)`, 2.1 s later `the dev copy died (trigger: quiet 2 s; watch ended 2.1 s ago, bound no, no root, gs 0x40): ids 0x28018AA5 (ref 0, owner none) dropped (1 call(s)); 1 dropped, 0 kept`, `dev copy cleared: the game left the cutscene state 0.3 s after the drop`. 0 game-server writes, saves unchanged. |
| `20261219-200054-two-games-cutscene-follow-cremation-bag` | two-games-cutscene-follow-cremation-bag (first try) | FAIL at step 34 (harness, before any B2 code ran): the host's game took a title Continue (`title Continue (type 0xF, index -1) -> manualsave15`, Order 1) at 9.4 s before the quickstart's story 11 load was called; not seen in the two reruns; not investigated (start / quickstart, not cutscene code). |
| `20261219-200324-two-games-cutscene-follow-cremation-bag` | two-games-cutscene-follow-cremation-bag | FAIL by one optional step that still expected the bag's DeleteBaggage line (fixed to `kept (strip_order_cargo is not 1)`); every required step passed. Her world kept the bag (`order 30 state 1 holder 0: kept`, `DUPLICATE: 1 piece(s)`; probe `its pieces here 1 (on Sam 0)`), and her copy died the same way: left its wait node 0.26 s in, AutoDestroy 1.3 s in, 0x28018AA5 left, dropped, cleared 0.0 s after. Her clothes change for the cut (variant 2 -> 3) finished 1.1 s in, as his. His dev copy dropped and cleared as in 195730. |
| `20261219-200807-two-games-cutscene-follow-cremation-bag` | two-games-cutscene-follow-cremation-bag (the optional step fixed) | PASS (124 steps, 159 s). The same verdict: with the bag her copy dies at 1.3 s (AutoDestroy, 0x28018AA5 ref 1, owner none), the quiet 2 s drop clears it 0.0 s after; his dev copy dropped (ref 0) and cleared 0.3 s after. H1 (no bag) is out. |

Not run: the tester's real state (the host delivering the bag at the cremator's terminal: in the lab neither player is at the
terminal and the host's own copy hangs too, so H2, the terminal camera, is not decided); report 2's sequence (the session's
log was rotated out of the bundle; the lift was proven on a test fade, not on a chain's real fade-out); the lift's "seen, not
lifted" paths (`cut_black_lift=0`, a black with the host merely in a cut, the 30 s gap) are unit-tested only; the review fix's
plan wait (a plan of the host's waiting to start keeps the black: unit-tested only, no run had a real chained sequence); the
host's following cuts after the escape (s00750 private room, s00760 mission: see B1); the dev-copy `NOT cleared` and 60 s
give-up paths; `cut_req 1` on the real id.

## r18: B1 the dead copy (devdash `r18`, builder B1; `cut_dead_escape`, `cut_dead_test`; the launcher's Local test files)

A tester's guest stood in her game's cutscene state with a black screen while the host watched and skipped (Order 3's
cremation): her followed copy died 0.3 s after its play fact and left her game's Cutscene request raised
(docs/coop-session.md "The dead copy (r18)"). Code: `scenerules::CutDead` (unit-tested), cut_follow's `DeadTick` / `DeadAct`
(the leaked ids dropped through DSNotifyEndSequence / DSNotifyEndInGameCutscene with a stand-in, the fade lifted, the resync),
the host-skip trigger in scene_sync's OnRemoteSkip, the QuitGame fallback, the `cut_req` debug action and the test key
`cut_dead_test` (hidden runs only). Three new scenarios (story pack point 13, `launcherini local-test`, `-GuestSeed
profile-only`, row 16 cs02_s00850; covers `cut-follow cutscene story host-save story-follow`); the only ini line is the
guest's `cut_dead_test`.

| run | scenario | result |
|---|---|---|
| `20261219-190829-two-games-cutscene-dead-copy` | two-games-cutscene-dead-copy (`cut_dead_test=1`: her copy's test request 0x5354DEAD, a black fade, its watch ended 0.5 s later: `bound no; frames 0..0`) | PASS (90 steps, 121 s). 2.0 s after the watch: `died: ... (trigger: quiet 2 s): ids 0x5354DEAD (ref 0, owner none) dropped (1 call(s)); 0 kept`, `[fade] lifted (the dead copy): state 2 black -> fading in`, `dead copy cleared: her game left the cutscene state 0.0 s after the drop`, the follow over, `cut resync: asked (host cut #1): reason 5`; `cut_req 0`: Cutscene 0, InGameCutscene 0; she stayed held until his cut ended (`host cutscene over (14.5 s): guest released`); his skip `ignored here (no cutscene here ...)`; the host armed and offered `(autosave0, cut resync)`, `story follow verified`, the window over (world #1 -> #2). No QuitGame, no FAULT, no byte check failure. Screenshots: 01 black (mean 7.8), 02 her world (56.1). |
| `20261219-191106-two-games-cutscene-dead-skip` | two-games-cutscene-dead-skip (`cut_dead_test=3`: the test request with her network left in its wait loop, the watch running) | PASS (88 steps, 125 s). No escape for 9.9 s (a running watch never takes the quiet trigger); the host's skip: `host skipped (cut #1, ...): her rootless copy of that cut (no root GUID here, started 9.9 s ago): the dead-copy escape`, the watch abandoned (`ended (the dead-copy escape) after 9.9 s`, no network Stop), `died: its watch still runs (9.9 s; network registered) ... (trigger: the host's skip): ids 0x5354DEAD ... dropped (1 call(s))`, cleared 0.0 s after, reason 5, his autosave loaded and verified. |
| `20261219-191325-two-games-cutscene-dead-quit` | two-games-cutscene-dead-quit (`cut_dead_test=2`: as dead-copy, the drop not made) | PASS (75 steps, 100 s). `died: ... cut_dead_test=2: the drop is not made`, the fade lifted, `dead copy NOT cleared 3.0 s after the drop (gs 0x40): back to the title (the fallback)`, QuitGame, `back at the title 0.5 s after QuitGame`, the host's late-join offer (#2), `in the world after 6.9 s`, `dead copy: in the world again 10.6 s after the fallback's QuitGame; her line queued`; `cut_req 0` there: Cutscene 0 (the teardown cleared the test request). |
| `20261219-191522-two-games-cutscene-stuck` | two-games-cutscene-stuck (regression, unchanged scenario) | FAIL by the scenario only: `partner caps3 \(caps3 0x[2367]\)` no longer matches today's caps3 (0x15BF1F: later rounds added bits). The regex is widened to `0x[0-9A-F]*[2367ABEF]` in two-games-cutscene-stuck and two-games-cutscene-resync (bit 1 or 2 in the low digit, as meant). |
| `20261219-191720-two-games-cutscene-stuck` | two-games-cutscene-stuck (regression, the widened regex) | PASS (93 steps, 132 s): the stuck-copy escape as before (`still runs 15.2 s after his ended ... skipped here`, reason 5, the load); no dead-copy line (her copy had its root). |

The real dead copy was then read by B2's runs `20261219-195730-two-games-cutscene-follow-cremation` and
`20261219-200807-two-games-cutscene-follow-cremation-bag` (below / above, "r18: B2"): row 10's network leaves id 0x28018AA5 in
the Cutscene map (+0x70; InGameCutscene 0), owner none; the quiet 2 s drop cleared it and her game left the cutscene state
0.0 s after. These B1 runs' black fade is the test key's own (the real dead copy logs no `[fade]` line).

Not run: the tester's real terminal state (the host delivering at the cremator; see B2); the host's following cuts after the
escape (in the tester's Order 3 log he went on to cs01_s00750, the private room, kind 3, at 71.6 s and sqCs01S00760, mission,
at 73.7 s: whether she then follows or pulls his next CUTPLAN, dies again or stays correctly held is not run; the next probe,
with a seed saved at Order 3's pickup); a chained cut whose first network dies and whose second plays (the review fix keys the
dead-copy state on the run and its copy: unit-tested rule, code-read only); the stuck-copy and 10 min cap triggers on a rootless
copy (unit-tested only); `cut_req 1`; the `leaked` read's limits (more than four new ids, an unreadable map) and an id another
network owns (kept); `cut_dead_escape=0`; the native lines on screen (queued in the log only).

## r17: the host's stutter (R3) perf probes (devdash `r17`, investigation; temporary per-module tick timers, never committed)

A tester's game stuttered only when hosting (regular frame-time spikes over a 60 fps cap; smooth as guest). Two probe runs on
a measuring build: `player_sync.cpp`'s per-frame tick with a QPC timer around each module's call and the whole tick, a 30 s
`[perf]` summary (calls, mean, max, >1 / >3 ms per module; ticks over 1 / 2 / 4 / 8 ms; frame gaps over 20 / 33 / 50 ms) and
each tick over 2 ms named by its slowest module, plus a 20,000-call `mem::Rd` bench. The build was made in build-testenv
only and the source restored right after (the instrument script: the round's scratch `r17/inv/perf/instrument.py`). The
findings and the fixes: the round's scratch `r17/inv/perf.md`. Both scenarios stay as probes (`# select: probe`).

| run | scenario | result |
|---|---|---|
| `20261219-093325-perf-host-alone` | perf-host-alone (complete-100, host alone: the guest refused in DllMain) | FAIL by the supervisor's check only (the refused guest writes no gate / stats-guard line; the host's are on; 0 game-server writes, saves restored ok). In the world at ~118 fps: tick mean 0.42 ms; 29-31 ticks over 8 ms per 30 s, every one `etarget::Tick` 8.5-9.5 ms exactly once a second (its M3 registration pass `Register()` -> `WalkActors()`: three `mem::Rd` per registry slot over 12,156 slots, the host only, with no partner); `carshare::Tick` 4.2-4.5 ms every 10 s (its full walk); `bosssync::Tick` 4.4-4.9 ms every 30 s (the census's full walk); `mem::Rd` 0.25 us per call. |
| `20261219-094051-perf-two-games` | perf-two-games (complete-100, launcherini local-test, both in the world) | PASS (29 steps). Linked, at the 60 fps cap with two games on one PC: host tick mean 2.0 ms, 73-89 ticks over 8 ms per 30 s; guest 1.8 ms, 53-61. Both: `esync::Tick` 10-11 ms twice a second (its 2 Hz walks), `gear::Tick` 0.7 ms per tick (2-3 ms every 100 ms), `botshare` / `carshare` ~5 ms every 10 s, `bosssync` 4.8 ms every 30 s. The host only: `etarget::Tick` up to 17.7 ms once a second. `mem::Rd` 0.29-0.34 us per call. |

## r17: B1 the hologram after a postbox (devdash `r17`, builder B1; `body_ui_hold`; the launcher's Local test files with no ini lines)

R1 "player that interacts with postbox turns the other player into a hologram", permanent until reconnecting
(docs/real-partner-body.md section 56). Code: a realize while this game's Sam sleeps is torn down, never refused
(`bodychain::OnValidateFailed`, no key); body_recover's new-session and once-per-world forgets of every refusal; `body_ui_hold=1`
(`presence::UiBlocksLoad` / `UiHoldsBody`: no partner body load in a terminal / the cargo menu or in Sam's first second awake;
the partner's body kept at its terminal); the new test op `body_chain 7` (the realize held until our Sam is asleep). New
scenario `two-games-body-terminal` (complete-100, `launcherini local-test`, the defaults; covers `partner-body partner-holo
presence`): A, on her screen, `body_chain 7` then the watchtower's UI (as two-games-host-pays: `dev_build 9 0 3`, START held);
B, she stays 12 s in the UI and the host's status line must show her body live.

| run | scenario | result |
|---|---|---|
| `20261219-103023-two-games-body-terminal` | two-games-body-terminal | FAIL (scenario) at its first body wait: it waited for `real 'sam'` but the launcher's Local test shows the host as Fragile and the guest as the porter (regexes now any body); nothing of the fix had run. |
| `20261219-103303-two-games-body-terminal` | two-games-body-terminal | PASS (53 steps, 107 s; `[config] body_ui_hold=1` on both, no ini line). A: `body_chain 7` armed, 'fragile_suit' loading; START held: `our activity: terminal` 51.969 s, her Sam asleep 52.079 s, `body_chain 7: realize of 'fragile_suit' processed with our Sam asleep`, `'fragile_suit' realized while this game's Sam is asleep (no skeleton to map it to): not refused; tried again when he is up`, the teardown; the UI closed (one B), her Sam up 56.032 s with `not loading while our Sam is in a terminal or the cargo menu, or up for under 1 s` once, the real 'fragile_suit' at 57.063 s (1.03 s after he woke); `real refused 0 (transient 0`. B: her UI 17.5 s; the host's `the partner is at a terminal or the cargo menu: its body stays where it stood` 10 s after her last live pose, the status line `present 1, state visible` 12 s in; his game never removed her body in A or B (no teardown on his side after the setup); her view of him back as 'fragile_suit' 1.05 s after her Sam woke. No `will not be tried again ... (Sam's skeleton not available)`, no `falling back to 'holo'` on either game, no `partner silent for 10 s`. Saves unchanged, 0 game-server writes. |

Not run in a game: the natural race (a load started on a short wake-up inside a UI: this top-level UI had no wake-ups between
screens), a real postbox / MULE post / locker / delivery terminal (the structure's UI stands in), the F1b forgets (a new link
session, the climb's once per world), the second partner's and the self view's realize-while-asleep paths, the starvation hold
after a UI, the stuck-bit guard (unit-tested: `st_body_chain_rules_tests`, `st_presence_rules_tests`). No control run on the old
code (the realize-while-asleep line exists only on the path that refused before; holo.md's evidence). Both runs are in
tools/testenv/protected-runs.txt.

## r17: B2 the host's stutter (devdash `r17`, builder B2; `perf_log`, `perf_alone`, `actor_index`; the launcher's Local test files with no ini lines)

R3, one tester's game stutters only while hosting (their v1.0.12 logs: hosting alone). Code: perf_cost.cpp (the cost line, the
`perf` debug action, `ST_PERF` around every module call in player_sync's tick), actor_index.cpp (one registry pass a slice per
frame, read by enemy target, enemy sync and its camp walk, the boss census, the carriers and the bots; docs/enemy-sync.md
section 42), the alone gates (no MULE table registration with no partner, the table retired after 5 s alone; our gear read once
a second with no partner and no self view; the carriers' empty-world walk every 10 s without a fresh index), the pure rules in
perf_rules.hpp (`st_perf_rules_tests`). F4: the supervisor no longer requires the gate / stats-guard lines of a guest refused in
DllMain as the scenario expects. Scenarios: `perf-host-alone` reworked (covers `perf host-save`; the host alone, the guest
refused), new `perf-two-games` (covers `perf launcher host-save`; `launcherini local-test`: the host Continues alone with the
link cut by `coop_session 1`, then the link back and the guest's late join). In hidden runs a third line names the ten modules
with the largest max (`[perf] 60 s modules by max (hidden runs)`).

| run | scenario | result |
|---|---|---|
| `20261219-110551-perf-host-alone` | perf-host-alone (complete-100) | PASS (26 steps, 276 s; `online gate: guest refused in DllMain as expected`). `[config] perf_log=1 perf_alone=1 actor_index=1`; `registration waits for a partner`; `our gear read every 1 s`; `[actidx] first pass: 12156 actors in 1026 ms (period 2000 ms, alone)`. Two minutes: tick mean 0.47 / 0.48 ms, max 8.5 / 5.9 ms, over 8 ms 1 / 0 (was about 60 a minute), frames over 33 ms 1 / 0; slow modules only esync / gear / saveguard once each (2.1-5.3 ms); no etarget, carshare or bosssync call over 2 ms. Index: a pass of 801 ms every 2 s, 128 reads a tick; census 2 / carriers 6 takes, 0 fallbacks. `mem::Rd` 0.246 us, QPC 0.015 us. Saves unchanged, 0 game-server writes. |
| `20261219-111007-perf-two-games` | perf-two-games | FAIL (scenario): the first alone minute holds the world's entry (the self view's body realize, `realbody::Tick` 84 ms once; 3 ticks over 8 ms); its one-window check now reads two windows. |
| `20261219-111434-perf-two-games` | perf-two-games | PASS (54 steps, 313 s). The host alone: minute 1 (entry) mean 0.98 ms, over 8 ms 3 (realbody 86 ms once; bosssync 4.9 / carshare 4.9 ms: their own walks before the index's first pass); minute 2 mean 0.97 ms, max 7.2 ms, over 8 ms 0; every module but saveguard (4.7 ms once) and gear (the self view keeps it at 100 ms here: mean 378 us, max 3.7 ms) under 1.7 ms; actidx mean 54 us, max 266 us. The link back: `a partner linked: the MULE table registers now` 0.0 s after the HELLO, the late join, every consumer's `registry walks from the actor index` on both games. Linked: host minute 1 (the join) over 8 ms 7 (scene 14.5, esync 8.6, gear 8.1, etarget 4.3 ms max); minute 2 mean 1.82 ms, max 9.5 ms, over 8 ms 1 (was 146-178 a minute), esync max 5.6 ms (mean 59 us), etarget max 0.59 ms (was up to 17.7), gear mean 804 us; actidx mean 170 us, max 590 us, a 483 ms pass, 0 resets, 0 fallbacks. Guest minute 1 (her join: realbody 163 ms once) over 8 ms 6; the next 45 s mean 1.72 ms, over 8 ms 0. Saves unchanged, 0 game-server writes. |
| `20261219-112628-two-games-carrier-guard` | two-games-carrier-guard (consumer: carriers) | PASS (110 steps); the carriers, bots, census and enemy sync on the index in both games. |
| `20261219-112815-two-games-bot-follow` | two-games-bot-follow (consumer: bots) | PASS (48 steps). |
| `20261219-112110-two-games-enemy-target-defaults` | two-games-enemy-target-defaults (consumer: enemy target) | FAIL at TS: after op 12's park the stimulus was out of the AI manager's live list on the next tick (`pstim forgotten (not in the live list as ours any more)`), not the index's list; the next two runs passed TS. |
| `20261219-113055-two-games-enemy-target-defaults` | same | FAIL by its last `nolog [gate] OTGC WRITE` only: the game built `urn:otgc_set_mission_progress` 5 s after op 13's RemoveEntityNow on the partner body (dropped by the gate; 0 sent). Every behaviour step passed. In no other run since 2026-12-15. |
| `20261219-113742-two-games-enemy-target-defaults` | same | PASS (125 steps); enemy-target-gate: every item PASS but TO INCONCLUSIVE (the camp went to the guest before a host MULE engaged her); etarget 140-177 index takes a minute, 0-1 fallbacks. |
| `20261219-112334-two-games-enemy-camp` | two-games-enemy-camp (consumer: enemy sync's camp walk) | FAIL (scenario timing): her MULEs boarded their trucks and her camp alerted after 58 s (3.5 s in 20261206-201457), so the host's `kept by the guest` line was already written and the next `enemy_look` came 0.17 s after the last (`too soon after the last teleport`). |
| `20261219-113334-two-games-enemy-camp` | same | every behaviour step ok (208 steps); FAIL by its last `@guest nolog byte check FAILED` only: `[mtheft] guest: the baggage can-move check 0x142CD2390 byte check FAILED`, present in every guest log since r15's world_cargo detour on that function (20261217-144314 too), not this round's. |
| `20261219-114131-two-games-boss-share-ww1` | two-games-boss-share-ww1 (story-pack; consumer: the boss census) | FAIL by its optional `?waitnew 40 [self] cutscene (state` only (an optional step's failure counts in the supervisor); every required step ok: `share cliff 2E000: on` on both, his hits and her relayed hits applied, back released. The census found Cliff with its own walk after the area jump (the index restarts on a load) and used the index before it. |

Measured against the round's targets (the test PC; x2.7 for the tester's PC, from their bundle's read cost): host alone
over 8 ms 0-1 a minute (target 2), etarget / carshare / census under 0.36 ms max in a steady minute (targets 0.5 / 1 / 1.5 ms;
about 1 ms there), actidx mean 54 us (target 0.1 ms; about 0.15 ms there); linked over 8 ms 1 in a steady minute (target 6),
etarget max 0.59 ms (target 3), actidx mean 170 us (target 0.3 ms). Missed: the linked host's tick mean 1.82 ms (target 1.5;
about 4.9 ms there), of which our gear read is 0.8 ms (open-work), and enemy sync's max 5.6 ms (target 3), twice a minute.
The 4-8 ms band (review): before (094051, linked host) ticks over 4 ms were 124-141 and over 8 ms 73-89 per 30 s, so about
70-136 a minute fell between 4 and 8 ms; after (111434, the steady linked minute) 354 over 4 ms and 1 over 8 ms. The linked
host's ticks between 4 and 8 ms rose about 2.6-5x, mostly gear::Tick (552 calls over 2 ms a minute, max 4.7 ms); at the tester's
x2.7 those are 11-22 ms ticks. Note: these runs and the consumer reruns used DLL 04b78a.., built before B3's enemy_sync.cpp
changes; B1's PASS used a DLL built before later edits of body_chain_rules.hpp and player_sync.cpp. The final DLL's runs are in
"r17: review fixes".

Not run: the tester's PC; the gear read's 1 s rate in the launcher's files (their host shows Fragile's self view, which keeps
it at 100 ms; proven in perf-host-alone only); a group moving mid-pass and the dedupe (unit-tested only), a registry move without a load; the index
finding a boss (the WW1 census used its own walk after the jump); the camp walk's first-camp-wins order with a duplicate. All
runs are in tools/testenv/protected-runs.txt.

## r17: B3 knocked-down MULEs during a menu (devdash `r17`, builder B3; `enemy_menu_keep`; the launcher's Local test files with no ini lines)

R2, "using a mule postbox or interacting with any inventory thing like the vehicle cargos makes all knocked down mules revive
for the guest until I close the cargo menu, then they fall again" (docs/enemy-sync.md section 43; coop-session.md "Knocked-down
MULEs during a menu"). `enemy_menu_keep` at its default 1 on both games (`[config] enemy_menu_keep=1`, `[enemy] menu keep: on`).
Code: enemy_rules.hpp (`kMenuTailMs`, `MenuKeepCapMs`, `InMenuTail`, `MenuKeepNow`, `MenuHoldsGuestPlace`, `GuestMenuKeep`,
`MenuOrFirstFrames`, `MenuSilenceFrom`, `MenuBackstopKeeps`; `TestMenuKeep` in `st_enemy_rules_tests`), enemy_sync.cpp
(`MenuTick`, `MenuHostPlace` in HostTick, `CampKeep()` for her camps, the guest hold in GuestTick, the post-keep silence clock,
`MenuBackstop` in the lease, `enemy_sync 3`'s host state / outcome columns and its menu keep line). New scenario
`two-games-enemy-menu` (covers `enemy-mirror enemy-hits enemy-pause presence`).

| run | scenario | result |
|---|---|---|
| `20261219-120805-two-games-enemy-menu` | two-games-enemy-menu | FAIL (scenario): `@guest enemy_look -9` needs an outcome set or carried on her game ("no outcome set or carried here yet"); now `-1` (the MULE his body faces). Nothing of the keep had run. |
| `20261219-121125-two-games-enemy-menu` | same | FAIL (scenario): the `menu keep (round 17)` state line is written by the same `enemy_sync 3` action as the mirror lines, so a `waitnew` after the mirror check saw nothing new; now a `waitlog`. Up to there as in the PASS below (his menu keep from her live pose place 25 m away, her mirror frozen with outcome faint and lease age 33 ms 10 s into his menu). |
| `20261219-121410-two-games-enemy-menu` | same | PASS (103 steps, 131 s; saves unchanged, 0 game-server writes). K: the host's test hits faint 02029 (`OUTCOME id=02029 none -> faint`), her mirror lies (`host state 0x25 outcome faint`). H, his menu: his map (his Sam awake: live poses) then the cargo menu; `[real] teardown (Sam asleep ...)` of her body 1.0 s after, the same millisecond `menu keep (host): our cargo menu: SEN1 / SEP1 go on from her live pose place (25 m away, up to 600 s)`; SEN1 went on (16.8/s) through the menu; her table 10 s in: all 10 mirrors frozen, lease age 17 ms, 02029 still `outcome faint`, no host state with kHidden (0x40): his MULEs do not hide during his menu (design's [U]); SEP1 stopped from his map on (0.0/s, pose age 17.9 s: the apply slot kept the last lying frame); `menu keep (host) over after 16.7 s: her body is back here` 0.2 s after his map closed. G, her menu: her map leaves her Sam awake (no keep); the cargo menu: `menu keep (guest): her cargo menu: 10 mirrors kept frozen (down 1), none given back alive (up to 600 s)` 47 ms after `our activity: cargo menu`; the host `menu keep (host): her map: her camps stay hers` (n=0 members); `menu keep (guest) over after 10.0 s: her game runs again`; 4 s later 02029 still frozen, lease age 0 ms, `outcome faint`. No `released while ... on the host`, no `every mirror released (no local Sam)`, no `lease released ...: silence` in her log at all (only the setup's `taken` lines at the resurrect), tail held 0 and backstop kept 0 (SEN1 never stopped, so neither was needed). |
| `20261219-121803-two-games-enemy-pause` | two-games-enemy-pause (regression: CampHostTick's place, `ci.paused` = `CampKeep()`) | every behaviour step ok (B: `pause keep on` with n=10 and the host's `menu keep (host): her map: her camps stay hers` (n=10); C: `pause keep over after 19.6 s: her game runs again (n=10 members hers)`; D: the forced back, her TEST ALERT raised 10); FAIL by its `@guest nolog byte check FAILED` only: the stale `[mtheft] guest: the baggage can-move check 0x142CD2390 byte check FAILED` in every guest log since r15 (as 20261219-113334-two-games-enemy-camp), not this round's. |

Not run: a real MULE postbox, delivery terminal, locker or vehicle cargo UI (TerminalOperation; the START map's cargo menu,
BaggageSelect, stands in: the keep keys on Sam asleep + the menu activity, terminal included, unit-tested); a v1.0.12 partner on
either side (the backstop for a v1.0.12 host, and a v1.0.12 guest under a new host: unit-tested / code-read); the post-keep tail
and the backstop never fired (the new host kept SEN1 going); the cap (600 s), a load or cutscene during a menu, the first-frames
grace (her keep started 47 ms after the cargo code, with the code already set); her owned camp during her menu (n=0 in the menu
run; the pause regression covers `CampKeep()` with n=10 through her map); a long menu with her walking during his (she stood
still). All runs are in tools/testenv/protected-runs.txt.

## r17: review fixes (2026-12-19, devdash `r17`, the fixer; the launcher's Local test files with no ini lines; final DLL 74b99c11)

The round's review: the menu keep's cap by the run's kind (`MenuRunCapMs`: a terminal / cargo menu / unnamed screen up to 600 s,
the pause menu / map `enemy_pause_keep_s`), an unnamed screen (`ScreenSleep`: our Sam asleep in the world, no menu state named,
none of the not-a-screen states) counts as a menu, the host's place held up to 20 s after a menu while her live poses arrive
(`InHostMenuTail` / `MenuSideKeeps`), the host's keep log says SEN1 goes on (SEP1 only while his world runs); the
realize-while-asleep retry bounded (`OnValidateFailed(reason, sam_up, local_row)`: 8 asleep, 2 up) and Sam's skeleton not 77
joints a refusal again (`kValidateSamNot77`); the actor index dedupes after every pass and the MULE table keeps a registered MULE
one missed pass while the manager lists it (`perfrules::IndexMissKeeps`, `enemy_tgt 0`'s `a missed pass kept n`). Unit tests in
`st_enemy_rules_tests`, `st_body_chain_rules_tests`, `st_perf_rules_tests`; ctest 125/125. Every run below used DLL
`74b99c1180ecb405174cbe2c1dca61f3e8435949750a7c257abcb72d3ab93848`, `-SeedSaves complete-100 -GuestSeed profile-only`.

| run | scenario | result |
|---|---|---|
| `20261219-124742-two-games-enemy-menu` | two-games-enemy-menu | PASS (81 steps, 178 s). His cargo menu: `menu keep (host): our cargo menu: SEN1 goes on from her live pose place (24 m away, up to 600 s; SEP1 only while this game's world runs)`, over after 17.0 s `her body is back here`; her map: `her camps stay hers (n=0 ...; up to 120 s ...)` (the pause cap); her cargo menu: `menu keep (guest): her cargo menu: 10 mirrors kept frozen (down 1) ... (up to 600 s)`, over after 10.0 s `her game runs again`; tail held 0, backstop 0. |
| `20261219-125025-two-games-body-terminal` | two-games-body-terminal | PASS (53 steps, 108 s). `'fragile_suit' realized while this game's Sam is asleep (no skeleton to map it to): not refused; tried again when he is up (1 in a row, at most 8)`; `real refused 0` on both games; no session refusal, no `falling back to 'holo'`, no `partner silent for 10 s`. |
| `20261219-125235-perf-two-games` | perf-two-games | PASS (54 steps, 346 s). Host alone, steady minute: tick mean 0.97 ms, max 6.5 ms, over 4 ms 6, over 8 ms 0; actidx mean 56 us, max 185 us. Host linked, steady minute: mean 1.92 ms, max 10.1 ms, over 4 ms 345, over 8 ms 2 (esync max 5.6 ms, gear mean 814 us, max 4.3 ms); actidx mean 183 us, max 541 us, a 497 ms pass. Guest steady minute: mean 1.87 ms, over 8 ms 0. |
| `20261219-125845-perf-host-alone` | perf-host-alone | PASS (26 steps, 178 s). `our gear read every 1 s`; two minutes: mean 0.50 / 0.51 ms, max 6.5 / 5.0 ms, over 4 ms 1 / 2, over 8 ms 0 / 0; actidx mean 60 / 59 us. |
| `20261219-130156-two-games-enemy-camp` | two-games-enemy-camp (regression: the camp keep, `CampKeep()`, the per-run caps) | every behaviour step ok (208 steps); FAIL by its last `@guest nolog byte check FAILED` only (the stale `[mtheft]` 0x142CD2390 check, as 20261219-113334). |
| `20261219-130538-two-games-enemy-target-defaults` | two-games-enemy-target-defaults (regression: Register's one-pass grace) | PASS (125 steps, 167 s); `registered 16 (a missed pass kept 13)`. |

Not run: a real postbox / MULE post / locker / vehicle cargo screen; the unnamed-screen rule, the 20 s host tail, the pause-menu
cap and the retry bound never fired in a run (unit-tested); the tester's PC. All runs are in tools/testenv/protected-runs.txt.

## r16: her held cargo across a load (devdash `r16`, builder B1; `cargo_hold_keep`, `follow_tp_beside`; the launcher's Local test files with no ini lines)

Both keys at their default 1 (no ini lines; `[config] cargo_hold_keep=1 follow_tp_beside=1` in her log). Code: the keep
(`lostrules::KeepPlan` / `KeepMatch` / `KeepNext`, `guestkit::TakeToSam` on AddBaggageToPlayerByGameActorId, her CARRY held
until the keep is done), the side teleport (`scenerules::SideOfHost` / `SideAngleDeg`), the kit's remove loops skipping held
slots (`kitrules::HeldSlot`), the new debug op `world_cargo 16` (coop-session.md "Lost cargo: her pick-up holds his piece", r16;
"Story follow"). `two-games-lost-take`: leg E reworked (her Retry: her held NormalSmall taken back, the hold kept, 0 shown
again, his pad pick-up refused), F's counts one higher (the NormalSmall still held), new leg E3 (a story follow while she
carries six held pieces; the teleport at his side, 60 to 120 degrees from his facing); covers `world-cargo story-follow
guest-kit`.

| run | scenario | result |
|---|---|---|
| `20261217-105210-two-games-lost-take` | two-games-lost-take | FAIL kept as evidence: D, A, C, B, E2, E and F all passed (E: `keep: ... re-taken (her twin slot #330, cargo id 0x200000000098EDAC, the same lost-cargo id, 0.0 m from her PICK place, at 2 m)`, host `1 hold(s) kept ..., 0 shown again`, `Game Over: after the teleport: 1.5 m from the host's newest pose, 90 degrees`); E3's waitlog wanted the host's plain `story changed (...)` line but E's reload had armed a world-progress follow already (`story changed while a world-progress follow was armed`): scenario regex fixed |
| `20261217-105734-two-games-lost-take` | two-games-lost-take | PASS (255 steps, 288 s): E as above (her twin re-taken 5.4 s after the load, the host's hold kept); E3: the story follow's load, `6 held piece(s) to take back`, 5 re-taken (1 by the same lost-cargo id at 79 m, 4 by the same NameCode 0.1 to 1.1 m from her pick-up place at 63 to 65 m) and 1 given (NameCode 0x32EFD662: no twin of it in her new world), `6 of 6 held piece(s) back on her Sam (5 re-taken, 1 given) ... after 8.5 s`; the host `her copy is her slot #1370 now (was #1289): the hold follows it`, `6 hold(s) kept ..., 0 shown again`; `story follow: teleport to the host (debug action #32: Teleport, at his side, his newest pose 31 ms old ...) from 63 m`, `after the teleport: 1.4 m from the host's newest pose, 93 degrees`; saves unchanged, 0 game-server writes |

Not run in a game: a twin in the cargo menu's ground column (the wait), a refused side place (the partner-body fallback), a
riding host's side place, the 'released' delete of a restored copy, the 45 s cap with a failure (the native info line), the
delivery of a given (fresh) copy, the guest kit removing surplus pieces while a held piece is in a kit slot (unit-tested:
`kitrules::HeldSlot`). Why the metals piece's twin 0x32EFD662 was missing in her new world is not known (the host's can-move
detour refused his pick-up of it all through F, so it lay in his world at the save). The run is in
tools/testenv/protected-runs.txt.

## r16: lost cargo delivered by his game (devdash `r16`, builder B3; `delivery_lost=3`; the launcher's Local test files with no ini lines)

The Discord report "Sam doesn't receive the delivery notification or any likes" (docs/coop-session.md "Deliveries (r16, B3)";
RE in docs/world-sync.md, 0x1433AF510). `delivery_lost` at its new default 3 on both games (`[config] ... delivery_lost=3`).
Code: delivery_rules.hpp ("delivery_lost=3": `LostPieceCheck`, `LostQueue`, `LostOrderStep`, `LostGateOf`, `LostWatchOf`,
`LostEndOf`, the lines; `AwardedLikes`' plausibility bound), cargo_drop_rules.hpp (`GoneDo::job`), lost_take_rules.hpp
(`Hold::job`, `Step::delivered`), world_cargo.cpp (the GONE's job, the pinned hold, `LtSuspendRefusal`, `LostJobEnd`, the keep's
order make and given-copy line), delivery.cpp (the lost job). `two-games-delivery-lost` reworked (covers `delivery world-cargo`):
D her pick-up held his piece; new R her Retry (B1's keep re-took her twin with its lost-cargo order 0x200000000098EDAC, the
host's hold kept); L her terminal path (`delivery 5 -1`) delivers in her sandbox, his game delivers his held piece.

| run | scenario | result |
|---|---|---|
| `20261217-134834-two-games-delivery-lost` | two-games-delivery-lost | FAIL (scenario): D, R and L's code all passed (his order 0x200000000098EDAC made by 0x1433AF510 on his held piece, flags 0x480000, running at once, point 208; builder mode 1 took it, 0x480080; the hold ended with no show, 'released'; the leave; the order gone from his registry 1.5 s later; 60 Likes from the counter, the pop, the native line, her receipt 60); the event-list waitnew matched a line of the same millisecond as the previous step. |
| `20261217-135144-two-games-delivery-lost` | two-games-delivery-lost | PASS kept as evidence (92 steps): as above, but the completion's Likes were read from the result record: 6124726100831 (a dynamic lost order's record is another layout); the counter grew by 60. Fixed: a lost job's Likes come from the counter's growth, and a record count past 100000 is never used when the counter was read. |
| `20261217-135619-two-games-delivery-lost` | two-games-delivery-lost | PASS (93 steps, 111 s; saves unchanged, 0 game-server writes): D her pick-up held his piece; R her Retry: `1 of 1 held piece(s) back on her Sam (1 re-taken, 0 given)`, order key +0xB0 0x200000000098EDAC already (her `LostOrderMake` not needed), his hold kept; L her sandbox delivery, her GONE, `lost job queued`, his order made by the game's own handler, delivered through builder mode 1 (the can-move refusals 0 -> 0 around it), Settle "NOT queued (the game refused it)" for the dynamic order, the hold ended (nothing shown, 'released'), the leave, `60 like(s) (from the counter's growth ...)`, the pop, "<host> delivered lost cargo for <host>: 60 Likes", her receipt "... counted 60 Likes for your delivery"; `world_cargo 8`: 0 pieces of that NameCode left in his world. |

Not run in a game: every fallback (a refused piece, the order not made or not running within 5 s, the builder or the
evaluation refusing, the 120 s timeout: his piece shown again where it lay, one native line), online lost cargo (refused at her
terminal), the pin while his own terminal holds the lists (`ListsBusy`), a resent GONE, a full queue, her `LostOrderMake` after
a keep (the re-taken twin had its order), the "Put it down for <host> to deliver" line for a given copy, the real pad-driven
terminal (`delivery 5` calls the same builder and evaluation). These are unit-tested (`st_delivery_rules_tests`,
`st_cargo_drop_rules_tests`, `st_lost_take_rules_tests`). The runs are in tools/testenv/protected-runs.txt.

## r16: menu drops (devdash `r16`, builder B2; `cargo_menu_ground`; the launcher's Local test files with no ini lines)

The user's report "if the guest drops cargo from the menu it doesnt let the host pick it up ... if it does fix it both!"
(docs/coop-session.md "Menu drops"; RE in docs/world-sync.md "The cargo menu's ground carrier"). `cargo_menu_ground` at its
default 1 on both games (`[config] cargo_menu_ground=1`). Code: cargo_rules.hpp (`MenuGround`, `Lying`, `MenuWaitStep`),
world_cargo_rules.hpp (`WhereIn::menu_ground`), lost_take_rules.hpp (`Hold::menu_wait_ms`), world_cargo.cpp (the reads, the
move wait, her DROP's wait, `MenuLyingAt`, the order-key line, `world_cargo 13` / `14` / `15`), store_guard.cpp
(`MenuTakeToPack`). New scenario `two-games-cargo-menudrop` (complete-100, covers `world-cargo`): the menu is not driven; op 13
is the game's own detach and ground-overflow add, 14 the menu-open adoption, 15 the release, 15 1 the game's own close path.

| run | scenario | result |
|---|---|---|
| `20261217-112925-two-games-cargo-menudrop` | two-games-cargo-menudrop | FAIL (scenario): P's probe passed (her metals in her menu's column: +0x21 2, +0x80 0xC, +0x84 0x36000, slot +0 0xC / +1 0, placed 1.1 m in front of her Sam on the ground, entity index -1, DROP sent and made); a second waitnew on a line logged in the same millisecond. |
| `20261217-113237-` / `-113653-two-games-cargo-menudrop` | two-games-cargo-menudrop | FAIL (scenario): P passed (the release: +0x21 1, +0x80 0, no holder, moved 0.00 m, entity index -1 at once); G's `world_cargo 8` counted 46 ladders in storages ("in a holder") and its list was cut before the lying one. |
| `20261217-114152-two-games-cargo-menudrop` | two-games-cargo-menudrop | FAIL kept as evidence: P, G (TAKE deleted her ladder while it was still in her menu's column; the game's own close path then ran: +0x11B8 0x00 -> 0x42 -> 0x04), D and O1 (his menu adopted the metals made for her drop: no TAKE; the piece kept its entity 123 in the column, index -1 right after the release) passed; L: the stand-in add left her held lost NormalSmall loose (op 13 now logs the add's return and accepts a loose result for it). |
| `20261217-114734-two-games-cargo-menudrop` | two-games-cargo-menudrop | FAIL (scenario): every leg passed (L: the NormalSmall stayed in the column this time; his piece's order key 0x200000000098EDAC after his pick-up); the last status waitnew matched a line of the same millisecond. |
| `20261217-115250-two-games-cargo-menudrop` | two-games-cargo-menudrop | FAIL kept as evidence: H5's hold ended with "shown again" 15 ms after `world_cargo 15 1`: the close freed his held piece with no entity, which read as "elsewhere". Fixed: a piece seen in the column within 3 s still lies on the ground while it has no entity (`MenuLyingAt`). |
| `20261217-120004-two-games-cargo-menudrop` | two-games-cargo-menudrop | PASS (197 steps, 247 s; saves unchanged, 0 game-server writes): P her metals menu drop (DROP with her amount, made) and the release; G her ladder 190 m from him: DROP, made, his pad pick-up 10 s later, TAKE deleted hers inside her menu's column, the game's close path; D two ladders in the column read as 2 lying, released together; O1 his menu adopted the piece made for her drop: no TAKE, no unmake; L her held lost NormalSmall through her menu: his held piece moved there and shown (0.00 m), his pad pick-up, TAKE, his piece's order key `0x200000000098EDAC` at his pick-up and 3 s later (R2-A: his own lost-cargo order); H his Maser Gun menu drop copied in her world (cargo_spawn) while in his column, her pick-up held his; H5 his menu adopted his held Maser Gun: the menu's take refused (reason 3), the hold kept through the game's close path (1 piece still listed by `world_cargo 7`); O2 her menu adopted her copy of his NormalMiddle: no PICK. |

Not run in a game: the real pad-driven cargo menu (the ops call the game's own carrier functions), the menu's own drop-all
and a drop from a case or an equipment slot (leg D is two single put-downs about 125 ms apart), the menu's adoption radius, a
vehicle unload through the menu, his terminal delivery of the lost piece she handed him (R2-A rests on his piece's order key
after his pick-up only). A mod move that waits for the release and her DROP that waits for his menu ran in the r16 fixer's
H6 (below). Why the stand-in add left the NormalSmall loose once (run 114152) and not later is not known. The runs are in
tools/testenv/protected-runs.txt.

## r16: the fixer's review runs (2026-12-17, devdash `r16`; the launcher's Local test files with no ini lines; final DLL 3862a995)

The round's review fixes (docs/open-work.md top section, "r16 fixer"): a 'released' named by the host's sid
(`lostrules::ReleasedNames`), the keep only for a host whose CAPS3 say kCap3CargoCarry, late takes / gives watched 60 s past
the keep's cap (`KeepLateNext`), the twin scan's useful candidates only (`KeepCandWanted`), a refused twin tied to its cargo id
and dropped when it leaves its slot, no baggage call during her cutscene (`KeepCutShift`), the menu's carrier check
(`cargorules::MenuGroundCarrier`), no move of a piece still in the menu's carrier (the game's release after 60 s closed:
`MenuWaitStep` `release`), her DROP kept by his game while it waits (`DropPend`), `LostOrderMake` only with the delivery
feature on, the lost-order handler checked right before its call and off for the session after a fault, a lost job's Like
count bounded (`LostLikesShown`), the area follow's and the arrival snap's landing at his side (`FollowSideTransform`,
`ArrivalPlace`). One final run of each round-16 scenario on the final build, plus the area follow; all four on one DLL
(`winhttp.dll` 3862a995ab4e26fd), saves unchanged, 0 game-server writes, restored ok.

| run | scenario | result |
|---|---|---|
| `20261217-143218-two-games-cargo-menudrop` | two-games-cargo-menudrop | PASS (214 steps, 300 s): every B2 leg again; P's slot read `its carrier the menu's ground carrier`; new leg H6: her menu put-down of her Maser Gun copy while his held piece sat in his (closed) menu's column: `his piece's move for her DROP waits until the game releases it`, 61 s later `the game's release of that carrier (0x142C4FFE0) called (try 1 of 3)`, the piece left the column 0.5 s later, `his held piece #1289 (sid 27) moved there and shown`, her DROP answered; no "shown again", no "not the cargo menu's ground carrier". |
| `20261217-143835-two-games-lost-take` | two-games-lost-take | PASS (255 steps, 274 s): E her Retry `1 of 1 held piece(s) back on her Sam (1 re-taken, 0 given) ... after 5.5 s`, Game Over teleport 1.5 m / 90 degrees; E3 the story follow `6 of 6 ... (6 re-taken, 0 given) ... after 8.7 s` (this time the metals 0x32EFD662's twin was found 1.4 m from her pick-up place), the host `6 hold(s) kept ..., 0 shown again`, the teleport 1.4 m / 92 degrees. No late landing, no "no keep" line. |
| `20261217-144314-two-games-delivery-lost` | two-games-delivery-lost | PASS (93 steps, 98 s): D, R (her Retry re-took her twin), L his game delivered his held piece: `60 like(s) (from the counter's growth ...)`, "<host> delivered lost cargo for <host>: 60 Likes", her receipt. |
| `20261217-144557-two-games-region-follow` | two-games-region-follow | PASS (47 steps, 100 s): both area follows with `section follow: the landing goes 1.5 m to the host's right at (...), his pose 6 / 31 ms old (follow_tp_beside)`, then `in area 100 / 200 with the host`. |

Not run in a game (unit tests and code reading only): a 'released' after his reload naming her pre-load slot, a v1.0.10 host
(no keep), a take or give landing late (adopted or deleted), more than 128 pieces of a held NameCode in her world, a reused
refused slot, the keep waiting through a cutscene, her DROP kept by his game past her outbox's 180 s (H6's wait was 61 s), the
menu open more than 10 min, a type-12 carrier other than the menu's (none was seen), `LostOrderMake` with delivery off, a
fault in 0x1433AF510, a Like count past 2000, the arrival snap after a far landing (`ArrivalPlace`), the area follow with held
cargo. The runs are in tools/testenv/protected-runs.txt.

## r15: guest backpack (devdash `r15`, builder B4; `guest_state_backpack` default 1, the launcher's Local test files)

The guest's pack customization kept with her saved state on the host's PC and put back after every load of his save
(coop-session.md "The guest's saved state", her pack). Code: guest_state.cpp (the byte checks, the apply, the snapshot, the
unlock filter, `guest_state 3`), guest_state_rules.hpp (`bp::`: read, build, filter, the `bpack` / `bopt` lines;
`st_guest_state_rules_tests`), CAPS3 `kCap3GuestPack` 0x100000 (scene_rules.hpp), guest_kit.cpp (her pass waits for the apply,
10 s at most), automation.hpp (`action guest_state` takes a 4th number). New scenarios: `solo-pack-probe` (complete-100, solo),
`two-games-guest-pack` (complete-100) and `two-games-guest-pack-earlier` (story-pack).

| run | scenario | result |
|---|---|---|
| `20261214-123506-solo-pack-probe` | solo-pack-probe | FAIL kept as evidence: the 100 % pack (30 cells, 5 options) read as "the cells of one option differ": the AmmoLoaderMini's anchor cell holds its own payload (0x48 = 72 in entries 1 and 4); state bits 0xD8 at rest (bit 8 set). Fixed: two payloads per option, compared without the pad bytes; bit 8 is not a gate. |
| `20261214-123944-solo-pack-probe` | solo-pack-probe | FAIL kept as evidence: `guest_state 3 7` hung the game thread: the colour list was read one level too high (the menu reaches it as `[[[0x147C00128]+0x388]+0x388]`) and a fact read faulted inside the fact database's shared lock. Fixed; every fact pointer is read-checked before the call. |
| `20261214-124328-solo-pack-probe` | solo-pack-probe | FAIL kept as evidence: legs A-C passed (colour 24 -> 4, figure B -> C, both seen); D found no free cell (the pack is full): a 1x1 patch now trades places with another one-cell option. |
| `20261214-124504-solo-pack-probe` | solo-pack-probe | PASS (58 steps): A the dump (30 cells, 5 options, colour 24, figure B, cover worn level 1, state bits 0x58, id counter 46, no editor cached), the unlock table (all on her pack unlocked, colour 24 offered, 408 catalogue items); B colour 4 and C figure C applied within 0.2 s (bit 1 cleared) and seen; D Patch23 / Patch52 traded cells 10 / 11 with a fresh id 46 (counter 46 -> 47), 0 pieces moved; E the FourGrenadePouch removed: 3 grenades left her Sam (no locker near: deleted by the game's recompute, a sandbox); F manualsave0 loaded: the save's block back (hash 8c760a5e...), the editor's cache none. Saves unchanged, 0 game-server writes. |
| `20261214-124655-two-games-guest-pack` | two-games-guest-pack | REFUSED (no game started): `action guest_state 3 5 9 3` has 4 numbers; the parser now allows 4 for guest_state. |
| `20261214-125020-two-games-guest-pack` | two-games-guest-pack | FAIL kept as evidence: A, B and her layout put back after the cold rejoin passed; the step wanted `after the restore ... (ok)`, but her kit was already hers (`her kit is already hers (nothing to add or remove)`): the step takes either now. |
| `20261214-125353-two-games-guest-pack` | two-games-guest-pack | FAIL: the same step (the scenario edit had not been written; a CRLF mismatch in the edit script). |
| `20261214-125720-two-games-guest-pack` | two-games-guest-pack | PASS (81 steps), the launcher's files, no ini line (`guest_state_backpack=1` logged on both): A no layout of hers: the host's save's pack stays; B `guest_state 3 5 9 3` put on through the real apply (`ids 46..50 (counter 46 -> 51); bit 4 set`, ok after 1.5 s), the host stored it (`bpack 9.000 3 1 1 179.9253` and 5 `bopt` lines in his file); C her cold rejoin: `the host sent her stored state ... backpack layout yes`, her layout put on (try 1) over `this world gave: colour 24, figure 2`, ok, her kit `already hers` with Hematic Grenade x1 as before; D the story follow: put on again in world #2, ok. Screenshots: her pack green (colour 9) with figure C on her screen; on the host's screen her pack is mostly hidden behind his Sam (not confirmed: a gap). Saves unchanged, 0 game-server writes. |
| `20261214-130042-two-games-guest-pack-earlier` | two-games-guest-pack-earlier | FAIL kept as evidence: the story 14 pack is full, so `guest_state 3 6`'s late patch was not added: it now takes a 1x1 patch's place. |
| `20261214-130236-two-games-guest-pack-earlier` | two-games-guest-pack-earlier | FAIL kept as evidence: the filter worked (on story point 11 every piece of hers, figure H, cover level 1 and colour 24 logged "not unlocked in this world (its fact is false)"), but what was left equalled Episode 1's own empty pack, so nothing was committed (`her pack is already as hers here`); the step wanted a put-on line and takes either now. |
| `20261214-130543-two-games-guest-pack-earlier` | two-games-guest-pack-earlier | PASS (64 steps): A on story point 14 `guest_state 3 6` (figure H, Patch55 in place of the patch at cell 10) put on and stored; C she joins story point 11: FourGrenadePouch, AmmoLoaderMini, Patch55, Patch52, BatteryChargerLv3, figure H, cover level 1 and colour 24 each logged "not unlocked in this world"; nothing committed (Episode 1's pack: 0 options, colour 13); her PUTs from the earlier world keep the stored layout (`backpack layout 5 option(s), colour 24, figure 8`); D story point 14 again: her full layout put on (try 1), ok. Saves unchanged, 0 game-server writes. |

Not run in a game: a change made by a person in the private room's menu (every run drives the same commit from the debug
action; the snapshot taken on the menu's close or every 2 s never fired: no run changed the pack outside the debug action),
an earlier world that unlocks part of her layout (story point 11 unlocked none of it), guest_kit's wait (in every run the apply was done before her
pass was due: the cargo strip settles later), a second guest (masked CAPS3, unit-tested), the rain cover's level 2 item, a world
whose colour list is not loaded. All passing runs: saves unchanged, 0 game-server writes; they are in
tools/testenv/protected-runs.txt.

## r15: cargo ledger (devdash `r15`, builder B2; the launcher's Local test files with no ini lines)

The tester's report "player 2 drops things but player one cant pick it up" (docs/coop-session.md "Cargo she drops, picks up or
loses"). Keys: `cargo_drop`, `cargo_story_lock`, `guest_pack_clean`, `cargo_gone_delete`, all default 1 on these runs
(`cargo_gone_delete` is default 0 since the r15 review: "r15: the fixer's review runs" sets it in the scenario for leg F).

| Run | Result | What it shows |
|---|---|---|
| `20261214-142835-two-games-cargo-drop` (complete-100) | PASS, 161 steps | G: her first load with no stored pack deletes her copy of his pack (4 materials; 18 kit pieces kept). A: her ladder put down 190 m from him: DROP, made in his world (CreateBaggage), he picks it up with the pad, TAKE deletes hers. C: a metals piece: made with her amount (200, read back; his made piece had the same default, so a different amount is not proven). E: world_cargo 11 marks a ladder drop as thrown: made. B: her pick-up of the NormalSmall: PICK, his piece HELD; put down 40 m on: DROP, his held piece moved there and shown. D: he picks up the NormalMiddle first; her copy (hidden by the follow) picked up: PICK from the follow's release, his_first, her copy deleted, "<host> picked that up first" posted. F: her held NormalSmall worn to 1 % and deleted (dev stand-in for destruction): GONE destroyed, his held piece deleted. Statuses: PICK rx 3 (2 held, 1 his first), DROP rx 6 (1 moved, 3 made, 2 put again: two of her pieces slid more than 2 m and were sent re-settled), GONE rx 1 deleted; guest 10 sent, 10 answered, 0 waiting. 0 game-server writes, host saves unchanged. |
| `20261214-143346-two-games-cargo-story-lock` (story-pack) | PASS, 44 steps | H: living cargo given to her Sam (dev_cargo 8 3) and put down: DROP refused (story); her pad pick-up refused by the can-move detour (1448 refusals: the game asks every frame), one native line "Only <host> can carry this cargo". |
| `20261214-143541-two-games-cargo-give` | PASS | rerun with cargo_drop on; A3 now expects her Normal M case made. |
| `20261214-143752-two-games-handover` | PASS | rerun. |
| `20261214-143955-two-games-guest-kit` | PASS | rerun with guest_pack_clean on. |
| `20261214-144150-two-games-lost-take` | PASS, 217 steps | rerun: every hold now comes from her PICK, every hold's drop from her DROP. |

Failed runs kept as evidence (tools/testenv/protected-runs.txt): `20261214-135954`, `-140419`, `-141110`, `-142438`
(cargo-drop: scenario timing, the follow's hidden copy gave no PICK, a deleted slot tracked again) and `20261214-143147`
(story lock refused a fresh piece the game added to her Sam; now only pieces lying by her Sam with an entity). Not run:
the story lock's per-piece 120 s line limit (changed after `-143346`; the first line is unchanged); a real throw, a vehicle
unload, a carrier take-off; the ledger full / outbox overflow (unit tests only).

## r15: guest delivery (devdash `r15`, builder B3; the launcher's Local test files with no ini lines for the shipped keys)

The tester's report "player 2 cant deliver the cargo" (docs/coop-session.md "Deliveries (r15, B3)"). Keys: `delivery_group`
(default 1) and `delivery_lost` (default 2) on these runs.

| Run | Result | What it shows |
|---|---|---|
| `20261214-153254-two-games-delivery-group` (story-pack, story 13) | PASS, 137 steps | A/B: he puts two of Order 5's six rare metals down, she takes both over (two proxies, each tagged as his order 60's cargo in her sandbox); her first one posts "Taylor's order: deliver it at Distribution Center West of Capital Knot City". R2: a third one on his ground: her terminal path (delivery 2) sends ONE group of 2; his game refuses "cargo elsewhere", she keeps both, "Taylor's order needs all its cargo delivered together". R1: she takes the third; his Sam carries 3 away from point 105: refused "carries the rest", her line. S: he is teleported to point 105: one group of 3; his game runs one request (3 held + 3 of his Sam's joined and selected), takes all 6, order 60 COMPLETED (592 Likes), answered completed, her 3 proxies removed, no rare metal in either world, the mission system's lists empty. 0 game-server writes, host saves unchanged. |
| `20261214-153928-two-games-delivery-lost` (complete-100) | PASS, 58 steps | D: her pick-up of the NormalSmall by Mountain Knot City: his piece HELD for her, her copy gains the lost-cargo order 0x200000000098EDAC (point 208). L: delivery 5 -1: the builder's mode 0 makes no entry, mode 1 does (selected); her evaluation takes it in her sandbox, the detour notes it, her GONE says "delivered in her sandbox", his held piece DELETED (DeleteBaggage), GONE rx 1 (0 shown, 1 deleted). |
| `20261214-154542-two-games-delivery` (story-pack) | PASS, 158 steps | the one-proxy path (DLV1) with `delivery_group=0` on both (an older partner's path) after F13's mem::Rd conversion: her proxy's delivery completes his order 60, the resend is answered from his ledger, save and reload, state 4 in both. |

Failed runs kept as evidence (tools/testenv/protected-runs.txt): `20261214-152448` (refused: no `role host`), `-152517` (the
dev op gave the builder one proxy), `-152746` and `-153026` (scenario timing; the refusals were right), `-153639` (mode 0
makes no lost-cargo entry), `-154149` and `-154348` (stale regexes). Not run: the real terminal menu (pad-driven), the online
lost-cargo refusal and the guest-lock deselect (unit tests only), a job timeout, a late completion after she gave up,
`two-games-delivery-likes` (now pinned to `delivery_group=0`; its last run predates r15).

## r15: the fixer's review runs (2026-12-14, devdash `r15`; the launcher's Local test files; final DLL 197c583292423418)

The r15 review's fixes (docs/open-work.md "r15 cargo ledger", coop-session.md "Cargo she drops, picks up or loses" r15 review
fixes): her PICK / DROP sequence from one counter per game process and the host's sequence check per process (the id's nonce),
a recorded "held" repeated only while the hold exists, held ledger entries freed with their hold, a full ledger never deleting
her copy when he has nothing, her PICK during a make, the gives' make records cleared, holds kept across a link drop and his
reload, the nearest 256 ground pieces, the CARRY memo, the story lock's co-op gate, PackApply only on a block that reads as a
layout, GONE destroyed needing the slot gone, a made piece's amount capped, `cargo_gone_delete` default 0, the gender-neutral
"<host> isn't in the world right now". One run each, every key at its default except `cargo_gone_delete=1` in
two-games-cargo-drop (leg F).

| run | scenario | result |
|---|---|---|
| `20261214-170218-two-games-lost-take` | two-games-lost-take | PASS, superseded: built before the per-process sequence (the batch was stopped after it). |
| `20261214-170919-two-games-lost-take` | two-games-lost-take | PASS (217 steps, DLL 0dc2173e): her PICKs carry seq 1, 2, 4, 5, 6 across tracks; holds, the drop move, the epoch re-check, her reload. |
| `20261214-171320-two-games-cargo-drop` | two-games-cargo-drop | FAIL kept as evidence: leg D, her census dropped her slot from the table entry before her PICK arrived and his piece was already on his Sam, so the PICK was answered "hers only" (a B2 race). Fixed: the PICK binds the table's piece of that NameCode within 1.5 m of where hers lay. |
| `20261214-171601-two-games-delivery-lost` | two-games-delivery-lost | PASS (58 steps, DLL 0dc2173e). |
| `20261214-171728-two-games-guest-pack` | two-games-guest-pack | PASS (81 steps, DLL 0dc2173e): her layout put on after the cold rejoin and the story follow (the block read as a layout both times). guest_state.cpp did not change after it. |
| `20261214-172023-two-games-cargo-story-lock` | two-games-cargo-story-lock | PASS (44 steps, final DLL): with the co-op gate the story lock still refuses her DROP and her pick-up of living cargo. |
| `20261214-172133-two-games-delivery-group` | two-games-delivery-group | PASS (137 steps, final DLL). |
| `20261214-172409-two-games-cargo-drop` | two-games-cargo-drop | FAIL kept as evidence (final DLL): every leg's code worked (leg F's PICK held his moved piece at (-1261.54, 292.66, 359.73)); the scenario's `waitlog` matched leg B's pick-up line, so the PICK came before the next `waitnew` (scenario race; both steps now match leg F's own lines). |
| `20261214-172657-two-games-lost-take` | two-games-lost-take | PASS (217 steps, final DLL). |
| `20261214-173054-two-games-delivery-lost` | two-games-delivery-lost | PASS (58 steps, final DLL): his held piece deleted on her sandbox delivery. |
| `20261214-173253-two-games-cargo-drop` | two-games-cargo-drop | PASS (161 steps, final DLL): G pack clean, A far drop made and taken, C material (his 200, hers 200, set), E thrown, B held and moved, D his first, F GONE destroyed deleted (`cargo_gone_delete=1`). |

Not run in a game: holds across a link drop and across his reload, her PICK while the piece for her DROP is still being made,
the ledger full, the table-place PICK binding (the final leg D's PICK came while her census still listed her slot), the nearest
256 with more than 256 pieces near her, the CARRY memo's saving in a late-game save. All passing runs: saves unchanged, 0
game-server writes; they are in tools/testenv/protected-runs.txt.

## v1.5.0: the rope and what the game moves a player by (devdash `v15-k-rope`; the launcher's Local test files plus `fun_tether`)

Hidden scenarios for docs/coop-session.md "The rope and the mover", 75 ms late with 20 ms of jitter and 2 % lost. Each ends with `nolog` of a rescue
teleport (`put beside the partner`), of `[tether] off:` and of any fault counter above 0. Two-game runs with `-GuestSeed profile-only`.

| run | scenario | result |
|---|---|---|
| `20261223-035102-two-games-tether-states` | two-games-tether-states (complete-100) | PASS (133 steps, 297 s). He on a ladder up and down, she walks away; she hangs on him, he takes a climbing rope: she is let down, health 1000; he stays on it for 35 s and is no faller; a zipline by him, she follows; he drives off, she stands. Each time tied again by itself. |
| `20261223-050258-two-games-tether-down` | two-games-tether-down (complete-100) | PASS (108 steps, 236 s). Knocked down tied and hanging; he in the river, held against the current; both put into it; she dies, comes back, tied again. |
| `20261223-044815-two-games-tether-scenes` | two-games-tether-scenes (story-pack) | PASS (85 steps, 173 s). Row 19 while she hangs, row 40 on the ground, his delivery terminal opened (X held) and left. |
| `20261223-045744-two-games-tether-room` | two-games-tether-room (complete-100) | PASS (42 steps, 160 s). She goes into the private room tied; he is free. Not the way out. |
| `20261223-043037-two-games-tether-burst` | two-games-tether-burst (complete-100) | PASS (119 steps, 156 s). Bursts T a tow, Y a yank, H and I over the edge, U hauled up: 16, 14, 18 and 20 pictures on each screen. |
| `20261223-045126-two-games-tether-hang` | two-games-tether-hang | PASS (86 steps), unchanged. |
| `20261223-045421-two-games-tether-150` | two-games-tether-150 | PASS (87 steps), unchanged: a teleport is told from a yank at 150 ms too. |

By hand (`Start-TestSession`): `20261223-023853` both on one zipline at the same time, `20261223-032234` he hangs when row 19 begins (21 m down
behind the scene, health 1000, tied again), `20261223-015557` the old build's false hang on a climbing rope, `20261223-025010` the partner's
teleport taken for a yank, `20261223-031924` the made-up edge in the river, `20261223-042556` the rope drawn out to the edge and back.

* Pad: X grabs and lets go of a ladder and a climbing rope and gets on a zipline (A rides, B gets off); a delivery terminal wants X **held** (2.5 s).
  The first press after a load may only wake the pad.
* Twice a run ended before its first step: the second game had not loaded the mod after the harness's 10 s (`NOT CONFIRMED -- no automation\saves-redirect.txt`)
  (03:35, as two Unreal editors started on the same PC, and 05:00, cause not known). The harness put everything back, saves unchanged; the same scenario passed when run again.

## v1.5.0: one screen in a shared cutscene (split screen; devdash `split-cut`; the launcher's Local test files plus the split_ keys)

Hidden scenarios for docs/sandbox-and-local-test.md "One screen in cutscenes". A hidden run has no launcher, so player 1's game makes the
control block itself (`split_control`, hidden runs only). Panes 960x540 side by side, picture 1280x720, the hidden desktop's monitor 2560x1440.

| run | scenario | result |
|---|---|---|
| `20261222-185931-two-games-split-cutscene` | two-games-split-cutscene | PASS (103 steps, 144 s). A, row 19 chained into row 48, ended by itself: player 1's window 960x540 -> 2560x1440 0.27 s after his cutscene began, once for the whole 23 s, back at 0,0 960x540 with his control; player 2's gain 0.80 -> 0.00, her volume set to 40% meanwhile, 0.40 afterwards; her window never left 960,0 960x540. B, row 40 with her far away: one screen 1.5 s before her own copy began (her word: on the way, held, loading, black), and out with the host's skip for both. No `ResizeBuffers`, no "kept at", player 1's settings.cfg not written; she ran at 60 fps behind it. |
| `20261222-191242-two-games-split-cutscene-quit` | two-games-split-cutscene-quit | PASS (41 steps, 71 s): player 1's game is quit 3.7 s into the shared cutscene; player 2's game, covered and silent until then, says `off (player 1's game is gone or does not answer)`, is at 960,0 960x540 and at gain 0.80 again by itself. |
| `20261222-192254-two-games-split` | two-games-split | PASS (65 steps, 74 s, the same build): the gate without a cutscene is as before. |

The screenshots are the games' own pictures (1280x720), not the desktop: the window sizes are proven by `GetWindowRect` / `GetClientRect` in the log
and by `scaling stretch` (GetDesc1), not by a photo of the monitor. Not proven by any hidden run: the order of the two windows on a real
desktop and beside the launcher's black window, clicks and the keyboard's window, how Windows treats a covered game, what one hears, two
monitors, movies, a game that hangs (its report grows old: unit-tested).
