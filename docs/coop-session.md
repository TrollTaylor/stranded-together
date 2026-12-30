# The host-held save session (M1)

"The host holds the save, the guest never has the save." The host's game plays on the host's own saves; the guest's
game runs on a private folder, waits on its own title screen, whose menu then reads only "Waiting for <host> to start
the game" and Quit Game, until the host picks Continue, Load or New Game on its title, then loads the copy of the host's save that the link brings. Design:
milestone M1, decisions D1-1..D1-9 at their defaults (the host plays on its real saves; a backup of them before each
session, 5 kept; a New Game guest starts her own New Game with the host's (GitHub issue #3, "New Game together" below) and
loads the host's first save, or, without it, waits for that save; the guest follows the host to the title; a 60 s
link-loss timeout; guest settings kept in the co-op folder only; late join = the host's newest save plus a one-time
"Teleport to host"; guest online features unchanged and unverified; guest slots wiped at the next session start).

Switch: session.ini `host_save=1`. Join always writes it (round 33: **the guest never has a save**); Host and the
Local test write it with launcher Debug > **Host holds the save** (default on; off = the old mode for the host, each
player on their own save, which the existing scenarios and the v0.14 vehicle copies still use). The mod reads a guest
file without `host_save` as `host_save=1` (a host's default stays off). Everything below is off without it.

**Round 33, the rule: the guest never has a save.** The guest's game plays only on the host's save. `coop-guest`
(`stranded_together\sandbox\coop-guest`) is a dummy folder: the copies of the host's save the mod writes there
(`manualsave5` / `6`, `incoming\`) and every other slot are wiped at each session start; only the guest's own profile,
settings, key bindings and graphics (`settings.cfg`) are kept there. Every Join runs on it, the mod refuses any guest
without the save redirect (section 3), and the guest's game refuses its own manual and auto saves (section 3.1), so
nothing the guest's game does can reach a real save.

**Status (2026-11-19, after the hidden runs):** launcher, DllMain rule, transfer protocol, link channel 4 (stage 1) and the
game side (stage 2) are in, and every M1 scenario passes hidden (section 9): the waiting screen, the gate (New Game and
Continue refused at the title), the host's title Continue, in-world Load, Retry (detection only, see 9), New Game
(first save stood in for, see 9), quit to title (the guest follows), a 20 s and a 75 s link loss, late join with the
teleport offer, the version refusal and the DllMain refusal. The hidden runs found and fixed four bugs (section 9).

**2026-11-20, the guest's title in the game's own menu:** the play test of v0.18.0 never showed the waiting screen (the
launcher's Local test wrote no `host_save`). The guest's title now shows the session in the game's own title menu
(section 5 "The guest's title screen"): proven hidden, also on the launcher's own Local test files (section 9).

**2026-11-20 (later), native only:** the play test of v0.19.0 still saw the full-screen ImGui panel for the whole wait
(it covered the boot logos, 1.3-19.9 s, and the title page only came after them). Now the guest never shows that panel
while the game's own title menu works: it skips the four boot logos by the splash page's own skip-all branch (the title
page is up ~6 s after the start instead of ~20 s), then shows "Waiting for <host> to start the game" and Quit Game on
the game's own title; its load of the host's save starts 3 s after that page is up instead of 25 s after the first
tick. The panel is only the fallback when the native title fails its byte checks, or at run time (no input block) while
the title page is up without the label for 2 s or no title page came 45 s after the start.

**2026-12-09, GitHub issue #35 (the guest's title from its first frame):** on v1.0.6 the guest's title page was up ~6-7 s
after her start, but the coop tick's first update (until then the only caller of `title_wait::Set`) came only when the
mod's other installs were done (~12-14 s on the launcher's Local test files): for those ~6 s her title was the game's own
menu (CONTINUE, NEW GAME, LOAD GAME, OPTIONS, ...), and its handlers passed presses through. With `guest_title_early=1`
(the default) `coop::Install` wants the waiting title ("Connecting to the host...") at once, so the title page's first
update already carries the label and hides the items (section 5 "The guest's title screen"; runs
`20261209-223100` / `20261209-223524-two-games-guest-title-early`, pass).

## 1. For players

* **Host:** play as in single player. Co-op progress is saved into your own save by the game. The launcher backs up
  your saves before each co-op session (`stranded_together\backups`, newest 5); Tools > Save backups puts one back
  ("Undo a session" below). Your screen says "Partner joining:
  sending your save", "Your partner joins at your first save" (New Game) and "<partner> is in your world".
* **Guest:** your game never opens your own saves. Its title screen is the game's own, but the menu has only two
  lines: **Waiting for <host> to start the game** and **Quit Game**. The first line follows the session: "Connecting to
  <host>...", "Waiting while <host> loads the game", "Waiting for <host>'s first save" (a New Game), "Receiving
  <host>'s save: 45%", "Loading <host>'s save...", "Reconnecting to <host>...", "Game versions differ: update both
  games" (the two builds are in the log). Selecting it does nothing; Quit Game closes the game as always. When the host
  picks New Game it reads "<host> started a New Game: select to join" and the game's own "start a new game?" dialog opens
  by itself (GitHub issue #3, "New Game together" in section 5).
  Continue, Load Game, Options, Update Overview and Open Source Licenses are hidden while you wait. The boot logos are
  skipped (a black screen with the game's spinner for a moment, then the title). Only when the game's menu cannot be
  used (another game build) a full-screen panel with the same information and **Leave** stands in from the start (only
  pad A, Enter and Space reach the game behind it, for notices).
* **The guest's progress is not kept:** the guest plays a disposable copy of the host's world (orders, deliveries,
  grade, likes, equipment, materials, structures, story flags: gone at the host's next load and at the session's end;
  round 42 G62: her own kit on Sam - weapons, equipment, throwables, tools, supplies - is put back after each load of his
  save within a session, "Her own kit across loads"; GitHub issue #29: her own cosmetics - glasses and cap colours, the
  glasses, cap or hat she wears, her suit colour - come back after each load too, "Her own cosmetics across loads";
  round 42 G63: what she pays at a structure - chiral crystals, materials - is taken once from the host's stock, so it does not refill, "The host pays for what she spends").
  The guest spawns as a copy of the host's Sam at save time. Settings and controls changed during co-op stay in the
  co-op folder for the next co-op session. The guest's real saves are never touched. The guest has no save of its own
  (round 33): its game does not save (the pause menu's Save is greyed out as in a flashback, its autosaves are dropped
  by the game), and only the host's saves count.
* **Events:** the host loads another save (title or pause menu): the guest loads it too. Retry after a Game Over: the
  guest loads the host's newest autosave of the current world, or the save that world was loaded from when none was
  written yet (it stands in for the retry point and can differ slightly), is teleported to him once he is back in the
  world, and his next save follows at once (a "repatriation", round 38 G34: "The host's death and Retry" below). The host
  dies with no checkpoint: his game brings him back at his last save's place with no load; the guest gets a one-time
  regroup offer. The host quits to
  the title: the guest goes back to its title and waits (if the game's QuitGame cannot get it there, it stays in the
  world with "<host> is at the title screen"). A lost link: "Connection to <host> lost. Reconnecting..." in the world;
  after 60 s the guest goes back to the waiting screen and loads the host's newest save when the link is back. Joining
  while the host already plays: the host's newest save, then **Teleport to host** is offered once (F9 menu header).
* **Versions:** both games must be the same game version (build string, save version and flags). Otherwise both
  screens say "Game versions differ: <host> vs <guest>. Update both games." and nothing is loaded or written.
* **The guest never writes to the game server** (round 36, M1; docs/world-sync.md "Round 36 (M1)"): the online gate goes
  in for every host-save guest (world sync on or off) and fails every OTGC write her game builds locally, through the
  game's own no-response path. Likes, create-road, structure uploads and the materials upload are dropped before they are
  built. `link-status.json`: `"online_gate"`, `"server_writes_blocked"`.
* **Achievements and Steam stats on the guest** (M1 G03, `steam_stats.cpp`): ds.exe sets them through ISteamUserStats012
  on whatever account it runs as, so the guest's game playing the host's story would unlock the host's progress on her
  account. The guard hooks steamclient's SetAchievement / SetStat / IndicateAchievementProgress / StoreStats on a
  host-save guest and logs each (`[stats] SetAchievement <name> (...)`). `guest_stats=1` (default, until decided) passes
  them to her account; `guest_stats=0` blocks them (Steam can still unlock an achievement tied to a stat threshold when
  stats pass). Hidden runs always block.

### Undo a session (round 49, M15 G133 = M2 G23)

The host plays on his real saves, so a co-op session he does not want to keep can be undone:

1. Quit DEATH STRANDING (the launcher refuses a restore while the game runs, a session is on or the Local test runs).
2. Launcher > **Tools > Save backups**: the backups the Host button made (`stranded_together\backups`, the newest 5),
   newest first, each with its time, "Before co-op" or "Before a restore (undo)", the number of save slots and the
   size. Pick the one from before the session, press **Restore...**, then **Yes, restore**.
3. Your saves are back as they were then. Your saves from just before the restore are kept as a new backup ("Before a
   restore (undo)"), so restoring that one undoes the restore.
4. Start the game normally. If Steam asks about a cloud conflict, keep the files on this PC (Local); choosing the cloud
   copy would bring the session's saves back (they are also in the undo backup).

What a restore does (`core::RestoreHostBackup`, launcher_core_tests `HostSaveRestore`): your account's folder
`%LOCALAPPDATA%\KojimaProductions\DeathStrandingDC\<account>\` becomes exactly the backup's copy of it (every slot,
`profile\`, the settings files; slots the session made are gone, slots it changed are back), with Steam's own
`steam_autocloud.vdf` kept as Steam left it. Nothing else is touched: other accounts' folders, `DeathStranding\`, and
Steam's folders (`remotecache.vdf` is never read or written). Order: refused with nothing changed for a name that is not
one of our backups (`backup.json`), a backup of another Steam account ("log in to that account"), a link (junction,
symbolic link) in the backup or in your save folder, or no Steam account; then the current folder is backed up first
(`backup.json` `"reason":"restore"`, `"from":"<restored backup>"`; the restored backup is never pruned by it, the next
oldest goes instead); then the backup is copied next to your folder (`<account>.st-restore`), your folder renamed aside
(`<account>.st-old`), the copy renamed in (if that fails your folder is put back), every file compared with the backup
(SHA-256), the old folder deleted. A restore stopped between the two renames (the PC went off) is repaired by the next
one (the `.st-old` folder goes back first). `launcher.log`: `save_restore ok=1 from=<stamp> undo=<stamp> slots=N files=N
autocloud=kept|none verified=1` (time stamps only: no account, path or file name).

## 2. Launcher (native/launcher/core) - stage 1

* **Host** (`RealModel::host`, `PrepareHostSave`): `host_save=1`, no sandbox. With Debug > **Back up my saves before
  co-op** (default on): `core::BackupHostSaves` copies the host's account folder (read only) to
  `stranded_together\backups\<yyyyMMdd-HHmmss>\DeathStrandingDC\<account>\` (`.partial` until complete, `backup.json`
  inside with a `seq`, the newest 5 by `seq` kept: never by the local-time name, never the backup just made).
  `NonSlotManifest(SaveTreeManifest(real))` before and after the game: `launcher.log` `host_save=checked nonslot_changed=N`.
* **Guest** (`RealModel::join`, `PrepareCoopGuest`; round 33: every Join, the Debug option does not apply):
  `core::SeedSessionGuest` prepares `stranded_together\sandbox\coop-guest\saves` (slots and `incoming\` wiped each
  session, another account's folder deleted, the guest's own `profile\` and settings copied on first use and again
  whenever her real ones changed (round 18 B3a, `coop-guest\profile-source.txt`: DS DC takes its language from
  `profile.dat`, so a copy made once kept her co-op game in the language of her first Join),
  `<game>\settings.cfg` copied to `coop-guest\settings.cfg` once when missing (read only; the game folder is never
  written), the redirect probe last), then `host_save=1`, `sandbox_saves=coop-guest`, `sandbox_foreign_saves=1`,
  `appdir_settings=1` (the graphics from that copy); the real tree hashed before and compared after the game.
  `launcher.log` adds `settings_cfg=copied|kept` and (round 18) `profile=copied|refreshed|refreshed-no-record|kept|failed|none`
  to the guest's seed line. Trade-off: a setting changed only inside co-op (her text size, a difficulty taken from an NGT
  invite) is replaced by her real profile's after a solo session (settings_match then shows a difficulty difference with
  its usual info line). A refresh that cannot be made never refuses the Join: a failure before the swap keeps the old
  copy; a failed put-back leaves it in `profile-old.tmp` (never deleted then; the next Join copies her real files again); a
  loose file failing after the swap logs `failed ... partly refreshed` (the new `profile\`, the old loose files; the record is
  deleted, so the next Join tries again).
  Refused before anything is deleted when the folder, a folder above it or anything below `saves\` is a link (a
  junction from `DeathStrandingDC\<account>` to the real account folder would otherwise wipe the real slots; unit test
  with real junctions).
* **The writer's rule** (`core::MakeSessionIniText`): a guest with `host_save=1` needs `sandbox_saves=coop-guest` (or
  `local-guest`, below) and `sandbox_foreign_saves=1` in the same file; `host_save` for echo / solo is refused. A guest
  without `host_save` gets `host_save=0` written (the local test's old mode; the mod reads a guest file without the key
  as `host_save=1`).
* **The local two-player test** (Debug > Test saves; v0.19, `core::MakeLocalTestInis`): with the option on (default)
  both games carry `host_save=1`, so the local test plays this session exactly as Host / Join do. The host game plays
  its `local-host` sandbox copy of the test save (never the real saves, so no backup and no non-slot check); the guest
  game runs on `local-guest`, prepared like `coop-guest` before every start (`SeedSessionGuest(..., local-guest)`: its
  slots and `incoming\` wiped, your profile copied when missing). v0.18.0 wrote no `host_save` in the local test: the
  user's play test had no waiting screen, no shared vehicles (the v0.14 see-through copies stood in), no riding and no
  hits, and nothing on screen said so. Every launcher path now: Host `host_save` = the option (backup only on the real
  saves); Join = always `host_save=1` on coop-guest (round 33); the local test = the option (on local-host /
  local-guest); Host with "Also for Host, Join, Solo test" = the option (on the test copy without a backup);
  `--write-session host|local-test` = the option, `--write-session join` = always (as Join). A host with the option
  off and a partner who joins: the guest waits for a save that never comes (the Host page says so).

### When the features are off

The session and everything on it (the waiting screen, the save transfer, the shared vehicles, riding together, vehicle
hits) need `host_save=1`. A game that has them off says so instead of quietly playing the old mode:

* the mod logs `[coop] host_save=0 (host|guest): the host-held save session is OFF, and with it ...`;
* with `host_save=0` for a host or a guest, the text `Co-op features OFF: host_save=0 (the launcher's Debug > Host holds
  the save is off): no waiting screen, no shared vehicles, no riding together, no vehicle hits (the partner's vehicles
  are the old copies)`: round 40, **log and F9 menu only** (no banner, no info-log line: nothing the player acts on):
  `[coop] notice shown: co-op features OFF: ...` at the title, while loading and for the first minute of each stay in the
  world, `[coop] notice hidden (the menu header keeps it)` after (`coop::NoticeTick`), and the F9 menu header's `OFF: ...`;
  the overlay is installed for it even with `debug_menu=0` and `name_tags=0` (the menu and the developer banner box);
* a session that is on but has a feature off (a byte check, `vehicle_sync`, `ride_together=0`,
  `partner_vehicle_damage=0`) logs it and keeps it in the F9 menu header (`SetVehicleNotice`: the developer banner box
  only); the few a player acts on post one info-log line ("Notices as info-log lines", round 40);
* every case: `link-status.json` `"features_off"` (`player_sync.cpp FeaturesOff`), which the launcher shows on the
  Play page, the In game page and the local test card;
* round 32 D, `story_warn=1` (default) with `host_save=0` and `cutscene_sync=1`: each game sends its story on SCN1
  (STORYTAG, kind 6, cap 0x10; on a change and every 5 s) and compares the partner's (fresh within 15 s) with its own.
  When they differ: one info-log line `Your story differs from <name>'s (episode E vs E', N vs N' missions done)` per
  change (round 40, the `story` channel; was a one-minute banner), the menu header's status `OFF: ...; your stories differ` while they do, and the log
  `[story] differs from <name> (theirs: episode E, main M, sub S done, done crc 0x..; ours: ...)` once per pair,
  `[story] same as <name>'s again (episode E, M + S done)`, `[story] story tag sent to the partner (...)` once per link.
  Cosmetic only: no hold, no input block, no pause or skip mirror, no load.

**Keys that are off by default** (M2 G21, round 49 M15 G134): [friend-test.md](friend-test.md) "Proposed defaults for
off-by-default keys" has one row per off-by-default, probe-only or test-only session.ini key (default, what it does, a
proposed ship on / keep off / remove) and the keys that are on but still need your choice (the stealth levers,
guest_stats). A proposal only: no default changed.

## 3. The mod's DllMain rule (native/mod/sandbox.hpp, automation.cpp) - stage 1

`role=guest` and no save redirect requested, whatever `host_save` says (round 33: the guest never has a save; before,
only with `host_save=1`): `sandbox::Decide` answers `Mode::refuse_host_save`; ds.exe ends in DllMain with exit code
`0x53540006` and `<mod>\sandbox-refused.txt` (`role=guest with host_save=N but no save redirect
(sandbox_saves=coop-guest): the guest never has a save and never runs a co-op session on its own saves`; the text
always names `host_save`, which the launcher and the supervisor look for). A ds.exe started by the hidden-test
supervisor gets this same refusal (the supervisor's own "no automation=1" refusal no longer comes first for it), which
`guest-refuse-unredirected` checks. `automation::Init` checks again later (`[sandbox] saves=NOT redirected although
this is a guest (role=guest host_save=N): ending ds.exe before it can touch your saves`), and `coop::Install` last (a
guest without the redirect ends there with the same exit code: `[coop] host_save=0|1 guest WITHOUT the save redirect:
ending ds.exe before it can touch your saves`; the session is never just switched off). A guest with `host_save=0` on
a redirect (the local test's old mode on `local-guest`, a hidden run's automation redirect) runs as before.
`host_save` absent on a guest = `host_save=1` (`sandbox::EffectiveHostSave` in `LoadConfig`, logged `[config]
host_save absent on a guest: host_save=1 (the guest never has a save; it plays on the host's save)`); every reader of
`cfg.host_save` sees the effective value; a host's default is unchanged (off). Every reader of
session.ini (DllMain's `EarlyInit`, `automation::Init`, `LoadConfig`) strips a UTF-8 BOM from the first line
(`automation::detail::StripBom`), so a file saved "UTF-8 with BOM" with `role=guest` first reads the same everywhere.

### 3.1 The guest never has a save: its game's own saves are refused (round 33, save_guard.cpp)

On a host-held save guest (`role=guest`, `host_save=1`) with `guest_save_refuse=1` (the default;
`sandbox::GuestSaveRefused`), `saveguard::InstallGuestRefuse` (dllmain, after the ride's save guard, independent of
it) detours the game's save reasons query `0x1433FEA20` and ORs its bit `0x40` into every answer: the game's own
"no save here" reason (the flashbacks' NoSaveArea). The game's own paths then refuse, unchanged:

* the save processor `0x14341C350` drops a pending auto (type 4) or manual (type 1) request (its mask for those types,
  `0x1B1FBFFC` at `0x14341C76C`, holds `0x40`; the game's own `FUN_143402D50` clears the request): no capture, no
  write, no stuck save icon;
* the menus' save availability queries (mask `0x1B3FBFFC`) grey the pause menu's Save out, as in a flashback;
* the post `0x143411590` does not test `0x40`: a scripted autosave is still posted, then dropped by the processor.

Not refused: quick saves (type 2; the processor's type-2 mask `0x7058000` has no `0x40`, and no other bit of it is proven
safe to raise yet), both the post-load quick save and one the player asks for: it lands in the guest's dummy folder
(`sandbox\coop-guest\saves`, never its real saves) and can be the newest save there until the host's next save is loaded
over it (a Game Over's "continue" may then load it); `[save] guest: the game's quick save is not refused (type 2: the no-save
bit does not cover it); it lands in this guest's dummy save folder only` (once per 60 s; not for the post-load one). Not
touched: the kind-5 requests (mask `0x13058010`), the session's loads of the host's save, and the mod's own file writes of the host's
checkpoint (`manualsave5` / `6` in `coop-guest`: file writes, not game saves). The reasons are only ever ORed, never
cleared. A host, a solo game and a `host_save=0` guest: nothing is installed. The mod's emergency stop lets every save
through again. `guest_save_refuse=0`: the guest's game saves into its dummy folder as before (the save guard's hidden
guest scenarios `two-games-ride-save-*` set it, since they need the guest's own autosaves).

Byte checks (the refusal is off on a mismatch, one line): the query's prologue at `0x1433FEA20`, the processor's call to
it at `0x14341C480` (`E8 9B 25 FE FF 80 BF C0 00 00 00 09`) and the processor's refusal masks at `0x14341C73F`. Logs:

* `[save] guest save refusal ON: the game's reasons query 0x1433FEA20 hooked (3 byte checks ok): the game refuses its
  own manual and auto saves on this guest by its no-save rule (bit 0x40, as in the flashbacks); the host holds the save`
* `[save] guest: the game's save refused: the host holds the save (type N)` (N = 1 manual, 4 auto; once per type per
  60 s; only when the processor drops a request the game would otherwise have run)
* `[save] guest save refusal OFF: this game build differs (<site> byte check failed at 0x...): the game's own saves on
  this guest go to its dummy folder` / `[save] guest save refusal OFF: the hook failed (<MinHook status>): the game's
  own saves on this guest go to its dummy folder`
* `[save] guest save refusal off: guest_save_refuse=0 (the game's own saves on this guest go to its dummy folder)`
* `[config] guest_save_refuse=1 (the game's own saves on this guest are refused: the host holds the save)` /
  `[config] guest_save_refuse=0 (the game saves into the dummy folder)`

Tests: unit tests for `sandbox::EffectiveHostSave`, `GuestSaveRefused` and `Decide` (st_testenv_tests). The in-game
refusal has no hidden scenario yet.

## 4. STX1, the save transfer (native/mod/save_xfer.*) - stage 1

Reliable ordered link channel 4. Every message: `u8 0x53 | u8 1 | u8 kind | u8 flags 0 | u32 xfer_id`, then:

| Kind | Direction | Body | Bytes |
|---|---|---|---|
| 1 STATE | host->guest (and guest->host, see below) | u8 phase (0 title, 1 loading, 2 world, 3 quitting), u32 load_counter, u8[32] current_save_sha, u32 offer_xfer_id, char[24] game_build, u32 savegame_version, u32 save_flags, u8 new_game_pending | 8+74 |
| 2 GSTATE | guest->host | u8 phase (0 waiting, 1 receiving, 2 loading, 3 world, 4 refused), u32 loaded_load_counter, u8[32] loaded_sha, u32 have_bytes, u16 refuse_reason (the RESULT codes, and 7 story_mismatch: GSTATE only, round 32 D) | 8+43 |
| 3 OFFER | host->guest | u32 load_counter, u8 slot_type, i8 slot_index, char[24] slot_name, u32 size, u8[32] sha256, u8 approx, u8 reason (0 title-continue, 1 title-load, 2 new-game-first-save, 3 in-world-load, 4 retry, 5 late-join, 6 story-follow), game_build, savegame_version, save_flags | 8+100 |
| 4 WANT | guest->host | u32 next_offset, u8[32] sha256 | 8+36 |
| 5 CHUNK | host->guest | u32 offset, u16 len (1..984; 1000 before round 48: room for the UDP seal), data | 8+6+len |
| 6 END | host->guest | u32 size, u8[32] sha256 | 8+36 |
| 7 RESULT | guest->host | u8 ok, u16 code (0 ok, 1 sha mismatch, 2 parse, 3 version, 4 disk, 5 load refused, 6 load failed) | 8+3 |
| 8 ABORT | either | u16 code (1 superseded, 2 cancelled, 3 read failed, 4 protocol, 5 session end) | 8+2 |
| 9 STORY | host->guest | u32 load_counter (the offer's), u32 world_counter (the host's world), u8 episode (0..15, 0xFF unknown), u16 main_done, u16 sub_done, u32 done_crc (round 32 D: sent right before a reason 6 OFFER, the same xfer id) | 8+17 |
| 10 NGT | either | xfer_id 0 (a control message); u8 op (1 INVITE host->guest, 2 STAGE either, 3 ABORT host->guest, 4 FIRST_SAVE host->guest, 5 HOST_TITLE host->guest), u32 ng_id (never 0), u8 stage (0 none, 1 title, 2 loading, 3 prompts, 4 held, 5 released, 6 declined, 7 passed; HOST_TITLE: always 1), u8 reason (HOST_TITLE: the title step 0 none, 1 dialog, 2 difficulty, 3 confirm, 4 text size, 5 starting), u32 load_counter, u8 flags (STAGE released: bit 0 together; FIRST_SAVE: bit 0 adoption allowed; INVITE / HOST_TITLE: bit 1 the difficulty is in story_crc), u32 story_crc (FIRST_SAVE: the host's done crc, 0 unknown; INVITE / HOST_TITLE with bit 1: the host's difficulty 0..4) (GitHub issue #3: "New Game together" in section 5; GitHub issue #5: "The guest's New Game pages") | 8+16 |

The design said 8+80 / 8+44 for STATE / GSTATE; its fields add up to 74 / 43, which is what is sent. **Stage 2
addition:** the guest also sends a STATE (phase 0, everything else zero) carrying only its own game version, at once
on each link session and every 5 s: GSTATE has no version field, and the host needs the guest's build to say "Game
versions differ: <host> vs <guest>" and to stop offering.

`Sender` (host) and `Receiver` (guest) are pure state machines (unit-tested, `st_save_xfer_tests`). The Receiver loads
one save at a time: a save that completes while the game still loads the previous one waits (`TakeComplete` refuses
until that load's `LoadDone`), so each RESULT names the transfer the game really loaded. On a new link generation
the guest calls `Receiver::NewSession()`: the running transfer is forgotten (its part's bytes stay, so the same file
resumes), a running load and the loaded save are kept; a restarted host's offers (load counter and xfer id from 1
again) are taken instead of being dropped as older. Host reads go through `ReadSaveFileReadOnly` / `ReadSaveSnapshot`
(GENERIC_READ and full sharing only, asserted; the handle closed right after each read, never held across a wait).
Full sharing does not protect the game's own save: it writes `checkpoint.dattemp` and replaces `checkpoint.dat` with
one `MoveFileExW(..., REPLACE_EXISTING | COPY_ALLOWED | WRITE_THROUGH)` (0x141A01ED0 -> 0x14192AEA0 -> 0x14192B170, no
retry; on failure the temp is deleted and that save is lost), which fails with access denied while any handle to the
target is open. So the reader opens nothing while a `checkpoint.dattemp` is next to the slot (status `busy`, retried),
and the host waits for a slot without one. The window that is left is the few milliseconds of one read. Guest writes go through `WriteGuestSaveFile` / `SandboxPartStore` (only below
`automation::SavesScratchRoot()`, only `incoming\<sha>.part` and `DeathStrandingDC\<account>\manualsave<N>\checkpoint.dat`,
temp file + `MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH)` + read-back SHA).

`ValidateCheckpoint` reads each of the three 8-byte size fields as decimal digits ended by a NUL; the bytes after the NUL
are not checked: the game leaves its buffer's leftovers there in the saves it writes itself (run 20261119-074751: a
fresh autosave began `410\0p\x05\0\0`; the seed saves happen to be zero-padded).

## 5. The game side (native/mod/coop_session.*) - stage 2

`coop::Install` runs on the bootstrap thread right after `LoadConfig`, before the overlay waits for the game's
d3d12, so the guest's title is gated before it can ever be shown. It byte-checks every address (section 6), installs
the hooks (MinHook) and starts one worker thread. `coop::Tick` runs on the game thread from `sync::Tick`.

**Threads.** Hooks and `Tick` (game thread) only record what happened and make the game calls; the worker thread owns
the `Sender` / `Receiver`, all file I/O (the host's read-only snapshot, the guest's part file and slot write) and the
link's channel 4 (`link::PopSave` / `SendSave`, flow control `SaveQueued() < 32`). One SRW lock guards what both see.

**Host detection** (detours, game thread, SEH around the game calls):

* `0x142624A70` title load (app, type, index): Continue arrives as (0xF, -1) -> reason title-continue, else title-load.
  The slot is named before the game's function runs, but the load is offered only when it returns non-zero (0 = the
  game refused it: the host stays at its title, `the title load returned 0: ... nothing is offered`).
* `0x142624C80` converted load (quicksave newest): reason title-load.
* `0x1426393E0` new world (New Game): `new_game_pending`; the worker notes every slot's write time and polls them read
  only (`GetFileAttributesEx`, opens nothing) at 1 Hz; the first new save, once it has not changed for 2 s, is offered
  (reason new-game-first-save).
* `0x14362D750` in-world load request: index >= -1 -> in-world Load (pause menu); index -2 -> Retry (the newest
  autosave, `approx=1`), **except** the game's own follow-up of a load: a request while the session global is 0, or
  within 10 s of a detected load before a new local player has been stable for 5 s (the -2 rule; the smoke run saw the
  follow-up 0.7 s after the title load).
* Each detected load gets the next `load_counter`; the slot is named with the game's slot-cache resolver
  `0x143635630` (string released with `0x14190AD20`).
* The host's phase (STATE): world = the session global `[0x147BE6318]` set and a local player stable for 5 s with no load
  pending; loading = a load pending or a session without a stable player; title = no session and no load pending
  (polled each tick: "back at the title").

**Host read** (worker): the account folder `%USERPROFILE%\AppData\Local\KojimaProductions\DeathStrandingDC\<SteamID & 0xFFFFFFFF>`.
The id is the one the game itself runs as, asked from the game's own steam_api64 on the game thread
(`steam::QuerySelfId`: SteamUser021 GetSteamID; works with transport=udp, where the Steam transport never starts;
`[coop] the game runs as Steam account N`). Until Steam answers: the one account folder there is; with several, nothing
is offered (`nothing is sent rather than another account's save`, log and host banner "Your save could not be sent to
..."): another account's save never leaves the PC. The guest writes into the same account the same way (else the
one folder the launcher seeded). Then: waits until the slot's write time is 2 s old and no `checkpoint.dattemp` is
there; `ReadSaveSnapshot` (two reads
400 ms apart, equal SHA-256, up to 3 tries); the write time must be unchanged after the read; `ValidateCheckpoint`; then
`Sender::Offer`. The link sends up to 16 reliable packets per tick while the host is not in the world
(`link::SetSaveBurst`), 4 in the world.

**Late join / rejoin** (worker, D1-7): when the guest's GSTATE says it waits (or is in an older world) while the host
is in the world and nothing is being sent, the host offers its newest save, reason late-join, at most once per 30 s.
"Newest" is always of the host's CURRENT world (`rules::NewestCandidates`): the host's mod records the slot each
title Continue / Load, in-world Load or New Game first save came from and when; only slots written since that load
count (newest first), and when none was written yet, that slot itself (`nothing written since this world's load: its
own slot, manualsave0`). An older world's newer-looking autosave is never offered for the world the host plays now
(the same for Retry's approx autosave: run `20261119-085501` puts the guest at the host's spot, not 2.2 m away). On a new link session an offer that was never answered (title Continue / Load / late
join) while the host is already in the world is cancelled as stale (the newest save follows); any other running
offer is announced again and the guest resumes it. The link keeps its session (and its generation) when the peer is back
within its reconnect window, so a link that is connected again after being down is handled the same way ("the link is
back (link session #N kept): handled as a new session"); without this, run 20261119-080005 delivered the stale Continue
offer to the late guest (and no teleport offer). "The newest save" (Retry, late join, offer now) tries the three newest
slots in turn when one cannot be read or validated.

**The guest's hard gate** (detours): `0x14327B1A0` (the title menu's start flow), `0x14324F4B0` (the load page's
decision), `0x142624A70` (title load, second layer), `0x142624C80` (converted load), `0x1426393E0` (new world) return
without acting ("[coop] gate: BLOCKED ...") unless the mod's own `allow` flag is set, which is set only around the mod's
own title-load call on the game thread.

**The guest's waiting screen, fallback only** (overlay, `overlay::SetCoopView`): used only when the native title below is
off (its byte checks failed, the direct load calls are unavailable, or the hidden tests' `coop_test_title_off=1` / op
`8 3`); its last line gives the reason ("(The game's own title menu is not used: ...)"). Then a full-screen opaque panel,
from coop::Install on, while the guest's session global is 0 and no title load of ours has been accepted; the game's
input is blocked as for the open menu
(`input::SetWaitBlock`: keyboard hook, window subclass, raw input, cursor, XInput) except pad A, Enter and Space; the
Leave button posts WM_CLOSE from the overlay itself (it works even when the game thread's tick is dead). The menu (F9)
still opens over it.

**The guest's title screen** (`native/mod/title_wait.*`): while the guest waits at its title, the game's own title menu
carries the session's state. Everything is done with the data writes and calls the game's title menu makes itself,
from MinHook post-hooks on its two per-frame updates, on the game's own menu thread (the game thread: the coop tick and
the hooks log the same thread id), after the original:

* `DSUITitleMenuDataSource::Update` (vt[5] `0x143273060`; vtable `0x143E94C98` checked on `this`): the data source is a
  table from key (crc32c of the binding's name) to value, which the view's bindings read. Through the game's own
  find-or-create `0x141B257D0(ds+0x20, ds+0x28, &key, 0)` and string assign `0x14191CBC0`, with its compare-then-write
  pattern (value, valid = 1, `ds+0x60` dirty): bool `0x7339FA72` ("has a save": CONTINUE and LOAD GAME) and bool
  `0x1A8722BC` (the "Load Game (Death Stranding Save Data)" item) := false; string `0x06F2B2AF` (NEW GAME's label,
  `txt_new_game` / `txt_new_game_bg`) := the label (`rules::TitleLabel`, at most 46 characters; the host's name only as
  printable ASCII up to 16 characters, else "the host": the game font may lack the glyphs). The game rewrites these only
  on its own flags (`ds+0x88`, the title state's `+0x81`), and the post-hook writes again in the same call.
* `DSUITitleMenuFunction::Update(this, dt)` (vt[14] `0x143278AB0`; vtable `0x143E94BE8` checked): the items with no
  Visible binding are hidden with the game's `SetVisible 0x141B56850(tag, 0)` (as the game hides its own panels), found
  by element name: `this+0x50` (resource) `+0x70` (lst_title_menu_list's resource, its name checked) `+0x180`
  ChildElements, each item's name at `+0x20`; the tag by `FindTagByResource 0x141B1DE10(menu system, item, 0)` (as Init
  and Update do), kept only when it is a child of the list's tag (`this+0xE0`: `+0x20` count, `+0x28` children).
  Hidden: everything but itm_new_game, itm_exit_game_menu and the three the bools hide (`rules::TitleItemHidden`:
  itm_config_menu, itm_update_info, itm_credit_menu; an item a later build adds too). Every read goes through
  ReadProcessMemory; a layout that does not match leaves the items alone (the label still works).
* `OnNewGame 0x1432799F0`, `OnContinueGame 0x1432778F0` and `OnSelectLoadSlot 0x14327B010` return at once while the
  guest waits (`[title] the label (NEW GAME) pressed on the waiting title: ignored #n`): no "start a new game?" dialog,
  no gate block. The one exception is the host's open New Game together invite (GitHub issue #3): then the menu's update
  opens the dialog itself once per invite, NEW GAME opens it again, and its start passes the gate once (section 5, "New
  Game together"). `OnExitGame 0x143277AD0` is untouched: Quit Game quits (no confirmation; run 20261120-031529: the
  guest's game exited with code 0 about 4 s after A).
* No full-screen panel and no input block on this path at all (BuildView: `waiting` and `block_input` only when the
  native title is not installed): from its first frame the guest sees the game's own screens (`[coop] guest: no
  waiting panel: ...` at install, never `[overlay] co-op waiting screen shown`). Nothing can start a game before the
  title page (the splash page has no start handler; pad A / START during the boot did nothing, run
  20261120-095126), and on the title page the handlers above ignore the label; the gate (above) tests only
  `Guarding()` (role guest, active, not allowed), never the overlay, and stays the hard layer. The game's own notices
  (dialogs the title page opens itself: TMF::Update title phase 3, the save-data checks 5/6/7) can be answered with the
  game's own OK. From the end of the transfer ("Loading <host>'s save...") the label stays through the guest's own
  title load until the world is there (the page fades out under it). The version difference is the label "Game
  versions differ: update both games"; both builds are in the log (`[coop] guest: Game versions differ: host '...' vs
  ours '...'`), no ImGui banner at the title. The in-world banners are unchanged.
* **The boot logos skipped** (guest only, `guest_skip_logos=1`, the default; `0` lets them play): the page before the
  title page is `DSUISplashScreenMenuFunction` (vtable `0x143E94988`, Update vt[14] `0x143278770(this, float dt)`;
  OnPageOn `0x143279AC0` sets `*(u16*)(this+0xA0) = 0x100`: state 0, next 1). Its Update's state 0 holds the game's own
  "skip the whole splash" branch (`0x1432787CC`): `if (platform->vt[0x158/8]()) { SetFocus 0x141B4E7D0(this+0xA8,
  this+0xA8, 0); 0x141B1EB60(*(u64*)0x1457965F8); return; }`, the platform object `*(u64*)0x14577D3F0` whose slot
  answers `xor al,al; ret` on PC, so it is never taken by the game itself. OnFinishDecimaLogo (`0x143277BC0`) ends the
  splash with the same call. A MinHook pre-hook on the splash's Update takes that branch at its very first update
  (vtable checked, state 0 and next state 1, the settings-reset dialog flag `0x145558F78` clear: a pending
  settings dialog keeps the logos and the game's own flow), once per game, SEH-wrapped, on the game's menu thread, and
  returns without the original; anything else calls the original. `[title] boot logos skipped (the splash page's own
  skip-all path)`, then `[title] the first title page is up 0.1 s after the boot logos were skipped` (all runs:
  0.1 s; the skip at ~5.5-6.1 s after the start, the waiting label at ~5.7-6.2 s, before it ~19.9 s). There is no "press
  any button" screen in this game; the logos (SIE 6-9 s, Kojima Productions 10-12 s, 505 Games 14 s, Decima 17-18 s,
  the title at ~19.5 s, run 20261120-084913) cannot be skipped by pad A, B or START (run 20261120-085041). The host's
  logos always play.
* **From the title page's first update** (GitHub issue #35, `guest_title_early=1`, the default; `0`: from the coop tick's
  first BuildView, as in v1.0.6): at the end of `coop::Install` (after every return that turns the session OFF, so an OFF
  session never asks for it), when the native title is installed, `title_wait::Set(true, rules::TitleLabel({}))` = "Connecting
  to the host..." (`[title] early waiting title (guest_title_early=1): wanted from the install on, ...`). The menu hooks are in
  from ~1.7-2.0 s, the title page comes at ~7.5-8.6 s and the tick at ~12.5 s; the tick then takes over with the live label.
  Each title page logs what its first update showed: `[title] a title page's data source, its first update: the waiting
  label in, CONTINUE / LOAD GAME / PS4->PS5 off ("...")` and `[title] title page #N, its first update: the waiting title
  (3 of 3 items hidden by SetVisible; label in the data source: yes)`, or `... its first update: the game's own menu (no
  waiting title wanted)`. Proven in `two-games-guest-title-early` (the launcher's Local test files, the host without a
  quickstart so his logos play and the guest reaches her title ~14 s before his): page #1's first update at 7.5 s was the
  waiting title, her first tick at 12.5 s, the host's title at 22.1 s; pad A before the tick ignored (`ignored #1`);
  screenshot E1-guest-film-03 (9.3 s) shows only "Connecting to the host..." and Quit Game; the transfer, the load and
  her arrival in his world unchanged (runs `20261209-223100` with the key pinned, `20261209-223524` on the default).
* Back to the game's menu (the session stops, the guest is in the world, hidden-test op `8 3`): at the menu's next
  update the bools and the label are written back, `ds+0x88 = 1` (the game asks "has a save" again), the title state's
  `+0x81 = 1` (`*(*(u64*)0x147C00128 + 0x2D0)`: the game rewrites all 8 labels from its localized texts), and the items
  this page hid are made visible (only those still children of its list). A new title page (after QuitGame) is new
  objects: nothing of the old page is touched.
* Never a cached tag by its address alone: the items are hidden only while each tag is still a child of the page's list
  (read fresh from the vtable-checked menu every update), and when the menu had no update for over 1 s at the same
  addresses (a new page may sit in the old one's memory) its items are resolved again (`[title] the title menu had no
  update for N s at the same address: its items are resolved again (k of n kept, still in the list)`); only tags still
  in the list keep their "hidden by us" mark. The data source's entries are looked up by key on every write.
* Not with the hidden-run virtual-pad fallback (it presses CONTINUE on the game's menu) and never on the host: the
  host's title is the game's own.

**When the tick dies** (`coop::EmergencyStop`): the gate, the waiting screen and its input block live on only through
`coop::Tick`. When the per-frame tick faults (dllmain `GuardedEmergencyStop`) or Bootstrap stops before the frame pump
is hooked (game functions not found, MinHook, the pump hook), the session is switched OFF: the gate opens, the worker
idles, the waiting screen and the input block go, the game's own title menu comes back (title_wait), the F9 menu header says "OFF: stopped: <reason>" (round 40: one
info-log line "Co-op save session stopped: <reason>" when the game thread still ticks; a stop from the tick's own fault
posts nothing), one `[coop] host-held save session STOPPED` line.

**The guest's receive and load:** the Receiver writes `incoming\<sha>.part`; at END the SHA-256 and `ValidateCheckpoint`;
the worker writes `manualsave5`, the next one `manualsave6`, alternating (never the slot just loaded, never an autosave);
then the game thread: at the title only once the title menu is up (`rules::GuestTitleLoadReady`): with the native
title, the relabelled title page on screen (`title_wait::Showing`) for 3 s without a break (`rules::NativeTitleReady`,
`kNativeTitleSettleMs`; its first updates keep the page's black cover, and a player pressing CONTINUE that soon is
normal); otherwise, and as the backstop when no title page is ever seen, the time rule `rules::TitleReady` (25 s after
the mod's first tick, ~30 s after the start, past the boot logos, and the session global 0 for 8 s without a break,
past the world's teardown after QuitGame). Until then the save waits (`the title load waits until the title menu has
been up for a while`); then `[coop] guest: the title is ready for the load (the game's own title page is up | the time
rule)`. With no title page 45 s after the first tick one line says so (`[title] no title page 45 s after the start`) and
the panel comes back without the input block (reason "no title page yet"); likewise while the title page is up but the
label is not in it for 2 s (`title_wait::LabelMissing`: a fault in the data-source write, the NEW GAME key not found):
`[title] the game's own title does not show the session: the waiting panel is back (no input block): ...`, hidden again
when the label shows. Then `0x141A00DA0(0)` slot-cache
refresh, `0x1426376E0(&app, 1, K)` exists check, 200 ms later the load: at the title `0x142624A70(&app, 1, K)` through its trampoline with the gate open for that call; in the world
`0x142636990(&app, 1, K)` (the pause menu's Load). Done when a new local player entity has been stable for 5 s
(RESULT ok), after 150 s RESULT load_failed. Fallback when the load calls fail their byte check: in hidden runs only,
a virtual pad A on CONTINUE with the gate open for 20 s (the session's slots were wiped at its start, so CONTINUE is
the save just written). Outside hidden runs the load calls are required for the guest: a failed check there turns the
session off at start-up (`save load call byte check failed`, one info-log line "Co-op save session off: ..."), never a waiting screen that can never load.

**Session events (guest):**

| Event | What the guest does |
|---|---|
| The host's STATE says title for 3 s while the guest is in the world | QuitGame `0x142642B20` (= `0x142635B50([session], 1, 0)`); the session global must reach 0 within 30 s ("back at the title": the waiting screen again); otherwise it stays in the world with "<host> is at the title screen" (D1-4; which one happens is decided by a hidden run) |
| The link is lost while in the world | one info-log line "Connection to <host> lost: reconnecting" (round 40; "Connection to <host> is back" when it is; the 60 s count is in the log and the F9 menu only); after 60 s QuitGame as above (D1-5); when the link is back the host compares and offers again if needed |
| A late-join load completes | "Teleport to host" offered for 90 s, once (menu header button, or `action coop_session 3`): the Teleport to partner action |
| A version difference (STATE / OFFER) | GSTATE refused (reason 3), RESULT version for any offer, nothing stored or written; both screens show the two builds |

**Versions** (game thread, first tick): the build string from `0x141A13610` (a Decima string; its first two words, e.g.
`dsq 179/4027081`), the SaveGame version `0x143635620` (67) and the save flags `0x1436355A0(0)`. `coop_test_build=<text>`
(hidden runs only) fakes the build for the version scenario.

### Story follow (round 32 D)

Both players stay on the host's story. `story_follow=1` (default), host_save=1 only. The mod never writes a save file;
since round 39 (G42) the host's game is asked for its own autosave after an order starts, completes or fails
(`story_follow_quicksave=1`, the default: "Order changes and the host's follow save" below); otherwise the game's own next
save carries the story.

* **The host's trigger** (`HostStoryTick`, game thread): the story probe (`story::ReadNow`, works without the dev tools:
  the episode, the main and sub orders done, `done_crc` = the CRC-32C over every completed mission id; `completed_count`)
  at 1 Hz and at each save's start; since round 39 the trigger's key also folds the orders in progress (an order start or
  fail arms it too: "Order changes and the host's follow save"). A change from the baseline arms the trigger (`[coop] host: story changed (episode E,
  N completed, done crc 0x..): the game's next save is offered to the partner (none is forced)`); further changes
  coalesce (`story changed again (K changes coalesced; ...)`), a return to the baseline disarms (`story back to the
  partner's`). The game's own next manual or auto save that started with the target story and finished ok
  (`saveguard::TakeFinished`) is queued (`story follow: your save manualsave<n>|autosave<n> has the new story`); it is
  offered once the partner is linked, in the world, no transfer runs and 20 s passed since the last story offer
  (`[coop] host: story follow offer (<slot>): load #L, world #W, episode E, N completed`). 180 s armed with no save: `story
  follow: the story changed T s ago and no save of it was written since: your partner follows at your next save (none is
  forced)` and one info-log line for the host `<partner> follows your story at your next save` (round 40; was a 15 s banner). When the partner already has
  that save (same sha256): `load #L: the partner has <slot> already (same sha256): no story follow offer`.
* **The counter split**: a real host load (`CommitHostLoad`, New Game's first save, late join, `coop_session 2`) moves both
  `g_load_counter` and `g_world_counter`; a story-follow offer only `g_load_counter` (the offer counter, STX1's
  load_counter). The host's `WorldReady` (vehicle_share / world_share) reports `g_world_counter`, and the guest's
  loaded counter after a story-follow load is STORY's `world_counter`: the shared vehicles and world items stay. What
  belongs to this game's own rebuilt world (suit_colour.cpp: her pick's base, the alignment's original byte and its
  1.5 s settle) is keyed on `coop::LocalWorldSerial()` instead: the guest's own count of host saves it loaded into the
  world (a story follow too). Its status line says `local world #N`.
* **STORY** (kind 9) goes out right after the sender's Offer() and before its OFFER on the same ordered channel, and again
  before a re-announce: `[coop] host: STORY for offer #L (xfer X): episode E, main M, sub S done, done crc 0x.., world #W`,
  the guest `[coop] guest: the host's story for offer #L (xfer X): ...`.
* **The guest's gate** (`StoryGateOpen`): the received story-follow save waits until the game has been clear for 3 s and
  the banner was up 5 s (`rules::StoryFollowBlock`: no game state, a movie, in-game cutscene or cutscene, GameOver, Faint,
  Annihilation, boss battles, StrideAreaEvent, Result, FastTravel, AreaChanging, Loading, Setup, SystemPause, InGameActing,
  Subspace, KnotSpace, the terminals, PauseMenu, HandcuffDevice (bit 5, the cuff menu), PrivateRoom (bit 3), StayPrivateRoom (bit 39), a load or setup, riding).
  Round 39 G43 added the bits it lacked: DirectIntoPrivateRoom (30), HeartmanRoom (23), Renovation (24), Onsen (25),
  CallingRadio (27), BaggageSelect (4), RelocateBaggage (21), HiggsFight (34); after them `Loading`, `riding`, `driving`
  (her own vehicle), then `combat` / `BT catcher`: the game's own in-danger flags (manager [0x147BF83C0] +0x60F combat, +0x60E
  a BT catcher; what the game itself checks before a save or fast travel), read through its query 0x14339DF50 (byte check:
  the query's bytes and its RIP target; on a mismatch `[coop] byte check FAILED: the in-danger query ...` and the reason is
  off, 0). Limit: the host's enemies on her screen are mirrors her game does not fight, so a fight against them may not set
  her flag.
  At the latest after `story_follow_wait_s` (default 120, 10..900), but never into `rules::StoryCapBlock`: the hard set
  `rules::StoryCapHardBlock` (no game state: nothing is known then, never loaded; a movie, in-game cutscene or cutscene,
  KnotSpace, FastTravel, GameOver, Faint, Annihilation: they end in the game's own load or retry; AreaChanging, Loading,
  Setup, a load or setup), then (G43) BossBattle, AfterBeatBoss, HiggsFight, Result, TerminalOperation(Simple), PauseMenu,
  PrivateRoom, DirectIntoPrivateRoom, StayPrivateRoom, HandcuffDevice, riding and driving. Combat is not in the cap set
  (a fight can last long); the countdown warns her. Past the cap the load is never at once: when nothing of the cap set
  holds it, a 10 s countdown starts (`rules::kStoryCapCountdownMs`; round 40: one info-log line `Syncing story with <host>:
  their save loads in 10 s`, no live seconds: the count is in the log and the F9 menu); a cap-set state during it stops it and it starts again from 10 s once that ends. The
  round 35 S0 load while she is down keeps the hard set only (a boss fight does not hold it). The gate is
  checked again just before the load call (200 ms after it opened, the slot cache refreshed between: StoryFollowBlock,
  StoryCapBlock after a cap, StoryCapHardBlock for the down load); a block then puts the save back at the gate (`[coop]
  guest: story follow: the load of the host's save #L waits again (<reason> came before the load call)`), its banner time
  and cap kept. The game thread takes
  the waiting save only when it is still the one it checked (the worker may replace it meanwhile). Logs: `[coop]
  guest: the host's story moved on: its save #L is loaded once your game is clear for 3 s (never in a cutscene; at the
  latest after N s)`, `story follow waits (<reason>)`, `story follow: clear again after <reason>`, `story follow: loading
  the host's save #L after T s (clear for 3 s|the wait cap and its 10 s countdown; still <reason>|clear)`; past the cap
  `story follow: past the N s wait cap, but a load never cuts into <reason>: it waits until that ends[ (the countdown
  stopped)]` (once per reason) and `story follow: the N s wait cap is over: the host's save #L loads in 10 s (countdown
  banner[; still <reason>])`. At start-up: `[coop] guest: story follow gate: wait cap N s, then a 10 s countdown; never cut
  into a cutscene, a load, a boss fight, the result screen, a terminal, a menu, the private room, a ride or a drive; combat
  reason on (the game's in-danger flags 0x147BF83C0 +0x60E / +0x60F)|OFF (its byte check failed)`. A newer host save replaces a waiting one
  (`the story-follow save #L was still waiting: the host's newer save #L' replaces it`). Banners: `Syncing story with
  <host>: once you are clear (<reason>)`, `Syncing story with <host>...`, `Syncing story with <host>: loading their save`.
* **Her boss state after the host's boss (r24)** (`boss_end_follow`, the guest, default 1; the section of that name below): BossBattle and
  AfterBeatBoss no longer hold the host's save once the fight's order was refused here and he has completed it.
* **After the load**: `[coop] guest: story follow: in the host's world #W again (save #L)`; 2 s later, once the host's
  position is known, `story follow: teleport to the host (debug action #N: Teleport to partner)` (15 s at most: `no
  position of the host within 15 s: no teleport`). r16 (B1, `follow_tp_beside`, the guest, default 1; the Discord report
  "teleported back behind Sam"): the teleport (story follow, the host's Retry, Game Over, a late join, New Game together) goes
  to his NEWEST received pose (under 1 s old) at his side, 1.5 m to his right (`scenerules::SideOfHost`; beside his vehicle
  when he rides), through the debug queue's Teleport to a place: `teleport to the host (debug action #N: Teleport, at his
  side, his newest pose T ms old, 1.5 m to his right, to (x, y, z))`; his partner body, drawn interp_delay_ms late, stood
  behind him while he walked. A refused place: his partner body once (`the place at the host's side was refused (...)`).
  r16 fixer (the round's review): with `follow_tp_beside=1` the section / area follow's on-foot landing at his pose and at his
  last position (`scenerules::FollowSideTransform`; `section follow: the landing goes 1.5 m to the host's right ...`) and the
  arrival snap after a far landing (`ArrivalPlace`: `arrival: placed at the host's side`) also go to his side; before the fix
  they still landed her 1 m behind him (a loading screen, then behind Sam: the report's other path).
  1.5 s later: `after the teleport: d m from the host's newest pose, A degrees from his facing (90: at his side, 180: behind
  him)`. No fresh pose: his partner body as before; the verify against STORY at 1 Hz for 20 s: `story follow verified
  (episode E, main M, sub S done, done crc 0x..); orders in progress here: Order N (main|sub, id I), ...` (round 39: her
  orders, which an order start or fail of the host's changes while done_crc stays), `story follow MISMATCH (host ..., ours ...): the host offers its next
  save` (GSTATE refused, reason 7, for 3 s: the host arms again, twice at most: `the partner's story differs after the
  story-follow load: armed again (K of 2)`), `story follow not verified (the story probe did not read for 20 s)`.
* **The guest lock** (round 39, M5 G41; `story_guest_lock`, default 3 = main and sub; bits 1 main, 2 sub, 0 off; read only
  on a host_save=1 guest; the launcher writes it into every host_save guest's file: Join and the Local test's guest, from
  the debug option "Orders complete only in the host's game", settings key `guest_orders_lock`, default on).
  `native/mod/story_lock.cpp` detours the game's order start `0x1433B80A0` and success `0x1433B82D0` (u8 (DSMissionSystem*,
  u64 id, u8, u8); their callers include the story graph's StartMission / CompleteMission wrappers `0x1433C9C30` /
  `0x1433C9C80` and the terminal's delivery queue at MS+0x81510) and, while the session runs, returns 0 ("not queued") for a
  locked order (`storyrules::LockKindOf`: resource +0x46 kind 0..1 and an Order No.; +0x44 category 0 main, else sub):
  the success of a main (bit 1) or sub (bit 2) order, and the start (the accept) of a main order (bit 1; a sub order's
  accept is never refused: the sub's success is). Her copy of the order stays in progress; her done_crc does not move.
  * Lines: `[story] guest lock on (story_guest_lock=N: main and sub orders|main orders|sub orders): the game's order
    success 0x1433B82D0 of ... and the start 0x1433B80A0 of ... are refused in our game while the host-held session runs;
    the host leads the story`; `[story] guest lock off (story_guest_lock=0): ...` (a host_save guest with the lock off);
    `[story] guest lock OFF: <why>` (a byte check or the hook failed: fail safe, nothing refused).
  * A refusal (once per id per 10 s): `[story] guest lock: the game's completion of main|sub Order N (id I) refused: it
    counts on the host's game (story_guest_lock=N)` / `... the game's start of main Order N (id I) refused: the host leads
    the story ...`. Off the game's thread (story_lock's Tick, from player_sync), what the relay would carry (the relay
    itself is M9 G67): `[story] guest lock: would relay to the host (not built: M9 G67): the delivery of Order N (main|sub,
    id I); the order pieces her Sam carries for it: <count>: <NameCode> (id I) xK ...; her done crc 0x.., C completed`
    (the pieces: order_relay's baggage read, `orders::OwnPiecesOf`); a start: `... nothing to relay ...`. 5 s later:
    `[story] guest lock: 5 s after the refusal of Order N (id I): still in progress here|not in progress here, done crc
    0x.. unchanged|CHANGED (C completed)`.
  * The wide lock (round 39, G47; "After a followed cutscene" below): for `cut_diff_lock_s` after a followed cutscene every
    order's start and success is refused, whatever the bits. A refusal the bits make anyway gains `; the wide lock after a
    followed cutscene too (S s more)`; one by the wide lock alone (a sub start, a standard order, a mission without an Order
    No., or a kind the bits let run): `[story] guest lock (wide, after a followed cutscene): the game's completion|start of
    main|sub|other Order N (id I) refused: every order waits S s more (story_guest_lock=N would let it run)`.
  * At a terminal (gs bits 0 / 1 TerminalOperation / Simple, rising edge, 4 Hz): `[story] guest lock: at a terminal (#n,
    gs 0x..): her deliveries here count on the host's game (<bits> locked)`.
  * Her info-log line (round 40; was an 8 s banner), after a refusal or a terminal: `Deliveries count on <host>'s game; relay comes later` (a delivery),
    `Orders start in <host>'s game: <host> leads the story` (a start), `Your deliveries here count on <host>'s game; relay
    comes later` (a terminal); `[coop] guest: lock banner "<text>" (8 s)` once per refusal / terminal (the log keeps its
    old wording; the info log's own repost rule drops a repeat within 30 s).
  * The terminal UI after a refused success (static RE, round 39): no caller of `0x1433B82D0` tests its return; the
    terminal's delivery evaluation runs before the success and apart from it (its queue at MS+0x81510), so the menu does
    not wait on it. Her delivered cargo is probably consumed by the delivery itself (`0x1433B28E0` marks the baggage):
    not proven. Proven with the lab stand-in (`story_order 2`, the same success call), not with a real terminal walk.
  * Proof: `two-games-guest-lock` (docs/hidden-testing.md), run `20261204-045759-two-games-guest-lock` PASS.
  * A gap of the lock found by the D2 study (static RE, not run): her terminal's acceptance of a main order calls
    `0x142DD38D0` before the start (entity event 0x60 to the terminal construction point's +0x300 with the accepted ids, the
    likely source of terminal order cargo), so that event fires even when the lock then refuses the start. D2's pass-through
    (`story_guest_order_mirror=3`) refuses every terminal caller and so does not widen it.
  * The host's main order START reaches her world before his follow save since GitHub issue #2 extra D2
    (`story_guest_order_mirror`, default 2: "The host's order start mirrored" under "Cutscenes together"): her game's thread
    starts his in-progress main order in her world through the start's trampoline (not refused by this detour); its
    success stays refused here.
* **Off**: `[coop] host: story follow OFF: the story probe's byte check failed|the save watch's byte check failed`; the
  status `action story_follow 0` (`[coop] story follow: host: story follow on; world #W; ...` / `guest: story follow gate
  idle|WAITING for save #L (<reason>); loaded world #W; last verify: ...`). `story_follow 9` (hidden runs, host) fakes a
  story change: a salt in the trigger's key only (STORY carries the real story): `[coop] test: a fake story change (#K):
  ...`, then `story changed (..., TEST: faked)`.

### Order changes and the host's follow save (round 39, M5 G42)

Before round 39 only a completed order (done_crc), the episode and a section edge armed story follow, and the guest followed
at the host's next save of his own (often minutes later). Now:

* **Order edges arm it.** `StoryKeyOf` folds `rules::ProgressKey` (an FNV-1a over the sorted ids of the host's orders in
  progress, `story::ReadNow`'s list: mission state +0x2C == 4) into the key, so a main or sub order START, a FAIL or a
  cancel (the order leaves the list, done_crc unchanged) arms the trigger like a completion; they coalesce with a change
  already armed and share the 20 s gap between offers. The 1 Hz probe names the edge (`rules::DiffOrders`): `[coop] host:
  Order N (main|sub, id I) started|completed|failed or cancelled|completed (and another started)|changed (one started, one
  ended) (K in progress now, episode E, C completed): story follow armed|story follow armed already|coalesced with the armed
  story follow; <what happens next>`; a set back to the partner's: `...: the story is back to the partner's: nothing to
  follow`.
* **An order start alone no longer makes her load** (GitHub issue #37; `follow_skip_order_start`, the host's, default 1; the
  launcher writes none): a probe edge that is only a start (`rules::StorySkipOrderStart`: the trigger armed by this edge alone,
  one change, no section arm, no road edge pending) disarms the trigger and moves its baseline: no follow save, nothing offered.
  Her load of that follow save was the report's black screen and rollback. She keeps playing; the next follow save another edge
  arms brings the order (a completion, a fail or cancel, a section, world progress, a road; NOT a plain save of his, and
  another start alone is skipped too). The D2 mirror starts his main order in her world meanwhile; **a sub or standard order is
  not in her world until then: no native order-list entry, map marker or compass destination for it in her game** (she gets
  the ORD1 `Order undertaken` info line only; order_track_mirror has nothing to drive). Round 12 review fix: his cancel of a
  skipped order (his story back at her real one) arms nothing (`StoryTrigger::have_skip`). Line: `[coop] host: Order N (main,
  id I) started (...): no story follow for an order start alone (follow_skip_order_start=1: the guest keeps playing; her game
  gets it with your next follow save from a completion or a fail; a sub or standard order has no marker or order-list entry
  in her game until then)`. Proof:
  `20261211-195859-two-games-order-once` (his Order 3 start: that line, no `story follow armed`). `two-games-follow-save` and
  `two-games-follow-save-net` pin `follow_skip_order_start=0` (they test the follow save from an order start).
* **The follow save** (the user's decision (a); `story_follow_quicksave`, default 1, host only; the launcher's Debug option
  "Save after an order changes so your partner follows", settings key `follow_quicksave`, written as
  `story_follow_quicksave=0|1` into every host_save host's file): an order edge with a partner linked starts a wait
  (`rules::FollowSave`; a running wait takes later edges: `the follow save already waiting takes it (coalesced)`). At the
  host's next safe point (`rules::FollowSaveBlock`: game state readable; no movie, in-game cutscene or cutscene; none of
  the gs bits TerminalOperation / Simple, PauseMenu, PrivateRoom, BaggageSelect, HandcuffDevice, WeaponSelector, Subspace,
  KnotSpace, StrideAreaEvent, Result, FastTravel, GameOver, Faint, BossBattle, AfterBeatBoss, Annihilation, InGameActing,
  RelocateBaggage, Loading, HeartmanRoom, Renovation, Onsen, Setup, CallingRadio, SystemPause, AreaChanging,
  DirectIntoPrivateRoom, HiggsFight (34), StayPrivateRoom (39), PlayerDied (42); no load or setup; not riding as a
  passenger; not driving a shared vehicle; no save of the game's own pending or running), 3 s after the edge (the game's
  own save may come first) and 2 s safe, `saveguard::FollowSave` asks the game for its OWN autosave: first the game's own
  refusal reasons (its query `0x1433FEA20`, as its autosave poster asks them; mask `0x1B3FBFFC`: enemy territory and combat,
  the MULE camps' bit 0x2, no-save areas 0x40, the autosave cooldown at holder+0x114), then `DSCreateSaveGame` type 4
  (`0x14365C560`, holder id `0x01D0D8B5`, what the mission scripts post at their checkpoints). The game's processor issues
  it and writes the autosave slot as for any autosave of its own; the mod writes no save file and edits no request.
  "Alerted / in combat" is the game's own refusal (there is no combat bit in the game state). Byte checks: save_guard's
  `kSites` (DSCreateSaveGame, the save reads and result reads; the reasons query); a failure: `follow save OFF for this run:
  off: the save's byte checks failed (...)`, nothing is ever posted (the game's own next save carries the story, as with
  `story_follow_quicksave=0`). A fault of the call: the same.
* **Lines** (host): `[coop] host: follow save: waiting for a safe point (<reason>)` / `waiting: a save of the game's own
  runs (it may be the one)` (each distinct one once); `follow save: asking the game for its own autosave (request K, T s
  after the order change): pending (holder type 4, id 0x01D0D8B5)`; `follow save: the game refuses a save now (reasons
  0x.., autosave cooldown S s) (refusal K): asked again in 10 s` / `a save is pending or running already` / `another
  request is in the holder`; `follow save: our request wrote no save of the new story (or the game dropped it): asked
  again later` (again after 10 s and 20 s since the last request); `follow save: done after T s: your save autosave<n> has
  the new story (K request(s) of ours, R refused by the game)` / `done after T s: nothing to follow any more`; `follow
  save: given up after T s (no save of the new story within 5 min|no partner linked; ...): your next own save carries the
  story follow`; `follow save: a new world (#W): dropped`. The status `story_follow 0` adds `[coop] story follow: host:
  follow save idle|WAITING|off (story_follow_quicksave=0)|OFF (this run) (K request(s), R refused; this wait: E order
  edge(s))`. With the switch off: `... story follow armed; your game's next save is offered to the partner
  (story_follow_quicksave=0: no save is asked for)`. Config: `[config] ... story_warn=N story_follow_quicksave=N` (last on
  the line).
* **The guest's info-log line** (round 40; was a banner): while the host's story follow waits for his save of a story change (`coop::StoryFollowWaiting`:
  armed by a story change, not a section or a Retry, or its save queued), his ORD1 carries flag 8 `kFlagFollowWait`
  (order_rules.hpp; content: sent at once on a change). Host: `[orders] host: the story follow waits for your save: ORD1
  tells the guest` / `... no longer waits for your save`; guest: `[orders] host: waiting for his save: the story follow
  comes then (banner shown)` / `no longer waiting for his save`, and while the ORD1 is fresh (5 s) and no load or receive
  runs, one info-log line `Waiting for <host> to save: you follow their story then` when the wait starts (the log's
  `(banner shown)` keeps its old wording). Needs `order_relay=1` and `cutscene_sync=1` (the ORD1 relay). The host's
  info-log line while a request of ours is written: `Saving so <partner> follows your story`.
* **Saves in hidden runs**: the game's autosave lands in the run's redirected save copy (the scratch saves); the
  supervisor's real-save check stays `UNCHANGED` with no allowance. The run proves "only that save" through the host's
  `[save] finished ok` lines (one type-4 save after the request).
* **Proof**: `two-games-follow-save` (docs/hidden-testing.md), run `20261204-053009-two-games-follow-save` PASS: one
  request 3.0 s after the order start, autosave0 written 0.1 s later and offered, the guest verified with Order 39 in
  progress about 18 s after the host's order start. Not proven in a run: a fail or completion edge, a refusal by the
  game's reasons, a boss fight or a ride blocking the safe point.

### World progress (round 39, M5 G44)

done_crc folds only the main and sub orders; a standard order, a connection level going up, a prepper joining or a new
chiral network area moved nothing the trigger watched, so the guest got that progress only at the host's next story change,
section or load. Now the story the guest follows includes the host's **world progress**:

* **What is read** (`story::ReadProgress`, story_state.cpp, read only; `storyrules::Progress` in story_rules.hpp):
  * The residents' friendship table: each place's household id, connection points, level (stars) and its "already
    delivered" flag. The residents manager is `[0x147BFD948]`, its table at +0x18; it is an open-addressing map with data
    at +0x28, the capacity at +0x34 and 0x30 bytes per entry (hash +0, household id +8, points +0x18, level +0x1C, flag
    +0x20). These are the fields `GetFirendshipOfHousehold` `0x142F3FF70` reads through its lookup `0x142F28D60`.
  * The Q-pid units: each unit's id, `EDSQpidUnitState` (0 undiscovered, 1 unconnected, 2 joined the bridges, 3 joined
    the UCA) and bandwidth. The Q-pid manager is `[0x147BFDFF0]` (data +0, count +8, capacity +0xC, 0x80 bytes per entry:
    key +8, state +0x4E, bandwidth +0x68), as `CheckQpidStateById` `0x1433CAB50` and its check `0x142F46840` read them.
  * A prepper joining and a network area connecting both show up as a state change of a unit.
  * The CRC (`storyrules::ProgressCrc`) is a CRC-32C over the entries sorted by kind and id, so it does not depend on the
    table's order.
  * Byte checks: 8 new `kSites` (7 for the read, 1 for the raise) and 5 RIP-target checks (each reader names its global or
    calls its map lookup; 45 checks in all). A mismatch turns the world progress off (`[story] story tools: ... world progress OFF, level raise OFF; <why>`) and the trigger
    then works as before. The line now reads `[story] story tools: N/N byte checks ok; probe on, load on, order names on,
    world progress on, level raise on`.
* **The trigger**:
  * `KeysOf` (coop_session.cpp) folds the progress CRC into the story key through `storyrules::ProgressMix`. It also keeps
    the **major** key: the key without the world progress (done_crc, the orders in progress, the episode).
  * An arm whose major key is still the partner's is the world progress alone: `rules::StoryLow`, **low priority**:
    * No follow save is asked for (only an order edge asks).
    * The guest sees no "waiting for his save" banner (`StoryFollowWaiting` excludes it, so ORD1 carries no flag 8).
    * The host gets no 180 s "no save of it was written" banner.
    * The host's game's next own save is offered with the reason `world progress, low priority`, at most once per
      `story_progress_gap_s` (default **120** s, 30..3600; **0** turns this off and the key is as before) after the last
      story offer of any kind (`rules::StoryDue`'s low gap, never less than the usual 20 s).
  * A story change joining a low-priority arm makes it a normal one, and it stays normal.
  * The first read of a world is its baseline (logged). A baseline taken before it, during the world's first probes, is
    carried over as the same story, not counted as a change.
* **Lines** (host):
  * `[coop] host: world progress (world #W): stars S at P places (C connected), points N; Q-pid U units, J joined (K UCA);
    crc 0x...; a change of it alone arms a low-priority story follow (min gap 120 s)`
  * `[coop] host: world progress changed (<before> -> <after>) with done crc unchanged (0x..., episode E, C completed):
    low-priority story follow armed (min gap 120 s; none is forced)`, then `... changed again (...; K changes coalesced):
    still low priority`
  * `[coop] host: story changed while a world-progress follow was armed (...): a normal story follow now`
  * `[coop] host: story follow: your save autosave<n> has the new story (...): it is offered to the partner (low
    priority: the world progress only; offered at most every 120 s)` and `[coop] host: story follow offer (autosave<n>,
    world progress, low priority): load #L, world #W, ...`
  * `story_follow 0` adds `[coop] story follow: host: world progress <summary>; no low-priority follow|a low-priority
    follow ARMED|a low-priority save QUEUED; min gap N s`.
  * Config: `[config] ... story_follow_quicksave=N story_progress_gap_s=N` (last on the line).
* **ORD1 and the guest's verify**:
  * The host's ORD1 carries flag 16 `kFlagProgress` and 8 trailing bytes (u32 crc, u16 stars, u16 joined; order_rules.hpp,
    size up to 200, the link's channel 6 queue is 200 too). The progress is part of the content, so it is sent at once on
    a change.
  * Lines: host `[orders] host's own world progress: crc 0x..., S stars, J Q-pid units joined`; guest `[orders] host's
    world progress: ...` on each change.
  * After a story-follow load the guest's verify compares her own `ReadProgress` with the host's newest ORD1: `[coop]
    guest: story follow: world progress matches the host's (<hers>)`, `... differs from the host's now (ours: ...; his:
    ...): his next save brings it` (his is his current progress, not his save's: logged only, never a mismatch), or `...
    not compared (...)`.
* **The sandbox test op** `story 5 n` (docs/debug-actions.md): raises one place's connection level by one through the game's
  own `SetForceFirendshipOfHouseholdByGGUUID` `0x142F410A0`. That function sets the level, raises the points to the level's
  threshold, and updates the terminal screen only when Sam stands at that place's terminal. It is sandbox tier
  (`DecideJump`: dev_tools, redirected saves, never on the guest, never on a real save). It is byte-checked: the function's
  RIP names the residents global. A fault turns it off for the run.
* **Proof**: `two-games-world-progress` (docs/hidden-testing.md), run `20261204-061841-two-games-world-progress` PASS.
  * The host raised place 1 from level 2 to 3 (points 197 -> 325). The progress CRC moved 0x653400AF -> 0xE0870F4C; done
    crc stayed 0xD841EB8A.
  * The low-priority arm came 0.3 s later. story_save 4's autosave0 was offered as `world progress, low priority`.
  * The guest verified, and her world progress matched the host's (crc 0xE0870F4C). All 73 `story 4` place lines were the
    same on both games after the follow.
  * Not proven in a run: a real standard-order delivery, a prepper joining or a new network area (only a level raise was
    run), the 120 s gap after an earlier offer (unit tests only), and a story change joining a low arm (unit tests only).

### Mission steps and the guest's hold (round 39, M5 G45)

Goal: log each mission step (a "node") on both games, count the guest's steps that run ahead of the host, and (mission_hold=1)
refuse a step of an order the host leads that his game has not taken yet. Code: `native/mod/mission_watch.{hpp,cpp}`
(`st::missionwatch`, ticked from player_sync after storylock), the pure part in `native/mod/mission_rules.hpp`
(`st_mission_rules_tests`), the wire in scene_rules.hpp (SCN1 NODE).

* **The hook point** (static RE, Ghidra and the byte checks): the mission graph's handler run `0x1433A5B50`
  `u64 (entry, args, ret)`. One mission graph reacts to one message (a SendMissionMessage `0x1433D1390` / `0x1433D14D0`
  from a graph, a player or baggage event). Graph programs are compiled to native code (FUN_141ba2340 calls a code pointer),
  so there is no per-node VM to hook; this is the one choke point of message-driven steps. Its callers: the broadcast
  `0x1433A5C20` (the player message `0x14268B820`, the baggage manager's event queue `0x142CBA919`, ...), the targeted
  `0x1433A5E70`, the message service's drain `0x1433C4D80` (queue at `[0x147C0AFF8]+0x60`). Neither the broadcast nor the
  service tests the return value, so returning 0 (the function's own "no instance" result) drops that message for that
  graph and nothing retries it.
* **The mission of a run**: the handler entry is looked up in the DSMissionGraphService's map (`[0x147C0AFF8]+0x38`; the
  broadcasts read `[0x147C0AFF0]+0x38`, the same object at runtime: map at +8, slot bound +0x14, 0x18-byte entries
  {used, id, graph}; graph handlers at +0x28, count +0x20, 0x28 bytes each, the message hash at the resource's +0x20),
  cached per world (1024 slots, SRW lock).
* **Byte checks**: 5 `kSites` (the run's entry, the map walk `0x1433A5C3C`, the handler walk `0x1433A5C80`, the two service
  loads `0x1433C4E26` and `0x14268B85C`, both with RIP-target checks). A mismatch: `[mission] watch OFF: ...`, no hook.
* **Lines**: `[mission] node: Order 5 (main, id 60) msg 0x... run #n: <ran|REFUSED ...> (story crc 0x... done 0x...)` on the
  1st, 2nd, 4th, 8th ... run of a (mission, message) pair; `[mission] cutscene start: cut #n kind k guid ...: orders in
  progress ... (story crc ...)`; a status line every 60 s when something changed.
* **The host's steps to the guest**: SCN1 NODE (type 9, 28 bytes: mission, message, count, world no, order no, flags
  reset / main, the table size), behind the HELLO bit `kCapNode` 0x200, on the scene channel, 4 per tick, the whole table
  again every 30 s and after each new world. The guest keeps his table per announced world.
* **The hold** (`missionrules::HoldDecide`, in this order): mission_hold=1 and the guest; the run resolved to a mission; no
  return value wanted; her world 30 s old and the host's announced world 10 s old; his NODE feed on; the order in his
  fresh ORD1 (`orders::HostHasOrder`); in progress in her game; his game has not run this (mission, message) this world ->
  refused, counted, and the banner "<host> leads this order (Order N): its next step waits for them" (8 s, coop_session).
  "Ahead" (counted with the hold on or off) = a resolved mission, his feed on, he leads it, he has not run it. What a
  refused step would carry to the host is logged; the relay itself is M9 G67 (your decision (b)).
* **Config**: `mission_watch` (default 1) and `mission_hold` (default 0 since the round 39 review), both games of a
  host_save=1 session with cutscene_sync. Debug action `mission` (docs/debug-actions.md "Mission").
* **Why the hold is opt-in** (round 39 review): the host's NODE for a step reaches her one host tick plus the link's latency
  after his game took it. A step both games take within that time (both arrive together, the same story event ends on both)
  is refused in hers when hers lands first, and the game's callers never retry it, so her copy loses that step until his next
  follow save. It stays opt-in until a grace window or a replay is built and seen in a run. Either table full (256 pairs; the
  host sends total 0xFFFF when his dropped one) marks his feed incomplete: no refusal and no "ahead" count for that world
  (`[mission] guest: the host's NODE feed is incomplete`).
* **Proof so far** (`two-games-mission-hold`, docs/hidden-testing.md): runs `20261204-070104`, `20261204-070715` and
  `20261204-071319` (story-pack point 13). Proven: the hook installs on both games (all byte checks ok), the service line
  (DSMissionGraphService, 18 of 32 map slots used, both globals the same object), the NODE feed (the host's resets reach the
  guest, `settled 1, feed 1, 2 order(s) he leads of her 2`), no fault, host saves unchanged, 0 game-server writes, Steam
  stats guard on.
* **Not proven, and the main finding**: **0 handler runs on either game in all three runs**, through the title load, two
  world loads, her teleport to Order 5's destination (DC West of Capital Knot City) and a walk there, a dev_cargo give, drop
  and pick-up, and the host's sandbox start of Order 39 (the guest then followed into a new world with Order 39 in
  progress). So at point 13 none of these steps go through the message-driven handler run: Order 5's arrival has no graph
  trigger (it is a delivery order; its advance is the terminal delivery, which the G41 lock already refuses), and an order
  start runs its graph's program directly. No node was logged and the hold never fired: the refusal and the banner are
  built and unit-tested only. The node-advance point for arrivals and story triggers still has to be found (next leads:
  the graph program run FUN_141ba2340's callers, the mission progress exports `0x1433CA500` / `0x1433CA550`, a main order
  whose arrival plays a cutscene).

### Order timers (round 39, M5 G46)

Goal: the host's running order timers reach the guest (ORD1, her log), her game's OWN copy of each timer reads his (no
timer is drawn by the mod: native UI only), and her copy never runs out on its own while he still runs the order. Code:
`native/mod/order_timers.{hpp,cpp}` (`st::ordertimers`, installed after `orders::Install`, ticked from player_sync after
`orders::Tick`), the pure part in `native/mod/order_rules.hpp` (`Timer`, `kFlagTimers`, `TimerHold`, `TimerSync`;
`st_order_rules_tests` `TestTimers`).

* **The timers** (static RE, Ghidra; read only, SEH-safe): the mission event timers of DSMissionSystem (`[0x147C0AFF8]`
  `+0x50`: i32 count, `+0x08` the pointers; the scripts' lookup `0x1433CCDB0` and find `0x14333B830`). A timer is a plain
  object (vtable `0x143EB8520`, or `0x143EB85B0` for TimerControlMode 1): `+0x10` its DSMissionEventTimerResource (`+0x24`
  DisplayMethodType), `+0x1C` the EventTimerId, `+0x20` the state (-1 not started, 0 running, 1 paused, 2 stand-by, 3 ended),
  `+0x28` the mission id, `+0x30` the limit (float s), `+0x38` elapsed (double s), `+0x58` the asked-for change byte (0x40
  run, 0x20 pause, 0x10 stand-by, 0x08 end). Also the scene count timers (DSCountTimerBase, game manager `[0x147BF83C0]`
  `+0x480` / `+0x488`, `FindDSCountTimerFromHashCode 0x14345B2D0`): logged and sent, never changed.
* **ORD1** (kFlagTimers 32): up to 4 started timers (mission ones and running ones first), each {mission id, timer id, kind,
  state, display, limit, elapsed}; the host's 1 Hz ORD1 carries them, the guest counts a running one on by the message's age.
  Lines: `[orders] host's own timers: ...` / `[orders] host's timers: ...` on a change, `[timers] <role>'s own: ...` (each
  game's own, on a change).
* **The sync** (`timer_sync=1`, default; the guest; `orderrules::TimerSync`): once a second her copy of each of his mission
  timers (same mission id and timer id, read from her game's manager; a running one first) is compared with his. Same
  limit, same state, an order he leads and more than 0.5 s off: her elapsed is set to his with the timer's OWN SetCurTime
  (vtable `+0x28`: `0x1433527D0` / `0x143352830`, byte-checked; it also moves the timer's notify index, so a passed notify
  does not fire again). Never within 2 s of his end, at most once per 5 s per timer. Lines: `[timers] guest: her timer id 60
  #2 set to the host's: 59.80 s left -> 56.36 s left of 60 s (diff -3.44 s; its SetCurTime; set #1, ORD1 186 ms old)`, then
  `... vs the host's: match: hers 55.36 s left (running), his 55.36 s left (running), diff +0.00 s (within 1 s)`; another
  state, another limit or a copy not running here is logged once and left alone. 0: compared and logged only.
* **The hold** (`timer_hold=1`, default; the guest; `orderrules::WouldEnd` / `TimerHold`): the per-timer update `0x143356720`
  (hooked; its only caller the timer loop `0x1433569F0` of the mission tick) posts CountEnd (MsgMissionEventTimerNotify type
  2: the order's graph fails or moves on) when a running timer reaches its limit with no other change asked. While the host
  leads the order (his fresh ORD1 lists it, or did in the last 20 s) and his copy has time left (not ended in his ORD1, and
  his time left counted on from the message's age is not up: after its end his game may put it back to stand-by), the detour
  skips that update: her timer waits at its limit and nothing is posted. `[timers] guest: her timer (id 60 #2, limit 60 s)
  reached its end: HELD #1 (timer_hold=1; Order 5 is the host's, his copy running, 44.0 s left)`, then `... released: his
  copy ended` (or `his copy's time is up`, `the host no longer runs the order`, ...); one native info-log line "<host> runs
  Order N's timer: yours waits for theirs" (coop_session's notice channel; no banner). His end, or his order's fail /
  completion, reaches her through the story follow.
* **An order fail arms the follow**: already since G42 (the host's story key folds his orders in progress, so a fail that
  removes the order arms it like a start; `rules::ProgressKey`, st_save_xfer_tests).
* **Byte checks** at Install: 14 sites (the update and its asked-for change, end test, CountEnd post and end flag; the timer
  loop's call; the mission tick's loop call; the lookup and find; Start, both SetCurTimes; both constructors' vtable loads)
  plus RIP targets (the lookup reads DSMissionSystem, both vtables, their Start / SetCurTime slots, the loop calls the
  update), and 3 count-timer sites. A mismatch: `[timers] order timers OFF: ...` (nothing hooked) or `[timers] count timers
  OFF: ...` (the mission timers stay). A failed SetCurTime slot check at run time turns the sync off with one line.
* **Config**: `timer_hold`, `timer_sync` (both default 1; a host or guest with cutscene_sync=1 and order_relay=1; a solo
  game logs the census only, for probes). Debug action `timers` (docs/debug-actions.md "Timers"; its test ops are hidden-run
  only).
* **What the probe found** (`order-timers-probe`, run `20261204-103147`, story-pack): no listed timed order has a RUNNING
  timer at a reachable story point: point 11 (Order 2, id 20) has no mission timer; point 12 after the sandbox start of Order 4
  (id 50) has two (#2 20 s, #3 2 s) waiting in stand-by; point 13 has Order 5's (id 60) #1 3 s and #2 60 s in stand-by. None
  of these shows a HUD countdown (DisplayMethodType 0). So the proof starts Order 5's 60 s timer with the hidden-run test op.
* **Proof**: `two-games-host-orders` (docs/hidden-testing.md "Round 39 G46: order timers"), run
  **`20261204-104533-two-games-host-orders` PASS**: her copy, started 3.4 s after his, was set to his and matched within
  0.01 s (her `timers 0` read from her game: 54.72 s left, his 54.72 s); both games' own `timers 0` lines give their
  wall-clock end: host 16:47:49.169 UTC, guest 16:47:49.202 UTC (33 ms). Put 34 s off by the test op, the next sync set it
  back (+0.01 s). With the sync off and her copy 5 s from its end, her end was HELD for 44 s until his copy ended, with the
  native info-log line on her screen (`06-guest-timer60-held`).
* **Not proven**: a real timed order's countdown on the HUD (none reachable in the story pack: the G26 "timed-premium" seed is
  still to capture), her graph's reaction to a held end in a real order (fail vs move on), a host fail by his own timer, the
  count timers' values (sent and logged only), a pause on one side only (logged as "another state", left alone).

### The host's subtitles on the guest (round 39, M5 G48)

Goal: the guest reads the lines the host's game shows (his cutscenes, his radio calls) while she cannot see or hear them: she
is held behind his cutscene, or his cutscene is one her game does not follow. Each line is shown by HER game's own native
subtitles, never a box of the mod's (native UI only). Code: `native/mod/sub_relay.{hpp,cpp}` (`st::subrelay`, installed
after `pvoice::Install`, ticked from player_sync after `orders::Tick`), the pure part in `native/mod/sub_rules.hpp`
(`st::subrules`: the SUB1 codec, `Decide`, the books; `st_sub_rules_tests`, 103 checks).

* **The game's path** (static RE, Ghidra; the probe `sub-relay-probe` saw it at run time): the subtitle request
  `0x14361A6C0` (slot 7 of the subtitle owner's vtable `0x143F15208`; partner_voice's hook, byte-checked there) takes (owner,
  LocalizedTextResource* text, the speaker (a LocalizedTextResource too: the name), the 16-byte line key, p5, p6). It addrefs
  both, sends MsgShowSubtitle (vtable `0x143F15258`) to the HUD at owner `+0x610` and releases them. The HUD handler
  `0x1430C09F0` reads only the text's `+0x20` bytes, `+0x28` u16 length and `+0x2A` mode (`0x141DEBC10`: 1 always shown, 2
  never, else the player's subtitles option), skips `<ignoresub>` lines, compares the speaker with a list (null is fine),
  stores the key with the line and splits a multi-line text by p5 (a duration). p6 must be at most the HUD's max distance
  (the relay passes 0). The removal `0x143618BA0` (slot 8) sends MsgRemoveSubtitle (vtable `0x143F15270`) with the key.
  The owner: player 0 of the player manager `[0x147BC7568]` (`+0x40` the players, `+0x38` the count; the one with `+0x88 ==
  0`), its `+0xD0` (the path `0x1430064B0` reads).
* **The host** (`sub_relay=1`, a host_save or plain host with cutscene_sync=1): every request his game takes (the hook's
  observer: fault-free reads into a 16-deep ring, any thread) and every removal (the removal hooked here) is sent on the game
  thread as SUB1 (channel 6, its own 16-deep receive queue; only to a guest whose SCN1 HELLO says `kCapSub` 0x400): show =
  his cutscene kind (`scene::GetLocalCut`) and radio call (DSGameState bit 27), the text's GUID, its bytes in HIS language
  (up to 320 bytes, cut at a character), its mode, the speaker's GUID and name (64 bytes), the key, p5 and p6; remove = the
  key, only for a line it sent. Not sent: a line the partner voice dropped, an empty or "never shown" text, more than 4 a
  second. Lines: `[sub] tx line 1 (cutscene, text 789e382d-..., mode 0, 104 B): Deadman: "Something wrong, Sam?"`, `[sub] tx
  remove line 1`, `[sub] tx line N NOT sent (...)`.
* **The guest** (`subrules::Decide`, in order): not shown when the text is empty, its mode is "never", her own game plays a
  cutscene (her own subtitles run: a followed cutscene shows its lines natively; since round 19 only while something of hers
  really plays, see "Her stalled cutscene state" below), her game showed the same text (its GUID)
  in the last 4 s, the host is in the field (no cutscene, no movie, no radio call) and she is not held, she is loading, her
  subtitle owner is not found, or no text slot is free. Else shown: a LocalizedTextResource of the mod's (one of 32, reused
  at least 20 s apart: its vtable `0x143C1E730`, the host's GUID, a refcount the game never brings to 1, the host's bytes,
  mode 1 = shown whatever her subtitles option says, since she cannot hear his audio) goes through her game's request
  (`pvoice::CallSubtitle`: the trampoline, SEH-wrapped, so her own hook does not see it) with the host's key, his p5 and p6
  0; his removal removes it through her game's `0x143618BA0` (SEH-wrapped); a line he never removed goes after 15 s; all of
  them when the link drops. Lines: `[sub] rx 1: line 1 (host: cutscene; seq 1) Deadman: "Something wrong, Sam?" -> shown in
  her game's own subtitles` (or `-> not shown: <why>`), then `[sub] line 1: her subtitle owner 0x..., text slot 1, ...`,
  `[sub] line 1 removed (the host's removal)`; counts every 30 s on a change (`[sub] counts: ...`).
* **Byte checks** at Install (9: the LocalizedTextResource vtable's RTTI getter with its RIP target, its mode getter and the
  HUD's text read; the owner vtable's show and removal slots; the player-manager load and its call in `0x1430064B0` with
  their RIP targets; the player find; the removal with its MsgRemoveSubtitle vtable load), plus partner_voice's check of the
  request. `[sub] native subtitle path: 9 byte checks ok (...)` or `[sub] native subtitle path NOT usable: <site> does not
  match; the relay is off (nothing is shown, no custom box)`. A game without the path does not say kCapSub, so the host
  sends it nothing.
* **Config**: `sub_relay` (default 1; a host or guest with cutscene_sync=1; a solo game with dev tools has only the test
  line). Debug action `sub_relay` (docs/debug-actions.md "Sub relay"; the test line is dev tools / hidden runs only).
* **The host in another language (round 18 B3b, `sub_lang`, default 1)**: the r18 tester's host played in Russian, they in
  English, and saw his lines in Russian. The relayed text is his game's own bytes; her game cannot look its own string up by
  the text GUID (a host cutscene's text resources are not loaded in her game), so his lines reach her in his language and
  keep doing so. What changed: SETS (settings_match.cpp) carries each game's written language (`kSetsLanguage`, byte 3)
  to a partner whose CAPS3 say `kCap3SetsLang` 0x800000 (an older decoder refuses it, so a v1.0.13 partner is never sent
  it; a second guest gets none: the bit is first-guest-only, and link.cpp's star strips the language from the SETS frame a
  later guest's slot gets, `players::MaskSetsForLaterGuest`, the review fix). The guest logs `[sub] host's language Russian (10), ours
  English (1): his relayed subtitles show in his language` and posts ONE native line per session in a played world out of
  her cutscene (`<host>'s game is in Russian: the subtitles of their cutscenes reach you in their language`, PostFrom
  "sub-lang", retried every 3 s up to 5 times when the shared limit or a full queue refuses it); the host logs the mirror
  line only. English / English (UK), Spanish / Latin America, Portuguese / Brazil count as the same. The log now writes the
  relayed text as UTF-8 (`subrules::TextForLog`; before, a byte-per-character decoder made the tester's Russian lines
  mojibake). The design's font check (skip a line whose script her language has no font for) was built, tried and REMOVED
  (critique C11): a synthetic Kana + Han line (`sub_relay 9`) drew as glyphs in an English guest game's own subtitles
  (run `20261219-204028-two-games-sub-relay-language`, screenshot `02-guest-kana-subtitle`). Proof:
  `20261219-205013-two-games-sub-relay-language` PASS (docs/hidden-testing.md "r18: B3"). Not tried: Hangul and Arabic
  lines on a Latin-script game; her native line was seen posted to the game's ring (suppression 0) but not caught on a
  screenshot.
* **Her stalled cutscene state (round 19 B3, `sub_stall_show`, default 1)**: the r19 tester saw the host's subtitles "sometimes"
  during their black screen. Her cutscene kind is 1 for ANY Cutscene state (`scenerules::KindOf`), including the stalled,
  rootless one her game sat in after her refused order completion (gs 0x40, no root, Sam not bound, nothing drawn; docs "The
  host's chained sequence (r19)"): v1.0.14 refused all 14 of the host's lines in that black (`her own game is in a cutscene`)
  and showed the 30 that came while she was held with kind 0. Now `Decide` refuses for her cutscene only when `ShowIn.her_live`
  (`subrules::HerLive` / `HerLiveWhy`, pure, `TestStallShow`): live is a movie or an in-game cutscene (kind 3 / 2: they need no
  root GUID on Sam and may be silent for long; critique K17), a non-zero root sequence GUID, Sam bound, her own subtitle
  request under 4 s ago (`GuestOwn` stamps it), her running followed copy started under 6 s ago (`storyjump::FollowCopyView`,
  a copy streaming in), the rootless state younger than 3 s or of unknown age, or the presence linked while the rootless state
  is younger than 8 s (`kLinkedLiveMs`: the 4-6 s rootless gap between two of her own chained networks while the host, ~1 s
  ahead, already sends the next line). Review fix (r19): "linked" alone is no longer live, and sub_relay's tick keeps the age
  (`g_rootless_since`: kind 1, zero GUID, unbound) linked or not: scene_sync's presence stays linked for as long as both
  games' kinds are non-zero, so in the tester's real stall (cut_follow=1: her copy linked at 686.5 s, her kind non-zero to
  966 s) it was linked through the whole black and the first B3 rule still refused every line there; now a line shows from
  8 s into such a stall. `sub_relay 0` (status) adds `[sub] status: her cutscene now: kind K[, linked][, rootless S s]:
  <verdict>` on the guest. Otherwise
  the line goes on to the other tests: a host cutscene / movie line is shown, a host field line still needs her held. Lines:
  the shown line's detail ends `her cutscene 1, nothing of hers plays`; a refusal for her cutscene ends `; live: <why>` (e.g.
  `a root sequence plays`); the counts end `shown over her stalled cutscene state N`. `sub_stall_show=0`: v1.0.14 (any
  cutscene state of hers refuses). Proof: run `20261220-134153-two-games-sub-relay-stall` PASS (docs/hidden-testing.md "r19:
  B3": held behind row 16 with cut_follow=0, `cut_req 2 1`'s stand-in and black, lines 1-2 shown on the black, 3-4 after the
  drop; an unlinked stall only), rerun on the review-fixed DLL; the linked shape of a real stall: the status verdict in
  two-games-cutscene-chain-knot (docs/hidden-testing.md "r19: fixes"; the lab host sends no line there, so a host line shown
  over a linked stall is unit-tested only). Known
  trade-off: a cutscene of her own in which Sam is not bound (no root GUID read: the root is read from Sam's sequence) and that
  shows no line of hers for 4 s would let a host line through; with the 1:1 follow that is the host's line of the same
  cutscene, and her game's own copy of the same text is still caught by the duplicate check once she shows it.
* **Proof**: `two-games-sub-relay` (docs/hidden-testing.md "Round 39 G48"), run **`20261204-113438-two-games-sub-relay`
  PASS**: the guest's test line in her native subtitles (`00-guest-test-line`), then the host's cutscene cs02_s00850
  (story point 13; the guest's cut_follow=0, so her game does not follow it: held): all 4 of his lines shown in her native
  subtitles, in his order and each removed by his removal (`01-guest-line-1`: "Something wrong, Sam?" at the bottom of her
  screen while her Sam stands in the distribution center). Host saves unchanged, 0 game-server writes, Steam stats guard on.
* **Not proven / not done**: a radio call (the context is sent and decided, never run); telops and the movie player's
  captions (not seen going through `0x14361A6C0`: not covered); a host in another language than hers still shows HIS bytes
  (her game's own string for the text GUID is not looked up; round 18: she is told once, see above); the speaker's name is not drawn (the speaker passed is null: her
  game draws the text only; the name is in the log); a followed cutscene shows her own lines (by design, not relayed).

### Section follow (round 32 E, round 33 S2)

The guest follows the host into every section and open region by the same area change: the flashbacks (WW1, WW2, Vietnam),
the Beach, Frange, the nightmares, a section's "moved" chains, the way back out and the open regions (East, Central, West).
The game's own next save there (story follow) then brings the mission state. The WW1 / WW2 / Vietnam flashbacks have no save
at all (the game's save refusal `0x40` is "the area is 500, 510 or 520": `0x142630260`, called by the reasons `0x1433FEA20`;
run 20261128-145639 had the sandbox save refused there), so for them the area change is the only way in.
`scenerules::NoSaveArea`. `section_follow=1` (default; needs `cutscene_sync=1`), `section_hold=1` (default),
`section_follow_area=1` (default; round 33 S2: `0` follows the flashbacks only, the round 32 behaviour). Details, the wire
and every log line: docs/real-partner-body.md section 46.

* **The host**: its area tracker (scene_sync.cpp, the area manager's area and pending area with DSGameState AreaChanging)
  finds a section's start and end and tells the guest (SCN1 AREA, on a change and every 2 s). A start, end or move arms
  story follow at once whatever the story (`StorySectionArm`): the game's next save there (or, after the end, the first in
  the open world) is offered without the 20 s spacing: `[coop] host: story follow: section start (the Beach, area 600): the
  game's next save there is offered at once (none is forced); the guest follows by the same area change`,
  `[coop] host: story follow offer (manualsave3, section start): load #2, ...`. None is forced. A section reached by a save
  load is that load's (its M1 offer), not followed again. A flashback's start says `the game never saves there: the guest
  follows by the same area change; the game's next save out of it is offered at once`.
* **The guest follows** (host_save=1; `AreaFollowTick` in scene_sync.cpp, the pure rules `scenerules::FollowDecide` /
  `ChooseFollowPose`, `storyjump::FollowAreaAt` / `FollowArea` / `FollowTick`): once the host's area has differed from this
  game's for 2 s with no change under way on the host (no AreaChanging, no pending area, not entering or leaving), story_area's
  jump runs without the dev tools' tier gate (the guest of a host-held save session is always sandboxed), behind the same
  world gate and byte checks: RequestAreaChange, the loading screen's Accept, the 3 s stand. It lands at the host's own
  position (1 m behind it, 1 m up, turned its way) when that pose is fresh (< 1 s), received after the host's AREA named the
  area and not a vehicle's; else at the area's arrival point (WW1, WW2, Vietnam, the Beach); else, on the way back, at this
  game's pose before its last follow; else it waits. `[scene] section follow: the host is in the Beach (area 600): this game
  follows by the same area change (area 200 -> 600, at the host's position): ...`, then `[scene] section follow: in area 600
  with the host after 9.4 s` once this game is in that area and out of its load (round 34: not loading, `game::LoadOrSetup`
  off and none of the game-state bits Loading 22, Setup 26, AreaChanging 29, WaitCloseLoadingScreen 41 (the Accept wait);
  before, the line came at the area's first read, mid-load, so its
  time said nothing about the arrival; the guest's `section: this game is in area N with the host` line waits for the same).
  Refused (the world gate: a cutscene, a load, a menu; no pose to land at) it is retried every 3 s
  (`[scene] section follow: the area change to <area> (area N) waits: <why>`, once per reason). A refusal for this game's own
  Sam (the world gate's `Sam is not free: ...`: on a vehicle, in a menu, asleep, a ground snap; `storyjump::FollowRefusedOnSam`)
  waits without a hold (review fix: the hold's input block would keep the player from clearing it). Never within 10 s of this
  game's last area change (no ping-pong through a "moved" chain), never while its own change runs, and never while a save of
  the host's is on its way to this game or loading (story follow: that load lands it in the host's area; the follow waits,
  it does not fight it).
* **Arrival points** (round 41, M7 G58; `scenerules::ChooseFollowPose`, `storyrules::FacilityNear` / `FacilityDefault` /
  `FacilityArrival` / `FrangeArrival`, `storyjump::FollowAreaAtPose`, `ArrivalTick` in scene_sync.cpp). When the follow cannot
  use a fresh on-foot host pose, it no longer waits under a hold. The order: the host's fresh pose on foot (as before); his
  fresh pose **riding**: 3 m to his left beside the vehicle (his seat's position, 1 m up, turned his way;
  `scenerules::VehicleSideTransform`); his pose in that area but not fresh: the **facility nearest his last position** there
  (the delivery points dev_places reads for Central 200, the West 400 and the East 100, run 20261204-162244-probe-region-places;
  where the game has its own area-change arrival within 15 m of a place, that arrival:
  `ds/resident/area_change_locators`; 44 rows in `storyrules::kFacilities`, the Ruined Factory terminal and the chiral relays
  left out); the area's arrival point (the flashbacks, the Beach, Higgs; Frange with `frange_follow=1`); in a linear area
  with no arrival point (the nightmares 1100 / 1200 / 1400: `area_change_locators` names none for nm01 / nm02 / nm04) his last
  on-foot position there, under 5 min; the way back (her pose before her last follow); with no pose of his in that region at
  all, the **region's default facility** (Port Knot City for the East, Lake Knot City for Central, Edge Knot City for the
  West, area00's own start); else it waits. Logs: `[scene] section follow: ... (area 200 -> 100, at the facility nearest the
  host: Capital Knot City (2 m from the host's last position (1445.8, 699.9), the game's arrival)): ...`,
  `(area 200 -> 100, beside the host's vehicle: 3 m beside the host's vehicle at (1443.0, 700.4, 138.4)): ...`.
* **The arrival snap** (after a landing beside the vehicle, at a facility or at his last position; `scenerules::ArrivalSnapDecide`,
  the guest, for 60 s): once the spawn has settled (1.5 s) and she can be placed (the placement gate), farther than 20 m
  from his fresh pose in her area she is placed beside him (`game::TeleportLocalPlayer`, place mode with its own ±2 m ground
  probe; riding: 3 m beside his vehicle, on foot: 1 m behind him); else a ray under her (`dev::GroundUnder`, z + 5 .. z - 60)
  that finds her more than 0.5 m inside the ground or more than 3 m over it puts her on it, once; done within 20 m of him
  (or after 60 s without a fresh pose of his). Logs: `[scene] arrival: landed beside the host's vehicle in East (area 100),
  8.3 s after her request: the snap watches her ...`, `[scene] arrival: placed beside the host's vehicle (...)`, `[scene]
  arrival: ground snap: ...`, `[scene] arrival: done (beside the host's vehicle) 3.0 s after the landing (within 20 m of the
  host: she is 10.4 m from the host; 0 snaps)`, and 3 s after a placement (1 s after a done without one) `[scene] arrival
  check (<kind>): she is 10.4 m from the host (10.3 m flat, dz -1.9; he rides) in area 100`. At start-up: `[scene] arrival
  points on: ... Frange follow off, the safe default: a banner only, she stays (frange_follow=0)`.
* **Frange** (area 700, the firing range; `session.ini frange_follow`, default 0, the safe default; the launcher does not write
  it): with 0 the host in Frange is **not followed** (`FollowOut::not_followed`): she stays where she is, gets one native
  info-log line "<host> is in Frange (the firing range): you stay here" (the section banner, `SectionHoldOut::stay`) and is
  never held. `[scene] section follow: the host is in Frange (area 700): not followed (Frange is not followed (frange_follow=0,
  the safe default: no stuck-free entry is proven)); she stays in area N, a banner only (no hold)`. With 1 she follows him in
  as into any section, landing at the game's own `firing_entrance_start` (`ds/mission/frange_mission/frange_mission_locator`,
  1455.38 1638.94 182.00, turned +90 degrees); not proven stuck-free. Seed scenario `two-games-frange-follow` (not run).
* Proof (round 41): `20261204-164442-two-games-region-follow-ft` PASS (76 steps, complete-100): A, the facility (the host's
  pose taken as not fresh by `scene 11 120 1`): she landed at Capital Knot City 8.6 s after her request, 3.9 m from the host
  (`arrival check ... 3.8 m`); B, the host in a truck driving off in the East: she landed beside his vehicle 8.3 s after her
  request, 10.4 m from him (he still rode), no `section hold on` and no `guest held` line in her log; saves unchanged, 0
  game-server writes, stats guard ok. The snap's to-host and ground placements are unit-tested only (both runs landed within
  20 m on the ground).
* Round 40: each "banner" in this section is now **one info-log line** when the situation starts (and one at its end
  where useful); no box, no live seconds (the countdowns stay in the log and the F9 menu). The log lines keep the word
  "banner" (`banner only`), which scenarios wait for.
* **The hold** (host_save=1, section_hold=1): while the follow runs the guest is not held, a banner only ("<host> is in the
  Beach: you follow them in", "<host> is back in the open world: you follow them out", "<host> is in the East: you follow
  them there"). It is held only while the follow waits (it cannot run) for a reason other than this game's own Sam, never for
  more than 10 min; while it waits for this game's Sam (a vehicle, a menu) it is a banner only, the input free. With
  `section_follow_area=0` a non-flashback section is the round 32 hold ("...: you join at their next save there", until that
  save's load puts it there; held while it is still in a section the host has left, until the host's next save). Held
  through a whole section with no save inside: a 10 s countdown after its end, then free (the host's exit save follows).
  The host's Game Over and Knot Space hold the guest only inside a linear section (the host's, or one she is still in: there
  the section's own rules and the host's retry inside it decide where she goes); round 38 (M4 G33): in the open world they
  are a banner only ("<host> is in Knot Space", "<host>'s game is over"; `[scene] host Knot Space: banner only (the host is
  in the open world (a banner only: the input stays free))`), since her game is not paused behind a hold (replayed rounds,
  BTs and timefall hurt a held Sam) and the host's retry load or next save brings her along anyway. The staff roll still
  holds; Subspace and a boss battle are a banner. Never at the title, in a load or for more than 10 min; the host is never
  held. Proof: `two-games-host-down-banner` (the host's AREA carries a fake Knot Space, then Game Over, by `scene 8`; the
  guest walks by pad while the banner shows, no hold line). Review fix: that run sends no CUT, and a real host death plays
  cutscenes (his death's and his wake-up's, kind 1, the GUID zero at first) that held her through the cutscene hold (run
  20261204-025829). Now every host cutscene while her tracker of his down is on (his AREA's Knot Space / Game Over until he
  is back, latched to the cutscene's end) is a banner only outside a linear section: `[scene] host cutscene kind 1 (guid
  ...): banner only (the host is down in the open world)`. Proven by the real-death run
  `20261204-035230-two-games-enemy-camp-host-death` (PASS): his death's cutscene (81.1 s) and his wake-up's (104.6 s) both
  `banner only (the host is down in the open world)`, no `guest held` line in her log.
* **Cutscene holds** (round 38, M4 G33): a host cutscene the guest cannot follow (not linked, no cut follow) holds her at most
  `cutscene_hold_max_s` (default 60; 0, or 10..600; 0: only the 10 min cap), then she keeps playing ("<host> is in a
  cutscene: you keep playing"); round 40: her info log gets one line when the hold starts ("<host> is in a cutscene: you
  wait until it ends (at most N s)", the fixed cap) and one at its end ("<host>'s cutscene is over: you go on"); the live
  count ("12 s; you go on in 48 s") is in the log and the F9 menu only, whose header offers **Keep playing** (frees her at once, for that cutscene). Lines:
  `[scene] cutscene hold: at most 60 s behind a host cutscene ...`, `[scene] guest released during the host's cutscene (Keep
  playing (cutscene_hold_max_s)|Keep playing (the player's choice), held N s)`, `[scene] Keep playing chosen (the F9
  menu|scene 9) after N s held: ...`. Only built and unit-tested: no hidden run holds the guest behind a real uncatalogued
  host cutscene yet.
* An area entered by the follow runs the host's mission on the host only until the host's next save there (the guest's game
  has the area, not the mission's scripted events). Unproven: Frange and the nightmares (700, 1100, 1200, 1400) have no
  arrival point, so the follow there needs the host's fresh pose on foot.
* **host_save=0**: an info-log line only (cosmetic: no hold, no input block, no loads, no area follow).
* Tests: `two-games-section-follow` (an area jump stands in for the section: it enters WW1 without its mission): the guest
  follows in and back out by the area change, a host save in WW1 is refused, the exit save's story follow.
  `two-games-section-follow-beach`: the same into the Beach and back, then the exit save's story follow.
  `two-games-region-follow`: Central -> East and back, at the host's position.

### Cutscenes together (round 33 S3)

The guest plays the host's cutscene in its own game, the same cutscene at the same moment, instead of waiting behind it.
`cut_follow=1` (default; needs `host_save=1` and `cutscene_sync=1`; `0`: the guest waits behind the host's cutscene with the
banner, the round 32 hold). Details, the wire and every log line: docs/real-partner-body.md section 47.

* **The host** (`cut_follow.cpp`): two detours, byte-checked at start-up (a mismatch turns the host's side off, logged):
  DSNotifyStartSequence `0x1433CA200` and the sequence network's Start `0x1424E8520`. A network start (an idle network
  started, the mission's way), the mission's own play fact set (the host's play fact watch, below) or story_cut's play fact
  names the network; every start is stamped when it happens. When the
  host's own cutscene then begins, the host sends SCN1 CUTPLAN {its cut number, how it started (the play fact or an idle
  start), its area, the network's GUID, the play fact's GUID, its Sam's position} to a guest whose SCN1 HELLO takes it, for
  the start that names it (`scenerules::PickPlanStart`, review fix): only a catalogued demo scene's root network (the demo
  list's network column, `storycat::FindDemoNet`; any other network, an ambient or gameplay one, is never sent); a play fact
  start up to 10 s before the begin wins over idle starts; an idle start counts only up to 2 s before it (2 s after) and only
  while its network still runs; two different catalogued networks started at the begin, or the host's Sam not read: no plan.
  `[scene] cut follow: host started network <guid> (play fact <guid>|idle start) cut #N: CUTPLAN sent; demo scene
  cs02_s00850 (row 16); root ...; ...`, or `[scene] cut follow: host cutscene #N (root ...): no CUTPLAN: <why> (...)`.
* **The guest** (role guest of a running session), on CUTPLAN: a network that is not a catalogued demo scene's is held at
  once. When it is in the world in the host's area and plays no cutscene of its own (an area change, the section follow, a
  load of the host's save: it waits), it reads its own registry first (`storyjump::FollowCutsceneHere`, read only; review
  fix: nothing moves Sam for a plan it cannot take). The network here and startable: it starts the same network the same
  way (`storyjump::FollowCutscene`, no dev-tools tier gate, story_jump's world gate and byte checks): a network in its wait
  loop gets the host's play fact (put back 1 s after the network leaves its wait node; a fact in the guest's sandboxed
  save, allowed); an idle network gets DSNotifyStartSequence and its Start. `[scene] cut follow: this game starts the same
  network <guid> (<how>): <result>`. Here but not startable (it runs, it has played, its wait loop without a play fact):
  held. Not here: when its scene is in this world (`storyjump::FollowCutsceneScene`) and Sam is outside its radius (at least
  40 m), Sam is teleported once to the ground at the scene's origin (snap to ground; never to the host's in-cutscene Sam)
  for it to stream in: `[scene] cut follow: teleported to the ground at the scene of the host's cutscene (...): ok`; its scene
  not in this world: held. Not startable within 3 s (of the plan, or of the teleport): the guest waits behind the host's
  cutscene as before (the banner, the hold), `[scene] cut follow: held: <reason>`. A followed run's watch (its play fact
  back, its end) goes on even when the next plan replaces it or is held.
* **Together**: both games then play the same root sequence and are linked (`[scene] linked (guid ...)`; a followed
  cutscene links within 30 s, not 5 s): only the host skips (its skip skips the guest's copy, round 32 C), either player's
  pause pauses both. A guest more than 30 frames behind the host's frame is logged only (at most every 10 s): `[scene] cut
  follow: N frames behind the host (frame F0, host F1): no catch-up (no frame seek is known)`. Review fix: the sequence
  seek-all `0x1424AE820` is no frame seek (decompiled: it runs each event track's `+0x80` at a frame and recurses into the
  child sequences; nothing writes the playhead `+0x378`; the game calls it only from its two skip paths), so it is not called.
* **The end**: the guest stays where its cutscene leaves it; the host's next save (story follow) and the teleport to the host
  bring it back. `[scene] cut follow: the followed cutscene is over here (host cut #N; at most F frames behind the host; K OTGC
  write requests while it ran); this game stays where it ended` (the online gate's count when it is in; else `OTGC write
  requests not counted (the online gate is not in)`). Unverified: whether the guest's copy of the mission's graph builds a
  game-server write (mission progress) or a Steam stat; the hidden runs' supervisor fails a run on `game_server_writes`,
  so `two-games-cutscene-follow` / `two-games-section-follow-beach` must show 0 on the guest before this is trusted.
* **The boss fights' cutscenes are never followed** (round 35 puppet phase 2; every boss mode): a CUTPLAN whose catalogue row
  belongs to mission 615, 20615 or 20610 (the Higgs fights: `cs07_00800`, `cs07_00850`, `cs07_00900`; `scenerules::BossFightCutMission`
  reads the play name's mission, unit-tested) is refused on the guest after the cut follow gate: `[scene] cut follow: held:
  refused: <name> is mission <id>'s boss-fight cutscene (never followed on the guest) (...)`, and `storyjump::FollowCutscene`
  refuses it too (`[story] cut follow refused: ...`). She waits behind the host's cutscene as before (the banner, the hold); her
  world never plays the fight's mission content (docs/enemy-sync.md section 33 "Phase 2"). Test: `two-games-boss-puppet-intro`
  (the host plays row 36 `cs07_00800`; the guest's hold is required, her cut follow start / teleport never).
* **The mission's own play facts** (most story cutscenes: the mission sets the network's play fact, with no network Start, so
  the detours never see it): the host reads, 4 times a second, the play fact of every registered instance of a catalogued demo
  network that has one (`storyjump::HostWatchPlayFacts`, read only: the resource GUID first, then the FactDatabase bool get).
  A 0 -> 1 while the network waits in its loop (started, busy) is the mission's start: `[story] play fact watch: NAME (row
  R): the mission set its play fact F (0 -> 1); its network leaves its wait loop`, reported as a play fact start (the plan
  above). An instance first seen with its fact already true has played (recorded, no start). The fact set and dropped again
  within 250 ms would be missed: that cutscene is then not followed (`no CUTPLAN`), and the guest waits behind it as before.
  The test: `story_cut 1 row 1` sets the play fact as a mission does, not reported (`two-games-cutscene-follow-mission`).
* An older build (no `kCapCutPlan` in its HELLO) is never sent CUTPLAN; one that gets it anyway counts it as a bad SCN1
  message. **host_save=0**: off.
* Tests: `two-games-cutscene-follow` (story point 13: the host's `story_cut 5 16` then `story_cut 1 16` with the guest
  teleported to it; the guest starts the same network by its play fact; linked; the host's skip ends both; `story_cut 3`).
* **A late demo** (GitHub issue #2, part A; no wire change): an in-game cutscene that runs straight into its demo (the
  prologue's rain: "wait out the rain over there", kind 2, then the demo `cs00_s00200`, kind 1) is ONE cut for the presence
  (the cut number counts only kind 0 -> non-zero, and the hand-over gap is under 300 ms). The host decides once, 2 s after the
  cut's begin, and the demo's play fact rises seconds later (8.9 s in the report), so before this no CUTPLAN went out and each
  player had to trigger their own copy. The host now opens the decision again (`scenerules::PlanReopen`, unit-tested with the
  report's timings): (a) a demo segment begins (a kind change into kind 1 inside the running cut: `scene::CutSync::seg_no`;
  never a root GUID change, which churns inside one demo), the plan's window then starts at the segment; (b) a catalogued
  play fact start stamped after the decision, the window at the fact; (c) one retry of a plan whose CUTPLAN the link refused.
  At most once per segment, and never once a plan went out for the cut (a chained second demo stays the guest's own).
  `[scene] cut follow: host cut #N re-opened (a demo segment began K s after the cut | a catalogued play fact start came K s
  after the decision | the last CUTPLAN was not sent; one retry)`, then the usual `host started network ... CUTPLAN sent`.
* **Her own trigger waits for the host** (GitHub issue #2, part B, phase 1; `cut_relay=1`, the default, with `cut_follow`;
  `cut_relay_wait_s=120`, 0..600, 0: no timeout; the launcher writes neither key, the defaults apply): before this, a
  cutscene the guest's own mission started reached the host only as a banner; she played it alone and the host later played
  his own copy. Now the guest watches the play facts of her catalogued demo networks too (the host's 4 Hz watch,
  `storyjump::GuestWatchPlayFacts`) and publishes the "armed" ones (the fact reads 0 while its network waits in its loop; no
  boss-fight row). A MinHook detour on the FactDatabase bool set `0x141AFD260` (the callee, so all of its 79 callers pass it;
  byte-checked with story_jump's prologue signature, its play fact step on, else `[scene] cut relay off (guest): ...`) keeps
  back her mission's set of an armed fact to 1 (the mission graph's Global set node at `0x1426168F1` is one caller): the fact
  stays 0, the network keeps waiting. The detour calls no FactDatabase function (it can run inside another set's listener):
  it compares the fact pointer against the published table (atomics), then the 16 bytes of the context GUID the caller
  passes (the callee reads them anyway) against the Global GUID read at install, and fills one slot; a set into another
  store (the mission scene's or the goals' context) passes. The context is compared by value because callers pass copies of
  the Global GUID on their stack: run `20261207-094552` kept the caller's pointer, replayed through it 32 s later and the
  fact still read 0; run `20261207-095026` compared the pointer with the static GUID and held nothing. The mod's own sets
  (story_jump's `CallBoolSet`, marked per thread) pass. She sends SCN1 CUTASK and the info log shows "Waiting for your
  partner to reach this cutscene": `[scene] cut relay: her mission set the play fact of <name> (row R): held here; CUTASK #n
  sent to the host`. The host answers SCN1 CUTANS from a read-only probe of his registry (`storyjump::FollowCutsceneHere`):
  wait (his copy waits for his own trigger or is not streamed in: he leads) or refused (his copy runs or has played, another
  area, a boss-fight row, not catalogued, his side off), and his info log shows "Your partner is waiting at a cutscene":
  `[scene] cut relay: the guest waits at <name> (row R) D m away: her trigger held (your copy: present|absent|never; reply
  wait|refused: <why>); <probe>`. **Nothing is written to the host's save, and her CUTASK never starts his copy**: his copy
  starts only by his own trigger (his Sam is moved only by the pull below, which puts him at her trigger so that his own
  trigger fires) (a host-side start at her request is phase 2, not built: the probe's present/absent says whether his
  network is armed before his mission reaches it). When he walks in, part A sends his CUTPLAN; on the guest the plan for
  the held network passes her own in-game cutscene (the follow gate's "a cutscene of its own" and story_jump's world gate
  cutscene step are skipped for it) and `storyjump::FollowCutscene` makes her mission's own call (`storyjump::MakeHeldSet`:
  the saved db and fact with the static Global GUID, through the detour's trampoline; the fact is read back, and if it still
  reads 0 the mod's own Global set is made too; nothing put back after it): `[story] cut follow: her held play fact set made
  (the Global context[; it read 0 after it, so the mod's own Global set was made too]): the fact read B before, A after; ...`, `[scene] cut follow: this game starts the same network
  <guid> (her held play fact set released at the host's plan): her mission's set made; watching`, then linked as any
  followed cutscene. Released alone (the set made now): the host refused, `cut_relay_wait_s` passed, the link went down, the
  host is down or in another area, or the host's plan for it could not start here: `[scene] cut relay: released: <why>; she
  plays <name> (row R) alone (her mission's play fact set made now; the fact read B before, A after)`. Dropped (never made): her world changed under it (a
  load), the host's save is on its way, the session ended: `[scene] cut relay: dropped: <why> (...)`. The hold gate's
  changes: `[scene] cut relay: her own demo triggers are held for the host|play alone (<why>)`. Only play fact starts are
  held (most story cutscenes); an idle-start network of hers is not. Her in-game cutscene before the demo is her game's own
  and may stay on screen while she waits. The capability: caps2 bit 31 `kCap2CutRelay` (bit 30 is kept for another fix of
  this release; the CAPS message's second u32 cannot carry caps: an older decoder refuses the whole message when it is not 0);
  an older host never gets CUTASK (she plays her trigger alone, as before). Tests: `two-games-cutscene-follow-prologue` (A),
  `two-games-cutscene-relay-guest-first` (B, with `cut_pull=0`), `two-games-cutscene-pull-guest-first` (B with the pull), on
  the story pack's point 15 (`prologue-rain`), ctest `st_scene_rules_tests` (`TestPlanReopen`, `TestCutRelayWire`,
  `TestCutRelayRules`, `TestCutPull`, `TestCutRelayLead`).
* **Status (GitHub issue #2):** built and unit-tested; partly proven in hidden runs. The trigger is a walk-in at the rain
  shelter (place `prologue-rain-cargo`): a `goto` there alone starts nothing (`20261207-093236`), two 1.5 s walks forward do.
  A, run `20261207-093814` (FAIL at the guest's start): the host's cut #1 (kind 2) got `no CUTPLAN` at 2 s, then `re-opened
  (a demo segment began 5.6 s after the cut)`, the play fact watch saw the mission's set and `CUTPLAN sent; demo scene
  cs00_s00200`; the guest took the plan and was teleported 119 m to the scene, but held: `network 37abf773-... is not in this
  game's registry (3 networks)`. Her mission makes that network only when she walks into her own trigger, so a guest who has
  not reached the shelter cannot join the host's copy (not fixed: it needs her mission's trigger, phase 2 or a scripted
  walk-in). B, runs `20261207-094126` and `-094552` (FAIL at `linked`): her walk-in's set was held, CUTASK #1 sent, the host
  answered `wait (his copy: absent): his copy is not played yet: he leads` with one info-log line and nothing written; when
  he walked in, his re-opened plan released her held set, but the replay read `0 before, 0 after` and her network never left
  its wait loop (20 s). Run `20261207-095026` (FAIL: nothing held, she played her demo alone) showed the context pointer
  cause. With the value compare and `MakeHeldSet`, B is proven: run `20261207-110514` (PASS): held, CUTASK #1, the host's
  `wait`, his walk-in and plan, then `her held play fact set made (the Global context): the fact read 0 before, 1 after`,
  `linked` on both, and the host's skip reached her (`skipped here too`). cs00_s00200 runs straight on into the prologue's
  next demo (cut #2 on both; run `20261207-105753` waited for "the followed cutscene is over" and her Order 1 node, which
  come only after that chain). The host's probe read
  `absent` (his copy is not in his registry before his own walk-in), which is the answer phase 2 needs.
* **The pull (GitHub issue #2 part A, both roles; `cut_pull`, default 1):** "if host or guest enters a cutscene the other
  player needs to see it as well". A story cutscene's trigger is a walk-in volume, and a game makes its copy of the scene
  only when its own Sam walks in (run `20261207-093814` above). So when the partner's cut begins (SCN1 cut state: kind 2,
  an in-game cutscene, the lead-in of every story demo) and this game plays none, this game's Sam is placed
  (`TeleportMode::place`, the probe's ground ray) at the partner's pose at the begin, `cut_pull_lead_m` (0.75 m) on along
  his heading (his move over the last second, else his facing), facing the same way, and this game's own trigger fires
  its own copy: `[scene] cut pull: the host's|guest's cut #N (kind 2) began at X Y Z, heading HX HY (...): its trigger place
  X Y Z`, `...: teleported to its trigger place (... D m from here ...)`, the info-log line "Joining your partner's
  cutscene", then `...: this game's own trigger fired at its place: cut #N kind 2 after T s`. If no cut of its own begins
  within `cut_pull_fire_s` (5 s), Sam is put back where he was (`...: back at ...`). The demo that follows is linked as
  before: the host's CUTPLAN on his re-opened decision, and on the guest her mission's held play fact set is made at his
  plan (3a: when his plan is already here, at once, `the host's plan for it (his cut #N, T s old) is here: made into his
  plan at once (no CUTASK)`; when the pull put her into his running cut, `held here for the host's plan (the pull put her
  into his cut #N: he leads; no CUTASK)`). The host sends at most one plan per network per cut (3e: a later play fact
  start of a planned network does not re-open the decision). The gate (`scenerules::CutPullGate`): not when the partner's
  cut follows this game's own (the pulled game's copy begins a moment later and must not pull back), a kind 1 cut (no
  lead-in) only by its runtime root (stage 3, "The kind 1 pull" below), a movie, either player down, in a boss fight or a private room, the two in
  different areas, this game in its own cut or holding a relayed set, carried, or the placement gate closed; it waits
  (up to 10 s from the partner's begin) for a known position, an area change, getting up or a placement gate, and ends when
  this game's world changes meanwhile (a load: `not for ...: this game's world changed while it waited`). A pull from
  farther than 300 m gets 10 s more to fire before Sam is put back (the scene streams in first). `cut_pull_max_m`
  (default 120 since GitHub issue #27; 0: no limit) caps the distance, and since that issue a transient refusal is given up
  after 4 s, a cutscene under `cut_short_s` pulls nobody and the move guard refuses any pull near a private room ("Fewer
  teleports (issue #27)"). The host also pulls on a CUTASK his probe answers `wait` (the fallback when her cut
  state does not reach him; it takes over a pull at her begin that is still waiting, for example for a menu, which would
  give up 10 s after her begin while her hold waits up to `cut_relay_wait_s`: `[scene] cut pull: the guest's cut #N: the
  pull for it is taken over by CUTASK #n`). The guest's follow teleport now uses place mode 4 m behind the host's trigger
  place (never the scene origin's snap, which could leave Sam in the air), and the teleport check flags a landing in the air.
  Review fixes: the host's "different areas" test has the guest's area too (`scenerules::CutPullPartnerArea`): a CUTASK's
  area, else her up DOWN's (DOWN below: an up DOWN now names her last readable area), else unknown (an older guest: no
  refusal for it, as before), so a host who changed area is never placed at her coordinates in his own area
  (`[scene] cut pull: not for the guest's cut #N: the partner is in another area`). A new link session (the partner's game
  restarted: its cut numbers start at 1 again) forgets the partner's cut state kept here (its pose trail, the cut a pull
  fired for, the guest's last plan; the counters stay): `[scene] cut pull: a new link session: the partner's cut state is
  forgotten (its cut numbers start again)`, ending a pull still waiting and putting Sam back from one that placed him.
* **Linking the two copies after a pull (GitHub issue #2 part B, `scenerules::CutAskVerdict` / `CutRelayRelease` /
  `CutRelayMerge` / `FollowedNets`):**
  - 3b, the host leads a network his own cut runs for. A CUTASK for a network whose plan he sent in this cut, whose start
    waits for his plan, or whose cut the pull put him into (his own copy's lead-in runs) is answered `wait` with the new
    CUTANS reason 6, never `refused (his copy runs)`: `[scene] cut relay: the guest waits at <name> (row R) ...: her trigger
    held (your copy: ...; reply wait: his copy runs for his own cutscene: he leads, his plan follows; <which>)`. No waiting
    line and no pull follow it (he is in his copy already). On the guest, `the host answers CUTASK #n: wait (...): his copy
    runs for his own cutscene: he leads, ...`; when his plan for it is already here, her set is made into it now (`... made
    into his plan at once (after the host's answer to CUTASK #n)`), else his plan takes the held set when it comes. 3a's plan
    window (`cut_follow_stream_s`) has no age limit while the plan's cut still runs on the host.
  - 3c, the hold waits for the host's running cut. Past `cut_relay_wait_s` the held set is kept while his CUT is fresh with a
    kind (same area), 60 s more at most: `[scene] cut relay: the host's cutscene runs (his cut #N): the hold of <name> is kept
    past cut_relay_wait_s (120 s), up to 60 s more`; then `released: the host did not reach it within cut_relay_wait_s and the
    extra time his cutscene got`. A pull late in her wait gives his lead-in (6.5 s to his plan in run `20261207-110514`) the
    time it needs.
  - 3d, a followed network is not made again. After she started a network with the host's plan (`this game starts the same
    network`), her own later set of its play fact in the same world (`coop::LocalWorldSerial`) is dropped, never made, and
    nothing is asked: `[scene] cut relay: dropped: she already watched it with the host in this world (her mission's play
    fact set of <name>, row R, is not made)`.
* **Status of the pull:** host-first proven. The probe (`cutscene-pull-probe`, run `20261207-152347`): a `goto` (place mode)
  to 199.56 170.73 at the rain shelter starts the trigger's in-game cutscene (the later optional steps were refused because
  that cutscene was running). Run `20261207-152803` (FAIL at step 3): pulled (105 m), her trigger fired after 0.1 s, but her
  mission's set came 1 s before his plan, so she sent CUTASK (linked all the same). With the "held for his plan, no CUTASK"
  branch, run `20261207-153649` (PASS, 84 steps): the host walks in, the guest at the spawn is pulled 105 m and her own
  trigger fires after 0.1 s, her set waits for his plan without CUTASK, `linked` on both, his skip reaches her; the host was
  not pulled back (`the partner's cutscene follows this game's own`); saves unchanged, 0 game server writes. Guest first
  (`two-games-cutscene-pull-guest-first`, part B): run `20261207-155138` (FAIL only at two optional steps that waited for the
  CUTASK order's lines) and run `20261207-155359` (PASS, 79 steps): the guest walks in, the host at the spawn is pulled 105 m
  at her kind 2 begin and his own trigger fires after 0.1 s; his lead-in was about 0.6 s shorter than hers, so his CUTPLAN
  came first and her set was made into it at once (3a, `his cut #1, 0.6 s old ... (no CUTASK)`): her wait was 0 s, both
  `linked` (about 30 frames, 0.5 s, apart), his skip reached her; saves unchanged, 0 game server writes. Phase 1 with the
  pull off (`two-games-cutscene-relay-guest-first`, now `ini cut_pull=0`): run `20261207-155533` (PASS): held, CUTASK #1,
  `wait (his copy: absent)`, his walk-in 32 s later, her held set released at his plan, `linked`, the skip. Not run yet: the
  CUTASK order after a pull (3b's `he leads`, unit-tested), the 3c extension, the 3d drop, the put-back, the far pull and
  the CUTASK-fallback pull.
  After the review fixes (the host's area gate from her up DOWN, the new-link reset, the release's forced cutscene rule)
  `two-games-cutscene-pull-guest-first` ran again: run `20261207-180955` (PASS, 79 steps): the host pulled 105 m at her
  kind 2 begin, his own trigger fired after 0.1 s, linked; saves unchanged, 0 game server writes. That proves the same-area
  pull still passes the gate; the refusal in another area, the new-link reset and the release alone are unit-tested or
  traced only, not run.

#### The cut roots (GitHub issue #2, stages 0 and 1: data and logs only)

Nothing in the sync changes yet. Stage 0 scanned the game's sequence networks (`tools/re/gen_story_catalogue.py --scan`,
[dev-tools.md](dev-tools.md) "The catalogue"): `tools/testenv/cut-roots.txt` names every runtime root a cut can carry (4,697,
with its class: story roots, mission helpers, deaths, private room, cut-ins, BB / radio, Knot Space / nightmare) and
`demo-scenes.txt` grew from 51 to 195 demo rows with their trigger kind, lead-in, chain and play-fact setter. Which classes
may ever be shared is one table rule (`storycat::RootClassShared`): story roots only; the generic terminal / delivery cut-ins
are the single switch `kCutinsShared` (false: per player, the main session's decision), deaths, Game Over, the Seam, Knot
Space, the private room and BB / codec stay per player. `tools/testenv/demo-review.txt` is the boss / private-room review.
Stage 1 logs, on both roles, `[scene] cut begin #N at x y z (kind K; area A)` and each root by name with its delay after the
begin, and a demo's Scene fields at its root (dev-tools.md). Proven (run `20261207-201510-cut-walkin-probe`, solo, story point
13): cs02_s00850 began by itself as kind 1 (no in-game kind 2 first) when Sam was placed over its trigger 692092d9 (by a
goto, not a walk), and its root `sqCs02S00850` was named 0 ms after the begin; the play fact read 1 at that tick and the
Scene was activated with no condition object. The generator found no strict H1 row (a walk-in with no lead-in whose play
fact only the mission graph sets, in points 10-15): cs02_s00850's play fact is set by the graph and its walk script
(`mixed`), so it is the fallback row. The begin's position (-273.6 441.4) was not the goto target (-200.3 355.4) but near the
network's entity (-276 425): it looks like the cutscene's start pose (Sam moved by the cut before its first tick).

#### The kind 1 pull (GitHub issue #2, stage 3: keys `cut_pull_kind1`, `cut_pull_root_ms`)

A story demo with no in-game lead-in begins as a kind 1 cut, and so does a death, the private room or a terminal cut-in.
v1.0.3 never pulled kind 1; a guest-first demo the hold did not catch then played on her side alone, and the host got only
the 5 s link window if he happened to trigger it too (no plan, no hold). Stage 3 pulls kind 1 by the cut's runtime root
(`[scene] cut #N root ...` above), looked up in the root table (`storycat::RootPull`). The gate
(`scenerules::CutPullGate`, kind 1 branch), in order:

1. `cut_pull_kind1=0`: no (v1.0.3).
2. No root yet: wait until `cut_pull_root_ms` (3000) after the partner's begin, then no. The root is the first non-zero root
   of that same partner cut number (`scenerules::PullRootTake`: roots go to 0 and change mid-cut), and the gate runs at once
   when it comes (`[scene] cut pull: the guest's cut #N (kind 1) has its root <guid>: <root text> (T ms after its begin)`).
3. Not in the root table: no.
4. A per-player class (`storycat::RootClassShared`): no. Deaths, Game Over, the Seam and Knot Space, the private room,
   BB / radio, a mission's helper sequences, and the generic terminal / delivery cut-ins (one switch, `kCutinsShared`). A
   story root whose demo row is reviewed `room` counts as the private room's (`storycat::RootClassOf`). A shared class that
   is not story (the cut-ins, should the switch be flipped) is never pulled either: `a shared cutscene that no trigger starts
   (only story demos are pulled)`; the switch then only lets them be followed or linked.
5. A story root whose demo row no walk-in volume or Scene activation starts, or a chained demo (it begins where the previous
   demo left Sam): no.
6. A mission beat (`storycat::DemoBeat`: a cs5x-cs7x demo of a mission folder with its own play fact, for example
   cs50_s01010, cs56_s50110-s50150, cs53_s12010, cs53_s00300-s00410, cs50_s56000-56020): with `cut_pull_beats=0`, no, on
   both sides (round 48's decision: the host's plan follows them, host first). With `cut_pull_beats=1` (the default since
   issue #2 extra D4, "Mission beats both ways" below) a beat goes on through the checks below like a main story cut. The
   host's fallback pull for her held CUTASK (v1.0.3) never refused a beat.
7. A boss-reviewed row: no. An unreviewed row: no.
8. Its mission not in progress here: no (unknown, for example a full summary, passes with one line).
9. This game played that root in this world already: no (its AlreadyPlaying fact is set; the pull would fire nothing). Known
   from `scenerules::PlayedRoots` (the newest 32 roots of its own cuts per world serial) and, after a load, from the follow's
   read-only registry probe on the row's network (`never`: it runs or has played here; logged once per cut as `...: this
   game's own copy of its network has run here already (...)`).
10. The guest, and the row is bound and followable (`cut_rows`): the host's plan leads it. His CUTPLAN for that cut came: no,
   `the host's plan leads it (a followable row)`. Not yet: wait up to `kCutPlanLateMs` + 1 s (3 s) after his begin,
   `the host's plan leads it (waiting for his CUTPLAN)`; none by then (his watch full, his start not seen, his relay or rows
   off): the pull goes on, and a plan that comes later meets it as below. The host pulls for her unheld kind 1 of any shared
   story row (a beat too with `cut_pull_beats=1`).

Then the shared checks as for kind 2. The place is the partner's pose strictly before the begin. The pull against the plan
(the guest, `scenerules::PullVsPlan`): a CUTPLAN for the very cut her pull placed her for waits up to 1 s (`kPullPlanWaitMs`)
for her own trigger (`CutFollowGate` waits meanwhile). After that the pull ends with no way back only once the follow has
taken Sam (it started her copy for that cut, or its run goes on): `...: the host's CUTPLAN for it came T s ago and no
trigger of her own fired: the follow owns Sam (the pull ends here, no way back)`. Until then (the follow still waits, for
example on an area change) the pull neither ends nor goes back; if the follow is then held (a boss row, not startable in
time), the pull's own watch runs again and puts her back when nothing of her own began. The landing check still runs while
the plan waits, but not after the follow's own teleport. A plan for a cut her own copy already plays linked, for the same
network her linked root belongs to, is dropped quietly: `the host's plan for his cut #N names <row>, which this game already
plays linked with his (its own copy): nothing to start` (before stage 3 that ended as `held: not startable within 3 s: this
game plays a cutscene of its own`); a plan for another network of that cut takes the normal path.

The kind 2 pull (an in-game lead-in) is still made at once, before its root is known. When a root of that cut then comes and
its class is per player (a death's, the private room's, a generic cut-in's, BB / radio, Knot Space:
`storycat::RootVetoesKind2`), the pull is not for it: one still gating ends (`not for ...: <class reason> (its root)`), one
that placed Sam goes back (`...: its root is <class reason>: back where she was`). A story, mission or unknown root, or none,
keeps the pull.

The follow's teleport to a scene that is not streamed in also needs the row's mission in progress here
(`scenerules::CutFollowNext`, `mission`): otherwise `held: the network is not here and its mission is not in progress here
(no teleport)`, and she is not moved (the Scene would never start its network). Unknown (a full summary) teleports as
before.

Runs (cs02_s00850, row 16, story point 13; a `dev_goto` from the spawn to its walk-in place -215.7 375.1 begins it once
the scene has streamed in, about 1.4 s later):

* H2 `20261207-210835-two-games-cutscene-pull-kind1` (`ini cut_rows=0`, guest first): her kind 1 began, its root reached
  the host 45 ms after her begin and he was teleported in the same tick (942 m), his own trigger fired 1.2 s later, linked
  on both (his begin 1.3 s after hers), and his skip reached her. Earlier tries: `205935` (the guest's game never started,
  an environment stall) and `210510` (the scenario's own goto began the demo; the pull itself worked the same).
* H3 (a) `20261207-211309-two-games-cutscene-relay-kind1` (default keys, guest first): her trigger was NOT held although the
  row is armed. Her kind 1 began 30 ms before her play fact watch saw the set and the bool set detour never saw it (the
  row's setter is `mixed`: the graph and its walk script). So the host pulled for her unheld kind 1, linked, and his CUTPLAN
  found her copy linked (`already plays linked`). Run `211007` was the same, before that line existed (`held: ...`).
* H3 (b) `20261207-211632-two-games-cutscene-follow-kind1` (default keys, host first, the guest 942 m away): her kind 1
  pull deferred (`the host's plan leads it`), his CUTPLAN 0.17 s after his begin, her follow's teleport 4 m behind his
  trigger place, her own trigger there began her copy 1.4 s later, linked, no way back. Run `211444` failed only on the
  scenario's expectation of the follow's own start.
* H4 `20261207-211757-two-games-cutscene-pull-guest-first` (the prologue, run `20261207-180955`'s scenario): passes as before.

The pull against the plan is unit-tested only: with no lead-in the guest pulls for a followable row only when no CUTPLAN
of the host's came within 3 s of his begin, and for a lead-in demo her own trigger fired within 0.1-1.3 s of every pull so
far.

#### More followable demo rows (GitHub issue #2, stage 2: key `cut_rows`)

The cut follow (the host's plan, the guest's follow, her held trigger and the host's CUTASK answer) binds the rows the key
`cut_rows` names (both roles; not written by the launcher). A row is followable when it is a story row of a mission folder
with its Scene GUID and its play fact, reviewed not a boss fight's nor the private room's (126 of the 195; 44 of them are
hand-kept). `3` (default): every followable row whatever its setter (142 rows bound). `2`: the hand-kept story rows as v1.0.3 bound them (46: the 44 and the two without a Scene GUID,
cs02_s03610 and cs03_s00150, which the follow starts when her network is here and holds otherwise, as in v1.0.3), the
scanned followable rows whose play fact only the mission's own graph references (setter `graph`: the corrected plan's rule,
because the follow sets that play fact itself), plus the 14 rows reviewed a boss fight's, which are bound only so that the
guest's refusal names them (3 binds them too). The default became 3 after run `20261207-220921-two-games-cutscene-follow-rows3`
(docs/hidden-testing.md): her follow set the script-set play fact of cs02_s01910 (row 59) in her world, the network played,
her own mission went on to row 48 by itself and both linked, her story was unchanged after it. Her world is a throwaway copy
of the host's save (wiped at each session start, her own saves refused), so a fact the follow sets there is not kept; only
breakage in the session would count, and none was seen. A plan for the next network of a cut she follows that starts nothing
(her own copy plays it) keeps watching the followed run's end (its end diff and wide lock). `1`: the 51 hand-kept rows, as v1.0.3.
`0`: none (no cutscene is planned or held). A scanned row the default does not bind is still shared by the kind 1 pull when
a trigger starts it. The boss refusal now reads the review's boss column instead of the play fact's name (the two agree on
every hand-kept row). The host's play fact watch keeps one entry per network
instance and row, so a network that holds two rows (37abf773: cs00_s00200 and then cs00_s00220 in the same cut, with
`cut_rows=3`) has both play facts watched and planned (one plan per row per cut; the guest ignores the second plan of a
network she already follows, so no second row of a network may be armable: `tests/story_rules_tests.cpp` checks it). A row
whose play fact is not found in its network instance is remembered as such (not walked again each pass) until the instance
goes.
Her armed table only takes a scanned row whose play fact is referenced by nothing but its mission's graph (the hold is proven
only there); the hand-kept rows are armed as in v1.0.3. The watch holds up to 96 entries and the armed table 64 facts; a
full table is logged once. Proven for a script-set row (above); not yet in a run: a network-set or persistent (`ldfp_`)
scanned row.

#### Stage 0 catalogue columns (GitHub issue #2 r5, stage 0: `cut_rows=4`)

Data only: no new behaviour runs from it at the default `cut_rows=3`. `python -I tools/re/gen_story_catalogue.py --scan`
(scan cache version 2: the Scene condition fields, the condition resources, the graph constants' facts and the pause events)
writes four new columns into `tools/testenv/demo-scenes.txt` (20 columns now), pairs more roots in `cut-roots.txt` and writes
`tools/testenv/mirror-facts.txt`; `--check` holds every expected value below (`STAGE 0 CHECK PASSED`).

* **room_parent** (`DemoRow::room_parent`): the row's Scene sits under the private room's `scn_private_room_instances`
  (822c90bd-3048-b843-9196-d5807b6c5ca8). 12 rows: 6, 14, 15, 17, 18, 25, 26, 28, 101, 119, 126, 187.
* **force_safe** (`DemoRow::force_safe`, 80 rows): a story row of a mission, not a boss fight's, not death / knot space, not
  room_parent, no `DSDispResultGraphServiceFromSequenceEventResource` / `KJPFactPauseSequenceEventResource` in its own network,
  no other catalogued network with a trigger area (or a walk-in of another cut) in its Scene, and no ancestor Scene condition
  that reads a T fact (private room, terminal, `is_in_` / `is_near`, `check_mission_scene_active`) unless that ancestor is the
  allowed parent. The terminal rows 87-89 and the rows in the sensor-effect Scene (103-106, 109, 110) are not force-safe.
* **allowed_parent** (`DemoRow::allowed_parent`): only `sq_cs03_s00100_parent` (9d94444c-a5a5-4343-be5f-b1b9dcc36c13), for
  rows 22 and 23.
* **since** (`DemoRow::since`): the `cut_rows` level a row's stage 0 data counts from. 4 for the rows whose Scene GUID came
  from the stage 0 scan (20 cs02_s03610, 24 cs03_s00150, 64 cs76_s00420, 110 cs06_s00900 (the Scene it shares with row 109),
  133 cs08_s01000), the review class I rows reviewed `ok4` / `boss4` in `demo-review.txt` (110, 112, 113, 118, 120, 126,
  149-151, 164-166, 187) and the two X2 rows appended at the end: 195 cs76_s02450 (network cca2f852, a result screen, ok4)
  and 196 cs07_s00500 (network 38a5b1eb, boss4: it spawns the Titan catcher). `storycat::DemoSceneAt(d, rows)` gives no
  Scene below `since`, so `cut_rows` 1-3 bind and arm exactly the rows they did before stage 0 (`tests/story_rules_tests.cpp`
  compares them with the pre-stage-0 sets). Row 63 (cs53_s12010) has no Scene in the data; the scan leaves it at zero.
* **X1 sub-roots**: a root network whose core has catalogued rows but no row of its own now maps to that core's first row in
  `kRoots` (e.g. `sqCs07S00490` -> cs07_s00500, `sqCs76S02450_Sequence` -> cs76_s02450).
* **The mirror allow-list** (`tools/testenv/mirror-facts.txt`, `storycat::kMirrorFacts` / `kMFactOwners` / `kMFactReaders`,
  `kMirrorListCrc` 0x4917CE1B; the crc is zlib crc32 over each fact's 16 GUID bytes and its kind byte): 153 Global bool / int
  facts read by a story row's Scene or network, class C (a condition: 21), P (progress: 40), F (a done / played flag: 91), G
  (an int gate: 1), each with its owner rows and `rising` (every class but C mirrors only upward). Left out: the play facts
  (21), the facts a network's own BooleanFactNode writes (12, among them the prologue `ldf_00010_Cs00S00110..400_AlreadyPlaying`),
  the T facts (12), debug (1) and difficulty facts (0), facts no story row reads (32) and the facts a boss row's Scene reads (6:
  `ldfp_00130_success`, `ldfp_00640_progress`, `ldfp_00650_progress`, `ldfp_00650_demo_play_count`, `ldfp_00640_cleared_bt150`
  and an `ldfp_00610_` fact). Nothing reads the list yet (stage 4 does, behind its own key).
* **`cut_rows=4`** (`storycat::CutRows::kRowsReviewed`; config clamps to 0..4, the default stays 3: stage 8 could not prove the rows, see "Stage 8: the cut_rows=4 rows"): binds the
  `since` 4 rows as well, and a story X2 row reviewed ok with its own network and a trigger area starts by itself
  (`DemoSelfStart`).

Hidden run: `20261207-233910-story-cut-census` (docs/hidden-testing.md): at points 11-13 82 of the 83 known scenes are rows
whose Scene GUID did not change, and the new row 195's Scene resolves (loaded; activated at point 13).

#### Scene conditions: the stage 1 probe (GitHub issue #2 r5, stage 1: dev ops only, no ini key)

Read-only resolver and dev ops that decide between the two routes for a cutscene whose Scene is not active in the guest's
world: R1, the fact mirror (her game sets the Global facts the Scene's conditions read, and the game re-evaluates them
itself), and R2, the override (the Scene's condition-cache bytes written and `SetForcedActivation`, restored at the cut's end).
Nothing runs on its own: `story_cut 6` / `7` and `story_fact` are dev ops (docs/dev-tools.md "Scene conditions and the force").
The pure part is `native/mod/cut_mirror_rules.hpp` (`st::cutmirror`: the Scene field parse, the relation, UpdateActivation's
prediction, the condition walk, `SceneForceGate`, the write plan, `MirrorVerdict`; `tests/cut_mirror_rules_tests.cpp`, 121
checks), the game side `native/mod/cut_mirror.{hpp,cpp}` (the scene array read, the condition walk through `mem::Read`, the
allow-list's fact pointers by GUID, ancestors that must be array members, the predicted flips of the forced Scene's
descendants).

* **The Scene's activation** (decompiled, UpdateActivation `0x14241C790`): started (`+0x29A`) and enabled (`+0x298`) and
  forced (`+0x330`) not 2 and (no streaming condition `+0x258`, or its cache `+0x260`) and the relation (`+0x250`: And `+0x270`
  && `+0x271`, Or `+0x270 || +0x271`, Override `+0x270`; `+0x29B` short-circuits it true) and the parent's `+0x29C`; then the
  children. `+0x270` caches the instance condition `+0x268`, `+0x271` the resource's ActivateCondition (`+0x118`). The force
  facts `+0x370` / `+0x378` set ForceUnload / ForceDeactivate (`+0x39C` / `+0x39D`).
* **Conditions** are walked by exact vtable: a graph (its program's nodes, up to 64), bool / int leaves, And / Or lists (up to
  16, depth 4); an enum node is skipped (`not evaluable here`). Facts are Global BooleanFact / IntegerFact objects, named and
  indexed through `mirror-facts.txt`.
* **R1 holds** (run `20261208-001502-two-games-cut-conditions-probe`): at point 13 the guest's `story_fact 1 33 1`
  (`ldfp_00060_Cs02S01300_end`, row 40 cs50_s01010's gate, its streaming and resource conditions) moved all three of her
  row 40 Scene copies from caches `0 1 0` and activated 0 to caches `1 1 1` and activated 1 within 0.1 s, by the game's own
  path; the prediction matched. Her row 18 cs02_s01250's `+0x271` went 0 -> 1 as well (it stays inactive: its parent is the
  private room's Scene). Both worlds resolved the same: 877 scenes, 949 conditions, 283 distinct facts, 63 of the 153
  allow-list facts. So R1 is the main route (stage 4) and R2 covers the rest (stage 5).
* **R2 holds** (run `20261208-003446-story-cut-force`, solo, point 13): row 44 cs56_s50120 and row 40 cs50_s01010, both
  present and inactive, were forced active (`+0x260 0->1, +0x271 0->1; SetForcedActivation ok`), their network spawned 0.3 s
  later, story_cut 1's play fact path played them (row 40 a real cutscene, gs `0x40`, frames 0..1054) and both ended by
  AutoDestroy; then `caches restored (2 of 2 bytes put back, 0 left as the game set them)` and the forced state back to 0.
  No re-assert was needed.
* **Copies (critic C3)**: a GUID can have several real Scene objects (row 40: three distinct copies at three places, all
  moved by the one fact). The force writes only the one copy within streaming reach and refuses when more than one is.
* **Refusals**: rows 17 and 18 sit under the private room (`room_parent`): the mirror never, the force refuses. Row 62
  cs02_s03600 is present and inactive at point 13 (4 of its 5 condition facts on the allow-list: `partly`), but its place cannot
  be stood on there (story_cut 5 lands 536 m above its origin, out of reach, and the force refused with no byte written; a goto
  to the ground over its origin dropped Sam to his death twice): R2 on row 62 is not verified.
* Not answered by stage 1: the X2 rows' `_after` networks are not rows, so `story_cut 6` cannot probe them.

#### The activation gate and the put-back (GitHub issue #2 r5, stage 2: keys `cut_active_gate`, `cut_follow_back`)

Read-only safety gates on the follow and the pull (`scenerules::CutFollowNext`, `CutPullGate` / `PullSceneWhy`,
`CutFollowBack`; `tests/scene_rules_tests.cpp` `TestActiveGate`). No game address is new: the Scene's `+0x29C` is read in the
stage 1 structural read of each copy (`cutmirror::ScenesOfGuid` + `ReadFields`, ReadProcessMemory), only while the scene
fields' and the census' byte checks hold (`kFSceneFields`, `kFCensus`); the first inactive ancestor's name needs the condition
walk's checks too (`kFCond`). `storyjump::FollowCutsceneScene(..., &act)` / `RowSceneActivity(row, rows)` return it: 1 some
copy activated (its origin is then the one the distance is taken from), 0 every copy read and none, -1 unknown.

* **cut_active_gate=1** (default since the runs below; both roles): when the planned network is not in her registry and its
  Scene is known, the follow tests the Scene's activation in her world instead of the mission-in-progress rule (critic C7:
  her orders in progress are those of the host's last loaded save, so mission 0 only means "between his order start and her
  next load"). Activated 0: `held: its Scene's condition is false here (activated 0[, parent X inactive]): no teleport; ...`
  (before: a teleport, then a 15 s strand at the Scene's origin; stage 4's mirror will make this a wait, `mirror_pending_ms`).
  Activated 1: teleported whatever the mission (`...; Sam is outside its scene's radius (its Scene is activated here)`).
  Unknown: the mission rule as before. A row under the private room (`room_parent`) is never teleported: followed only when its
  network is here, or its Scene is activated and Sam within its radius. The pull applies the same predicate to its root's row
  (kind 1) and to the host's CUTASK fallback row: activated 1 pulls whatever the mission, 0 refuses (`its Scene's condition is
  false here (activated 0): its trigger cannot fire`), a room_parent row is never pulled; one line per pull logs the read. With
  the gate on, `FollowCutscene` also waits up to 3 s for an AutoStart network that the teleport just streamed in to start itself
  into its wait loop (the host's play fact is then set there) instead of idle-starting it: run `20261208-011106` idle-started
  row 40's network 1.8 s after the teleport, which only ran its wait loop (gs `0x40`, no root, never linked). 0: the v1.0.3 /
  stage 3 rules.
* **cut_follow_back=1** (default 0; the guest): a follow held after its own teleport (or after the teleport of the plan it
  replaced) puts Sam back where she stood before it: `cut follow: put-back armed (host cut #N): ...`, `put back at x y z
  (where Sam stood before the follow's teleport; ...)`, `put back: landed` (place mode, retried every 1 s up to 6 times, a
  landing more than the pull's `LandedOk` off placed again once). Never once her copy started, for a chain plan, while the
  pull owns Sam (placed, or its own way back), after a load, or into a cutscene that began meanwhile. **Not proven in a run**:
  the only way found to hold a follow after its own teleport (clear her gate fact right after it) is refused while her game
  loads the teleport's stream (`story fact #33 ... set refused: the game is loading`, runs `20261208-010646` /
  `20261208-010823`), and her copy starts 50 ms after that load. So the default stays 0 (unit tests only); stage 5's
  "no network in 30 s" path is the next chance to prove it.
* Runs (story pack point 13, launcher ini local-test, `-GuestSeed profile-only`): `20261208-010301-two-games-cutscene-follow-inactive`
  (her row 40 copies inactive: held with `activated 0`, no teleport, Sam at the spawn before and after, presence held as before,
  0 OTGC writes); `20261208-011424-two-games-cutscene-follow-active` (her gate fact set in her throwaway world, mission 75 not
  in progress: teleported 2815 m, her copy started by the play fact 1.8 s later, linked, his skip reached her); regressions
  with the new default: `20261208-012033-two-games-cutscene-follow-kind1` (row 16: teleported, linked) and
  `20261208-012204-two-games-cutscene-follow-rows3` (row 59: followed, linked).

#### Containment and resync (GitHub issue #2 r5, stage 3: keys `cut_resync`, `cut_resync_lock_s`, `cut_resync_stuck_s`)

When the guest's copy of a followed cutscene may have left her world off the host's, her game's own mission graph has run
on her side and nothing in the mod can undo it. Stage 3 contains such a copy and then replaces her world with the host's
own next autosave (one load screen for her). Nothing is written in the host's world: he only answers with his game's own
autosave, as the story follow does. Pure parts: `scenerules::ResyncDecide`, `CutStuck` / `CutStuckDeadline`, the RESYNC and
CAPS3 codecs (`tests/scene_rules_tests.cpp` `TestResyncWire`, `TestResyncDecide`, `TestCutStuck`); `storyrules::ResyncWindow*`
(`tests/story_rules_tests.cpp` `TestResyncWindow`); `SectionArm::cut_resync` and `kCutResyncQuietMs`
(`tests/save_xfer_tests.cpp`). No game address is new.

* **cut_resync=1** (default since the runs below; both roles). The wire: CAPS3 (SCN1 type 17, 16 B; bit 2 `kCap3Resync`: this
  build takes RESYNC; bits 1 / 4 are for stages 4 / 5) after CAPS, and RESYNC (type 20, 16 B: the host's cut number, a reason
  1..6). Reasons, in priority order: 2 her Scene forced (stage 5), 5 her copy stuck and skipped here, 1 a mirrored fact her
  copy cannot undo (stage 4), 3 teleported to a scene of a mission not in progress here, 4 her end diff moved (the cut diff's
  order / fact diff at the copy's end, not the 30 s one: fewer load screens), 6 every followed cutscene (`cut_resync_all`,
  hidden runs only). One ask per host cut; none when nothing diverged (`[scene] cut resync: none for host cut #N (nothing of
  her copy diverged: no resync)`); none to a host without the bit (logged only).
* **Containment** (the guest; `cutdiff::Contain`): from the start of a copy already known to diverge (reasons 2, 1, 3, 6), or
  from the moment it is known (the stuck escape), to its end + 10 s (`kResyncRelayTailMs`): her delivery requests, GBUILD /
  MATS sends and hand-over proxy watch are held (`cutdiff::RelaysHeld()`, any thread), and a separate Steam stats window
  blocks every achievement and stat call (`steamstats::SetResyncWindow`, its own count and log; the install-time guard is
  unchanged). `[story] cut resync: containment on (host cut #N: why): ...`, `... her copy is over: relays held and stats blocked
  10 s more`, `[story] cut resync: her relays go again ...`.
* **The resync window** (the guest; `cutdiff::ResyncAsked`): from the ask, her wide lock (every order start and success
  refused) and the stats block stay on until her loaded world changes (`LocalWorldSerial`: the host's save loaded) or the cap
  `cut_resync_lock_s` (300..900, default 300, counted from the host's cut end) runs out: `[story] cut resync: the resync window
  is over (host cut #N): the host's save loaded here (world #a -> #b): ...`. The cap covers a host whose follow save is given
  up (the guest cannot see it). A followed cutscene inside the window suspends the wide lock while it plays; its end re-opens
  it (critic C9).
* **The host** (`coop::HostCutResync`): a RESYNC arms `SectionArm::cut_resync` (`StorySectionArm`: the next save is offered
  at once, with no gap) 3 s (`kCutResyncQuietMs`) after his own cutscene is over, whatever the story, and the follow save asks
  his game for its own autosave at his next safe point (`story_follow_quicksave=1`, which the launcher writes; 0: `... not
  honoured`). The offer reads `story follow offer (autosaveN, cut resync)`; her story gate loads it as any story follow.
  Given up as the follow save after 300 s (`kFollowSaveMaxMs`).
* **The stuck-copy escape** (`cut_resync_stuck_s`, default 15, 0..300, 0 logs only; critic C13): her copy, not linked, still
  running `his cut's length + max(0, her start - his start) + cut_resync_stuck_s` after the host's cut began by her clock:
  skipped here by the host-skip relay's local skip (pause open + OnSkip; no network Stop), then RESYNC reason 5. A linked copy
  is never skipped (the host's SKIP does it). Still in a cutscene 5 s after: logged once, no retry.
* UX cost: one load screen for her per resync, and any achievement or stat her game earns in the window is lost (blocked).
* Test keys (hidden runs only, `automation::Enabled()`): `cut_resync_all=1` (the guest asks after every followed cutscene),
  `cut_skip_relay_test=1` (the host's skip is not sent: `[scene] cut_skip_relay_test=1: your skip is NOT sent to the guest`).
* Runs (story pack point 13, launcher ini local-test, `-GuestSeed profile-only`, row 16 cs02_s00850):
  `20261208-015736-two-games-cutscene-resync` (`cut_resync_all=1`: contained from her copy's start, reason 6 at its end, the
  host armed 3.0 s after and his autosave0 offered `(autosave0, cut resync)`, her window over at the load (world #1 -> #2),
  `story follow verified`); `20261208-015950-two-games-cutscene-stuck` (`cut_skip_relay_test=1`: his skip not sent, her copy
  skipped 15.1 s after his ended (`his cut 8.9 s, her start 0.1 s after his, not linked`), reason 5, the load, verified);
  regression with the new default: `20261208-020442-two-games-cutscene-follow-mission` (`cut resync: none for host cut #1`).

#### The dead copy (r18: keys `cut_dead_escape`, `cut_dead_test`)

A tester's guest (Order 3's cremation, row 10 cs01_s00700) stood in the world while her game stayed in its cutscene state, and
the host watched and skipped: her followed copy's network got its play fact, never bound Sam and never reached a frame, and its
watch ended 0.3 s later (`gs 0x40 seen; bound no; frames 0..0; ended (the network finished and left the registry: AutoDestroy)
after 0.3 s`). Her game's Cutscene request (the mission system's request map at `[0x147C0AFF8] +8 +0x70`, kind 0x40; the
InGameCutscene map is `+0xB0`, kind 0x80000) kept the id that network raised, so her game state stayed 0x40, the host's SKIP
found "no root GUID here", and the stuck-copy escape found nothing to skip. No black fade was part of it: the real dead copy
reproduced in runs `20261219-195730` and `20261219-200807` (below) left gs 0x40 and the Cutscene-map id with no `[fade]` line
(the black fade of `cut_dead_test` 1 / 2 is the test's own addition). Nothing ever dropped that request, and the reason-5 resync
her copy asked for never landed while she was stuck: in all three dead copies of the bundle she stayed in the state until a
QuitGame (607.8 s until the link-lost QuitGame in one session, 115 s until the host's QuitGame in the Order 3 session, still
stuck 437 s later when the third log ends).

The escape (the guest, game thread; pure part `scenerules::CutDead`, `tests/scene_rules_tests.cpp` `TestCutDead`):

* **When** (`CutDead`): a followed copy of a host cut, her game in a cutscene state (gs 0x40 or bit 19; never a terminal /
  menu / private-room state: `kCutDeadExcludedGs`), no root GUID and Sam not bound now, and one trigger: **quiet 2 s** (a copy
  that never played, no root ever, no binding ever, frame 0, its watch over 2 s ago: `kCutDeadQuietMs`), **the host's skip**
  (`scene_sync` OnRemoteSkip: "no root GUID here" for a rootless copy that started at least 1 s ago: `cutfollow::DeadHostSkip`
  logs `[scene] host skipped (cut #N, guid ...): her rootless copy of that cut (no root GUID here, started x s ago): the
  dead-copy escape`), **the stuck-copy escape** (cut_resync_stuck_s's deadline on a rootless copy: no local skip there, it has
  nothing to skip) or **the 10 min cap** (her follow's no-end cap). And her request maps must hold an id of hers: a Cutscene /
  InGameCutscene id raised since her copy's snapshot that no live network or entity owns (`leaked`). A map that could not be
  read, or more than four new ids, counts as leaked (the drop is then skipped and the fallback below does the work).
* **Act** (`DeadAct`): contained (`her copy died (no sequence)`, the resync window's reason 5), a running watch abandoned
  (`storyjump::FollowCopyAbandon`; its network stopped only when a fact moved it and it never played), each leaked id dropped
  through the game's own end thunks (DSNotifyEndSequence 0x1433CA170 / DSNotifyEndInGameCutscene 0x1433CA140 with a stand-in
  object carrying the id; refcount + 1 calls, at most 8; re-read each call; an id a network or entity owns is kept), the fade
  lifted when black or fading out (`movefade::Lift`), then `[scene] cut follow: her copy of host cut #N (row r, ...) died: ...
  (trigger: X): ids 0x... (ref r, owner none) dropped (k call(s)); n kept`. The follow ends at once (`the followed cutscene is
  over here`) and her resync goes as for the stuck escape (reason 5): the host's next save replaces her world.
* **Cleared**: her game out of its cutscene state within 3 s (`kCutDeadClearMs`): `[scene] cut follow: dead copy cleared: her
  game left the cutscene state x s after the drop (host cut #N)` and her native line "Your copy of <host>'s cutscene could not
  play here: you wait until it ends" (native_ui, rate-limited). She stays held behind the host's cutscene until it ends.
* **The fallback**: still in the state 3 s after the act (the drop did not clear it, or the leak was in no map): `[scene] cut
  follow: dead copy NOT cleared ...: back to the title (the fallback)` and `coop::GuestQuitToTitle` (QuitGame: the world
  teardown clears every request); the host's late-join offer brings his newest save, and in the world again her native line
  "... you went back to the title and joined again".
* **Never**: a copy with a root or a binding now; a terminal / menu / private-room state; a host; anything in the host's world;
  a write to either save; ids 0 / 0xDEADBEEF (the thunks' null-object id).
* **cut_dead_escape=1** (default; 0 logs only: `[scene] cut follow: ... and her game keeps a cutscene request (trigger: X): logged only (cut_dead_escape=0)`). The byte checks are story_jump's
  `dead copy` feature (`kFDead`: the drop / find / add prologues, the kind compare, the InGame end thunk; one failure turns the
  escape off for the session, logged in the story jump tools line).
* **cut_dead_test** (hidden runs only, the guest; 0..3): 1 her next followed copy raises a test request (0x5354DEAD, through
  DSNotifyStartSequence with a stand-in) instead of its play fact, a black fade (the test's own addition: the real dead copy has
  none), and its watch ends 0.3 s later; 2 the same with the drop not made (the fallback); 3 the request without the black and
  with the watch left running (the host's skip trigger).
* **Review fixes (r18)**: the dead-copy state is keyed on the run itself (`g_rs.gen`), not on the host's cut number: a new run
  (a chain plan of the same cut after her follow ended, a new link session's cut #1, whose cut numbers restart) starts clean,
  and a new copy of the same run (a chain's next network) clears the last copy's act and triggers (`[scene] cut follow: a new
  copy of host cut #N started here: the dead-copy state of the last one is cleared ...`), so a stale act never sends a healthy
  copy to the title and a stale host skip / deadline / cap never drops its request. The quiet trigger waits 15 s
  (`kCutDeadChainHoldMs`) instead of 2 s while a chain may still go on: the host's next plan of the same cut waits to start
  here, or he is in that cut with no root yet (a helper network may hold the request for its successor); its act names the
  trigger `quiet 15 s (a plan of that cut pending, or the host's root not seen)`. The tester's row 10 is not held: the host's
  root reached her 0.5 s before her copy died. In the lab cremation runs it is (the host's own copy hangs with no root there),
  so her drop comes 15 s after her copy died instead of 2 s.
* The debug action `cut_req` (debug-actions.md "Cut requests") logs both request maps with each id's owner, and in hidden runs
  / dev tools makes the escape act now.
* Runs (story pack point 13, launcher ini local-test, `-GuestSeed profile-only`, row 16 cs02_s00850): see
  docs/hidden-testing.md "r18: B1 the dead copy".
* **B2, the real dead copy** (run `20261219-195730-two-games-cutscene-follow-cremation`, story pack point 11 with the host's lab
  Order 3; "The cremation probe (r18)" below): her copy of row 10 left its wait node 0.26 s after the play fact and
  AutoDestroyed 1.3 s in, unbound, leaving id 0x28018AA5 (ref 1) in the Cutscene map (InGameCutscene 0); the quiet 2 s trigger
  dropped it (2 calls) and her game left the cutscene state 0.0 s after; `cut_req 0` then read Cutscene 0. The owner walk found
  no owner for that real id (`owner none`: the request id is not a network's or an entity's +0x20), so the "owned by another
  live network" keep never applies in real play: the safety is the root / binding / frame checks and the trigger split.
* **B2, a dev copy** (`story_cut`, any role, `cut_dead_escape=1`): a non-follow copy whose watch ended unbound with no root,
  frame 0 and a new id left in a request map 2 s later has that id dropped and a black fade lifted, nothing else (no follow,
  no resync, no quit for a dev tool): `[story] cut play <name> (row r): the dev copy died (trigger: quiet 2 s; ...): ids 0x...
  (ref r, owner none) dropped (k call(s)); n dropped, m kept`, then `dev copy cleared: the game left the cutscene state x s
  after the drop` or `the dev copy NOT cleared ...` (60 s without a verdict: given up). Seen on the host in the cremation runs
  (his story_cut 2 stopped his hung copy; its id 0x28018AA5 dropped, cleared 0.3 s after).

#### The host's chained sequence (r19 B2: key `cut_stall_rescue`)

The same tester on v1.0.14: after the knot arrival she watched row 11 cs01_s00800 with the host, then sat about 150 s in black
(sometimes with the host's subtitles) while he watched the rest of the chain (his results, the private room, row 12
cs02_s00100), and was back in the world only after his cut ended. Cause (her bundle and lab run
`20261220-103209-two-games-cutscene-chain-knot`): her own copy of the chain played on to the end of sqCs01S00810 (network
sqn_sqcs01s00800_after), whose graph calls RequestDSMissionSuccess for Order 3. The guest lock refused it (her completion counts
on the host's game), and her game stalled there: game state 0x40 (Cutscene), no root, the Cutscene request 0x0015DF5D (ref 0,
owner none) left in the map, a black fade. The host's next CUTPLAN (row 12) then waited behind WorldGate's `a cutscene is
playing` and was held after 3 s for good; only the stuck-copy escape (18 s after the end of his whole cut) freed her. r18's
dead-copy escape did not act: her copy had played (roots seen), so neither of its quiet triggers applied.

The stall rescue (the guest, game thread; pure parts in `scene_rules.hpp`: `CutStallCounts`, `CutStallSince`,
`CutStallRefusedDue`, `CutStallNextDue`, `CutStallHostMovedDue`, `CutStallWindowMs`, `CutReopen`, `CutDeadLineSkip`, and two
soft triggers in `CutDead`; `tests/scene_rules_tests.cpp` `TestCutStall`):

* **S1, the refusal is published**: story_lock's guest lock stores the refused completion's order id and a counter (two
  atomics; the hook thread does nothing else). cut_follow reads them each tick: `[scene] cut follow: her game's completion of
  order id N was refused during her copy of host cut #M (the host completed it within the last 30 s | the host has not completed
  it | his ORD1 is not fresh): the stall rescue watches her game (8 s)`. The guest lock is unchanged: the completion stays refused.
* **S2/S3, trigger "her game's refused order completion"**: a refusal during an open run of her followed copies (at most 30 s
  before the stall began), then her game 8 s (`kCutStallRefusedMs`) in a cutscene state with no root and Sam unbound (`CutStallCounts`: gs
  0x40, not the results bit 11, none of the excluded terminal / room / load bits; review fix (r19): never InGameCutscene bit 19,
  the game's own in-game cutscenes are rootless and unbound by design, e.g. the tester's 0x800080000 at 683.4 s, so a soft
  trigger can never end one of hers part way). The act is r18's `DeadAct` (the
  leftover ids dropped through the game's own DSNotifyEndSequence, the fade lifted, contained, the resync asked), with the
  trigger named in the died line.
* **S4, trigger "the host's next cutscene"**: a host plan that waits here because of the stall: wait point (a) CutFollowGate's
  `this game plays a cutscene of its own` (a new host cut), (b) WorldGate's `a cutscene is playing` (a chain plan), (c) `the last
  followed cutscene is still being watched`, with the planned network waiting in her registry (`FollowCutsceneHere` present)
  and her copy having played (a root, a binding or a frame: a copy that never played is r18's quiet triggers'), stalled at
  least 3 s (`kCutStallNextMs`; 15 s, `kCutDeadChainHoldMs`, at wait point (c), where her own network may still hand over, and,
  review fix (r19), for any chain plan, i.e. the next network of the host cut she follows: her own chain may bridge to it
  through a helper network that holds a rootless request and owns nothing; 3 s stays for a plan of a new host cut): `[scene] cut follow: the host's plan for <row> (his cut #N[, the next
  network of the cut she follows]) meets her stalled copy of host cut #M (wait point a|b|c: <why>; stalled x s): the stall
  rescue`, then the act, then the plan starts here at once (its start window stretched to cut_follow's stream window, 15 s, for
  a chain or rescued plan: never shorter than before). A host root that moved on to a new sequence while her played copy is stalled 15 s
  (`kCutDeadChainHoldMs`) is the same trigger (`the host moved on to <root> (his cut #N) while her copy is stalled x s`).
* **Soft triggers**: they act only when there is something of hers to drop (`droppable`: the maps read, 1..4 ids new since her
  copy's snapshot, at least one owned by no live network). Otherwise `the stall rescue finds nothing of hers to drop (...): left
  to the stuck-copy escape`. They never quit to the title: still in the state 3 s after the act, `the stall rescue's drop did not
  clear it (...): left to the stuck-copy escape`, and no more soft triggers for that copy (the r18 triggers and fallback stay as
  they were). The strong triggers (the host's skip, the stuck-copy deadline, the 10 min cap) come first.
* **S5, a held plan re-opened**: a host plan held at a wait point while her copy was stalled there (or rescued for it; review
  fix (r19): never a plan held behind a real cutscene of her own, `CutHoldRemembered`) is remembered; a start of that plan by
  any other path (her follow's own start, MergeHeldIntoPlan, her own copy already playing it) forgets it (`the held plan of host
  cut #N started here meanwhile: not re-opened`), and a row she already watched with the host in this world is never re-opened
  (`CutReopenIn.followed`); if she is freed within 30 s
  (`kCutReopenMs`) and it is still the host's newest plan in the same world and his cut still runs, it is re-opened: `the host's
  plan for <row> (his cut #N, held x s ago: a cutscene was playing here) re-opened: her game left the stalled cutscene state`
  (older: `... too old to re-open`).
* **S6, the text**: the died line names the copy's own row and network (not the host's latest plan); her native "could not play
  here" line is not posted after a soft trigger (the host's next part follows here) or once his cut is over (`dead copy cleared:
  ...; her line not posted (<why>)`); a new run of the same host cut keeps the resync already asked (`its resync was asked
  already in this cut (not asked again)`).
* **cut_stall_rescue=1** (default: see the runs in docs/hidden-testing.md "r19: B2"; 0: the soft triggers log only: `...
  logged only (cut_stall_rescue=0)`). Guest-local: a v1.0.14 host works unchanged; a v1.0.14 guest keeps the stall.
* **Never**: while a sequence plays here (a root or a binding now), in a terminal / private room / movie / load, on a host, on
  her own still-registered chain network, an id the host's world owns; no save or server write; the refused completion stays
  refused.
* `cut_req 2` / `cut_req 3` (hidden runs or dev tools; debug-actions.md "Cut requests") raise and drop a stand-in request
  0x5354DEAD to make a stall on demand.
* **Runs** (docs/hidden-testing.md "r19: B2"): `20261220-131439-two-games-cutscene-chain-knot` PASS on the launcher ini (the
  tester's chain in the lab: her refusal at 229.5 s, the drop of 0x0015DF5D 8.0 s later, the fade lifted, out of the state 0.0 s
  after; before, 175 s of black in run 103209). Run `20261220-123045-two-games-cutscene-next-plan` showed S4's act and start end to
  end (row 48 started 0.3 s after the drop, linked at frame 1) but on row 59's rootless network, which is no stall: since then S4
  needs a copy that played and waits 15 s at wait point (c). A real host plan meeting a played copy's stall has not run (story
  point 13's scene spawns no further network after its chain).
* **Still per player**: the private-room cuts of the chain (s00900) play in each game on its own; her chain's own sequence may
  still run ahead of the host's (the rescue frees her and starts his next plan; it does not keep both chains in step).

#### The cremation probe (r18 B2a; no key: logs only)

To tell why her copy of row 10 dies, every story_jump copy (her followed copy, a host's or a dev `story_cut` copy) logs two
read-only lines at its start and two at its end: `[story] cut probe (row r, start|end): network 0x.. (busy|idle|gone) node ...;
requests Cutscene n (ids, refs) / InGameCutscene m; new since the start: 0x.. (owner ...)` and `...: facts
ldfn_00030_play_sqCs01S00700 v, fact_is_cur_model_type_equal_to_requested v, ldf_common_term_MenuCameraHold v,
ldfn_00030_play_sqCs01S00750 v, ...; order id 30 (Order 3): attempt A state S; its pieces here N (on Sam K); gs; bound; fade`.
The facts are found by GUID in the copy's own network, then the allow-listed networks (MenuCameraHold: every network); the end
probe re-reads the start's fact pointers only while the copy's network is still registered (an AutoDestroyed network's facts
may be freed: `gone (network left)`), and at the end makes no game call (facts, the order) while there is no local player or a
load / setup / area change runs (`not read (...)`: the review fix). Reads only (`mem::Rd`), the game thread, no write anywhere.

The three theories from the design and what the runs say (scenarios `two-games-cutscene-follow-cremation` and
`two-games-cutscene-follow-cremation-bag`, story pack point 11, the host's `story_order 2 2` / `1 3` into Order 3, both players
teleported to the cremator; docs/hidden-testing.md "r18: B2"):

* **H1, no body bag / no order step here**: out. Without the bag in her world (strip_order_cargo=1: her Order 3 pieces 0) and
  with it (`@guest ini strip_order_cargo=0`: her world's copy of the bag kept, pieces 1, on Sam 0) her copy died the same way
  (wait node left 0.26 s after the fact, AutoDestroy 1.3 s in, id 0x28018AA5 left, the escape cleared it).
* **H3, the model request** (Sam's suit swap for the cut): unlikely. `fact_is_cur_model_type_equal_to_requested` read 1 on both
  sides at the start, and her clothes change (variant 2 -> 3) finished 1.1 s in as his did.
* **H2, the terminal camera** (`MenuCameraHold`): not decided. 0 on both sides; in the lab neither player stood at the cremator's
  terminal, so the tester's state (the host's delivery at the terminal starting the cut) is not reproduced.
* In the same lab state the host's own copy did not play either: his network also left its wait node at once, then hung busy
  with no sequence and gs 0x40 (his skip with guid 0 did nothing; story_cut 2 ended it and the dev-copy drop cleared the id).
  So the lab is not the tester's state for him either; what differs is only that her network AutoDestroys and his waits.
  Why row 10's network takes its ending branch in her world is still not known; the dead-copy escape is what she gets.

#### The black screen of a sequence (r18 B2c: keys `cut_black_lift`, `cut_black_test`)

The tester's second report: after the first knot city arrival she saw the first cutscene of a sequence, then a black screen
with no picture or sound but the host's subtitles in another language, until the host finished all of them and her world came
back. The subtitle relay refuses the host's lines while her own game is in a cutscene, so her game was out of its cutscene:
the black was a screen fade left down with no cutscene (her copy's fade-out whose chain's next network never ran here, or her
held set waiting for the host's next CUTPLAN). Nothing in the mod lifted a fade it had not started. The session's log was
rotated out of the bundle, so this is a theory; the detection line is what a next bundle would carry.

* **When** (pure `scenerules::BlackLift`, `tests/scene_rules_tests.cpp` `TestBlackLift`; the guest, cut_follow's `BlackTick`
  at 4 Hz): the game's fade black or fading out (`movefade::FadeState` 1 or 2) for 5 s (`kBlackLiftMs`) while her cutscene kind
  is 0, no terminal / private room / movie / load / area change (`kCutDeadExcludedGs`), no move cover of ours
  (`movefade::CoverRunning`), and one context: the host in a cut, she held, her followed copy ended within 30 s
  (`kBlackRecentMs`), or a cut relay hold of hers active.
* **Act**: lifted (`movefade::Lift`: FadeInScreen(Black, Middle)) only when her followed copy ended within 30 s or a cut relay
  hold of hers is active (critique C10: never a game fade nobody has seen yet while the host is merely in a cut), at most once
  per 30 s (`kBlackLiftGapMs`): `[scene] black screen lifted: black x s with no cutscene here (host ..., held n, her last copy
  ended x s ago, cut relay holds ...; fade s)` then `[fade] lifted (a black screen with no cutscene here): state 2 black ->
  fading in`. Otherwise once per black spell `[scene] black screen seen: ...: not lifted (cut_black_lift=0 | no copy or held
  set of hers | lifted under 30 s ago)`.
* **cut_black_lift=1** (default since run `20261219-194502-two-games-cutscene-black-lift` on the launcher's Local test ini; 0
  logs only).
* **Review fixes (r18)**: a plan of the host's that came within 15 s (`kBlackPlanWaitMs`) and has not started here keeps the
  black (no line, no lift: the copy about to start owns the fade; a chain's next network between two copies); once it starts
  or is older, the lift goes as above. Nothing at all (no game call) without a local player, in an excluded state (a load, a
  setup, an area change, ...), or between the dead-copy fallback's QuitGame and her next world. The fade state is read only
  after the fade object itself reads (`mem::Read` of its first 0x30 bytes; `movefade::CallState` returns -1 otherwise).
  What this does NOT do: make her watch the host's next cutscene; it only stops a fade left down from hiding the world.
* **cut_black_test** (hidden runs only, the guest): when her followed copy ends and her game is out of its cutscene with no fade
  within 8 s, `movefade::TestBlack("cut_black_test: her followed copy ended")` (a black fade with no fade in of ours).
* Never: a host; her own cutscene or a movie; a terminal or private room; a fade of our move cover; a write to either save.

#### The fact mirror (GitHub issue #2 r5, stage 4: keys `cut_mirror`, `cut_mirror_hz`, `cut_mirror_flags`, `cut_mirror_int`, `cut_mirror_success`)

The guest's world is a throwaway copy of the host's save, and her Scenes activate from her own story facts. Without the
mirror a Scene the host's world has activated (his order moved on, he played an earlier demo) stays inactive in hers and his
CUTPLAN is held there. The mirror reads an allow-list of story facts in the host's world and sets the ones that differ in
hers with the game's own setters, so her ConditionManager re-evaluates her Scenes the way his did. Nothing is ever written in
the host's world. Game side: `native/mod/cut_mirror.cpp` (the runtime: `MirrorTick`, `OnFacts`, `OnFactReq`, `MirrorFlush`,
`RowPendingMs`, `HostRowFlag`), `story_jump.cpp` (`MirrorGet` / `MirrorSet` / `RowNetState` / `MirrorWorldGate`: the get and
set behind the existing byte checks kFCond / kFCensus / kFCutFact / kFIntFact; no new address). Pure parts:
`cut_mirror_rules.hpp` (`MirrorGate`, `MirrorFactDecide`, `MirrorPick`, `MirrorRowWaitMs`, `MirrorHeldDrop`,
`MirrorSetPasses` / `MirrorNested`, `MirrorSuccessFact`, `MirrorFactMission`; `tests/cut_mirror_rules_tests.cpp`) and the
FACTS / FACTREQ codecs in `scene_rules.hpp` (`tests/scene_rules_tests.cpp` `TestFactsWire`).

* **The allow-list** is stage 0's `tools/testenv/mirror-facts.txt` (generated by `tools/re/gen_story_catalogue.py --scan`
  into `story_catalogue.inc`; `storycat::kMirrorFacts`). It has 158 facts: 96 F, 1 G, 21 C and 40 P. Its crc is `0x9e75c079`
  and a partner with another crc is ignored. Stage 4 added a row's own `AlreadyPlaying` facts, which stage 0 had dropped as
  network fact-node facts. Examples are `ldf_00010_Cs00S00200_AlreadyPlaying` (owner row 1, read by rows 1 and 51) and the
  `ldf_00010_Cs00S00100/00220/00300/00400_AlreadyPlaying` facts. The F class sets them only once that demo is over on both
  sides. Indices moved with them: `ldfp_00060_Cs02S01300_end` is now #38 (it was #33) and `ldfp_00820_progress` is #136. The
  scenarios use the new numbers.
* **The host (read only)** resolves the list in his world through the stage 1 condition walk, at most once a second
  (`cutmirror::ResolveList`). The scene array read is cached by its raw pointers and each vtable's Scene test, so the
  877-Scene array is cheap at 4 Hz. At `cut_mirror_hz` (1..10, default 4) he reads every resolved fact with the game's own
  get. He sends FACTS on a change, every 2 s, when the guest's CAPS3 first carry `kCap3FactMirror`, on her FACTREQ, and right
  before each CUTPLAN (`MirrorFlush`, from `cut_follow.cpp` HostTick). His changes are logged:
  `[scene] cut mirror: your <fact> a -> b`.
* **The wire.** CAPS3 bit 1 is `kCap3FactMirror`. FACTS is SCN1 type 18, 60 B: the u32 list crc, u8 kind, u8 page and 46
  bytes. Kind 0 carries 2 bits per list index (unknown / false / true), and one page holds 184, so every send is a full
  snapshot. Kind 1 carries u8 n (at most 7) followed by n pairs of u16 index and i32 value, zero padded. FACTREQ is type 19,
  12 B, and carries the guest's crc. She sends it when the host first takes it, after a new world (a load) and after an area
  change. An older build counts both types as reserved.
* **The guest.** She resolves the same list in her world. A fact whose Scene is not loaded here stays unresolved, and the
  list is retried after every scene array change. The gate (`MirrorGate`) applies nothing unless all of these hold: she is
  the guest of a host_save session, the get / set byte checks pass, his FACTS came, the crcs match, she is in the world, the
  world gate is free (nothing loading, no save / load, area manager idle; a cutscene is allowed), no area follow is under way
  and the host's save is not coming. At most 8 sets go per tick (`MirrorPick`). The class rules, in `MirrorFactDecide`
  order:
  * **C** scene conditions are mirrored both ways.
  * **P** order state is rising only. **G** ints (`ldf_story_progression_int`) are rising only (`cut_mirror_int`).
  * **F** demo flags are rising only (`cut_mirror_flags`). An F fact also waits while any of these holds: an owner row's
    network runs here (RowNetState 2; an AutoStart network in its wait loop does not count), the host's cut of an owner row
    runs, or that cut ended less than 2 s ago. The host's cut of a row is tracked from his CUTPLAN and from his CUT's runtime
    root, so a cut that runs on into the next demo ends the first row's part. An F fact is set at once when he never played
    that row this session.
  * **Never a play fact** (the CUTPLAN owns them; they are not listed).
  * **Owner-row suppression.** A row's own facts wait while that row is followed here, from its CUTPLAN to her end + 5 s
    (`cutfollow::RowFollowBusy`).
  * **C15.** With `cut_mirror_success=0` (the default), a success-class fact (`_success`, `_cleared`, `mission_success`,
    `porter_rescued`) is never set while its mission is in progress here or unknown, because her order is in progress after
    a load of his save. The resync brings it instead.
  * **C14.** Every falling edge of a fact that a busy demo row's Scene chain reads (its own conditions or an ancestor's) is
    deferred, and so is a rising F fact that is such a Scene's ForceUnload / ForceDeactivate fact (+0x370 / +0x378). A
    Scene is busy while its network runs here, its follow is pending or running, or its content is spawned (+0x2E8 == 1),
    and for 5 s after. These deferrals are hard.
  * A set that does not read back is tried again after 3 s, 3 times at most.
* **Logs.** `[scene] cut mirror: applied <fact> a -> b [<class>] (read by row N name, ...; owner row M name (the host's cut
  ended x s ago))`. Every deferral and refusal is logged once per change: `cut mirror: deferred <fact> (hers a, the host's
  b): <why> (...)` or `cut mirror: not set ...`. With `cut_mirror=1` the guest only logs `would set` lines. The applying
  gate's changes are logged too. Each set is bracketed by `LogSceneFields` of its reader rows: `cut mirror before scene
  fields ...`, then `cut mirror after ...` 0.5 s later.
* **C16: the bool set detour.** `CallBoolSetMirror` / `CallIntSetMirror` mark the fact being set on their thread
  (`storyjump::MirrorSetting`). `cut_follow.cpp` `H_boolset` passes exactly that fact (not the blanket mod-set flag), so a
  listener's nested set of an armed play fact inside a mirror set is still held. Such a hold (`from_mirror`) never sends
  CUTASK and never pulls: `cut relay: her mission set the play fact of X (row N) inside a fact mirror set: held here for the
  host's plan ...`. It waits for his CUTPLAN (MergeHeldIntoPlan) for `cut_relay_wait_s`. At that wait's end it is dropped
  when his facts say he played that row (an owner fact true: `HostRowFlag`), and released as any hold otherwise.
* **The CUTPLAN wait (C17).** When the planned row's Scene is condition-false here and a fact its chain reads will still
  move, the follow waits up to `cut_follow_stream_s` instead of being held. "Will still move" means a set is pending, a
  deferral other than its own row's will pass, or a set came less than 2 s ago (`RowPendingMs`, `CutGoIn.mirror_pending_ms`):
  `cut follow: the fact mirror moves facts that X (row N) reads: its start waits up to cut_follow_stream_s`. A row whose
  facts are only refused (rising only, success) is held at once.
* **Resync (C8).** The mirror alone converges, so a mirrored set does not ask for a resync. RESYNC reason 1 is sent only for
  a hard event (a success fact set, a falling edge or force fact deferred) from 30 s before her copy's start to its end.
* **A fault** in a get or set (`FactDbFaulted`; the FactDatabase lock may be held) turns the mirror off for the session:
  `cut mirror: ... FAULTED: the mirror is off for this session`.
* **Keys.** All need host_save=1 and cutscene_sync=1; the guest's mirror also needs cut_follow (r5 review). `cut_mirror` is 0 off, 1 log only ("would set")
  or 2 apply; it defaults to 2 since the runs below, and was 1 until then. The others are `cut_mirror_hz=4`,
  `cut_mirror_flags=1`, `cut_mirror_int=1` and `cut_mirror_success=0` (flip it only after a dedicated run on one A1 row).
  The launcher writes none of them. The `[config] cut_pull=` line ends with `cut_mirror=... cut_mirror_success=...`.
* **Runs** (story pack, launcher ini local-test, `-GuestSeed profile-only`):
  * `20261208-025751-two-games-cutscene-mirror` (point 13, row 40 cs50_s01010; the guest sets nothing herself). The host's
    `story_fact 1 38 1` reached her 0.5 s later: `applied ldfp_00060_Cs02S01300_end 0 -> 1 [F demo flag] (read by row 18
    cs02_s01250, row 40 cs50_s01010; owner row 17 ... (not played by the host this session), row 58 ...)`. Her three row 40
    copies went from `activated 0` to `activated 1` within 0.5 s. His CUTPLAN 14 s later teleported her (`activated 1 (3
    copies)`), the same network started, the two linked and his skip reached her. RESYNC reason 3 (teleported to mission 75,
    not in progress here), his autosave loaded and `story follow verified`.
  * `20261208-030936-two-games-cutscene-mirror-missed` (point 15, the prologue rain; guest `cut_rows=0`, both `cut_pull=0`).
    He played cs00_s00200 alone, and his cut ran on into cs00_s00220 as the same cut. `deferred
    ldf_00010_Cs00S00200_AlreadyPlaying (hers 0, the host's 1): the host's cut of its row ended less than 2 s ago`, then
    `applied ... (the host's cut ended 2.2 s ago)`. Her row 1 Scene went to `activated 0` (its streaming condition false;
    story_cut 6 1: `AlreadyPlaying 1`). Row 51's own flag followed 2.0 s after his second skip. She walked about 11 m into
    the shelter and no cutscene began on her side, with no resync.
  * Regressions with the new default: `20261208-031631-two-games-cutscene-follow-rows3` and
    `20261208-031847-two-games-cutscene-follow-prologue` (the mirror on, nothing applied or deferred, both PASS).

#### The Scene override (GitHub issue #2 r5, stage 5: key `cut_force`)

The fact mirror cannot reach every row: some Scenes read a per-player fact (a terminal, the Beach), a success fact the mirror
refuses while her order is in progress (C15), a fact that is not on the allow-list, or a parent program. Route R2 forces such a
row's Scene active in the guest's world for the host's CUTPLAN, so his cutscene is followed there too. Her world is a throwaway
copy of the host's save, the resync replaces it right after, and nothing is ever written in the host's world. Game side:
`cut_follow.cpp` (the force step in `GuestStartTick`, `ForceTick`, `g_fs`), `story_jump.cpp` (`ForceFollowRow`,
`ForceFollowTick`, `ForceFollowEnd`, `ForceFollowRestore`, `ForceSceneBusy`, all on stage 1's `ForceScene` core that
`story_cut 7` uses too). No new game address: the override is stage 1's kFForce byte checks (UpdateActivation and its
started / enabled / forced test, the children loop, the stream gate, the cache init, the listener register, the force-fact
read, SetForcedActivation and its jump, the scene array RIPs) plus kFCond / kFCensus / kFSceneFields / kFCut / kFGate. Every
pointer is read with `mem::Read`, every Scene and ancestor must be a member of the scene array, and condition pointers are
only tested for zero. A miss in any check turns the route off (`ForceFollowCallsOk`) and the row is held as in stage 2. Pure
parts: `scene_rules.hpp` (`CutForceRoute`, `CutGo::force` in `CutFollowNext`, `ForceEnd`, `ForceCaches`, `kForce*`;
`tests/scene_rules_tests.cpp` `TestForceFollow`) and `cut_mirror_rules.hpp` `SceneForceGate` (`TestForceFollowGate`).

* **When it applies** (`CutForceRoute`). All of these hold: `cut_force=1`, the activation gate says her Scene is inactive
  (stage 2, `scene_active 0`), the row is `force_safe` (demo-scenes.txt), it is not `room_parent` and not a boss row, the
  fact mirror will not move any fact the row's Scene chain reads (`RowPendingMs` is 0: the mirror always goes first), the
  override's byte checks pass, the resync is on with a host that takes RESYNC (`cut_resync=1`, CAPS3 `kCap3Resync`), and
  the override did not already refuse this plan. Otherwise the plan is held as stage 2 holds it, and the hold line ends with
  `; not forced: <why>`.
* **The order** (`CutFollowNext`): if Sam is outside the Scene's radius, the follow's teleport goes first
  (`teleported ...: ok; Sam is outside its scene's radius (its Scene is to be forced active here)`). Then the landing is
  checked, and the follow waits until a copy's stream state (+0x220) moves or 3 s pass (`kForceSettleMs`). Then the force
  step runs, then the stream window for its network.
* **The force step** (`storyjump::ForceFollowRow`). It runs only on the guest of a co-op save session, with the world gate
  free (no load, no cutscene) and no other override held. Of the row's Scene copies (C3: row 40 has three), it takes those
  that pass `SceneForceGate`, and of them the one whose streaming focus holds Sam (radius + 160 m; two in range: refused).
  The gate refuses a shutting-down scene manager, a Scene or ancestor outside the array, room_parent / private room, boss,
  not force_safe, not started (C18: never started by us), not enabled, forced inactive, ForceUnload / ForceDeactivate set,
  her `AlreadyPlaying` set (unless the host's cut of this row is live now, which a CUTPLAN means), an inactive ancestor that
  is not the row's `allowed_parent`, and any sibling or descendant (C19) that would activate with it and is a catalogued row
  or holds a self-started network. It writes 1 only into caches whose condition pointer is non-null, top-down, then
  `SetForcedActivation` (the topmost overridden ancestor with its own +0x330, the Scene with 1). Every byte's value before is
  kept. `[story] cut force follow <row name> (row N): +0x260 0->1, ...; SetForcedActivation ok; activated 0 -> 1 ...` and
  `[scene] cut follow: forced its Scene active (<name>, row N; activated 1 ...): its Scene's condition is false here: the
  override forces it active; its network has 30 s to stream in (host cut #n)`. A refusal holds the plan with no byte
  written: `held: force refused: <why>; no byte written (its Scene's condition is false here)`.
* **Its network.** The forced Scene spawns its network, and the follow starts it the usual way (the host's play fact on its
  wait loop, or the idle start). If no network starts within 30 s (`kForceNetMs`), every byte goes back and the plan is held
  (with `cut_follow_back=1`, the stage 2 put-back then moves Sam back). A cache that reads 0 again is written 1 again at 4 Hz
  (`re-asserted`).
* **Containment and resync.** A forced copy is contained from its start (stage 3: her relays held, stats blocked), and its end
  sends RESYNC reason 2. The host arms his story follow, his own autosave is offered, and her world is replaced.
* **The end (critic C11).** Chained demos start in the same Scene by the previous network's SetFact, and gs 0x40 drops
  between the links. So the override stays until all of these hold: her follow of that host cut is over (a chain plan
  included), his CUT for it is over, no other catalogued network of the Scene is registered and busy (`ForceSceneBusy`), and
  her gs 0x40 has been clear for 1 s (`ForceEnd`; 240 s at the latest). Then only +0x330 goes back
  (`[story] cut force row N: ended (her chain and his are over ...): its forced state back to 0: ok; ...; its condition caches
  are left for the resync load`). The caches stay for the resync load, whose world change forgets them (`the world changed:
  the override is forgotten` and `[scene] cut force: the override of <name> (row N) is gone (this world was replaced ...)`).
  They are put back only when no resync was asked for that cut or the resync window closed without a load (`ForceCaches`).
  A world change at any point forgets every byte (nothing is written again). A plan replaced before its copy started puts
  everything back.
* **Wire.** CAPS3 bit 4 is `kCap3Force` (informational; both roles send it with `cut_force=1`). A partner's
  `partner caps3` line is now `0x7` with the mirror on, or `0x6` with `cut_mirror=0`.
* **Key.** `cut_force` (default 1 since the run below; the guest acts on it, the host only sends the CAPS3 bit). It needs
  cut_follow, `cut_active_gate=1` and `cut_resync=1`. The launcher does not write it. The `[config] cut_pull=` line ends with
  `cut_force=...`.
* **Rows.** Only row 40 cs50_s01010 has been forced through the follow in a run. Row 62 cs02_s03600 has no place to stand
  within its streaming reach at point 13 (stage 1). Row 44 cs56_s50120 forces and plays, but it raises no gs 0x40 (frames
  0..0, stage 1 run `20261208-003446`), so the host sends no CUTPLAN for it. The terminal rows (critic C12: may expect Sam
  in a terminal) and 164 are not force_safe and are never forced.
* **Runs** (story pack, launcher ini local-test, `-GuestSeed profile-only`):
  * `20261208-035444-two-games-cutscene-force-follow` (point 13, row 40, `cut_mirror=0`, `cut_force=1`; PASS, 110 steps).
    Her probe of row 17 said `force would: refuse: parent private room` (the C20 negative case; read only). The host set
    row 40's gate fact in his world only and played it. Her follow teleported her 2815 m (`activated 0 (3 copies)`, `its
    Scene is to be forced active here`). 3.1 s later: `+0x260 0->1, +0x271 0->1; SetForcedActivation ok; activated 0 -> 1,
    content 3, caches 1 1 1 (1 of 3 copies)`. Her copy started on his play fact 0.6 s after that and linked. His skip
    reached her (at most 220 frames behind, 0 OTGC writes). RESYNC reason 2 was sent. The end came 7.3 s after the override
    (+0x330 back, 0 re-asserts). His autosave loaded 20 s later (world #1 -> #2), the override was forgotten, and
    `story follow verified`. She then went 2.8 km away and back to his place, and no second cut began in 60 s.
  * Regressions with `cut_force=1` as the default: `20261208-040512-two-games-cutscene-mirror` (the mirror activated her
    Scene first: the follow took the activated path, no override; caps3 0x7) and
    `20261208-040703-two-games-cutscene-follow-kind1` (row 16), both PASS.

#### Area-arrival cuts (GitHub issue #2 r5, stage 6: key `cut_follow_area_s`)

A cutscene that plays as the host arrives in an area (a section's arrival demo, a chapter end that moves him) used to be
held on the guest after 3 s: her CUTPLAN gate said `an area change is under way` or `the host is in another area`, and by
the time her section follow landed her, the plan was gone. Stage 6 keeps such a plan open while his cut still runs, and
lets her follow at the host's area-change begin where the area has an arrival point. Game side: `cut_follow.cpp`
(`GuestStartTick`'s area step, `g_area_late_cut`, `LinkWindowMs`), `scene_sync.cpp` (`AreaFollowTick`: the early follow;
the plan placed this in coop_session.cpp, but the section follow lives here) and `cut_mirror.cpp` (`GuestReq`: FACTREQ on
growth). No new game address. Pure parts: `scene_rules.hpp` (`CutFollowVerdict::area`, `CutAreaWindow`, `ClampCutAreaS`,
`FollowLinkWindowMs`, `EarlyFollowArea`, `FollowIn::early` / `origin_area` in `FollowDecide`;
`tests/scene_rules_tests.cpp` `TestAreaArrival`).

* **The area window** (`CutAreaWindow`). When the gate's wait is an area one (`CutFollowVerdict::area`, or her world is
  out and she is in the middle of an area change), the plan stays open up to `cut_follow_area_s` from its arrival, but only
  while his CUT for that plan is still on (`partner_cut` with the plan's cut number). The first 3 s are the old wait. His
  cut over before she arrives: `ended` (`his cut for this plan is over: it is not started here`); the plan is held with
  `(cut_follow_area_s: the fact mirror and the resync bring its outcome)`. Past the window: `expired`
  (`not in his area within cut_follow_area_s`). Log: `[scene] cut follow (area): the host's plan for his cut #n (<name>,
  area A) is waiting for her area (<why>; this game in area B): open up to N s while his cut runs (cut_follow_area_s)`.
* **Her arrival.** Once she is in his area the follow goes on with its windows counted from her arrival
  (`CutFollowExpired` uses it): `[scene] cut follow (area): this game is in his area (area A) X s after his plan for cut #n
  (<name>): his cut still runs: the follow goes on (a late link, no frame seek)`. A cut that ended before she arrived is
  not started. The usual route then runs (mirror, R1 / R2, the stream window, the start).
* **The late link.** A cut started after an area arrival (`g_area_late_cut`) and the host's planned cuts use
  `FollowLinkWindowMs` = 30 s (`kFollowLinkWindowMs`) + `cut_follow_area_s`, so her late copy still links with his.
  There is no frame seek: she sees the cut from its start, behind his (948 frames in the run below); his skip still ends
  hers.
* **The early section follow** (`FollowDecide`, `in.early`; its own key `cut_follow_area_early` since the r5 review,
  default 0). The guest of a `cut_follow` session with `cut_follow_area_s` > 0 and `cut_follow_area_early=1` follows
  at the host's area-change begin (no 2 s settle) when his destination is an area with an arrival point
  (`EarlyFollowArea`: 500, 510, 520, 600) or her `origin_area` (the way back). The landed guard (10 s), the incoming wait
  and the retry apply as before. Open regions keep the settle. Log: `... (at the host's area-change begin:
  cut_follow_area_early)`. In WW1 she landed 5.8-5.9 s after the host (8-14 s before). It is off by default: its only
  run with a host skip of an early-linked section intro (`20261208-044046`) left her in a guid-0 cutscene state with her
  area jump timed out, and the run the `cut_follow_area_s` default rests on (`045656`) never used it.
* **FACTREQ on growth.** With the key on, the guest's mirror asks the host again (`her scene array grew: a -> b Scenes`)
  when her scene array grows in the same world and area, so the facts of a newly streamed area's Scenes come at once.
* **Keys.** `cut_follow_area_s` (default 60 since the run below, 0..180, 0 off; clamped by `ClampCutAreaS`). The guest
  acts on it; the host uses it only for the link window. It needs cut_follow. `cut_follow_area_early` (default 0) adds
  the early section follow. The launcher writes neither. The `[config] cut_pull=` line carries both
  (`cut_follow_area_s=...`, and `cut_follow_area_early=...` at its end).
* **Test hold.** `scene 11 <s>` (hidden runs only) delays her area follow by s seconds, so a run can make the plan arrive
  while she is still in another area; `scene 11 0` releases it.
* **Runs** (story pack, launcher ini local-test, `-GuestSeed profile-only`):
  * `20261208-045656-two-games-cutscene-force-area` (point 13, row 40; PASS). The host went to Central (200), she followed,
    then her follow was held (`scene 11 120`). The host went back to area 100, set fact #38 and played row 40. Her plan
    waited (`the host is in another area; this game in area 200`), the mirror applied #38 while she was still in Central.
    5 s later the hold was released: she landed at Port Knot City, `in area 100 with the host after 31.1 s`, `this game is
    in his area 16.0 s after his plan ... his cut still runs`. Her network started and linked 948 frames behind; his skip
    ended hers (0 OTGC writes). The resync had nothing to do (`none for host cut #1 (the fact mirror alone moved her
    facts...)`).
  * Not reached: a cut that plays on arrival in a section with no intro of its own. WW1 at point 13 plays its intro and
    then cs04_s00310 with episode changes and story-follow loads (runs `043440`, `044046`, `044631`, see
    hidden-testing.md), and the point-14 row 34 Scene activates with no network (`045341`).
  * Regressions with the default 60: `20261208-051104-two-games-section-follow` (the early follow into WW1) and
    `20261208-051301-two-games-cutscene-follow-kind1`, both PASS.

#### Script-set rows, guest first (GitHub issue #2 r5, stage 7: keys `cut_arm_script`, `cut_relay_script_s`)

Her own trigger is held for the host only for an armed row (the cut relay, "Her own trigger waits for the host"). Until stage 7
that meant a hand-kept row or a scanned row whose play fact only its mission graph sets: a hold of a fact that a scene script
or a network sets could stall that script for cut_relay_wait_s (120 s). So the four class D rows of the r5 inventory, whose
play fact a scene script sets and which a node starts (no walk-in volume, no chain, no Scene condition of their own), were
host first only: she played them alone at once. Stage 7 arms them too, with a short hold. Game side: `cut_follow.cpp`
(`NewHold` / `RelayTick`: the hold's length, `PullFromAsk`: the host's give-up, `g_alone`: the alone-run gate),
`story_jump.cpp` (`PublishArmed` / `ArmedFactOf` pass the key; the lab op `story_cut 1 <row> 2`). No new game address.
Pure parts: `story_catalogue.hpp` (`kScriptArmRows`, `DemoScriptArm`, `DemoArmable`'s `script`), `scene_rules.hpp`
(`RelayHoldS`, `RelayExtraS`, `AskPullGiveUpMs`, `ClampRelayScriptS`, `CutRelayReleaseIn::script`, `AloneRunStep`,
`CutRelayHoldIn::alone_run`); `tests/story_rules_tests.cpp` `TestScriptArm`.

* **The rows** (`kScriptArmRows`, kept by name; `DemoScriptArm` checks each row's columns): 59 cs02_s01910 (mission 60),
  102 cs06_s00200 (510), 109 cs06_s00500 (590), 180 cs10_s00360 (660). Armed only where cut_rows binds them (3 and 4; 2
  binds graph-set rows only). Never a boss row, a private room row, a pause row or a chain. The cs50 NXT beats 189-194 are
  armed by decision D4's `cut_arm_beats` ("Mission beats both ways" below; default 0), not by this list.
* **The hold.** Her mission's set of one of them is held as any armed set (the bool set detour, CUTASK, the host's answer and
  his pull to her position), but only for `cut_relay_script_s` (default 20, 5..60, never longer than cut_relay_wait_s). Log:
  `... held here; CUTASK #n sent to the host; a script-set row: held up to 20 s (cut_relay_script_s)`. The host's pull for
  such a CUTASK gives up 5 s before her hold ends (`AskPullGiveUpMs`; `... (a script-set row: tried for her short hold only,
  cut_relay_script_s)`). If his own set of the row fires while he stands there (the fact mirror keeps his mission state and
  hers the same), his CUTPLAN comes and her held set is made at it: both play it linked, as for a graph-set row. Otherwise
  her set is made after the hold: `released: the host did not reach it within cut_relay_script_s (a script-set row's short
  hold); she plays <row> alone`. While his cutscene runs, the hold is kept up to its own length once more (`RelayExtraS`).
* **The alone-run gate.** A hold she was released to play alone (any row, key on) runs alone to its end: while that
  cutscene runs (`AloneRunStep`; its begin waited for up to 10 s) the hold gate is shut (`her released cutscene runs alone
  (its chain plays alone too)`), so the chain its network sets (cs02_s01910 sets cs67_s00100's play fact 14 s in) is not
  held again mid-run with a second CUTASK. Its end, no begin in time or a load opens the gate again (`the run of <row> she
  played alone is over (...)`).
* **The lab op** (critic C22). Row 59 has no walk-in, and a goto alone starts nothing, so a hidden run cannot make her
  mission set its play fact. `story_cut 1 <row> 2` (the guest of a hidden run only, lab tier with redirected saves) sets the
  play fact as HER mission does: through the bool set itself, not marked as the mod's set, so the detour sees a mission set.
  It needs the row's network in its wait loop, starts no watch of its own and reads the fact back (`0 -> 0 (held back: her
  cut relay holds it)`).
* **Keys.** `cut_arm_script` (default 1 since the runs below; 0: she plays those rows alone at once, and no alone-run gate)
  and `cut_relay_script_s` (default 20, 5..60, clamped by `ClampRelayScriptS`). The guest arms and holds; the host uses
  `cut_relay_script_s` for his pull's give-up. Both need cut_follow and cut_relay. The launcher writes neither; the
  `[config] cut_pull=` line ends with `cut_arm_script=... cut_relay_script_s=...`.
* **Runs** (story pack, launcher ini local-test, `-GuestSeed profile-only`, `ini cut_arm_script=1`, point 13, row 59; the
  guest at the row's scene origin, the host at the spawn 299 m off, inside the scene's 380 m radius):
  * `20261208-054416-two-games-cutscene-relay-script` (PASS, 94 steps). Her `story_cut 1 59 2` was held (`0 -> 0`),
    CUTASK #1, the host answered wait (his copy present) and his pull put him at her position at once. His
    `story_cut 1 59 1` (as his mission does) fired his own copy 2.4 s later (`this game's own trigger fired at its place`),
    his CUTPLAN came and her held set was made at it 2.5 s after the hold (`her held play fact set released at the host's
    plan`). Both linked on sqCs67S00100 (the chain); his skip ended hers, 0 frames behind, 0 OTGC writes, `cut resync: none`.
  * `20261208-054620-two-games-cutscene-relay-script-alone` (PASS, 66 steps). The same hold and pull, but the host fired
    nothing: his pull went back after 5 s (`she waits as before`). Her hold was released 20.0 s after it (not 120 s), she
    played row 59 alone, its network left its wait loop at once, and the chain's set of cs67_s00100 (14.3 s in) was not
    held (the alone-run gate); `the run ... is over (its cutscene ended)` 17.7 s after the release.
  * Regressions with the default 1: `20261208-055236-two-games-cutscene-follow-rows3` (row 59 host first, now armed on her
    side: her follow's own set passes) and `20261208-055459-two-games-cutscene-relay-guest-first` (a graph-set row's hold),
    both PASS.
  * Not run: rows 102, 109 and 180 (no seed reaches missions 510, 590, 660 in their state), and a real script set of row
    59 (the lab op stands in for her mission, `story_cut 1 59 1` for his).

#### Stage 8: the cut_rows=4 rows (GitHub issue #2 r5, stage 8: key `cut_rows`, default stays 3)

Stage 8 was to prove in game the rows whose data stage 0 added (`DemoRow::since` 4, the class I `ok4` / `boss4` reviews, the
X2 rows) and then move the `cut_rows` default from 3 to 4. Nothing was built: the work is the runs. Only one of the three
planned runs could be made to pass, and its proof covers one row's data; the other two cannot reach their cutscene with
the seeds and tools there are. **`cut_rows` stays 3 by default**; `cut_rows=4` remains an opt-in.

* **Run 1, the point-14 force** (`story-cut-force-14`, solo, `dev_tools=1`; critic C23: the point-14 census, run
  `20261208-045120-story-cut-census-14`, picked the rows). Of the since-4 rows only row 24 cs03_s00150 is present and
  forceable at point 14 (post-game, area 200). `20261208-061101-story-cut-force-14` (PASS, 57 steps):
  * Row 24: `story_cut 5 24` (4078 m), the probe `force would: ok` in range, `story_cut 7 24`: `+0x271 0->1;
    SetForcedActivation ok; activated 0 -> 1` on stage 0's Scene b892690c, and 0.3 s later its network a99afbc5 (the row's
    network) spawned and ran its wait loop: **the Scene GUID stage 0 found is that network's Scene**. The play fact
    (ldfp_00140_play_cs03S00150) was taken and the network left its wait node 0.26 s later, but **no cutscene began** (gs
    0x40 never in 29.5 s, the network busy all along): past its wait node the network runs node graphs that read mission
    140's script `lds_00140` and its ldf_00140 facts (the archive: `sqn_00140_demo_cs03_s00150.core`, `NodeGraphNode`s
    with `DSStringHashResource lds_00140`), and mission 140 (Episode 3, Order 18) is long finished at point 14. `story_cut 2`
    stopped it; `caches restored (1 of 1 bytes put back)`, forced state back to 0.
  * After the restore the Scene still reads `activated 1 (predicted 1)` with caches 0 1 0: `+0x29B` (set by the spawn)
    short-circuits the relation (critic B's note on F870). A restored override therefore leaves the Scene active until
    the world reloads; the follow's override (stage 5) leaves that to the resync load anyway.
  * Refused as the data says (`story_cut 6`): row 64 cs76_s00420 and row 110 cs06_s00900 `not force_safe`, row 126
    cs08_s00100 `parent private room`. Rows 20, 133, 195 and 196 are not in the area-200 world (`story_cut 4`: not loaded).
  * The first try, `20261208-060600-story-cut-force-14` (FAIL), waited for row 24's cutscene root and found the above.
* **Run 2, row 24 followed (`two-games-cutscene-row24`): not run.** The host's CUTPLAN is decided at his cutscene's begin
  (`cut_follow.cpp` HostTick, `PickPlanStart` at the cut's `begin_ms`), and run 1 shows his row 24 network does not begin a
  cutscene at point 14. No story-pack point has mission 140 in progress; it needs an Episode 3 seed (docs/playthrough-plan.md
  "Seeds to capture").
* **Run 3, the X2 row 195 cs76_s02450 (`two-games-cutscene-x2-76s02450`): not run; the idle start cannot work for it.** The
  probe `20261208-061304-story-cut-x2-probe` (solo, point 13, PASS as a read): its Scene abbb0936 is activated at point 13
  (`ldfp_00065_progress`=1), and with Sam at its origin the Scene's content spawned (content 1, `+0x29B` 1) but **no
  network** came in 36 s (`network cca2f852...: 0 of the 0 in the registry`). The archive shows why: the network entity is
  spawned by the Scene's script (`scn_m00065_sqcs76s02450_script.core`: `MsgMissionSceneFromSequence`, `MsgDSSceneCustom`,
  a `BuildingPostId`) when mission 65 (Order 6) delivers at its post, and the sequence ends on a result screen
  (`DSDispResultGraphServiceFromSequenceEventResource`, `KJPMenuPauseSequenceEventResource`, a message back to
  `lds_00065`). So `DemoSelfStart`'s premise (it starts itself once its Scene is active) does not hold for row 195: the
  guest's world never gets that message, so a CUTPLAN idle start finds no network there; with cut_rows=4 her follow would
  teleport her to the host's delivery post (her Scene is active) and then hold. Row 195 needs a new review (not
  followable; `per player` like the other result screens) before `cut_rows=4` becomes a default.
* **What a later flip to 4 needs:** row 195 re-reviewed, an Episode 3 seed for the row 24 follow (and seeds for the
  class I rows, Episodes 8-14), then runs 2 and 3 (or their replacements).

#### Review fixes (GitHub issue #2 r5, after stage 8)

Two review lenses read stages 0-8; the fixes below are in the guest's code only (the host's world is still never written).

* **A replaced plan's run is still ended** (`scenerules::CutOrphan`, `cut_follow.cpp` `ResyncTick` / `CloseOrphanRun`).
  A CUTPLAN for the host's next cut that comes while her followed copy still plays replaces `g_guest`, so `GuestPlayTick`
  no longer watched the old run: its end diff, its containment's end (`cutdiff::RelaysHeld` stayed true: deliveries,
  MATS / GBUILD and the hand-over held for good, Steam stats blocked), its resync ask and a forced Scene's restore were lost,
  and the stuck-copy escape could later skip an unrelated cutscene of hers. Now the run's own watch ends it once her copy
  and every cutscene here have been gone `kCutOrphanIdleMs` (2 s), or at the 10 min watch cap; a new follow's start ends an
  older open run first. Log: `cut follow: the followed cutscene of host cut #n is over here (its plan was replaced by the
  host's next): its end is made now`. Fallback in `cut_diff.cpp`: a containment its copy's end never reached ends when her
  world is replaced (`coop::LocalWorldSerial`) or after `kContainCapMs` (11 min) (`ContainStale`).
* **The override writes only the Scenes it saved** (`cutmirror::ForceLiveDecide`, `ForceEntryLive`; `story_jump.cpp`
  `ForceLiveNow`, `EntryLive`). `LocalWorldSerial` moves only on the mod's own loads; a section follow, a death retry or a
  Knot Space return rebuild her world without it, and a pooled Scene can come back at the same address. The override now
  keeps each Scene's GUID (+0x98) and the local player entity and current area at its start. Before every re-assert,
  restore or +0x330 call it re-reads the GUID (ReadProcessMemory) and requires the same player and area: another world
  forgets the override (nothing written, nothing restored); loading, an area change under way, no player or the scene
  manager shutting down skip the write (an end made then leaves +0x330 for the restore or the resync load). The follow's
  `cut force: ... is gone (this world was replaced ...)` line now also covers a forget seen before the serial moved.
* **AutoStart flips refuse** (`cut_mirror.cpp` `FlipsIn`). An uncatalogued child or sibling Scene the override would
  activate with it (critic C19) and whose +0x208 AutoStart is set now sets `ForceFlip::self_net`, so `SceneForceGate`
  refuses (`... a self-started network`). The rows proven so far (40, 24) predict no flip; of the force-ok rows in the
  censuses only row 128 predicted one.
* **No registry walk for a decision it cannot change** (`MirrorBusyNeeded`). `reader_busy` / `force_busy` are filled only
  when `MirrorFactDecide` without them is a set; a rising-only fact she has and he lacks no longer walks the network
  registry 4 times a second.
* **The follow waits for a stale mirror** (`MirrorGateStale`, `MirrorRowIn::stale`). While the mirror's gate is shut for a
  passing reason (not in the world, loading, an area follow, the host's save coming) its decisions are cleared; until one
  evaluation after it opens (with the allow-list resolved again) `RowPendingMs` answers `kMirrorPendingMs`, so the follow
  waits instead of the inactive hold or the override. The shut gate is looked at every 100 ms (`kMirrorStaleRetryMs`).
* **The guest's mirror needs `cut_follow`** (`MirrorInstall`): without the follow there is no hold of a nested play-fact
  set (C16) and no resync. Log: `cut mirror off (cut_follow=0: the guest's mirror needs the cut follow's hold and resync)`.
* **The host reads his facts only for a partner that takes them** (`HostTick`): no game fact get at 4 Hz with a v1.0.4
  guest, a guest with `cut_mirror=0` or no partner.
* **The early section follow has its own key**, `cut_follow_area_early` (default 0): see "Area-arrival cuts".
* **Run:** `20261208-070304-two-games-cutscene-force-follow` PASS (110 steps), the stage 5 proof again with the override's
  new checks: forced, linked, `ended ... its forced state back to 0: ok`, reason 2, the host's autosave loaded, `the
  override ... is gone (this world was replaced ...)`. `20261208-070006` failed only on that last line (the forget came at
  the load's start, before the serial moved); the follow's line was fixed.

#### Mission beats both ways (GitHub issue #2 extra D4: key `cut_pull_beats`)

Round 48 decided that a mission beat (`storycat::DemoBeat`: a cs5x-cs7x demo of a mission folder with its own play fact) is
followed host first only: the host's plan follows it, the kind 1 pull refused it on both sides (`a mission beat (cs5x-cs7x):
the host's plan follows it, never a pull`). The user's decision D4 (issue #2, the extras round) pulls them both ways like a
main story cut. Pure parts: `scene_rules.hpp` (`CutPullIn::beats`; `CutPullGate`'s beat check now `root_beat && !beats`),
`story_catalogue.hpp` (`kBeatArmRows`, `DemoBeatArm`, `DemoShortHold`, `DemoArmable`'s `beats`); game side: `cut_follow.cpp`
(`PullGateTick` feeds the key; the played-here probe and the activation gate now also run for a beat; `NewHold` /
`PullFromAsk` give an armed beat the script rows' short hold; `ArmBeats`), `story_jump.cpp` (the armed table passes
`ArmBeats`). No game address, no new write: the pull only places Sam, as for any story cut.

* **The pull.** With the key, the partner's kind 1 cut whose root is a beat's goes through the rest of the kind 1 gate:
  positional (walk-in or area: 40 cs50_s01010, 43-47 cs56_s50110-s50150, 63 cs53_s12010, 65-68 cs53_s00300-s00410,
  189 / 191 / 193 cs50_s56000-s56020), reviewed, not a boss row, its Scene activated here (or its mission in progress), not
  played here. The host pulls for her beat (guest first). The guest pulls for his only where the plan does not lead it: a
  followable beat waits for his CUTPLAN and defers to it as any followable row (`the host's plan leads it`), so host first
  stays the plan's. Node and chained beats (41, 42, 49, 190 / 192 / 194) have no place to put Sam at and are never pulled.
* **The fallback.** The host's pull for her held CUTASK never refused a beat: her relay arms the hand-kept beats 40-49 since
  v1.0.3, and their CUTASK pulled him then as now. The key does not touch it: with `cut_pull_beats=0` her held set of rows
  40-49 still sends CUTASK and still pulls the host to her place (as in v1.0.3). `cut_pull_beats=0` stops only the kind 1
  pull of beats (and leaves rows 189-194 unarmed); for no beat pull at all, turn her `cut_relay` off.
* **Rows 189-194 armed.** The cs50 NXT beats of missions 1010 / 1020 / 1030 (cs50_s56000 / cs50_s56010 / cs50_s56020, walk-
  ins whose play fact the walk-in script and the mission graph set, and the three cs50_s56100 copies after them, script-set,
  node) were never armed: a scanned row is armed only when its mission graph alone sets the play fact. With
  `cut_arm_beats=1`, `cut_pull_beats=1` and `cut_arm_script=1` (`cutfollow::ArmBeats`) her set of one of them is held like a
  script-set row's (`cut_arm_beats` defaults to 0: see "Review fixes (D1-D4)" below; unheld, the kind 1 pull still takes
  189 / 191 / 193 both ways):
  CUTASK, the host's answer and his pull to her position, his own set sends his plan and both link; else she plays it alone
  after `cut_relay_script_s` (20 s). Logs: `... held here; CUTASK #n sent to the host; a mission beat (cut_pull_beats=1):
  held up to 20 s (cut_relay_script_s)`, the host's `... (a mission beat: tried for her short hold only,
  cut_relay_script_s)`, and at install `cut relay for mission beats on (...)` / `off (...)`. Kept by name (`kBeatArmRows`;
  `DemoBeatArm` checks each row's columns: a beat, reviewed ok, not boss / room / chained, a play fact, walk-in or node).
* **Keys.** `cut_pull_beats` (both roles; default 1 since the run below, 0 until then; 0 is round 48's rule for the kind 1
  pull and leaves rows 189-194 unarmed; the CUTASK fallback is unchanged). `cut_arm_beats` (the guest; default 0; split off by
  the review fixes: rows 189-194's hold has no run). The launcher writes neither; the `[config] cut_pull=` line has
  `cut_pull_beats=...` and ends with `cut_arm_beats=...`; both on both testenv
  allow-lists. The run's own switch `cut_relay` was added to the launcherini test switches.
* **Run** (story pack point 13, launcher ini local-test, `-GuestSeed profile-only`, `ini cut_pull_beats=1`,
  `@guest ini cut_relay=0`): `20261208-080230-two-games-cutscene-pull-beat` PASS (101 steps, 90 s). Row 40 cs50_s01010
  (a beat, area trigger, mission 75). The host set its gate fact #38 in his world (a hidden-run dev op), the mirror applied
  it in hers; the host stood at the row's scene origin, the guest 15 m east, both networks in their wait loops. Row 40 is
  hand-kept and armed, so her relay is off in this run: her set is not held, as a walk-in script's set that never reaches
  the detour (run 20261207-211309), and the kind 1 pull is what is tested. Her `story_cut 1 40 2` (`0 -> 1 (made: not
  held)`) began her copy (kind 1, root sqCs50S01010); the host's pull took the root at once (`its Scene ... is activated 1
  here`), placed him 14 m on at her place, his `story_cut 1 40` (the stand-in for his mission's set: row 40's area trigger
  does not set its play fact at point 13) began his copy 1.3 s later (`this game's own trigger fired at its place`); his
  CUTPLAN found hers `already plays linked with his`; linked on both; his skip ended hers (`skipped here too`). No mission
  beat refusal on either side; saves unchanged, 0 game-server write requests. `20261208-080027` was the same run and passed
  every functional step; it failed only on a `Sam is in the air` check that the host's own 2.8 km `story_cut 5` goto from the
  spawn trips (it snaps to z 500 and lands at +2 s), which the scenario no longer checks.
* **Regression** with the default 1: `20261208-080735-two-games-cutscene-force-follow` PASS (110 steps; row 40 host first:
  her pull now reaches the activation gate, `not for the host's cut #1: its Scene's condition is false here (activated 0)`,
  and the follow forces her Scene and links as before).
* **Not run:** rows 189-194 in a game (no story pack point reaches missions 1010-1030: unit tests only,
  `tests/story_rules_tests.cpp` `TestBeatArm`), a beat's real walk-in (41-47's Scenes are inactive at points 10-13), a
  guest-side pull for a beat the plan does not bind (unit tests).

#### The host's order start mirrored (GitHub issue #2 extra D2: key `story_guest_order_mirror`)

Before D2 the host's order start reached her world only with his follow save (seconds to minutes later; "Order changes and
the host's follow save"), so a cut of that order that needs it in progress could not be pulled or followed on her side in the
meantime. The user's decision D2 (issue #2, the extras round): her world mirrors the host's main order START; its success
stays his only. Writing mission state into her world is allowed (a throwaway copy of his save); his world, any real save and
the game server are never written. Pure parts: `story_rules.hpp` (`OrderMirrorIn` / `OrderMirrorDecide`,
`LockPassesHostOrder`, `TerminalStartReturn`, `MirrorDiscount`, `MirrorPieceNew`, `ParseOrderMirror`), unit-tested in
`tests/story_rules_tests.cpp` `TestOrderMirror`; game side: `story_lock.cpp` (`MirrorTick` in the lock's Tick, `MirrorStart`,
`PassHostOrder` in `H_Start`), `story_jump.cpp` (`MirrorOrderOf`: her copy of the order by story_order_id's lookup, the story
tools' world gate), `cargo_strip.cpp` (`OrderPieces`, `MirrorDelete`), `coop_session.cpp` (`StoryCleanBlock`), `cut_diff.cpp`
(the discount).

* **The id.** Nothing new on the wire and nothing from her to him: the host's ORD1 (his orders in progress, main / sub, his
  done list; sent at once on a change and every second) already names it. The guest reads it on her game thread at 4 Hz.
* **The gate** (`OrderMirrorDecide`: go / wait / no, each with its reason, logged when it changes): the key; the guest of a
  host-held save with the guest lock on; not her own New Game opening; a fresh ORD1 that lists the id as a main order in
  progress, not in his done list, in two ORD1 sequences or for 2 s; her world ready for 5 s with the same world serial; her
  game clean (`coop::StoryCleanBlock`: no cutscene, load, terminal, pause or cuff menu, private room, ride, fight...; no save
  of his arriving or waiting; no followed cutscene running; the story tools' world gate); the start's own terminal flag
  clear (flow manager `[0x147C0D6C0]` +0x58 bit 1, the first test of the start's terminal branch at `0x1433B8173`); her copy
  read: in her main / sub list as main with the same Order No., mission info present, not in progress, not completed, its
  attempt state below 2 (the drain's start acts only then); its episode not later than hers (an episode is never set: his
  follow save brings it; point 13's Order 39 needs episode 4 and waits for his save); its order point, if any, in her area;
  at most 3 tries per id per world, 10 s apart. A load of his save (her world serial) starts every count again.
* **The start (B, value 2 and 3).** Her game thread reads the DSMissionSystem global `[0x147C0AFF8]` (the rip at
  `0x1433CD998` checked), re-classifies the id in its main / sub list (main, the same Order No.) right before the call, and
  calls the game's own order start `0x1433B80A0(MS, id, 0, 0)` (as the story graph's RequestDSMissionStart does) through the
  guest lock's MinHook trampoline, so the lock's refusal is not in the way, under `__try`. 1 queued, 0 refused by the game's
  CanStart (logged, retried), a fault turns the mirror off for the run. The start makes no network call, save or fact write
  itself; the order's graph program then runs in her world. A watch reads her copy at 2 Hz: `started here: attempt 4`, or
  `stalled` after 30 s.
* **Her copy of the host's order cargo.** The start makes the order's cargo in both worlds (Order 3's body bag: run
  `20261208-083410` logged `DUPLICATE`). The pieces of the order in her whole baggage array (held or not) are listed at the
  start request; 3 s after it every new one (not there before, by baggage index) is her world's copy of his cargo and, with
  `strip_order_cargo=1` (the launcher's, "Order cargo is the host's" G50), goes through the game's own DeleteBaggage
  (cargo_strip's checked path: never a piece on her Sam, never a granted proxy G69, only a state the request takes); once
  more at 8 s if one is left. At 15 s: `no duplicate (N copy(ies) of the host's order cargo deleted here)` or `DUPLICATE`, and
  her copy's attempt (`still running` or `BROKE`, with a Game Over / faint state named). `strip_order_cargo` 0 or 2 keeps the
  copy (logged, and `DUPLICATE` at 15 s). Review fixes: the delete is made only for a proven order
  (`storyrules::kMirrorDeleteOrders`: Order 3; any other order's copy is `kept (the copy's delete is proven for Order 3
  only: ...)`, `DUPLICATE` at 15 s, as a cargo loss could fail her copy of it); each pass runs only if her world is still
  clean right then (`MirrorDeleteDecide`: the same world serial, her world ready, no save of his on its way or loading, the
  story clean gate, no Loading / Setup / AreaChanging, terminal, menu, cutscene or Game Over bit), else `the delete pass
  waits: <why>`, and a pass still blocked at +13 s is `DROPPED` (her copy kept); a piece list with an unreadable chunk is not
  whole (`cargorules::ChunkedCount`: nothing counts as new, nothing is deleted).
* **Her own start of it (A, value 3, opt-in).** `H_Start` lets her own game's start of a main order the host has in progress
  through the lock (an atomic allow-list the game thread writes from his fresh ORD1, read off the game thread with atomics
  and mem reads only), unless a terminal made it: its return address is one of the terminal's call sites (`0x142DD2FB5`,
  `0x142DD06D6`, `0x142DE0059`; the three calls byte-checked, a miss turns off only A) or her game state says
  TerminalOperation / Simple. `[story] guest lock: her game's own start of main Order N (id I) runs: the host's order in
  progress (D2, ...; caller 0x...)`. No run has her graph start his order (needs an order-start cut seed): unit tests only.
* **Success, failure, cancel.** Success (`0x1433B82D0`) stays refused by the unchanged detour, also for a mirrored order. Fail
  (`0x1433B75E0`) and cancel (kind 2, standard orders only) are not hooked: as for an order loaded from his save, her world
  only, her saves redirected and refused, the timer hold applies, his follow save puts her back.
* **Containment.** `cut_diff` discounts the starts the mirror made (or let through) in her current world
  (`storylock::MirroredIds`, `storyrules::MirrorDiscount`): a mirrored start in the 30 s after a followed cutscene neither
  extends the wide lock nor asks a resync (`[story] cut diff: <when>: N order start(s) the order mirror made from the host's
  not counted (moved 0x.. -> 0x..)`). Unit-tested only (no run had a followed cutscene and a mirrored start together).
* **Lines** (guest): `[config] story_follow=... story_guest_order_mirror=N` (appended last); `[story] order mirror on
  (story_guest_order_mirror=N: <text>): <B>; <A>; ...` / `[story] order mirror off (story_guest_order_mirror=0): ...`;
  `[story] order mirror: byte check FAILED: <site>: its start is off|her own start of his order stays refused`; `[story]
  order mirror: the host's Order N (main|sub, id I): waits|not mirrored: <why>`; `... in progress (ORD1 #s, T s old): start
  requested here (her attempt A, episode E / hers H; her pieces of it: P)` / `would start here (log only, ...)`; `[story]
  order mirror: the host's Order N (id I) started here: attempt 4 after T s`; `... +T.t s|+15 s: its pieces in her world:
  ...`; `[story] order mirror:   #idx: 0x<NameCode> attr a case c order I state s holder h: deleted (DeleteBaggage)|NOT
  deleted: <why>|kept (strip_order_cargo is not 1)|kept (the copy's delete is proven for Order 3 only: ...)`; `... +T s: the
  delete pass waits: <why>` / `her world is clean again: the delete pass runs` / `the delete pass is DROPPED (<why> for 13
  s): her copy of the order cargo is kept`; `[story] order mirror OFF for this run: the start of Order N (id I)
  FAULTED`. The host logs none of these. Nothing is drawn: her info log already shows the ORD1 notice `Order undertaken`.
* **Key.** `story_guest_order_mirror` (the guest of a host-held save; 0 off, 1 log only, 2 start, 3 start and pass-through):
  default 2 since the runs below, 0 until then; 3 stays opt-in. The launcher writes none; on both testenv allow-lists, and
  `story_follow_quicksave` became a launcherini test switch for the run.
* **Run** (story pack point 11, launcherini local-test, `-GuestSeed profile-only`, `ini story_follow_quicksave=0`,
  `@guest ini story_guest_order_mirror=3`): **`20261208-084511-two-games-order-mirror` PASS** (86 steps, 109 s). The host
  completed his Order 2 by request and started Order 3 (id 30); her ORD1 took it, `start requested here` 1.1 s after his ORD1
  listed it (ORD1 #26, 0.1 s old), attempt 1 -> 4 in her world 0.5 s later; +3 s: one new piece of order 30 (`#34:
  0x770C1626 attr 0 case 6 order 30 state 1 holder 0`, the President's body bag) deleted; +15 s: 0 pieces left, `no
  duplicate`, her Order 3 still running; her `story 0` lists Order 3 (main, id 30); her lab complete of Order 3 refused by the
  lock, still in progress and her done crc unchanged 5 s later; then his own save (story_save 1) was offered, she loaded it,
  `story follow verified ... Order 3 (main, id 30)`, her mirror `not mirrored: already in progress here`, no MISMATCH, no
  cut resync. 0 game-server write requests, saves unchanged, Steam stats guard on (both), no crash. `20261208-083410` (the
  same run before the copy's delete was built) failed on its `DUPLICATE`; `20261208-084219` passed the run without the
  follow-save phase.
* **Regressions** with the default 2: `20261208-085336-two-games-follow-save` PASS (point 13: his Order 39 `not mirrored: it
  needs a later episode than hers`; his follow save unchanged), `20261208-085501-two-games-guest-lock` PASS (unchanged).
* **Not run:** option A (value 3) on a real start of her own graph; a walk-in cut of a mirrored order firing for her or the
  kind 1 pull linking on it (Order 3 has no start cut at point 11; an order-start cut seed such as ep2-order130 / row 62 is
  not in the story pack); the cut_diff discount; an order whose start area or episode differs (unit tests); a fail of a
  mirrored order in her world.

#### Fewer teleports (issue #27) (GitHub issue #27 "Teleporting to other player randomly")

The report: the guest was teleported to the host out of the blue, mostly right after leaving a private room or a safe house,
and for cutscenes far away or only a few seconds long. The causes: pending moves (the fast travel follow, the story follow's
teleport, a cut pull with no distance limit, the host's plan) waited while she was in her room (`game::PlacementGate`) and
fired the moment she left it; the pull had no distance limit and retried for 10 s. What changed (keys in `config.hpp`):

* **The private room together is removed** (`room_together.cpp`, its rules and tests, the keys `cut_room_together`,
  `cut_room_exit`, `cut_room_return`, the dev op `dev_room`, the `room-together-*` scenarios). It never had a working entry
  route (section below), and its link window and exit were the room-side moves of this issue. The flashback follow
  (`cut_movie_follow`, D3 below) moves no Sam and stays on.
* **`cut_pull_max_m` 120** (was 0, no limit): a pull from farther is refused (`cut pull: not for ...: the place is farther than
  cut_pull_max_m (the place N m from here, the cutscene N s)`). 120, not 100, so the prologue's pull of a guest still at the
  spawn (105 m) stays. The far pulls of the older scenarios (`two-games-cutscene-pull-kind1`, `-pull-beat`, `-relay-kind1`,
  `-relay-script*`) set `ini cut_pull_max_m=0` to keep testing the pull itself. A transient refusal is now given up after 4 s
  (`kCutPullRetryMs`, was 10 s).
* **`cut_short_s` 15** (0 off): a cutscene shorter than this moves nobody: no pull (`a short cutscene (under cut_short_s):
  nobody is moved for it`), and the host's plan for it is followed only when her copy can start without a teleport (else
  `cut follow: held: a short cutscene (under cut_short_s): no teleport, she plays it only when near (<row>, N s; N m away)`).
  The length is the demo row's longest root (`storycat::DemoRowSeconds`, StopFrame at 60 frames a second; 40 of 193 rows are
  under 15 s); a row or root with no known length, and an in-game lead-in (kind 2), count as long.
* **`move_room_guard` 1**: no automatic move of either game's Sam (the pull, the plan's teleport, the fast travel follow, the
  story follow's / Game Over's / Retry's teleport to the host, the faint regroup, the section arrival's placement) while
  either player is in a private room, within 10 s of leaving one, or while either plays a private-room passage (a root of
  class `room`, or the lift cut-ins `sqCs50S00910`..`00914`). A refused move is dropped, never made later, with three
  exceptions (review fix, 2026-12-09):
  * **Her own Game Over, the host's Retry and New Game together** are moves she expects (the user's decision (b): a guest who
    dies reloads and teleports back to the host as before). Their teleport waits while the guard refuses (he rests in his
    room, or left it under 10 s ago) and goes once it clears, at most 5 minutes (`scenerules::GuardedTpStep`,
    `kGuardHoldMaxMs`); her info log says once "You join the host when he leaves his private room." Log: `[coop] guest: Game
    Over: the teleport to the host waits: <why>` and later `teleport to the host ... (it waited for the move guard)`. The
    Retry's teleport now also goes through the guard and the fade (it did not before). Rerun 2026-12-10:
    `20261209-234502-two-games-guest-gameover` PASS (her Retry's redirect, then `[move] fade: cover #1 (Game Over)` and the
    teleport 372 m to the host, faded in 0.70 s after; then her real Game Over's redirect). The hold itself (the guard
    refusing) is unit-tested only: a hidden run cannot leave a private room.
  * **The fast travel follow waits** (it was never dropped by the guard): every fast travel of the game ends in the
    destination's private room, so his FAST end always arrives while he is in his room. She was told at his FAST end ("you
    are taken to them"); her follow waits for his live pose out of the room, plus the guard's 10 s, at most 90 s from his FAST
    (`kFastAutoMs`), then the hold-F offer as before. It is dropped when her own room state changes since his FAST (`fast
    travel follow: dropped`). So up to 90 s after his trip she can still be placed beside him; that is the follow she was told
    about, not a random move.
    **`ft_room_offer`** (2026-12-10, default 0, unit-tested only): when he SITS in the destination's room (still in it 30 s
    after his FAST end, `kFastRoomSitMs`; a quick walk out by the lift keeps the automatic follow), her follow is never made
    as an automatic teleport later: it waits for him (no 90 s offer while he is in there or out under 10 s; at most 5 minutes,
    `kFastRoomHoldMaxMs`, then `fast travel follow: dropped (the host stayed in his private room ...)`) and becomes the
    hold-F / pad X regroup offer once the guard clears (`fast travel follow: the host is out of his private room (...;
    ft_room_offer=1): regroup offer #n`). Pure parts `FastRoomSat`, `MoveGuardPartnerRoom` and `FastFollow`'s `host_room` /
    `host_room_held` in `scene_rules.hpp`. The default stays 0 because no hidden run gets a fast travel to its end (run
    `20261204-160842-two-games-fasttravel-follow`: the host's game stays black in PrivateRoom|FastTravel|Setup).
  * The story follow's teleport and every other guarded move are dropped.
  Log: `[scene] move guard: automatic moves refused: <why> (move_room_guard)` and `... allowed again`.
* **The host's story cutscene still takes her from anywhere (on purpose).** The host's plan (his CUTPLAN) for a story row of
  `cut_short_s` or longer still teleports her to his scene from any distance (run `20261209-121038`: 859 m), under the game's
  fade: the user's decision is that story cutscenes play 1:1 for both players (issue #2). What changed is that short rows,
  rooms and the 10 s after a room no longer move her, a pull is limited to 120 m, and the move is faded. A player who prefers
  no far follow can set `cut_follow_max_m` (review fix, default 0 = no limit; > 0: a follow farther than that is held:
  `cut follow: held: farther than cut_follow_max_m: no teleport, she plays it only when near`). Opt-in, unit-tested only.
* **`story_follow_near_m` 30**: after a story follow's load, no teleport to the host when she is already that close
  (`story follow: no teleport to the host: she is N m from him already`): the load of his save puts her at his place.
* **`move_fade` 1**: every remaining automatic move except the cut pull (its own trigger starts a cutscene 0.1 s later) is
  covered by the game's OWN screen fade, the one its mission scripts call: DSUINodeGraphBindings `FadeOutScreen`
  0x1430549A0 (Black, Immediately) right before the move, `FadeInScreen` 0x143054950 (Black, Middle) 0.7 s later, the fade
  state 0x142FFFCC0. `move_fade.cpp`: 23 byte checks (the bindings' registration names both, their jumps, the fade object
  [0x147C00128]+0x3E8, the UI layer list [0x147BC7568] both bodies read); the fade object and the layer are walked with
  mem::Read before any call (the getter asserts and the layer lookup dereferences unchecked); skipped while the game's own
  fade runs; a miss turns only the fade off. No mod-drawn panel. Debug action `Move fade` (0 status, 1 a test cover).
* Pure parts in `scene_rules.hpp` (`CutShort`, `MoveGuardWhy`, `FastFollowRoomDrop`, `StoryTpNear`, `GuardedTpStep`, the
  short / guard / far verdicts of `CutPullGate` and `CutFollowNext`), unit-tested in `tests/scene_rules_tests.cpp`; the lengths and passages in
  `tests/story_rules_tests.cpp` (`TestCutLengths`).
* **Runs** (saves unchanged, no OTGC write, 0 game-server writes in each): `20261209-115622-two-games-cutscene-pull-far`
  PASS (the host's 30 s row 942 m away: her pull refused, no teleport; the fade test cover none -> black -> fading in ->
  none), `20261209-115917-two-games-cutscene-short` PASS (`cut_short_s=60` over that row: her follow held, nothing moved),
  `20261209-120032-two-games-story-follow` PASS (0.0 m after the load: no teleport), `20261209-120204` and
  `20261209-121038-two-games-cutscene-follow-kind1` PASS (the 30 s row's 859 m plan teleport kept; the second with the fade
  over it), `20261209-120318-two-games-flashback-follow` PASS (with the guard's lines on both games),
  `20261209-120532-two-games-move-fade` PASS (the story follow's teleport covered by the game's fade).
* Not proven in a game: a real pending move dropped by the guard after a room or safe house (no hidden run can walk out of
  a room: unit tests), the fast travel follow's drop, the fade over the fast travel follow, the regroup and the arrival.

#### Private room together (D1), removed (GitHub issue #2 extra D1: keys `cut_room_together`, `cut_room_return`, `cut_room_exit`)

**Removed for GitHub issue #27** (section above): the code, keys, dev op and scenarios are gone; the record below stays.

Goal: when the host's story room row is planned, the guest's game enters her own private room (only when her Sam is free: no
vehicle, not carried, no fight, cut, terminal or menu), the row plays in both rooms and links, and she goes back where she
stood. Route W (the RE report): the game's story command WakeupPrivateRoomStateById 0x1433CA730 on her game thread.

* Pure parts: `room_together_rules.hpp` (`EntryDecide`, `PickPoint`, `WatchStart` / `WatchStep` with the 45 s black stall and
  the 30 s no-progress stall, `ReturnDecide`, `LinkWindowMs` (120 s for a story room row while a room visit is recent),
  `OwnerHeld`, `RowPendingWhy`), unit-tested in `tests/room_together_rules_tests.cpp`; the bound rows are
  `storycat::DemoRoomSync`: the reviewed room_parent story rows plus the 13 class G true story cuts (`kRoomStoryRows`); the
  feature intros 54-57 and every idle beat stay per player (`tests/story_rules_tests.cpp` `TestRoomStoryRows`).
* Game side: `room_together.cpp` (4 sites + 5 RIP targets, a miss turns only this off; every pointer read with mem::Read;
  the call under SEH), the link window in `scene_sync.cpp`, the fact mirror's owner hold in `cut_mirror.cpp`, the dev op
  `dev_room` (dev-tools.md).
* **R1 failed** (runs `20261208-093321-room-together-wakeup`, `20261208-094509-room-together-wakeup`, hidden-testing.md): from
  the open world the command starts record 1 of the flow manager, and the game shows PrivateRoom with the HUD gone, but no
  load, setup or room follows. Its vtable 0x143ED5140 is the room's own 3-state flow (state table 0x144DE87F0: enter, idle,
  leave); nothing in it loads the room or moves Sam: the lift's area change (DirectIntoPrivateRoom, then the room load)
  does that before the flow starts, and the story scripts call the command only when Sam is already there. So
  `cut_room_together` stays 0, R2 was not run and both roles keep round 48's own room each. What is left is Route L (the
  lift's area change into the room), not built: its entry point and the safe way back still need RE.
* **2026-12-08 resume (the user's decision (a): she enters and leaves her own room with the host; new key
  `cut_room_exit`, default 0).** Routes built in `room_together.cpp`, none passed, so every key stays 0:
  * Route T (`cut_room_together=1`, the terminal item's own calls): run `20261208-160524-room-together-route-t`: the room
    flow runs and the game shows PrivateRoom, nothing is drawn, STALL after 30 s.
  * Route S (`cut_room_together=2`, the player request P+0xFEA4 PrivateRoom / +0xFEB0 the point / +0xFEB4 its room that
    the game's own post-load entry reads): `20261208-161420` (the request alone: nothing in 45 s), `20261208-162632` (with
    the bed state's +0x164 bit 0, as the save restore 0x1427BF590 sets it: the flow never started; the bed state's
    condition 0x1427927E0 holds Sam until the room's `player_reference_point` is found within 20 m of cp+0x528),
    `20261208-162241` (bits 0 and 1: "playable" at once, but her Sam at the world origin in a grey void).
  * Route S2 (`dev_room 0 2 4`): the room Scene `scn_private_room_instances` is gated by the per-player facts
    `ldf_scene_active_privateroom` / `_upper` / `_lower`; S2 sets the ones that are false (her world only) before the
    request. Built, never run.
  * The probe (`dev_room -3`, read only) on a person's lift entry (South Knot City's pad, complete-100): action state 25
    (the standing room state, vtable 0x143D83B98), the room flow's start event with param 0 and point 0xE8, the request
    left at -1, game state PrivateRoom|Cutscene, Sam moved to z 70 after about 12 s, then StayPrivateRoom; the room
    Scene's `ldf_scene_active_privateroom` is already true in the field and `_lower` turns true in the room (`_upper`
    is not in that Scene). The entry routes above never reproduce state 25 or param 0.
  * The exit (`cut_room_exit`, `dev_room -2`): exit v1 posted the room graph's ExitRoom 0x0ECD95C0 through 0x143410F10;
    exit v2 does what the room's icon loop 0x1427615F0 does for a person: the ExitRoom icon's own hash (0x559E4DEA, read
    from the icon table [0x147BF4960]+0x56A5F0) with button 0, then the standing room state's +0x164 |= 0x14 and
    +0x1CC = 0 (byte checks 0x142761B2D, 0x142762F58, 0x142839B96 and the vtable's slots 5 / 19). **Both crash her game
    about 3 s later**: an access violation on a worker thread in the exit's sequence playback (ds.exe+0x1D8A0B1 or
    +0x1D91435, a null resource). Runs `20261208-162947` (v1), `20261208-182428` (v2, the Fragile self view),
    `20261208-182930` (v2, self_character=0) and `20261208-183911` (v2, room_outfit=suit): the self view and the room
    outfit are not the cause. A person's exit holds the prompt (the icon's hold timer +0x1CC and +0x218 |= 0x80); what
    that hold prepares is not RE'd.
  * Every run: saves unchanged, no `[gate] OTGC WRITE`. Not done: R3 (two games), Route L (her game loading the host's
    in-room save: needs a PrivateRoom exception in `FollowSaveBlock` / `StoryFollowBlock`, and a hidden run cannot take
    the host out of the room either).

#### Flashback movies together (D3) (GitHub issue #2 extra D3: key `cut_movie_follow`)

Goal: a private-room flashback movie the host watches plays in the guest's own private room too, through the game's own path,
and his skip skips hers.

* **The old hang, explained.** Run `20261128-121454` (story_movie, pruned) called the script export PlayMovie 0x143634F70;
  that opens the UI movie menu page, which the private room never uses, and no frame came for 53 s. The room's flashbacks
  are played by its resident network `sqn_common_flashback` (f9c98f94, registered only in the private room, never in the
  open world), driven by three Global facts of `ldf_privateroom`: the EnumFact `ldfp_common_play_flashback_enum` (06f50e4a,
  definition 839c02be, 29 entries; 25 are movies: 18 of the X3 standalone movies and the 7 DC movies),
  `ldfp_common_is_memory_of_cliff` (4311f476) and `ldfn_common_play_flashback` (53ee1807). Setting them is all the mod does;
  the network then plays the movie through the game's own movie event (game state Movie 0x40000, GameMovie
  `[0x147BE6318]+0x880`, its +0x10 MovieResource GUID). No movie, movie-player or menu function is called.
* **Wire**: SCN1 type 21 MOVIE, 52 bytes (`moviefollow` rules: op begin / end, the table index, the cliff flag, the skipped
  flag, a serial, the host's elapsed ms, the entry and movie GUIDs), CAPS3 `kCap3MovieFollow` (8). The host's game is only
  read: his GameMovie's MovieResource while his game state has PrivateRoom and Movie; begin is resent every 2 s, end says
  whether it was skipped (it ended over 2 s before the movie's length; frames are 60 per second).
* **The guest** (`GuestDecide`, `RoomBlock`): plays it only when her own private room is up and playable (PrivateRoom 0x8 and
  StayPrivateRoom bit 39; the Cutscene bit counts only without bit 39: the playable room runs in 0x8000000048 after a lift
  entry, a room cutscene or a flashback), no Movie, in-game cutscene, menu or terminal bit, no private-room movie ended here
  in the last 45 s (the after-flashback window, below) (TerminalOperation 0/1, PauseMenu 2, BaggageSelect 4,
  HandcuffDevice 5, RelocateBaggage 21, CallingRadio 27, SystemPause 28: she waits), the flashback network is registered in
  her world, and the begin is under 20 s late. She resolves the EnumFact by its StreamingRef (the `ldf_privateroom` path, like
  story_jump's MovieRef), sets the entry, the cliff bool and then the play bool in HER world (each read back), and watches
  her GameMovie for the same movie GUID. A host skip her copy still shows 1.5 s later is skipped through her own cutscene
  pause (`scene::LocalSkip`); the existing cutscene relays link the flashback by its root
  (`sq_csXX_sYYYYY_SequenceNode_Sequence`, kind 3) and relay his PAUSE and SKIP too.
* **A vanilla flashback is part of LEAVING the room** (2026-12-08 RE, scratchpad r8 `flashback.md`): the room graph
  `default_privateroom_graph` names the units `ExitRoom_Flashback_start` / `ExitRoom_Flashback_end`; only the exit network
  `sqn_common_change_clothes` (started by `ldf_common_play_exit_privateroom`) calls `Flashback_start`, after the suit change,
  when `ldfn_is_enabled_specified_flashback` (or the birthday one) is set. When the play fact falls after the movie, the exit
  scene's script `scn_common_privateroom_exitprivateroom_script` calls `Flashback_end`: Sam in his suit, bound to a sequence
  and placed at the lift, `ldf_common_term_exitprivateroom` set, and `sqn_common_term_ctr_exitprivateroom` plays the lift
  cut-in sqCs50S00911 (an area change). There is no rest-time movie flashback. So the ~18 s "lift-out" after a flashback is
  the game's own exit, on the host's lab path and the guest's follow alike, NOT something the mod adds: the guest who follows
  the host's flashback rides the lift out with him by her own room's exit, as his does (run
  `20261208-191626-two-games-flashback-follow`: both left their rooms 17.9 s after the movie; run 104318: the two lift
  cut-ins 0.6 s apart). The user's decision of 2026-12-08 (a): this is wanted (both ride the lift out together).
* **The set gate** (`SetBlock`, `SamBound`; the crash of run `20261208-111900` at ds.exe+0x282D327): the player state event
  switch 0x142760DA0 looks the player's SequenceComponent up (type 0x144B67BC0) and, in event 2, calls 0x14282D2D0 when its
  +0x50 (the current sequence instance) is set and its +0x78 byte is 0; that function resolved a released sequence resource to
  null and read +0x100. The second flashback had been set while Sam was bound to the first one's exit sequence. Now no
  flashback is set (her follow waits; its fact sets re-check; `dev_flashback` refuses) while her Sam's SequenceComponent is
  bound by that exact predicate, or her own room exit runs (`ldf_common_play_exit_privateroom` through the change-clothes
  network's node, `ldf_common_term_exitprivateroom` through the terminal exit network's), and still not within 45 s of a room
  movie's end (`kAfterFlashbackMs`). Read with mem::Read only: the component by its RTTI name
  (`partner::FindComponentByName`); the switch's lookup, event 2's test (+0x50, +0x78), the call and 0x14282D2D0's head are
  byte-checked (29 checks in all). Seen in game (run `20261208-190903-flashback-lab`): the idle room's Sam has NO
  SequenceComponent (free), the movie binds him, and the exit tail binds him again from 1.3 s after the movie until the lift;
  `dev_flashback` 2.8 s after a movie was refused by the gate; `term_exitprivateroom` is 1 at the lift.
* **The room's exit path as a lab op** (`dev_flashback <row> <cliff> 1`: the EnumFact entry,
  `ldfn_is_enabled_specified_flashback` 1 through its own StreamingRef, `ldf_common_play_exit_privateroom` 1, so the
  change-clothes network would run the host's REAL leaving flashback): built, but REFUSED in the idle room, because
  `sqn_common_change_clothes` is not registered there (run `20261208-190514`: 0 instances; the terminal exit network is). It
  comes with the room's exit prompt, which no hidden run can press (d1-room: injected pad input does not reach the room's
  prompts). So no run saw the host's real leaving flashback; the runs use the play path (`dev_flashback <row> <cliff>`), whose
  movie is followed by the same exit tail (`Flashback_end` from the scene script). The host's detection reads only his
  GameMovie and game state, which the real exit sets the same way (the same network plays the same movie event).
* **She must already be in her own private room, so in normal play she usually misses it** (review fix, 2026-12-09, stated
  plainly). The private room together (D1) was removed for GitHub issue #27, and nothing in the mod puts her into her room:
  the move guard refuses every automatic move while either player is in a room. A vanilla flashback plays when the host
  LEAVES his room, so a guest who is out on the road waits ("her private room is not up") and drops it 20 s after it began
  (`the host's flashback began too long ago`). She sees his flashback only when she happens to be resting in her own room at
  that moment (she went in herself, at the same time as him). The runs bring her there through the story follow's load of a
  host save made in his room (Route L, a test setup); no live route puts her in her room for a flashback. So issue #27's
  "still do it for the BB flashback scenes" is only partly delivered: the flashback follows when both are in their rooms, not
  for a guest outside. A sanctioned way in (a follow-load of his in-room save just for a flashback) is not built: the flashback
  is only known when he leaves, too late for a load.
* Pure parts: `movie_follow_rules.hpp` (the 25-row table, the wire, `HostStep`, `GuestDecide`, `SetBlock`, `WatchStep`),
  unit-tested in `tests/movie_follow_rules_tests.cpp` (547 checks). Game side: `movie_follow.cpp` (29 byte checks, a miss
  turns only this off; every pointer read with mem::Read and re-validated), the SCN1 branch in `scene_sync.cpp`, the dev op
  `dev_flashback` (dev-tools.md). Log only: `[cut] flashback follow: after the movie +N s: ...` for 40 s after a room movie
  (the game state, Sam's SequenceComponent, the two exit facts), and the status line `status: the room's exit: ...`.
* **Runs** (hidden-testing.md): P1 `20261208-102717-flashback-lab` PASS (two flashbacks, one skipped by the pause); P2
  `20261208-103230-two-games-flashback-follow` and `20261208-104318-two-games-flashback-follow` PASS (the host's
  req_sq_cs03_s00400 in her room 0.0 s in, the same movie, linked, his pause and skip relayed; saves unchanged, 0
  game-server writes); after the review fixes `20261208-112746-two-games-flashback-follow` PASS. The set gate:
  `20261208-190903-flashback-lab` PASS. **`cut_movie_follow` defaults to 1** since
  `20261208-191626-two-games-flashback-follow` PASS with no ini override (the launcher-generated ini): her follow 0.0 s in,
  the same movie, his skip relayed, both lifted out by their own room's exit, his second `dev_flashback` refused by the gate,
  no crash, saves unchanged, 0 OTGC writes; regression `20261208-191919-two-games-story-follow` PASS (launcher ini).
* **Known**: the guest who is not in her own private room when the host's flashback begins (the common case until D1 has a
  live entry) does not see it: it is dropped once 20 s late. The cabinet replay (the DC figure cabinet, which would keep
  her in the room after the movie) is not used.

#### Review fixes (D1-D4) (GitHub issue #2 extras, after the D1-D4 review)

A review of the four extras found twelve points; ten were real and are fixed, every fix in the guest's world or read only on
the host (his world is still never written).

* **D2, the copy's delete re-checks her world** (`storyrules::MirrorDeleteDecide`, `story_lock.cpp` `MirrorWatchTick`): the
  +3 s / +8 s passes ran on the start request's checks alone, and her world serial moves only at the END of a load, so a
  delete could land in a load of his follow save or under an open terminal over the order's shelf. Each pass now needs the
  same world, her world ready, no save of his on its way or loading, the story clean gate and no load, terminal, menu,
  cutscene or Game Over bit right then; it waits, and is dropped at +13 s (her copy kept, `DUPLICATE` at +15 s).
* **D2, the delete only for a proven order** (`kMirrorDeleteOrders`, `MirrorDeleteProven`): only Order 3's body bag was ever
  deleted in a run; for any other main order a cargo loss could fail her copy of the order, so its copy is kept and logged.
* **D2, a partly read piece list is not whole** (`cargorules::ChunkedCount` in `cargostrip::OrderPieces`): one unread chunk
  of her baggage array at the start request could hide a piece she already had, which a later read would delete as new.
* **D3, the playable room is no cutscene** (`moviefollow::RoomBlock`): the raw Cutscene bit made her wait in the room's
  usual state 0x8000000048 until 20 s late; now Cutscene counts only without StayPrivateRoom (roomoutfit's rule), an in-game
  cutscene always. Run `20261208-111900`: she played the host's second flashback 0.0 s in at 0x8000000048.
* **D3, the fact sets re-read the whole gate** (`Sets`): the EnumFact may load up to 3 s after the go; the sets now re-check
  `RoomBlock`, her world ready and no host save coming, as `GuestDecide` did.
* **D3, the host runs the byte checks** (`HostTick`): once his private room is up, before any GameMovie or session read; a
  miss turns his side off (no MOVIE; `Takes` false).
* **D3, a new link session forgets the host's flashback** (`Rx`, `RxNewLink`, `moviefollow::OnNewLink` from scene_sync's
  `NewGeneration`): his serials restart at 1 with his game, so the handled serial is cleared.
* **D3, the after-flashback window** (`kAfterFlashbackMs`, 45 s): found by the review's own run `20261208-111900`, where a
  second lab flashback set 2.5 s after the first ended crashed both games at its end; neither the follow nor
  `dev_flashback` sets one for 45 s after a room movie ended here.
* **D3 off by default** (`cut_movie_follow=0`): its follow causes a room exit the player did not choose (the lift-out, above)
  and the host's real rest flashback was never run; the key stays for testing. **Superseded 2026-12-08**: the lift-out is the
  game's own exit (a vanilla flashback plays only as Sam leaves the room), the crash class is closed by the set gate, and
  the key defaults to 1 again since run `20261208-191626-two-games-flashback-follow` ("Flashback movies together (D3)").
* **D4, rows 189-194's hold has its own key** (`cut_arm_beats`, default 0): it had been switched on by `cut_pull_beats=1`
  with no run of it. And the docs now say that `cut_pull_beats=0` does not stop the CUTASK pulls of rows 40-49.
* **Not changed**: none of the twelve was wrong; the D4 CUTASK fallback keeps its v1.0.3 behaviour by design (documented
  instead of changed).
* **Runs** (hidden-testing.md "GitHub issue #2 D1-D4 review fixes"): `20261208-112746-two-games-flashback-follow` and
  `20261208-112935-two-games-order-mirror` PASS, and the final regressions `-113129-two-games-cutscene-follow-kind1`,
  `-113248-two-games-cutscene-pull-guest-first`, `-113419-two-games-story-follow`, `-113553-two-games-cutscene-mirror` and
  `-113749-two-games-cutscene-force-follow` PASS; all with saves unchanged and 0 game-server writes.

### The void and the private room (v1.5.3)

A split screen report on v1.5.2 (`cut_void_back`, `cut_plan_late`, `cut_room_own`; all default 1, 0: as in v1.5.2; the launcher writes none).
Nothing in it is about split screen: the same rules run online. Unit-tested; not run in a game yet.

* **The void.** The guest rode down to Order 2's scene first (`sqCs50S02000`, the lead-in of cs01_s00300). That lead-in leaves Sam at the
  world's origin for the demo to take from there, but her demo's play fact was held for the host (`cut_relay`), 1,800 m away. Her game went on
  with Sam at 0 0 0, falling; the mod's black-screen lift then showed it, until the host's save loaded 95 s later. `VoidTick`
  (`scenerules::VoidBack`): the guest in her world, no cutscene, the game would take a placement, Sam within 200 m of the origin and below
  z 20 for 1.5 s: placed back where she last stood on her feet (sampled 4 times a second; same world and area, never the private room), and
  placed again when she falls 5 m under that place in the next 8 s (its ground still loading); at most 8 placements in one world. The hold goes on: her set is not released there, because her game's completion of the order would be refused in
  the middle of the chain. `[scene] cut void: a cutscene left Sam at the world's origin (...) ...: back where she last stood (...)`. A
  CUTASK sent from the void carries that place too, so the host is never pulled to the origin.
* **The plan that never came.** The host then played the same chain, and she got no CUTPLAN for any of its three demos: his cut was
  re-opened once for its demo segment, decided at 138.016 with no start seen, and cs01_s00300's play fact rose at 138.422, in the same
  segment. `PlanReopenIn::late_fact` (`cut_plan_late`): a catalogued play fact stamped after a decision with no plan opens it again.
* **The private room.** Her own set of cs02_s00320 (the room's first demo) was held for the host for 120 s in two sessions. He is never
  pulled into a room, and his own copy there sends no plan, so the hold could only time out, and the room's script waits on that demo.
  `cut_room_own`: the rows of the private room (`storycat::DemoRoomOwn`: under the room's Scene, or reviewed 'room') are not armed, and a
  private-room cutscene of the host's, or any of his while she is in her own room, is a banner only (`HoldIn::room`): before, the waiting
  screen blocked her input in her own room for up to 60 s.

### Split screen: one screen in a shared cutscene (v1.5.0)

Two games on one PC (docs/sandbox-and-local-test.md "Split screen") would show and play a shared cutscene twice, side by side. So while both
are in it, player 1's picture fills the screen and player 2's game is silent; afterwards both halves are back. It rests on what this section's
machinery already knows: `linked`, the host's plan for this cut and the guest's followed copy (`cutfollow::SplitState`), the pull, the hold,
the root's class (`storycat::RootClassOf`), either player down, a load, a black fade. `scene::SplitWord` makes one word of it each tick, only
with `split_player` set; the rule is `split::OneStep` (tests/split_rules_tests.cpp). Nothing goes over the link and nothing in the cutscenes
themselves changes. Scenario `two-games-split-cutscene`.

### After a followed cutscene (round 39, M5 G47)

What the guest's own copy of the mission graph does around a cutscene she follows (`cut_diff.cpp`, the pure part
`storyrules::SceneSnap` / `DiffScenes` / `FormatSceneDiff` in story_rules.hpp, unit-tested). `cut_diff=1` (default) and
`cut_diff_lock_s=30` (default; 0..300, 0 off), the guest of a `cut_follow` session only; launcherini takes neither (the
launcher does not write them: the defaults).

* **The snapshots** (read only): right before cut_follow starts the host's cutscene in her game, when it ends there (the
  skip, or its own end; also when its watch gives up after 10 min), and 30 s after that end: her story as `story 0` reads it
  (`story::ReadNow`: episode, done crc and completed count, the orders in progress, main started, available, the state crc),
  every piece her Sam holds (`orders::SamHeld`: the baggage array's held pieces (+0x80 == 1), how many belong to an order, an
  order-free CRC of (NameCode, order) per piece) and her chiral crystals (DSPlayerSystem `[0x147BE7980]` +0x1B7C, the field
  `AddChiralCrystalCount 0x1426E6530` adds to; its prologue and its RIP global are byte-checked at start-up: a mismatch logs
  `[story] cut diff: byte check FAILED: ...` and the crystals are not read). A load of the host's save in between
  (`coop::LocalWorldSerial` moved) is not compared.
* **The wide lock**: from the cutscene's end for `cut_diff_lock_s`, `storylock::SetWide` makes the guest lock refuse every
  order's start and success (main and sub whatever `story_guest_lock`'s bits, sub starts, standard orders, missions without
  an Order No.): her graph must not go on past the host's scene alone (the host leads; story follow brings his result). When
  the 30 s diff shows anything moved, it runs once more for `cut_diff_lock_s`. It needs the guest lock's detours
  (`story_guest_lock` != 0); without them it is logged as not available. A next followed cutscene ends a running window at
  its start (nothing beyond the bits is refused while a followed cutscene plays).
* **Lines** (guest): `[config] cut_diff=N cut_diff_lock_s=S`; `[story] cut diff on (guest: her story, Sam's baggage and
  chiral crystals before each followed cutscene, at its end and 30 s after; the wide lock S s after its end: every order's
  start and success refused|off (cut_diff_lock_s=0)|not available (the guest lock is off); crystals read|NOT read)` /
  `[story] cut diff off (cut_diff=0)`; `[story] cut diff: before the followed cutscene (host cut #N, <demo scene>; #K here):
  Episode E, done crc 0x.. (C completed), in progress: Order N (main|sub, id I), ..., M main started, A available, state crc
  0x..; Sam holds H (P order pieces, crc 0x..); chiral crystals X`; `[story] cut diff: the followed cutscene is over (host cut
  #N, <scene>; T s): at its end: <diff>; the wide lock: every order's start and success refused for S s|the wide lock off
  ...|not available ...`; `[story] cut diff: 30 s after the followed cutscene (host cut #N, <scene>): <diff>; now: <snapshot>`;
  `[story] cut diff: her game moved after the followed cutscene (host cut #N): the wide lock goes on S s more`; `[story] cut
  diff: the wide lock is over (host cut #N; its time is up|the next followed cutscene starts): K order call(s) refused in
  it, J of them by it alone`. The diff: `unchanged (progress and done crc unchanged; state, available, baggage, crystals
  too)` / `MOVED (her story|not her story: progress and done crc unchanged): episode a -> b; done crc 0x.. -> 0x.. (c -> d
  completed); orders in progress (n -> m, main started a -> b): + id I - id J; state crc ...; available a -> b; Sam holds a
  -> b (order pieces ..., crc ...); chiral crystals a -> b` / `not compared: her story was not read before|her story is not
  read now|a save of the host's loaded in between (her world was rebuilt)`.
* Test: `two-games-cutscene-follow-mission` (story point 13; launcherini, story_guest_lock=3): the before line, the end
  diff, her sub Order 6's lab completion in the window refused (the bits too), the 30 s diff unchanged, the window's end
  counting it. Run **`20261204-115808-two-games-cutscene-follow-mission` PASS** (94 steps, 226 s): before `Episode 2, done
  crc 0xD841EB8A (4 completed), in progress: Order 6 (sub, id 65), Order 5 (main, id 60), 1 main started, 95 available, state
  crc 0x41CFDF14; Sam holds 11 (6 order pieces, crc 0x21531030); chiral crystals 0`; at the end (9.8 s) and 30 s after:
  `unchanged`; the refusal at +3 s (`... the wide lock after a followed cutscene too (27 s more)`, done crc unchanged 5 s
  later); `the wide lock is over (...): 1 order call(s) refused in it, 0 of them by it alone`. 0 OTGC write requests while
  the scene ran, 0 game-server writes, host saves unchanged, Steam stats guard on (both). Not proven in a run: a refusal by
  the wide lock alone (needs `story_guest_lock` below 3, which launcherini refuses; unit tests only), a diff that moved and
  the window's extension, a real mission cutscene (the scene is started by `story_cut 1 16 1`, as a mission sets its play
  fact), crystals above 0 (point 13 has none).

### Build orders and the guest's mirrors (round 39, M5 G49)

A structure built in either world must complete the host's "build X" orders only (docs/world-sync.md "Build orders
(G49)"). The host keeps `world_anim` (645): his builds and the guest's GBUILDs post the game's 'structure created'
message in his world. The guest creates every mirror 'loaded' (+0x644, `world_mirror_loaded=1` by default; the launcher
does not write it): no 'structure created' message, no build stats, no build-up on her screen; her mirrors' 'level-up
started' / 'level reached' (a loaded mirror of a structure still building runs its timer too) are dropped at the game's
message post 0x1433BACF0 (byte-checked; a failure turns the watch off, the mirrors stay loaded). Her copy of a build order
therefore never sees a build (your decision b: her orders are relayed to the host in M9; the guest lock G41 is the
backstop). Lines: `[world] guest: mirrors are created 'loaded' (+0x644) ...`, `[world] guest: mirror hid H -> gid G
(exact) type T (...) anim 0 printer 0 mode loaded (the host's build|our build)`, `[world] guest: game message 0x61A2D4C3
(level reached) for id N (...), arg A: DROPPED ...`, `world_sync 3`: `[world] counters G49: ...`.

* Test: `two-games-world-build-orders`. Run **`20261204-122833-two-games-world-build-orders` PASS** (55 steps, 98 s): the
  host's postbox and her generator GBUILD posted 'structure created' in his world (2) and none in hers (0); her
  'level-up started' / 'level reached' for both mirrors dropped (4); both mirrors `mode loaded`, the postbox level 1 in
  both worlds; 0 game-server writes, host saves unchanged, Steam stats guard on (both). Not proven: a real build order
  (no build-tutorial seed), `world_mirror_loaded=0`, the earlier world-sync scenarios re-run with the new default.

### The section intro (round 34)

A section's intro (WW1's on arrival) plays in both games, each its own copy: it has no CUTPLAN and its root GUID reads 0, so
the GUID link above and the skip mirror's `RemoteSkipApplies` refuse it, and the host's one-shot SKIP comes while the guest is
still loading (runs 20261128-211912 / -212618: hers begins about 8-14 s after the host's). `section_intro_link=1` (default;
the guest's side only, needs `host_save=1` and `section_follow=1`; `0`: the round 33 behaviour) links them:

* **The anchors** (`scenerules::StepIntroTrack`, each tick on the guest): the host's arrival is its SCN1 AREA naming a section
  the guest saw it enter live (a fresh AREA without that section number before; a stale or a first AREA is no arrival); this
  game's arrival is its first tick in that area out of its load (as the section follow line above) after it was elsewhere or
  loading. `[scene] section intro: the host arrived in WW1 (section #N)`, `[scene] section intro: this game arrived in WW1
  (area 500, out of its load) 8.3 s after the host`.
* **The link** (`scenerules::IntroLinked`): the same section; each game's cutscene began within 3 s before / 10 s after its own
  arrival; the two begins at most 60 s apart; the host's GUID 0 matches only a 0 here (a bound story cutscene at her arrival
  is never the copy), a non-zero one an equal GUID or a 0 (the intro binds later: the host's about 4.5 s in, run 212618). The
  guest then counts the pair
  linked like the GUID link (its own skip refused: the skip stays the host's; only the guest computes this link, so the host's
  side of the pause mirror for it is unproven): `[scene] linked (section intro, WW1,
  begins 1.2 s apart: the host's cut #N, ours #M; host guid G, ours G)`. A cutscene that is not part of a section arrival is
  never linked this way.
* **The host's SKIP kept** (`scenerules::IntroSkipKeep`): a SKIP the GUID rule refuses, for the host's current cutscene, that
  is its section intro, while this game follows into that section (the follow waits or runs) or is in it: kept, at most 60 s:
  `[scene] section intro: the host skipped its intro (cut #N, WW1, section #S; its cutscene began 2.0 s after its arrival):
  kept for this game's copy (this game's copy has not begun|this game's arrival is not seen yet|this game's copy plays)`.
  Else the plain refusal with the reason: `[scene] host skipped (cut #N, guid G): ignored here (<why>; ours kind K guid G;
  section intro: <why>)`.
* **Applied** (`scenerules::IntroSkipDue`, each tick): it waits for this game's arrival, then for its copy, then 3 s into it
  (the pause must be able to open), never in a load or over a skip already under way (`[scene] section intro: the host's skip
  (cut #N) waits (<why>)`, once per reason); then the skip mirror's path (open the pause, OnSkip 300 ms later, the 3 s check):
  `[scene] section intro: the host's skip (cut #N) applies to this game's copy (cut #M, 3.0 s in, 12.4 s after the SKIP):
  skipping here too (opening the pause first)`. Dropped: no copy within 60 s (or `60 s passed before it could run (this
  game's cutscene had begun)`), a copy that is not linked to the host's intro,
  the host left its section, a new link session (`[scene] section intro: the host's skip (cut #N) dropped (<why>)`); the pause
  failed: `... NOT applied here (<why>; this game's cut #M, 3.0 s in)`; replaced by a newer SKIP: `... replaced by its newer one`.
* **The 3 s check**: a skip that worked leaves the cutscene state on for about 34 s (run 212618), so the check also counts the
  skip path's own seek-all (`0x1424AE820` called from `0x143574EA5`, about 140 ms after OnSkip; the seek-all detour is the
  probes': hidden runs and `dev_tools=1` only): `[scene] host skipped: skipped here too (the skip path's seek-all ran; the
  cutscene state is still on: ...)`, and for the other watches `...: the cutscene still plays here after 3 s (...), but the
  skip ran (the skip path's seek-all)`.
* `[config] section_intro_link=N`; on the guest `[scene] section intro link on: the host's skip of a section's intro also ends
  this game's copy (section_intro_link=1)` / `... off: host_save=0|section follow is off (...)` / `... off (...)`.
* Unproven: that both copies are the same sequence (no root GUID is read for it); that 3 s into the copy is always enough for
  the pause to open; the 3 s check's seek-all proof outside hidden runs. Test: `two-games-section-intro-skip` (story point 13,
  WW1; only the host skips its intro).

### The guest down in a section (round 35 S0)

Fragile never has a save of her own, so the Seam's way back (a load of her own save) never comes. In run
`20261129-110523-two-games-boss-share-vietnam` she fell out of Vietnam and went down (gs bit 42 PlayerDied, then KnotSpace).
Her section follow then waited forever on its Sam gate (`game::PlacementGate` refuses KnotSpace|bit42), and so did the host's
story-follow save, which the Seam holds (`StoryCapBlock` "KnotSpace": a state that ends in the game's own load). Round 35 S0
adds three guards. They apply to a guest of a host_save=1 session with section follow on, `section_rescue=1` (the default; 0
turns all three off), in a linear section (`scenerules::LinearArea`; kept while she is down). The pure rules are in
`native/mod/rescue_rules.hpp` (`st_rescue_rules_tests`); the game side is in `scene_sync.cpp` `RescueTick`.

* **The fall rescue.** Her z is sampled every tick (`FallStep`: falling is descending at 6 m/s or more; a hitch under 250 ms is
  kept, and a step over 50 m is a teleport that restarts the track). While she falls, a static-layer ray under her runs at
  4 Hz. After 2.5 s of falling (about 30 m), or after 0.8 s when she is already 30 m below the host or over no ground within
  300 m, she is placed at the host's newest position (PlaceOn mode 1, at most 1 s old, in her area, the host on foot), or at
  the game's own safe position (`game::Unstuck`) when there is none. Never while she is carried, and at most once every 5 s.
* **The death guard.** While she falls, and for 3 s after a rescue, ride_together's health setter hook (0x1427400F0,
  byte-checked; installed with `ride_together=1`) drops a write that would take her health below 1 (`DeathGuardBlocks`).
  Combat outside a fall stays lethal (`enemy_hits_lethal_section`). Her death state entry 0x1428FD570 is not hooked: it
  sets bit 42 with no god check and writes many state fields, so skipping it is not safe. A death that does not pass through
  the health setter is left to the fall rescue.
* **The down timeout.** After 20 s down (KnotSpace or bit 42) in a section, her game is moved on (`DownStep`):
  * With a story-follow save of the host's waiting at its gate, or arriving, the coop gate loads it even in the Seam
    (`coop::SetStoryDownForce`, `StoryLoadWhileDown`: only when "KnotSpace" is the gate's only reason; a cutscene, a load, an
    area change or a game over still hold it).
  * Otherwise, with the host fresh in another area she can follow into, her section follow is forced past its Sam gate
    (`storyjump::FollowAreaForced`: the world gate without its PlacementGate step). She lands at the host's position when he
    is on foot in that area, else at the area's arrival point. It is tried again every 10 s while she stays down and no area
    change of hers runs.
  * With the host in her own section, nothing is forced and one line says she waits for his next save or her own input.
* Config: `section_rescue` (session.ini; testenv scenarios may pin it). Logs: docs/hidden-testing.md "Round 35 S0".
* Proven since round 38 (G31): a save load started from the Seam (the story-follow load below, twice per run). Unproven
  (no hidden run yet): an area change started from the Seam; `game::Unstuck`'s safe position inside a
  section; the static layer holding every section's ground.

### Her boss state after the host's boss (r24)

A tester's guest (v1.5.0) could neither move nor open a menu after the first boss (`BossBattle|AfterBeatBoss`) until the host reloaded.
What the log shows: the lock refused the completion of the fight's order on their side (it counts on the host's game), the ending scene
played, and the state stayed up until the log ended; the host's next save arrived and waited (`story follow waits (BossBattle)`). What ds.exe
shows: AfterBeatBoss (bit 16) takes the player's controls, the mission result flow (`0x1433DED00`) clears it and BossBattle (15), and so does a
world load. That the refused completion is why the result flow did not run is the likely reading, not traced and not shown in a run (the
test op `story_order` skips that flow). Shown in a run (`two-games-boss-end-off`): with the bits up the story follow gate holds the host's
save, past the cap too, so the load that would end the state never comes.

`boss_end_follow=1` (session.ini, the guest, default 1; 0: as before). Pure rules in `coop_rules.hpp` (`BossEndStep`, `BossEndHeld`,
`BossEndStale`, `BossEndGs`, `HostOrderBook`), the game side in `coop_session.cpp` (`BossEndTick`, `BossEndGate`, `BossEndDrop`).

* **The mark.** Each tick the lock's refused completions (`storylock::SuccessRefusals`) are compared with her boss state. One that comes
  while AfterBeatBoss is up marks it; one that comes while her boss still fights does not (review, run `20261224-105052`). A new state
  starts over: the bits up from none, 15 up again, 16 gone while 15 stays (a next phase), a new world.
* **The host's orders by story** (`HostOrderBook`, 8 entries): every ORD1 of his is noted under its done crc, which moves with each
  completion: the orders in progress and the ones named completed. A save's STORY carries the done crc it was made with, so the book says
  whether the refused order was completed in that save, and it still knows his completion after ORD1 stops naming it (30 s; the
  tester's save came about 70 s after it). An order that left his list with the same crc and no name failed: not completed. With a full list
  (six orders) only the name counts.
* **The save loads through the boss bits** when all of this holds: a refusal in this state, 5 s old (her ending scene can begin right
  after it: 31 ms in the tester's log); a fresh ORD1, and he has completed the order; her own game still has it in progress (its
  DSMissionInfo, main or sub); the waiting save was made after he completed it; its STORY is ahead of hers (main and sub not less, the sum
  more). Then 15 and 16 (HiggsFight 34 only together with 16) no longer count for the clean gate, the cap and the re-check before the load
  call. Every other reason holds as before: her ending scene, a movie, a menu, combat, a BT catcher, the 3 s clean, the 5 s line, the countdown.
* **An older save in the way.** The host sends one save at a time. One that came during her fight still waits at her gate and would keep
  back the newer one with the completed order. When only the save is wrong and his ORD1 says that a newer story waits (`kFlagFollowWait`),
  she gives the old one up with RESULT ok, as `NgtAdopt` does. This also when it is ahead of her story by another order: the first version
  loaded it and put her back before the boss (run `20261224-104849`). RESULT load_refused is wrong here: she then counts as waiting for
  him, and he sends the same old save as a late join and forgets the newer one (run 20261224-100355).
* **It never releases when unsure**: a live fight, his Retry or a fight he still has, an older host or no ORD1, a standard
  order, a save of the same story. With more than two players each guest decides for herself, by her own lock and story. A guest who is
  down keeps her own rule (G31), which was never held by a boss fight.
* **Logs**: `[config] boss_end_follow=N down_story_seam=N`; `[coop] guest: boss end: the lock refused order id N in her boss state (...)`;
  `... her boss state still holds the host's save #L: <reason> (order id N)` (a line each time the reason changes; also `her own boss is not beaten` and
  `no order of hers was refused since her boss was beaten`, then with id 0); `... her fight is over: order id N was refused here T s ago, the
  host has completed it, his save #L is from after that (...): her boss state no longer holds the load`; `... the host's save #L is from before the end of
  her fight and his newer one waits behind it: given up, the newer one comes`.
* **Not covered**: her fight ended and the host never completes the order, or never saves: she waits (his next save, or a reload, ends it).
  Her own copy still fights when he completes the order: held until it ends. If the game's BT catcher flag stays up after a catcher boss is
  dead (not known): since r25 the in-danger flags (catcher, combat) no longer hold the save once the rule above has let go of her boss state;
  before, she loaded by the cap, up to 120 s + 10 s.
* Proof: docs/hidden-testing.md "r24": `two-games-boss-end-off` (the fault with the key off), `two-games-boss-end` (the launcher's defaults).
  The boss state came from the debug action `boss_state`, not from a fight.

### A load that brings the same Sam (r25)

A guest's log (v1.0.15): `in-world load of manualsave5 requested`, 0.2 s later her player entity goes, 0.2 s later it is back **at the same
address**, she plays on, and after 150 s `the load of manualsave5 did not reach the world within 150 s: FAILED`. The load had worked. The mod
told a new world by another address or another entity GUID; a save of the same host session brings the same GUID, and the game may use the
address again. For those 150 s she counted as "not in the world": no order cargo strip, no kit pass, no order sync. Then her Sam, a copy of the
host's with all his cargo, was taken as **her** kit (8 pieces, then 22, then 28), sent to the host as her saved state, and put back on
every later load and join. The host also offered the save again, so what she had unloaded came back.

* `rules::LoadReachedWorld`: the load also counts when the game was seen loading and without a player since the call, and her Sam has been
  stable since. Log: `the new world's Sam has the address and GUID of the one before the load`. The host's own loads use the same rule (else he
  counts as loading for 180 s).

### Her kit after a lost load, and an emptied Sam (r25)

* **A load that still fails** by the 150 s limit after her old world went: whose Sam she has is not known. `guestkit::LoadLost`: no snapshot of
  that world and nothing of it sent to the host; the snapshot from before the load stays until the next load.
* **She puts everything down herself.** The snapshot guard (3 or more pieces, then none: not taken) kept the old list, so the next load gave
  her everything again while the pieces she had put down still lay there. `kitrules::EmptiedByHer`: an empty Sam is taken when a terminal or
  cargo screen was up since her last piece was read and she has played for 2 s since, never in a private room (the game empties Sam there).
  Log: `she put them down herself: taken`. A fall, a faint or a cutscene that empties her Sam: the guard as before.
* **Not covered**: a kit that already holds the host's things from an older version stays as it is; she puts them down once. A surplus weapon,
  equipment piece or pair of boots of his is still kept. No key: both correct what "her kit" means (`guest_kit=0` turns all of it off).

### His quick save when no other save comes (r25)

Split screen testers' log (v1.5.2), Order 3, the cremation: the order completed at 638 s and his next scenes ran in the private room. The game wrote
one save with the new story, a **quick save**, at 783 s: `the save that finished (type 2, index -1, ok) is not the new story's: waiting for the
next one`. No autosave comes in the room, and the follow save found no safe point: `given up after 300 s (0 request(s))`. She got nothing (no BB)
until they restarted, and that restart loaded this very quick save.

* `rules::StoryQuickDue`: a quick save of the armed story is kept, and offered once it has waited `story_follow_quick_s` with no other save and no cutscene of his running (host;
  default 60, 0 = off, else 10..600) and no save runs. A manual save or autosave of that story before that goes first and drops it; a new
  change drops it too. Not for the world progress alone, a section's or a Retry's arm.
* It is read like any other slot of his; nothing of his is written. Quick saves were offered before for his title Continue / Load and a down ask.
* Logs: `[config] story_follow_quick_s=N`; `your game's quick save quicksaveN has the new story: it is offered if no other save of it comes
  ...`; `no other save of the new story came: your quick save quicksaveN (...) is offered to the partner`.
* **Not covered**: her own gate still waits for her cutscene and her private room (`StoryFollowBlock`): she loads when she leaves them.

### A scripted Seam (r24)

At the end of the Prologue the story itself sends both players to the Seam (the voidout after cs00_s00500). `down_rejoin` below took
the guest's for a death and asked for the host's newest save after 6 s. That save is the checkpoint his game wrote as cs00_s00300 began, so
she saw the whole chain again, alone, while he went on to his private room.

`down_story_seam=1` (session.ini, the guest, with `down_rejoin=1`; default 1; 0: as before): a down that begins within 3 s of a story-class
root cutscene of hers that is linked to his (`g_ep.linked`, the root table), with him in the Seam too (his AREA's KnotSpace) or still in that
cutscene before the ask is due, is the story's (`DownTrack.story`): no ask for 100 s (`kDownStoryMs`; hers ends by itself after about
70 s, then a scene of her own runs for about 20 s: she can walk about 93 s after it began), then as any other down. A story save of his that is here still loads at once. A section's down is unchanged. Log: `[rescue] down: the
story's own Seam (right after a cutscene shared with the host, who is in it too): no ask for his newest save for 100 s`.

Proof: `two-games-prologue-end` (docs/hidden-testing.md "r24"). Not run: her follow at his next save after it, and a real New Game up to here.

### The guest down in the open world (round 38, G31)

Before round 38 the down timeout above ran only in a linear section, so a guest who died in the open world (a lethal Demens
round with `enemy_shots_hurt=1`, a big fall, a crash) waited in her own Seam for a load of her own save, which she never has,
and the host's story-follow saves queued behind her KnotSpace. Round 38 lets `DownStep` run in open regions too. It applies
to a role 1 or 2 game of a host_save=1 session with section sync on and `down_rejoin=1` (session.ini, default 1; 0 turns the
open-world part and the DOWN message off; the section part keeps `section_rescue`). The pure rules are in
`native/mod/rescue_rules.hpp` (`DownStep`, `DownForceAfter`) and `native/mod/scene_rules.hpp` (`DownMsg`); the game side is
`scene_sync.cpp` `RescueTick` / `DownSend` / `OnGuestDown` and `coop_session.cpp` `HostStoryTick`.

* **When.** She is down (KnotSpace bit 9, or PlayerDied bit 42) in an open region (`OpenArea`; kept while she is down) for
  3 s (`kDownOpenMs`; a section keeps its 20 s). From then on `coop::SetStoryDownForce(true, open_world)` lets the coop gate
  load a waiting story-follow save of the host's even in the Seam (`StoryLoadWhileDown`: only when "KnotSpace" is the gate's
  only reason).
* **The host's save waiting for her.** When one is at its gate (or arrives), it loads at once:
  `[coop] guest: loading the host's save #N after X s: she is down in the open world (KnotSpace) and the Seam never loads a save of hers`.
  The usual verify and the 2 s teleport to the host (`StoryFollowLoaded`) follow.
* **Otherwise she asks for his newest save.** At 6 s down (`kDownRequestMs`), and again every 30 s while she stays down and no
  follow is busy (`kDownRequestRetryMs`), the guest raises an ask:
  `[rescue] down: she is down (died) in the open world for 6 s: asking the host for his newest save (ask #1, try 1)`.
  Not in the story's own Seam ("A scripted Seam (r24)" above).
  The ask rides on the DOWN message (below, flag bit 0 + `request_no`). The host's `HostStoryTick` takes it (once per number):
  with a story save already on its way to her (sender busy) or queued to be offered, that save answers it; otherwise it offers
  his newest save as a story follow (`HostEvent` type 4 with `down`, which skips the same-sha skip: she needs the load even
  when the save is the one she already has):
  `[coop] host: the partner is down (ask #1): offering your newest save as a story follow (load #N, world #M): she loads it and comes to you`.
  While she is not connected, not in the world or on another version, one line says the ask waits.
* **DOWN (SCN1 type 8, 20 B, cap `kCapDown` 0x40).** `{u8 code 0 up / 1 died / 2 Seam / 3 Game Over, u8 flags (bit 0 asks for
  the host's newest save), u16 area, u32 down_ms, u32 request_no}`; strict decoder (`DownMsgOk`: code at most 3, no unknown
  flag, "up" carries nothing else but its area, flag bit 0 set if and only if `request_no` is non-zero). Review fix (issue
  #2): an up DOWN carries her last readable area (a change sends it at once), the host's pull gate's guest area; an older
  host ignores it. The guest sends it on a change,
  every 1 s while down and every 5 s while up; only to a peer that announced `kCapDown`. The host logs
  `[scene] the guest is down (in the Seam, open world, 6 s): '<guest> is down' on your screen`, `[scene] the guest asks for
  your newest save (ask #1, ...)`, `[scene] the guest is up again`, and drops it after 6 s without one
  (`[scene] the guest's down state went stale (no DOWN for 6 s): the banner ends`).
* **The host's info-log line** (round 40; was a banner). "<guest> is down (in the Seam): she rejoins you at your newest
  save" (or "... she rejoins you soon" before an ask), once when she goes down. It takes the scene channel over the
  partner-in-cutscene line (her death and Seam play as a cutscene for the mirror), except
  while the pause mirror's "paused by partner" is open.
* **Not covered.** Her Game Over screen (bit 13; `StoryCapBlock` still holds a load during it) and her Retry / Continue are
  G32 (done in round 38: "The guest's Game Over" below); a voidout in her copy is G32 / G35. `DownCodeOf` reports Game Over to the host's banner already. No guest-side banner
  is added (the game's own Seam is on her screen). The down offer is not counted in `StoryDue`'s 20 s gap.
* Proof: `two-games-guest-down-open` (docs/hidden-testing.md "Round 38 G31"): `20261204-003528` PASS, the guest killed by
  `dev_kill` (docs/debug-actions.md "Dev kill") beside the host on the highway in the Central Region (places.txt `road-holo`) is back at his
  position (0 m) 23.6 s later; a story save the host wrote just before her second death loads 15.0 s after it.

### The guest's Game Over (round 38, G32)

Before round 38 the in-world load request `0x14362D750` was hooked on the host only. On the guest a Game Over screen's
Continue / Retry, its Load page (blocked by the gate) or a mission retry asked her own game for a save of her own copy:
right after a load she has no checkpoint (every load but the -2 / reason 5 retry clears it), so a Retry did nothing (a
stuck Game Over) and a Load hit the gate. Now `H_wreq` is installed on the guest too (`g_guest_wreq`), and the user's rule
applies: her Game Over ends with the host's newest save she has, then she is next to him.

* **Callers.** The hook tells the callers apart by its return address (each a byte-checked `call 0x14362D750`, E8 + its
  target): the Game Over Continue `0x1433FE6FF` (in `0x1433FE6B0`), the Game Over manager's checkpoint Retry `0x142DCACC6`
  (in `0x142DCAC60`; the game calls it only while a checkpoint exists), the pause / Game Over Load `0x142636A1A` (in
  `0x142636990`), a mission retry `0x143420087` (in `0x143420020`) and the load flow's own follow-up `0x14263F98F` (in
  `0x14263F560`; passes). Any other caller passes too (logged the first 5 times). `coop_session 7` on the guest is a Retry
  (`TEST: retry`). A failed check: `[coop] guest: in-world load redirect OFF: a byte check failed (...)`; her Game Over is
  then the game's own and the session stays on.
* **What loads instead** (`coop::rules::DecideGuestReq`, unit-tested in save_xfer_tests): the mod's own load call
  (`g_own_wreq`) and the title pass; a host save already being loaded swallows the request; else the host's save that waits
  for her (received, not loaded: a story follow at its gate, the G31 down offer) is taken; else the host save her world came
  from (`g_world_job`, set when a load of his reaches the world) is loaded again; with none the game's own request goes on.
  The load is the game's own pause-menu load `0x142636990` (the call the Game Over screen's Load makes; while a Game Over
  flow runs it takes the flow argument itself), made from inside the hook, so the Game Over UI always gets its load and never
  sticks; the game's own request is dropped:
  `[coop] guest: in-world load request #1 (Continue: type 0xF, index -1, reason 1) -> the host's newest save #2 (manualsave6, it was waiting for you) loads instead (0x142636990); then the teleport to the host`.
* **After it.** The tick waits for the new world as for any load of his (`GuestLoadTick` wait_world; a RESULT to the host only
  for a save that waited for her), then `[coop] guest: in-world load request #1 (Continue): the host's save #2 is loaded instead; the teleport to the host follows`
  and 2 s later `[coop] guest: Game Over: teleport to the host (debug action #n: Teleport to partner)`. A story-follow save
  is verified as usual. Her world counter stays the host's (his world did not change); her local world serial moves.
* **The Load page.** `H_decide` no longer blocks the load page's decision in the world while the redirect is on
  (`[coop] guest: the load page's decision in the world: the load it requests goes to the host's save instead`); at the title
  the gate blocks it as before.
* **Quick saves.** The no-save bit does not cover type 2, but no quick-save file was found in any recent guest run. A sweep
  stays in as a safety net: 10 s after each load reaches the world, then every 60 s in the world, never while the save system
  is busy, the worker deletes plain files directly in `DeathStrandingDC\<account>\quicksave<N>` below the co-op folder (no
  reparse point on the way, the folders kept): `[coop] guest: removed the game's own quick save quicksaveN from the co-op folder (...)`.
* **Not covered.** The host's banner for her Game Over (her DOWN carries Game Over only while KnotSpace / PlayerDied is also
  set). Not hit by a run: the Game Over Continue item, the Retry with a real checkpoint, a mission Game Over.
* Proof: `two-games-guest-gameover` (docs/hidden-testing.md "Round 38 G32"): `20261204-011014` PASS.

### A faint (round 38, G35)

When MULEs knock a player out, the game's Faint flow (gs bit 14) fades out, moves him to a wake point (about 2 km away in the
user's report) and fades in; a long move ends on the loading screen's "Resume Game", which the player presses. Before round
38 the partner saw nothing and stayed behind. Now (switch `faint_regroup`, session.ini, default 1; host and guest with
`cutscene_sync=1`):

* **The banner.** A faint is a scene moment (`scenerules::kMomFaint`): the host's AREA carries his bit 14 (only to a guest
  whose HELLO has `kCapFaint` 0x80, `AreaGsFor`), her DOWN carries the new code `kDownFaint` 4 (never with a save ask; to an
  old host she sends up). The other player's screen says "<name> fainted (knocked out)" (host: `[scene] the guest fainted
  (<area>, S s): '<guest> fainted (knocked out)' on your screen`; guest: `[scene] host faint: banner only (...)`, `[scene] faint:
  the host fainted (his AREA, gs bit 14) at (...)`). The open world never holds her for it. The SEH1 beacon's byte 22 carries
  code 5 (docs/enemy-sync.md): no enemy hold.
* **When it is over** (`scenerules::FaintStep`, each game its own and the guest the host's): 2 s after bit 14 clears, the
  position is compared with the one where he fainted: `moved` above 200 m (`kFaintJumpM`), `stayed` below; no readable
  position for 20 s: `lost`. Log `[scene] faint #n over: this game's Sam woke D m from where he fainted (moved; S s fainted;
  now (...)): ...`.
* **Her faint** (`RegroupAfter`: moved, more than 30 m from the host, host_save=1 and a co-op session): she is taken back to
  him at once: `... : D m from the host: she is taken back to him`, `[scene] regroup #n (her faint): placed at the host's
  position (...)`.
* **His faint**: on her game `[scene] faint over: the host woke D m from where he fainted (moved; ...): the regroup offer opens`
  and the one-time offer as one info-log line (round 40), "The host fainted and woke up 1.7 km away: hold F or the pad's X
  to join them" (no "(60 s)": the count is in the log and the F9 menu)
  (`[scene] regroup offer #n: '...'`). F or the pad's X held 0.8 s (the pad not on the Local-test host's game; `scene 10` in
  hidden runs) accepts: `[scene] regroup offer #n accepted (the pad's X (XInput #0) held, after S s; D m from the host)`. It
  closes after 60 s (`expired`), when she is within 30 m (`not needed`), or when the link, the session or the open world goes
  (`cancelled`).
* **The teleport** goes through `game::PlacementGate` to the host's position, retried each second for 15 s (`[scene] regroup
  (...): NOT placed within 15 s` otherwise), then `[scene] regroup #n check: she is D m from the host` 3 s later. Review fix:
  only within one open region (`scenerules::RegroupPlace`): his fresh AREA in a section, naming another region or an area
  change, or she in a linear area, means his coordinates are another map's: her faint gives `... : no regroup (the host is in
  a section)` (or `(the host is in another region)`, `(she is not in the open world)`), and a pending teleport (hers or an
  accepted offer's) is dropped before a try: `[scene] regroup (...): no regroup (...): not placed`. The section / region
  follow decides where she goes. Unit-tested only.
* **Switches.** `faint_regroup=0`, `cutscene_sync=0`: neither banner nor regroup (`[scene] faint regroup off...`). With
  `host_save=0` the banner only. `[config] faint_regroup=N`.
* **Not covered.** A real MULE knock-out (only `dev_faint`: docs/dev-tools.md "Dev faint"); relayed PHIT melee that faints the
  guest is unchanged; a real player presses the loading screen's Resume Game himself.
* Proof: `two-games-host-faint` (docs/hidden-testing.md "Round 38 G35"): `20261204-015347` PASS.

### Fast travel (round 41, M7 G57)

The game's FastTravel flow (DSGameState bit 12; flow record 8, started by `DSMissionLogicCommand FastTravel 0x1433C9A10(point
id)` or a private room's terminal) goes through the destination's private room (gs `PrivateRoom|FastTravel|DirectIntoPrivateRoom`
at once; the point's `+0xC0` is the room), puts Sam at the construction point (the same area) or changes the area (another
region), and ends in that room; the player then walks out of it. Before round 41 the follow keyed on the area only: a fast travel inside one region left the partner
behind, and the travel's hidden poses removed the partner body as "asleep". Now (switch `ft_follow`, session.ini, default 1;
host and guest with `cutscene_sync=1`; the launcher does not write it):

* **Each game's own** (`scene_sync.cpp FastTick`, `scenerules::FaintStep` with `kFastJumpM` 500 m): `[scene] fast travel #n:
  this game's Sam (his Sam | her Fragile) began a fast travel (gs bit 12) at (...): FAST start sent`, then 2 s after the bit
  clears `[scene] fast travel #n over: this game's Sam moved D m (moved | stayed; S s travelling; now (...)): ...`. Both go to a
  partner whose scene HELLO has `kCapFast` 0x1000 as SCN1 FAST (type 10, 44 B: phase start / end, flags guest / moved, area,
  number, from, to, the jump; strict). An older build counts the type as reserved.
* **The host's fast travel, on the guest** (host_save=1, a live co-op session): `[scene] fast travel: the host began a fast
  travel (FAST #n, ...)` (the partner body hides meanwhile: `[sync] partner fast travelling (gs bit 12): body removed`); at
  his FAST end with `moved`, one native info-log line, "<host> fast-travelled 1.7 km: you are taken to them" (`[scene] fast
  travel follow: '...' on her info log`; `[notice] scene started: "..."`). She is then placed at his position (the regroup's
  teleport, `TeleportMode::place`, its ground probe; z + 0.5) once `scenerules::FastFollow` says so: a live pose of his
  within 3 s that is within 100 m of his FAST's `to` (not the last pose from before the travel), he is not in a vehicle,
  both are in one open region (`RegroupPlace`), she can be placed (not loading, not carried, the world ready, the placement
  gate; tried each second). `[scene] fast travel follow #n: placed at the host's position (...), D m from where she was, S s
  after his FAST: ...`, then `[scene] fast travel follow #n check: she is D m from the host (...)` 3 s later. Within 30 m of
  him already: `not needed`; his AREA in a section or another region: `not here (...): the area follow takes her there`; no
  link or session: `dropped`. Not placed within 90 s (`kFastAutoMs`): the faint's one-time offer opens with "<host>
  fast-travelled 1.7 km away: hold F or the pad's X to join them" (60 s; F or the pad's X held 0.8 s; needs
  `faint_regroup=1`). Waiting is logged once per reason (`[scene] fast travel follow: waiting (...)`).
* **The guest's own fast travel** (the user's rule, round 41): never refused. Her game logs `... moved D m (moved; ...): her own
  fast travel: never refused (ft_follow), the host's info log says so; she rejoins him by walking, the late-join teleport or
  Teleport to partner`; the host's info log shows "<guest> fast-travelled 1.7 km away" (`[scene] fast travel: '...' on your info
  log (the guest's own fast travel: never refused ...)`). A host follow she had not taken yet is dropped by her own travel.
* **Mirrors while travelling.** On the guest, from the host's FAST start to its end (at most 60 s, `scenerules::TravelHeld`;
  `scene::PartnerTravelling`), enemy mirrors are not released as "host far / hidden / unrealized" (`[enemy] the host is mid
  fast travel (FAST #n): mirror id=... release waits for its end`); after it the usual rules (a mirror left far behind is
  released, the new place's enemies are mirrored afresh). On either game, its own parked vehicle stays reported while its bit
  12 is on (`[vehicle] our parked vehicle ...: kept reported while our Sam is mid fast travel`); after it the 250 m rule.
* **Info log only.** No custom panel: the lines go through the scene notice channel (`View.event`), the banner box is dev-only.
* **Switches.** `ft_follow=0` or `cutscene_sync=0`: none of it (`[scene] fast travel follow off ...`). `host_save=0`: the info-log
  line only. `[config] ft_follow=N`.
* **Not covered.** A fast travel to another region (an area change: the region follow, unproven; G58), a fast travel started
  from a private room's terminal (the real one; `dev_fasttravel` does not complete from the open world, docs/dev-tools.md
  "Dev fasttravel"), the walk out of the destination's room (the guest waits for his live pose meanwhile), a host riding at
  his destination, the 90 s offer.
* Proof: none yet (docs/hidden-testing.md "Round 41 G57"). Built and unit-tested (`st_scene_rules_tests`). Two hidden runs of
  `two-games-fasttravel-follow` failed before the follow: `dev_fasttravel` (the mission script's FastTravel) started from the
  open world leaves the host's game black in `PrivateRoom|FastTravel|Setup|DirectIntoPrivateRoom` (90 s to a point without a
  room, 140 s to a prepper shelter with one), so his bit 12 never cleared and no FAST end was sent. Seen: his `FAST start
  sent`, her `the host began a fast travel (FAST #1 ...)` within 0.1 s, host saves unchanged, 0 game-server writes. A proof
  needs a fast travel from a private room's terminal and a scripted room exit (G65). Note: the host's own game resets enemy
  ownership when it enters the room (`[enemy] the world or the link changed ...: every mirror released`), which the guest's
  'host far' hold does not cover.

### The host on her map (round 41, M7 G59)

Native only (the user's rule): the host is one of the game's own user markers (the map screen's route pins) on the guest's
map, so her game draws it on the cuff map, on the compass and as its own in-world marker with the distance. No overlay pip,
edge arrow or compass strip. Code: `native/mod/partner_map.{hpp,cpp}`, the pure part `partner_map_rules.hpp`
(`st_partner_map_rules_tests`); the pool's read / add / remove in `dev_tools.cpp` (byte-checked, "Teleport to map marker" in
debug-actions.md; the remove `0x142F378B0` is new in round 41).

* **Who has it** (`pmaprules::GateOf`): only a guest with `host_save=1` (her world is the sandbox copy of the host's save, wiped
  at each session start) and `partner_map_marker=1` (config, the default; `[config] partner_map_marker=N`). Logged once at
  start: `[pmap] guest: partner marker on: one of the game's own user markers on the host, in a route of its own, moved about
  once a second`.
* **Never on the host.** User markers are part of the saved world (the complete-100 save holds 7 of them, run
  20261124-183504); no non-persistent marker kind is known, and a removal before every save of his is not proven (the save
  guard's detection is best effort, with a 3 s cap). So his game never adds one: `[pmap] host: partner marker off on the host:
  the game's user markers are saved with the world, so a marker on his map would be kept in his real save (...)`. A guest
  with `host_save=0` (her own real save) gets none either.
* **The 1 Hz step** (`pmap::Tick` from player_sync, `pmaprules::Decide`): her world played (no load / area change / fast travel
  bit, Sam there, the pool readable), a live session with her world ready, the host's newest pose (STP1,
  `sync::PartnerNewestPose`) under 5 s old, his fresh AREA (`scene::HostArea`) naming her open region with no section and the
  pose newer than the area's start. Then:
  * **add** (`the host is far`): from 80 m, with the game's own add `0x142F22C90` (its ground snap), into a route letter
    with no marker of hers (E first, then D .. A; all five hers: none, logged), number 0, so the game's own remove of it never
    touches her routes. `[pmap] guest: partner marker E0 (id n) placed at the host (x, y, z), D m from her, his pose S s old
    (the host is far)`; once per link session one line in her game's own info log: "<host> is on your map: route E"
    (`[pmap] guest: notice: "..."`).
  * **move** (`the host moved`): he is 3 m (flat) from it and the last place was 1 s ago: the same add into the same slot (the
    game replaces the slot's marker: one marker, never a second). Logged at most every 10 s with a count.
  * **remove** (the game's own remove): under 50 m (his name tag shows him; shown again from 80 m), his pose stale, he is not
    on her map (another region, a section, an area change), no live session, a save of hers pending (best effort), or the
    switch off for now (`partner_map 1 0`). `[pmap] guest: partner marker E0 removed: <why> (the host D m from her)`.
  * The marker gone without a remove of ours (same world): within 250 m the game removed it as reached (hidden below that
    distance + 20 m from then on); farther, she removed it on her map (the third time within 2 min pauses it for 2 min).
  * A marker in our route within 1 m of our last place after a load of hers is taken back, not doubled.
* **Her sandbox save.** Her auto and manual saves are refused on the guest (round 36); a quick save lands in her dummy folder,
  which the session wipes at each start. The marker is also removed while a save of hers is detected.
* **The compass.** The game's own user markers show on her compass and in the world; nothing of ours draws them.
* **Not built.** MKR1 shared route pins (her pins on his map would be stored in his real save: same rule; log-only, an open
  item). An overlay pip / edge arrow / compass strip (custom UI: needs the user's choice).
* **Debug action** `partner_map` (Dev tab, "Partner map" in debug-actions.md): 0 the status and every user marker in the pool;
  1 <0|1> off / on for now on the guest.
* **Proof** (docs/hidden-testing.md "Round 41 G59"): `20261204-171541-two-games-partner-map` PASS (81 steps, 100 s,
  complete-100): the host 508 m away at Heartman's Lab, E0 placed with his pose 0.0 s old and "The host is on your map: route
  E" on her info log 0.9 s after his teleport (the run's clock); her map shows the E marker at the lab; at the Doctor (354 m
  further) it moved there 1.0 s after his teleport, 1.6 m from his pose, the pool 8 (her save's 7 + the one partner marker)
  at every check; off for now / on again; Teleport to partner: removed (the host is near), her pool back to 7. The host's pool 7 at the start and the end,
  his saves unchanged, 0 game-server writes, Steam stats guard on.

### Pings (round 41, M7 G60)

Native only (the user's rule): a ping is the game's own map marker. No overlay pin, chat wheel or text chat. Code:
`native/mod/ping_relay.{hpp,cpp}` (from player_sync's tick, after partner_map), the pure part `ping_rules.hpp`
(`st_ping_rules_tests`); the pool's read / add / remove in `dev_tools.cpp` (byte-checked, as "The host on her map"). No new
ds.exe call site.

* **Sending.** A player who places a user marker on the map (the map screen's route pins) pings that spot. Every 500 ms each
  game reads its own user-marker pool; a marker that was not there at the last read of the same world and area goes to the
  partner (`pingrules::DetectStep`; never the save's own markers: the first read, a new world or area, a failed read only
  re-baseline; never the partner marker or the ping marker). At most one per 2 s. `[ping] host|guest: sent #n (seq s): this
  player's new map marker C0 at (...), 60 m north of Sam, area a`.
* **PNG1** (32 B, channel 6, `link::PopPing`'s own queue): "PNG1", kind (0 a map marker, 1 the debug action's test ping),
  the marker's letter / number, flags, seq, the position, the area. Decode is strict (size, magic, kind, flags, the reserved
  field, finite coordinates). Sent only to a game whose SCN1 HELLO has `kCapPing` (0x2000; `ping_relay=1` there; the HELLO needs
  `cutscene_sync=1`). session.ini `ping_relay=0|1` (default 1; `[config] ping_relay=N`; the launcher does not write it).
* **Who shows what** (`pingrules::GateOf`, logged once at start):
  * **a `host_save=1` guest** (her sandbox world): one of her game's own user markers at the spot for 15 s. The game's add
    `0x142F22C90` (its ground snap), number 0, in a route letter that holds no marker of hers and is not the partner marker's
    (E first); her game draws it on her map, her compass and in the world with its distance. Removed with the game's own remove
    `0x142F378B0` after 15 s, at once when the session ends or her game saves; a newer ping replaces it in the same slot.
    `[ping] guest: ping marker E0 (id n) placed at (...), 0.0 m from the ping's spot, removed in 15 s` and one line in her
    game's own info log: "<host> marked a spot 60 m north of you: route E, 15 s". A ping that comes while her world is not
    played (a load, an area change, a fast travel) waits up to 30 s; one on another map is not placed ("... on another map").
  * **the host**: no marker. His real save keeps every user marker (as partner_map: no non-persistent kind is known, a removal
    before each save of his is not proven). `[ping] host: no marker on the host's map (his real save would keep it): the info
    log only` and one line in his game's own info log, "<guest> marked a spot 60 m west of you". A `host_save=0` guest gets the
    same (her own real save).
* **The 'Hey' call:** relayed since round 42 by its own narrow path, with or without `voice_sync` ("The Hey relay" below).
* **Debug action** `ping` (Dev tab, "Ping" in debug-actions.md): 0 the status and the pool; 1 <m east> <m north> a test ping.
* **Proof** (docs/hidden-testing.md "Round 41 G60"): `20261204-174554-two-games-ping` PASS (64 steps, 91 s, complete-100). The
  host's map marker 60 m north was sent 0.56 s after the game's add; the guest placed E0 0.00 m from his marker's spot 0.0 s
  after it came, "The host marked a spot 60 m north of you: route E, 15 s" on her info log, her pool 7 -> 8; her map shows the
  E marker north of Sam (`02-guest-map`); removed 15.2 s after it was placed with her map open, gone from the map
  (`03-guest-map-after-15s`), her pool back to 7. Her marker 60 m west: the host's info log "Your partner marked a spot 60 m
  west of you" (`04-host-infolog`), his pool held only his own test marker (0 ping markers). Saves unchanged, 0 game-server
  writes, Steam stats guard on both.
* **Not run:** a real player's pin on the map screen (the run's `dev_marker 1` is the game's same add plus its new-route
  call), a ping during her load or area change, a `host_save=0` guest, her save or reload with a ping marker shown.

### The Hey relay (round 42, the M7 G60 follow-up)

The user's decision (2026-12-04): Sam's 'Hey' call (the pad's shout) is synced. When either player calls out, the partner's
game plays the same shout from the partner body, positional, through the game's own voice path; with `voice_sync=0` (the mod's
default) too; never twice when `voice_sync=1` already relays it; about one per 2 s; no icon, banner or info-log line (the
user's native-UI rule: the voice is the signal, log lines only). Presentation only: neither save changes. Code:
`native/mod/hey_relay.{hpp,cpp}` (from player_sync's tick, after `pvoice::Tick`, with the same frame), the pure part
`hey_rules.hpp` (`st_hey_rules_tests`, 167 checks since round 45), `partner_voice`'s `PlaySituation` / `PlaySentenceRes` /
`LastPartnerLine` / `SituationHas`,
the scene CAPS message (`scene_rules.hpp` `kScnCaps`, `st_scene_rules_tests`). session.ini `hey_relay=0|1` (default 1;
`[config] hey_relay=N`; the launcher does not write it).

* **This game's shout** (byte-checked, logged and off when a check fails; the detours call the original first and only read):
  the on-foot shout handler `0x1428C51F0` (the input function `kDSFunctionCommon_Shout` 0xE2) queues one of its shout
  situations (a counter cycles a table of 4: `0x144BD1660`; 4 more in player state 0x6F: `0x144BD1680`; 12 with a gesture:
  `0x144BD1600`; each a pointer table to the u32 situation hash) with `call 0x1427352E0` at `0x1428C54C8` (add rcx,0x4500;
  jmp to the locked enqueue `0x1426A6330`): a detour on `0x1426A6330` takes the call whose return address is `0x1428C54CD`.
  On a zipline `0x14285B750` queues situation `0x50E4B74E` with `call 0x142735300` at `0x14285BED2` (jmp `0x1426A63C0`): a
  detour on `0x1426A63C0` takes the call returning to `0x14285BED7`. Only a shout the game really queued, on this game's own
  Sam, is sent: `[hey] <role>: this player's shout #n: the call on foot, situation 0x62F7EBFD (0 of its table), queued by the
  game`.
* **HEY1** (channel 6, 20 B: flags, seq, the situation hash, the sender's ms clock): at most one per 2 s
  (`... not sent: the last went 1.2 s ago (one per 2 s)`), only to a partner whose scene CAPS (SCN1 type 11, sent after every
  HELLO; the HELLO's own caps word is full) says `kCap2Hey`. An older build or `hey_relay=0` on the partner: nothing is sent,
  `[hey] <role>: shout #n NOT sent: the partner does not take HEY1 ...` (an older peer counts the CAPS message as one bad
  SCN1, nothing else). Flags: from the host, Sam (this player's character is Sam), voice_sync (this game has `voice_sync=1`
  and is Sam: its STS1 talk carries the same shout), dev (the sandbox dev op's shout).
* **The partner's game** (`heyrules::Decide`): plays the situation with partner_voice's `PlaySituation`: one of that situation's
  sentences in this game's own resident group (seq modulo the count) through `DSTalkComponent::PlaySentence` on the invisible
  echo that player_sync keeps at the partner body's head: positional, the same gates as a partner line (paused, a menu, a
  cutscene, loading, over 100 m), the line's own subtitle never dropped (the call's sentences are non-verbal: the game shows
  none). `[hey] <role>: the host's shout (seq n, situation 0x..., the call on foot) played from the partner body: ...; 35 ms
  after the shout`. Not played (one log line, nothing else): a duplicate, a hash this build does not know, under 1.5 s after
  the last, a partner who is not Sam (his shout is Sam's voice, never from her body), and `voice_sync=1` on both games:
  `not played here: voice_sync=1 on both games plays the same shout as the partner's talk (STS1)`; 2.5 s later the log says
  whether his STS1 talk did play one of that situation's sentences within 3 s of the HEY1 (`... was heard once, as the
  partner's talk (STS1)` or `... was NOT heard as the partner's talk ...`).
* **A Fragile-suit partner (round 45, the user's decision (d) of 2026-12-05).** When the receiving game's own view of the
  partner body is Fragile's porter suit (`realbody::SlotIsFragileSuit(partner)`; no new wire flag), her call plays Fragile's
  radio line "Hey Sam." from her body instead (`heyrules::Verdict::fragile`, whatever the HEY1's Sam flag says: never Sam's voice
  from her body; the duplicate, unknown and 1.5 s rate checks as before). Fragile has no call or situation line of her own, so
  the line is loaded on demand: the SentenceResource `e2369193-9b86-eb43-9d75-4de548a3ce94` (voice `vr0040_frg`; its
  LocalizedTextResource reads "Hey Sam." in English; found offline with `tools/re/ds_archive.py core --strings`) of
  `localized/sentences/ds_lines_mission/lines_m00210/sentences`, through a StreamingRef {path, GUID} copied into the local
  player's streaming manager (story_jump's MovieRef pattern: the String ctor `0x14190AA00` / dtor `0x14190AD20`, the
  StreamingRef copy `0x141DDB460`, the release `0x141DE4320`, the manager's vtable `0x143C1DEC8` +0x10 = its register
  `0x141DE3F30`; decompiled again, 5 byte checks at install, every call SEH-guarded; a failed check logs
  `Fragile's line "Hey Sam." is OFF: ...`). The loaded object must be a SentenceResource (RTTI `0x144ADC440`) with that GUID; it
  plays through `pvoice::PlaySentenceRes` (the same gates, emitter and `DSTalkComponent::PlaySentence` as the Sam shout, the
  game's own subtitle) only while the partner body is still her suit. The reference is held 15 s after the last play (a second
  call plays at once), then released (`[hey] host: Fragile's line released 15 s after its last play (played n, loads n, releases
  n)`). A load that does not arrive within 10 s is released and the call not played; a call that waited over 5 s is not played;
  3 failed loads (or any faulted call) turn the line off for the session; every failure is one log line and plays nothing. Her
  own game still mutes her Sam's call (`self_voice=auto`: `[voice] counts: ... local player talks muted n`), and the host's
  subtitle relay does not show his field line "Fragile: Hey Sam." on her game. The status (`hey 0`) adds `Fragile's line: on,
  n call(s), n played, n not played, loads n, fails n, late n, releases n, held | not held`.
* **The launcher's Local test** writes `voice_sync=1` on both games ("Hear your partner's voice", on by default): there the
  host's shout reaches the guest as his STS1 talk and the HEY1 only confirms it; with the box off (`voice_sync=0`) the HEY1
  plays it. Until round 45 a Fragile guest's call was never played on the host's game (her character is not Sam); now her
  porter suit plays her own line (above). A partner who is not Sam and not drawn as her porter suit still plays nothing.
* **Debug action** `hey` (Dev tab, "Hey" in debug-actions.md): 0 the status; 1 [n] a sandbox-only dev shout (the game's own
  enqueue, as the shout handler calls it); 2 <0|1> test only: this player's shouts are sent as Sam's.
* **Proof** (docs/hidden-testing.md "Round 42 G60 follow-up"): `20261204-220410-two-games-hey` PASS (68 steps, 93 s,
  complete-100, the launcher's Local test ini). A: the host's dev shout (0x62F7EBFD) sent 13 ms after the game queued it (flags
  0xF); the guest's STS1 played the shout's sentence from his body 1.59 m from her (PlaySentence = 1), her HEY1 came 41 ms after
  the shout and was not played again (`voice_sync=1 on both games`), 2.5 s later `heard once, as the partner's talk`; no
  `partner shout` on her game. B: her Fragile shout went out (flags 0x8) and the host did not play it (not Sam); sent as Sam
  (test), the host played it from her body 1.53 m from Sam 35 ms after her shout (PlaySentence = 1). Saves unchanged, 0
  game-server writes, the Steam stats guard on in both games.
* **Proof, round 45** (Fragile's line): `20261205-212538-two-games-hey` PASS (77 steps, 198 s, complete-100, the launcher's
  Local test ini, the guest in Fragile's porter suit). A unchanged (the host's shout heard once on her game as his STS1 talk).
  B: her shout (flags 0x8) reached the host 42 ms after it; his game registered the reference, the SentenceResource loaded
  after 0.05 s (ShowSubtitles 1, text yes) and PlaySentence = 1 on the talking entity 1.52 m from her body's root, 73 ms after
  her shout; his game showed its own subtitle `Fragile: "Hey Sam."` (relayed to her, not shown there: a field line). Her own
  game muted her Sam's call (`local player talks muted 1`). Her second call (sent as Sam, test `hey 2 1`) played the same line
  from the held reference 25 ms after the shout (no second load, no Sam shout from her body); 15 s later the reference was
  released (played 2, loads 1, releases 1); his status `2 played, 0 not played, 0 not Sam`. Saves unchanged, 0 game-server
  writes, the Steam stats guard on in both games. Since the body view wins, round 42's Sam-shout play from her body (the
  PlaySituation path, `hey 2 1`) is proven only by `20261204-220410`.
* **Not run:** a load failure or timeout in a game (unit tests only), a Fragile partner in the leather jacket (not her porter
  suit: plays nothing, as before), the pad's own call button (the run's probe pressed RS, LS and Y on the guest's pad: none is the call; the dev op
  is the game's same enqueue), the zipline call, the 0x6F and gesture tables, the HEY1 play path from host to guest with
  `voice_sync=0` (the launcherini test may not change `voice_sync`; unit tests only), two PCs (the delay is then unknown: two
  clocks).

### Far apart (round 41, M7 G61)

Native only (the user's rule): one line in the guest's own info log per situation, no banner, no overlay; the distance stays the
name tag's suffix. Code: `native/mod/far_apart.{hpp,cpp}` (from player_sync's tick, after ping_relay), the pure part
`far_rules.hpp` (`st_far_rules_tests`, 85 checks); the vehicles' part `vshare::Regroup` / `GuestBinding` in vehicle_share.cpp.
No ds.exe call site of its own (reads through game_api, `sync::PartnerNewestPose`, `scene::HostArea`).

* **Who.** The guest of a `host_save=1` session, session.ini `far_notice=0|1` (default 1; `[config] far_notice=N`; the
  launcher does not write it). The host gets no line (his enemies and vehicles are his own whatever her distance, and he has no
  AREA of hers to tell another region from a long way): `[far] host: far notice off on the host`.
* **The zones** (`farrules::Classify`, once a second): **far** when the host's fresh pose (under 3 s, received after his AREA
  named his area) is beyond `enemy_mirror_radius` + 100 m (350 m by default) for 5 s; **another region** when his settled AREA
  names another open region than hers for 20 s (the region follow, when on, lands her there in about 9 s first); **in range**
  within `enemy_mirror_radius` (250 m) for 1 s. Undecided (the decided zone kept, the hold restarted): her own load / area change
  / fast travel / setup, his fast travel (FAST), his area changing or a section (the scene notices say those), her in a linear
  section, no fresh pose, the band between 250 and 350 m. `[far] guest: in range -> far: the host 439 m from her (...)`.
* **The lines** in her game's own info log (`nativeui::Post`), stable texts (no live distance): "<host> is far away: enemies and
  vehicles are not shared", "<host> is in the West: enemies and vehicles are not shared", and on the return "<host> is back in
  range: enemies and vehicles are shared again". The same far / region line not again within 2 min (a flap across the edge is
  quiet: `far (posted within the repost window: quiet)`); a back line only when a far / region line was the last one posted and
  the last back line is 2 min old. The session's first decision says nothing when they start together (one far line when they
  start apart). The session's end starts everything afresh.
* **What 'not shared' means.** Enemies: the host sends his MULEs' frames at 10 Hz within her mirror radius only; beyond it her
  mirrors are given back and her copies run their own AI (placed at his places within 1000 m). Vehicles: the shared identities
  still flow (an ADD the host makes far from her is still mirrored: the run's truck), but a vehicle he drives or parks far from
  her is only re-placed by the binding's next table (every 30 s before) and the drive frames work near the players only.
* **The return.** On every far / region -> in range (posted or quiet): `vshare::Regroup` asks the host for his vehicle table on
  the next settled tick (not at the next 30 s period; the wire reason stays 1, a host decodes 0..2 only), clears the re-place
  cooldowns of his vehicles (one he moved while she was far is put on his spot by that binding) and logs the binding after the
  answer (`[vshare] guest: regroup (...)`, `... regroup: the host's table came 0.1 s after the ask`). The enemy mirrors need
  nothing new: his frames resume within her radius and they enter as always. 5 s after the return: `[far] guest: 5 s after back
  in range: enemy mirrors n (m at the return); vehicles: shared, table n, bound n (...), re-placed n since, ...`.
* **The v0.14 copies** (vehicle_sync=1..4, or the real ones off): a parked vehicle is reported while its owner stays within 250 m
  of it, whatever the partner's distance; nothing to rebind there, unchanged.
* **Debug action** `far_apart` (Dev tab, "Far apart" in debug-actions.md): 0 the state in the log.
* **Proof** (docs/hidden-testing.md "Round 41 G61"): `20261204-180505-two-games-far-apart` PASS (62 steps, 160 s, complete-100).
  Both at the MULE camp southwest of Lake Knot City (10 frozen mirrors). She went to the Craftsman: far decided 439 m away 7 s
  after her goto (her 5 s load, then the 5 s hold), "The host is far away: enemies and vehicles are not shared" posted to her
  info log; her mirrors were given back (n=0 while far). The host spawned a truck meanwhile (mirrored on her side while far).
  Teleport to partner: her 10 mirrors were on again 0.0 - 0.6 s after the placement; the back line 1.9 s after it (on her info log
  in `03-guest-back`); the host's table asked 2.0 s after it and received 0.1 s later (23 vehicles, 20 bound, nothing to
  re-place); 5 s later 10 mirrors, 20 bound. Saves unchanged, 0 game-server writes, Steam stats guard on both.
* **Not run:** another open region (needs `section_follow_area=0` and a cross-region move; complete-100 starts in area 200),
  a vehicle the host moved far from her and re-placed by the regroup (the run's truck was mirrored while she was far), the
  repost window in a game.

### The host's death and Retry (round 38, G34)

**Measured** (run `20261204-025829`, `two-games-enemy-camp-host-death`; the host killed with `dev_kill` at the MULE camp
southwest of Lake Knot City, his last save a manual save on the highway 3 km away): `coop_session 7 1` said **no checkpoint**
before and after that save (a save makes none; the game's death manager 0x142DD0370 retries at once only with one). His
game: PlayerDied (gs bit 42) at once, Knot Space (bit 9) 4 s later, a 13 s death cutscene (the guest held by the cutscene
hold, released after it), the Seam (Knot Space; his forward stick moved him 0 m), then 1.1 s after a pad A a loading screen
(Loading, Setup, Resume Game) and he was back **at his last save's place, 3024 m away, with no load request**: no
0x14362D750 call (no `[coop] host:` line at all), so as far as the mod can tell the same world (the enemy ownership state
kept: a MULE truck still `owner guest` after it), 53.8 s in all. So a death without a checkpoint is a repatriation, not a
save load: no save to follow (whether the game resets any mission state in it was not read). The guest got only the Knot Space banner (G33), her enemy hold and nothing after it: she stayed at
the camp, 3028 m from him. A death with a checkpoint (an automatic Retry) or the Game Over screen's Retry was not met.
Round 38 runs since (`20261204-033942`, `-034301`, `-035230`): his death's cutscene comes only with his input in the Seam
(no stick, no cutscene in 60 s; a 5 s forward stick every 5.5 s started it after 3 tries, 26 s after Knot Space, both
runs); it lasted 10.4 to 12.9 s; then the Seam again, and the third or fourth pad A (every 4 s) brought the loading screen;
he was back 3024 m away at his last save's place 52 to 55 s after dying, the same as the first measurement.

What the mod does now:

* **The watch** (scene_sync `DownWatchTick`, log only, both games): `[scene] down #n: this game's Sam (his Sam) is down
  (died (bit 42)) at (...)`, `[scene] down #n over after S s: this game's Sam is back D m from where he went down (moved;
  now (...)); seen: died (bit 42) Knot Space (bit 9); this game loaded meanwhile (a Retry or a load)` (the loading screen
  counts), and on the guest the host's from his AREA and pose: `[scene] down: the host is down (his AREA: Knot Space (bit
  9))`, `[scene] down over: the host is back after S s, D m from where he went down (moved; now (...), G m from her); seen:
  ...; her game loaded meanwhile | no load here; <what follows>`.
* **His repatriation far away** (no load here, a jump over 200 m, she more than 30 m from him, `faint_regroup=1`,
  host_save=1 and a live session: `scenerules::RegroupAfter`): G35's one-time regroup offer opens with its own text, "<host>
  died and was repatriated 3.0 km away: hold F or the pad's X to join them (60 s)" (`... ; the regroup offer opens (his
  repatriation)`, `[scene] regroup offer #n: '...'`); accepted, expired or closed exactly as after a faint ("A faint" above).
  Not when her game loaded meanwhile (his Retry: the teleport below) or while another regroup runs.
* **His Retry** (the hook sees index -2: the Game Over screen's Retry, or the death manager's automatic one): `[coop] host:
  Retry (the in-memory checkpoint) ...` as before (the newest autosave of the world goes to her, approx), then `[coop]
  host: repatriation (load #n): your Retry: the partner loads your newest autosave now and is teleported to you once you
  are back in the world; your game's next save is offered to her (none is forced)`. Her banner while it runs: "<host>
  retried from a checkpoint: you rejoin them (repatriation)". On her side, after the load: `[coop] guest: repatriation:
  the host's Retry (save #n, <slot>, approx) is loaded: teleport to the host once he is back in the world (60 s at most);
  ...`; the teleport waits 2 s, then for his STATE to say world with that load's counter and for his pose
  (`coop::rules::RepatriationTpStep`): `[coop] guest: repatriation (the host's Retry): teleport to the host, back in the
  world, at (...) (debug action #n: Teleport to partner)`; after 60 s his last known position (`... (his retry load did not
  end within 60 s here: his last known position) ...`) or none (`... no position of the host within 60 s: no teleport`).
  Review fix: the story follow's generic teleport (`... teleport to the host (debug action #n ...)`, 2 s after the load, to
  any partner position) no longer runs while this one waits: it used to fire first, at his stale pre-retry position.
* **His next save** after a Retry: back in the world, story follow is armed as a "repatriation" (`SectionArm::repatriation`;
  `[coop] host: story follow: repatriation (load #n): back in the world after your Retry: the game's next save is offered
  to the partner at once ...`): the game's next save (none is forced) is offered with no 20 s gap and whatever the story
  (`[coop] host: story follow offer (<slot>, repatriation): load #n ...`), so the mission state of his retry (cargo,
  timers) reaches her there; she verifies it and is teleported to him as after any story follow. The arm is taken once
  per Retry (HostStoryTick `repat_done`; not in the world-change block: the hook sets the Retry's counter after the world).
* **Hidden tests.** `coop_session 7 2` on the host without a checkpoint (the game ignores the request): the detection and
  her path run as for a real Retry, and now `[coop] host: TEST: the Retry without a checkpoint is ignored by the game: you
  stay in the world (load #n not pending)`, so his STATE says world again at once (before, it read "loading" for 180 s).
* **Unit tests:** save_xfer_tests (the repatriation arm: armed whatever the story, no gap, not dropped by a cancelled
  section entry, a save written before the arm is not its; `RepatriationTpStep` wait / go / late / give up), scene_rules_tests
  (the repatriation offer's text and flag).
* **Proven by a run** (`20261204-035230-two-games-enemy-camp-host-death` PASS, docs/hidden-testing.md "Round 38 G34 /
  G37"): his real death (no checkpoint) and repatriation 3024 m away; her `down over: ... no load here; the regroup offer
  opens (his repatriation)` and the offer "The host died and was repatriated 3.0 km away: ..."; `scene 10` accepted after
  12.5 s, placed 3028 m, her check 0.0 m from him. The offer takes the accept only once his wake-up cutscene is over (the
  presses before it were dropped: OfferIn.can; 12.5 to 15.5 s in two runs), so a real player holds F / X again then.
* **Not proven by a run:** his Retry with a real checkpoint (none was met), the repatriation teleport and the
  "repatriation" story follow offer: they moved to their own scenario, `two-games-host-retry` (on the highway, `coop_session
  7 2`; the camp refuses every save, refusal 0x2), which has not run yet (the round's run budget went to the death run).

### The partner's status (round 38, G36): reverted

Reverted at the user's request (2026-12-04): native UI only; the nametag shows the name only. Round 38 had put the partner's
health, blood, stamina, battery and boots under the name tag (a bar and a line, an 8-byte block on STN1) and a "<partner>
is down / in the Seam / back" banner; all of it is gone (the tag, the banner, the STN1 vitals bits, `vitals_rules.hpp`, the
`name_tags 4` / `5` ops). The partner's down moments keep their own banners (G31 DOWN, G33, G35). STN1 is the v1 frame again
(flag bit 0 only); a mixed build is refused at HELLO anyway. The old proof run `20261204-022352-two-games-partner-status`
stays protected as history; its scenario is retired.

### The host's orders relayed to the guest (round 39, G40 phase 1)

The host's orders in progress and the order pieces his Sam carries reach the guest's game as ORD1. Nothing is drawn for
them: the "Host's orders" panel of round 39 was reverted at the user's request (2026-12-04: native UI only; the orders
panel is gone, ORD1 stays for logs and follow). Her own game's order list already holds the host's accepted orders after
each follow (she plays a copy that follows his saves), so the game's own order UI is where she sees them. ORD1 stays: it
carries the follow-wait flag (G42, her "Waiting for <host> to save" notice), the world progress (G44, her follow verify),
the order list (G45 mission hold, G46 timers) and the `[orders]` log lines. Read only on both games: nothing in either world
changes (guest orders and order cargo are later milestones: M9 relays her orders, M6 makes order cargo host-owned).

* **The host** (`order_relay=1`, default; needs `cutscene_sync=1`; native/mod/order_relay.cpp): once a second while in a world
  he reads his orders in progress (`story::ReadNow`, the G29 record) and the baggage pieces his Sam holds that belong to an
  order (the baggage manager's array: `+0x80 == 1` held by Sam, `+0xB0` the order, the list item's NameCode `+0x34`; the same
  byte-checked sites as the actor census). He sends ORD1 (order_rules.hpp: version, flags, the episode, the done CRC, up to 6
  orders {id, Order No., main / sub}, up to 16 pieces {NameCode, order id}; 16 + 8n + 8m bytes, link channel 6) on a change
  and once a second, only to a guest whose SCN1 HELLO says `kCapOrders` (0x100): an older build gets none (its link would
  hand ORD1 to its combat consumers as a bad message). Logs: `[orders] host: N/N byte checks ok; the order pieces Sam carries
  are read`, `[orders] host: the guest takes ORD1: ...`, `[orders] host's own: Order 5 (main, id 60), Order 6 (sub, id 65);
  pieces Sam carries: 6: 0x516B8D6D (id 60) x6` (on a change), `[orders] host: sent ORD1 #n (B bytes): ...` (on a change).
* **The guest** (`order_relay=1`): `[orders] host: Order 5 (main, id 60), Order 6 (sub, id 65)` on each change of the list
  (`none` when nothing is in progress, `no story state` while he is not in a world), `[orders] host's pieces: ...`, `[orders]
  guest: the name of id 60: "..."` (once per order while she is in a world; her story tools' line says `order names on`):
  her log only. A bad ORD1 is dropped with `[orders] guest: a bad ORD1 dropped`.
* The order name: the mission resource's DescriptionText (a DSMissionDescription in place at `+0x50`) has MissionName, a
  `Ref<LocalizedTextResource>`, at `+0x8`: the name is `[res + 0x58]` (+0x20 the text, +0x28 its length). Five byte checks
  in the story tools (the two RTTI attribute entries `0x144DC7800` / `0x144DD55F0` with their type, offset and name; the RTTI
  names DSMissionResourceBase, DSMissionDescription, LocalizedTextResource); a mismatch turns off only the names (`order
  names OFF`): her log then shows ids only.
* Proof: `two-games-host-orders` (docs/hidden-testing.md "Round 39 G40"): `20261204-043243` PASS (with the panel, before
  the revert); after the revert see docs/hidden-testing.md "Round 39 G40 revert"; round 40 below. Not covered: Sam's pieces
  changing (pick-up / drop), an order failed, more than 6 orders, `order_relay=0`, a peer without `kCapOrders`.

### The host's orders in her native order list (round 40)

Native UI only: the host's order choices reach her game's own order list, markers and info log; nothing is drawn by the mod.

* **The show / hide mirror** (`order_track_mirror`, session.ini, default 1; the guest; needs `order_relay=1`). The cuff's
  order list lets a player hide an order (its destination marker and HUD line go away). ORD1 now carries that bit for each
  order (the game's getter 0x1433423D0: DSMissionInfo `+0x30` bit 19; the order's byte `+7`: bit 0 hidden, bit 1 "read",
  a decoder refuses hidden without read). Her copy of the order (the same id; she follows his saves, so his accepted orders
  are in her list) is set with the game's own setter 0x143344CE0 when the bits differ, at most once per 500 ms tick, 3 tries
  a minute per order. Only when the order is in progress here too (`+0x2C` state 4), and only what the cuff itself allows:
  never a main order (the resource's `+0x46` kind 0: the cuff's toggle refuses those) and never one whose "never toggled" bit
  4 is set. The setter (Ghidra: callers only the cuff toggle 0x1431F9D10 and the HUD's unhide 0x14281B110) sets the bit and,
  when "hidden or not active" changed, rebuilds the destination list itself (0x1433E1270, under its own SRW lock): safe on
  the game thread outside the cuff UI. Byte checks: the getter, the setter (159 bytes, the rel32s wildcarded) and the
  refresh, plus two RIP targets (the MissionSystem global 0x147C0AFF8, the refresh); a mismatch turns the mirror off, a
  fault in the call turns the setter off (`[orders] the hidden setter faulted`). Logs: `[orders] guest: order list show /
  hide: 5/5 byte checks ok; the hidden bit read, the setter on (her orders follow his)`, `[orders] track: Order 6 host
  hidden=1 guest hidden=0 -> set (id 65); now hidden=1; destination markers (type 9): a -> b`, a recount 2 s later; a
  non-set outcome (`not in progress here`, `a main order`, `never toggled`, `given up`) once per change. The host only reads.
* **Order notices** (her info log, the game's own localized items): `Order undertaken: "<name>."` (0x2E4BD2BB) when an
  order appears in the host's list after she is in the world, `Order completed: "<name>."` (0x3D1B214F) when one she saw in
  progress leaves his list completed (ORD1 flag `kFlagDone` 64: the host lists up to 4 ids whose state went to 4 when they
  left his list, for 30 s). The name is her own game's (her language); a "<host> undertook" text line was not used: it would
  be English only, and the order becomes hers too with the next follow. The orders running at her join are a baseline and
  post nothing; more than 2 new at once is a load (nothing posted); the seen / done ids live across reconnects (32 each), so
  a reconnect posts nothing again. Logs: `[orders] guest: order notices on: the host's orders already running are not posted
  (...)`, `[orders] guest: notice Order undertaken: "..." (the host's Order 39, id 320) (queued for the info log)`, then the
  `[nativeui] post` / `held` lines of "Native UI".
* **host_save=1 guest only** (round 40 review; `orderrules::MirrorGate` / `NoticeGate`, `st_order_rules_tests`): the mirror
  and the order notices act only when her game runs the host's save. A host_save=0 guest plays her OWN real save: the setter
  would write his show / hide into her save, and his orders are not hers, so both stay off whatever `order_track_mirror`
  says (his orders are still logged). One line at start-up: `[orders] guest (host_save=0): her order list follows his show
  / hide: off (host_save=0: she plays her own save); his order changes in her info log: off (host_save=0: ...)`; a
  host_save=1 guest logs `on` / `on` (or `off (order_track_mirror=0)` for the mirror).
* **The G46 timers** (see "Order timers"): her native timer follows his (`timer_sync`) and waits for his end
  (`timer_hold`): log lines plus at most one info-log line; nothing drawn.
* Status / test op: `order_track` (docs/debug-actions.md "Order track").
* Proof: `two-games-host-orders` (docs/hidden-testing.md "Round 40: orders in her native order list"), runs
  `20261204-093939` and `20261204-094441` PASS: the host hid and showed Order 6, her copy followed each within a second, and
  its diamond destination marker left and came back on both screens; her info log reads 'Order undertaken: "Escape the
  Battlefield."' for Order 39 (`02a-guest-undertaken.png`). The marker count the log gives (the user-marker
  pool's type 9) stays 0: that pool does not hold mission destinations; the screenshots are the marker proof. Not covered:
  'Order completed' in a run (unit tests only), the bit across her save and reload, a main order (the cuff cannot hide one).

### Native UI (round 40)

The user's rule (2026-12-04): native game UI wherever possible; the mod draws nothing in the player's face but the
partner's name tag (name only). The mod's notices go through the game's own **info log**, the short text lines at the
left of the screen that the cuff keeps a history of (native/mod/native_ui.{hpp,cpp}, the pure part in native_ui_rules.hpp,
`st_native_ui_rules_tests`). Proven solo, then in two-games runs: the co-op banners now post through it as events ("Notices
as info-log lines" below). Still to come: G12 leave / drop notices, G48 subtitles.

* **API** (any thread): `nativeui::Post(utf8)` queues a line of text through the game's passthrough item `0x3F549218`,
  whose localized text is `{0}`; `nativeui::PostLocalized(hash, arg)` one of the game's own localized items with one
  string argument (`native_ui_rules.hpp kItems`: `0x2E4BD2BB` 'Order undertaken: "{0}."', `0x3D1B214F` 'Order completed:
  "{0}."', `0x67FE6160` "{0} has delivered your cargo.", `0x5975A4C8` "{0} completed.", `0x1482BA31` "Connection with {0}
  has strengthened."). The text is converted to UTF-16 (controls to spaces, spaces collapsed, `{` `}` to `(` `)` so it is
  never a format slot, bad UTF-8 to U+FFFD, at most 120 units with "..." and never a split surrogate pair).
* **Game thread only:** the queue (16 lines, an SRWLOCK) is drained by `nativeui::Tick` from player_sync's tick (after
  `debug::OnTick`), one post a tick at most: the game's WString allocator and the manager's lock are used from the game
  thread only, never from the link thread.
* **Limiter** (`rules::Limiter`): the same line (item + text, FNV-1a key) within 10 s is dropped (`[nativeui] dropped (the
  same line within 10 s): ...`); at most 3 lines in 2 s and 300 ms between two, the rest wait in the queue; a line queued 15 s
  ago is dropped (`dropped (queued N s ago ...)`).
* **The HUD's hold:** the HUD computes a suppression mask each frame (`0x14308EF90`; mask at mgr `+0xFD8`, the first reason
  at `+0xFE0`): bit 1 is the timed hold the Continue's episode title sets (`0x1430917C0`), bit 5 comes from the mission flags
  `0x267` / `0x5087`, bit 6 from area 600, bits 13-15 other states. An item shows under reason n only when its show byte n
  (item `+0x38 + n`, 16 bytes) is set; `{0}` has mask `0x8001`. A line posted under a reason that hides its item still lands in
  the ring but never shows (run 1 below), so `Tick` keeps it in the mod's queue (`[nativeui] held: the HUD's suppression 0x2
  (reason 1) hides item 0x3F549218 (show mask 0x8001): ... waits in the queue`, once a line) until the reason clears or the
  line is 15 s old. Which reasons a cutscene, the private room or Game Over set is **not measured**.
* **The call** (mirrors the game's own caller `0x142DDF06B`): `0x1430929F0(mgr, u32 hash, FmtArg* a0, a1, a2, a3)`, mgr =
  `*(UISystem + 0x48)`, UISystem = the global `0x147C00128`, read directly (its getter `0x1430125A0` raises the game's fatal
  error when null; the global's address is checked as the getter's RIP target at `0x1430125B9`). FmtArg is 0x18 bytes: `+0`
  u64 number, `+8` u8 type (0 none, 2 int, 6 string), `+0x10` WString. a0 = type 6 with a WString built from UTF-16
  (`0x14191CA20`; `0x14191C9E0` is not UTF-8: it widens bytes and treats 0x01 as an escape) and copied in with `0x14191CAF0`;
  a1..a3 = the shared empty string (`0x14191CAA0`); every WString is released after (`0x14191CAD0`). The call looks the hash
  up in the info-log table (mgr `+0x20`: `+0x20` i32 n, `+0x28` item**; item `+0x20` hash, `+0x28` the localized text, `+0x34`
  duration, `+0x38` the 16 show bytes; a missing hash makes the game post "Not found info log table item [{0}]", so the mod
  refuses a hash it does not find), formats the text, takes the manager's lock (`+0xFD0`) and pushes the line into the
  100-entry ring (`0x143084D10` on mgr `+0x28`, 0x28 bytes an entry: `+0` WString, `+8` hash, `+0x18` time, `+0x20` flags 1 in
  use / 2 handed to the HUD / 4 done, `+0x24` show mask; the total count at mgr `+0xFC8`).
* **Safety:** 9 byte checks at Install (the post, the manager getter `0x14307A4F0`, the UISystem getter and its global, the
  ring push, the four WString functions, the game's own `{0}` caller `0x142DDF05A`); before every post the manager, the lock,
  the table (1..8192 items) and the item are read and checked; the call runs under `__try`. A failed check, an unreadable
  manager or a fault turns the notices off for the run with one line (`[nativeui] notices OFF: ...`), never a crash.
* **The manager's lock** (round 40 review; Ghidra: the post takes `mgr + 0xFD0` with TryAcquireSRWLockExclusive, else
  AcquireSRWLockExclusive, before the table lookup / format / push, and releases it only on its normal return): a fault
  caught inside would leave it held and the game's next info-log post (312 callers) would block forever. So the mod posts
  only when the lock word reads 0 (else `[nativeui] busy: the info log manager's lock (mgr + 0xFD0) is held ...: "..." waits
  in the queue`, retried next tick), and after a fault a word still held after ~20 ms is released with
  ReleaseSRWLockExclusive before the notices turn off (`[nativeui] the game's info log call faulted: the manager's lock
  (mgr + 0xFD0) was left held: released ...`). The game thread is the only poster, so a word free before the call and held
  after the fault is the mod's; a reader's short hold is waited out, not released.
* **Switch:** session.ini `native_notices` (default 1; `[config] native_notices=1`); `0` logs `[nativeui] notices off
  (native_notices=0)` and `Post` returns false. Start line: `[nativeui] notices on (native_notices=1): 9 byte checks ok; ...`.
* **Logs:** every post `[nativeui] post: <item> 0x<hash> "<text>": ring count a -> b, newest slot s item 0x<hash> "<the
  ring's text read back>"; the HUD's suppression 0x<mask> (reason r)`.
* **Debug action** `dev_infolog` (docs/debug-actions.md "Dev infolog"): `0` the status, `1 [n]` a test line, `2 <0..4>` a
  localized line, `3 [n]` the same line twice.
* **Proof** (docs/hidden-testing.md "Round 40: the native info log"): `20261204-083614-native-infolog-solo` PASS (final code) and `20261204-083347-native-infolog-solo` PASS (before the hold logic). Not proven: a post during a cutscene,
  the private room or Game Over, the 15 s stale drop, the burst wait, `native_notices=0`, a byte-check failure. The co-op
  events: "Notices as info-log lines" below.

### Notices as info-log lines (round 40)

The co-op banner box at the top centre is gone for players: each banner is now an **event**, one line in the game's info
log when the situation starts (and one when it ends where that helps), through `nativeui::Post` above. The pure part is
native/mod/notice_rules.hpp (`st_notice_rules_tests`, 161 checks).

* **The event rule** (`rules::Channel` / `Step`): a situation is keyed by its stable text (FNV-1a). A new text posts once;
  the same text never again while it lasts, nor within 30 s of its last post (`kRepostMs`; a flapping situation posts once:
  `[notice] <channel>: "<text>" again within 30 s: not posted again`). Its end text (where it has one) posts when the
  channel goes quiet, only if the situation lasted 1 s (`kEndMinMs`); a new situation in its place posts itself instead. The
  texts carry no live counters (no seconds left, no %, no distance): the countdowns stay in the log and the F9 menu.
  native_ui's own limiter (the same line within 10 s, 3 lines in 2 s, the HUD's hold) still applies on top.
* **Channels** (coop_session.cpp `NoticeEvents`, game thread, after BuildView; `NoticeTick` with host_save=0): `session`
  (the host-held save session: guest and host chains), `scene` (the partner's cutscene / section / down / faint and the
  regroup offer, scene_sync's `View::event` / `event_end`) and `story` (host_save=0 "Your story differs ..."). Each logs
  `[notice] <channel> started|ended: "<text>" (queued for the info log)` (or `(log only: the native notices are off)` /
  `(not queued: the queue is full)`), next to native_ui's `[nativeui] post: ...`.
* **The texts.** Guest: "Connection to <host> lost: reconnecting" / "Connection to <host> is back", "<host> is at the title
  screen", "Syncing story with <host>: their save loads when you are clear" / "... loads in 10 s", "Waiting for <host> to
  save: you follow their story then", "<host> retried from a checkpoint: you rejoin them", "<host> loaded another save: you
  follow them", the lock's "Deliveries count on <host>'s game; relay comes later" (and its start / terminal texts), the
  order hold "<host> leads this order ..." (now also wired: ordertimers' timer note), and the late-join offer below. Host:
  "<partner> is joining: sending your save", "Your partner joins at your first save", "Saving so <partner> follows your
  story", "<partner> follows your story at your next save", "<partner> is in your world", "<partner> connected: they join when
  you start the game", "Your save could not be sent to <partner>: <why>". Scene: "<name> is in a cutscene" (held: "...: you
  wait until it ends (at most N s)" with the fixed cap, kept: "...: you keep playing"; held cutscenes end with "<name>'s
  cutscene is over: you go on"), the sections ("<host> is in a flashback (WW1)"; the return countdown as "<host> is back in
  the open world: you go on shortly"), "<host> is in Knot Space", "<host>'s game is over", her faint / down texts, and the
  regroup offer without its "(N s)". Failures keep one line: "Game versions differ: A vs B. Update both games." and "Co-op
  save session stopped: <reason>" / "Co-op save session off: ...".
* **Log only** (still in the F9 menu header as `Notice: <banner>` and in the log; nothing reaches the info log; pure
  diagnostics a player cannot act on): host_save=0's "Co-op features OFF ..." (round 40: no banner and no seconds; the log
  line `[coop] notice shown: co-op features OFF: ...` and the F9 menu's `OFF: ...` status only), the boss watch's "enemy
  sync off" (boss_watch.cpp), the ride's health guard / landing shield / Use Vehicle "off" notices (ride_together.cpp), the
  shared vehicles' "follower off" / "smooth follower off" (vehicle_drive.cpp), the partner tackle's "off" notice
  (partner_tackle.cpp).
* **Info-log lines outside the session chain** (round 40 review; once per situation): the save guard off on a running
  session (save_guard.cpp, once a session): "Co-op: a save while you ride as a passenger may record Sam at the seat" (or
  "Co-op: riding as a passenger is off on this game"), with `[save] notice: Save guard off: <why>. ...`; the textures not
  extracted (texture_share.cpp, once a session): "Co-op: Fragile's colours arrive slowly until your textures are extracted
  (...)" / "...: quit and press Extract textures in the launcher"; the texture budget (once per 10 min window, each side):
  "Co-op: your newest Fragile texture edits reach your partner in a few minutes" / "Co-op: your partner's newest Fragile
  texture edits arrive in a few minutes".
* **Offers.** The regroup offer (G35) and the **late-join offer** each are one line naming the hold key. The late-join
  offer ("You joined while <host> was playing: hold F or the pad's X to teleport to them") now takes F or the pad's X held
  0.8 s (`scenerules::kRegroupHoldMs`, the regroup offer's keys; the pad not on the Local-test host's window) while she is in
  the world, no load runs, no cutscene and no scene hold: `[coop] guest: Teleport to host accepted (<key> held S s; debug
  action #n: Teleport to partner)`. The F9 menu's Teleport to host stays.
* **Elsewhere.** The ride prompt: one line "Hold X / F to ride with <name>" when the ride becomes possible (no %), for a
  new vehicle / partner at once, else once per approach (the prompt closed > 30 s and not within 60 s of the last post:
  `notice::rules::PromptPost`, `[ride] prompt line posted: "..."`); the ride /
  vehicle / tackle results ("Off the ...", "Too fast to get off", "No answer from the driver", "Summoning ...") post once each
  (their `Say`). 'Keep playing' stays an F9 button. The boss health posts only at thresholds: "<host>'s <boss>: 75% / 50% /
  25% health left" and "...: defeated" (`rules::HealthSteps`: the first reading is a baseline, a rise posts nothing;
  `[boss] health step N%: "..."`; the puppet Higgs's life line the same with `boss_puppet_life_line=1`). BT events
  ("A BT senses your partner", "Your partner was caught by a BT", ...) post as lines, at most one per 8 s
  (`[bt] toast: "..." (to the info log)`); the BT catcher's toast once, without its health.
* **Switches** (session.ini): `overlay_banners` (default 0; 1 draws the old banner box too, developers only; `[config]
  native_notices=1 overlay_banners=0 startup_hint=0`), `startup_hint` (default 0; the Local test's windows keep it),
  `bt_markers` (now default 0: the BT world marks off, the BT lines say it). The name tag (name only) is unchanged.
* **The one custom screen left: the guest's full-screen waiting panel**, the documented emergency fallback only. It shows
  only when the game's own title cannot carry the session (the native title's byte checks fail, `coop_test_title_off=1`, or
  the title label cannot be used at run time: then without an input block); with the native title it never shows. See
  "The guest's waiting screen, fallback only" in section 5. Every other notice is an info-log line, the F9 menu or the log.
* **Proof** (docs/hidden-testing.md "Round 40: co-op notices as info-log lines"): `20261204-090934-two-games-guest-lock` PASS
  and `20261204-091121-two-games-host-down-banner` PASS; the screenshots show the line at the left and no box. Built, not run:
  the late-join hold, the ride prompt, the boss steps, the BT lines, the cutscene start / end lines, most host-side texts.

### Order cargo is the host's (round 40, M6 G50)

The guest (host_save=1) plays a copy of the host's world. Every load of his save (her late join, a story follow, a rejoin, a
repatriation) puts a copy of everything his Sam carried at save time on her Sam, his order cargo too (probe R2). The cargo
model the user chose: she keeps her own pack (equipment, materials, her non-order cargo); **order cargo is the host's** (drawn
on his partner body on her screen), so her copy of it goes.

* **When:** once per load of the host's save (`coop::LocalWorldSerial` changes), 4 s after her world is ready
  (`coop::WorldReady`; a load in between restarts the wait). `cargostrip::Tick` in player_sync's tick (game thread).
* **What:** the baggage manager's array (`[0x147BF4968] +0x20 + i * 0x240`: `+0x21` the state, `+0x28` the
  DSGameBaggageListItem, `+0x80 == 1` held by Sam, `+0xB0` the order). Each held piece is classified by
  `cargorules::Classify` (cargo_rules.hpp, `st_cargo_rules_tests`): list item attribute (`+0x3A`) not 0 = personal, kept; a
  gear case (`+0x3B` 2 weapon, 4 equipment, 10 cart, 12 ladder) = kept; no order link = kept; attribute 0 with an order link
  = **order cargo**. A piece whose list item is not read is kept (never strip what is not understood).
* **The strip:** the game's own script export `DeleteBaggage(u32 id)` (thunk `0x142CD1460` -> `0x142CD6D40`, registered in
  `0x142C06C30` as `DSBaggage2Manager_sExportedDeleteBaggage`). It pushes a type 2 request (`+4 -1` by id, `+8` the slot
  index) onto the manager's request array (`+0x46D9F0`, dev_give's push `0x142C2A9C0`, no lock: game thread only). The
  manager's update `0x142C95530` finds the piece by the id's low 13 bits (`0x142C95B2B`), takes it only when `+0x21` is 1, 2
  or 8 (`0x142C95B66`; `cargorules::DeleteTakesState`), and in the type 2 branch (`0x142C961C2`) takes a held piece off its
  holder (`0x142C50150`) and queues its entity for deletion (`0x142CA00D0`). Called under `__try`.
* **strip_order_cargo** (session.ini, the guest's; the launcher's Debug option "Remove your copy of the host's order cargo",
  on by default, written for every host_save guest): `1` strip (default), `2` lock (left on her Sam; the guest lock G41
  refuses its delivery), `0` off (the duplicate is only logged: the control run). The host and a host_save=0 guest never strip.
* **The checks:** 2.5 s after the strip a census proves the order pieces gone and every other piece kept (one retry with
  DeleteBaggage when a piece is still there). 3 s and 15 s after it, her copy of each affected order is read
  (`story::MissionInfoOf`): a strip that takes it out of progress (state 4 / 0x800 -> anything else,
  `cargorules::StripBroke`) is logged `BROKE`, and that order's cargo is **locked, not stripped**, for the rest of the session
  (`cargorules::Decide`). Point 11's run: Order 2 stays at state 4 (the strip does not break her copy of the order).
* **The player sees:** one line in her game's own info log for a pass that stripped or locked anything: "`<host>` carries
  the order cargo" (locked: "...; your copy is locked"), through coop_session's notice chain (8 s; `[notice] session started`
  and `[nativeui] post`). Nothing is drawn (native UI only).
* **Byte checks** (`cargo_strip.cpp`; a mismatch is `[cargo] byte check FAILED: ...`): the baggage array 5 (order_relay's
  sites and the manager global); DeleteBaggage and its consumer 10 (the thunk and its target, the body's request, the push site
  with the manager global and the push target, the consumer's lookup, state test and type 2 branch with its delete target).
  The delete path failing = order cargo is locked instead of stripped; the array failing = no pass (logged).
* **Logs:** `[cargo] guest: load #N (her world ready): her Sam carries n piece(s), k of them order cargo; strip_order_cargo=1
  (strip)`, one line per piece (`#idx: 0x<NameCode> attr a case c vol v order id state s: <verdict> -> stripped|locked|kept|LEFT
  (the duplicate)`), `after the strip ...: the order cargo gone k/k, everything else kept m/m (ok)`, `her order id 20 after the
  strip (+3 s): state 4 -> 4 (still running)`, `[coop] guest: order cargo note "..." (her info log)`.
* **Debug action** "Order cargo" (`order_cargo`; docs/debug-actions.md): `0` status and a census, `1` the pass now.
* **Proof** (docs/hidden-testing.md "Round 40 G50"): `20261204-131359-two-games-order-cargo` PASS (point 11: Order 2's morphine
  `0x2A49BC9E`, order 20, stripped; the Porter Boots kept; Order 2 still in progress; her cargo menu shows nothing on her back)
  and the control `20261204-131920-two-games-order-cargo-off` PASS (the morphine left on her Sam).
* **Not proven:** the body bag (Order 3, id 30) and bombs (no post-pickup seed exists:
  `two-games-order-cargo-bodybag` is written for later); a story-follow or repatriation load in a hidden run (the pass runs on
  every serial change; the run proves the late-join load); a real two-PC session.

### Her own kit across loads (round 42, M8 G62)

Every load of the host's save (a story follow, her late join, a rejoin, her Game Over's reload, a repatriation) gives her Sam
a copy of what his Sam carried at save time, so her own gear (what she was given, picked up, threw or built with) reverted to
his. The user's cargo model: she keeps her own pack, only order cargo is the host's. Now her **kit** is put back after each
load (guest_kit.cpp; pure part kit_rules.hpp, `st_kit_rules_tests`).

* **Her kit:** the pieces on her Sam (`+0x80 == 1`) whose NameCode is on dev give's allow list (give_rules.hpp: weapons,
  throwables, tools, equipment, boots, supplies, the late unlocks) and that are not the host's (`cargorules::HostOwned`: order
  cargo, body bags, bombs). Never story cargo, never materials or her other cargo (counted as "other pieces", logged).
* **The snapshot:** every 2 s once her world's own restore settled (logged when it changed: `her kit changed (load #N)`), and
  right before coop_session's in-world load call of a host save (`guestkit::BeforeLoad`: `snapshot before the load
  (story_follow)`). A read that finds no kit piece while the snapshot has some is not taken (`kitrules::SnapshotPlausible`; r25: unless she put
  them down herself, "Her kit after a lost load, and an emptied Sam (r25)").
  Her first world in a game has no snapshot: it becomes the snapshot (`no snapshot yet`).
* **The pass:** once per load (`coop::LocalWorldSerial`), 5 s after her world is ready and once G50's strip settled
  (`cargostrip::PassSettled`, at most 20 s): `kitrules::Compute(snapshot, her Sam now)`. Each missing piece is added through
  the game's own `CreateAndAddBaggageToPlayer(code, slot 1 = on Sam)` (dev give's script export, thunk `0x142CD1440` ->
  `0x142CD6A60`; at most 24 a load, 4 a tick, each code's list item looked up first through `GetBaggageListItemByName`
  `0x1433C8CE0` and its RTTI checked). Each surplus **consumable** (a grenade or throwable, a ladder, an anchor, a PCC, a repair
  spray, a blood bag, a spare magazine: `kitrules::Consumable`) is removed through G50's verified `DeleteBaggage`
  (`cargostrip::KitDelete`: the slot re-read, held by Sam, the same code, a state the consumer takes), newest first. A surplus
  weapon, equipment piece or pair of boots stays (logged `= <name> xN kept`). 3 s later (and once more at +5 s) a census
  proves her kit back: `after the restore (load #N, +3.0 s): ...; 0 surplus kept (ok)`, else `NOT restored`.
* **guest_kit** (session.ini, the guest's; the launcher's Debug option "Keep your own gear when the host's save loads", on by
  default, written for every host_save guest): `1` restore (default), `2` logged only (the control), `0` off. Only on the
  host_save=1 guest whose saves are redirected (`kitrules::Gate`): never on the host, never on a real save.
* **Byte checks** (guest_kit.cpp; `[kit] byte checks: CreateAndAddBaggageToPlayer and the baggage list lookup 12/12 (ok)`):
  the thunk and its body, the push site and its target, the manager global's load, the lookup's global and jump (7 sites, 5 RIP
  targets). A mismatch turns the adds off (`[kit] byte check FAILED: ...`); the removes need cargo_strip's DeleteBaggage checks.
  Every game call is on the game thread under `__try` (a fault turns the adds off for the run).
* **The player sees:** nothing new; her cargo menu shows her gear again. No UI (`[kit] ...` log lines only).
* **Debug action** "Guest kit" (`guest_kit`; docs/debug-actions.md): `0` status and a census, `1` snapshot now, `2` the pass now.
* **Proof** (docs/hidden-testing.md "Round 42 G62"): `20261204-184827-two-games-guest-kit` PASS (story-pack point 11): she was
  given a sticky gun and 2 hematic grenades, the host 2 blood bags; after his story save's follow load (load #2) G50 stripped his
  morphine, then her pass added the 3 pieces through CreateAndAddBaggageToPlayer and deleted the 2 surplus blood bags through
  DeleteBaggage; at +3.0 s her kit was back (Porter Boots, Sticky Gun x1, Hematic Grenade (Lv. 1) x2, 0 surplus) and 0 order
  cargo on her Sam; the host kept his morphine. Host saves unchanged, 0 game-server writes.
* **Not kept:** ammo counts, PCC charges and boots / gear wear (a piece comes back new); materials, chiral crystals and her other
  (non-allow-listed) cargo; her kit across sessions (no kit file: the coop-guest folder is fresh each session). Not run in a
  hidden run: a late join or rejoin load, her Game Over's reload, the guest_kit=2 control, a real two-PC session.

### The baggage-edit gate (r19)

Round 19, builder B1; session.ini `bag_edit_gate` (default 1; both roles; the launcher writes none); cargo_strip.cpp /
cargo_rules.hpp (`BagEditBlock`, `DeferQueue`, unit-tested in tests/cargo_rules_tests.cpp), guest_kit.cpp.

* **What happened (v1.0.14):** the tester's guest crashed at ds.exe+0x319A0C0 (read 0x3E on the game thread, 'Main'). The host
  walked into the Distribution Center West terminal; his game wrote its terminal-entry autosave ("Order in progress No. 4")
  before his delivery and it was offered for story follow. A DS save made in a terminal loads back into that terminal: her game
  resumed inside it, her Sam (the host's Sam from the save) carrying her copy of the Order 4 piece, and the hand-over screen came
  up (`TerminalOperation|HandcuffDevice|Cutscene`). 0.9 s later the after-load strip ("Order cargo is the host's") deleted that
  piece. The hand-over menu (DeviceHandOverMenu: refresh 0x143199480 -> 0x1431B7750 -> the row binder 0x1431B7B00) keeps raw
  pointers into the baggage manager's slot array; on its next refresh it read the cleared slot's list item (`[slot+0x28]` = 0)
  and that item's `+0x3E` (its volume byte, mapped to an icon by 0x14319A0C0). No mod detour is on that path; the strip was
  the deleter (docs/hidden-testing.md "r19: B1"; the r19 crash notes).
* **Now:** no mod DeleteBaggage while a screen that lists cargo slots is up in this game: DSGameState TerminalOperation 0,
  TerminalOperationSimple 1, PauseMenu 2, BaggageSelect 4, HandcuffDevice 5 (the map / cuff device and the terminal's device
  menus), RelocateBaggage 21 (`cargorules::kBagMenuGs`), nor for 1.5 s after those bits clear (`kBagClearMs`: the screen may
  outlive its bit by its close animation; a guess, not measured). An unreadable game state blocks too (never delete blind):
  a caller's delete is then refused (`[cargo] DeleteBaggage of #N (...) refused: the game state is unreadable (never edited
  blind)`; its why `the game state is unreadable (no baggage edit blind)`, the caller keeps its not-removed path), never queued
  (review fix: a queued one was reported made and could be dropped unmade).
  * **The after-load work** (the strip pass, its 2.5 s retry, order_cargo_once, the kit pass) also waits for a cutscene, a load
    or Game Over (`kBagPassGs`, the same 17 bits as the D2 order mirror's `kMirrorDeleteGsBlock`; a static_assert keeps them
    equal). The playable private room (Cutscene with a room bit 3 / 30 / 39) is not a cutscene for it (as
    roomoutfit::CutsceneState); the room's own cargo screens still block. The pass keeps its load pending while blocked (no cap,
    no drop: while she is in the terminal her copy cannot be delivered, the guest lock refuses its success) and runs 4 s after the
    screen closed (and the 1.5 s settle): `[cargo] guest: load #N: the pass waits: <why> (gs 0x..)` once per load and reason
    (only once it would have run), then `[cargo] guest: load #N: the pass runs: the screen closed X s ago` before the pass's usual
    lines. `PassSettled` stays false meanwhile, so order_cargo_once and the kit pass wait too; the kit pass logs `[kit] guest: load
    #N: the kit pass waits: <why>` and the blocked time does not count toward its 20 s fallback.
  * **The callers' deletes** (KitDelete / ProxyDelete / CarrierDelete: delivery answers, hand-over ends, world cargo, vehicle
    cargo, the host's spends, the pack clean) under a cargo screen (the menu bits only: a cutscene alone does not defer them)
    check the piece as always, queue it (32 entries, one per baggage index; full: refused as before) and return "removed" with
    the pointer `cargostrip::kDeferred`; their line gets ` (deferred: a cargo screen is up)` (or `: deferred: a cargo screen is
    up` where the line already prints the why), every other line stays as it was. `[cargo] DeleteBaggage of #N (NameCode ...,
    kit|proxy|carrier) deferred: ...`; the drain (Tick, both roles) re-checks each slot with its caller's own checks (KitDelete's
    "held by Sam", CarrierDelete's carrier compared as a value, ProxyDelete's NameCode; a slot that became a granted proxy since
    is refused) right before the call: `[cargo] deferred DeleteBaggage of #N (...) made: the screen closed (X s later)`, or
    `dropped: a load replaced the world | <the check's why>`. Review fixes (r19): the drain waits, besides the menu bits and
    their settle, while a load, an area change, Game Over, a faint, a movie, an in-game cutscene, a radio call or the system
    pause is up (`cargorules::BagDrainBlock`, `kBagDrainGs`: the after-load set minus Cutscene 6, which the callers' own deletes
    always ran in): a terminal that closes straight into an area change or a load no longer gets the delete mid-transition. An
    entry is never aged out while blocked (the caller already reported the piece removed: a dropped entry left it duplicated);
    past 120 s one line `[cargo] deferred DeleteBaggage of #N (...) still waits after S s: <why> (kept until it clears or a load
    replaces the world)`; only a new world (another serial) drops it. World cargo's 5 s ignore of her copy it just deleted
    (the host's HIS FIRST answer) is extended while that delete waits (`cargostrip::DeletePending`), so her census never tracks
    the still-present copy as hers meanwhile. A call queued inside the online
    gate's ScopeMirroring is made inside one. While a piece waits, delivery's evaluation detour deselects it (she cannot hand
    over a piece the mod is removing) and the host's spend check (res_ledger) postpones its "k of n gone" line.
  * **Every other mod delete** (the debug action's pass, `dev_cargo 9`) is refused under a screen by CallDelete's last line:
    `[cargo] DeleteBaggage of #N refused: <why> (a cargo screen may list it)` (once per 10 s). A refusal is never a fault (no
    FAULTED line, no fault count, no "broken" order); the pass that met one re-arms itself through the gate.
  * On the HOST a deferred delete leaves the piece usable in his open terminal until it closes (for example a piece the guest
    took): accepted (a crash is worse), logged by the drain / drop lines.
* **Debug action:** "Order cargo" `0` adds `[cargo] gate (bag_edit_gate=1): now clear|<why>; n wait(s) of the pass, n delete(s)
  refused, n deferred (k waiting), n made after the screen closed, n dropped`; `2 [mode]` sets the strip mode for this session
  and re-arms this world's pass through the gate (docs/debug-actions.md).
* **Proof:** `20261220-113451-two-games-cargo-strip-terminal` PASS (her story-follow load's pass and kit pass waited 33 s under
  her open map, the pass ran 5.5 s after it closed and stripped 6/6, no crash), and again on the review-fixed DLL (see
  docs/hidden-testing.md "r19: fixes"). Not run: the real hand-over screen (the crash shape is the tester's log and RE), the
  deferred deletes, the drain's transition wait and the unreadable-state refusal (unit-tested, code-read). The drain re-checks a
  slot by index and NameCode only: a same-NameCode piece that reused a freed slot during the screen would pass (docs/open-work.md).
  `bag_edit_gate=0` is v1.0.14.
* **Older partners:** local to the game that deletes; nothing on the wire. A v1.0.14 guest keeps the crash (both should update).

### Order cargo exists once (GitHub issue #37)

The report: an order the host accepted gave its cargo to both players. Two paths gave her a second copy: her own terminal
could start his sub / standard order again (the guest lock refused only main orders' starts), and a copy of his carried order
cargo could stay on her Sam between loads (G50 strips only at a load; the D2 mirror deletes the copy only for Order 3).
`order_cargo_once` (session.ini, the guest's; default 1; the launcher writes none) closes both:

* **Her start of his order is refused** (story_lock.cpp `RefuseHostOrder`, in the lock's start detour on `0x1433B80A0`, after
  the D2 mirror's own pass and before the lock's bits): any order the host has in progress (his ORD1: main, sub or standard;
  `OnceTick` refreshes the list every 250 ms from `orders::HostOrders`) is refused in her game. The native lock note: `<host> has
  that order: its cargo is <host>'s`. Log: `[story] order cargo once: the game's start of <kind> Order N (id I) refused: the host
  has it in progress: its cargo is his (order_cargo_once=1; he can hand it over)`; the list: `[story] order cargo once: the host's
  orders in progress: K: Order X (main|sub/standard, id ...)...`.
* **A second copy on her Sam is deleted** (cargo_strip.cpp `OnceTick`, 1 Hz, after G50's pass has settled): a piece of an order
  the host has in progress (`cargorules::OnceDecide`: order verdict, not her proxy (G69 hand-over: a piece he handed her stays),
  not of an order a delete broke, the delete path byte-checked, state 1/2) is deleted after 5 s (`kOnceGraceMs`, room for a
  grant) with the game's own DeleteBaggage; 3 s later her order's state is read (a delete that takes her copy of the order out
  of progress locks it for the session, as G50's strip). The native notice is G50's `<host> carries the order cargo`. Logs:
  `[cargo] guest: order cargo once: on her Sam: ... deleted in 5 s unless it becomes her proxy`, `... her second copy: ... ->
  stripped (the host has its order in progress: its cargo exists once, his)`, `... her order id N after the delete (+3 s): state
  a -> b`.
* **She accepted it first** (round 12 review fix): an order whose cargo was on her Sam for 10 s (`kOnceFirstMs`) while the host's
  fresh ORD1 did not have that order is hers first (`cargorules::OnceHersFirst`): when he accepts the same order later its cargo
  stays on her Sam (`OnceDecide` keep: `she accepted this order before the host did: her cargo stays hers`), because deleting it
  could break her copy of the order. Both worlds then carry that order's cargo (each player's own accept). Cleared at each load
  of hers. Log: `[cargo] guest: order cargo once: her order id N: its cargo on her Sam for 10 s while the host's orders did not
  have it: she accepted it first ...`. Not run (unit-tested only).
* **Proof:** `20261211-195859-two-games-order-once` PASS (point 11; G50 off in that run so the duplicate survives the load: her
  copy of his morphine `0x2A49BC9E` deleted at +5 s, her Order 2 still running (state 4 -> 4), counts host 1 / guest 0; his
  Order 3 start: her `story_order 1 3` refused by the hook). Saves unchanged, 0 game-server writes. Again after the round 12
  review fixes: `20261211-215420-two-games-order-once` PASS (no false `accepted it first`).
* **Not proven:** her real terminal's accept (the run uses the game's own start call, the function her terminal calls); a sub or
  standard order (only main Order 3 was refused in a run; the check is the same id list); the cargo of an order the mirror keeps
  "DUPLICATE" (the guard would delete it from her Sam; not run); a real two-PC session.

### Her own pack across loads (GitHub issue #37)

The report: after a black screen and a rollback her cargo was exactly Sam's. Every load of the host's save (a story follow, a
down-rejoin, a late join) gives her Sam a copy of HIS pack; G62 brought back only her allow-listed kit. `follow_keep_pack`
(session.ini, the guest's; default 1; needs guest_kit; the launcher writes none) snapshots her pack with her kit (every 2 s and
right before the load) and puts it back in the same after-load pass:

* **Her pack** (`kitrules::InPack`): the pieces on her Sam that are not her kit (not on dev give's allow list), not the host's
  (order cargo, body bags, bombs: G50 and the order guard), not personal gear, not in a gear case, not her proxy of his piece.
* **After the load** (`kitrules::ComputePack`): the missing pieces are added (CreateAndAddBaggageToPlayer, as her kit) and every
  surplus pack piece (his cargo and materials she never carried) is deleted (DeleteBaggage, the newest of each NameCode). The
  check 3 s later: `[kit] guest: after the restore (load #N, +3.0 s): her pack k piece(s): 0x... xn, ...; hers again (ok)` or
  `NOT restored` with what is missing and what of his is left.
* **Logs:** `[kit] guest: her pack snapshot before the load (<reason>) (load #N): k piece(s): ...`, `[kit] guest: load #N: her
  pack (follow_keep_pack=1): her snapshot has k piece(s), her Sam m now: a to add (...), r of the host's to remove (...)`,
  `[kit] guest:   #idx 0x... (the host's pack piece): DeleteBaggage requested`; the census (`guest_kit 0`) adds `her pack ...`.
* **Proof:** `20261211-195859-two-games-order-once` PASS: her Normal M case and a metals piece, his Normal L case and a ceramics
  piece; after his story save and her follow load she had his two; the pass added hers and deleted his; +3 s: hers again (ok).
  `20261211-200527-two-games-guest-kit` PASS with the new default (her kit unchanged; pack 0 pieces, ok).
* **Given away** (round 12 review fix): a pack piece her game deleted on the host's TAKE (#36: he picked up the real piece for
  her drop) comes out of a pack snapshot that still counts it (`guestkit::GivenAway`), so the next load never gives it back.
* **Not kept:** a material piece's amount, a piece's wear and contents (a piece comes back new); her pack across sessions.
  **Known gap:** a pack piece she picked up from the ground in her copy of his save comes back after a load even though her new
  world (his save) has that piece lying where it lay too (two of it in her sandbox); since the review fixes such a piece is
  never made in his world when she drops it (`not gear`).
  Not run: a down-rejoin or late-join load (the pass is the same after every load of his save), a real two-PC session.

### Her own cosmetics across loads (GitHub issue #29)

The user's report (#29, "Loading into other player's game forcing cosmetics"): whenever the guest was pulled into the host's save
or teleported, the cap and glasses she had on Fragile were removed and replaced with the host's; the outfit colour stayed. Why:
her look is part of her Sam's inventory, and the inventory restore (`0x1427E70C0`) copies it from the game state (`+0x5608..
+0x560D` and the accessory list) at every load, so each load of the host's save gave her Sam the HOST's look (the colour stayed
because Fragile's suit colour pick, suit_colour.cpp, already re-applied it). Now her look is kept like her kit
(guest_cosmetics.cpp; pure part cosmetics_rules.hpp, `st_cosmetics_rules_tests`).

* **Her look:** the inventory's outfit bytes `+0x4BDC..+0x4BE1` (glasses A lens, B lens, A frame, B frame, cap colour, suit
  colour) and the worn flag of each head cosmetic in the inventory's accessory list (64 entries of `0x40` at `+0x37F9`: the
  EDSSuitPartsId type at `+0`, worn at `+0x1D`): GlassesA `0x0D`, GlassesB `0x0E`, Cap `0x0F`, SantaCap `0x24`, the headcrab
  `0x31`, the hair ornament `0x32`, the cyphead `0x35`. Never equipment (skeletons, shields, the Odradek, the otter hood, the
  harmonica, the power glove: they change play) and never the unnamed `0x33` / `0x34`.
* **Any character:** the role decides (`cosmetics::Gate`: the host_save=1 guest on redirected saves), not the body key: Sam,
  Fragile (`fragile` id 3, `fragile_suit`) and every other body. The suit colour byte is left to Fragile's suit colour pick when
  that rule is on (a Fragile guest with `fragile_suit_colour` or `fragile_textures`: `suitcol::GuestPickOn`), so the two never
  fight; for every other guest (Sam included) the byte is part of her look and comes back too.
* **The snapshot:** every 2 s while her world is steady (its restore is over), 0.5 s after the wardrobe closes (`wardrobe::Read`
  open 1 -> 0; nothing is written or taken while it is open), and right before coop_session's in-world load call
  (`guestcos::BeforeLoad`: `snapshot (before the load (story_follow))`). It is kept in her own folder (`guest_cosmetics.txt`,
  one line `cosmetics v1 ...`; a hidden run's output folder), so it outlives the session. Her first steady world without one
  makes it (`no look of hers yet: this world's is taken as hers`). An accessory with no entry in this world keeps her state.
* **The restore:** a new world key (`coop::LocalWorldSerial` or a new local player: a load, a cut / story follow, her Game Over's
  reload, a respawn in the private room or a flashback): 3 s after it is ready, `cosmetics::MakePlan(her look, this world's)`
  is written into her Sam's inventory, one byte each through `WriteProcessMemory` (the suit colour alignment's writer; each
  accessory entry's type re-read right before; every take-off before every put-on), at most 5 writes of a field in 10 s
  (`suitcol::RewriteCap`). 1.5 s later it is read again: `her look is back: ... (ok)`, else written again (3 rounds at most);
  fields still differing are held (`her look is NOT restored ... (held: her snapshot keeps them)`: the snapshot keeps her
  value until she changes that field herself). The game's inventory update re-dresses her Sam from it, so her self view, the
  head items the partner draws and the STJ1 outfit she sends (cap colour, glasses colours) all follow.
* **A teleport** (Teleport to partner, the cut pull) moves her Sam without a load: her look is untouched; a teleport that comes
  with a load is covered by that load's restore.
* **guest_cosmetics** (session.ini, the guest's; not written by the launcher, the default applies): `1` restore (default since
  runs `20261209-154121-two-games-guest-cosmetics` and `20261209-154246-two-games-guest-cosmetics-body`), `2` logged only (the control), `0` off. Never on the host (`[cosmetics] host: her cosmetics are not kept across
  loads`), never a real save, nothing sent to the game server; no UI (`[cosmetics] ...` log lines only).
* **Byte checks** (`[cosmetics] byte checks: the accessory list and the outfit bytes 6/6 (ok)`): the inventory update's first
  worn flag `lea rdi,[rsi+0x3816]` (`0x1427F0FD9`), its GlassesA and Cap tests `cmp byte [rax-0x1D],type` (`0x1427F0FE6`,
  `0x1427F14B6`), its 64-entry loop (`0x1427F1001`), the cap colour read `+0x4BE0` (`0x1427F18EB`), and partner_outfit.cpp's
  outfit sites (the restore's `+0x4BDC` store, the player's inventory component: vtable, owner, RTTI). A mismatch turns the
  feature off.
* **Debug action** "Guest cosmetics" (`guest_cosmetics`; docs/debug-actions.md): `0` status with her look read from her Sam's
  inventory now and her snapshot (`now matches her snapshot`), `1` snapshot now, `2` the restore now.
* **Proof** (docs/hidden-testing.md "GitHub issue #29"): `20261209-154121-two-games-guest-cosmetics` PASS (a Fragile porter-suit guest, the
  launcher's Local test files: her glasses A lens 5, cap colour 9 and glasses A on are back 3 s into the story follow's world,
  `3 of 3 written`, `her look is back ... (ok)` 1.5 s later, the memory read matches, the host's copy of her STJ1 outfit goes
  from his look to `cap 9 glasses A lens 5`, and her look stays through Teleport to partner); `20261209-154246-two-games-guest-cosmetics-body`
  PASS (a Fragile id 3 guest: the same with her suit colour 7, `4 of 4 written`, the host's copy `suit colour 7`). Saves
  unchanged, 0 game-server writes. The suit colour pick of the porter-suit Fragile (suit_colour.cpp) stayed on the host's copy
  across the follow in the first run (`suit colour 5` before and after).
* **Not covered:** an accessory the host's save has no entry of (logged `not in this world's accessory list`); the unnamed types
  `0x33` / `0x34`; her look in the host's world (he sees it on her partner body only). Not run in a hidden run: the private
  room respawn, her Game Over's reload, a late join with a remembered file, the guest_cosmetics=2 control, a Sam guest (the
  same rule as the Fragile id 3 run: the role decides, not the body), the Bridges cap's put-on (the story pack's point 11 has
  no cap entry; unit-tested), a real two-PC session.

### The host pays for what she spends (round 42, M8 G63)

The guest plays a copy of the host's world, so every load of his save gave her back what she had paid at a structure's
terminal: his chiral crystals and the material pieces his Sam carried. Unlimited materials. The user's decision
(2026-12-04): **the host pays**. Each payment she makes is debited once from his stock in his game, never below zero; no
free refill, no guest wallet (res_ledger.cpp; pure part ledger_rules.hpp, `st_ledger_rules_tests`).

* **What counts as her payment:** the terminal's contribution commit (`0x142CF98E0`, Upgrade Structure / a road) and the
  repair commit (`0x142D32AA0`), read in world_share's AddOwn / AddRepair detours right after the game's own call, only from
  those commits' call sites (the return addresses `0x142CF996D` / `0x142D32B97`; a story script's SetConstructionLevel and the
  dev tool's MATS are not her inventory). The amounts are the commit's int32[6] (crystals, resins, metals, ceramics,
  chemicals, special alloys); the material pieces it consumes are the request's list (`+0x70` / `+0x78`, repair `+0x48` /
  `+0x50`: pointers to the baggage manager's slots), read before the game takes them off her Sam: each piece's baggage index,
  NameCode (list item `+0x34`), material (item `+0x40`, a `DSGameRawMaterialtListItem`, its `+0x48` index) and amount (slot
  `+0x100`, f32), checked against the amounts (`PiecesMatchAmounts`). A PCC she builds with counts only with `guest_kit=0`
  (her held PCCs before / 1.5 s after her own new build): with `guest_kit=1` her PCCs are her own kit (G62) and never
  refill, so the host does not pay for them (`a PCC build: her PCCs are her own kit ... the host does not pay`).
* **The spend record:** LDG1 on channel 6 (`ledger_rules.hpp`): an id (her game's nonce + a sequence number), the kind, the
  amounts and up to 8 pieces; 44-172 bytes. Sent only to a host whose SCN1 HELLO says `kCapLedger` (`0x4000`), resent every
  3 s and on each new link session until he answers (`kResendMs`; 32 open at most). Her log: `[kit] guest: spend #1, a
  contribution: chiral crystals 32 (her chiral crystals now N), 0 piece(s) -> the host pays` (the count is read in her next
  tick, before the menu's own crystal deduction lands).
* **The host pays** (game thread, his world ready, never during a save): each id **once** (`ledgerrules::Applied`, 256 ids
  with their answers for the game's life). Chiral crystals through the game's own `AddChiralCrystalCount(-n)` (the script
  export `0x1426E6530`; `CrystalDebit`: what he has, the rest the shortfall), his count read before and after. Material /
  PCC pieces through G50's verified `DeleteBaggage` (`cargostrip::KitDelete`) of the pieces HIS Sam carries
  (`MatchPieces`: the same baggage index, NameCode and amount first - her world loaded his save, usually the very piece -,
  then the same NameCode and amount, then smaller pieces of that NameCode; a larger piece is never taken: no over-debit, the
  rest is short), checked 2 s later. Log: `[kit] host paid for <name>: spend #1 (a contribution): she spent chiral crystals
  32; he paid chiral crystals 32 (his chiral crystals 18753 -> 18721; 0 piece(s) deleted ...); short nothing; session total
  1 spend(s): paid chiral crystals 32, short nothing`. He answers (LDG1 ack: applied / seen / off / refused, paid, short, his
  crystals after); a resend gets the same answer and **no second debit** (`spend #1 from <name> seen before (a resend): not
  debited again`).
* **The host's save:** his next save carries the debit, so after her next load her stock equals his: `[kit] guest: after
  load #2 her chiral crystals 18721, the host's after spend #1 18721: equal (her stock follows his)`. This is M8's one
  sanctioned change to the host's real save: only through the game's own consume paths, once per spend id, never below
  zero, logged on both games. A dev / test spend (flag `dev`, `resource_ledger 2`) is applied only while his saves are
  sandboxed (else `refused`).
* **resource_ledger** (session.ini, both games; the launcher's Debug option "The host pays for what the guest spends", on by
  default, written for every host_save host and guest): `1` the host pays (default), `0` off (her spends refill at her next
  load, as before). Only with host_save=1 (`ledgerrules::Gate`), the guest's spends only while her saves are redirected. An
  old host (his HELLO without `kCapLedger`): `[kit] guest: the host's game does not take the resource ledger ...: what she
  spends is NOT paid by the host`, logged once; nothing is debited. Needs world_sync=1 and world_contrib=1 (the detours).
* **Byte checks** (res_ledger.cpp; `[kit] ledger byte checks: the commits' requests and pieces 10/10 (ok);
  AddChiralCrystalCount ok`): the two AddOwn / AddRepair call sites (`lea rdx, [rsi + 0x54]` / `[rdi + 0x2C]`), the two list
  reads, the request builder's material read and its getter `0x14343BA30`, the amount read (`vaddss ..., [rsi + 0x100]`),
  the two commits' vtable slots (`0x143DE11C0` / `0x143DE7218` + 0x18), and AddChiralCrystalCount with its player-system
  global. A mismatch: `[kit] ledger byte check FAILED: ...`; the pieces off (amounts only) or the crystal debit off.
* **The player sees:** nothing new; the host's crystals and materials go down by what she paid. No UI (`[kit] ...` lines).
* **Debug action** "Resource ledger" (`resource_ledger`; docs/debug-actions.md): `0` status, `1` resend the newest
  answered spend, `2 <n>` a test spend of n crystals, `3` the material pieces Sam carries (round 45).
* **Road devotes (round 45, M10 G80 phase B):** her devote at an auto-paver is a spend of kind `road` (5) that carries the
  paver; the host applies it to his paver first and pays only what it took, or refuses it (nothing debited, the reason in the
  answer, her native line). Section "Roads and signs".
* **Proof** (docs/hidden-testing.md "Round 42 G63"): `20261204-192259-two-games-host-pays` PASS (complete-100, the first run): she
  paid 32 chiral crystals through the game's upgrade UI; the host's game debited 32 once (18753 -> 18721, his status read
  before and after); her debug resend was answered `seen before` and his count stayed 18721; after his story save and her
  story-follow load her crystals were 18721, equal to his. Real saves unchanged, 0 game-server writes.
* **Not proven in a game:** material pieces (the piece read, match and DeleteBaggage debit: unit tests and byte checks only;
  complete-100's terminal run pays crystals), a repair, a PCC build with guest_kit=0, a shortfall, an old peer, two PCs.

### The guest's saved state (round 50, r14)

The user's request ("keep a saved state for the guest over all in the host's save ... tied to each save ... guest cargo, guest
position") and the Discord report "Backpack Customization Persistence" (keep the pack's configuration on a rejoin, hide what an
earlier save has not unlocked, keep the battery charge, the pack cover, boots, stamina and the BB). Before: her kit and look
lived only in her game's memory (guest_kit, guest_cosmetics), so a rejoin in a NEW game process gave her the host's copy of
Sam again, and nothing else (battery, boots, BB, where she stood) survived at all. Now her state is kept on the HOST's machine,
one file per host account and guest, and put back after her first load into his world (guest_state.cpp; the pure part
guest_state_rules.hpp, `st_guest_state_rules_tests`).

**Where it lives.** `<mod folder>\guest-state\<host>\<guest>.txt` on the host's PC (a hidden run: `automation\out\...`):
`<host>` = 16 hex digits of SHA-256 of the host's Steam account, `<guest>` = the same of hers, so one file per host save
identity (his Steam account's save folder) and guest. Never in the save tree (the path is refused if it names
`KojimaProductions` or a `saves` folder), never a save file, never the game server. Each write goes to a `.tmp` beside it,
flushed, then renamed over the old one (`MoveFileExW` replace + write-through): a crash leaves the old file or the new one. The
host writes at most once per 10 s, and at once when her link drops. The text is `stguest v1`, `key value` lines and `end`; a
cut file, a bad line or another major version is refused (a newer build's file is sent to her as it is and never overwritten).

**What it holds** (every field):

| Field | What | Put back |
|---|---|---|
| `rev` | her change counter | (bookkeeping) |
| `host_pt` | the play time (s) of the host save her world came from (its header Title's " - H:MM:SS") | the gate below |
| `story` | episode, main orders done, sub orders done when taken | the gate below |
| `look` | the 6 outfit bytes (glasses lens and frame colours, cap colour, suit colour), the head cosmetics owned / worn, when it last changed | always; through guestcos (the newer of the host's file and her own `guest_cosmetics.txt` wins, so her old file migrates into the first save). Not effective yet (r14 fixer): the lock of the silver / gold suit colour (15 / 16) in an earlier save. guestcos restores her own PC's look about 3 s after the load and the check runs after the kit pass (8 s or later), so it reads her colour as the world's and skips nothing; no run has a suit-colour leg. She may wear silver or gold in a save that has not unlocked it (cosmetic only) |
| `kit` | her kit pieces (guest_kit's list: weapons, tools, equipment, consumables) by NameCode and count | through guestkit's after-load pass (seeded); in an earlier save only pieces this world has unlocked |
| `pack` | her pack pieces (not order cargo; never floating carriers or other unlock / vehicle codes; a piece the host holds for her through lost_take is left out only when the piece in that slot is itself a pack piece: r14 fixer, `gstaterules::HeldInPack`, because her copy gains an order key at the pick-up and is then not in her pack, and taking its NameCode off dropped an unrelated pack piece of hers with the same code) | through guestkit (follow_keep_pack=1), only when the gate passes |
| `vit` | suit battery, health, stamina (fractions of their maximum), BB stress percent (only when her BB works) | after the kit pass, when the gate passes: battery and stamina written and read back (the fields the game's own refill writes), health through the game's health setter (never under 25 %), BB through SetBBStressByRate (only with her BB working now) |
| `boots` | the worn boots' type and wear (fraction) | the game's SetShoesLifeByRate, only for the same type of boots |
| `pos` | her spot (the game's safe ground within 30 m of her, else where she stood; only while on foot, no room, cutscene or load) and area | guest_state_pos=1: only with the same story key and area, within `guest_state_pos_max_m` (2000 m) of the host and no room, cutscene (either game), pull, terminal or load; a fade, then the move; the "Teleport to host" offer stays |

**When it applies.** Her game asks once per game process (GST1 ASK on the link's save channel, only to a host whose SCN1 CAPS3
say `kCap3GuestState` 0x2000); the host answers STORED (the file) or NONE. r14 fixer: NONE means "nothing stored" only when
that is certain (`gstaterules::HostAnswer`). When the host cannot answer yet (his Steam account not known yet, or her file is
there but does not read now: a lock, an I/O error) he answers RETRY (a NONE whose payload is `retry`); she asks again 5 s
later and sends no PUT until a real answer came, and the host writes no PUT for a key he answered RETRY until he answered it
properly. Before, any NONE let her fresh state (on a first world: the host's copy of Sam) replace her stored file. A file that
reads but does not decode is kept aside as `<guest>.txt.bad` before the next write; a newer build's file is never written over
(`gstaterules::HostOverwrite`). Her first world in that process waits for guest_kit's
first after-load pass, then: the look and kit are seeded and guest_kit's pass runs again (the pieces added with the game's
CreateAndAddBaggageToPlayer, surplus consumables deleted, as on every load), then the vitals and boots, then the spot. A Game Over
reload or a story follow later in the same process does not apply it again (guest_kit / guestcos keep her state in memory as
before). Her state is sent back while her world is steady (at most every 10 s when it changed, and right before each load).
r14 fixer: the forced send before a load (and the debug action) passed 1e18 as its clock; the pace's stamp became 1e18 and no
periodic PUT went out again in that game process, so after the first load in a session her stored state stayed at the one taken
before that load. The pace (`gstaterules::PutPace`) now runs on the game clock and ignores an impossible stamp; the first
periodic PUT after a forced one logs `sent (changed, the first since a forced send; ...)`. Only her newest PUT waits while the
link is down (older pending ones are dropped, not sent stale on reconnect).

**The earlier-save gate.** Her world part (kit in full, pack, vitals, boots, spot) applies only when the save she loaded is not
earlier than the one her state was taken in: its play time at least the stored one and its story key (episode, main and sub
orders done) not lower. Otherwise (the host went back to an earlier save, another playthrough, a New Game): only her look and the
kit pieces that world can have are put back: a piece whose recipe needs no unlock (`give_rules.hpp` `late` false) or one the
host's copy of Sam in that world already holds; the rest are logged "not unlocked in this world (earlier save)". Her stored world
part is kept unchanged in the host's file while she plays such a world (her look still updates), and the first later load that
passes the gate puts it back. So a rollback freezes her stored world part until the host's saves pass it again. Equal play time
counts as not earlier (the host quitting without saving and loading the same save gives her what she had). A rollback DURING her
session (the host loads an earlier save while she plays; she follows): her live state takes that load's own play time and story
(r14 fixer, `gstaterules::LivePlaytime`: it was only ever raised, so the stored `host_pt` stayed the later save's and a cold rejoin
into the rolled-back line found it "earlier" and held her world part); logged `the host loaded an earlier save (N s of play, was
M s): her state is from this world now`.

**Proven:** `two-games-guest-state-rejoin` (run 20261213-234412: a cold relaunch of her game with `@guest relaunch`; her
sticky gun and grenades seeded and given back, battery 1.00 -> 0.30, boots 0.31 -> 0.50, BB 0 -> 40 %, her spot 118 m from the
host put back) and `two-games-guest-state-earlier` (run 20261213-235044: the host on story point 11 after 14: 16 pieces put back,
5 kept in the file including the Bola Gun Lv. 2, no vitals or spot; back on point 14 the world part applied); the kit
regressions `two-games-order-once` and `two-games-cargo-give` with guest_state on. Saves unchanged, 0 game-server writes. The
r14 fixer's reruns: `20261214-004041-two-games-guest-state-rejoin` (leg B2: a periodic PUT after the forced one) and
`20261214-004350-two-games-guest-state-earlier` (leg E: a rollback during her session takes that world's play time). The RETRY
answer, the `.bad` keep and the held-pack rule are unit-tested only.
**Not proven:** a second guest (guest 2's slot answers the same way; no run), two PCs, health below full and stamina (written
and read back in code, both were full in the runs), a rejoin after the host restarted his game, a New Game.

**Her pack's customization (r15, B4; `guest_state_backpack`, default 1; the Discord "Backpack Customization Persistence").**
The paint colour, the patches, the pack's pouches / chargers / balancers / loaders and where they sit, the hanging figure and the
rain cover are kept with the rest of her state on the host's PC and put back after **every** load of his save (her first join,
a rejoin, a story follow, her death reload). One layout per guest (the pack belongs to the player's inventory, not the chosen
character). Both games need the build; the host sends her layout only to a guest whose CAPS3 has both `kCap3GuestState` and
`kCap3GuestPack` (0x100000; first guest only: `Caps3ForSecondGuest` masks every bit from 0x8000).

* **The block** T = `[[Sam + 0x54C8] + 0x4CB8] + 0x3E0` (0x21D8 bytes): 30 cells of 0x120 (cell = x + 5y): +0 type
  (EDSBackpackOptionType: 1..12 the pouches, chargers, balancers and loaders, 13..68 the patches), +4 instance id, +0x08..+0x17 the
  cell's own x / y and an image pointer (never stored or written), +0x18 anchor, +0x1A rotation, +0x1C flags (bit 0 held by the
  menu), +0x1E, +0x20..+0xAF a payload of 18 {u32, u8, pad3}. Then +0x21C0 figure (0 none, 1..8 A..H), +0x21C4 colour (a float
  ShaderColorIndex), +0x21C8 cover worn, +0x21CC level, +0x21D0 durability. The commit `0x142937010(T, src)` copies src to the
  pending block T+0x21D8 and sets T+0x51F8 bit 1 (cells, figure, colour) or bit 8 (cover); the backpack entity's next update
  applies it (spawns the option entities, the figure, the shader colour). Bit 2: the menu is open. Bit 4: recompute the pouch
  capacities. **Probe facts** (solo-pack-probe, complete-100): the 100 % save's pack is full (30 cells, 5 options:
  FourGrenadePouch, AmmoLoaderMini, two patches, BatteryChargerLv3; colour 24, figure B, cover worn level 1); bit 8 stays set at
  rest (state bits 0x58 / 0xD8 before any change), so it is not a gate; the payload is NOT the same in every cell of an option: the
  AmmoLoaderMini's anchor holds 0x48 (72) in two entries, its other cells do not, and the pad bytes hold stack bytes (0x7F,
  0x06), so the file keeps two payloads per option (the anchor's and the rest's) and compares them without the pad bytes.
* **Kept:** her layout goes into the GST1 text as one `bpack colour figure worn level durability` line and one
  `bopt anchor type id rot flags b1e cells payload rest` line per option (payload hex without trailing zeros, `-` all zero). The
  biggest state (30 options, every payload byte set, the biggest kit) is 14236 bytes (kMaxText 16384; unit test). An older build
  skips both keys.
* **Taken** from T+0 only while bits 1 and 2 are clear and no cell is held: at her menu's close (bit 2 falling) and every 2 s,
  and only when it differs from what the mod last put on (the cover's durability alone is not a change: it decays in rain). Not
  taken while she plays an earlier save or a world that did not unlock all of her layout (her stored one stays for a later save).
* **Put on** on the game thread, 3 s after the world is ready, with no cutscene, load, terminal, menu, room, ride or save
  transition and bits 1 / 2 clear: a copy of the live block with every cell cleared as the game clears one (0x1426BC830) and her
  options written with fresh ids from the game's counter `0x144BACDA8`, her globals, then the commit and T+0x51F8 |= 4 (as the
  game's load does). Verified after 1.5 s (the cells' commit fields, the figure and the colour; bits 1 and 4 clear), at most 3
  tries per world. guest_kit's after-load pass waits until it is done, 10 s at most (the recompute would move or delete the
  grenades the pass puts back); the pieces the recompute moves or deletes are logged. Never the menu's editor `[0x147BEB0E0]`,
  never a save (the commit only touches runtime state; the game's next save of the host's world writes T+0, which is his save on
  his PC), never the server.
* **Each world takes only what it has unlocked** (the menu's own test `0x14343B0E0`: the catalogue item with the option's or
  figure's NameCode is in the customize category, not hidden, and its fact is true; the colour list
  `[[[0x147C00128] + 0x388] + 0x388]`, only when loaded: the colour-change fact, then the colour's IsDefault or its fact): a locked
  option is left off whole, a locked figure becomes none, a locked cover level or colour stays the world's. Each is logged
  `[gstate] pack: world #N: her <item> (NameCode c) is not unlocked in this world (why): ...; her stored layout keeps it`.
* **No stored layout** (her first game with this host): the host's save's pack stays until she changes it; nothing is reset
  (an open question for the user, docs/open-work.md).
* **Debug:** `guest_state 3 <op>` (debug-actions.md): 0 dump, 1 colour, 2 figure, 3 move a 1x1 patch, 4 remove a grenade pouch,
  5 / 6 test layouts through the real apply, 7 the unlock table.
* **Runs** (docs/hidden-testing.md "r15: guest backpack"): `20261214-124504-solo-pack-probe` (the block on complete-100: colour,
  figure, a patch moved with a fresh id, a pouch removed: 3 grenades left Sam with no locker near, a reload gives the save's block
  back), `20261214-125720-two-games-guest-pack` (the launcher's files: stored, put back after a cold rejoin and a story follow,
  her kit unchanged), `20261214-130543-two-games-guest-pack-earlier` (story point 11 after 14: every piece of hers locked there
  and logged, nothing committed, the file keeps it; back on 14 the full layout). Saves unchanged, 0 game-server writes.
* **Not proven:** a change made in the real menu by a person (the runs drive the same commit from the debug action), the
  partner's view of her paint and patches on the host's screen, a second guest, the rain cover's level 2 item (mapped to level
  1's; not seen), a world whose colour list is not loaded yet (her colour is kept then, logged).

### The partner's BB (round 42, M8 G64)

Each game reads its own BB and the partner's game shows it **only as the partner body's pod look** (the pod prop's light):
no panel, icon, banner, text or tag extra (the user's native-UI rule). Nothing is written to either game's BB
(bb_state.cpp; pure part bb_rules.hpp, `st_bb_rules_tests`).

* **What is read** (four times a second, read only, fault-free reads): Sam's DSPlayerParamComponent `[Sam + 0x54C0]` (its
  RTTI checked): the stress `+0x4334` against its maximum `+0xFB0` (1000 on complete-100), the game's own danger flag `+0x433C`, at
  max `+0x7F71 0x10`, rising this frame `+0x45DD 0x20`. "BB working": the pod (inventory `[Sam + 0x54C8] +0x4D48`, an entity
  with a DSBBPodComponent) and its blacked-out bit (inventory `+0x4C81 0x08`, what the player system's update sets for the
  game's SetBBPodBlackRequested at `0x1426D6426`). The probe (`bb_state 1`, run on both games of the gate run) read: stress
  0 / max 1000, danger 0, `+0x7F71 0x00`, `+0x45DD 0x02`, `+0x7F70 0x01`, flags `0x5D..0x5F` 0 0 0, affection level 10
  (points 255), inventory `+0x4C81 0x06` (pod black 0), the pod entity with its DSBBPodComponent, the system's stress-rate
  slot -1 and black request 0; the real pod carries **no** light shader variables (so the sender sends the tier, not a
  light).
* **The state** (`bbrules::StateOf`): the percentage (0..100), the flags (valid, at max, danger, rising, pod, pod black,
  working = a pod not blacked out) and a tier with hysteresis: calm, uneasy (from 35 %, back below 30), stressed (from 70 %
  or the game's danger flag or at max, back below 65), not working (no pod or blacked out). Logged on a change: `[bb] host:
  own BB: stress 24 % (calm), pod working`.
* **BBS1** (channel 6, 32 B, its own tag: an older build drops it): `"BBS1"`, version 1, flags, pct, tier, seq, an optional
  light (rgb + intensity). Sent only to a partner whose SCN1 HELLO says `kCapBb` (`0x8000`); a tier / flag change at once (at
  most twice a second; the per-frame rising bit never sends), a 5-point move after 1 s, else every 5 s. The decoder is
  strict (size, version, flags, ranges, reserved bytes). The receiver: `[bb] host: partner BB: stress 90 % (stressed), pod
  working`; stale after 15 s without a frame (the pod keeps its last look).
* **The pod look:** the partner body's pod prop (`gear::PartnerPodProp`: the prop of the partner body's BB pod item, or its
  game entity with a DSBBPodComponent) gets the game's light shader variables, the emissive colour `0x0978E0A1` (3 floats) and the
  intensity `0x2B11751D` (the vehicles' light variables), through gear_look's byte-checked `SetVehicleVars`, read back with
  `ReadVars`: calm amber (1.00 0.55 0.15, 1.0), uneasy orange (1.00 0.30 0.05, 1.5), stressed red (1.00 0.04 0.02, 2.5), not
  working dark (0). `[bb] host: partner pod look: stressed: applied (colour 1.00 0.04 0.02, intensity 2.50) on prop 0x...;
  read back yes (1 colour, 1 intensity entries)`. partner_gear never sets a look on the pod prop itself.
* **bb_state** (session.ini, both games; default 1, the launcher does not write it): `1` on, `0` off (nothing read or sent,
  no kCapBb). Any co-op role (host_save=0 too: only reads and a light on a prop).
* **Byte checks** (`[bb] host: byte checks: the BB reads ok (7 of 7), the stress set (debug) ok`): the snapshot's read
  `0x142728CD2` (`[Sam + 0x54C0] +0x4334`), the stress setter `0x1427E4050` (`+0xFB0`, `+0x7F71`, `+0x4334`), the BB update's
  `+0x4338` / `+0x433C` store `0x1427F7DAA`, its `+0x45DD` read / store `0x1427F729E` / `0x1427F72C0`, its at-max set
  `0x1427F761B`, the pod-black apply `0x1426D6426` (`[Sam + 0x54C8] +0x4C81 |= 8`); for the debug stress set only,
  SetBBStressByRate `0x1426E7210` with its player-system global `0x147BE7980`. A mismatch: `[bb] byte check FAILED: ...: the
  BB state is not read` (nothing sent but an unknown state).
* **kAgitOnHost** (bt_mirror_rules.hpp; the round 31 Stage-5 gate, run the other way round in `two-games-bt-gazer-bb`): the
  host mirrored the guest's gazer with the agitation pair for 33-40 s and his own BB stress stayed flat through the 21 s
  mirror leg in all three runs (rise 0, no danger, no rising sample); every stress step (+10..12 %, and the "Lou's stress
  level" notice in a control shot) followed a fall from the (-1026, 40) ledge (health down 70-140). Verdict "no effect":
  **kAgitOnHost stays true**. The round 31 notice was most likely the same ledge (the old gazer scenario put the guest there);
  that run's logs are gone.
* **The player sees:** the partner's pod light changes colour and brightness with the partner's BB. Nothing else.
* **Debug action** "BB state" (`bb_state`; docs/debug-actions.md): `0` status, `1` probe, `2 <s> <leg>` watch, `3 <pct>` a
  sandboxed guest's stress set, `4 <0|1>` send the real pod light, `5 <mirror on>` the gate verdict.
* **Proof** (docs/hidden-testing.md "Round 42 G64"): `20261204-195619` / `-200016` / `-200306-two-games-bt-gazer-bb`: byte checks 7/7 on both, BBS1 both ways (20+ frames, 0 bad),
  the calm look applied and read back on both games' copies of the partner's pod; her stress set to 90 % (her sandbox) gave
  the host `partner BB: stress 90 % (stressed)` and the stressed look (read back yes) in 0.2 s, back to calm at 0 %.
* **Not proven:** that the cinematic pod prop's material shows these variables (the read-back proves the values are on the
  prop; the shots from behind / above never framed her pod); a blacked-out pod or the game's danger flag in a run (unit
  tests only); a real BB stress source on the guest (her `dev_god 2` kept her stress at 0 next to the gazer); an old peer;
  two PCs. Story-driven BB changes on the host still reach her world only with the next follow load.

### The private room and the partner (round 42, M8 G65)

While a player is in the private room the partner's game shows **no body** for that player and posts **one** line in its own
info log, "<name> is in the private room" (native only: no nametag tag, banner or icon; the user's native-UI rule). Nothing
is posted on leaving: the body simply comes back. Same code in both games (player_sync.cpp; pure part room_rules.hpp,
`st_room_rules_tests`).

* **In the room** (`roomrules::InRoom`): the game state (current or requested, `game::ReadGameState`) has PrivateRoom (bit
  3), DirectIntoPrivateRoom (bit 30) or StayPrivateRoom (bit 39) and not FastTravel (bit 12: a fast travel goes through the
  destination's room and is the fast travel's reason, G57). Seen in runs: `PrivateRoom|bit35` at the B press, `PrivateRoom|Cutscene`
  for the entry, `PrivateRoom|bit39` (0x8000000008) in the playable room. Logged `[room] this player is in the private room
  (game state ...): hidden poses to the partner` / `[room] this player left the private room after N s ...`.
* **The wire:** the hidden poses the cutscene rule already sends (kPoseHidden, no kPoseValid) carry the new flag
  `kPoseRoom` (`0x20`, pose_wire.hpp): `[room] sending hidden poses with the private room's flag (kPoseRoom 0x20) ...`. An
  older build drops them like any pose without kPoseValid (it sees a cutscene). The room hides even with
  `partner_cutscene_hide=0`.
* **The partner's game:** a hidden pose with kPoseRoom starts a visit (`roomrules::OnPose`): `[room] partner in the private
  room (visit #N): its body is taken away`; the body is removed after 0.2 s of hidden poses as for a cutscene (`[sync]
  partner in the private room: body removed (hidden poses for 0.2 s)`). After 1 s in the room the line is queued through
  nativeui (the game's own info log): `[room] notice: "Your partner is in the private room" (queued for the info log) (visit
  #1, line #1)`. The name is the link's peer name, else "Your partner" (on the host) / "The host" (on the guest). Once per
  visit; a new visit within 60 s of the last line posts nothing (`[room] notice not posted (...)`); a room pose followed by a
  live pose within 1 s posts nothing. A load's hidden poses without the flag keep the visit (the way out, a fast travel
  from the room's terminal).
* **Leaving:** the first live pose ends the visit (`[room] partner out of the private room after N s: its body may come back
  in 0.3 s (no line posted)`): the respawn waits 0.3 s (`kBackSpawnMs`) instead of the cutscene's 1 s, and the body is placed
  at the newest pose (the pose ring snaps on a jump over 25 m). Measured: `[room] partner body back N s after its first live
  pose out of the private room, at (...), D m from its newest pose`, or `[room] partner body NOT back 15 s after ...`.
* **partner_room_hide** (session.ini, both games; default 1, the launcher does not write it): `0` sends and honours no room
  flag (the cutscene rule alone, as before). Logged `[config] ... partner_room_hide=1` and `[sync] partner_room_hide=1: ...`.
* **Room gains:** the shower's EX grenades are items and G62's kit restore keeps them (EX Grenade No. 0 / 1 / 1+ / 2 are on
  its allow list, give_rules.hpp); rest and BB time are not items and are not kept across her next follow load.
* **The way out (G57's scripted room exit):** not found. The room's prompts follow the camera (a sweep of the right stick:
  Examine Figures on B, Use Sink, Use Toilet, Fragile Jump on A at the umbrella, Examine Equipment Rack, Check on Lou,
  Customize Backpack); no exit prompt was seen. Injected pad input does not act on them: A tapped and held 1.5 s at
  "Fragile Jump", and B tapped, D-pad left / right, LT, RT, LS, View held 3 s (plus round 33's View, A, B held, Y, X, RB, LB,
  D-pad up / down, Start) all left her in `PrivateRoom|bit39`. RE (bounded): the player-action enum (table at
  `0x143E384D0`) names ExitPrivateRoom `0x4C` / DirectExitPrivateRoom `0x4D` (and UseShower `0x4E` .. WatchFigure `0x5A`),
  EDSPrivateRoomEventType (`0x143DCFC18`) ExitRoom 0 / DirectExitRoom 1 for the room's event graphs; the flow requests
  through the flow manager `0x147C0D6C0` (`0x143410F10` record 1, called from Sam's state code `0x142762654` /
  `0x142762F53`, likely the room entry; `0x14341F760` record 8 FastTravel) gave no callable exit. No dev_tools op added.
* **Proof** (docs/hidden-testing.md "Round 42 G65"): `20261204-204535-two-games-room-hide` PASS: the guest held B on South
  Knot's pad beside the host; the host's game took her body away 0.2 s after the first room pose, queued "Your partner is
  in the private room" 1 s later, once, and showed no partner body (status `partner=0 state=none`, shots h01 / h02) for the
  whole stay (about 100 s).
* **Not proven:** the body back after a room exit (no scripted exit; the 0.3 s respawn and the measurement are built only),
  the host in the room (same code, run with the guest only), the line on screen in a shot (the log shows it queued; the
  shots were taken 40 s later), a fast travel from the room's terminal, two PCs. The host's own game still resets enemy
  ownership when he enters the room (not addressed here).

### The Player tab's Heal and time rows (round 42, M8 G66)

The debug menu (F9) is on by default in real sessions. In a host_save session its Player tab's **Heal** is off on the
host's real save (his health is what his save keeps); the guest's sandbox copy keeps it. **Time of day** and **Freeze
time** stay off on any real save (the round-30 rule) and are also off on the guest while weather sync applies the host's
sky (`bt_weather=2`, the default): her own clock would fight his forecast rows. **Teleport to partner** works for both. An
off row is drawn disabled with its reason as its text (the dev menu is developer tooling, not player UI); the refused action
logs the same reason. The rule is `player_tab_rules.hpp` (debug-actions.md "The Player tab in a co-op session"). Proof
`20261204-210627-two-games-player-rows` (hidden-testing.md "Round 42 G66"). A time sync between the games (G115) is not built.

### World cargo (round 43, M9 G68)

Cargo on the ground (dropped, placed, thrown, spilled, lost) used to exist only in the world it lay in. Now each game sends
the pieces lying near its Sam to the partner, whose game draws them as collision-off props, and the host keeps one cargo table
for the session with exactly one owner per piece. Presentation and bookkeeping only: neither save changes (the census reads,
the props are the mod's own entities, the table lives in memory). Code: `native/mod/world_cargo.{hpp,cpp}` (from player_sync's
tick, after `bbstate::Tick`), the pure part `world_cargo_rules.hpp` (`st_world_cargo_rules_tests`, 109 checks), the props
through partner_gear's `MakeBagProp` (the same bag_model entity her carried cargo uses), link channel 6 (`link::PopWorldCargo`),
the scene CAPS bit `kCap2WorldCargo` (2; `scene_rules.hpp`, `st_scene_rules_tests`). session.ini `world_cargo=0|1` (default 1;
`[config] world_cargo=N`; the launcher does not write it). Off unless `host_save=1` and a co-op role.

* **The census** (`[wcargo] <role>: census #n sent: k piece(s) on the ground within 120 m of this Sam, complete (m in use in
  this world)`): once a second the baggage manager (`[0x147BF4968]`, 7832 pieces of 0x240 B from +0x20) is scanned in 256-slot
  chunks for pieces in use, on no holder (+0x90 0), not held (+0x80 != 1), with an entity of their own (+0xD8 >= 0). The
  nearest 24 within 120 m go out as one BAG1 census (type 1; 36 B + 36 B per piece, at most 900 B): NameCode, the game's
  model (the chooser `0x142C5AD70`'s mirror), position, rotation (a quaternion from the +0x50 rows), the contents' condition
  (`0x142CD1FE0`; unknown when that getter's bytes differ), flags (held, order, from this Sam, owner host / guest). Sent on a
  change (a piece moved over 0.2 m, came or went), at least every 5 s.
* **CAPS**: only to a partner whose scene CAPS (SCN1 type 11) says `kCap2WorldCargo` (the host's caps2 is `0x7` with the Hey
  relay and the hand-over). An older build: nothing sent, nothing drawn from it, `[wcargo] <role>: the partner's build does not take BAG1 (no
  kCap2WorldCargo in its scene CAPS): nothing is sent to it, nothing drawn from it` (logged once, 10 s after the partner came).
* **The props**: each piece in the partner's census within 150 m of this Sam is made as a collision-off bag_model prop
  (hidden, woken, collision off, placed, shown; collision re-checked every 1 s; the model rep checked at 1.5 s; read back at
  1 s: `[wcargo] guest: prop of the host's piece #837 NameCode 0x486B35A7 sid 14 (NormalMiddle) read back at (...): 0.000 m
  from where the host's game has the piece (within 1 m)`). Never a real piece in this world. A piece that lies in this world
  too (a save both loaded: the same NameCode within 1.5 m) is not drawn twice (`... lies in this world too (the same piece):
  no prop`). A prop goes when its piece leaves the partner's census, lies over 150 m away, the census is over 15 s old, or the link goes.
* **The host's cargo table** (96 entries): one entry per piece with a session id (sid; the slots and actor ids differ between
  the two worlds: pieces are matched by NameCode and position, within 1.5 m), where it lies (the host's world, hers, both),
  and exactly one owner: nobody (on the ground), the host, the guest. His census and his table are merged before each send,
  so his BAG1 carries each piece's sid and owner. His own pick-up claims a piece for him (`picked up by the host: owner the
  host`); a grant to her is revoked by it (`the guest's grant is revoked (the host picked it up: exactly one owner, the one
  who holds it)`). Lost cargo lies on the ground like any other piece and goes in the same table (from this Sam: flag only).
  A reload of either world starts its slots over (logged); the link going takes her pieces out and revokes her grants.
* **Pick-up arbitration** (BAG1 request type 2, 32 B; answer type 3, 20 B): a guest pick-up of a host piece is a request; the
  host's table answers it (granted, taken by the host / the guest, gone, unknown, refused, revoked), resent requests get the
  same answer. A grant needs G69's hand-over (`wcargo::SetGrantHandler`: true when the hand-over carries it out; "Hand-over"
  below: his order cargo on the ground); any other request is refused (`refused: a grant is not possible (the hand-over does
  not carry this piece now: G69)`) and her game posts one line in her own info log (`nativeui::Post`): "The host's cargo
  cannot be handed over yet" (the host's name when the link has it).
* **Review fixes (round 43)**: the host keys his 16 answered requests on the link session too (`Claim(..., gen)`, the
  generation `link::PopWorldCargo` gives) and drops them when her session goes (the link, her world reloaded: `ResetWorld` of
  her world, a new link session: `a new link session (a -> b): the answered requests of the last one are dropped`); her
  request ids carry a per-process nonce (bits 16..30, `wcargorules::RequestNonce` / `NextRequestId`), so a rejoined guest's
  ids never get the previous session's answers (an older host keys on the id alone: the nonce covers it). One clock: every
  time stamp in world_cargo, the hand-over, the vehicle cargo, the delivery, the MULE theft and the store guard is the tick's
  (`link::NowMsPrecise`); an unanswered request goes again after 3 s, not every tick. Her game ignores a second answer to a
  request it has answered (`the host's answer to request #N again (...): already answered, ignored`: no second info-log line,
  no second hand-over step). "On his Sam / on the ground / in his shared vehicle" for a request is a LIVE read of his piece
  (`wcargo::LiveWhere`: `+0x80` held, its `+0x90` holder slot's `+0` carrier type and `+0x28` carrier, the carrier matched
  against the live shared vehicles' carrier components now; Sam's carrier, type 1, wins; byte check `0x142CA050D`, the slot
  removal that reads both); vehicle_cargo's 1 Hz census is only a hint (`the last census had it in his shared vehicle; read
  now: on his Sam (the live read decides)`). Proof: `20261205-040245-two-games-handover`, `20261205-040452-two-games-world-cargo`.
* **The API for G69** (`world_cargo.hpp`, game thread): `SetGrantHandler`, `SetAnswerHandler`, `RequestPickup(sid, code,
  pos, &req_id)`, `ReleaseGrant(sid, why)`, `TableEntry(sid, &entry)`.
* **Not done**: no in-game trigger for her pick-up of a prop (the debug op only); a real grant (G69, "Hand-over") only for
  his order cargo; the props are not tinted; lost cargo is not told apart beyond "from this Sam".
  No banner, pin or marker for the pieces (the user's native-UI rule): the props themselves and log lines.
* **Byte checks** (Install; a mismatch: off for the game run, `[wcargo] byte check FAILED: ...`): `0x142CD1380` (the manager
  global, and its RIP target `0x147BF4968`), `0x142CA898B` (the array's end), `0x142CD9107` (+0x80 held, +0x90 holder),
  `0x141FFF050` (+0xB0 mission), `0x142CA8F10` (+0x38 place), `0x142CD1F60` (list item +0x28, case +0x3B), `0x142C364EB`
  (+0xD8 entity index), `0x142C5AD70` (the model chooser); optional `0x142CD1FE0` (the condition).
* **Debug action** `world_cargo` (Dev tab, "World cargo" in debug-actions.md).
* **Proof**: `20261204-224851-two-games-world-cargo` and `20261204-225129-two-games-world-cargo` PASS (docs/hidden-testing.md
  "Round 43 M9 G68").

### Her copy follows his piece (GitHub issue #31)

The report: the host found a package on the ground away from the guest, brought it back and threw it near her; she could see
it but not pick it up, and in her world the package still lay where he had found it. Both worlds come from the host's save, so
a piece lying on the ground before the session (lost cargo, a material piece, an earlier drop) lies in her sandbox too, at the
same place (the twin rule above: the same NameCode within 1.5 m, no prop). His pick-up and his drop happen in his world only:
her copy stayed where it was, and his piece at the new place was a collision-off prop. Now her OWN copy follows his piece
(option A of the issue's research): `world_cargo.cpp`'s follow, the pure part `wcargorules::Follows` / `FollowStep` /
`FollowDone` / `FollowCovers` (`st_world_cargo_rules_tests`, TestFollow). session.ini `cargo_follow=0|1` (the guest; default 1
since run `20261209-174850-two-games-cargo-follow`, `[config] cargo_follow=N`; the launcher writes none), with `world_cargo=1`
and `host_save=1`.

* **The first place**: each piece of his on the ground that her game sees in his census for the first time has its place
  remembered (32 follows; a full table drops the oldest with nothing of hers bound). `[wcargo] guest: follow: n piece(s) of the
  host's on the ground seen for the first time: the places they lie remembered`. Never a piece first seen on his Sam (kHeld)
  or first seen on the ground after it was on his Sam this session (kFromSam: he carried it in and dropped it; review fix,
  2026-12-09): its place is his drop spot, not where the save has it, so no copy of hers can lie there.
* **Her own cargo is never taken over** (review fix, 2026-12-09): the search takes only a piece she never had on her Sam this
  session (her own census memo, `Memo::WasOnSam`; the choice is `wcargorules::PickHerCopy`, unit-tested in
  TestFollowNotHers). Before, when both players dumped the same material (one NameCode) at one spot, his re-pick-up could
  hide her own pile and move it to his next drop. Her own pieces there are logged: `follow: n piece(s) of hers with NameCode
  0x... lie at the place the host's first lay: she had them on her Sam this session, never taken over`.
* **He picks it up** (his census has it on his Sam, kHeld): her copy is found where his first lay (a search of her whole baggage
  array, not only near her Sam: a piece far away may have no entity; the same NameCode on no holder within 1.5 m, not already
  another follow's) and hidden where it lies (the game's Entity SetVisible; hidden again every 2 s: the game may stream a new
  entity in) and left out of her census and her twin list (so the host never sees a prop of it at the first place):
  `follow: the host picked up his piece #i NameCode 0x... sid s: her copy (slot #j) hidden where it lies (...)`. No copy there:
  `no copy of hers lies there (nothing of hers follows: his piece stays a prop)`.
* **He puts it down** (a drop or a throw: his census has it on the ground elsewhere): her copy is moved to his piece's place
  and rotation with the game's own baggage transform setter `0x142CB2E00(bag, const WorldTransform*, 1)` (it takes the piece's
  lock, writes +0x38 / +0x50 and sends the set-transform message to the piece's entity; refused when the piece's +0x208 bit
  0x100 is set), inside `gate::ScopeMirroring` (no online call), then shown: a real piece of her world with its collision and
  the game's own pick-up prompt. His piece gets no prop there (`FollowCovers`; a prop made before goes: `her own copy of it lies
  there now`). Read back after 1 s: `her copy (slot #j) of the host's piece #i sid s read back at (...): d m from his piece
  (within 1 m)`. His piece moving on (rolling, another throw) moves hers again (over 0.3 m).
* **He picks it up again**: hidden again, followed again. **She picks hers up**: hers (`she picked up her copy ...: hers (her
  sandbox only; his piece stays his, his world unchanged)`): never followed again; his piece is not drawn for her while it
  lies where she took hers; the table's her-copy request still goes to the host, but no info-log line about his cargo is posted
  for it. Her world loaded again: every follow starts again from the first place (her copies lie where her save has them).
  His world loaded again or the link gone: her hidden copies are shown again, the follows forgotten.
* **The host's side keeps props**: the mod never moves, makes or deletes a piece in the host's world (his world is his real
  save); a piece she moves is a prop for him as before. Only her sandbox world changes; neither save is written.
* **Byte checks** (Install, the guest with cargo_follow=1; a mismatch turns off only the follow, `[wcargo] byte check FAILED:
  ...: the follow is off`): the setter `0x142CB2E00` (its entry through the +0x208 test and the +0x38 / +0x48 stores), the
  piece's entity getter `0x142C55090` (its entry, its RIP global `0x147BF4968`, and `0x142C55103`: `[mgr +0x46D198][+0xD8]`).
* **Debug action** `world_cargo 4` (the guest): the follows (`follow status: ... first at (...): <state>; her copy slot j (on the
  ground | taken | gone) at (...), n place(s); at its first place in her world now: k piece(s) of that NameCode`).
* **Known transient**: her census that still had her copy at the first place can reach the host just after his pick-up, so
  for about a second he sees a prop of it there (her next census, without it, removes it).
* **Not proven**: a real throw (the run's drop is the dev drop at his Sam), her pad pick-up of a copy from the save (the run's
  is the dev pick-up; the pad's Y pick-up of a made copy is proven in `two-games-cargo-spawn`, next section), a copy with no entity when he puts his down (the game makes
  it at the new place when she comes near: by its code, not seen in a run), a reload of either world mid-follow.
* **Proof**: `20261209-191322-two-games-cargo-follow` PASS (the review fixes: the same steps, the save piece still followed).
  `20261209-174850-two-games-cargo-follow` PASS (`two-games-cargo-follow.txt`, complete-100, profile-only guest):
  the host's MaterialSmall #1505 (NameCode 0x0E3E8A4D, lying in the save at (-1259.25, 353.36, 353.27), so in both worlds);
  his pick-up: her copy (her slot #1505) found where his first lay and hidden there; his drop at (-1212.82, 292.01, 360.91),
  about 75 m away by her Sam: her copy moved there, read back 0.000 m from his piece (its entity too, 3.5 m from her Sam), no
  prop of his made for her; her pick-up of it (within 10 m: on her Sam); `world_cargo 4` at the first place: 0 pieces of that
  NameCode in her world; no info-log line about his cargo; host saves unchanged, 0 game-server writes, stats guard on. Runs
  `20261209-174515` / `174658` failed before the follow (the scenario's own ground adopt: `+0x80` is not 0 on the ground, and a
  wrong decimal NameCode).

### A piece with no copy of hers (cargo_spawn; the v1.0.6 Local test report)

The user's report after v1.0.6: "I grabbed cargo and dropped it as host and it showed up on the guest screen but they
couldn't pick it up". Their Local test logs showed both ways it happens: (1) a piece he carried in (from his back, hands or
inventory: no copy of it lies in her world, `kFromSam`) was never followed, so his drop was only a collision-off prop on her
screen; (2) she had taken her copy, his pick-up revoked her grant and the hand-over deleted her proxy (that copy), so her
follow searched, found nothing, and his next drop was a prop again (session 1 of the report). The follow itself works: in
session 3 of the report her real pick-up of a moved copy was granted.

* **What it does** (the guest, session.ini `cargo_spawn=0|1`, default 1; needs `cargo_follow=1` and redirected saves): when
  his census has a piece of his on the ground (not held, not hers) with no copy in her world (a follow that is lost, or a
  piece he carried in), within her census radius of her Sam, her game makes a REAL piece of that NameCode at his piece's
  place with the game's own script export `CreateBaggage(nameCode, transform)` (thunk `0x142CD1450` -> body `0x142CD6B20`:
  a queued type 4 request on the baggage manager `[0x147BF4968]` +0x46D9F0, push `0x142C2A9C0`; carried out by the
  manager's update `0x142C95530`, type 4 at `0x142C955F0`, creator `0x142C470E0`), inside `gate::ScopeMirroring`. The new
  slot (that NameCode within 1.5 m of the place, not there before the ask) is adopted as her copy: placed, `made`. No prop
  of his is drawn there. A piece of hers already lying there (no entity yet) is adopted instead of making one.
* **The follow of a made copy** (world_cargo_rules.hpp `FollowStep(..., spawn_on, his_gone)`, `SpawnWanted`, `FollowAdopt`,
  `FollowMade`, `FollowMakeLate` / `FollowMakeFailed`): he picks his piece up: her made copy is deleted with the game's
  DeleteBaggage (`cargostrip::ProxyDelete`; never a hidden piece left by her); he drops it again: a new one is made; his
  census no longer has it while its place lies well inside his census: deleted. She picks it up with the game's own prompt
  ("Carry on Back", pad Y): the follow says hers, the host's table sees her copy picked up and, for his order cargo, the
  hand-over grants it as her proxy (`[hand] guest: the host grants her own copy ... made in her world: no order key of its
  own`); such a proxy gets his order's cargo slot like a made proxy (`TagOrder`, `Proxy::untagged`). His pick-up later
  revokes the grant (exactly one owner) and the proxy goes; his next drop makes a new copy. A made copy is also deleted when
  the hand-over gives her that piece as a proxy of its own (her `world_cargo 2` request on a prop: never two of his piece in
  her world), and nothing is made for it while that proxy is in her world.
* **Limits**: 3 failed makes per follow (`kSpawnFailMax`; a make not seen within 6 s counts), then his piece is a prop as
  before; her world reload resets the follows (a piece he carried in starts lost again). Only her sandbox world changes;
  never the host's world, never a save, no online call.
* **Byte checks** (Install, the guest with cargo_spawn=1; a miss turns off only the made copies, `[wcargo] byte check FAILED:
  the game's CreateBaggage (...): the made copies (cargo_spawn) are off`): the thunk's jump to the body, the body's bytes up
  to the push call with its manager global (`body+0xA5`) and push target (`body+0xBB`), the push's entry and the update's
  type-4 branch.
* **Logs** (the guest): `follow: the host's piece #i NameCode 0x... sid s lies at (...), d m from her Sam, with no copy in her
  world (he carried it in | her copy went or was never there): a piece of that NameCode asked there in her world`, `her copy
  ... made in her world at his piece's place (...): slot #j at (...), t ms after the ask`, `the host picked up his piece ...:
  her made copy (slot #j) deleted from her world with the game's DeleteBaggage`; the status line ends `made copies
  (cargo_spawn): on, n making, n asked, n made, n late, n refused, n deleted, n kept, n adopted`. Debug action `world_cargo 5
  [NameCode] [m]` (dev tools): her Sam put next to her made (else moved) copy, facing it, for a pad pick-up in a run.
* **Proof**: `20261209-220552-two-games-cargo-spawn` PASS and, on the final build, `20261209-221243-two-games-cargo-spawn` PASS
  (story point 11, Local test files): his morphine (Order 2, NameCode 0x2A49BC9E) dropped from his back: made in her world
  in about 260 ms at his piece's place, read back 0.000 m from it, the game's own "President's Morphine: Grab with Left /
  Right Hand, Carry on Back" prompt on it; her pad Y picked it up (one press), the host granted it, her proxy got his order
  20's cargo slot and her info log said "Taylor handed you the cargo"; his pick-up revoked it (her proxy deleted, 0 pieces in
  her world); dropped again: made again; picked up by him again: her made copy deleted (0 left); dropped a third time: her
  pad pick-up again, granted, owners 1 the guest. 3 asked, 3 made, 0 late, 0 refused; host saves unchanged, 0 game-server
  writes. The run before (`20261209-220104`) failed only on the pad button (X is not the pick-up: Y is) and `20261209-220334`
  on a scenario `until` that matched the first pick-up's line. Regression: `20261209-221411-two-games-handover` PASS with
  `cargo_spawn=0` pinned (the prop request path; the other prop-path scenarios pin it too).
* **Not proven**: a real throw (the runs drop with the dev drop), a piece he picked up from the ground somewhere her copy
  went (session 1's exact path is unit-tested, the run's piece is one he carried in), non-order cargo (her pick-up of a made
  copy of material or lost cargo is hers; the host's table refuses a grant, so it is a free copy in her sandbox), a world
  reload or link drop while a copy is being made, two PCs.

### Her drop, a real piece for the host (GitHub issue #36)

The report: the host could not pick up cargo the guest dropped (her drops were props in his world, or nothing). `cargo_give`
(session.ini, both games; default 1; the launcher writes none; only toward a guest that sends the GIVE hello, BAG1 type 12, so an
older guest never gets TAKE) makes every piece she drops pickable by him with the game's own pick-up, once:

* **The decision** (`wcargorules::GiveDecide`, host, from her 1 Hz census): a piece on the ground within the census radius, not
  held, from her Sam (`kFromSam`), with no twin of his already there and no failed tries left. **One of HIS pieces** (her proxy
  or her copy of his, bound by the census sid): his real piece is moved to her drop place with the game's baggage setter
  (`kSetXf` 0x142CB2E00, byte-checked by `CheckFollowSites`), only while it lies on the ground in his world (on his Sam or held:
  left alone). **Gear from her kit** (a NameCode on dev give's allow list: a ladder, an anchor, a weapon) that names none of
  his pieces: a real piece is made there (CreateBaggage, the thunk 0x142CD1450, byte-checked by `CheckSpawnSites`; inside the
  mirroring scope), **once per piece of hers** this session (`wcargorules::GivenSet`). Never made (round 12 review fixes): an
  unbound piece of an order; a piece that carries a session id his table cannot resolve to a piece lying on his ground (his
  piece held, in his truck, delivered, his world loaded again: `it names one of his pieces that is not on his ground now`);
  anything that is not gear (materials, a case or other cargo she picked up in her copy of his save, a pack piece re-added
  after a load: his world may still have that piece elsewhere, `not gear from her kit ... stays a prop`); a piece a piece was
  already made for (`a piece was made for it once already this session`).
* **His pick-up removes hers** (`GiveOnHostPick` on his picked_host event): TAKE (BAG1 type 10: her slot, NameCode, sid,
  position) to her; her game deletes her piece (`cargostrip::ProxyDelete`, the game's DeleteBaggage) or, for her proxy, leaves it
  to the G69 hand-over's revoke, and answers TAKEN (type 11: deleted / her proxy / not there / refused / failed). Resent every
  2 s, 5 tries. His made or moved piece that was seen lying and is then anywhere else his game controls (a floating carrier,
  another holder, no entity) also sends TAKE. Her piece taken back by her, or gone: his made piece is deleted (only while it
  still lies there; the given mark goes), a moved piece of his stays where it is. Never two pickable copies: a piece he just
  ended is not made again for 4 s (her census lags), and a piece of hers a piece was made for stays marked given until her
  answer says her piece is gone (deleted / not there / her proxy) or she took it back and his made piece was deleted: a TAKE
  refused (her piece in her vehicle, moved more than 5 m), failed or unanswered never leads to a second piece.
* **Link drop and her loads** (round 12 review fixes): a link drop keeps every give (a TAKE not answered goes again from its
  first try when the link is back). Her world loaded again (another world serial in her census, also seen across a link drop):
  every give ends, the given marks are cleared, and a made piece still lying STAYS in his world (her piece went with her old
  world, or her new world has it from his save: it is a piece of his world either way). Before, both deleted it, which could
  delete the only copy after his save had kept it. Line: `the piece made for her piece #N ... stays in his world: her world was
  loaded again`.
* **Her kit snapshot** (round 12 review fix): when her game deletes her piece on a TAKE, guest_kit is told
  (`guestkit::GivenAway`): if her kit or pack snapshot still counts more of that NameCode than her Sam holds (the drop guard kept
  an old snapshot because she put her last 3+ kit pieces down), one comes out, so the next load never gives it back to her.
  `[kit] guest: NameCode 0x... went to the host (he picked up the real piece for her drop): one out of her kit snapshot | her
  snapshot already follows her drop`.
* **Lines** (host): `[wcargo] host: give: her piece #N NameCode 0x... put down at (...), d m from his Sam: HIS piece #M moved
  there with the game's baggage setter` / `... a real piece made in his world at her piece's place: his slot #M`, `give: the host
  picked up his made|moved piece #M ...: TAKE #id asks her game to delete hers`, `give: the guest's answer to TAKE #id (...):
  her piece deleted from her world | her proxy ...`; status (`world_cargo 0`): `give (issue #36): on; her GIVE hello fresh; ... N made, N moved,
  ... N taken by him, N TAKE(s) sent, N answered, ...`. Guest: `TAKE(s) from the host: N (n deleted, n her proxy left to the
  hand-over, ...)`. Dev: `world_cargo 6 [code]` (the host to his lying give piece).
* **Proof:** `20261211-200053-two-games-cargo-give` PASS: her kit ladder (`dev_give`, dropped) made in his world 0.7 m from his
  Sam, his pad Y pick-up, her ladder deleted (host 1 on Sam, guest 0); his morphine handed to her as her proxy, her drop: his
  real morphine moved to her place, his pad pick-up, her grant revoked and her proxy removed (host 1 on Sam, guest 0); status 1
  made, 1 moved, 2 taken by him, 2 answered, 0 made deleted. Saves unchanged, 0 game-server writes.
  `20261211-200707-two-games-handover` PASS with the new default. After the round 12 review fixes:
  `20261211-215159-two-games-cargo-give` PASS (the same, plus her `went to the host` kit line and a step A3: her Normal M case
  put down near him stays a prop, `not gear from her kit`; status `1 made, 1 moved ... 0 piece(s) of hers marked given`).
* **Accepted:** a piece made or moved in his world is game state his game may save later (as her structures). Not proven: a
  throw (only drops were run), a vehicle's or a cart's cargo, a piece she drops far from him (outside the census radius: a prop
  as before), a real two-PC session. Not run (round 12 review fixes, unit-tested only): the carrier pick-up TAKE, a refused /
  failed / unanswered TAKE, a link drop with a give open, her reload with a made piece lying, the drop guard's snapshot fix.
  **Not proven either way:** whether his game later uploads a made piece that lies in his world as lost / wasted cargo
  (`otgc_put_wasted_baggages`; no run reached such a write; a made piece carries no mark the way structures carry the offline
  bit). Since the review fixes only gear from her kit is ever made, the same kind of piece his own fabrication makes.
* **Still open:** a piece of the save she picked up far from him (no session id) stays a prop for him even though his world has
  the same piece where it lay (a move of his piece from its pick-up place is not done); her cargo (not gear) is never made.

### Hand-over (round 43, M9 G69)

One of the host's pieces carried by the guest. The trigger is G68's pick-up request (her prop of his piece lying on the
ground; today the debug op `world_cargo 2`, a native pad trigger is open): the host's table asks the hand-over
(`wcargo::SetGrantHandler`), which grants only **order cargo** (`handover_rules.hpp` `KindOf` / `DecideGrant`: an order id, a
delivery case, not story cargo, not Personal) lying on the ground in his world, to a guest whose scene CAPS says
`kCap2Handover` (4; the host's caps2 is `0x7` with the Hey relay and world cargo, `0xF` with the delivery since G67). Code: `native/mod/handover.{hpp,cpp}`
(from player_sync's tick, after `wcargo::Tick`), the pure part `handover_rules.hpp` (`st_handover_rules_tests`, 175 checks),
BAG1 types 4 HAND (28 B, host to guest) and 5 PROXY (32 B, guest to host) on world_cargo's link channel 6. session.ini
`handover=0|1` (default 1; `[config] handover=N`; the launcher does not write it). Off unless `host_save=1`, a co-op role and
world cargo on; the guest only on redirected saves (`automation::SavesRedirected`).

* **The never-lose scheme**: the mod never deletes, moves or makes a piece of the host's. His piece stays on the ground where
  it lies in his world; the hand-over changes only the table's owner (the guest) and gives her a proxy in her sandbox. A crash,
  a link drop or a save on his side at any moment keeps his piece exactly once in his world, so his next save has it once.
  His census marks it `granted to the guest`; her prop of it is removed while she carries the proxy (`PropFor` `carried`).
* **Her proxy**: the game's own `CreateAndAddBaggageToPlayer` (`guestkit::GiveToSam`, the byte-checked dev_give path) with his
  NameCode; the new slot is the highest held slot of that NameCode not on her Sam before; its contents life `+0x34` and
  coating `+0x30` then set to his piece's (the game's getters `0x142CD1F90` / `0x142CD1FE0` byte-checked first; else the
  proxy keeps the game's default condition, logged). Her census names it with his piece's sid (the table binds it, nothing
  drawn twice); partner_gear draws it on her partner body on his screen like any carried piece (the game's own model). Her
  own pack stays hers: the proxy is never her kit (guest_kit skips it) and G50's strip keeps it (`a granted proxy of the
  host's piece (G69)`); when the grant ends the hand-over deletes it.
* **The grant ends** on: the link going (or the partner no longer saying kCap2Handover), her world loaded again (her death's
  reload, a follow load: the proxy goes with her world), his own pick-up of the piece, her proxy gone from her world, no proxy
  made within 12 s (4 tries), the session's end, a revoke from his table. Her proxy is deleted with the game's `DeleteBaggage`
  (`cargostrip::ProxyDelete`): `[hand] guest: proxy of the host's piece sid 1 (NameCode 0x2A49BC9E, her slot #34): removed
  from her world with the game's DeleteBaggage (the link went ...)`. The host's hold logs the return **exactly once**
  (`Holds::GiveBack` returns true only the first time) with a count of that NameCode in his world: `[hand] host: piece sid 1
  (NameCode 0x2A49BC9E) returned to the host (the link went): exactly once (this hand-over's return 1 of 1, 1 in all); ...
  his piece lies where it lay; in his world: 1 piece(s) of that NameCode (0 on his Sam, 1 on the ground, 0 elsewhere)`.
* **Her drop, pick-up, delivery**: her proxy's state goes back to the host (PROXY made, failed, gone, removed, dropped,
  picked up, left with her world); a drop or pick-up of the proxy in her world is logged on both sides and the grant stays;
  gone (delivered, disposed, lost) ends the grant and his piece is his again where it lies. The proxy has no order id, so a
  terminal does not take it as his order (G67's DLV1 is the delivery path).
* **Native UI only**: one line in each game's own info log (`nativeui::Post`) at the hand-over ("The host handed you the
  cargo" / "The guest carries your cargo", the partner's name when the link has it) and at the return ("The cargo went back
  to the host" / "The guest no longer carries your cargo"). No banner, no pin, no marker.
* **Not done**: his piece still lies visible in his world while she carries the proxy (hiding it needs the entity's RE; it is
  his and stays his); no native pad trigger for her pick-up of a prop and no dedicated give action (needs the user's choice);
  equipment, materials and story cargo are not proxied (needs the user's choice: her use of a proxy kit item spends nothing of
  his); a death reload and two PCs not run.

### Deliveries (round 43, M9 G67 + G74)

The guest delivers a piece of the host's order cargo that she carries as a G69 proxy; his order completes in HIS world, through
his game's own delivery path, exactly once per delivery id. Code: `native/mod/delivery.{hpp,cpp}` (from player_sync's tick, after
`handover::Tick`), the pure part `delivery_rules.hpp` (`st_delivery_rules_tests`, 125 checks: the gate, the wire, the host's
decision, the ledger, her pending requests, the watch), BAG1 types 6 DLV1 request (32 B, guest to host) and 7 answer (28 B) on
world cargo's link channel 6 (`wcargo::SetDeliveryHandler`). session.ini `delivery=0|1` (default 1; `[config] delivery=N`); off
unless `host_save=1`, a co-op role and the hand-over on; the scene CAPS bit `kCap2Delivery` (8; caps2 `0xF` with the Hey relay,
world cargo and the hand-over): to an older build nothing is sent (`[dlv] guest: ...: the host's game does not take the
delivery (scene CAPS without kCap2Delivery: an older build ...`). 10 byte checks (`kSites`): the evaluation, the terminal's request builder, its point filter, the post, the request
reset, the result screen's order success (two modes), the leave's two list resets and its deletion of the pieces taken; any
failure: `[dlv] <role>: <name> (0x..) byte check FAILED: delivery OFF`.

* **Her side**: a detour on the game's delivery evaluation `0x1433B28E0` (guest only; every read and write under `__try`) takes
  each order entry holding one of her proxies out of the delivery (+0x40 / +0x44 cleared): nothing of it is consumed and her
  sandbox's order does not complete; her other deliveries go through. Her game then asks the host's with a delivery id of hers
  (piece sid, NameCode, her point, the condition) and one line in her own info log ("<host>'s game delivers this cargo"); her
  resends count link time only (`[dlv] guest: ... asked of the host's game`, `... already waits for the host`).
* **His check** (`dlvrules::DecideDelivery`): his ledger first (a delivery id answered before is answered again from its record:
  `again (her try N): answered from his ledger, NOT run again`), then his G69 hold of that sid carried by her, the same NameCode,
  his order running, his piece where he put it, the order's destination point (`not at a terminal` when it has none: Order 2's
  morphine and Order 6 at the story pack's points are taken by a scene of their own). He answers `accepted` at once.
* **His delivery**: the terminal's own request builder `0x1433BD3B0` at the order's point with his piece, every other order's entry
  taken out, the evaluation `0x1433B28E0` (marks the piece delivered, completes the order) and the post `0x1433B5ED0`, the reset
  `0x1428BA220`. His piece must be the order entry's only piece: other pieces of his in it refuse it `wants more` (a dev request on
  a sandboxed hidden-run host selects them too: they are delivered with hers); pieces of that order elsewhere in his world refuse
  it `cargo elsewhere` (the order's completion deletes every piece of the order). It waits while his own game holds a delivery
  open (`waits: his game holds a delivery of its own open`).
* **The terminal's end**: the evaluation leaves the delivery open in the mission system's lists (MS+0x81520 the completed orders,
  +0x81530, +0x81540 the orders whose cargo is to be deleted), and the save processor `0x14341C350` drops every save while any is
  not empty (`0x1434204B0`; found in run `20261205-005437`: every save `not issued: the game's processor dropped it`). So the host
  ends it the way the terminal does: the result screen's order success `0x1433B79D0` (`0x1433B8C80` in the other mode; its
  success event runs in the mission system's own update), the leave's resets `0x1433A1760` / `0x1433A1500`, and, once the
  order's completion queued its cargo, the leave's deletion `0x1433B55E0` (never while an undelivered piece of the order is in
  his world: `the terminal's leave NOT run: N piece(s) of his order not delivered would be deleted by it`).
  `[dlv] host: delivery #ID: ended as the terminal ends one: run; ...`, `the terminal's leave run 0.0 s after the delivery (his
  order's taken pieces deleted, the order's cargo queue emptied); the lists now: counts 1 0 0 0 0 0`.
* **The answer**: `completed` when his order's state says so (`his order 60 (...) is COMPLETED in his world`), else `delivered`
  after 20 s; his hold ends exactly once (`[hand] host: ... the hand-over ends exactly once: her delivery took it`, nothing goes
  back); her proxy is deleted with the game's DeleteBaggage on the final answer. A refusal or a failure leaves both worlds
  unchanged and her proxy on her (one line in her info log with the reason).
* **Never lost, never twice**: the mod never deletes or makes his piece; only his game's delivery consumes it, after his ledger
  recorded the id; a resend is answered from the ledger; his hold of the piece ends at the delivery, so a new id for it is
  refused. A link drop before his answer: she asks again when the link is back. Not run: a link drop mid-delivery, a crash
  between his delivery and her answer (the ledger is in memory; by then the piece has left his hold, so a resend is refused).
* **The save**: his real save changes only through the game's delivery and success path (the sanctioned effect (a)); his
  game made its own quick save right after the order's completion in the proof run; his next save carries it and her next
  follow load brings it.
* **G74**: after his final answer, one line in each game's own info log: "<guest> delivered the cargo for <host>'s order"
  (`nativeui::Post`; the hidden runs have no names: "The guest delivered the cargo for the host's order"). The mod writes no grade
  field. Skipped (native-UI rule): the RES1 summary box, the co-op result banner, any delivery banner.
* **Review fixes (round 43)**: (1) a dev request (`delivery 1` / `2`, `kReqDev`) runs on his game only where his own dev requests
  would (vehicle_share's rule: `dev::HostRefusesGuestDev()` gives no reason and `automation::SavesRedirected()`); otherwise it is
  refused before anything else with the final `dev_on_real_save` (never retried; his world unchanged, her proxy kept, her one
  refusal line): a guest with `dev_tools=1` cannot complete his real order or take his real piece from anywhere. (2) A real
  request names her terminal's point and her entry's order; his game refuses another point than his order's delivery point
  (`wrong_point`, dev requests name the order's own point and are not checked) and another order than his piece's
  (`wrong_order`), both final. Her detour now takes an entry out only when the entry's order key (+0) is her proxy's order
  (`dlvrules::EntryActFor`) and sends that order; a proxy in another order's entry (her own sandbox order) is only deselected
  there (`sat in another order's entry ... only deselected`), so that order keeps its own delivery. A faulting filter skips the
  evaluation while she carries a proxy. The new whys are appended to the answer's wire (`kWhyLast`); an older guest drops such
  an answer as bad and gives up after 120 s (her proxy kept). (3) Her real terminal path: his HAND now carries his piece's
  cargo slot of its order (the cargo id at DSBaggage2 `+0x18` is the order id with the slot in bits 48..53; `handrules::
  CargoSlotOf` / `CargoIdOf`; the old pad byte, an older guest ignores it) and, with the delivery on and only in her sandbox,
  her made proxy becomes that cargo (`+0xB0` the order key, `+0x18` the cargo id; skipped when another piece of her world is that
  cargo): `[hand] guest: proxy of piece sid N (her slot #n): made his order 60's cargo slot 5 in her sandbox (order key 0 -> 60,
  cargo id 0xFFFFFE0000000044 -> 0x500000000003C, +0xC0 0)`. Her terminal's own builder `0x1433BD3B0` then lists it in her
  order's entry (it matches an order's cargo by `+0xB0` and `+0x18`, RE'd this round), her evaluation reaches the detour, the
  detour takes the entry out and asks his game. G50's strip and G62's kit pass know a proxy by its slot and NameCode
  (`handover::IsProxy`), not by its order, so they keep it; the G41 lock still refuses her main / sub order successes. Proof
  `20261205-042007-two-games-delivery` PASS (strict: `COMPLETED in his world`, `answered completed`, his status `1 completed, 0
  delivered`, her `the host's game completed`; her order 60 `not completed` in her world after his completion until his save is
  loaded, then state 4 in both; no guest-lock refusal; no refusal answered). Not run: the `dev_on_real_save`, `wrong_point` and
  `wrong_order` refusals (unit-tested, st_delivery_rules_tests 154 checks; st_handover_rules_tests 194).
* **Debug action** `delivery` (docs/debug-actions.md): 0 status (with the mission system's lists), 1 her request without a
  terminal (dev), 2 her own terminal path for her proxy (dev, her sandbox), 3 an order's point and state (`3 0`: every running
  order), 4 her last request again with the same id.
* **Proof**: `20261205-010608-two-games-delivery` PASS (story point 13, Order 5 'Rare Metal Delivery', point 105): his rare metal
  put down and handed to her, her dev request, his game delivers it (his 5 carried ones joined: a dev request; the entry is a
  partial one), order 60 completed in his world, the game's own quick save and his forced autosave both written, the G74 lines,
  the resend answered from his ledger, his world and hers 0 rare metals, loaded with her following: still completed; host saves
  unchanged, 0 game-server writes, the Steam stats guard on. `20261205-010822-probe-delivery-orders` PASS: the story pack's
  orders, kinds and points.
* **Not done**: the terminal UI and the pad not driven (her terminal path reaches the detour since the review fix, through the dev
  op `delivery 2`, which runs her game's own builder and evaluation; the game's menu around them is not driven); the old proxy
  id's entry in the baggage manager's cargo-id lookup (`+0x46D340`, filled lazily) may stay after the retag (a temporary id,
  `0xFFFFFE...`; not seen to matter); a real request for a one-piece order at a terminal
  point; one DLV1 per piece (no grouping; the hand-over holds up to 4). Standard orders she takes herself complete only in her
  sandbox (refused by the guest lock for her main and sub orders); crediting the host for them, likes, grades and connection
  credit: needs the user's choice (HOST PAYS).

### The delivery's Likes (round 50, r14; Discord "Host does not appear to get receipt for Likes received from a Guest delivery submission")

When her terminal delivers his order cargo (above), his game completes the order in HIS world: the order completion
0x143348F70 (wrapper 0x143348EE0) adds the Likes it computes (the evaluation's sum 0x1433AAF50 plus the bonus) through the like
add 0x142E12C80 -> 0x142E131E0 with flags 0: **counted, but silently** (no info-log line, no like pop). The result record
(0x1432684B0, 0x238 bytes: +0x80 the bonus, +0x88 the evaluation) is pushed to the results manager ([UISystem 0x147C00128]
+0x288, getter 0x143241290, push 0x143245CB0) and waits there for his next result screen. Probe
`20261213-213528-two-games-delivery`: 592 Likes awarded (the record 592, bonus 64; his counter 1087 -> 1679).

* **delivery_likes_show** (both games, default 1, run `20261213-214513-two-games-delivery-likes`): his game reads the counter and
  the result list around the completion (both byte-checked: `[dlv] host: delivery #X: his game's completion awarded N like(s)
  ...`), shows the count with the game's own like pop (like_relay's pop path) and puts it in the G74 line ("<guest> delivered the
  cargo for <host>'s order: N Likes"). Her game gets a receipt: a LIKE (SCN1 type 12) with the delivery flag (4; up to 60000,
  CAPS3 kCap3DeliveryLikes 0x1000), shown with her like pop and one native line through the shared limit ("<host>'s game
  counted N Like(s) for your delivery"). Nothing is added to her counter (her sandbox).
* **Not done**: case B, a standard order she accepts and completes in her own sandbox crediting the host
  (`delivery_likes_credit`, CRD1 on BAG1 type 16): only the key exists (docs/open-work.md). The result record stays in his
  results list until his next result screen (the game's own; not cleared by the mod).

### Lost cargo: her pick-up holds his piece (round 50, r14; Discord "Guest picking up Lost Cargo is not synced on world pickup")

Before: her pick-up of her copy of a piece both worlds have (lost cargo, a case, a material: a "twin") was a her-copy claim the
table refused (the hand-over grants only his order cargo), so his piece stayed on his ground, visible and pickable: two players
each had the piece. With **lost_take=1** (both games, CAPS3 kCap3LostTake 0x400, default 1 since 2026-12-14, the user's decision; runs
`20261213-221453-two-games-lost-take` and `20261214-005242-two-games-lost-take` PASS):

* The host's table sees her pick-up (`her_copy_taken`). His piece: the table's slot, else a scan of his whole baggage array for
  that NameCode at the place (her pick-up far from him: his census lists only the nearest 24 within 120 m). Not held: his order
  cargo by HIS piece's order key (the hand-over's rules), a body bag, bomb or living cargo, his piece not on his ground. Since r22 a
  key that is the package's own cargo id (bit 61, his game's lost-package order) is not order cargo: see "A lost package beside his
  cargo menu (r22)".
* Held: hidden where it lies (the follow's checked entity getter 0x142C55090 and SetVisible, again every 2 s), owner the guest
  in the table, left out of his census (no prop of it for her), nothing deleted or moved. His detour on the baggage can-move
  check 0x142CD2390 (mule_theft's checked site, installed on the host too) refuses any move list naming a held piece with the
  game's own refusal (reason 3): the game asks it every frame while his Sam is near the piece, so no pick-up goes through.
  r14 fixer: the detour reads the move list with fault-free mem::Rd / mem::Read and stores the reason with WriteProcessMemory
  (the hard rule: DS's VEH crash reporter fires on a first-chance access violation even when SEH catches it).
* Her answer: BAG1 type 14 PICKED (held, not his, refused, released); her game logs it and her piece's order key (+0xB0)
  before her pick-up, at the answer and 5 s later. **Her copy gains an order key at the pick-up** (0x2000000000xxxxxx in the
  run: her game's own dynamic lost-cargo order), which is why the decision reads HIS piece's key.
* She puts it down: his piece is moved to her piece's place with the game's baggage setter and shown (read back 0.00 m); from
  then on it is #36's moved piece (his pick-up of it asks her game to delete hers: TAKE). He picks it up anyway (the refusal
  did not apply): the hold ends and TAKE deletes her copy. Her copy leaves her Sam some other way (stored): shown again where
  it lay; delivered in her sandbox: his game delivers his held piece (r16 B3, `delivery_lost=3`; r15's mode 2 deleted it). Her world loaded again: re-checked
  on her next CARRY (r15). r15 review: the link went: kept hidden (his pick-up still refused) and re-checked on her first CARRY
  after the link is back, released after 5 minutes without it; his world loaded again: his piece found again where it lay and
  held again (re-checked on her next CARRY), 'released' when it is not found within 60 s.
* `world_cargo 7 [NameCode] [m]` (the host, dev tools): his Sam next to a held piece, facing it, with the count of pieces of
  that NameCode lying there.
* **r15 (B1): on by default, her CARRY, the re-check, the case fix** (runs `20261214-115201-two-games-lost-take` and
  `20261214-115631-two-games-cargo-follow` PASS, docs/hidden-testing.md "r15: lost_take on by default"; the scenarios use the
  launcher's Local test files with no ini lines):
  * **The case fix**: r14 refused every list item case but 0 as a "hazard", so materials (case 9), liquids, weapon cases,
    equipment, ladders, delicate cargo and toxic gas (case 18) were never held: her pick-up of them left his piece on his
    ground (the Discord report "player 2 drops things but player one can't pick it up"). Now only story cargo is refused
    (`cargorules::StoryOf` of HIS list item's case +0x3B and contents +0x3C: a body bag case 6, living cargo case 16, a bomb
    contents 3), read from his list item with fault-free reads.
  * **CARRY (BAG1 type 17, CAPS3 kCap3CargoCarry 0x8000; kCap3Known 0xBFFF, 0x4000 stays reserved for orders2)**: her game
    sends every piece in her holders once a second (re-read every 250 ms; at once after her pick-up's held answer): slot,
    session id, NameCode, where (her back, her hands, her hips / equipped, one of her vehicles, one of her carriers), condition
    and flags (held for her, the hand-over's proxy, hers), with her world serial and world epoch; held-for-her pieces first, at
    most 64 (`complete` when all fit). The host decides each hold from it (`lostrules::HerFrom`): held while a fresh CARRY lists
    it (her census' kHeld list holds only 4 pieces and its memo 64 entries, so a 5th carried piece or a long walk used to end a
    hold and show a duplicate), dropped when her census shows it lying after the CARRY, missing only when a complete CARRY lacks
    it for the grace, unknown (the hold stays) when her CARRY is more than 5 s old. A piece of hers in her own vehicle or on
    her carrier stays listed (vehicle 4; the carrier code 5 is never produced yet: the vehicle and cart carrier types are not
    known, each non-Sam carrier type is logged once to learn them). An older guest (no kCap3CargoCarry): her census as in r14.
  * **The world epoch re-check**: her game counts every world-ready rising edge (a reload, a native retry, a Knot Space return,
    a private room exit, a pull) as her world epoch; a change of her epoch or world serial no longer releases a hold by itself.
    The host marks every open hold for a re-check and decides on her first CARRY after the change: kept when it still lists the
    piece held for her (the same slot, else any held item of that NameCode: after a reload her slots start over), else shown
    again where it lay. Her game forgets only the remembered held pick-ups her holders no longer carry. `world_cargo 9` (the
    guest, dev tools) raises her epoch without a reload for the run.
  * **Smaller fixes**: up to 32 holds (was 8); her game forgets a remembered held pick-up when the host answers "released";
    the host's world loaded again keeps a hold whose slot still holds that piece where it lay (his world counter also moves
    when he offers his newest save without a reload) and looks for the others again where they lay (r15 review: it used to
    send "released" and show his piece while she still carried hers); the guest's kit and saved pack never list a held piece; her census lists her
    on-Sam pieces already held last for its kHeld picks, so a new pick-up is always seen; the CAPS3 frame the host sends a
    second (and later) guest has kCap3CargoCarry and the bits above it cleared (`players::MaskCaps3ForLaterGuest`: the holds
    and CARRY are the first guest's only).
  * **Her sandbox delivery of a held copy** (a terminal, a postbox): r16 B3 (`delivery_lost=3`, default) has his game deliver
    his held piece (his own lost-cargo order, his Likes; "Deliveries (r16, B3)"); r15 B3's mode 2 deleted it; a piece made
    from server data is shown again instead. Before r15 his piece was shown again.
* **Not done**: his game still draws the held piece's floating "Lost Cargo" label (the run's screenshot B); her pick-up from a
  MULE post or locker (her reload with a hold open is r15's re-check; type 15 stays reserved); online lost cargo on two accounts (each game
  reads its own wasted cargo: many of her pieces may not exist in his world: PICKED "not his"); what her game's dynamic
  lost-cargo order credits.
* **r16: her held cargo across a load** (B1, `cargo_hold_keep`, the guest, default 1; the Discord report "Fragile's screen
  sometimes goes black, and she gets teleported back behind Sam ... the lost cargo on Fragile's back disappears"). The black
  screen and teleport were her game loading the host's newest save (her story follow, her Retry, a Game Over, a rejoin): her
  new world has no held copy (her saved pack never lists one, on purpose) and r15's re-check then showed his piece again. Now
  (`lostrules::KeepPlan` / `KeepMatch` / `KeepNext`, `st_lost_take_rules_tests`):
  * A memo per remembered held pick-up, read at 1 Hz while she carries it: its cargo id (+0x18: a dynamic lost-cargo piece has
    bit 61), contents (+0x34), coating (+0x30), a material's amount (+0x100) and her pick-up place (the follow's track or
    origin).
  * Her world serial changes (a real load; an epoch edge without a load keeps r15's behaviour): every held pick-up not dropped
    or gone before the load goes on the keep list (`[wcargo] guest: keep: her world was loaded again (world serial S, epoch E):
    n held piece(s) to take back (...), m skipped (...)`), her remembered pick-ups start over. Her CARRY waits until the list is
    done (45 s at most: `kKeepMaxMs`), so the host's re-check sees the restored pieces.
  * Once her world's passes are over (`cargostrip::PassSettled`, the kit's after-load pass, the saved pack's restore): one scan
    of her baggage array for twins, lying or in the cargo menu's ground column (+0x80 0xC); the same lost-cargo id first, else
    the nearest piece of that NameCode within 1.5 m of her pick-up place. The twin is taken onto her Sam with the game's
    AddBaggageToPlayerByGameActorId (thunk 0x142CD1360, body 0x142CD6400; dev_tools' checked bytes; `guestkit::TakeToSam`), at
    any distance (`... re-taken (her twin slot #j, cargo id 0x..., d m from her PICK place, at D m) onto her Sam ... order key
    +0xB0 0x...`). Not on her Sam within 10 s, or no twin: a fresh copy (`guestkit::GiveToSam`, CreateAndAddBaggageToPlayer;
    `given back: ...`) and the twin hidden in her world (refused by her can-move detour when `cargo_story_lock` is on). A twin
    in the cargo menu's ground column waits.
  * Restored: its contents, coating and amount written back, shown on her Sam (SetVisible true; the visibility is not
    readable), remembered again as a held pick-up at its new slot (the host's re-check follows the new slot: `her copy is her
    slot #j now (was #i): the hold follows it`). Then `keep: her world serial S: n of m held piece(s) back on her Sam (t
    re-taken, g given), f not (...)` and her CARRY goes at once. A piece not back: the host shows his again where it lay (r15)
    and her info log reads `<host>'s save loaded: the cargo you carried is back where you found it` (nativeui::PostFrom).
  * The host ends a hold ('released') while a piece waits: it is not taken back; one already restored is deleted from her
    sandbox only while that slot still holds it, undelivered, on her Sam (never two). The guest kit's remove loops skip held
    slots (`kitrules::HeldSlot`).
  * r16 fixer (the round's review; `st_lost_take_rules_tests`): a 'released' names her restored piece by the host's session
    id with the NameCode, not only by her slot (`lostrules::ReleasedNames`: his 'released' after a reload of HIS world carries
    her slot from before her own load); the keep runs only for a host whose CAPS3 said kCap3CargoCarry this session (a v1.0.10
    host with `lost_take=1` by hand has no CARRY re-check: `keep: ...: no keep: the host's build has no CARRY re-check`); a take
    or give the game ran after the keep stopped waiting for it (a far twin landing after the switch to the give, a give after
    the 15 s / 45 s fail or after 'released') is watched 60 s past the keep's cap (`KeepLateNext`): adopted as the restored
    piece, or deleted from her sandbox when the hold ended or the entry has its copy already (`its twin / fresh copy landed on
    her Sam late ...`); her array scan keeps only candidates a waiting entry can use (`KeepCandWanted`: the same lost id
    anywhere, or the NameCode within 1.5 m of her pick-up place), so its cap of 128 is never spent on far pieces of a common
    NameCode; a refused twin's refusal is tied to its cargo id and ends when the twin leaves that slot (a reused slot is never
    refused); no baggage call while a cutscene plays in her game (the game's stop gates): the keep waits and its cap moves on by
    the cutscene's time, at most 3 minutes (`KeepCutShift`); a re-taken twin's lost-cargo order is made only with the delivery
    feature on (`delivery::LostOrderMake` checks it).
  * `world_cargo 16` (the guest): the keep's status, read only. Run: docs/hidden-testing.md "r16".

### Two players at terminals (v1.5.3, split screen report: `cutscene_terminal_free`)

To the game a terminal's and a delivery's short scenes are cutscenes (kind 1, the root zero for up to 22 s, then a cut-in
root). The hold (docs/real-partner-body.md section 44) blocked the guest's whole input for each of them, up to
`cutscene_hold_max_s`: she could not move while the host delivered, and her own terminal or delivery screen froze when he
opened his (report logs: her terminal at 1068.4, `guest held` at 1073.8, released after 43.5 s). The host is never held, so
only she saw it.

* **`cutscene_terminal_free=1`** (default; read by the guest only, no wire change): his cutscene never holds her while its
  last known root is a generic cut-in, or while no root is known yet and he was seen at a terminal during it
  (`scenerules::OwnCutin`); and she is never held while she is at a terminal herself. The banner line stays.
* A story root and a movie hold her as before (the lift to and from the private room only with `cut_room_own=0`); a story cutscene that starts while
  she is at her terminal holds her once she leaves it. `0`: every cutscene of his holds her, as before.
* Lines: `[config] cutscene_terminal_free=1`, `[scene] host cutscene kind 1 (...): banner only (the host's own terminal or
  delivery)` / `(at a terminal here)`. Tests: `TestHoldTerminal` in `tests/scene_rules_tests.cpp`. Not run in game.

### More than four pick-ups on the host's back (v1.5.3, split screen report: `cargo_pick_newest`)

His census names at most `kMaxHeld` (4) pieces he picked up, and took the first four by slot. With four such pieces already on
his back a new pick-up was never named: her follow never hid her copy, and she could take it too (report: his pieces #36-#39
filled the list; #46, #47 and #48 were picked up by both players).

* **`cargo_pick_newest=1`** (default; read by the host only, no wire change, the limit stays 4): pick-ups named in fewer than 3
  sent censuses go first (the earliest first), then the newest (`wcargorules::HeldOrder`). A piece no longer named stays
  hidden in her world (a parked follow without news stays parked) until he puts it down. All are named again after a new link
  or a reload of her world. `0`: the first four by slot, as before.
* Test: `TestHeldOrder` in `tests/world_cargo_rules_tests.cpp`. Not run in game.

### A postbox order that did not count (v1.5.3, split screen report: cause not proven, logging added)

Order 6 (sub, id 65) wants a PCC equipped at the waystation west of Capital Knot City, then a postbox at the marked site: the
marker at (590, 1219), radius 8 m. The game data shows its script has an "in the construction area" and a "PCC part done" fact
and trigger spheres near the site; its logic is not decoded.

* Report: her postbox was built with her about 4 m from the marker, but the host's own Sam was about 15 m away (his position
  5 s later); his own postbox was built with him about 16 m from the marker. Both posted 'structure created' and 'level
  reached' in his world, nothing was dropped there.
* Likely (not proven): the order looks at the host's own Sam in the area, so her build does not count while he stands outside,
  and his own was outside the site. Another possibility: his world's PCC part was not done.
* Added: `[world] host: hid N at (x, y, z), our Sam at (x, y, z), D m apart` for each new build. Nothing else changed.

### Deliverable notices (round 50, r14; Discord "Entering a Prepper's region should highlight available deliverables on both players")

The game's own highlight is the carrier's: in the destination's area the cargo on Sam's back is outlined (probe
`20261213-222623-probe-deliverable-hud`: a teleport into point 105's area raises it; at another facility nothing). The cargo
exists once, so the partner's game has nothing to outline (her copies of his order cargo are stripped, G50). With
**deliverable_notice=1** (both games, default 1, run `20261213-223857-two-games-deliverable`): each game, 1 Hz, takes the orders
the OTHER player carries cargo for (the guest: the host's ORD1 piece list; the host: the holds whose proxy she carries), finds
each order's delivery point in its own world (the resource's destination, a DSDeliveryPointInfoResource: +0x80 its place; a
32-bit id is matched to a running order's full key, standard orders have bit 62 set) and, when its Sam arrives within 40 m (left
beyond 60 m), posts one native info-log line through the shared limit: the guest "<host> carries cargo for this facility:
<order> (N)", the host "<guest> carries your cargo for this facility: <order>". r14 fixer (`dlvrules::NoticeNotPosted`): a line
the shared limit refuses (all orders share the source `dlv-notice`, one line per 10 s) is tried again on the next 1 Hz tick while
this Sam is still within 40 m, so a second order for the same facility posts 10 s after the first instead of never (logged once
per arrival).

* **Not done**: starting his sub / standard orders in her world so her proxy gets the game's own outline (needs the user's
  choice: docs/open-work.md); an order not running in this player's world gets no line; the radius is a plain distance, not the
  game's terminal-area test.

### Cargo she drops, picks up or loses (r15, B2: `cargo_drop`, `cargo_story_lock`, `guest_pack_clean`, `cargo_gone_delete`)

The tester's report (Discord: "player 2 drops things but player one cant pick it up"): before r15 the host made a real piece
for her drop only when it was gear from her kit or named one of his (sid), and only when it lay within 120 m of his Sam (her
census decided). Everything else stayed a see-through prop in his world. With **cargo_drop=1** (both games, CAPS3
kCap3CargoDrop 0x10000; `native/mod/cargo_drop_rules.hpp`, `st_cargo_drop_rules_tests`) her game says what happened instead:

* **Her side (the guest, 4 Hz, `DropGuestTick`)**: the pieces in her holders are tracked (her CARRY's read, `HerWhere`); the
  ground pieces within 8 m of her Sam (her census read) are re-read for her pick-ups. A carried piece that lands on her ground
  settles (0.05 m between two reads, or 3 s) and is sent as **DROP** (BAG1 18, 64 bytes: how: put down / thrown / unloaded /
  taken off a carrier / re-settled; place, rotation, case, contents, condition bytes, a material's amount, order key, the
  host's sid when it stands for one of his pieces). A ground piece that becomes carried is **PICK** (BAG1 13). A carried piece
  that leaves her holders without landing is **GONE** (BAG1 20: used up, destroyed, delivered in her sandbox, deleted by the mod,
  unknown). A piece of hers that his piece stands for and that is moved more than 2 m on the ground is DROP re-settled. Every
  message stays in an outbox (48, sent again every 2 s, given up after 180 s) until the host answers (PICKED 14 / DROPPED 19).
  Her reads freeze while her world is not steady (out of the world, a new world serial or epoch, the first 4 s, the order
  strip, the kit pass and the pack clean not over yet): the mod's own deletions and gives are never her drops.
* **His side (the host, the ledger)**: 192 entries by her slot and NameCode (r15 review: only a live hold and a make not yet
  answered are pinned; the oldest other one is evicted when it is full), with the answer kept so a resent message gets the same answer and a stale one (an older sequence
  number for that slot) is answered without acting. Her **DROP**: his held piece is moved there and shown (lost_take's hold
  ends); his piece already lying for that slot is put there again; a piece of his that her sid names is moved there with the
  game's baggage setter; anything else is MADE there with the game's CreateBaggage, at any distance; story cargo, the cargo of
  her own order (not relayed) and a piece that names one of his on his Sam are refused (a prop, as before). A made piece gets
  her contents life and coating (`ValueOf` over the list item's durations; the getters 0x142CD1F90 / 0x142CD1FE0 byte-checked)
  and a material gets her amount (+0x100, only when res_ledger's read site 0x142D10D74 matches); a moved piece's amount is only
  ever lowered. Her **PICK**: his piece is found (her slot's hold, her slot's give, the table by sid or by her slot, the far
  search) and held for her (lost_take's hold); his piece already on his Sam or in his vehicle, or held for another piece of
  hers, answers **his_first** (header byte `why`: 0 he had it first, 1 the ledger is full); her game deletes her copy and posts
  one native line "<host> picked that up first" (or "<host>'s world is tracking too many shared pieces"); a piece made for
  her drop that she takes back is deleted from his world (unmade); his order cargo goes through the hand-over's claim (since r22
  not a package whose key is its own cargo id, bit 61: held; "A lost package beside his cargo menu (r22)"); no piece
  of his there: hers only. Her **GONE**: his piece held for her is shown again where it lay, or, with **cargo_gone_delete=1**
  (default 0 since the r15 review) and a reason "used up" / "destroyed" (destroyed: worn to 1 % AND her slot gone), deleted
  (DeleteBaggage: the host pays; never a piece made from server data, +0x204 0x800000); delivered in her sandbox: his game
  delivers it with `delivery_lost=3` (r16 B3; deleted with 2); spent / unknown never delete.
* **r15 review fixes**: her game numbers PICK / DROP from one counter per game process (was per track, which restarted at 0
  when her world changed) and the host compares a sequence only with a message of the same process (the id's nonce), so a
  slot reused after her reload is decided again; a recorded "held" is repeated only while the hold exists; a held ledger
  entry ends when its hold ends (250 ms sweep); a full ledger never answers his_first when no piece of his exists (no piece is
  lost from both worlds); her PICK while the piece for her DROP is still being made marks it to be deleted when it arrives
  (answered "hers only", the DROP refused); a make in flight ends with the gives (her or his world loaded again: the DROP
  refused); a made piece takes her amount only up to his fresh piece's; the 256 nearest ground pieces are read (was the first
  256 in slot order); her CARRY reads each slot's list item and holder once (a per-slot memo; a late-game save keeps thousands
  of pieces in storages); the story lock acts only in a linked co-op session and never in her New Game Together opening; her
  PICK binds the table's piece of that NameCode within 1.5 m of where hers lay when her census already dropped her slot from
  the table entry (run 20261214-171320: his piece was on his Sam and the PICK was answered "hers only").
* **With an older guest** (no kCap3CargoDrop) her census decides as before (#36's 120 m rule). Under cargo_drop her census no
  longer claims, unmakes or moves anything (`HerCopyClaims`, GiveTick's new and lying loops, LostTick's census ground read are
  skipped; her lost hold's missing grace is 20 s).
* **cargo_story_lock=1** (the guest): mule_theft's one detour on the can-move check 0x142CD2390 asks world_cargo first; a move
  into her Sam's carrier of a list holding story cargo lying on her ground is refused (reason 3), one native line "Only <host>
  can carry this cargo", one line per piece and again only after 120 s (the game asks the check every frame its prompt could
  show: 1448 refusals by one piece in run 20261214-143346). Only a piece lying within 8 m of her Sam with an entity counts: a
  fresh piece the game adds to her Sam has none (run 20261214-143147 refused a dev give before that check).
* **guest_pack_clean=1** (the guest): at her first in-world load with no stored pack (guest_state answered, the host's CAPS3
  say kCap3CargoDrop; 20 s at most), her copy of his pack is deleted from her Sam (KitDelete; her kit, order / story cargo and
  held / proxied pieces kept), once. With a stored pack guest_state puts hers back instead.
* Debug: `world_cargo 0` logs the cargo drop line, `8` prints a material's amount, `11 <NameCode>` (the guest, dev tools)
  makes her next drop of that NameCode thrown (the stand-in for a real throw), `12` lists the ledger / her tracks.
* **Not built in r15**: the host's store guard on his own shared pieces and the guest's refusal of shared pieces into a vehicle,
  locker, post or MULE ("Cargo you share with <host> can't go in there yet": the line exists, nothing posts it);
  cargo_hold_keep (HOLDS, kCap3HoldKeep 0x20000 allocated, never set) and cargo_hold_order; GONE "spent by the resource ledger"
  is never detected (B3's); the census' centre pass. See docs/open-work.md "r15 cargo ledger".
* Server: no write. A made piece lying in his world is not reported as wasted cargo by the mod: the report (put_wasted) is
  only reached from the destroy handler for pieces with +0x204 0x100 / 0x200 or +0x20C 0x4000 and no order key (RE in
  docs/world-sync.md "Cargo she drops (r15 B2)"); the mod sets none of them and logs the flags of every piece it makes.

#### Menu drops (r16, B2: `cargo_menu_ground`, both games, default see docs/hidden-testing.md "r16")

The user's report ("if the guest drops cargo from the menu it doesnt let the host pick it up ... if it does fix it both!"):
the cargo menu's put-down (a single drop, drop all, from a case or an equipment slot) does not leave the piece loose. While
the menu is open the piece sits in the menu carrier set's **ground carrier** (`[[0x147BF5148] +0x90]`, carrier type 0xC:
the piece's +0x80 is 0xC, +0x90 its slot, whose +0 is 0xC, +0x21 2), and opening the menu also adopts every loose piece near
Sam into it; closing it releases them where they lie (RE: docs/world-sync.md "The cargo menu's ground carrier"). Every
world_cargo "on the ground" read wanted no holder, so in v1.0.11:

* her menu drop was "left her holders without a drop: GONE unknown": the host drew a prop he could not pick up (no DROP, no
  made piece), and a held lost piece she put down through the menu was shown again where it first lay (two pieces later);
* the host's menu drop was missing from his census while his menu stayed open (her copy not made yet);
* an open menu in either game turned a lying piece into "elsewhere": his menu adopting the piece made for her drop sent a TAKE
  that deleted hers; her menu adopting her copy of his piece read as her pick-up; her PICK of a piece his menu had adopted was
  answered his_first; his menu adopting his held piece ended the hold with "shown again" while she still carried hers.

With **cargo_menu_ground=1** (`cargorules::MenuGround`, `Lying`; world_cargo.cpp `MenuGroundOf` / `LyingOf`) such a piece
lies on the ground in every read: the census (an entity is not needed), `LiveWhereAt` (`WhereIn::menu_ground` → ground),
her copy's read (`HerRead`: not taken), the searches (`SearchHer`, `FindNew`, `FindHisAt`, `HisSameAt`, `CountAt`), the
ledger's `BagInfo::Ground`, the story lock's ground check, the keep's memo and twin scan, and `world_cargo 8` ("lying, in the
cargo menu's ground column"). So her menu drop is a DROP like a hand drop (the host makes or moves a real piece; his pad
pick-up TAKEs hers, which DeleteBaggage takes out of the carrier cleanly), his menu drop is in his census at once, and an
open menu changes nothing for the other game. The release frees a piece with no entity for a moment (+0x21 1, no holder,
entity index -1 until the game makes a new one): a piece seen in the column within the last 3 s still lies on the ground
while it has no entity (`MenuLyingAt`; run 20261217-115250 ended his held piece's hold with "shown again" at that moment).

The mod's **moves** of such a piece (the baggage setter 0x142CB2E00: her follow copy placed, his piece moved for her drop or
put again, his held piece moved to her drop) wait until the game releases it (`MenuWaitMove`: one line when the wait starts,
one when the piece left the column). The setter only writes the place: the piece would stay in the carrier and the release
would put it back where the menu keeps it. r16 fixer (the round's review): a move never goes ahead on a piece still in the
carrier (`cargorules::MenuWaitStep`): while the menu is open the wait lasts (one line after 10 min); with the menu closed for
60 s (a piece the game's overflow paths put there) the mod calls the game's own release of that carrier (0x142C4FFE0, the close
path's call: `... the game's release of that carrier (0x142C4FFE0) called (try 1 of 3)`), at most 3 times 10 s apart, and the
move goes once the piece is loose and has its entity again. Deletes and pick-ups by id are not deferred (DeleteBaggage's and
AddBaggageToPlayer's type-2 branches take the piece off its holder slot with the executor's own removal; static check), nor
are visibility changes (the periodic re-hide covers a release). Her DROP for a piece of his still in his menu's column waits
unanswered and pins the hold (`Hold::menu_wait_ms`); r16 fixer: his game keeps that DROP and runs it again every second until
the move goes (her outbox gives up after 180 s, his menu may stay open longer), then answers it (the status line's `DROPs
waiting for his menu: n`). A piece counts as in the menu's column only when its holder slot's carrier (slot +0x28) is the
menu's ground carrier itself (`cargorules::MenuGroundCarrier`; type 12 alone was not shown to be unique). With 0, as v1.0.11.
Both players need the new version for her menu drops. The open bit is `+0x11B8 & 0x02` of the menu carrier set (read with
mem::Rd; its global is checked through two of its callers' RIP targets).

R2-A ("Sam doesn't receive the delivery notification or any likes"): his pick-up of the piece moved for her drop logs his
piece's order key (+0xB0) at the pick-up and 3 s later (`give: his piece #n NameCode ...: order key +0xB0 0x...`): a
non-zero key is his game's own lost-cargo order on that piece, so his delivery of it should be his own (the notification and
likes his game's). Not proven at his terminal: no run delivered such a handed piece there (run 20261217-120004 shows only the
order key 0x200000000098EDAC after his pick-up). The Discord report's case (she hands the lost piece to him) is that path once
her menu drop is a DROP.

Debug (dev tools and redirected saves; the game's own carrier calls, byte-checked at Install): `world_cargo 13 [NameCode]`
the menu put-down of the newest such piece on this Sam, `14 [slot | NameCode]` the menu-open adoption of a piece lying within
4 m (on his held piece also the menu's own take onto his backpack 0x142D1A590, which the hold's can-move refusal answers 3),
`15` the menu-close release, `15 1` the game's own close path (its +0x11B8 bits 0x42 set; put back if it did not run). Each
logs the piece's +0x21 / +0x80 / +0x84 / +0x88 / slot +0 / +1 / place / entity / WorldReady / +0x11B8; the status line has
a "menu ground (r16)" part. Not proven: the real pad-driven menu (the ops call the game's own carrier functions; the menu UI is
not driven), the menu's own drop-all and a drop from a case or an equipment slot (the run's "drop all" is two single put-downs),
the menu's adoption radius, a vehicle unload through the menu.

#### Cargo menus and held pieces (r20, B1: `cargo_hold_menu`, both games, default see docs/hidden-testing.md "r20")

A tester's host log (v1.0.15): "The game is now crashing when I'm trying to grab story cargo in mule's postbox (I'm hosting)";
two crashes at ds.exe+0x3124365. Cause (docs/world-sync.md "The menu's snapshot and its rows"): a piece of his held for her lies
hidden within 4 m; his cargo menu takes it into its ground column; the first snapshot restore (one press of A on any piece) adds
its pieces again through the can-move check, the mod's refusal stops at the held one, and its menu row has no slot. "Story cargo"
and "MULE postbox" are where the tester stood: any cargo menu does it. Reproduced with the key off: run 20261221-201743-two-games-hold-menu-before,
the same address at the first press of A in the START menu's cargo screen.

* **A, the refusals** (`cargorules::MayRefuse`; H_LtCanMove, the guest's story lock through `CanMoveMayRefuse`): never under the
  game's force flag, never for a piece an open cargo menu took out of its slot. On foot and for the menu's direct take of a piece
  the refusal is as before.
* **B, the column** (detours on the list adoption 0x142CF51A0 and the single one 0x142CF5130): his held pieces (on the guest, her
  keep's hidden twin) are left out. A list longer than 0x101, or one that cannot be read, is passed on unchanged; A covers it.
* **C, the menu's state** (`MenuSignals`): up = +0x11B8 bit 0x80 or a cargo game state. The old test (bit 0x02) is set only as the
  menu ends. The 60 s release of the ground carrier (r16) needs both signals clear for the whole 60 s.
* **D, `Where::away`**: a loose piece with no entity. About a second after any cargo menu opens, every loose piece loses its
  entity, also 190 m away; until now that read as "he has it" and ended holds. `away` keeps a hold, never sends TAKE, never answers
  "his first", and does not count as seen lying. A delivered piece stays `other`. Her DROP for an `away` piece waits for the
  entity 10 s at most, then the place is written anyway (the entity is made there).
* **E, holds under a menu**: no held piece is shown, moved or deleted while his cargo menu is up or 0.5 s after. Her DROP and (r20
  review) her GONE of a held piece are kept by his game (`her DROP #n ... waits: his cargo menu is up`), up to 64 of each, run again
  every second and carried out after it; a GONE older than her newest pick-up or put-down of that slot is only noted. A lost job
  that ends without a delivery, five minutes without the link and her world's re-check wait for the close too. The one exception:
  his game's own delivery of the piece (delivery_lost=3) ends its hold at once, with nothing shown. At the close: on his Sam or in his vehicle is `took`; another carrier's
  slot is `took` only when the piece lay there as this menu opened and is in that slot at its close.
* **F, the last net** (detours on 0x143123980 and 0x14316BA80): a baggage row whose piece has no slot is hidden for that one call.
  It logs `a menu row's piece has NO slot`; if that line ever shows up, A and B missed a path.

Known limit from the real menu (first driven in r20; older than r20): while his menu is up his census is empty, so **her copies of
pieces he carried in and dropped leave her world** and are made again after it (with new session ids). See docs/open-work.md. The
two ways both players ended up with a package his menu listed are fixed in r22, next section.

#### A lost package beside his cargo menu (r22, no key of its own: part of `lost_take`, `cargo_drop` and `cargo_hold_menu`)

Two ways one lost package became one in each world, both seen in r20's logs (docs/hidden-testing.md "r22"). Everything is decided by
his game except G; no message and no CAPS bit is new.

* **A, his game's own order.** Any cargo menu of his gives every lost package within 4 m an order of its own (+0xB0 = the package's
  own cargo id +0x18, bit 61), and so does his first pick-up of one. The mod took any key for order cargo: her later pick-up was the
  hand-over's claim, refused (`not a kind the hand-over carries`). Now `lostrules::OrderBlocksHold`: a key with bit 61 that IS the
  piece's own cargo id is a lost package and is held like one without a key. A small order id, a bit-62 key, or a lost key of another
  piece is order cargo and claimed as before; story cargo is refused before the key is looked at. The order stays on the held piece,
  never removed or made again; delivery_lost=3 uses the order that is there (`has its lost-cargo order 0x... already`): one order,
  one completion.
* **B, her pick-up while his menu lists it.** In the menu a piece's place is in the menu's own space and his census is empty, so her
  PICK found nothing: "hers only". Now his loose pieces near him are remembered at every census with no menu up
  (`droprules::MenuMemory`: slot, NameCode, cargo id, place, session id; frozen while a menu is up), and her PICK finds the piece by
  its slot, by the session id her copy had (`Table::SidOfHers`: wherever her copy lies now, it may have rolled away), or by that
  place, if the slot still holds the same cargo id. Never for order cargo, which is answered as before. **It is held at once, not kept until the menu closes:** a PICK
  that waits would leave her copy counted as her own cargo meanwhile (her save, her drops), and its answer would need the same
  memory. Such a hold (`Hold::menu_new`) is neither hidden nor refused to him until the menu closed: he had it listed first, and a
  refusal in the menu is what crashed in r20. At the close: it lies there: hidden and refused from then on; he has it, or his menu
  put it into a carrier or delivered it: `took`, his first, TAKE asks her game to delete hers.
* **C, her PICK just after her census.** (Run 20261221-205901, no menu open.) Her census can drop her slot from the table a moment
  before her PICK arrives; if her copy had rolled more than 1.5 m from his, nothing was found. An entry keeps her last slot for three
  of her censuses (`Entry::her_last`). `Table::Rebind` gives a held piece its entry back after a menu, and `MenuRebind` every other
  remembered loose piece (not order cargo): a copy of hers more than 1.5 m from his is no twin by place, so his piece became a second
  entry after any menu and her next pick-up was "hers only".
* **D, he took it and she had put hers down meanwhile.** Her waiting DROP is answered "he has it", never made into a second piece,
  and TAKE looks at the place she put it. A DROP that comes while that TAKE is on its way is answered the same. Her DROP goes only
  once the piece has settled (up to 3 s), so TAKE can find hers more than 5 m from where it lay and be refused first: the give then
  stays `taken` for 15 s (`kTakeRefusedKeepMs`), and a DROP in that time is refused with a new TAKE at its place. A DROP or GONE also
  waits for the hold's own step when his menu used the package up (`HeldIsHisNow`).
* **E, his game deletes a held piece.** It deletes a loose lost package that has an order when he leaves the area, and one he had
  carried when he stays far away (state +0x21 = 9 first, the delete later: 9 counts as gone, `wcargorules::LiveState`). `released` then says so (header b = 2, `kPickedWhyGone`; older games ignore it) and her copy, the
  only one left, is never removed by her keep.
* **F.** A lost job needs a session id: a hold without one shows his piece again instead of keeping it hidden for good.
* **G, her game.** No copy is made for his piece at the place of her own unanswered PICK, or of a held pick-up he has not taken out of
  his census yet (run 20261221-203738: one was made 0.3 s after her pick-up).

His game decides, so a v1.0.18 host fixes A to F for an older guest too (E's note and G need her update); an older host keeps both
faults. Known limit: he takes the package in his menu while hers is already in a vehicle: her game refuses TAKE there, both have one.

### Deliveries (r15, B3: `delivery_group`, `delivery_lost`; the tester's "player 2 cant deliver the cargo")

What was wrong: a multi-piece order of his (most of them) was refused "wants more" whenever she carried only some of its
cargo, a piece he still carried or had left on his ground blocked it with no word on her screen, the hand-over took at most 4
of his pieces, and lost cargo the host held for her was delivered in her sandbox while his held piece came back (a duplicate).

- **One delivery per order** (`delivery_group=1`, default; CAPS3 `kCap3DeliveryGroup` 0x40000; first guest only, as every
  BAG1 message). Her terminal's evaluation detour (0x1433B28E0) decides per selected entry (delivery_rules.hpp `DecideEntry`):
  an entry holding any proxy of his is taken out WHOLE and sent as one DLV2 (BAG1 21: the order key, her point, her entry's
  flags, up to 32 pieces as sid / her slot / NameCode; sid 0 = her own kept copy of that cargo, F10). His game checks the order
  (`DecideGroup`: running, not completed, its delivery point is a terminal, her point is that point) and every piece of the
  order in his world (`DecideJoin`): each of her proxies must match a hold of his; a piece on his ground that is not hers, one
  held for her but not in her entry, or one in storage / a vehicle refuses "cargo elsewhere" (the order's completion deletes
  every piece of the order); pieces on his Sam join when his Sam is within 30 m of the order's delivery point (both at the
  terminal), else "carries the rest". Accepted: ONE terminal request (the builder 0x1433BD3B0 with her held pieces; his Sam's
  added by the builder and selected by the mod), the evaluation, the post, the terminal's own end and leave, as for one piece.
  Answer BAG1 22 (accepted / completed / refused / stale, the why, the Likes his game counted, the pieces taken). Completed:
  her proxies are removed (the hand-over's delete) and her own copies deleted (DeleteBaggage after a NameCode check).
- **Her lines** (native_ui PostFrom, the shared 10 s limit per source): a refusal says why ("<host> carries the rest of this
  order: deliver it together at the terminal", "<host>'s order needs all its cargo delivered together", "This order is
  delivered in a story scene: <host> delivers it", "Deliver this at the order's destination", "<host> isn't in the world
  right now", "<host>'s game did not take the delivery: you keep the cargo"); her first proxy of each order of his says
  "<host>'s order: deliver it at <destination>" (the part of the order's name after its last ": ").
- **Lost cargo** (`delivery_lost=2`; r16's default is 3, below): a lost-cargo twin the host holds for her (lost_take; her copy has her game's
  dynamic lost-cargo order, key 0x2000...) is left to her terminal: her sandbox delivers it as her game does, the detour notes
  each such piece the evaluation took (`wcargo::NoteSandboxDelivered`), so her GONE says "delivered in her sandbox" even when
  the post deleted the slot before her 250 ms read, and his game deletes his held piece (`GoneDecide(..., sandbox_lost)`;
  DeleteBaggage: the host pays): one delivery, no duplicate. A piece made from server data (+0x204 0x800000, another
  player's online lost cargo) is never delivered in her sandbox: the entry is taken out with "<host> delivers this lost
  cargo". 0: as before (a duplicate when his held piece is shown again). r16 B3's mode 3 (below) has his game deliver his
  held piece through his own dynamic order instead of deleting it.
- **Her own sandbox orders the guest lock would refuse** (`storylock::WouldRefuseSuccess`): the entry is deselected with
  "<host> leads the story: <host> delivers this order" instead of consuming her cargo and then refusing the success.
- **Always on** (F9 / F10 / F11 / F13): the proxy's order tag (+0xB0 / +0x18) is retried every second until it holds (another
  slot with that cargo id is cleared first unless it is on her Sam); the hand-over carries 32 pieces and 8 deliveries wait at
  once; she gives up only while "asking" (an accepted delivery is the host's to end); a "completed" for one she gave up still
  removes her proxy (DLV1 `remove_stale`, DLV2 `remove_late`); the host drops a job his game could not run in 120 s
  (answered failed: `job_timeout`, said to an older guest as `not_taken`); every read of game memory in delivery.cpp is
  mem::Rd and every write WriteProcessMemory (only the game's own calls run under __try).
- **Not built**: her own orders through his game (`guest_order_relay`, OREQ / OANS BAG1 23 / 24 and CAPS3 0x80000 allocated,
  never set): the design needs his game to accept an order it does not have; the shelf share and mirroring every order
  (`order_mirror_all`): she gets his order cargo from his ground (he puts it down for her). The Likes credit for lost cargo
  (CRD1, `delivery_likes_credit` stays 0): a lost-cargo completion credits the order's client through 0x142E12C80 or an
  online account through 0x142E12DE0; a host-side add has no client and the counter's add 0x142E07580 also writes the likes
  stat 0x1A. Standard orders whose key is past 32 bits (bit 62 keys) are not proxied (cargo_rules `OrderIdOf`).
- **Dev ops** (dev tools, redirected saves): `delivery 2 [sid]` runs her terminal path with every proxy of that order (as her
  terminal gives it her Sam's pieces); `delivery 5 <her slot | -1> [point]` runs it for one piece of hers (-1: her first
  held lost-cargo twin; the order's own point when none is given; the builder's mode 0 first, mode 1 when mode 0 makes no
  entry: a lost-cargo order is listed by mode 1 only, run 20261214-153639). The pad-driven terminal menu is not driven by
  the hidden runs: these ops call the same builder and evaluation (through the same detour).
- Runs: docs/hidden-testing.md "r15: guest delivery".

### Deliveries (r16, B3: `delivery_lost=3`; the Discord report "Sam doesn't receive the delivery notification or any likes")

What was wrong: with `delivery_lost=2` her sandbox delivered her held lost-cargo copy and his game DELETED his held piece:
nothing completed in his world, no Likes, no line; the only record was her throwaway sandbox (v1.0.10, mode 0: her sandbox
delivered and his piece stayed where it lay, two pieces, nothing for him).

- **Her side** (unchanged from mode 2): her terminal delivers her held copy in her sandbox (the detour notes it), her GONE says
  "delivered in her sandbox"; online lost cargo (+0x204 0x800000) is refused at her terminal ("<host> delivers this lost cargo").
- **His side** (world_cargo.cpp `OnGoneMsg` -> `GoneDecide(..., lost_job)` = `job`; delivery.cpp the lost job;
  delivery_rules.hpp "delivery_lost=3"): his game delivers HIS held piece.
  * The GONE queues a lost job (`dlvrules::LostQueue`: 8 wait, once per GONE id or hold, 120 s each from the GONE; one job at a
    time on the job slot DLV1 / DLV2 use). The hold is pinned while it waits (`Hold::job`: hidden, his pick-up refused; her
    CARRY no longer lists her delivered copy, but `StepOf` never shows or moves it; her world's re-check keeps it). Her GONE is
    acknowledged at once (`gone_noted`, "nothing of his to change": no wire change); a resent GONE is only noted.
  * The job waits while his world is not ready, a DLV job runs, or his game holds a terminal delivery of its own open
    (`ListsBusy`). It checks his piece (`LostPieceCheck`, mem::Rd: in use, that NameCode, not delivered, +0x204 0x400000 set,
    0x800000 and 0x2000000 clear, a lost-cargo id at +0x18, not type 600, no other order in +0xB0).
  * His lost-cargo order: with +0xB0 0, the game's own handler 0x1433AF510 (MS, piece, counted 0; byte-checked, under
    `gate::ScopeMirroring`, on the game thread outside the mission update) makes it, keyed by the piece's cargo id; read back
    +0xB0 == +0x18. It must run with a delivery point within 5 s (it ran at once with point 208 in the run). r16 fixer: the
    handler takes the mission system's SRW lock before it reads through the piece, so the piece is checked again with mem::Rd
    right before the call (item pointer readable, the same lost id, +0xB0 still 0), and a caught fault turns the call off for
    the session (a lock left held must never be taken a second time).
  * Her copy's contents condition (her newest CARRY) is written on his piece; then the terminal path at that point with the
    builder in mode 1 (`g_build_mode`), the evaluation, the post, Settle, with the hold's can-move refusal lifted for that piece
    around it (`wcargo::LtSuspendRefusal`; the counter around it stayed 0 -> 0: the terminal path never asked).
  * Taken (+0x204 0x80): the hold ends in the same call (`LtEnd` step `delivered`: nothing shown) and 'released' goes to her
    (her memo forgets the slot; B1's guarded delete leaves her delivered slot alone). Then RunJob's leave (`CleanStep`), his
    order's completion (or its removal from his registry: a dynamic lost order is gone 1.5 s later), the Likes his game counted
    (the counter's growth; the pop and her receipt with `delivery_likes_show`), one native line "<guest> delivered lost cargo for
    <host>: N Likes". Her receipt: "<host>'s game counted N Likes for your delivery". r16 fixer: a growth of more than 2000
    Likes (more than one lost piece earns: another batch of likes landed in those seconds) shows no count, no pop and no receipt
    (`dlvrules::LostLikesShown`; the line reads "<guest> delivered lost cargo for <host>").
  * Refused or failed before his game took the piece: his piece is shown again where it lay (never deleted), the hold ends,
    'released', one native line "<guest> delivered lost cargo in their game, but yours could not count it: it lies where it
    was". With his order made, he can pick it up and deliver it himself (0x1433AF510 with +0xB0 set makes no second order:
    static read, critique C17). A taken piece is never shown.
- **After a load (B1's keep)**: a re-taken lost twin without her lost-cargo order would not be listed by her terminal: with
  `delivery_lost=3` her game makes it in her sandbox (`delivery::LostOrderMake`; r16 fixer: only with the delivery feature on in
  her game, its byte checks ok). In the run the re-taken twin had its order
  already (the add-by-id runs the first pick-up's handler). A fresh copy given instead has no lost-cargo id: one line on her
  screen, "Put it down for <host> to deliver" (her DROP moves his held piece to her: R2-A).
- **Settle** on a dynamic lost order: the result screen's success 0x1433B79D0 / 0x1433B8C80 returns 0 ("NOT queued (the game
  refused it)"); the order still completes and the leave deletes his taken piece (the run).
- Status: `delivery 0` logs "status (r16 B3): ... lost jobs (host): started, delivered by his game, fell back (last why), orders
  made, waiting"; `world_cargo 0`'s cargo_drop part ends with "lost jobs (r16 B3, delivery_lost=3): queued, GONE(s) again, not
  queued; hold(s) delivered by his game". `delivery_lost` takes 0 / 2 / 3 (1 stays reserved).
- Works with a v1.0.11 guest (her GONE is unchanged on the wire). A v1.0.11 host with a new guest gets mode 2's delete.
- Runs: docs/hidden-testing.md "r16: lost cargo delivered by his game".

#### A lost job's leftovers (r23, v1.0.19; no key of its own: part of `delivery_lost=3`)

A tester's host (v1.0.17 and v1.0.18) crashed four times on the results screen after his own deliveries: once at ds.exe+0x3250844,
0.8 s after it opened, and three times at ds.exe+0x3409FEB, 7 to 55 s after, again after each restart from the save. How sure the cause is:

* **0x3250844: proven in a run.** The lost job above leaves a record of a freed order, and the next results screen crashes on it at that
  address, on the main thread, reading 0x74.
* **0x3409FEB: most likely the lost job too, not proven.** A run showed that the lost job leaves an empty closed route, and that the bad value
  read out of the tester's error.txt crashes at that address with the same call chain (planted by a dev op). The game's own code, run offline,
  makes such a value out of an empty closed route. The tester's logs fit (the first crashing game was continued from an autosave taken 10 s
  after a lost job). Not seen: the value growing in a running game, and which order the tester's bad entry belonged to.

A player's own lost-cargo delivery happens at a terminal: the terminal flow sets bit 0 of [0x147C0D6C0]+0x58
(0x14341F110), the completion 0x143348F70 then only marks the dynamic order (0x14334A18D: order+0x30 |= 0x80), and the flow's end
0x1434033B0 frees it after the results screen. The lost job runs with no terminal open, so the order is freed in the same update, and
two things keep pointing at it:

* **Its result record.** 0x143348F70 pushes it (0x143245CB0, called at 0x143349EA6) with a raw pointer to the order at +0x40. The freed
  order's description is 0, and the results page builder 0x143250150 reads description+0x74 without a check: ds.exe+0x3250844.
* **Its route.** The game's route recorder ([[0x147C0AFF8]+8]+0x28, then one more pointer) keeps Sam's route per order: entries {key, begin, end,
  closed} at +0x48, nodes at +0x58. The results screen's end asks for the erase (0x143248250 -> 0x1433A5030 -> 0x14340A3C0), but
  only for an order still in the registry. The lost order opens and closes on the spot, so an empty closed entry stays, and is saved.
  The game's compaction 0x143409F20 (after every erase) then gives that entry the mark of a node nobody uses, -1; at the next one it reads
  the 4 bytes in front of the node array, and a negative number there crashes the one after: ds.exe+0x3409FEB, on a Worker. begin and end
  are saved and loaded with no check, so the save keeps crashing.

What the mod does now:

1. **No record** (host, `delivery_lost=3`): a detour on the push 0x143245CB0. A lost job arms its order's key right before the game call
   (`dlvrules::LostRecordKeys`, up to 8); a single record (vtable 0x143E900E8) of that very order is not pushed. Every other
   record goes on: his own deliveries, and the guest's deliveries of his real orders (their order stays in the registry). The key is
   disarmed by the drop, by the job's fallback, and when another world is loaded and ready (another load counter). The job's end and an area
   change leave it armed: the game skips the mission update during an area change, so the completion and its record can come later
   (read in the code, not run). The record itself is left alone, not freed, as the game's own early
   return in the push does (about 1 KB per lost delivery). He loses the results page for the guest's lost package; the native line, the
   Likes and her receipt stay. When the detour or a byte check fails, the job is refused and his piece shows again.
2. **No route**: when the lost order is seen completed or gone, the game's own erase 0x14340A3C0 is called for its key, but only in the
   world the piece was delivered in, ready and with nothing loading ("gone" can also mean that a world loads). Otherwise it is skipped and
   logged, and the guard is there for the entry.
3. **The guard** (every role, also alone; `delivery_route.cpp`, rules `delivery_route_rules.hpp`): a detour on the compaction. Before the
   game's code, every range is cut to 0..nodes, an empty closed entry is left out, an empty open one starts at the end. It should also
   clean a save that holds a bad entry already (read in the code; no such save was loaded in a run): the compaction runs only when the
   game erases a finished order's route, normally at the end of that order's results screen, and the save after that is clean. Such an entry has no route, so nothing the player can see is lost. It runs
   inside the recorder's job, which owns the arrays (everybody else takes the lock and waits for the job), so it takes no lock and logs
   nothing there; the tick logs `[route] guard: act n: order 0x...'s route range [b, e) of n node(s) ...` with the values as they were.
   Counts that look wrong are left to the game and logged.

A results screen does not always erase a route: 0x1433A5030 skips an order that is running (its attempt +0x2C is 4). Seen once, in
two-games-delivery-likes leg E (runs 20261222-171151 and -171849): the guest's delivery of Order 5 went through as the game's partial delivery (request entry
"partial 1"; all 6 pieces in it were taken), the order read completed (attempt 1, order state +0x2A 4), and 0.5 s later it was in progress again
(attempt 4, order state still 4). Its empty closed route [0, 0) was still there after the results screen. That is the game's rule for a running order;
why the order runs again was not looked into. A relayed delivery whose order stays finished was not followed to its results screen. The mod does
not erase that route itself, because his results page reads it; the guard drops it at the next erase of another order's route.

The push's own byte check (`ResultsMgr`) runs before its detour goes in: afterwards it would read our jump (the r21 mistake). Log at the end of
a lost job: `[dlv] host: lost job (...): cleaned up after his order: its result record was not put in his results list, its route erased`.
Dev ops: `delivery 6` and `7`. Runs: docs/hidden-testing.md "r23".

### Vehicle cargo (round 43, M9 G71)

A shared vehicle's cargo is the host's: his census of each shared vehicle's DSBaggage2 carrier is the truth, the guest's sandbox
copy of that carrier is cleared of his pieces and draws them as collision-off case props. Code: `native/mod/vehicle_cargo.{hpp,cpp}`
(installed from dllmain after `delivery::Install`, ticked from player_sync after `delivery::Tick`), the pure part
`vehicle_cargo_rules.hpp` (`st_vehicle_cargo_rules_tests`, 101 checks: the gate, the VCAR wire, the vehicle frame, the memo of
her copies, the clear / prop / move verdicts, the unload pick, the send cadence). session.ini `vehicle_cargo=0|1` (default 1;
`[config] vehicle_cargo=N`); on for a host or guest of a `host_save=1` session with the world cargo on (`[vcargo] <role>: vehicle
cargo on (...)`). The launcher writes none. No custom UI: one line in her game's own info log for a refusal.

* **The host's census** (1 Hz): every shared vehicle (`vshare::SharedUnits`, live) -> its `DSBaggage2CarrierComponent` (`+0x48`
  the vehicle, `+0x50` the carrier) -> slots (`+0x10` count, `+0x18` array) -> stacks (`+0x18` / `+0x20`) -> pieces. Each piece
  read (state, list item NameCode / attribute / case, place, rotation, order) is bound in world_cargo's table
  (`wcargo::PlaceVehicle`: a session id, `vehicle` = the vehicle's host id; a ground census never makes it "gone"; it leaves the
  table's host world when it leaves the carrier, `wcargo::LeftVehicle`). Both games' ground census (`ReadNear`) skips a piece in a
  shared carrier (`SetCarrierSkipFn`), and the host's live "held" read of it is 0 (it is not on his Sam).
* **VCAR** (BAG1 type 8 on the world cargo's channel, `vcargorules::EncodeVcar`): up to 4 vehicles with cargo, 32 pieces, each
  piece's place in its vehicle's frame (mm, a quaternion), its session id, NameCode, model, case, slot type, flags (granted to
  her, order cargo, Personal). Sent on a change and every 5 s, only to a partner whose scene CAPS says `kCap2VehicleCargo` (16;
  caps2 0x1F); an older guest is sent nothing (`the partner's build does not take VCAR ...: nothing is sent to it`).
* **Her copy cleared**: the first time her census sees each bound shared vehicle in a world (per world serial), the pieces in her
  copy of its carrier (his save's) go into a memo; each is deleted with the game's DeleteBaggage through
  `cargostrip::CarrierDelete` (only with redirected saves; only while its `+0x80` flag is set and its holder slot's carrier is
  that one, which is when DeleteBaggage takes it out of the slot; her proxies are kept; up to 3 tries, then a take of it is
  refused). A world load starts a new memo.
* **Her props**: from the newest VCAR (15 s fresh), each listed piece of a vehicle her census has bound is drawn as a collision-off
  `bag_model` prop at its place in her copy of the vehicle, moved with it every tick (not when granted to her and her proxy is
  here, not while her uncleared copy of it is still in the carrier). vehicle_sync's own cargo props of that vehicle are cleared
  while VCAR lists a piece in it (`vehicle_cargo draws the host's cargo (G71)`).
* **Unload** (her request): `vehicle_cargo 2 [k] [vehicle]` (and the same request any pick-up sends) asks the host for that
  piece's session id through world_cargo; his hand-over grants a piece in his shared vehicle as it grants one on the ground
  (`handover`'s grant handler: `wcargo::LiveWhere`, a live read of the piece's holder carrier: a piece he has just unloaded
  onto his Sam is his, whatever the last 1 Hz census said); a grant gives her the G69 proxy; his piece never leaves his truck.
* **Load refused**: the store guard's detour on the cargo menu's move asks `vcargo::MoveCheck`: a load of a piece handed over to
  her (a proxy) into a shared vehicle returns the game's own refusal 3 (`Co-op: cargo handed over to you cannot be loaded onto the
  host's vehicle. Nothing was loaded.`), a take of his uncleared piece from her copy returns 3 (`Co-op: this cargo is in the
  host's vehicle. Ask for it to be handed over. Nothing was taken.`); the same line not again within 10 s. A real load of her
  proxy into his carrier is not built: no sanctioned game path puts a piece into his carrier on his real save (needs the user's
  choice).
* **Never lose, never duplicate**: his piece never leaves his vehicle's carrier for her (his real save only changes by his own
  play); her proxy is sandbox-only and ends through G69's returns (link loss, session end, her death, his take); her copy of his
  piece is deleted, never kept beside a prop.
* **Proven** (`two-games-vehicle-cargo`, round 43): caps2 0x1F both ways, VCAR exchanged, both censuses read the shared truck's
  carrier (his: `1 shared vehicle(s) read, 0 with cargo`; hers: her copy bound, 0 pieces), her proxy's load into his truck
  refused (3, nothing moved, the line queued in her info log). **Not proven**: a piece in his truck (no safe call loads one in a
  hidden run: the cargo menu's move `0x142D1A590` on a truck's Default slot (carrier type 3, slot 0) runs only the vehicle
  branch's capacity check `0x142CE30A0`, returns 0 and nothing moves; its PassengerSeat (69) refuses 3), so the props, the
  clearing and the unload grant from a vehicle are built, unit-tested, not seen in a game.

#### The driver's own pack in the seat (round 50, r14: `vehicle_cargo_seat`, default 1)

Discord: "When a guest drives a vehicle, the passenger backpack still shows cargo and can throw the stack out of the ride". When
Sam drives a truck or a roadster the game moves his whole pack into the vehicle carrier's slot type 69 (PassengerSeat): before
this round the host's census listed his own pack as vehicle cargo (session ids, VCAR to her), her first sight of a shared truck
she drives memo'd her own pack in its seat as his copy (a DeleteBaggage candidate), and world_cargo's live read called a piece
in that seat `shared_vehicle` (her "unload" of it a hand-over grant). With `vehicle_cargo_seat=1` (`vcargorules::SeatSlot` /
`HostLists` / `FirstSightOf`, `st_vehicle_cargo_rules_tests`):
* the host's census leaves slot type 69 out (`census #n: ...; n seat piece(s) left out (slot type 69: the driver's own pack)`):
  no session id, no VCAR entry, no skip of the ground census;
* her first sight of a shared vehicle she is driving keeps its slot 69 pieces as her own pack (`[vcargo] guest: she drives the
  host's truck 0x..: n piece(s) in its slot type 69 = her own backpack (not his vehicle cargo: never cleared)`); slot 69 pieces
  of a vehicle she is not driving (a leftover of his save) are still memo'd and cleared, so nothing is duplicated;
* `wcargo::LiveWhere` reads a piece in a shared carrier's slot 69 as on Sam (`WhereIn::seat_pack`), so it is never granted as
  vehicle cargo.
Key 0 keeps the round 43 behaviour (`... is listed as vehicle cargo (vehicle_cargo_seat=0, as before)`). Default 1 since run
`20261213-191549-two-games-ride-truck-pack` (the host census: `0 piece(s) listed ...; 5 seat piece(s) left out`), rerun on the
defaults (no ini key, the launcher's Local test files) as `20261213-211035-two-games-ride-truck-pack`. The launcher writes none.
The carried passenger's own pack and the cargo menu while carried (`ride_pass_pack`, `ride_cargo_guard`): real-partner-body.md
24.18.1.

### Lockers, posts and recycling (round 43, M9 G70 + G72 phase 1)

Her private locker, the shared locker, a postbox's contents, a MULE post's (camp) loot and the terminal's recycling belong to each
world: in the host_save=1 guest's sandbox a take copies the host's stored cargo (a duplicate), a store is lost at her next reload,
a recycle adds materials to her terminal only. Phase 1 refuses them in her sandbox. Code: `native/mod/store_guard.{hpp,cpp}`
(installed from dllmain after `delivery::Install`), the pure part `store_guard_rules.hpp` (`st_store_guard_rules_tests`, 83
checks: the gate, what a slot is, a move's verdict, the lines, the throttle). session.ini `store_guard=0|1` (default 1;
`[config] store_guard=N`); on only for the guest of a `host_save=1` session (`[store] guest: store guard on (2/2 byte checks ok;
...)`); the host hooks nothing (`[store] host: store guard off (the host: his lockers and posts are his own world's)`). Nothing is
sent: no wire message, no scene CAPS bit (an older partner build is not involved).

* **The detour**: the cargo menu's move `0x142D1A590` (list*, dst slot*, extra*) -> reason; 0 moved, 3 refused (the function's
  own early-outs return 3: the model's `+0x11B9` bit 6, a MULE post as the destination, the player's state). Only the cargo menu
  (DSUIDeviceBaggageMenuFunction, model `[0x147BF5148]`) calls it: its take / store / swap actions `0x14317F100` /
  `0x14317FBF0` / `0x1431822D0` / `0x143184AF0` through the single-piece wrapper `0x142D1A710`, the swap `0x142CF6B00`. The list:
  `+0` i32 n, `+0x10` the pieces (DSBaggage2*). A slot: `+0` its carrier type, `+1` its slot type (EDSBaggage2CarrierType /
  SlotType); a piece: `+0x90` its slot. Every read under `__try` (a fault leaves that move to the game, counted, logged once).
* **What is refused** (`sgrules::Classify`): a move into or out of her private locker (slot type 0x13 Private, carrier 7
  Terminal; carrier 0x11 PrivateRoomStorage), the shared locker (0x14 Public / 0x15 PublicReceived), a postbox (carrier 6), a MULE
  post or a MULE's own pack (carriers 9 / 8), and any move onto the terminal shelf's recycle slot (0x1E TerminalShelfDonation,
  carrier 0xE TerminalShelf) or the Bridges donation slot (0x1F): the terminal's Recycle (its top menu's Top_Recycle, the screen
  `0x14341D180`, which enters the same cargo menu) puts the pieces there, and the terminal turns that shelf into materials when
  the menu closes (`0x1433BBEA0`, then the material upload `0x142C6D470`, whose OTGC write the online gate already drops). Not
  touched: her Sam, her vehicles, the ground, the terminal's order / supply / commit shelves (G67 / G68 / G69), a piece taken back
  off the recycle shelf.
* **The line**: one line in her game's own info log per refusal (`nativeui::Post`): "Co-op: the private locker belongs to the
  host's world. Nothing was taken." / "... Nothing was stored.", "Co-op: the shared locker ...", "Co-op: this postbox ...",
  "Co-op: MULE loot belongs to the host's world. Nothing was taken.", "Co-op: recycling belongs to the host's world. Nothing was
  recycled."; the same box and kind not again within 5 s (the menu tries a move more than once per press). No banner, no panel.
  `[store] guest: refused a take (private locker; 1 piece(s), #0 NameCode 0x40323CD4; to carrier 1 slot 1): nothing moved (...)`.
* **The host**: never touched; his game installs no hook (his status `refused 0`).
* **Debug action** `store_guard` (docs/debug-actions.md): 0 status, 1 the census of this game's cargo by box with a fingerprint
  over Sam and the private locker (the later ones compare with the first), 2 `<kind>` the guest: a refused move through the
  game's own menu move (through the detour; real pieces and slots when her world has them, else stand-ins, logged).
* **Proof**: `20261205-015608-two-games-store-guard` PASS (complete-100, `two-games-store-guard`): five moves through the game's own menu move, each with a real
  piece and a real slot: a take from her private locker (piece #0, carrier 7 slot 0x13 -> Sam's backpack), a store into it (a
  piece on her Sam -> carrier 7 slot 0x13), a recycle (-> the terminal shelf's recycle slot, carrier 0xE slot 0x1E), a take from a
  postbox (carrier 6 slot 0x14), a take from a MULE post at the camp SW of Lake Knot City (piece #135, carrier 9 slot 0x13); each
  returned 3, the piece did not move, her census fingerprint unchanged; the five lines reached her game's own info log ring
  (`[nativeui] post: ...`); his census after: Sam and private locker unchanged since his first, his status `refused 0`; host saves
  unchanged, 0 game-server writes, the Steam stats guard on. Also `20261205-014847-two-games-store-guard` and `20261205-015355-two-games-store-guard` PASS (the same steps; the first's MULE
  piece was on a MULE itself, carrier 8; the second checked the host's fingerprint).
* **Not done**: the pad-driven menu (her terminal's Private Locker / Recycle screens, a postbox, a MULE post opened by hand) is not
  driven: the moves go through the same function the menu's actions call, by the debug op. Cargo picked up off the ground in a
  MULE camp (not the menu) and a downed MULE's cargo taken in the field are not refused. Phase 2 (host-authoritative lockers and
  posts through G68's table) not started. Crediting the host for her recycling or letting her store into his locker: needs the
  user's choice (HOST PAYS). Skipped (native-UI rule): the roadmap's refusal banners (info-log lines instead).

### MULE cargo theft (round 43, M9 G73)

A MULE of the host's that grabs the guest steals one of her hand-over proxies (G69) the way the game robs Sam: his piece goes into
his MULE post in his world, her proxy is removed. Her own pack is never stolen into his world (log only). In her sandbox a MULE
that is the host's frozen mirror is told no when it asks to take a piece (r21, below). Code: `native/mod/mule_theft.{hpp,cpp}`
(installed from dllmain after the store guard, ticked from player_sync after `vcargo::Tick`), the pure part `mule_theft_rules.hpp`
(`st_mule_theft_rules_tests`: the two gates, the hold and post picks, the decision order, the detour sites and the guard's rule
(r21), the THEFT wire, the lines). **The theft needs the user's confirmation; off by default:** session.ini `mule_theft=0|1` (default **0** since
the round 43 review fix; `[config] mule_theft=N`; set on both games; the launcher never writes it) turns it on for a host_save=1
session (the host also needs the hand-over). Off: no grab detour for it on the host, a MULE's grab at her body changes nothing in
his world (log only: `[mtheft] host: MULE theft off (mule_theft=0, the default: opt-in, ...) (a MULE's grab at her body changes
nothing in his world: log only)`), the dev op answers `no theft: the MULE theft is off`, and the guest says no `kCap2MuleTheft`.
The guest's MULE guard is independent and on by default: `mule_guard=0|1` (default 1, `[config]
mule_guard=N`; her sandbox only, it never touches his world). The scene CAPS bit `kCap2MuleTheft` = 32 (caps2 `0x3F` with the
theft on in both games, `0x1F` by default): an older or theft-off guest gets no THEFT, so nothing is stolen (`no theft: the
partner's build does not take THEFT`). No custom UI: one line in each game's own info log.

* **The trigger (host):** enemy_phit's grab detour (MeleeAttackEventInstance start 0x1424BAA70) is put in on the host for this; a
  grab engaged at her partner body queues the theft step for the next tick. The dev op `mule_theft 2` runs the same step (a
  simulated grab; any live MULE post, not only one within 800 m).
* **The decision** (`mtrules::Decide`, in this order): on, the byte checks, in the world, a carried proxy of hers (none: her own
  pack, log only), the partner takes THEFT, the cooldown (15 s, and no move in flight), his piece read with the hold's NameCode,
  his piece on the ground and movable (state 1, 2 or 8), a live MULE post (construction point type 20, its carrier slot 0x13 read
  as carrier 9 / slot 0x13, its GGUUID read), the reach.
* **The move (host):** the game's own script export AddBaggageToDeliveryPoint(piece id, slot 0x13, the post's GGUUID) (thunk
  0x142CD1350 -> 0x142CD6270): it queues a type 1 request on the baggage manager ([0x147BF4968] +0x46D9F0); the manager's update
  0x142C95530 finds the construction point with that GGUUID ([cp +0x300] +8 / +0x10), takes the piece off any holder and adds it to
  the point's carrier slot (0x142C7DBD0). The module waits (5 s at most) until it sees the piece in the post's slot; then the hold
  ends as stolen (`handover::EndForTheft`: no give-back, the table's grant released), BAG1 THEFT (type 9, 30 bytes: sid, NameCode,
  post id, post position) goes to her, and his info log says "A MULE stole your cargo from <guest>: it is in a MULE post". Not seen
  in time: `did NOT go through`, nothing else changes, the hand-over goes on.
* **Her side:** THEFT deletes her proxy with the game's DeleteBaggage (`handover::ProxyStolen`) and her info log says "A MULE stole
  <host>'s cargo from you: it is in their MULE post". A lost THEFT: her census check (the grant ended) or a link drop removes it.
* **The guard's place (r21, v1.0.17; `mule_guard=1`).** A byte-checked detour on 0x142AA48E0 (MULE actor, piece), the game's own
  question "may this MULE take this piece": it asks the can-move check for the MULE's slots 0x18, 2 and 3 and answers 0 when all
  three are refused. The detour answers 0 itself when that MULE is a host-owned frozen mirror (its entity, actor +0x68 - 0x20, in
  `esync::IsFrozenMirror`), so the pick-up task gives the piece up before it touches it. Left to the game: her own MULEs (a camp
  she owns, or no mirror), a MULE whose entity is not read, a MULE storing what it already holds, posts, spawns, loads and menus.
  One caller, 0x142ACC050 (the camp-wide resolve 0x142B57F90 gives a MULE a piece back), asks after it took the piece out of its
  post: it is let through by its return address, so the guard never answers about a piece that has no slot.
  * *Why it moved.* Until v1.0.16 the guard sat on the can-move check 0x142CD2390 and refused every move into carrier 8 or 9 while
    any mirror was frozen (5 s more after the last). It was **off on every guest from v1.0.11 to v1.0.16**: `cargo_story_lock` (r15)
    installs the one detour there first, then the guard's byte check read our own jump and turned it off. Only accepting our own
    jump would have been wrong (read in the code, not run): the game's real add 0x142C7E280 and the slot rebuild 0x142CA6D40 ask
    that same check with the pieces already out of their slots, so the guard would have refused a camp's own spawn and post cargo
    and could have left a piece with no slot, the shape of the v1.0.16 crash. Logs from before v1.0.11 fit: in the enemy test
    runs where the camp never became hers the old guard refused about 217 to 244 moves while the camp loaded, the first 20 of them
    into a MULE post (240 in `20261206-030559-two-games-enemy-melee`), and in r21 no MULE asked its question in that time, so those were most likely the
    camp's own cargo. The run with 1605 (`20261206-201457-two-games-enemy-camp`) is another case: 240 before the camp was handed to
    her, the other 1365 after it, its totals from 402 on all multiples of three, so most likely her own MULEs' questions (three slots
    each) refused by the camp-wide flag. Both are read from the totals; the logs do not name the caller.
  * *The install rule* (`mtrules::UseSite`): a site this module already hooked is shared; one it did not hook must have the game's
    bytes. The guard and the story lock now have a site each, so their order and `cargo_story_lock=0` cannot matter. The unit test
    covers the rule only, not the two installers; runs had the story lock first (the shipped order) and the story lock off.
  * *What the runs showed* (two-games-mule-guard four times at one camp, every key at its default; docs/hidden-testing.md "r21"): a
    frozen mirror **never asked by itself**, in about 45 s a run with a real piece of hers 8 m from one for 20 s, nor in the 15 s after
    the host's camp was alerted (two runs). Asked by the debug op for a real mirror and a real piece, the game's own answer is yes and
    the guard's no; for a MULE she owns it stays yes.
  * *Does the freeze alone stop the theft?* It seems so, but these runs do not prove it: MULEs she owned asked 131 times by
    themselves in about 10 s in one run (132 with the debug op's question) and not once in the other three. The older logs point the
    same way: with the old guard on, the refusals often went on after a camp became hers, and in the runs where it never did, none
    passed the next log mark (300) at the camp after its load. So treat the guard as a second lock that no run has seen needed.
  * *Piece counts:* on MULEs, in MULE posts and with no slot, hers were his at all three counts of `20261222-075215`; in the other runs
    the posts differed by 0 to 2 pieces, either way, with no question asked and none refused, so the guard did not cause that.
  * *Given up:* the camp-wide sweep of loose or vehicle cargo into a MULE post, and a MULE already past its last question when it
    becomes a mirror, are not refused.
* **Never-lose:** the mod never makes or deletes a piece of his; his game moves it once; the hold ends only after the move is seen.
  A failed move changes nothing; a late one (after 5 s) leaves the piece once, in his post, and the hold returns as G69 does. A link
  drop during the move returns the hold (her proxy deleted); no THEFT follows. A crash or a save at any moment finds his piece once
  (on the ground or in the post). The move is the one change to his real save here (his piece from the ground into his post); it is
  what the gap asks for, but it is outside G67 / G69 / G63: it needs the user's confirmation, so it is off by default
  (`mule_theft=1` on both games turns it on).
* **Review fix (round 43):** the theft was on by default with no gate on the real-grab path; it is now opt-in (`mule_theft=0`
  default; `mtrules::GateOf`), the guest's guard got its own switch (`mule_guard`, `mtrules::GuardGateOf`, default 1: her
  sandbox only), and the guest takes THEFT (says `kCap2MuleTheft`) only with `mule_theft=1` on her side too. The status line says
  both: `[mtheft] status (<role>: <theft gate>; MULE guard <guard gate>; byte checks ...)`. `mule_theft` / `mule_guard` are
  allow-listed scenario `ini` keys (also on top of `launcherini`).
* **Proof:** `20261205-043657-two-games-mule-theft` (story pack, point 11; `ini mule_theft=1`; PASS, 127 steps): her old suppression
  check (`mule_theft 3`, replaced in r21) refused (3, the piece did not move); `mule_theft 2`: his morphine #34 (state 1) into MULE post #540 (303 m
  from her) after 15 ms, the post 0 -> 1 piece, his world 1 piece (0 on Sam, 0 on the ground, 1 elsewhere), the hold ended once
  (stolen), THEFT sent, her proxy deleted, both lines queued; E: his count 1 (elsewhere), hers 0, the hand-over status `1 stolen`,
  a second `mule_theft 2`: `her own pack ... (log only)`, both status lines (thefts 1, refused 0, moves failed 0; her refused moves
  1, THEFT rx 1, 1 stolen); F: his forced save after the theft (F1, autosave0) loaded in the world, the guest followed (save #2):
  his morphine still exactly once, elsewhere (in the post); saves unchanged, 0 game-server writes, the Steam stats guard on. (The
  first build's run `20261205-033214` proved D only.) The default-off path is unit-tested (the gates) and read in the code; no run
  with `mule_theft=0` was made for it.
* **Not done:** a real MULE grab at her body never engages (her capsule on layer 10, a MULE's melee filters layer 0x1D) and no enemy
  test op forces one. r21: in the
  one camp tested her frozen mirrors never asked to take a piece ("The guard's place" above). Her own pack: log only.
  After his save loads, her sandbox copy of his post holds her copy of the piece (her count after F: 1, elsewhere); a pick-up of it
  in her sandbox is not tested.
  Skipped (native-UI rule): none needed (info-log lines).

### Bots (round 44, M10 G75)

Buddy bots and delivery bots (Director's Cut) are saved in each world, so in a host_save=1 session her sandbox runs its own copy of
every bot of his save: a bot out of its hangar would follow HER Sam in her world, and a bot she dispatches would run in her world
only. Code: `native/mod/bot_share.{hpp,cpp}` (installed from dllmain after `mtheft::Install`, ticked from player_sync after
`mtheft::Tick`), the pure part `bot_rules.hpp` (`st_bot_rules_tests`, 85 checks: the gate, the hold bits, the dispatch rule, the
owner, BOT1, the match, the extrapolation, the place error). session.ini `bot_sync=0|1` (default 1, `[config] bot_sync=N`; on for
role host / guest with host_save=1 only). The scene CAPS bit `kCap2Bots` = 64 (caps2 `0x7F`): the host sends BOT1 only to a guest
that says it; an older guest gets nothing (`[bots] host: the guest does not take BOT1 (no kCap2Bots ...): nothing sent`). No
custom UI: one line in her game's own info log.

* **The census (both games):** the game's actor registry (`enemy::CensusRegistry()`, +0x440 / +0x448 groups) is walked for
  DSDeliveryBotGameActor (vtable 0x143DC2790; a full walk every 10 s, else only the cached bot groups). A bot is read by id (+0x08)
  and locator GUID (locator +0x18, GUID at +8), its place (+0x28: pos 3 doubles, rot at +0x40), a88 (+0x88: bit0 hidden, bit1
  asleep), state (+0x24, 2 realized), player riding (+0x152), dock (+0x154: Hangar / LaunchBay / Undocked / Invalid), AI mode
  (+0x299: Follow / Return / Delivery; previous +0x29A) and riding AI (+0x29B). "Out" = in use and not in the Hangar. The owner of
  a bot out in Follow mode is the Sam it follows (the sender's).
* **The hold (guest, her sandbox only):** while linked, every bot of her world that is out is held hidden and asleep with the bot's
  own SetHidden (vt+0x48, 0x142B6C970) and the actors' SetSleeping (vt+0x50, 0x1422F7FE0); only the bits not already set are set
  and recorded, and only those are cleared again when the link goes, her world reloads, or bot sync turns off
  (`released n bot(s) of her world (<why>)`), and only on the same in-use actor (a new actor: our bits forgotten). So no bot of
  her world follows her Sam or runs a route while linked (the status counts `wrong_sam found n, after hold n`).
* **Her dispatch (guest):** a bot that comes out of her hangar after her world settled (3 scans) within 150 m of her Sam is her own
  dispatch: `her bot id .. came out of her hangar ... while linked: her dispatch is REFUSED (held hidden and asleep in her sandbox)`
  and ONE line in her game's own info log per link session (nativeui::Post: "Bot dispatch is on hold in co-op: the bots belong to
  <host>'s world"). The terminal / cargo dispatch path is not hooked: the bot is refused when it appears (hold-on-appear).
* **BOT1 (host):** 5 times a second the host's bots that are out (nearest first, at most 8, within 1500 m) go to the guest on link
  channel 6: a 16-byte header (`BOT1`, version 1, count, seq, the sender's clock) and 96 bytes a bot (GUID, id, AI mode, riding
  mode, dock, flags: riding / owner = sender / realized / GUID, pos, rot, velocity); an empty frame once a second. He changes
  nothing in his world (`BOT1 #n: k bot(s) out` and a line a bot when the set changes).
* **The mirror (guest):** her copy of each bot in BOT1 is matched by GUID (any dock), then by the id it matched before, then the
  nearest out copy within 25 m (`her bot id .. mirrors the host's bot id .. (ai .., owner ..): shown, asleep, posed at his place`;
  a bot with no copy is logged once, not drawn). A mirror is shown (hidden bit cleared), kept asleep and posed every tick at his
  place extrapolated by his velocity (at most 500 ms ahead, never behind) through the game's actor teleport 0x1422F8D90. Her copy
  still in her hangar is first placed at his bot and launched with the game's own launch 0x142B93E80 (realize 1: dock Undocked,
  state 2), as his game does. A frame older than 2 s: the mirror goes back to the hold. The place error (her mirror against his
  next frame) is logged (`bots 3`: p50 / p95 / max).
* **Byte checks:** 16 (the class vtable, its +0x10 / +0x18 / +0x48 / +0x50 entries, the bot field reads 0x142B9E192 / 1D2 / 212 /
  290, SetHidden, SetSleeping, the transform setter, the actor teleport, SetAIMode 0x142B94320, the launch 0x142B93E80); a failed
  group turns its part off with a line (`... byte check FAILED`). Every game call is SEH-guarded (a fault: logged, the bot left as
  the game had it).
* **Proof:** `20261205-052729-two-games-bot-follow` PASS (complete-100, both on the road by Mountain Knot City): her dev dispatch
  REFUSED with the info-log line (a88 0x3 held); the host's dev call launched his bot (Follow, Undocked, state 2); he walked 51 m,
  it followed; her held copy mirrored by GUID at the same place; place error p50 0.06 / p95 0.48 / max 1.00 m (112); wrong_sam
  after the hold 0; 0 faults; saves unchanged, 0 game-server writes, the Steam stats guard on. `20261205-052411-two-games-bot-follow`
  PASS: her hangar copy launched and mirrored (p95 0.65 m).
* **Not done:** BotRiding (the partner seated on a bot via PartnerSeatAt), bot cargo through M9's cargo table, the 32-joint bot
  pose (posed by its transform only), her bot visible to the host (her dispatch is refused instead), the dispatch path itself
  (cargo she loaded on a refused bot stays on it until unlink). After unlink her mirrored copy stays out (Undocked) and follows her
  Sam as her own world's bot. Not run: the release on unlink, an older peer, several bots, a bot already out at link time.
  Skipped (native-UI rule): the roadmap's refused-dispatch banner (one native info-log line instead).

### Floating carriers (round 44, M10 G76)

Floating carriers are saved in each world (17 in both complete-100 worlds), so in a host_save=1 session her sandbox has its own
copy of every carrier of his save: before this round one pulled in her world stayed at its home in his. Code:
`native/mod/carrier_share.{hpp,cpp}` (installed from dllmain after `botshare::Install`, ticked from player_sync after
`botshare::Tick`), the pure part `carrier_rules.hpp` (`st_carrier_rules_tests`, 109 checks since round 45: the gate, the cart ids, the puller
chain's root, the hold, the identity match, the ownership steps, CAR1, the send rate, the extrapolation, the place error, the dev
tow). session.ini `carrier_sync=0|1` (default 1, `[config] carrier_sync=N`; on for role host / guest with host_save=1 only). The
scene CAPS bit `kCap2Carriers` = 128: CAR1 goes only to a partner that says it; an older build gets nothing (`the partner does not
take CAR1 (no kCap2Carriers ...): nothing sent`). No UI.

* **The census (both games):** the actor registry is walked for DSCartGameActor (vtable 0x143D5F5F8, every 50 ms over the cached
  groups, a full walk every 10 s); the entity (DSHoveringCartEntity, vtable 0x143D5FED0) is `[actor+0x68] - 0x20`: puller id
  +0x77C, the cart behind it +0x774, each entity's own id +0x314 and parent +0x70. A carrier's home is its first place after the
  world load (`carriers 1`: id, state, place, home, puller, hold, owner).
* **Identity (G28 first):** a partner's carrier is ours when the actor id is a cart id (`(id & 0x1FE000) == 0x12000`) and the
  homes agree within 2 m (or our copy sits at the partner's home); three pairs of carriers share one spot, so the id decides; an
  origin home (G28's stray cart at 0,0,0) never matches (`the guest's carrier 0x012011 matches ours (id + home; home 0.00 m apart)`).
* **The hold:** the root of the puller chain (the root walk 0x14264EAD0's rule, at most 8 carts) is our Sam: `pulled by Sam`; our
  Sam's parent is the carrier: `ridden by Sam`; the root is a shared vehicle: `towed by a vehicle` with its host id (the hitch
  state; the frame carries it). The world that holds it owns it.
* **Ownership (the VOWN pattern, a host-validated request):** the host owns every carrier. The guest's CLAIM (her world holds one
  she does not own) is granted (`granted (epoch n)`) unless his own Sam / vehicle holds his copy (`DENIED (host holds)`; not
  claimed again for 3 s); her RELEASE 2 s after her hold ends, at rest; his BACK when her frames stop. No save file is written
  by it, but before round 50 it could change his world: her frames posed his copy even while it was stored as cargo on his side
  (the Discord report of a carrier "stolen" and gone from his world once he attached it); the round 50 guard below stops that.
* **Stale views (round 45, a review fix):** the host takes a carrier back when the partner leaves his world (a new link session
  forgets her world; her world load) and his world reload forgets every record (host, epoch 0), so her view could stay "hers at
  epoch N" for good: his drops of her frames, her RELEASE ignored, his epoch-0 frames dropped by her, no re-claim. Now (rules
  `GuestOnHost`, `HostOnReleaseMsg`, `HostOnGuestFrame`, `GuestReleaseGiveUp`): his take-back on the partner's absence sends BACK
  (his epoch) the first tick she is back (`BACK to the guest after the take-back she did not hear (epoch n)`); her FRAME or RELEASE
  of a carrier he owns is answered with BACK and his epoch, at most once a second a carrier (`BACK again`); a RELEASE of one she
  owns is taken at any epoch; CAR1 rides the reliable ordered channel, so she takes his GRANT / BACK at any epoch (a lower one is his
  reload: `her view was stale`) and his FRAME unless she owns it at that very epoch (`the host's frame of carrier .. (epoch 0;
  hers was 3): the host's again`); her RELEASE is tried at most 5 times (`try n`), then she takes it as his at the next epoch
  (`RELEASE of carrier .. unanswered 5 times`: an older host). An older peer: the same messages; an older host never answers, which
  her cap covers; an older guest takes his BACK only at a newer epoch (the link-drop case). Dev op `carriers 6 0|1` (the host,
  hidden runs) stands in for his reload / a link drop: a real outage keeps the link session, so it shows neither.
* **CAR1 (SVM1 type 53):** the owner sends its held or moving carriers 15 times a second, then 3 rest frames once a second: a 20-byte
  header (`CAR1`, kind, sender, world, clock, seq) and 100 bytes a carrier (id, hold, flags moving / rider, the towing vehicle's
  host id, epoch, home, place, rotation, velocity).
* **The mirror:** the other world's matched copy is posed every tick at the frame's place (extrapolated by its velocity, at most
  300 ms) with the actor teleport 0x1422F8D90 and held asleep (SetSleeping vt+0x50; only the bit we set, released 3 s after the last
  frame: `mirror of carrier .. ended ... moved n m while mirrored ...; place error ...`). A partner's carrier with no copy here is
  logged once and not drawn.
* **Byte checks:** 12 (both classes by their RTTI getters, the root walk, the set-puller store 0x14265A3C9, the actor vtable getter /
  setter, the teleport, the sleep setter, the cart attach 0x14265A260 and the vtable entries); a failed group turns its part off
  with a line. Every game call is SEH-guarded.
* **Proof:** `20261205-061726-two-games-carrier-pull` PASS (complete-100, the road by Mountain Knot City): her dev deploy put carrier
  0x012011 3 m beside her Sam; the game's cart attach made her Sam its puller; CLAIM granted (epoch 1); his copy matched by id + home
  and mirrored; she walked 47.8 m and it moved 46.5 m in both worlds; place error p50 0.00 / p95 2.29 / max 3.22 m (198); saves
  unchanged, 0 game-server writes, the Steam stats guard on. Round 45: `20261205-192138-two-games-carrier-pull` PASS (the same A-C, 46.6 m in both
  worlds; place error p50 0.00 / p95 2.37 / max 3.50 m) plus step D: his `carriers 6 0` -> `BACK again` to her epoch-3 frame, she
  took his epoch-0 frame and was granted epoch 1 within 0.2 s; his `carriers 6 1` -> BACK (epoch 2) the next tick, granted epoch 3;
  her RELEASE (epoch 3, try 1) answered (epoch 4).
* **Limits of that proof:** "deploy" is a stand-in (her world's saved carrier teleported beside her: a fresh deploy would have no copy
  in his world). The game's own pull moved it 0.0 m: the attach sets the puller, but the drag needs the player's pull state, so the
  move came from 32 dev tow steps (put 2.5 m behind her whenever over 4 m away), counted apart in the log; the p95 / max are those
  steps.
* **Not done:** cargo props on a carrier (STM1), the partner placed relative to a carrier while riding (and the slope ride), the trike
  tow run (the hitch is read and sent, not run), a drawn copy for an unmatched carrier, collision-off on the posed copy (no switch on
  a real carrier; it is held asleep instead), a pull by the game's own controls.

#### Carrier ride: one rides, the other pulls (carrier_ride, default 0)

One player rides a floating carrier while the other pulls it (user decisions: the puller always owns, tow > pull > ride; the rider
just sits and the puller steers; if the puller lets go on a slope the carrier becomes the rider's and slides; on-foot pulling only;
the guest draws the host's newly deployed carriers in her sandbox only). session.ini `carrier_ride=0|1` (default **0**,
`[config] carrier_sync=N carrier_ride=N`; scenarios only, the launcher writes none), on only with `carrier_sync=1` and a partner
whose CAPS3 carry `kCap3CarrierRide` = 0x40 (`carrier ride on (with a partner whose CAPS3 say it)`). Code: the same
`carrier_share.cpp`, the rules in `carrier_rules.hpp` (`TestRide` in `st_carrier_rules_tests`, 163 checks), the partner body's
target in `player_sync.cpp` (`carshare::RiderTarget` before the passenger / vehicle seat).

* **The game's ride (RE):** the cart entity's rider +0x770 (getter 0x14264EC00, the setter's store 0x14265A5F0) and mode +0x698
  (1 ridden, 2 pulled, 0 free; read at 0x14265D5B2); get-on is the ride state case 7 (0x1427794D0), which parents Sam to the
  carrier (SetParent 0x14235E990); the ride action (vtable 0x143D82CF8, TryStart 0x1427D5A80) asks its icon provider 0x14279D870
  for slot 1, the cart ride prompt (`req[0]` 0xB, the cart id at +0x98, cross-out +0x09), which needs the action context's
  (`[action+0x60]`) cart targeting 0x142794870 to pick a carrier: its candidates +0x2B8 (entities +0x220, places +0x238), the pick
  +0x218, the reach bits +0x2D0 (5 m, a height window, faced). The rider / mode reads and the two targeting sites are byte-checked
  (17 in all now; a miss turns off only the ride group or the targeting log).
* **Ranks:** `Rank`: towed by a vehicle 3, pulled by Sam / the dev tow 2, ridden 1. The guest does not CLAIM while the host's fresh
  frames carry a hold that ranks at least hers (`not claimed (the puller owns it)`; no claim / deny loop); the host denies a claim
  his own hold ranks at least as high as (`HostOnClaimRanked`) and takes back one she owns when his hold outranks hers
  (`takes carrier .. back from the guest ... BACK`), e.g. he rides it and she let go. At the same rank nothing changes hands
  (`his Sam: .. his copy ... the puller owns it, her frames move it`).
* **SEAT (CAR1 kind 7):** the rider's game sends her Sam's place and rotation in the carrier's frame (on at the mount, when the seat
  moves 3 cm / turns 2 degrees, every second, off at the dismount; `SEAT on carrier .. sent to the host`). The puller's game places
  the partner body at its own carrier times that seat (`RiderTarget`, a tick's lead along the carrier's velocity; `the partner body
  sits on our carrier ..`) and sends its frames 30 a second while a fresh seat is on one of its carriers. The rider's game keeps
  the game's own parent; the mirror poses the carrier.
* **After getting off:** if her Sam is still her copy's puller within 1.5 s of the dismount while the partner's frames pull it, her
  game calls the game's own detach (`got off carrier .. our Sam was still its puller: the game's detach done`).
* **Her spares:** a carrier the host deploys this session (first seen 30 s or more after the world load's census, within 30 m of
  his Sam) is sent with the flag fresh and a rest frame every 2 s; a guest with no copy draws it with a spare carrier of her
  sandbox (realized and 60 m or more away first, else unrealized, the farthest; `drawn with our spare carrier .. her sandbox
  only`, matched as `a spare carrier of hers`). Never into the host's world.
* **Dev ops (hidden runs):** `carriers 7 [id|0|-1|-2] [m]` our Sam beside a carrier facing it (0: the nearest mirror; -1: the
  nearest realized one; -2: the nearest anywhere; it becomes the one `carriers 3` pulls), `carriers 8 0|1` (the guest: force spares;
  the host: mark the deployed carrier fresh), `carriers 9 [1]` the ride summary, `carriers 10 0|1` mirrors near our Sam left awake;
  `carriers 2 <r> 1` deploys and marks it fresh. With the dev tools on, `the game's cart ride prompt` and `cart targeting` lines.
* **Proof (parts):** `20261209-110429-two-games-carrier-ride` PASS (and `20261209-104802`): caps3 both ways; his dev pull, her pull of
  her copy `not claimed (the puller owns it)`; his let-go -> her CLAIM granted (epoch 1), his mirror; his pull of his copy while
  hers: no take-over; her RELEASE -> his (epoch 2); her forced spare 0x012009 drew his fresh 0x012011 and was mirrored; saves
  unchanged, 0 game-server writes. `20261209-105428-two-games-carrier-pull` PASS with the key at 0 (step D now takes either order of
  his BACK again / his epoch-0 frame).
* **Not proven (why the key stays 0):** no hidden run has had Sam ride a carrier. The game's ride prompt never offered: the
  dev-deployed carrier (a stored carrier teleported) is not drawn and the cart targeting lists no candidate beside it; the 100%
  save's carriers are all stored (the one near the start is in the terminal's garage) and its Sam carries none (`carrier-ride-probe`,
  runs `20261209-101215` .. `103339`). So SEAT, the partner body on the seat, the seat's drift, the stick fight, the detach after a
  ride and the slide after the let-go are untested in game. Next: a Local Test with a real carrier deployed from the cargo menu,
  the guest riding while the host pulls and the reverse, then the default flips.

#### Round 50 (r14): the guard, the game's own ride, and what sledding does now

The Discord reports: the host cannot see the guest deploy her carrier; the guest can use the host's carrier; a carrier the other
player tries to use is "stolen" and gone from the host's world once he attaches it. The user wished for sledding by Christmas.

* **RE (Ghidra, ds.exe):** the cart actor (DSCartGameActor) keeps a place mode at +0x108, written only by the mode setter
  0x14265A0B0(actor, mode, xf): 1 (4 too) puts it into the world at xf (the transform setter, +0x10E = 1 realize pending, the cargo
  object's +0x88 bit 1 cleared); 2 stores it as cargo (that bit set, the puller detached through the cart attach 0x14265A260, or
  +0xC8 = 0x1FFFFF if unrealized). Every caller is cargo code (CartToBaggage, the garage store, a vehicle load, the cargo menu):
  1 with a place or 2 with none. The teardown 0x14264CAC0 resets +0x108 to 0 and leaves the manager's list. The 100% save's 17
  carriers are all 2. Byte-checked: the store site 0x14265A21B and the setter's prologue (`[carriers] .. 19/19 byte checks ok`).
* **The guard (session.ini `carrier_guard`, default 1 since run `20261213-182720-two-games-carrier-guard`; CAPS3 0x800
  kCap3CarrierGuard):** the owner sends CAR1 frames only while its copy is realized and deployed (place mode not 2). Its copy
  leaving the world (stored, gone from the registry for 1 s, not realized for 1 s, or a jump over 20 m at over 60 m/s) sends GONE
  (CAR1 kind 8; to a partner without the guard bit: her RELEASE or, from him, nothing): her mirror ends at his last good place,
  awake; her own copy leaving her world gives it back at once (GONE, his BACK; his mirror ends). The receiver refuses a frame that
  jumps against the last fresh one and ends the mirror there. A copy stored as cargo on the receiver's side is never posed nor put
  to sleep (`our copy is stored as cargo here: not posed`), and the partner body is never seated on it (`the partner body is not
  seated on it`). The host denies her claim of a carrier stored on his side (`DENIED (the host's copy is stored as cargo on his
  side)`) and, on the first frame of hers that would start a mirror over 20 m from his copy, does not pose it. r14 fixer
  (`carrules::ApartDrop` / `ResumesOwnership`): a frame that resumes an ownership she already holds (a frame of hers was posed
  under the current epoch) is posed again after a stall; before, a gap of more than 3 s while she pulled it on dropped every
  later frame (a dropped frame never refreshes the mirror) and the host never saw that carrier move again until she gave it up.
  Unit tests only (no hidden-run leg mutes her CAR1 while she pulls 20 m). The host takes his carrier back when his Sam
  holds his copy and her frames say nobody holds it and it rests for 2 s, or her frames stopped (unit-tested; not run).
* **The game's own ride:** the ride prompt (ride action slot 1, icon 11) shows only while Sam pulls the carrier: X detaches, held X
  opens the cargo menu, A is "Ride Carrier". The ride slides only downhill. In run `20261213-174731` the host sled 39.9 m down the
  slope at Mountain Knot; the guest saw his carrier move (her copy mirrored by his frames) with his body seated on it.
* **What sledding does now (carrier_ride stays 0):** each player can sled on a carrier in their own world as in the base game. With
  carrier_sync on (the default) the partner sees a carrier the other rides move only when both worlds have it deployed (the
  mirror; in practice a carrier already out in the loaded save, see below).
  The partner body does not sit on it with carrier_ride=0. With carrier_ride=1 it sits on it, but then no carrier slides under the
  player whose game seated it (runs `20261213-175456` .. `181534`; without the seat it slides: `20261213-180759`, `-182000`,
  `-182258`). That is the open item, and carrier_ride stays 0 until two-games-carrier-sled passes.
* **The host seeing the guest's own carrier (carrier_copy):** not built. A carrier she deploys that his world keeps stored is not
  drawn for him; the guard only stops it from moving his stored copy. session.ini `carrier_copy=1` logs that it is not built.
* **A carrier taken out during the session is not shown to the other player, in either direction** (r14 fixer review). The
  mirror works only for a carrier deployed in BOTH worlds, in practice one that was already out in the save they loaded. A
  carrier the host takes off his back, out of a garage or builds is still stored (or does not exist) in her copy of his world:
  the guard drops his frames for her stored copy, and spare adoption needs `carrier_spares` (default 0). The same holds for
  hers on his side (carrier_copy not built). So a player sledding on a carrier just put down is seen sledding on nothing.
* **Spares (carrier_spares, default 0):** her spare drawing the host's carriers new this session, un-gated from carrier_ride; a
  stored spare is put into the world with the place mode setter. Regression `20261213-183455-two-games-carrier-ride` PASS with
  `carrier_spares=1`; not proven alone, so it stays 0.
* **Dev ops (hidden runs only):** `carriers 11` the realize, `12` the put-away, `13 0|1` the jumps, `14 <s>` mute, `2 <r> <id>` the
  deploy of one id; [debug-actions.md](debug-actions.md) "Carriers".

### Vehicle battery (round 44, M10 G83)

Each world drained or charged its own copy of a shared vehicle's battery. Code: `native/mod/vehicle_battery.{hpp,cpp}` (installed
from dllmain after `carshare::Install`, ticked from player_sync), the pure part `vehicle_battery_rules.hpp`
(`st_vehicle_battery_rules_tests`, 61 checks: VBT1, the decision, the handoff rule, her charge once per change). session.ini
`vehicle_battery_sync=0|1` (default 1) and `vehicle_battery_guest_charge=0|1` (default 1 since round 45; `[config]
vehicle_battery_sync=N vehicle_battery_guest_charge=N`; the launcher writes neither); on for role host / guest with host_save=1 only. The scene CAPS bit `kCap2VehicleBattery` = 256
(caps2 0x1FF with every round-44 part on); an older build gets nothing (logged). No UI.

* **The battery (verified in Ghidra):** entity +0x898 is the battery object: +0x08 current (f32), +0x0C maximum (f32), +0x48 flags
  (bit 0: notify pending); the game's notify 0x142F5A260. A write sets the current value, sets bit 0 and calls the notify, as the
  race reset's full charge (0x142D6EE21) does. Both sites are byte-checked; every call is SEH-guarded (a fault turns the copy off).
* **Who sends (VOWN):** the owner of a shared vehicle (`vdrive::OwnerOf`) sends VBT1 (SVM1 type 54) once a second for its vehicles
  within 600 m (nearest 16), and the old owner sends once at each ownership change: the host at his grant
  (`handed to the guest (VOWN epoch n): our battery ..`), the guest at her handback.
* **Who applies:** the other world writes the same fraction of its own maximum when it differs by more than 0.5 % and its VOWN view
  agrees (an older epoch dropped, a newer one waits, our echo ignored): `battery from the host (periodic|handoff, VOWN epoch n):
  a % -> b % ... applied`.
* **Her charge reaches his world (the user's decision, 2026-12-05):** the battery belongs to the vehicle and the host's world is
  authoritative, but charging is free (generators), so it is not a HOST PAYS item: while she owns a host vehicle (VOWN), her
  battery applies in his world both ways, her rise included (`battery from the guest (periodic, VOWN epoch n): a % -> b % ...
  applied (her charge, once)`). Only from the VOWN owner at the agreed epoch, only for his shared vehicles (`FindByHostId`), never
  above his own maximum, and ONCE per change: the host keeps her last applied fraction per vehicle and epoch (`GuestMemo`, cleared
  at each world load), so the same value again is never written twice (`was applied already ...: not written again`; the status's
  `her charge applied n (again skipped n, refused n)`). `vehicle_battery_guest_charge=0` (opt-out) keeps the round-44 rule: her
  rise is log only (`her charge is not applied in his world (vehicle_battery_guest_charge=0, opt-out)`), her drain applies.
* **Proof:** `20261205-061927-two-games-vehicle-battery` PASS (complete-100, the save's truck 0x020005): his dev op drained it
  100 % -> 20.0 %; his periodic took her copy to 20.0 %; she got on, his grant (epoch 1) sent the handoff (20.0 %, hers already);
  she read 20.1 % as its owner; saves unchanged, 0 game-server writes, the Steam stats guard on. Round 45: `20261205-195623-two-games-vehicle-battery`
  PASS (the same steps, then D: she owned the truck at epoch 1 and her dev op charged it in HER sandbox 20.1 % -> 60.0 % (the
  game's notify); his world applied her periodic once, 20.1 % -> 60.0 % (902.9 -> 2700.1 / 4500, `(her charge, once)`); both
  games then read 60.0 % (2701.0 / 4500 each); his status `her charge applied 1 (again skipped 0, refused 0)`, `same 9` for her
  later sends; saves unchanged, 0 game-server writes, the Steam stats guard on).
* **Not done:** a charge by the game's own path (a generator / garage while she drives: the dev op stands in for it); her handback
  after a real drive; the unit's stored battery (unit+0x154)
  read 0.000 for the truck and is not written (the live object is what the game shows); a vehicle out of 600 m is not sent.

### Garages and online vehicles (round 44, M10 G82 + G84 + G85)

The garages were per world (her store could take the host's vehicle out of her world while his kept it; her garage stock was never
compared) and other players' online vehicles (request flag 0x800) were dropped on both games. Code: `native/mod/garage_share.{hpp,cpp}`
(installed from dllmain after `vbattery::Install`, ticked from player_sync), the online admission in `vehicle_share.cpp` /
`vehicle_wire.cpp` (`Gate::admit_online`), the pure part `garage_rules.hpp` (`st_garage_rules_tests`, 63 checks: PARK, the census
CRC and compare, the slot commit's store test, the store decision, the online admission). session.ini `garage_sync=0|1`,
`garage_guard=0|1` and `vehicle_online_share=0|1` (all default 1; `[config] garage_sync=N garage_guard=N vehicle_online_share=N`); on
for role host / guest with host_save=1 only. The scene CAPS bits `kCap2Garage` = 512 and `kCap2OnlineVehicles` = 1024 (only the guest
sends the online bit: in the proof run the host read caps2 0x7DF from her and she read 0x3DF from him); an older build gets
nothing (logged). No UI but one native info-log line.

* **The parking manager (verified in Ghidra):** "DSParkingMenuInfo" [0x147BF5798]: the facility id +0x38 (-1: no garage served),
  the commit mode +0xC8, 9 slots of 0x58 bytes at +0xD0 (state byte, 2 = parked; the vehicle record at +8, kind = rec0 & 0xF; a
  flag +0x4C; the out unit id +0x50, 0x1FFFFF none), the menu's copy of them at +0x478, the lift unit +0x460. The store counterpart
  of 0x142D5CB20 is the script export **StoreVehicleToParking** 0x142D6EEA0 (thunk 0x142D6DC80, registered in 0x142D205A0
  "DSParkingMenuInfoSymbols"): mode 0 the lift vehicle goes down (0x142D421D0 to the garage floor, 0x142D567B0 repair and charge,
  unit +0x19C |= 0x10); mode 1 the slots are committed (0x142D33260: a store where a slot not parked is parked in the menu's copy with
  +0x4C clear, a take-out through 0x142D5CB20; 0x142D32560 moves the cargo and releases the unit). Six sites are byte-checked.
* **Census (G82, the STATE join check):** both games read the manager and the shared vehicles' live units per kind (and those with
  the in-garage bit) once a second; the host sends PARK (SVM1 type 55) when it changes and every 30 s; the guest compares:
  `[garage] guest: census vs the host: EQUAL|DIFFER (units ...; slots ...)` with both censuses. The slots are compared only when
  both managers serve the same facility (outdoors the facility is -1: counts only).
* **Store guard (G82, guest):** a StoreVehicleToParking whose lift unit is bound to one of the host's vehicles
  (`vshare::BoundHostIdOfLocal`) is refused in her sandbox while the real sharing is in effect (mode 1: only a commit that stores):
  the export returns 0 without the game's store, `[garage] guest: StoreVehicleToParking refused ...` and one native info-log line
  "Garage storing is on hold in co-op: this vehicle belongs to <host>'s world." (at most every 5 s). Her own vehicles store as
  without the mod. The host-validated store request is NOT built: the host's game has no path that stores a vehicle into a garage
  his Sam is not using (the manager serves only his current facility), so the guard is the interim. The roadmap's "greyed out"
  garage UI: skipped (native-UI rule).
* **Fabricate / repair / recycle:** not located as separate garage paths this round (repair and charge are part of the store, 0x142D567B0);
  they stay per world (her sandbox) and are listed open.
* **Online vehicles (G85):** the host's enqueue admits requests with flag 0x800 (`vwire::Gate::admit_online`) while
  `garagerules::AdmitOnline` holds: `vehicle_online_share=1` and no partner known yet or the partner's CAPS has
  `kCap2OnlineVehicles` (`[vshare] host: other players' online vehicles admitted|dropped (...)`); his diff announces each with ADD
  (`ADD truck 0x.. (..., ONLINE (another player's))`); the guest mirrors it by id as LOCAL in her sandbox (`ADD from the host: ...
  ONLINE (another player's; mirrored as LOCAL in our sandbox)`); her own online requests stay dropped. An older guest: the host
  drops them as before (logged). Round 45: the admission line is logged on each change of `garagerules::AdmissionState`. It reads
  `admitted (no partner known yet)` at start-up and `admitted (the guest mirrors them)` once her CAPS arrived. No hidden run gets a
  runtime online request from the game: the producers `0x1434B3C20` / `0x1434B4660` place other players' vehicles from server data.
  So the dev op `garage 4 [kind] [m]` (host; dev tools and redirected saves only) shapes the game's own spawn request like
  theirs (`OnlineShapedFlags`: `0xC0A`, category 2) at the enqueue, before the gate. The save's online vehicles never pass the
  enqueue: they come through the persistence loader. Before round 44 the guest already mirrored them by exact id as LOCAL; round 44
  added only the `ONLINE` tag to the log lines.
* **Long trips (G84, round 45):** proven (run `20261205-224132-two-games-long-trip` PASS). The user decided on 2026-12-05 that the long trip gets a longer hidden-run
  time limit instead of a split run: a scenario's `timeout` may now be up to 1200 s and the game's lifetime cap follows it
  (`testenv_core.hpp` `RunLifetimeSeconds` / `StepsSeconds`; every run without such a line keeps 360 s; one `waitlog` still waits
  360 s at most). New, test-only:
  * `vehicle_drive 22 <x> <y>` (hidden runs with the save redirect): the truck the host drives goes there in hops of the game's
    vehicle teleport onto the static ground, its life kept whole (a test mover in a sandboxed world). Each hop: 11 bearings x 60 /
    45 / 30 / 15 / 8 m; never more than 8 m lower than the truck stands (a 38-45 m drop in one hop ruined the truck at once in
    the first and third runs: the game's fall damage; 10-18 m drops survived), never deeper into a 300 m keep-out around a BT
    field or the Terrorist Camp Northwest; the gentle hop (grade 0.25, the landing's own slope 0.35, four probe rays) with the most
    progress, else the best progress for its steepness; the truck tilted to the ground it lands on; 15 hops without 5 m nearer
    ends it (stalled) (`vwire::TripChoose` / `TripKeepout` / `TripSlope` / `TripStall`, st_vehicle_wire_tests).
  * `vehicle_drive 25 1`: the next trip goes through route 1's 76 via points (one the truck cannot stand on is skipped after 6 hops) (Mountain Knot City's road rebuilder to the
    Incinerator West of Lake Knot City, 4.1 km). The route comes from the ground itself: scenario `long-trip-survey` (solo,
    `vehicle_drive 23 600 20`: the topmost static ground every 20 m on five 1.2 km squares, run
    `20261205-215809-long-trip-survey`), then the shortest path on that grid whose every 40-60 m step climbs or falls at most 0.2
    m per m, 310 m clear of the keep-outs. bt209 fills the valley north of Mountain Knot City and a ridge rises east of it: the
    path goes west of bt209, over a pass between it and the camp, down to the lowland north-west of the camp and east along the
    valley to the incinerator.
  * `vehicle_share 10 [tol] [1|2]` (reads only): one unit per id within tol. The guest compares her units with the host's table;
    the host marks his units' places before his save (`1`) and compares after his reload (`2`) (`vwire::CompareById`). The mark
    holds only what his save writes: the game's own entry writer (0x142F7CF20) asks 0x142F70020 first, which drops an unowned
    world vehicle (flags & 0x1800 == 0x1000 without bit 31) more than 150 m from the player. Six such trucks / trikes at Mountain
    Knot City were not in his world after the reload in run `20261205-221303` (his own roadster there, bit 31, was): the game's
    own rule, not a mod loss. Those units are logged and left out of the compare.
  * Scenario `two-games-long-trip` (complete-100, the launcher's Local test files, `timeout 1200`): the host drives the save's
    truck along route 1 to within 25 m of (-370, 2170), 2.1 km from where it started and 2 km from the guest, gets off, marks, logs
    the persisted entry, forces a save (`save_guard 1 4`), reloads it (`save_guard 3`); the guest follows; both compare per id
    (0.5 m, no duplicate, nothing missing).
  * Runs: `20261205-205155` FAIL (the straight line over a 700 m ridge; a 45 m drop down its far side ruined the truck).
    `20261205-205941` FAIL (the follower swung +-60 deg around a steep waypoint for 300 s). `20261205-213728` FAIL (leg 1 arrived
    after 281 s of +-40 deg swings, its truck sliding 20-55 m back down the slopes it was put on, level; on leg 2 a 38 m drop
    ruined the truck at once and its detours had crossed bt209's keep-out, whose field went live). Fixed as above.
    `20261205-221303` (the survey route): the trip ARRIVED (116 hops, 290 s, 1.0 m from the target, the largest drop 7.9 m), the
    save, his reload and her follow passed; his per-id compare said DIFFER: the six unowned vehicles above, missing after the
    reload; the far truck was 0.09 m from its mark. `20261205-222306`: ARRIVED again (108 hops, 250 s), the mark left those units
    out, but an area-100 trike the writer also refused came back from its own area's record (extra 1). `20261205-223049`: the trip stalled on the grid's zig-zag up the pass (its vias on 1.1 slopes): those vias became three
    points the truck stood on in the runs before, and a via not 5 m nearer in 6 hops is now skipped (logged). `20261205-223509`:
    ARRIVED (105 hops, 240 s), his compare EQUAL, but the action's result text cut the line before `extra` (the log line is now
    written whole). **Proof:** `20261205-224132-two-games-long-trip` PASS (83 steps, 353 s of the 1200 s limit): ARRIVED 0.9 m
    from (-370, 2170) after 105 hops in 243 s (0 vias skipped, the largest drop 7.9 m), 2069 m from the start; the truck's
    persisted entry at the far place (0.00 m); forced save `finished ok`; his reload and her follow (RESULT for load #2 ok); his
    per-id compare EQUAL (17 reference, 17 ours, worst 0.15 m; 5 units the save does not write left out, 1 back from another
    record); hers EQUAL (18 / 18, worst 0.00 m); the truck at (-369.05, 2169.83) in both `vehicle_dump 3`. Saves unchanged, 0
    game-server writes, the Steam stats guard on in both games. vehicle_real_native stays 0; the guest-parks-far case of the
    roadmap's test (her driving away) is not run.
* **Proof:** `20261205-073817-two-games-garage` PASS (complete-100, the launcher's Local test files; 92 s): 6/6 byte checks in both games; the host's online
  admission line; his PARK; her census EQUAL (roadster 1, truck 16, trike 5, none in a garage; facility -1, slots not compared); her
  trike summon (REQ, his ADD 0x01E001, her exact-id mirror): EQUAL again at trike 6 and 23 units in use, 23 bound in both dumps; her
  store test refused the shared trike with the native line, his passed (his own garage); saves unchanged, 0 game-server writes, the
  Steam stats guard on. `20261205-073315-two-games-garage` (failed at a `waitnew` that should be `waitlog`, fixed): the host announced 9 online trucks
  from the save (`ONLINE`) and she mirrored all 9: her census went DIFFER (truck 10) -> EQUAL (truck 16). Round 45 review: 073817
  did not prove G85's admission. Its wait matched the start-up line, and the counters read admitted 0. The 9 trucks of 073315 went
  through the save load and the exact-id mirror that existed before round 44. `20261205-193424-two-games-garage` PASS proves it with
  step D. The host's `garage 4 2 12` request went `0x0004 -> 0x0C0E`, `ADMITTED (online admitted 1)`, then `ADD truck 0x020000
  (our spawn, entry, ONLINE (another player's))`. The guest logged `ADD from the host: ... mirrored as LOCAL` and an exact-id mirror
  OK (a complete truck 0.01 m from his spot). `vehicle_dump 3`: 24 units, 24 bound in both games. Saves unchanged, 0 game-server
  writes, Steam stats guard on.
* **Not done:** the host-validated store request (no remote store path); fabricate / recycle not found; the store guard on the real
  garage menu (hidden runs cannot drive it: proven through `garage 3` only); the slot compare inside a garage; a runtime 0x800
  request made by the game itself (only the dev-shaped one; her gate dropped 2 of her own in 073817); the host's admitted dev
  unit has no actor (state 0, life -1000: the request carries no online handle; a real producer's does), so his world holds an
  unbuilt unit while her mirror is a complete truck; G84's long trip.

### Roads and signs (round 44, M10 G80 + G81)

Her world had the host's roads only when some later save happened to reach her; signs were not looked at. Code: the census
and the dev op in `native/mod/world_share.cpp` (`ReadPavers`, `RoadCensusLog`, `ReadSigns`, `SignCensusLog`, `DevRoad`, the
public `wshare::Roads`), the road watch in `coop_session.cpp` (`RoadMix` folded into `KeysOf`, `HostRoadEdge` beside
`HostOrderEdge`), the pure part `native/mod/road_rules.hpp` (`st_road_rules_tests`, 59 checks: completion, the summary and its
CRC, the key's mix, the tracker's baseline and edges, the sign key and census). session.ini `road_follow=0|1` (default 1;
`[config] road_follow=N` on its own line). No new message and no caps bit: the road reaches her through the story follow's
own save. No UI.

* **The auto-paver (verified in Ghidra and by the run):** a Stage construction point of type 36 (category 14,
  DSRoadRebuilderConstructionPoint) with levels: its update 0x142CEBE50 moves the others' share (cp+0x524) in with AddOthers,
  so materials raise its level like any contributable structure. On story point 13 all 52 pavers stand at level 1 of 2; level
  2 is the built road. Road id cp+0x520; cp+0x5ED is the road's wear (0 unbuilt, 1 kept, 2 worn: the highway manager's
  fraction 0x142E66FA0 below config +0x4A4), not its completion. The highway manager `[0x147BFA148]` (+0xA0 count, +0xA8
  0x1C-byte entries keyed by road id and area: +0xC percent, +0x15 set) is logged per road, read only. Byte checks (group
  roads: off -> only the road census, the road watch and the dev op are off): 0x142D3F230, 0x142CEC0AE, 0x142CEC0C1 and the
  RIP targets of the highway manager.
* **The host's road watch:** with story_follow=1 and road_follow=1 the host's 1 Hz story probe reads the pavers
  (`wshare::Roads`, SEH-guarded: a fault turns it off with one line). The first read of each world is its baseline (`[coop]
  host: roads (world #n): N auto-pavers, C complete (crc ...); a newly completed one arms the story follow (road_follow=1)`;
  a trigger taken before it is re-based). The pavers seen complete in the world are kept (only added to: a paver the live list
  drops for a moment is no change) and their CRC folds into the story key's major part, so a newly completed paver arms a
  NORMAL story follow (never the low-priority one of the world progress) and, with story_follow_quicksave=1 and a partner
  linked, the follow save: `[coop] host: road completed (auto-paver id N, road R, level L): story follow armed; follow save:
  the game is asked for its own autosave at your next safe point`. Her world gets the road by loading that save.
* **The guest:** nothing new is drawn. She gets the story follow's own native info-log lines (ORD1's follow wait, then
  "Syncing story with the host: their save loads when you are clear"); the roadmap's road banner is not built (native-UI
  rule).
* **Her road contribution (G80 phase B; round 45, the user's decision (b) 2026-12-05: roads work like structures under HOST
  PAYS):** session.ini `road_contrib=0|1` (both games, default 1; `[config] road_follow=N road_contrib=N`; needs
  resource_ledger=1 and host_save=1; `[kit] road contributions (host|guest): ...` at start), the scene CAPS bit `kCap2Roads` =
  4096 (scene_rules.hpp). Her devote at an auto-paver's terminal (the terminal commit's AddOwn on a type-36 point, seen by
  world_share's AddOwn detour) is ONE spend of the resource ledger (section "The host pays for what she spends"): LDG1 kind 5
  (`road`) with the amounts, the material pieces the commit consumed and the paver's id, road id and place; sent until the
  host answers, applied once per spend id (a resend is answered "seen before"). The host's game, on the game thread, applies
  it to HIS paver of the same Stage id (`wshare::HostRoadDevote`; the guards of road_rules.hpp `DecideDevote`: the same road
  id within 5 m, not removing, not built, no level-up running; `ClampDevote`: only what it still needs for its last level)
  through the game's own AddOthers (the silent "others contributed" bucket, as a W2 MATS: no stats, likes or telemetry,
  nothing online), then the game's Status -> QueueLevelUp (the game's own level-up builds the road, and phase A's road watch
  arms the follow); then he pays what his paver took through the ledger (his carried pieces of the same NameCode via
  DeleteBaggage, never below zero, the shortfall logged, his order cargo and hazards never taken; ledger_rules.hpp
  `TrimToApplied`: an excess his paver did not need is not paid). `[world] host: the guest's road contribution (spend #n) on
  auto-paver id P road R level L/M: applied ..., excess ...; his paver invested A -> B, status S` and the usual `[kit] host
  paid for ...: spend #n (a road contribution...)`. **Refused** (his game does not take them now, no paver of that id, another
  road / place, built, a level-up running, nothing needed, a dev devote while his saves are real, a fault): nothing is applied,
  nothing debited, the reason rides in the answer (byte 7), and her game posts ONE native info-log line `Road contribution not
  taken by <host>'s world: <reason>`; an older host (no kCap2Roads) gets nothing: her devote is not sent and not paid, the
  same line. Her own paver keeps her devote until the follow brings his (her sandbox; her save is never the host's). The
  answer carries his paver's numbers after the apply; after her next load her game logs `[kit] guest: after load #n her
  auto-paver id P invested ... level L/M, the host's after spend #n ...: equal (her paver follows his)` (or DIFFER). Test ops:
  `world_sync 20 <id | 0> [material 1..5, default 2 metals]` on the guest (sandboxed saves, dev tools / hidden runs: the pieces
  of that material she carries that fit what the paver still needs, taken off her Sam with DeleteBaggage, her paver's
  AddOthers, sent as a dev road spend: the host applies a dev spend only while his saves are sandboxed); `world_sync 21 <n>`
  (hidden runs, host: refuse her next n devotes as "his game does not take road contributions now"); `dev_cargo 11
  <material> [n]` (the game's own raw material piece); `resource_ledger 3` (the material pieces on Sam). Nothing is uploaded
  (every OTGC write is dropped on the guest; AddOthers sends nothing on the host).
* **The sign census (G81):** the online sign manager `[0x147C12F10]` (+0x28 count, +0x30 DSNetSignboard* array; vtable
  0x143EDCF50; +8 place, +0x74 kind: 0 own, 1 online, 2 others' from the save; +0x80 type), read only (byte checks 0x14346A1CA,
  0x143464A76 and their RIP targets; group signs). `[world] sign census: N signs (own W, online O, saved S), crc ...` at each
  world's load, at a new link session, every 10 minutes (with the Net census) and on `world_sync 19`; the CRC covers the own
  and saved signs on a 1 m grid with their type, so both games' lines compare (online ones differ per game).
* **Proof:** `20261205-065601-two-games-road-follow` PASS (story-pack point 13, the launcher's Local test files): both games
  logged 52 auto-pavers, 0 complete; the host's `world_sync 20 0` took paver 2051 (road 165989191) from level 1 to 2 in 0.8 s;
  his watch armed the follow and the follow save (autosave0 offered 3 s later); she followed (verified) and her census then read
  `52 auto-pavers, 1 complete, 1 worn, crc 0x3DE2214A`, the host's own line. The sign census read crc 0x512B9440 in both games
  (own 1, saved 9; online 18 / 19 differ). Saves unchanged, 0 game-server writes, the Steam stats guard on in both games. The
  first run `20261205-064939-two-games-road-follow` passed too (the same steps, before the sign kinds were renamed).
* **Proof (phase B, round 45):** `20261205-202251-two-games-road-devote` PASS (story-pack point 13, the launcher's Local test
  files; complete-100 has all 52 roads built): both Sams were given one metals piece (NameCode 28921446, 200); her dev devote of
  200 metals at auto-paver 2051 (road 165989191, level 1/2): his paver invested 0/0/0/0/0/0 -> 0/0/200/0/0/0 through the game's
  AddOthers; he paid metals 200 (1 piece deleted, exact match; gone from his Sam 2 s later); her resend answered seen before
  (applied once, paid once); her next devote refused by `world_sync 21 1`: nothing applied or debited, her native line posted;
  after his story save and her follow load her paver read 0/0/200/0/0/0, equal to his (her refused 200 went with the load);
  saves unchanged, 0 game-server writes, the Steam stats guard on in both games.
* **Not done:** phase B through the real paver terminal UI (the detour path is built; the dev op stands in), a devote that
  completes a road, an older host and a shortfall (unit tests only); the sign mirror and the guest's sign request (G81's W1 pattern): not
  built; the roadmap's `two-games-sign-gate` (a sign she places: 0 writes) is blocked: no sign can be placed by the mod or a
  hidden run yet (the create call 0x1434660F0 takes the menu's resource objects; the pad path is unknown). The roadmap's
  ride-truck along the road before and after was not run. A road built in a hidden run reads "worn" at once (its highway
  entry is not set without the server).

### Structure leftovers (round 44, M10 G77 + G78 + G79)

The catapult's landed pods were in no world but the launcher's, six structure types had never been built in a run, and W4
left four leftovers (a refused build lost her tool, a both-at-once pick-up gave two items, decay never ran, the contributor
list). Code: `native/mod/world_share.cpp` (`GuestPodsTick`, `ToolsTick`, `GuestRefund`, `PickGainTick`, `GiveBackGain`, the
pods' ADD path, `world_sync 30 / 31`, `dev_build_remove 0 2`), the pure part at the end of `native/mod/world_rules.hpp`
(`ToolOf`, `ToolFor`, `FindGone`, `FindNew`, `RefundFor`, `BothPickedUp`, `GuestPodIsHers`, `PartnerPrinter`;
`st_world_leftover_tests`, 60 checks since round 45's `GuestPodWho`), the scene CAPS bit `kCap2WorldPods` = 2048 (scene_rules.hpp; an older build gets no
pods, logged once on the host). session.ini (each on by default, `[world] round 44: ...` and `[world] cargo pods: ...` at
start): `world_pods`, `world_partner_printer`, `world_refund`, `world_pickup_one`. No new UI: two native info-log lines.

* **Cargo pods (G77, partly built):** the host's landed pods (type 37, category 15) are now a tracked type: ADD sends them
  like any structure, and her copy is created empty (the stored-cargo list +0x670 is never copied: the contents stay his).
  Her own pods (her launches) stay in her world only: never sent, kept from the digest's removal, one line in her log and
  one native info-log line ("Catapult pods stay in your world in co-op: ..."). Round 45 (review fix): a pod is hers only
  with positive evidence (`GuestPodWho`): her enqueue's pod branch saw it, or it was first seen after this world's first
  snapshot and was not in the world-load census. Never hers: a pod of the world-load census (the copied save: her log
  says `cargo pods at world load (the copied save, the host's): N`), one bound / a mirror waiting to bind / judged his
  before, one whose host id was in his digest / ADD / REM or whose bucket equals his last SUM's. Not judged on a census
  the binding predates. (A digest binds only the buckets that differed, so "not bound" alone never meant "hers".) Her GBUILD of a pod type is refused by the rules (never created
  in his world). **Found:** an empty dev-built pod (`dev_build 37`) is removed by the game at once (the removal bits within
  0.1 s, gone within 2 s: `world-pod-probe-solo`), so it is never ADDed; a pod mirror needs a real launch with cargo, which
  a hidden run cannot drive. **Not built:** refusing her launch itself (her pod stays hers instead), the flight drawn as a
  prop, the pod's contents as host-owned cargo (M9's table).
* **The never-run types (G78):** catapult (12), jump ramp (44), chiral bridge (41), bridge 30 m (31), bridge 45 m (34) and
  safe house (3) through `dev_build` on the host: each ADD, mirrored in her world by the host's id ('loaded'), equal
  counts, level 1 -> STATE, DUR (the catapult 359975 -> 596 s in her world) and REM manual (the dismantle animation in
  hers). Not run: reload per type, the PCC UI build of each, a jump-ramp vehicle run, the chiral bridge's runtime state.
* **The printer (G79):** `world_partner_printer=1` (the default) keeps the host's print slot for her builds: the run
  without it (`world_partner_printer=0`, opt-in) showed her structure starts its build-up (0x0EF9630C) but never reaches
  level 1 in his world. With it her dev shelter reached level 1 in 26 s. "Mirror without the printer queue" is therefore
  not the default: the queue is what drives the build-up.
* **Refund (G79):** with each census (500 ms) her game reads her build tools (PCC, ladder and climbing anchor pieces, by
  NameCode); a held build keeps the snapshot from before it. When the host refuses it (REJ), the tool that fits the type and
  is now missing goes back to HER Sam (`guestkit::GiveToSam`, her sandbox), once per request id; ambiguous or unknown = no
  refund. A dev build took no tool (`nothing to give back`). Nothing reaches the host's world or save. With guest_kit=0 the
  host's PCC ledger debit is not credited back (needs the user's choice: host pays). `world_sync 30 n` (hidden runs, host)
  refuses her next n builds for the test.
* **Both picked up at once (G79):** her pick-up's evidence is the new ladder / anchor piece her game gave (the newest
  census snapshot that lacked it, within 15 s). When the host's REM `pickup` arrives for a structure she had already asked
  to remove (her REMREQ sent, her copy gone), the host kept his item and she gives back the piece her game gave
  (`cargostrip::KitDelete`, her sandbox): one item in all. Built and unit-tested, not run.
* **Decay (G79):** `dev_build_decay <id> 0` (DUR 0 reaches her), then `dev_build_remove 0 2` (the removal bits, as the
  game's own collapse sets them): the host classes it `decay` and her copy goes (`REM ... decay: removed gid ... (removal
  bits)`). Found: durability 0 alone posts only 0x02A2C700 (arg 0) and the game did not remove the shelter within 40 s.
  Evictions are still not run.
* **Contributors (G79):** `[world] host: contributor: <name> built / contributed to / repaired hid N (...) (log only, no UI
  row)`. A UI row is skipped (native-UI rule).
* **Proof:** `20261205-185411-two-games-world-structures` PASS (complete-100, the launcher's Local test files, 171 steps):
  all of the above; saves unchanged, 0 game-server writes, the Steam stats guard on in both games.

### Enemies: the per-GUID id table and her reinforce guard (round 45, M11 G87 + G88)

In the open world a mirror is bound only when the host's enemy of that actor id has the same GUID in her world
([enemy-sync.md](enemy-sync.md) 34). The host sends his census's {actor id, GUID} pairs (IDMP on the reliable combat channel) at
the link start, on each census change and every 30 s; she judges each id (bound / host only / moved / collide), adopts his print
once her table is complete, and releases any mirror whose verdict changes. Host-only enemies are logged only (no marker: the
native-UI rule). While her sync is on in the open world, her sandbox's own reinforcement calls (`RequestMuleReinforce`,
`RequestReinforceForEachRoute`) are refused (byte-checked MinHook detours; off with a log line when a check fails). The scene CAPS
bit `kCap2EnemyIdtab` = 8192 (caps2 `0x3FFF`); an older peer gets no table (logged) and the equal-print gate applies as before.
session.ini `enemy_idtab=0|1` and `enemy_reinforce_guard=0|1` (both default 1; `[config] enemy_idtab=N enemy_reinforce_guard=N`);
the launcher writes neither. Debug action `enemy_sync 10` ([debug-actions.md](debug-actions.md)). Hidden test
`two-games-enemy-demens` (Demens, G88; runs `20261205-231448` and `20261205-231931` PASS).

Round 45 review fix: her adopted print is the ENEMY key only (her enemy beacon and SCB1 headers, and enemy_combat / enemy_phit
HIT, RES, OUT, PLACE, PHIT: `esync::GateView::key_guids`). Every other "same world" check (bt_sync KILL, bt_void VOID2, odradek
scans, including the host's gates on his real save) uses each game's OWN print again (`GateView::guids`). She adopts only with at
least 1 pair and 50 % of the host's pairs and of hers bound (kept down to 25 %), and never while his world has moved on without
hers: his beacon now carries his world load counter (SEH1 bytes 16..19, 0 before; an older build ignores them), and once his
counter (or, from an older host, his print) differs from the one she adopted in her current world, the adoption is dropped and
refused until her own world changes (her follow load). Proof: `two-games-enemy-demens` `20261206-024901` PASS (the moved-world
test `enemy_sync 10 3`), `two-games-bt-kill` `20261206-025116` PASS.

The host decides every death (round 45, M11 G90; [enemy-sync.md](enemy-sync.md) 35). His dead enemies go to her as CORPSE (SCB1
type 14: lying, carried, hidden, unloaded, gone, alive again; where it lies) and her mirror stays a corpse lying where his lies,
posed with his lying frame (kept from his SEP1), frozen again lying when she comes back to it, hidden while he carries it, given
back hidden once his is hidden, unloaded or gone (incinerated, voided, removed). His corpse's necrosis voidout reaches her as the
blast only; never a crater on her side. The scene CAPS bit `kCap2EnemyCorpse` = 16384 (caps2 `0x7FFF`); an older peer gets no
CORPSE (logged). session.ini `enemy_corpses=0|1` (default 1); the launcher writes none of the keys here. Debug action `enemy_sync
11` ([debug-actions.md](debug-actions.md)). Hidden test `two-games-enemy-corpse` (run `20261205-235925` PASS).

She kills every enemy (the user's decision, 2026-12-06; round 47 M13 D1, [enemy-sync.md](enemy-sync.md) 35.4).
`enemy_hits_lethal=1` and `boss_hits_lethal=1` are the defaults: her lethal rounds on a host-owned enemy are applied on the host
until his OUTCOME dead, and the kill counts as his, in his save. Her kill of an enemy SHE owns (ownership by proximity) happens
in her world; the host keeps her SEN1's dead verdict until the enemy comes back to him (her newest frame may lose it when her
copy unloads) and then kills his copy with the game's outcome setter (k 3), once; his corpse then goes to her as above, and her
own corpse becomes a mirror of it only once his copy is dead too (never a corpse posed from a live MULE). The opt-outs act only
with `enemy_hits_lethal=0`: her lethal round is refused with ONE native info-log line the first time ("Co-op: lethal rounds have
no effect on enemies here (non-lethal weapons work)"; G89), `enemy_owned_lethal_guard=0|1` (default 1) drops her lethal rounds on
the enemies she owns (her world never makes a corpse of its own) and `enemy_hits_lethal_stagger=0|1` (default 0) sends them as
non-lethal staggers. Hidden tests `two-games-enemy-own-lethal` (run `20261206-101234` PASS) and `two-games-enemy-own-lethal-off`
(run `20261206-101527` PASS, `enemy_hits_lethal=0`). A real weapon kill is not run (no hidden-run op equips a lethal weapon on
her).

Tie-ups hold and carried down MULEs (round 45, M11 G91 + G100; [enemy-sync.md](enemy-sync.md) 36). A tied MULE got up after
about 21 s because the game's restraint gauge decays for the camp's MULE types; the owner now fills the gauge once and keeps it
full for `enemy_tie_keep` s after a tie-up by the partner (session.ini, default 60, 0 = the game's own decay; whether 60 should
stay the default is the user's choice), then the game's own decay runs. A bola HIT (attack 0x102 within 60 m) counts as her
tie-up's fallback evidence. The host's knocked-out, asleep or tied MULEs go to her as CORPSE entries flagged `kCorpseDown`:
her mirror is hidden while his Sam carries one and shown at the drop. Her pick-up of a host-owned mirror is refused, with ONE
native info-log line per session ("Co-op: this MULE is the host's; it can't be carried here"). The scene CAPS bit
`kCap2EnemyCarry` = 32768 (caps2 `0xFFFF`); an older peer gets no down entries (logged). session.ini `enemy_carry=0|1` (default
1, needs `enemy_corpses`); the launcher writes neither key. Debug actions `enemy_restrain <id> 3`, `enemy_sync 12`
([debug-actions.md](debug-actions.md)). Hidden test `two-games-enemy-restrain-real` (run `20261206-003427` PASS).

Round 45 (M11 G92 + G93 + G97, [enemy-sync.md](enemy-sync.md) 37): her melee, rams and thrown cases on a host mirror go as HITs
classed by source (a ram ONE HIT per 800 ms; a thrown case hers within 40 m; rams are lethal by their entries: applied with the
default `enemy_hits_lethal=1` since 2026-12-06, refused with 0). The PHIT relay also carries a MULE's push 0x15E, the ElectricZone 0x17B and grabs (a held escape:
MulePush 0x170 on her Sam) to a partner whose scene CAPS says `kCap2EnemyMelee` = 65536 (caps2 `0x1FFFF`); an older peer gets
none of them (logged once). On HITRES her game logs the hit feedback, and the mirror she hit is posed first on the host's frames
(no local stagger, no HUD marker yet). session.ini `enemy_melee_more=0|1` and `enemy_hit_feedback=0|1` (both default 1); the
launcher writes neither key. Debug actions `enemy_hit_send <attack> -1|-2|-3`, `enemy_tgt 14 9 <attack | 0>`. Hidden test
`two-games-enemy-melee` (run `20261206-010709` PASS). Review fix: her Sam's push 0x15E on a mirror is her body against it, not a
punch: always dropped, never a HIT (`erules::PushAttack`; review 2: not even in her punch's frame), so brushing a
mirror never shoves the host's MULE; her pad X lands as 0x117 (run `20261206-032042` PASS: one press, applied on the host). Issue #30: since that push is dropped a mirror never gave way to her body, so her melee step carried
her into it and out at its back or side; session.ini `enemy_mirror_separate=0|1` (default 1; the launcher does not write it)
keeps a mirror's drawn place 0.6 m out of her Sam's body, as a vanilla MULE yields, and changes nothing in the HITs
([enemy-sync.md](enemy-sync.md) 40; run `20261209-171719` PASS).

Round 45 (M11 G94 + G95 + G98, [enemy-sync.md](enemy-sync.md) 38): the co-op pause policy. A game in its pause menu, the cuff
map or a system pause (a load too) sends the stop state on its poses (`kPoseStopped`; a 2 Hz keepalive while its Sam sleeps in
a menu), and the partner's body stays while it is fresh. While the guest's game is stopped (up to `enemy_pause_keep_s`,
default 120), her camps stay hers: no take, no silence, range or proximity back. The game that waits gets ONE native info-log
line per stop ("Co-op: your partner paused: the fight near her waits" / "Co-op: the host paused: the enemies near you wait").
Ownership is still reset by a host save, and 'pause both' is not built (the user's choice). Her world's alert of a camp the
host owns (its CP phase Caution or above, every member a frozen mirror of his, her Sam within 150 m) goes to the host as SCB1
ALERT to a partner whose scene CAPS says `kCap2EnemyAlert` = 131072 (caps2 `0x3FFFF`); the host raises his members to at most
Caution. A partner's replayed rounds make no AI noise in this world (`shots_replay_noise=0`). session.ini
`enemy_pause_keep_s`, `enemy_camp_alert=0|1` (default 1), `shots_replay_noise=0|1` (default 0); the launcher writes none of
them. Debug action `enemy_sync 13` ([debug-actions.md](debug-actions.md)). Hidden test `two-games-enemy-pause` (run
`20261206-015208` PASS).
Round 45 (M11 G99, [enemy-sync.md](enemy-sync.md) 39): MULE trucks. A host MULE truck the guest sees driven by its MULE (the V3
follower) is tested against her Sam by the same vehicle-hit path as the partner's vehicles (the MULE slot, attack 0x157): her own
game decides the hit and knocks her down natively; the host gets a log-only STH1 ram report (crash 2) when his scene CAPS says
`kCap2TruckRam` = 262144 (caps2 `0x7FFFF`); an older host is sent nothing (logged once). The ram is never lethal by the mod
(a lethal ram needs the user's choice). A MULE that gets out of a V3 truck on the host is seen out by its position clear of the
truck (the host's stale in-vehicle flag no longer holds it), and her seated mirror leaves the truck by the new `seat_exit`
lease verdict (clear of her truck, or after a 3 s exit wait). A parked MULE truck she drives is a shared vehicle (VOWN owner
guest), followed in the host's game and kept shared when she gets off. session.ini `enemy_truck_rams=0|1` (default 1; the
guest, with `vehicle_mule_v3=1`); the launcher does not write it. Debug actions `vehicle_hit 3`, `vehicle_hit 13 [m] [right]`.
Hidden tests `two-games-truck-ram` (run `20261206-022239` PASS) and `two-games-truck-board` (run `20261206-022105` PASS).

### Throws (round 46, M12 G101)

Throwables are seen on the other screen. Each game watches the throwables its world initializes with one MinHook detour on
DSThrowable's MsgEntityInit handler `0x14292CB20` (byte-checked with the class's message table entry `0x144BDF3B0` -> thunk
`0x14294E5A0`, DSJavelin's own init calling it at `0x142DFB849`, the ejector's weapon id write at `0x14291A85F` and GetThrower
`0x1435FCDB0`; a failed check logs `[throw] ... NOT watched: <why>` and nothing is sent). The detour calls the original and only
notes the object; the game thread reads it fault-free: its class (DSThrowable, or DSJavelin: a MULE's spear), `+0x430` the
EDSWeaponId, `+0x431` the ammo byte, `+0x358` the thrower (- 0x20). Sent (THR1 on the reliable combat channel 6, 52 B, every
100 ms in flight and 500 ms lying still, then an end): this game's Sam's throws (grenade, hematic, electric, smoke, EX, launcher
shells) and, in the world that runs them, its enemies' spears and grenades (an enemy: a Humanoid that is not a player, or an
entity with `DSNpcWeaponComponent` / `DSMuleComponent`; never a frozen mirror; on the guest only an enemy she owns); within
200 m of this Sam; at most 8 tracked. Only to a partner whose scene CAPS carries `kCap2Throw` (0x80000, caps2 `0xFFFFF`); an
older peer gets none (logged per throw).

The receiver draws each as a collision-off cutscene prop of its model (partner_gear's `w_grenade`, `w_blood_grenade`,
`w_electric_grenade`, `w_smoke_grenade`, `w_multi_rod` for a spear; EX grenades, shells and enemy grenades use a stand-in,
logged) placed every tick at the newest sample moved on by its velocity (`Predict`, at most 0.15 s ahead), hidden at the end
(`ended (burst|lost)`). Props come from a pool (loaded on first need or by `throw_sync 2`, kept 120 s); their collision is
checked every second. Nothing on the receiver creates a throwable, an explosion, smoke or damage: area damage stays in the
thrower's world. Her grenade's blast on a frozen mirror of a host MULE is named hers by the HIT capture's throw rule
(`throwrules::ThrowOurs`: a player throwable's attack with no attacker of hers in the context, her newest throw within 15 s and
30 m of the mirror; ElectricZone 0x17B only after an electric throw) and goes through the existing HIT relay; the host applies it
once (the HIT's dedupe) through the game's own path. A blast whose attack does damage (the lethal grenade 0x0D: 2000) goes through
with the default `enemy_hits_lethal=1` (since 2026-12-06) and is refused with 0; the electric grenade 0x11 (damage 0, stun 750)
is applied.

session.ini `throw_sync=0|1` (default 1, `[config] throw_sync=N`; the launcher writes none). Debug action `throw_sync`
([debug-actions.md](debug-actions.md) "Throw sync"); capture test `enemy_hit_send <attack> -4`. No icon, banner or marker (the
native-UI rule). Code: `native/mod/throw_sync.{hpp,cpp}` (from player_sync's tick after `shots::Tick`), the pure part
`native/mod/throw_rules.hpp` (`st_throw_rules_tests`), the queue in link (`PopThrow`), the props through
`gear::BeginPropByKey` / `gear::AdoptLooseProp`. Hidden test `two-games-grenades` ([hidden-testing.md](hidden-testing.md)).
Not built: the burst's explosion effect on the receiver (the Explosion entity is built from an ExplosionResource; RE leads
`0x1435FA650`, the throwable's MsgTriggerProjectileExplosion, and the ejector `0x14291A750`), a real smoke throwable on the host
for her smoke (so his MULEs still see her through her smoke), the bola rope (DSBolagunRopeEntity), sticky bullets
(DSStickyBulletEntity), rockets and thrown cargo in flight (separate classes, not watched). Round 47 (M13 G111): the DSShell
class (the war sections' launcher and airplane shells) is watched by a second detour and replayed from the host only: see "War-section
gimmicks".

### Held items the receiver does not own (round 46, M12 G102)

Her kit drifts from his (G62 keeps her own), so before this round the partner's hands looked empty whenever the receiving
game had no weapon entity of the item: the held clone (docs/real-partner-body.md section 31) is made from the receiver's own
copy of the item's DSWeaponEntityResource, and `held::Create` logged `not in our own inventory`. Now, for a weapon resource
the partner's STR1 names (path + GUID) that this game does not own:

* **Streamed by GUID** (`held_stream=1`, the default): the receiver loads the item's own DSWeaponEntityResource through the
  game's streaming manager exactly as the Hey relay loads Fragile's line (a StreamingRef `{path, GUID}` copied into the local
  player's manager: the String ctor / dtor `0x14190AA00` / `0x14190AD20`, the StreamingRef copy `0x141DDB460`, the release
  `0x141DE4320`, the manager's register `0x141DE3F30` through vtable `0x143C1DEC8` +0x10; all byte-checked once, a mismatch logs
  `[gear] held items: byte check FAILED for the stream (...)` and the class fallback below is used). The loaded object must be
  a DSWeaponEntityResource with the asked GUID; the held clone is then made from it as from our own (no DSWeaponEntity is ever
  made; the same filtered components and handler swap). A loaded reference is kept for the game run (the clones' resource;
  at most 8 items); a load that does not finish in 20 s is released and asked again after 60 s (`heldrules::StreamStep`).
  Our own copy is still preferred (exact, then another level of the same item).
* **Class fallback prop** (the stream off, its checks failed, timed out, or the clone refused; or `held_stream=2`): the
  item is drawn as the cutscene prop of its class (`heldrules::ClassOf` / `FallbackPropKey`: a handgun-sized gun, the sticky
  and maser guns too, as `w_hand_gun`; a long gun or a launcher as `w_assault_rifle`; a grenade as `w_grenade`); a tool or an
  unknown item gets none (a gun in place of a ladder would mislead). `[gear] prop n '<path>' (<class>): no held clone here
  (...): drawn as its class fallback prop 'w_hand_gun'`.
* **Logs:** `[gear] held items: streaming '<path>' xxxxxxxx... by GUID (an item we do not own): StreamingRef registered (#n)`,
  `[gear] held items: '<path>' streamed in 0.00 s: DSWeaponEntityResource <p> (kept for this game run)`, `[gear] held clone
  <e> (Entity, representation EntityRep) of resource <p> (streamed by GUID: an item we do not own)`; `gear 26` (status) adds
  the stream's counters and slots.
* **The maser gun's classification** (the other half of G102): each game's shots module logs, for every item its Sam held,
  the rounds captured through the bullet system's Enqueue and sent while held (`[shots] our hand weapon '<name>' (weapon id
  N, <class>) put away after t s: n round(s) captured, m sent while held: <verdict>`; `shots 0` adds the hand weapon and the
  maser tally). Result (run `20261206-044552`): the maser gun (weapon id 90), fired with LT + RT and infinite ammo (its arc
  and HUD `Maser Gun 29/102` on her screen), put **no** record through the Enqueue in 9.2 s, while the assault rifle's slot
  (the control) captured and sent 6 rounds; so shot sync does not draw the maser's discharge on the other screen (its
  effect is the weapon's own `DSElectricDischargeComponentResource`, dropped from the clone). The coating spray's mist does
  go through the Enqueue (10 records, attack 0) and is never sent (shot sync's filter).

session.ini `held_stream=0|1|2` (default 1, `[config] held_stream=N`; the launcher writes none). Debug: `gear 26 5 <0|1|2>`
(the mode), `gear 26 4 <0|1>` (hidden runs only: our own resources ignored, every clone streamed). No icon, banner or marker
(the native-UI rule): the item itself in the partner's hand. Code: `native/mod/held_items.{hpp,cpp}` (the stream),
`partner_gear.cpp` (`HeldBegin`, `SetPropFor`'s fallback, `held_fb`), `shot_sync.cpp` (`NoteHandWeapon`), the pure part
`native/mod/held_rules.hpp` (`st_held_rules_tests`). Hidden tests `two-games-held-stream` and `two-games-maser-shots`
([hidden-testing.md](hidden-testing.md)). Not built: drawing the maser's discharge (or the sticky gun's shot, a
DSStickyBulletEntity, G101's list) on the other screen; a held clone's own pose for a streamed item matches our own
clones' (its skeleton's joints), not checked frame by frame.

### BTs that sense the partner (round 46, M12 G103 + G104)

Each world runs its own BT gameplay for its own Sam, and ds.exe's gazer update (FUN_142995210) measures the local player only:
+0x204 is the distance to FUN_14283EC70()+0x270 and the NEAR bit 0x1000 is set at 0x142995C6A (state 0, +0x204 within the
trigger radius [+0x388]+0x98, no 0x400000). So no gazer of the host's ever sensed the guest's body, and a mission's scripted
field that exists only in his world was invisible to her. bt_sense (`native/mod/bt_sense.{hpp,cpp}`, a BT feature module on
bt_sync's BTS1 relay; the pure part `native/mod/bt_sense_rules.hpp`, `st_bt_sense_rules_tests` 122 checks):

* **Sensing (G103, both roles, 4 Hz, reads only):** each of this game's gazers (bt_sync's census) against the partner's body
  with the game's own rule (`sense::Sense`: state 0 or 2, not dead (flags 0x8 or health <= 0), not skipped by +0x1B4
  0x400000, her body within the trigger radius; released beyond it + 2 m). A rise / fall is logged (`[bt] sense: host: rise
  #n: this game's gazer loc L (field F name) senses the partner's body d m from it (trigger, state, flags), you D m from it;
  its realized copy reacts here (bt_mirror)`). While one senses her (bt_sync 2), the entry goes to bt_mirror as a local
  entry (`mirror::LocalSense`; a fresh GZST2 entry of hers for the same gazer wins), so the realized copy reacts exactly as
  for her GZST2 (docs/enemy-sync.md 26.8): the agitation pair, kind, the turn toward her body, FOUND / catch / caught dropped
  (no hunt, no catch, no GameOver). The host posts ONE line in his game's info log (`A BT senses <guest>`, at most one per
  30 s). Nothing else of the host's real save changes: the mirror's cosmetic writes are read back on release.
* **HGZ (the host only; BTS1 type 17, channel 6; 32 + 24 B per gazer, at most 8):** once a second while any (at once on a
  new rise), his live gazers within 60 m of her body, the nearest first (field, locator, place, "senses her", his own NEAR,
  realized, distance), then one message with n 0 and the end flag. Sent only to a guest whose scene CAPS carry
  `kCap2BtSense` (0x100000; kCap2Known `0x1FFFFF`; the BTS1 hello's u16 caps are full); an older build gets nothing.
* **Her side:** each entry is compared with her own census by field + locator: `live in your world too` or `NOT in your world
  (host only)`. A "senses her" rise posts ONE line in her info log (`A BT in <host>'s world senses you`, 30 s), unless her own
  copy of that gazer senses her too (its NEAR bit within its trigger + 10 m): her game warns her itself then.
* **Host-only gazers (G104 short term):** while any is listed, a host-only episode: ONE info-log line per episode (`BTs in
  <host>'s world near you, not in yours: route D`) and, on a host_save=1 guest with `bt_sense_marker=1`, ONE of her game's
  own user markers (the map's route pins, through dev_tools' byte-checked pool / add / remove, as the ping and the partner
  marker; a route letter none of her markers uses) on the nearest one, moved once it is 10 m off (at most once a second),
  removed 5 s after the last host-only gazer, on a load, link loss, a save of hers or the session's end. The ping relay never
  sends it (`bt::sense::OurMarker`). Never on the host or a real-save guest (user markers are saved with the world).

session.ini `bt_sense=0|1` (default 1; needs bt_sync), `bt_sense_marker=0|1` (default 1); `[config] bt_sense=N
bt_sense_marker=N`. Debug: `bt_sense 0` (status and the sensing records), `bt_sense 1 [m]` (hidden runs, the host: a test
host-only entry, loc 7E570001, m north of her body, once a second for 10 s, then the end). No custom UI (the native-UI rule):
the roadmap's toast and banner are the info-log lines; the host-only gazer is the game's own user marker. Hidden test
`two-games-bt-sense` ([hidden-testing.md](hidden-testing.md)): `20261206-051339` PASS. Not built: a hunt on both from the
host's sensing (round 47 built the host's half: "A real hunt from her body" below); mirror copies of host-only gazers in her world (spawning a gazer is not
reverse engineered); the long-term relay of scene activation facts; the game's own Odradek / BB warning on her side for a
host-only gazer (no call found). Not run: a real mission-only field (story points 10 / 11).

### A real hunt from her body (round 47, M13 D3)

The user's decision (b) of 2026-12-06: when a gazer of the HOST's world senses her body (the rules above), his world starts its
own real hunt, as if that gazer had found a Sam. Built in bt_sense (`HuntPass`, the pure part `sense::HuntDecide`,
`HuntEpisodeStep`, `HuntOpenArea` in `bt_sense_rules.hpp`; `st_bt_sense_rules_tests` 199 checks):

* **The game's own path (RE):** the gazer's action handler FUN_1429C49D0, case FOUND (hash 0x6221E6CB, compare at
  0x1429C4BCF), takes the local player's place (FUN_14283EC70 +0x270), posts an announce event when no hunt is up, then calls
  the hunt start FUN_1429B8D60(hm, pos, gold, arg) with hm = [0x147BECBD0] (args loaded at 0x1429C4ECC, call at 0x1429C4EFA:
  gold = [comp+0x108]+0xAC, arg = [[comp+0x110]]+0xCF & 1). FUN_1429B8D60 takes hm+0x128's lock; with no area up,
  FUN_1429B9180 builds one from the mode's prefab (init FUN_1429BEB50) and hm+0x140 holds it; with one up it only moves it.
* **The call:** the host calls FUN_1429B8D60 itself at her body's place with the sensing gazer's own gold / arg (read from its
  DSGazerComponent, checked against the actor), under SEH. Byte checks before the first call (5 sites: the prologue, the
  FOUND argument block, the FOUND hash compare, two rip targets: `[bt] sense: host: hunt start byte checks 5/5 ok`); a failed
  check or a fault turns the hunt off for the session with one log line. The FOUND case's other steps (the announce event,
  comp+0x50, the group-8 broadcast 0x7989539c) are not called.
* **When (`HuntDecide`):** a gazer senses her body 5 s in a row (or the mirror dropped its own FOUND), at most one start per
  sensing episode (the first sensing to 10 s after the last), at most one per 60 s, only with no hunt up (hm+0x140 empty) and
  the hunter manager ready; never in a load, cutscene, carry, game-state hold (bits 9 12 13 14 15 22 26 29 34 42), a section,
  nightmare, Frange or boss area (open areas 0-400 only), in another area than hers, while she is down / dead / loading / fast
  travelling / in trouble with her own world's BTs, while he is hunted, with the host within the gazer's trigger + 5 m (his own
  gazer decides then), nor for a real-save guest. A why-not line on change: `[bt] sense: host: hunt from her body (episode
  #n): not now: <why>`.
* **Logs:** `sensing episode #n: ...`, `HUNT START #n from her body (episode #m): gazer loc L (field F name) found her: <why>
  (...); the game's own hunt start FUN_1429B8D60 at her body (x, y, z) gold g arg a returned 0x.., hm+0x140 0x0 -> 0x..: the
  hunt runs in this world`, his info-log line `BTs found <guest>` (native UI), then `hunt #n from her body: down after t s`.
* **Her side:** HGZ's new flag kHfHunt (4) while his hunt from her body is up, sent only to a guest whose CAPS say
  `kCap2BtHunt` (0x2000000; kCap2Known `0x3FFFFFF`; an older decoder refuses an unknown flag, so an older guest gets none):
  `[bt] sense: guest: the host's world hunts at your body (#n ...)` and one info-log line `BTs in <host>'s world found you`.
  His HUNT (bt_hunt) is meant to reach her as tar through bt_tar, as for any hunt of his.
* **Her body is never pulled:** the crowd's grab, the hands and a catcher's bring act on FUN_14283EC70 (the local player, his
  Sam) only; her drawn body has no game object those paths take.
* **What the runs showed (honest):** the game ENDS that hunt itself after 0.3 s. The crowd targets the local player (crowd
  +0x140 empty -> FUN_14283EC70); the hunter tick FUN_1429E29E0 flags a target outside the crowd radius (+0x278 around +0x260)
  and a flagged crowd with no members is ended through FUN_1429B9660. Both legs of `two-games-bt-sense-hunt` (the host 47 m
  and 30 m from the gazer, 50 m and 16 m from her body) logged `down after 0.3 s (hm+0x140 none: the game ended it)`, so no
  HUNT and no tar reached her, and the start re-realized the sensing gazer once (the mirror off "state != 2", back 1 s later).
  A hunt that lasts needs his Sam within the crowd's reach of her body, which the trigger + 5 m guard almost excludes. Round 48
  (below) makes it last.
* **The hold (round 48, the M13 D3 carry-over; `HoldStep` in `bt_sense_rules.hpp`, `st_bt_sense_rules_tests` 241 checks):**
  RE: the hunt's crowd component keeps its target as an ACTOR ID at comp+0x140 (FUN_1429BEB50 copies it from the start's argument
  block, which FUN_1429B8D60 fills with the actor registry's vt+0x40: the local player's id, 0 in the runs). The crowd tick
  FUN_1429E29E0 reads it each tick (0x1429E2A71): a type-0 id is the player (his Sam or his vehicle: the grab gauge, the hands,
  the "hunters at Sam" counts); it looks the id up in the registry (FUN_1422FA980 at 0x1429E2E62) and sets comp+0x228 ("the
  target is outside the radius +0x278 around +0x260", 0x1429E2EFD) only for an id the registry resolves; the decision
  FUN_1429E5D50 ends a crowd whose +0x228 is set with no members through FUN_1429B9660 (0x1429E6C34). The crowd's own constructor
  (0x1429B44F0) and the registry ([0x144AF1150]) use 0x1FFFFF as "no actor". So the host writes 0x1FFFFF over the player id
  while her body is within the crowd's reach (the radius, at least 20 m, + 5 m): the crowd then hunts round its own place (the
  area entity's transform: her body's place, where it started), the player-only steps are skipped and the radius end cannot
  fire. One u32 the game reads as an id (masked, compared, refused by the registry lookup first), never as a pointer; written
  only over the exact player id the game wrote at the start (read first, type 0), on a plain or gold crowd (kind 0 / 1 / 2), and
  read back. Option (b), her partner body as the target id, is not possible: her body is a cutscene-actor entity, not an actor
  of the registry. 9 byte checks before the first write (`[bt] sense: host: hunt hold byte checks 9/9 ok`: the tick's read and
  type test, its registry load and call, the radius read, the +0x228 store, the decision's end test, the constructor's
  0x1FFFFF, the registry's no-actor value); a failed check or a failed write turns the hold off for the session.
* **The hold lets go** (the player id written back while comp+0x140 still holds 0x1FFFFF, then the game's own rules decide: his
  Sam outside the radius ends it, inside it stays his own hunt) when she leaves the crowd's reach, is down, her pose is over 3 s
  old, she is in another area, after 2 min (her drawn body is never caught, so nothing else would end it), on a link drop or the
  partner gone, with `bt_sync 0`, at an emergency stop. A load drops it without a write (the crowd goes with the load); so does
  the game ending the hunt or writing another target. Logs: `hunt #n from her body: its crowd listed at +t s: kind k, target
  actor 0x.. (type 0: the player), radius r m, ...`, `HOLD on at +t s: its crowd (kind k) targets 0x.. (the player) -> 0x1FFFFF
  (no actor): it hunts round its own place; ...`, `HOLD off after t s (<why>): its crowd's target 0x1FFFFF -> 0x.. (the player
  id, as the game wrote it); the game's own rules decide now`, `HOLD dropped after t s (<why>): no write`; the watch line adds
  the target, +0x228 and `hold on|let go|off`.
* **The 3 s rule (round 48):** his info-log line (`BTs found <guest>`) and HGZ's kHfHunt (so her `BTs in <host>'s world found
  you`) go out only once the hunt has lasted 3 s (`hunt #n from her body: it has lasted t s (held round her body | not held):
  the info-log line now, kHfHunt to her`); a hunt the game ends sooner logs only `hunt #n from her body: started and ended by
  the game after t s (...): no info-log line, no kHfHunt`.
* **What the round 48 run showed** (`20261206-120809-two-games-bt-sense-hunt` PASS): hunt #1 (his Sam 47-55 m from her body)
  held at +0.00 s (the crowd listed in the start's own tick, kind 0, target 0x0), up 13.3 s with radius 3 -> 15 m, members 0-1,
  +0x228 0 throughout; her side: `partner hunt UP`, bt_tar's record in at her body, `Sam in it (+0x844 0.507)`, `+12.3 s: Sam
  inside yes ... +0x844 0.985`, her kHfHunt line and info-log line at 3 s; she went west: `HOLD off after 13.2 s (she left the
  crowd's reach)`, the game ended it 0.14 s later, her CLEAR. Hunt #2 (his Sam 16 m from her): kind 1, held, radius 3 -> 30 m,
  still up and held at +14.4 s when the run ended. Saves unchanged, 0 game-server writes, the Steam stats guard on.

session.ini `bt_sense_hunt=0|1` (default 1, the launcher writes none; 0 is the opt-out); `[config] ... bt_sense_hunt=N`;
round 48: `bt_sense_hunt_hold=0|1` (default 1; 0 is round 47's start only: `[bt] sense: host: hunt hold on|off (...)`).
`bt_sense 0` adds `[bt] sense: hunt from her body: on|off; starts n, fail f, episode #e ...; last: <why>; lasted 3 s n, short s;
hold on|off (checks ok|FAILED|not run): holds h, let go l, dropped d, fail f[, held now]`. Hidden test
`two-games-bt-sense-hunt` ([hidden-testing.md](hidden-testing.md)); `two-games-bt-sense` now sets `bt_sense_hunt=0` (its
sensing-only proof). No custom UI: the info-log lines only.

### Catcher fights after a capture (round 46, M12 G105)

Each world runs its own catcher AI (there is no lever that freezes one), so a shared open-world catcher fight is shared by
LIFE (design35b S3b "link"): the host's catcher is the real one, hers follows it. bt_catlink (`native/mod/bt_catlink.{hpp,cpp}`,
a BT feature module on bt_sync; the pure part `native/mod/bt_catlink_rules.hpp`, `st_bt_catlink_rules_tests`, 321 checks in round 47;
docs/enemy-sync.md 26.9):

* **The host** takes her relayed hits on his catchers (BHT1, class catcher_base 5 or quad 4, with `kBhtMeasured`; boss_share's
  BHT1 drain hands these classes over). Each hit seq is applied once (a 64-entry ring), gated by `catlink::HostGate`: the link
  on, a live record of that key with its DSCatcherBaseComponent, not dismissed, at most 10 hits a second, the amount capped to
  25 points or a quarter of max. His life is written as `max(life - d, 1)` with `boss_hits_lethal=0` (the opt-out: a relayed
  hit never ends his catcher; his own hit does). With `boss_hits_lethal=1` (the default since 2026-12-06) a hit that would end
  it is written down to 0.01 only and the game's own apply finishes it ("Her hit may finish his catcher" below). It is then read back, and the result goes back to her as a BHT1 with the HitR bytes. The only
  writer of life +0x13C in ds.exe is the apply 0x142A68DA0; the catcher update reads it and never writes it.
* **Her side** (a host_save=1 guest only; her sandbox world). At 2 Hz, her catcher records are paired with his (bt_catcher's
  CATCH view: key, class, place, hp %) by class and place, never by key (`PairCatchers`: same class, within 60 m, nearest
  first, one to one; `KeepPairs` keeps a valid earlier pair, so three catchers in one place never swap partners). Her paired
  catcher's life follows his (clamped to [1, max]). Her hits on it are measured inside a byte-checked detour on the apply (life
  raised to max, the game's own apply, the drop read, life and the ratio step +0x2C4 put back) and relayed as BHT1 kind 3. When
  his catcher leaves her view (or the link drops, or the partner goes), her paired one retreats once through the game's own
  single-target DsNotify 0x3DC0213F (`FUN_142A6CF20(cm, key, &hash, 0, 0)`, as the catcher command 1 does for all of them):
  GONE, with no mission notify and no stat. She never writes to the game server (G01).
* **Hers ends with his** (release round 20, r20; `catcher_end=1`, the default; the guest on a sandboxed save). Her copy's life never
  followed his below 1, so when his was beaten hers stood on at 1 % and killed her once its time was up (`20261221-192213`: her
  ANNIHILATE 9 s after his end). Now, when his CATCH reads exactly 0 % for 0.5 s after it was seen alive, or his DEFEAT came, her paired
  one leaves the link (nothing measured, relayed or written by the link any more), goes to 0.01 and takes one real hematic hit
  through the game's own damage path (`ecombat::GuestFinishHit`: no owner, no credit; the guest on a sandboxed save only). The
  game's own apply runs its death and DEFEAT. After 3 hits without an end, or a fault, it retreats as below. A CATCH near 0 (his 0.01
  waiting for the finish) is not an end. When his just leaves her view, she still gets the retreat. Rules: `HisEnded`, `FinishNext`.
  Logs: "[bt] catlink: guest: the host's Quad 0E001 ended (its life at 0): her Quad 0E001 ends too ...", "her Quad 0E001 ENDED with the
  host's ...". Runs: `20261221-232822-two-games-octopus-link` (hers 0.5 s after his, both DEFEAT, no ANNIHILATE),
  `20261221-233034-two-games-catcher-finish` (the same for the Quad).
* **One-sided** (his catcher, none in hers: the common case when only he was caught): there is no pair, and nothing changes in
  her world (her marker and edges stay bt_catcher's). A puppet catcher for her screen is NOT built (no catcher cutscene body is
  known; M13 G106). Round 47 built it: see "Catcher types, the boss census and the one-sided puppet" below.

session.ini `catcher_link=0|1` (default **1** since 2026-12-06, the user's decision; 0 is the opt-out. The types it takes by
default are `catcher_link_types`' default, octopus and quad, the two types two-game runs prove; the Titan and the story catchers stay
opt-in. Needs `bt_sync` and `bt_catcher`; off for a host_save=0 guest); `[config] ... catcher_link=N`. The scene
CAPS bit `kCap2CatcherLink` (0x200000; kCap2Known `0x3FFFFF`) says a game takes it; her relayed hits go only to a host that
says so. Debug: `catcher_link 0` (the status and every catcher record), `1 <amount> [n]` (the host or solo: direct test
applies), `2 <amount> [n]` (the guest: measured test hits, kind 4), `3 <cmd>` (hidden runs: the game's catcher command
FUN_142A928C0), `4` (the guest: her paired catchers retreat), `6 [attack] [amount]` (the guest, round 47 D2: a real game
DamageInfo on her paired catcher through the game's OnHit, measured by the detour), docs/debug-actions.md "Catcher link". There is no custom UI (the
native-UI rule): log lines only. Hidden test `two-games-catcher-link` ([hidden-testing.md](hidden-testing.md)):
`20261206-054245` PASS (three Quads paired, three relayed hits 100 -> 85 on the host's catcher, her follow to 85, the
single-target retreat, 0 writes).

Not built: the one-sided puppet; design35b's guards 1-3 (drop her grab, block the crater, drop DEFEAT / ANNIHILATE). G01 already
blocks her server writes, the follow keeps her life at 1 or above so her own hits cannot defeat her copy, and a grab is her own
sandbox gameplay. Proven since (round 47): the automatic retreat when his catcher ends (`two-games-catcher-puppet`), and a real
game hit in her world measured by the detour and relayed (`two-games-catcher-finish`, D2 below; a hit handed in by `catcher_link
6`, not her own thrown weapon). Decided 2026-12-06 (the user): `catcher_link` on by default; `boss_hits_lethal=1` (her relayed
hits may end his catcher, below).

### Her hit may finish his catcher (round 47, M13 D2)

With `boss_hits_lethal=1` (the default; the user's decision 2026-12-06) her relayed hit may be the one that ends the host's
catcher, and the game ends it, never a raw write. RE (docs/enemy-sync.md 26.9): the apply 0x142A68DA0 (reached by the gate
0x142A25A60, `add rdx,0x20; jmp`) is the only writer of life +0x13C: `life = max(life - hit, floor)`, the floor 0.01 unless the
parsed info flags (+0x2C) have 0x80 and not 0x2000 (then 0; FUN_1429F0E60 sets 0x80 when the attack resource +0x90 bit 6 is
clear: the hematic attacks). At 0 the apply sets the killed flag 0x200, records the death hit (+0x538 place, +0x550 part) and
posts the health message 0x25B051A2 (ratio 0) to the entity; the catcher's handlers start the death action, whose anim event
0x3F3 posts DEFEAT 0x4C8F5A9D through FUN_142A1C0E0. A raw 0 skips all of it (no killed flag, no death action, no DEFEAT).

* **The host.** A hit that would end his catcher (`HostPlanOf`: life - d <= 0.01) writes his life down to 0.01 only (as before),
  then his next ticks hand one real hematic DamageInfo to the catcher's entity through `ecombat::BossApply` (the game's OnHit, its
  damage queue, the gate, the apply): her own attack first when it was a hematic one (BHT1 now carries it), else 0x168
  (BloodGrenadeBlast), then 0x0E; amount 100, no owner (a blast's damage falls off from its owner's place, FUN_14298C7E0: an
  owner far away gives 0), at the catcher's record place. Up to 3 tries 1 s apart; the game's own apply takes it to 0 and runs
  its death and DEFEAT. Keyed by the record key and component; cleared on every load. Log: "[bt] catlink: host: his Quad 0E001
  finish: game hit #1 (attack 0x168, 100) handed to the game's own damage path (OnHit)", "... FINISHED by the game's own apply
  (life 0.00 after 1 game hit(s), 34 ms; her hit #6): its death and DEFEAT are the game's", else "... finish ended: ..." (his
  catcher went first) or "... NOT finished: ..." (3 tries spent: it stays at 0.01, logged; a later relayed hit answers
  "finish_spent"). While a finish runs, further hits answer "finishing". The pure part: `HostPlanOf`, `FinishNext`,
  `FinishAttackOf` in bt_catlink_rules.hpp.
* **It needs** `enemy_hits` on the host for BossApply (on by default in two-game play with enemy_sync; solo needs `ini
  enemy_hits=1`); off, the game hit is not delivered and his catcher stays at 0.01 ("not delivered", logged). No new ds.exe
  call site: the delivery is enemy_combat's byte-checked BossApply path; a fault stops it.
* **The Titan** (`titan` in `catcher_link_types`, opt-in): with `boss_hits_lethal=1` her hit at his Titan's phase floor is
  handed to the game's own damage path the same way, at most once a second (`TitanGameHitDue`), and the Titan's own update
  decides its phases and its end: "[bt] catlink: host: Titan 0E001 at its phase floor (life a): her hit #n handed to the game's
  own damage path (attack 0x168, d): delivered" (HitR "game_hit"). Built and unit-tested only (no seed reaches a Titan).
* **Her side.** Her measure detour now reads the attack id of her hit (DamageInfo +0x28 -> its resource) and relays it ("her
  hit #1 on her Quad 0E001: 4.17 measured (attack 0x168; her life 100.0 kept), relayed ..."); the host's first finish try uses
  it. Her paired catcher follows his life to 0 by itself (the game's death); her pair ends ("unpaired ... (hers is gone)").
* **`boss_hits_lethal=0`** keeps the old floor: `max(life - d, 1)`, never a finish.

Debug: `catcher_link 6 [attack] [amount]` (the guest with host_save=1, hidden runs only since review M13d: a real game
DamageInfo, default 0x168 / 1.0, no owner, on her first paired catcher through the game's OnHit; "real test hit #n ...:
delivered"), and the op 0 line "[bt] catlink: finishes (action): boss_hits_lethal=1; started n, done n, gone n, spent n; game
hits n (not delivered n); Titan game hits n; guest real test hits n, detour calls n, measured n relayed n". No custom UI (no
boss bar for her: skipped, the native-UI rule). Hidden tests ([hidden-testing.md](hidden-testing.md) "Round 47 M13 D2"):
`two-games-catcher-finish` `20261206-104925` PASS (the defaults with no ini line; two real game hits in her world measured
(4.17, attack 0x168) and applied on the host as kind 3 (100 -> 95.8); her test hits to 0.01; the host's game hit; FINISHED in 34
ms; the game's own DEFEAT notify 0x4C8F5A9D 10.6 s later; her partner DEFEAT; her pair ends; saves unchanged, 0 game-server
writes, the Steam stats guard on) and the solo `boss-catcher-finish` (`20261206-104248`: every finish step passed; it failed
only on an optional DEFEAT notify step, since dropped, as that hook is a two-game hook). Not proven: a blood grenade or a blood
bullet thrown by her own Sam (no hidden-run op throws one), the Titan game hit, any story catcher.

### Catcher types, the boss census and the one-sided puppet (round 47, M13 G106 / G107)

The catcher link above now knows every catcher type and draws the host's catcher on her screen when her world has none of its
class near her. The pure part is in `native/mod/bt_catlink_rules.hpp` (`st_bt_catlink_rules_tests`); the puppet is
`native/mod/bt_catpuppet.{hpp,cpp}`; the census is in boss_sync.

* **Types.** A catcher record's type+1 names it: 1 Octopus, 2 Quad, 3 Whale, 4 Titan, 5 Ghost (`TypeOf`). session.ini
  `catcher_link_types=` a list of `octopus quad whale titan ghost all none` (default **octopus,quad** since release round 20; before,
  quad). The Octopus is paired only with a host whose scene CAPS3 say `kCap3OctopusLink` (0x2000000): an older host refuses her hits on it
  by type while her copy's life would be held on his. No run has a Whale or a Ghost. The link pairs and takes only these types (the host refuses the rest: HitR "its type is not in the host's
  catcher_link_types"). A Titan is never paired: its life is its own ([DSCatcherTitanDamageComponent+0x880]+0x50 /
  +0x54); with `titan` in the list the host takes her hits on it by its own link (round 47 G108, "The Titan link" below).
* **The census (design35b S3-0).** boss_sync's 1 Hz census lists this world's catcher records after Cliff and Higgs (read only:
  class quad / titan / catcher, id = key, life from `CensusLifeOf`: the base component +0x13C / +0x138, the Titan's damage
  component, else the record's percent). "[bt] catlink: census: record 0E001 Quad (type 1): components base, quad damage; life
  100.0 / 100.0 (base +0x13C)" once per record, and the census line "quad:0E001:100/100 (Quad record, base +0x13C)". The entries
  go out in BST1 only to a partner whose scene CAPS say `kCap2LinkCensus` (0x400000; kCap2Known `0x7FFFFF`); an older partner
  gets none (logged once). Cliff / Higgs modes, the banner, the buff and the boss watch skip them. Per host catcher both games log
  "[boss] link mode pair|puppet|local|host_only id ... (host ..., guest ...)". session.ini `boss_link_census=0|1` (default 1).
* **The one-sided puppet** (the guest with host_save=1, `catcher_puppet=1`, the default; needs the link; the Octopus body was never
  seen in a run, so it is drawn only with `catcher_puppet=2`). His catcher with
  none of its class within 60 m of it in her world (and not paired) gets a cutscene body of its type: Quad
  `ds/entities/cinematics/demo_ctq_main_def`, Octopus `demo_cto_main_knot`, Titan `demo_ctt_main_def_new` (found in the
  packfiles; no Whale or Ghost body is known, so those stay log only). The body is loaded through the real-body path, adopted as a
  loose prop (no AI, no controller, collision off), placed at his catcher's place facing her Sam, and shown only after
  `holo::SpawnAlive`. At most 2, within 300 m of her (kept to 350 m), stable 2 s before a load, removed 1.5 s after the reason
  ("the host's catcher is gone", "paired with hers now (the link)", "one of hers of its class is near (her own fight)", "her Sam
  is beyond 350 m"); every world load orphans them without a game call. It is a body only: it does not move, attack or take hits
  (her test path is `catcher_link 2`). Log: "[bt] catpuppet: puppet #n: the host's quad 0E001 has none in her world (177 m from
  her Sam): body demo_ctq_main_def loading", "puppet quad shown for the host's ...".
* **Only in the same area** (round 47 F0, review lesson 10). CATCH carries his catchers' places in his world's coordinates with no
  area, so the guest's pass compares them with hers only while both games are in the same area: `AreaMatchOf` (bt_catlink_rules.hpp)
  takes her area and his from his scene AREA (`scene::HostArea`) and his BST1 (`bosssync::PartnerArea`), each when fresh; either
  naming another area is "the host is in another area", neither known is "the host's area is unknown". Then no pair forms and the
  pairs held end without a retreat ("unpaired ... (the host is in another area)"), no puppet is picked and the bodies up are removed
  ("puppet quad for the host's 0E001 removed: the host is in another area"), and both games' census says "guest in another area"
  instead of comparing places. The change is logged once: "[bt] catlink: guest: the host is in another area (hers a, his b by his
  AREA, c by his BST1): no pair, no puppet, no place compared" and back "... the same area (...): his catchers' places are compared
  with hers again".

Debug: `catcher_link 5` (the puppet status and this world's census records), docs/debug-actions.md "Catcher link". Hidden
tests ([hidden-testing.md](hidden-testing.md)): `boss-probe-catcher` `20261206-063103` PASS (the census: 3 Quads, base +0x13C,
100/100) and `two-games-catcher-puppet` `20261206-062813` PASS (host-only Quad in BST1, link mode host_only then puppet, the
body shown 177 m from her, her test hits 100 -> 90 on his catcher from the one-sided state, her bring pairs and removes the
puppet, his catcher gone -> her paired catcher told to retreat by itself: the automatic retreat left open in round 46 is
proven; saves unchanged, 0 game-server writes).

Not built or not proven: hits on the puppet; the Whale / Ghost life at run time
and any story catcher (G107: no seed reaches Order 16, 46 or 68; the story tar mirror and the Whale's bomb replay wait on one);
design35b guards 1-3. No custom UI (no boss bar for her: the native-UI rule). Needs the user's choice: other types in
`catcher_link_types`. `boss_hits_lethal` is decided (default 1 since 2026-12-06, the user's decision; 0 is the opt-out; with it
her hit may finish his catcher through the game, "Her hit may finish his catcher" above), and so is `catcher_link` on by default
(2026-12-06).

### The Titan link (round 47, M13 G108)

The Titan fights (Higgs part 1, Order 64, m610, area 400; Amelie's Beach, Order 69, m650, area 600; the DC rematch 20610) are a
catcher fight: the life and the phases live in DSCatcherTitanComponent + DSCatcherTitanDamageComponent, Amelie rides the Titan
(DSCatcherTitanAmelieComponent only forwards hits on her as a DsNotify; she has no life) [r35-amelie]. No freeze lever exists and
her world has no mission (so no Titan of her own): the host's Titan is linked by LIFE only. Opt-in: `titan` in
`catcher_link_types` (both games; not in the default). The pure part is `native/mod/bt_catlink_rules.hpp` (TitanTakes,
TitanPhaseOf, TitanHostApply; `st_bt_catlink_rules_tests`), the module bt_catlink.

* **The host's apply.** A relayed BHT1 class titan (bt_catlink now takes the class from boss_share's drain) on his Titan record:
  the same gate as a catcher hit (once per hit seq, 10 a second, the amount capped to 25 points / a quarter of max, a test hit
  only in a hidden run or with dev tools on a sandbox save), then his Titan's own life `[DSCatcherTitanDamageComponent+0x880]+0x50`
  (max +0x54) is written as `TitanHostApply`: life - d, never across its current phase entry, never below 1 (0.01 with
  `boss_hits_lethal=1`), read back. The phase rule copies the game's own health update 0x142A5EC50: the ratio life / max picks
  an entry of the phase table `[dmg+0x8A8]` (+0x20 count, +0x28 the entries; entry +0x20 lo, +0x24 hi); when a hit would move the
  ratio into another entry, its strict path puts the life back to min(lo x max + 100, life before). A relayed hit always takes
  that path: hers fill the current phase down to its floor, only his own hits and his mission's script cross it ("her hit #n on
  titan ...: applied (life a -> b) (held at the Titan's phase floor)"; a filled phase answers "his Titan is at its phase floor",
  BHT1 result lethal). Byte checks (their own line, "[bt] catlink: Titan byte checks 5/5 ok; the Titan apply ok"): the update's
  prologue, its read of [dmg+0x880] (0x142A5ECB4), the phase-table read with life +0x50 / max +0x54 (0x142A5F944), the
  phase-floor write (0x142A5FBCC) and its 100.0f (0x143B93074). A failure turns only the Titan off. With `boss_hits_lethal=1`
  (round 47 D2) a relayed hit at the phase floor is not dropped: it goes to the game's own damage path (BossApply, no owner, at
  most 1 a second) and the Titan's own update decides ("Her hit may finish his catcher" above; built, not run).
* **Her side.** Her test hits (`catcher_link 2`) on his Titan (his nearest catcher in her view) go only to a host whose scene CAPS
  say `kCap2TitanLink` (0x800000; kCap2Known `0xFFFFFF`): else "test hit for the host's Titan ... NOT sent ... (kCap2TitanLink)"
  and nothing is sent. "[bt] catlink: guest: the host takes the Titan link (scene CAPS kCap2TitanLink)" when it arrives. Her
  screen draws his Titan's one-sided puppet (`demo_ctt_main_def_new`, the Titan's cutscene body; its model ctt_main_def lists
  Amelie's meshes, mesh_amelie_lx, so no separate Amelie body is planned; whether the body shows her is not seen yet; Amelie's own
  cutscene bodies exist too, `demo_aml_body_new` and others, unused) placed at his record at 2 Hz, as the Quad's. A Titan is never paired
  (its life is not the base +0x13C the pair follows and measures): when her world has one of its own (never seen) the census says
  "local".
* **The m650 scenes** (the packfiles, `tools/re/ds_archive.py grep`): the mission `ds/mission/main_sub_mission/00650`
  (mission_scenes_00650, scn_00650_script), its cutscene sequences `sqn_00650_demo_cs09s00030` ... `cs09s00510` (Ep 13's cs09:
  00030, 00050, 00080, 00090, 00100, 00200, 00250, 00405-00450, 00500, 00510), `cs67s10000`, `cs98s00100 / 00200`, the walk and
  weather sequences (`sqn_00650_amelie_walk`, `amelie_beach_weather_02`), the fake credits `sqn_00650_fake_credit_term01-05`, the
  game over `scn_00650_amelie_gameover`, the beach effects, strands, drift ice and flying humans, and the launcher presets
  `m00650_020_start`, `030_mid01`, `040_mid02_vsamelie`, `050_mid03_atsambeach`, `050_mid04_ameliesong`. No Titan resource sits
  in 00650's own folders (m610's is `scn_00610_titan_resource`, its rematch `scn_00610_nightmare`, both in `_l400_area04`). The
  cutscene follow of these rows is not built (G48 / G58).
* **Not reachable in a hidden run yet.** Route T-A (story point 12, `story_order 1 69`: id 650, the episode set 2 -> 13, attempt 4)
  stops in the private room: `story_area 600` is refused ("Sam is not free: PrivateRoom"; no scripted room exit, G65; run
  `20261206-065202-boss-probe-titan`). Route T-B (`boss-probe-titan-rematch`: point 14, `story_area 1400`, `story_order_id 1
  20610`: attempt 4, BossBattle 1, `story_scene 1 20610`) runs the order but no Titan spawns: Sam stands in an empty nightmare
  4 at (0.1, 6.6, -15.7), no catcher record, no Titan component in the census at +5 / +15 / +30 s (run
  `20261206-065410-boss-probe-titan-rematch`). A seed inside Episode 9 or 13 (G26) is needed.

Hidden test: `two-games-titan-link` `20261206-065750` PASS (both games "Titan link on", caps2 0xFFFBDF / 0xFFFFDF carry
kCap2TitanLink both ways, "the host takes the Titan link", the changed host apply still takes her two test hits on his Quad
100 -> 95 -> 90 once each, the Quad's puppet as before; saves unchanged, 0 game-server writes, the Steam stats guard on).
Not proven: anything on a live Titan (the apply, the phase floor, the puppet body of the Titan); not built: her measured hits on
a Titan (her world has none to hit; the puppet takes no hits), the tar-sea mirror (bt_tar=2 mirrors a hunt's tar circle; the
fight's tar sea waits on a seed to measure), the Titan's part breaks from her hits (design35b X5: a queue entry in the host's own
update would carry them; the direct write does not), the guard against her own Titan's annihilation (X4: no Titan of hers
seen). No custom UI (no boss bar). Needs the user's choice: `titan` in the default `catcher_link_types` (the user decided it stays
opt-in until a live run proves it). `boss_hits_lethal` is 1 by default since 2026-12-06 (the user's decision; 0 is the opt-out).

### The Higgs story fight for her puppet (round 47, M13 G109)

The Higgs story fight (Order 65, m615, Episode 9, and its DC rematch) with her puppet Higgs (on by default, `boss_puppet_classes=higgs`).
Details and the RE: [enemy-sync.md](enemy-sync.md) section 33 "Round 47: the story fight".

* **No phase hides the puppet.** His phase byte 3 is a one-update reset to the mission's initial phase (not a fight phase); the
  puppet stays shown in every phase (dead, hidden or out of the feed still hide it). Phase 4 (his rounds in her world) stays not
  built (the user).
* **The tar.** In his tar phase (his phase 2) her world gets a tar disc at his place (r 30 m, `boss_puppet_tar_m`, 5..100) through
  bt_tar's one tar record and its gate (a sandboxed guest only), so her Sam wades as his does. `boss_puppet_tar=0` turns it off;
  `bt_tar=0` too. The disc is a stand-in for the tar sea's real shape [I].
* **The fistfight** (his gs bit 34, carried in his BST1 entry): the puppet stays shown beside his Sam's partner body (the pair),
  even while she is held behind his cutscene; the tar is off; her hits on the puppet are not armed (`boss_puppet_fight_hits=1` arms
  them; default 0, the user's choice).
* **Keys** (the mod ini, both read on the guest): `boss_puppet_tar=1`, `boss_puppet_tar_m=30`, `boss_puppet_fight_hits=0`;
  `[config] boss_puppet_tar=1 boss_puppet_tar_m=30.0 boss_puppet_fight_hits=0` and `[bpup] story fight (round 47): ...` at start-up.
* **Nothing new is sent and nothing touches the host's save**: the fistfight bit rides the BST1 he already sends; her tar is in her
  own world only.
* **The tar never sticks** (round 47 F0, review lesson 11). bt_tar drops a partner's HUNT while the boss tar is up; the boss tar now
  counts as up only while its view is boss_puppet's and fed (`BossTarHolds`, bt_tar_rules.hpp): no feed for 3 s (the view expires)
  ends it ("[bt] tar: boss tar: down (its view expired without a CLEAR, episode n): a partner's HUNT is taken again"), a load ends
  it ("boss tar: down for the load"), and boss_puppet sends its CLEAR when it stops feeding while the tar is up (a puppet fault:
  "[bpup] tar mirror off (#n): the puppet is off"). A CLEAR carries the view's own place, so a stale place never keeps it up.
* **Proven** with `boss_puppet 5` standing in for his frames (run 20261206-072913-two-games-boss-puppet-story, PASS). A real m615 fight is not reached in a
  hidden run: test hits take his life to 0 but his phase stays 0 (needs a seed past m610, G26).

### Cliff to his defeat (round 47, M13 G110 / G114)

The shared Cliff (WW1 500, WW2 510, Vietnam 520; `boss_shared_classes=cliff`, the default) now holds through his defeat. Details:
[enemy-sync.md](enemy-sync.md) section 31 "Round 47: to his defeat".

* **Only the host's Cliff dies.** Her hits are relayed (BHT1) and applied on his Cliff through the game's own handler and life
  function (`ecombat::BossApply`): his escapes at 3/4, 1/2 and 1/4 of his life and his death `0x142FBCB20` (+0x1F4 = 2) run in his
  world by the game's own rules. Her copy never takes damage of its own (the Cliff applier detour) and its life is never below 1.
* **The defeat hold (the guest).** When his frames say defeated (SBS1 `kSbsDead`, state 2), her frozen copy is held to the
  section's end: placed on his body while his frames come, its HUD gauge (the game's own Cliff gauge, posted as the game posts it)
  set to 0, its own life kept at 1 (so her world never runs his death, the section's defeat or a BeatBoss), hidden through his own
  vt+0x48 once his frames stop for 3 s, and never released for the frames' stop or the pair's end. Only her area change or unload,
  the link's loss (then it is given back as before) or 5 minutes end it. The boss watch counts the hold as a fresh mirror (no B1 /
  B2 fallback on it).
* **The freeze-hide fix.** Cliff's profile now has the hidden follow (Higgs had it): after the freeze her copy hides and shows with
  the host's Cliff (his own vt+0x48 `0x142FC58B0`, the boss lever's checked slot); a release shows a copy the follow had hidden.
  In WW2 his escapes did not hide him (+0x88 bit 0 stayed clear), so the follow had nothing to do in the runs.
* **`boss_hits_lethal`** is 1 by default since 2026-12-06 (the user's decision: she can kill every enemy; her kills count as the
  host's in his save): her hit can be the final one; the host applies it once per hit seq as any relayed hit. `boss_hits_lethal=0`
  is the opt-out: her relayed hits never take him below 1 (the hit gate refuses them at life 1, the lethal guard caps the rest)
  and his own hits finish him. Neither changes the host's save beyond his own fight.
* **Test hits** (`boss_hit`, `boss_hit_send`, a kind-4 BHT1 the host takes) need a hidden run or dev tools on a sandboxed save
  (`dev::RealSaveRefusal`), on both games. `boss_hit_send` takes an amount ([debug-actions.md](debug-actions.md)).
* **Native UI only:** no boss bar or banner of ours. Her screen shows her copy and the game's own Cliff gauge (0 at his defeat).
  Skipped (native-UI rule): the roadmap's guest boss bar.
* **Logs:** the host `[boss] share: host's cliff XXXXX defeated (state 2, life 0/21000, phase 0): SBS1 carry the dead flag (her copy
  is held, never killed there)`; the guest `[boss] share: her Cliff XXXXX defeat hold (the host's XXXXX is defeated: state 2, life 0):
  held to the section's end, her gauge 0, her copy's own life a -> 1 (never killed here: no defeat, no BeatBoss in her world)`,
  `... gauge a -> 0 (the host's defeat; her copy's own life stays 1)`, `... hidden (the defeat hold: no frame of the host's XXXXX for
  3.0 s): vt+0x48 called`, then `released (the area changed|the world unloads; ...)`.
* **What a hidden run reaches.** A section entered with `story_area` has no mission in either world ("a linear world entered this way
  has no mission"): after his defeat no end cutscene, no BeatBoss and no section end came in 170 s (run 20261206-075143), so the
  end cutscene's follow cannot be run there; the proof leaves by `story_area -1`. His max life in WW2 is 21000 (WW1 14000); each of
  his three escapes holds his phase (+0x1FC) at 3 for a few seconds, and the host refuses her hits then (`phase 3`).
* **Proof:** `20261206-080545-two-games-boss-defeat-ww2` PASS (WW2, `boss_hits_lethal=1`: an opt-in at the time of the run, the
  default since 2026-12-06; [hidden-testing.md](hidden-testing.md)
  "Round 47 M13 G110 / G114"). Not proven: Vietnam and WW1 to the defeat (the same code; not run), a defeat by his real rounds
  (shots 4's steered aim takes the partner body in a two-game run), the opt-out `boss_hits_lethal=0` to his defeat, the end cutscene
  followed or held (no mission in a `story_area` section; needs a seed inside Order 54 or 67, G26), the hidden follow during an
  escape (WW2's escapes do not hide him).

The WW2 and Vietnam cutscenes (from `tools/testenv/cutscenes.txt`, the story catalogue; the research catalogue has no demo-scene
rows for them, so the cut follow cannot bind them and holds her behind the host's cutscene as for any uncatalogued network):

| order (mission) | area | episode | cutscene | SequenceResource GUID |
|---|---|---|---|---|
| 54 (m500, WW2) | 510 | 7 | cs05_s00900 | 103d6d74-9163-8048-baa8-6ed64d055d03 |
| 54 (m500, WW2) | 510 | 7 | cs05_s01100 | 2f922578-7884-e34f-9134-11229e6eef8a |
| 54 (m500, WW2) | 510 | 7 | cs05_s01200 | 591b8f81-2083-924c-9e21-0120f91d3184 |
| 54 (m500, WW2) | 510 | 7 | cs05_s01300 | 54f22d22-9516-5a47-94cd-1963131014ab |
| 67 (m630, Vietnam) | 520 | 11-12 | cs08_s00500 | 2b2602c6-6cd7-f24f-847d-7ba4092606e9 |
| 67 (m630, Vietnam) | 520 | 11-12 | cs08_s00510 | 4a48d803-8d53-7741-8f4c-1f298c6471b5 |
| 67 (m630, Vietnam) | 520 | 11-12 | cs08_s00900 | 5ed745cd-252b-f540-8286-e30675e6d488 |
| 67 (m630, Vietnam) | 520 | 11-12 | cs08_s01000 | c2e6b5a0-3015-c944-9c83-c39407434114 |

WW1 (order 39, m320, area 500) has demo-scene rows (cs04_s00300 / 00500 / 00600 in area 500, 00750 / 00800 back in area 200).
Which WW2 / Vietnam cut ends the fight is not known (no run reaches the mission's end).

### War-section gimmicks (round 47, M13 G111)

WW1 (area 500), WW2 (510) and Vietnam (520) run their mission content in each world: each spawns its own soldiers (mirrored
since round 34), its own shell launchers (`DSShellLauncherGameActor`), airplanes (`DSAirplaneGameActor`) and fixed guns
(`DSFixedGunGameActor`), and before this round her world's launchers fired at her and hurt her locally. Now:

* **The census (both games, read only).** Every 5 s in a war section the actor registry is walked (the enemy census's
  byte-checked registry, ReadProcessMemory only) for those three classes (each by its exact vtable, its GetRTTI getter and RTTI
  name checked); one line at the first and when the counts change: `[war] <role>: census (WW1, area 500): launchers 37 (enabled 7,
  bursting 0, aimed at this Sam 0), airplanes 13, fixed guns 3`. A launcher actor (size 0x100; its update `0x142DFEC00`, vtable
  `0x143E032E0` slot +0xE8): +0xB8 shots left, +0xBC enabled, +0xBD a burst under way, +0xC4 target mode (0 the entity ref at +0xC8,
  1 the point +0xE0). In WW1 the 7 enabled launchers stand 40 m from the mission start and fire mortar shells (`DSMortarShell`) at
  their points every 2-5 s; each world enables its own set (the ids differ).
* **Her launchers frozen (a host_save=1 guest).** One byte-checked MinHook detour on the launcher's fire `0x142DF9460` (it makes the
  DSShell from the locator's resource, aims it and adds it to the world; its one caller is the update at `0x142DFEE8B`; checks: the
  fire's and the update's prologues, that call, the class and its vtable slot, the update's reads of +0xBD / +0xB8 / +0xC4 / +0xC8;
  a failure logs `[war] ... hooked: no - <why>` and nothing is frozen). While she is in the same war section as the host (his fresh
  AREA; `warrules::FreezeOf`) the detour does not call the original: no shell is made in her world, the launcher's update goes on as
  before (its shots counted down). Held until she leaves the section (the host leaves first; her follow comes a few seconds later).
  The host's fires always run (counted). Lines: `[war] guest: her launchers frozen in WW1 (entry #n; the host is in WW1 too)`,
  `launcher fire held #n (launcher XXXXX: no shell made in this world)`, `her launchers stay frozen in WW1: ... held`, `her launchers
  released: ...`; a fire in her world while not frozen: `a launcher fired in her world #n`.
* **The host's shells on her screen.** throw_sync's second detour on DSShell's MsgEntityInit `0x142DFB8E0` (the message table entry
  `0x144C72370` -> thunk `0x142E00610`; DSMortarShell and DSPoisonGasShell run it too; checked apart, a failure turns only the war
  shells off) notes each shell with the launcher whose fire runs on that thread (`war::FiringLauncher`; an airplane's bomb names its
  airplane as thrower +0x358). The host's shells within 400 m of his Sam stream as THR1 `Kind::war_shell` (kind 10, flags host +
  enemy) to a guest whose scene CAPS say `kCap2WarShells` (0x1000000, caps2 `0x1FFFFFF`; an older peer gets none, logged); her
  world's own shells are never sent. She draws each as the `w_grenade` stand-in prop (collision off) along the streamed arc; the
  blast and its damage stay in his world. The tracker holds 16 throws (was 8), the receiver 16 (was 12), the prop pool 16. Logged at
  most one shell per 2 s (a test burst's always): `[throw] host: war shell #n: a DSMortarShell from launcher XXXXX at (...): tracked,
  sent to the guest`, her `the host's #n began: war shell`, `prop 'w_grenade' shown`, `ended (burst) ... its prop drawn`.
* **Not frozen:** her airplanes' bombs (made inside the airplane's update `0x142DFEEE0` and a bomb action `0x142E100E0`; no separate
  lever reversed) and her fixed guns (manned by her soldiers' mirrors); her airplanes dropped nothing in the WW1 runs. Her census
  counts them; her own DSShells are counted in `throw_sync 0` (`this world's own`). Not built: the soldiers' wave entries 20-60 m
  apart (the roadmap's second half of G111), the mortar / napalm / tower gimmicks of WW2 and Vietnam (not censused: no actor class of
  their own was found; their shells are DSShells and go through the same replay), the shell's blast effect on her screen.
* session.ini `war_gimmicks=0|1` (default 1, `[config] throw_sync=N war_gimmicks=N`; the launcher writes none; the replay needs
  `throw_sync=1`). Debug action `war_gimmicks` ([debug-actions.md](debug-actions.md) "War gimmicks"): 0 the status and census, 1 a
  test burst on the nearest launcher (hidden runs or sandboxed dev tools). No icon, banner or marker (the native-UI rule); neither
  save changes. Code: `native/mod/war_gimmicks.{hpp,cpp}` (from player_sync's tick after `throws::Tick`), the pure part
  `native/mod/war_rules.hpp` (`st_war_rules_tests`), the shells in `native/mod/throw_sync.cpp` / `throw_rules.hpp`
  (`st_throw_rules_tests`). Proof: `20261206-084847-two-games-war-gimmicks-ww1` PASS ([hidden-testing.md](hidden-testing.md)).

### Story content and rematches (round 47, M13 G112 / G113)

The story content beyond the follow runs in each world. Heartman's lab (m510), the tar belt (m590), the last order (m660) and
the Ruined Factory (m800 / m810 / m820) are open-world missions. Section follow never moves her for them, and their scripts
(the hourglass, the doors, the cuts) run in the world they belong to. The DC rematches (20xxx / 25xxx) are orders the host
starts in his world. This round adds a catalogue and a watch, gives her one native line for his starts, and adds the
post-game return:

* **The catalogue (`contentrules::kItems`; 6 story items, 12 rematches).**
  * Story items:
    * m510: Order 55, Episode 8, area 200.
    * m590: Episode 8, area 200; its order number is not known.
    * m660: Order 70, Episode 14, area 100.
    * m800: area 100; its order number is not known.
    * m810: Order 78, area 100.
    * m820: Order 79, area 100.
  * Rematches:
    * Octopus: 20130 / 25130.
    * Quad: 20430 / 25430.
    * Titan: 20610 / 25610 (20610 is area 1400, nightmare 4).
    * Higgs: 20615 (area 600).
    * Whale: 20640 / 25640.
    * Cliff: 25320 (WW1, 500), 25500 (WW2, 510), 25630 (Vietnam, 520).
* **The packfile's scripts for these missions (ds_archive).** Listed here as the starting points for a later mirror. None is
  hooked.
  * m510 (`_l200_area02`): `sqn_00510_hourglass_control`, `graph_00510_start_timer`, `graph_00510_give_iine_01..24`,
    `scn_00510_demo_door_control`, `sqn_00510_demo_cs06s00200/00300/00350`, `sqn_00510_heartmanroom`,
    `sqn_00510_heartman_cubemap_control`, `scn_00510_weather_change`.
  * m590 (`_l200_area02`): `sqn_00590_demo_cs06s00500/00900`, the crater chiral walls `scn_00590_crater_chiralwall_01/03/04`,
    `scn_catcher_area_effect`, the radio scenes `scn_m00590_radio_*`, `scn_nms_00590_bt218_script`. Also
    `sqn_00590_demo_cs06s01100` in `_l400_area04`.
  * m660 (`_l100_area01`): the cuts `sqn_00660_demo_cs10s00100..00700`, `cs11s00100`, `cs99s00405`, `cs99s01100`; the scenes
    bb_labo, crematorium, hospital and oval office; `scn_00660_transition_privateroom`.
  * m800-m820 (`_l100_area01`): radio and music. m810 has the cuts `sq_cs56_s50100 / s50105`; m820 has `sq_cs56_s50110..50150`.
  * The nightmare rematches: `ds/mission/nightmare_mission/*`, plus the base-area scenes `scn_00130_nightmare`,
    `scn_00430_nightmare`, `scn_00610_nightmare` and `scn_00640_nightmare`.
* **The watch (both games, read only).**
  * Once a second it reads the host's orders in progress: on the host, his own story probe (`story::ReadNow`); on the guest,
    his ORD1 (`orders::HostOrders`).
  * The first read in each world is the baseline (`in progress (at the first read)`, never a notice).
  * Each start or end is one line: `[content] host: your rematch started: id 20615 (Order 65, no episode, area 600): the Higgs
    rematch (20615), Higgs, base 615; co-op path here: puppet (her puppet Higgs driven by his frames ...)`. The guest's line reads
    `guest: the host's rematch started: ...`.
* **The co-op path (`contentrules::ProfileOf`, from this game's session.ini).** It reuses the per-class profiles; nothing new
  spawns:
  * Cliff: `shared` (boss_share).
  * Higgs: `puppet` (boss_puppet_classes has higgs, the default).
  * The Octopus and the Quad: `catcher pair` (catcher_link=1 with the type in catcher_link_types), plus `or her puppet`
    (catcher_puppet=1).
  * The Whale: `catcher pair` only (it has no body).
  * The Titan: `titan link` (titan in catcher_link_types).
  * Otherwise: `his world only`.
* **Her one native line (a host_save=1 guest).**
  * For the host's start of a catalogued item, after 4 s (`kNoticeDelayMs`, so that a puppet's or a shared boss's feed is live),
    one line goes in her game's own info log through `nativeui::Post`. For example: `The host started the Higgs rematch (20615):
    you see the boss there and your hits count`.
  * The line is not posted while she is in his synced fight (`bosssync::GuestInSyncedFight`; Round 35's rule for the boss-battle
    banner). The boss is in front of her, and the game's HUD hides its info log in a boss battle. In run
    `20261206-092310` the line was held there and dropped after 15 s.
  * Log: `[content] guest: notice #n: "..." (queued for the info log | not posted: you are in his synced fight ... | log only:
    a host_save=0 guest)`.
  * No banner, box or marker (the user's native-UI rule).
* **Frange (area 700).** The spectator line is G58's: with frange_follow=0 (the default) she stays where she is, with one native
  info-log line, `<host> is in Frange (the firing range): you stay here`. Nothing new was built for Frange.
* **The post-game return (the host, postgame_follow=1, default; a host_save=1 session).**
  * The watch sees his staff roll (EndingStaffRoll, gs bit 52) start and end.
  * At the first 5 s after the end that is out of the private room, cutscenes and loads (`contentrules::PostGameTick`; given up
    after 30 min; a new world drops it), it calls `coop::HostPostGameReturn`. coop_session then arms his story follow whatever
    the story (`SectionArm::postgame`, "post-game return"). With story_follow_quicksave=1 it also asks his game for its own
    autosave.
  * Her existing story follow then loads that save and teleports her to him.
  * The follow save's safe point now also waits out gs bits 51 (MemoriesOfCliff) and 52 (EndingStaffRoll).
  * Lines:
    * `[content] host: the staff roll started (roll #1)`
    * `the staff roll ended (roll #1): the post-game return comes at the first 5 s ...`
    * `post-game return #1 (5.0 s after the staff roll ended): your story follow is armed ...`
    * `[coop] host: story follow: post-game return (...): armed whatever the story ...`
    * `story follow offer (autosaveN, post-game return): load #n`
  * The mod writes nothing; his game decides, writes and may refuse its save.
* **Not built (no seed, no RE):**
  * The hourglass and door mirror of m510, the factory doors and the maser unlock: the scripts above are the starting points.
  * Re-enabling her handcuff menu after Heartman's lab: no mechanism that turns it off was found.
  * A cut follow or demo-scenes rows for these scenes: they need the root networks and play-fact GUIDs.
  * Nightmare arrival points: area_change_locators has none, so the follow uses his last on-foot pose.
  * Her rematch boss beyond the existing paths (only the order watch is proven for the rematches).
  * The real staff roll: only the stand-in was run; there is no Episode 14 seed (G26).
* **Settings and code.**
  * session.ini `section_content=0|1` and `postgame_follow=0|1` (both default 1; `[config] section_content=N postgame_follow=N`;
    the launcher writes neither).
  * Debug action `section_content` ([debug-actions.md](debug-actions.md) "Section content").
  * Code: `native/mod/section_content.{hpp,cpp}` (player_sync's tick after `orders::Tick`), the pure part
    `native/mod/content_rules.hpp` (`st_content_rules_tests`), the arm in `coop_session.cpp` (`HostPostGameReturn`).
  * No ds.exe call or hook of its own. Neither save changes.
* **Proof:** `20261206-092009-two-games-postgame-follow` PASS (the stand-in roll; the post-game return 5.0 s after it; autosave0;
  her story follow verified) and `20261206-092817-two-games-rematch-content` PASS (the Higgs rematch on both games; her line
  posted with the HUD's suppression 0) ([hidden-testing.md](hidden-testing.md)).

### The host's clock of day (round 48, M14 G115; also G116 and G118 findings)

Each game's clock of day runs from its own load, so the two skies drift apart, and a mission's time set reaches the guest only
with the next save she follows. Built in bt_clock (`bt_clock.cpp`, a BT feature module on bt_sync's BTS1 relay; the pure part
`bt_clock_rules.hpp`, `st_bt_clock_rules_tests` 109 checks):

* **The clock (RE):** `GameWorldTimeState` = `[GameModule+0x58]`: `+0x20` f32 hours, `+0x28` i32 day, `+0x2C`
  EnableDayNightCycle, `+0x2D` the script's own hold (the SetTimeOfDay event `0x1435720E0` reads both), `+0x30` f32 seconds left
  of a scripted transition (`SetTimeOfDay 0x143631F90`'s transition path writes it). SetTimeOfDay's instant path (transition 0)
  treats a set to an earlier hour as "forward to tomorrow": it adds 24 h and rolls the day (`+0x28` += 1). `0x14362CFF0` copies the
  hours, `+0x38` and the cycle in from a record (a load's, inferred). With the cycle on the clock runs at about 0.013 h per real second (47 game
  minutes per real minute, measured in the proof run); the complete-100 seed starts at 12:00 with the cycle off.
* **The host:** reads his clock at 4 Hz (reads only), tracks its own rate and its jumps (a step more than 2 game minutes off its
  own run: his set, a rest, a mission's set) and sends **WXCLK** (BTS1 type 18, 40 B: hours, day, flags cycle / held / transition /
  played, the WX beat's play state, his area, his rate, his change counter and the age of his newest change) every 5 s and at once
  (at most one a second) on a jump or a change of his cycle flag, only to a guest whose scene CAPS carry **kCap2Time**
  (`0x4000000`; the BTS1 hello's u16 is full). To an older guest nothing is sent (`[bt] clock: host: WXCLK NOT sent ...`, once per
  link).
* **The guest** (a sandboxed one: host_save=1 or a hidden run; a guest on her own real save compares and logs once a minute,
  never writes): every 250 ms, `clock::Decide`: the host's sample moved on by his rate for its age (a paused, loading, held or
  cycle-off clock stays put); when she is more than **2 game minutes** off, one step (at most one per 3 s), only while her world is
  played (no cutscene, menu, pause, load), no scripted transition runs on either side, and both games are in the same area (both
  known). A step forward goes through the game's own `SetTimeOfDay` (instant; the day rolls past midnight); a step back writes the
  hours (`game::StepTimeOfDayBack`, one day less when it crosses midnight). In step, her day counter follows his (`Act::day`,
  `game::SetDayCounter`), never within 6 game minutes of midnight on either clock. Her cycle flag follows his while she follows;
  her own value is kept and written back when the following stops (link lost, partner gone, stale 12 s, EmergencyStop; a load reads
  her save instead and the kept value is dropped). 1.5 s after each step one check line (`within 0.05 h in 5 s: yes|NO`); every
  30 s while in step one `in step #n` line (both clocks, both days, the drift, the steps so far).
* **Her own time set:** the F9 Player tab's time rows (Time of day, Freeze time, the Dev page's Dawn / Noon / Dusk / Night) are off
  on the guest while time sync is on (`player_tab_rules.hpp` `kTimeSyncReason`: "off on the guest while time sync follows the host's
  clock (time_sync=1)"); with weather sync at level 2 (the default) the weather reason shows first, as round 42's run reads it.
  Like G66's weather rule it is read from session.ini at boot.
* No new ds.exe call site: SetTimeOfDay, the time state's vtable / RTTI and the event's `+0x2C` / `+0x2D` reads are game_actions'
  byte checks (`kFeatTime`); a failed check turns bt_clock off (`[bt] clock: off: the time of day's byte checks failed`). No UI.
  Neither save is written by it beyond her sandbox's clock. session.ini `time_sync` (default 1; needs bt_sync; the launcher writes
  none). Logs: `[bt] clock: ...`; the 60 s `[bt] r31 status: clock: ...` line has its counters.
* **Proof:** `20261206-124739-two-games-time-sync` PASS (docs/hidden-testing.md "Round 48 M14 G115"). Not run: the 10-minute
  drift soak (a 30 s stretch with both clocks running and no step was), a mission's own time set or a rest on the host, a guest
  on her own real save, an older peer, two PCs.

**Scripted mission weather (G116, RE only).** The forecast job FUN_142E183F0 builds each row's effective values (`+0x2C` eff[32])
from its base (`+0x0C`), its forced block (`+0x4C` mode, `+0x50` progress, `+0x54` seconds: while the mode is non-zero the slots
inside its window become rain 2; inferred from the decompile) and its bits (`+0x58`: bit 1 dry spots turn rain to 1, bit 2 forces 1 to 2). WX already copies the
host's **eff** into her base and clears her forced block and bits 0 / 2, so every forced weather that acts through the rows
(`weather_after_whale_battle` if it is one) reaches her with WX as it is. What WX does not carry: a change outside the rows (a
WeatherSetup swap that changes the slot or the region mask: WX then holds with "another slot" / mask, logged; `ResetWeather`
`0x141ACAF10` sets `ws+0x3A0 = 1`). No event relay was built: the runtime probe needs an Episode 12 seed before Order 68 (G26), which
does not exist yet.

**Music (G118, RE only, nothing built).** No music code in native/mod. Leads: `MsgMissionBgmPhaseChanged` (RTTI `0x144DD9FF0`),
`MsgDSUpdateBgm` (`0x144C63350`), `DSBgmComponent` (`0x144C235B0`), `DSBgmManagerResource` (`0x144C7E170`); the DC music player's
exported node functions: `DSGetMusicPlayerPlayingMusicId` `0x143420D20` reads `[[[[[0x147C0D6D0]+0x20]]+0x48]+0x18]+0x20` (a cheap
read), but `DSOpenMusicPlayerTrack` (`0x143420E20` -> `0x143421840`) only sets a track's flag bits (an unlock, a save change), not a
play: no play path for 'listen together' was found. The scripted cue relay, her combat BGM from "engaging her" and 'listen
together' (opt-in only: undecided by the user) all need the BGM system's RE first.

### Likes from the guest (round 48, M14 G123; also the G117 pickup finding)

Her world is a copy of the host's save, so the online gate drops her likes manager's sendLike (W2: it would go out with her
account for his world) and the host never learned of her like. Built in like_relay (`like_relay.{hpp,cpp}`; the pure part
`like_rules.hpp`, `st_like_rules_tests` 192 checks; the message in `scene_rules.hpp`):

* **The message:** **LIKE** (SCN1 type 12, 20 B: a session-unique u32 id, u16 likes 1..99, u8 flags game / test, u32 her send
  time). Sent only to a host whose scene CAPS carry **kCap2Like** (`0x8000000`); a host that does not take it (an older build,
  `like_relay=0` there): nothing sent, one `[like] guest: n like(s) NOT sent: the host does not take LIKE ...` line.
* **The guest:** in the gate's sendLike drop (`online_gate.cpp` H_like, role 2 only) `NoteGameLike` reads how many likes the
  dropped record carried, as the sender's own lookup `0x142E0BEB0` reads it: the likes manager's queue `{i32 n at +0, entry* at
  +8}`, entries 0x70 bytes, `+0x10` given, `+0x14` sent, `+0x18` in flight; likes = given - sent - in flight, only when given - sent
  > 0 (fault-free reads, at most 512 entries). Because the gate drops the sender, the game never advances the entry's sent / in
  flight fields and the entry stays cumulative (its automatic-like path `0x142E0722D` adds to `+0x10` and `+0x18` and queues the
  key again), so the guest remembers per key (64 keys, the least recently used replaced; `likerules::NewLikes`) the count it
  already reported and sends only the growth (M14 review: a manual 5 then an automatic like on the same structure is 5, not 10).
  They wait in an outbox and go out summed, at most one LIKE a second.
* **The host:** each LIKE is taken once per link session (its id); the likes are summed and shown at most every 2 s, only while his
  world is played (no menu, cutscene, load; after 60 s waiting they are dropped, logged). Shown with the game's own presentation:
  * **the like counter pop:** the HUD record the game's like add `0x142E07580` builds (0x20 bytes: the counter before = the likes
    manager's `+0x18` + `+0x20`, the likes added, merge key -1, the settings value `[mgr+0x1480]+0x38`, item -1, three bytes)
    queued with `0x143092810` on the HUD at `[UISystem+0x68]` (UISystem through `0x1430125A0`). The HUD queue: count `+0x420` (at
    most 0x20; a full queue drops the record), read index `+0x424`; the like widget `0x143093B50` shows the records in order and
    `0x143087190` clears the queue once the read index reaches the count. A waiting record with the same merge key and display
    time left takes the likes instead.
  * **Sam's ReceivedLike line** through the game's voice path (`audioprobe::TestSituation`, situation 0 ReceivedLike), at most
    every 30 s.
  * **once a session one native info-log line:** "Likes from <partner> are shown on your counter; your own like count does not
    change." (`nativeui::Post`; no banner: the user's native-UI rule).
  * Nothing is added to his likes manager: it is only read, before the pop and 3 s after (`counter after the pop: n unchanged, n
    changed` in the status). Nothing goes to his save or the game server.
* **Byte checks:** show side 0x142E4EF17 (the manager global load), 0x142E07580, 0x142E0775E, 0x142E077A1, 0x143088D60,
  0x143092810, 0x1430125A0 and the rip targets (the manager global, the like add's calls, the UISystem global at 0x1430125B9);
  send side 0x142E14886, 0x142E0BED4, 0x142E0BEF0, 0x142E0BF4E and the lookup's rip target. A failed check turns that side off
  with one `[like] <role>: byte check FAILED: ...` line (a host off does not say kCap2Like); every game call is SEH-guarded (a fault
  turns the show path off).
* session.ini `like_relay` (default 1; the launcher writes none). Logs `[like] ...`; debug action `like_relay`
  ([debug-actions.md](debug-actions.md) "Like relay").
* **Proof:** `20261206-131847-two-games-like-relay` PASS (docs/hidden-testing.md "Round 48 M14 G123"): her test like -> his `[like]
  rx 1 (..., 23 ms after she sent it): taken`, the pop queued (the counter 476762 + 1, HUD queue 0 -> 1), ReceivedLike check 1
  queued 1 (Sam's "Feels good." in screenshot 01), the info-log line (screenshot 02, with the native like counter showing +1 over
  476762), the likes manager's counter 476762 3 s after both pops; two more summed as `rx 2`, no second ReceivedLike or info-log
  line; saves unchanged, 0 game-server writes, the Steam stats guard on. **Not run:** a real like of hers through the gate's drop
  (her game sees the host's mirrored structures as her own, so it gives no like to them; a like reaches the drop only for another
  player's structure, which a two-game local run does not have: the read path is byte-checked, not run; the highway likes her game queues while she drives
  go the same way, also not run), the HUD queue full (0x20),
  an older peer, two PCs.

**Pickups (G117, RE only, nothing built: blocked).** The collectible manager is `DAT_147BF5F68`. A `DSCollectibleLocator`'s spawn
`FUN_142D7F0C0` builds one record per instance (its world transform as doubles, a GUID from `FUN_141E28100(locator, out, i)` and a
crc32 of it) and registers it with `FUN_142D7F4C0(mgr, rec)` in the container at `mgr+0x2DD98` under the lock at `mgr+0x31CF0`
(id at `rec+0x48`, type byte at `rec+0x54`). The player's pickup handler `FUN_1428E8490(handler, ?, event 0..3)` takes on event 3;
`handler+0x50` is the collectible's runtime object (type byte `+0x12`, id `+0x60`, `FUN_142D81420`); crystals go in through
`FUN_142789D80` (equipment item type 0x15; info-log items 0x130849FA / 0x5492DEE5); the type tests are `FUN_142D82880` (4..0xB,
0xC..0xD), `FUN_142D828A0`, `FUN_142D82AF0` (3, 0x15..0x16), the value `FUN_142D83380(mgr, rec, 0)`; `FUN_1428E5E50` only releases
a reservation; `DSCrystalEntity` (RTTI `0x144C5A610`, vtable `0x143DEC128`) has no pickup logic of its own. Not found: the
"collected" state the save keeps (where a taken record is marked) and a path that hides one record in her world, so no pickup
table was built: hiding his pickups needs that state decoded first, and none of the seeds has a known crystal cluster position for
the proof. Her pickups as requests the host collects: no safe grant path (the game's own collect on the host needs his Sam at the
item), so they would be refused with one native info-log line; crediting the host with her pickups is the user's choice
(BALANCE is HOST PAYS).

### Link security and Steam invites (round 48, M14 G24 + G25 + G125)

The DST1 code was the only credential, UDP mode sent the host's save readable (authenticated by the link's HMAC, not
encrypted), the raw log showed peer IPs and SteamIDs, and the Steam invite code (rich presence, Join Game) had no callers.

* **Pinning (G24, `pin_guest`, default 1; a Steam host):** `stcoop::link::SessionConfig::pin_first_peer`. The first guest
  endpoint (her SteamID) that commits a link session is pinned for the hosting session (the host game's life, the code's life):
  `[link] guest pinned: steam:...1234 is the only guest this hosting session takes (pin_guest=1)`. A HELLO from any other account,
  even with the right code, is answered with a K_hs-authenticated **REJECT pinned** (reason 7) after its MAC and build checks:
  `[link] refused a second guest steam:...5678 with the right code: ...` (at most one line per 10 s; `SessionStats::pin_refused`
  counts all). Her guest game logs `[link] rejected: pinned (verified=1) - this host already took another partner this session
  (the host restarts the game to take a new one)` and retries every 5 s like any reject. She herself reconnects as before (also
  after the host lost her). The UDP link does not pin (an address and port change on a reconnect); its credential stays the
  secret. `pin_guest=0`: the old way (a second guest may take the free slot once the first is lost).
* **Channel 4 sealed in UDP mode (G24; always on with the UDP transport, no setting):** every STX1 message (the save transfer) is
  sealed with **AES-256-GCM from Windows CNG** (`stcoop/link_seal.hpp`, `native/net/link_seal.cpp`; no cipher of our own):
  * keys: `SessionKeys::seal_g2h` / `seal_h2g` = Kdf(K_psk, "seal-g2h" / "seal-h2g", Ng || Nh): fresh for every link session (both
    nonces random), one per direction, never logged; the CNG key objects are destroyed at the next session;
  * nonce: the direction tag ("G2H1" / "H2G1") then a u64 counter from 0 that only goes up (a counter is never used twice, also
    when the message was not queued); AAD "STSEAL1" + the channel;
  * a sealed message = counter (8) | ciphertext | tag (16): 24 bytes more, so STX1's CHUNK is now at most **984** data bytes
    (was 1000; 8 + 6 + 984 + 24 = 1022 fits the reliable channel's 1024; a static_assert in save_xfer.hpp);
  * the receiver opens a message only with a counter above the last one it opened; one that does not open is dropped and
    counted (`[link] channel 4: a sealed message (n B) did not open (bad_tag|replay|...)`); a message that cannot be sealed is
    never sent in the clear (`... could not be sealed ...: not sent in the clear`);
  * Steam mode: not sealed by us (Steam Networking encrypts its own traffic). Both games run the same build (play mode refuses
    another build), so no capability is needed. Lines: `[link] UDP: the save transfer (channel 4) is sealed ...`, per session
    `[link] channel 4 (the save transfer) sealed with AES-256-GCM (CNG) for session N`, `first sealed message sent / opened`.
* **Redaction (G24, `log_redact`, default 1):** every line of `stranded_together.log` goes through `redact::RedactLine`
  (`native/mod/redact_rules.hpp`, the launcher's policy): a SteamID64 (a 17-digit run starting 7656119, or any individual
  SteamID64, `(id >> 32) == 0x01100001`, so the newer `765612...` accounts too) keeps its first 7 and last 4 digits (`7656119XXXXXX1234`),
  a public IPv4 address its first two parts (`81.2.x.x`; loopback, private, 100.64/10 and 26/8 addresses are shown), a DST1 code
  becomes `DST1-<redacted>`. The link formats its peers masked at the source (`steam:...1234`, `a.b.x.x:port`); the launcher's
  status page shows `steam:...1234` as "Steam player ...1234" as before. The first line after the config shows it working: `[mod]
  log redaction on (log_redact=1): a SteamID 7656119XXXXXX7930 and a public address 203.0.x.x read here as written`.
  `log_redact=0` (a developer's own two-PC debugging) writes them as they are, with one line saying so.
* **Steam invites (G25, `steam_invite`, default 1; the Steam transport; `steam_invite.{hpp,cpp}`, the rules in
  `steam_invite_rules.hpp`):**
  * **The host's rich presence:** `status` "Stranded Together: hosting co-op" / "... in co-op (host)"; `connect` =
    `+stranded_join <code>` (round 49, M15 G130: the code ends in `#<version>`, this build's numeric version, as the
    launcher's Host code; `link::BuildJoinCode`) **only while the host waits for its first guest** (no guest pinned, not
    connected): a Steam friend
    sees "Join Game". Rich presence is visible to every Steam friend and the code is the credential, so `connect` is taken down
    as soon as the first guest is pinned or connected (and with the pin no other account gets in anyway). A host of more than two
    players (`max_players` above 2) keeps it up until every place is taken (`link::FreeSlot`). A guest shows
    `status` "Stranded Together: in co-op (partner)" only. Checked once a second on the game thread, set only on change:
    `[invite] rich presence: status '...', connect set (...) | removed (...) | none`. Steam clears it when the game exits. The
    whole-mod emergency stop (a per-frame tick fault) clears both keys at once (`invite::EmergencyStop`; `[invite] emergency
    stop: rich presence cleared ...`), since Tick never runs after it.
  * **Join Game when her game is not running:** Steam starts ds.exe with `+stranded_join <code>` on its command line. The mod's
    start-up thread (before session.ini is read, before any hook) writes `stranded_together/join-request.txt` (line 1 the invite
    string, re-formatted from the parsed code with the host's `#<version>` kept (round 49, G130), line 2 `utc_ms=<now>`; it
    holds the secret like session.ini, never logged) and starts `StrandedTogether.exe`; then
    that game ends at once (`TerminateProcess`, nothing opened yet): a co-op guest needs the launcher's set-up (her sandbox save
    folder, session.ini) first. Lines `[invite] Steam Join Game for steam:...1234: the code went to the launcher ...` and
    `[invite] Steam Join Game: this game closes now ...`. Without the launcher in the game folder (or when it does not start) the
    game goes on as a plain start and the file waits 5 minutes for the launcher.
  * **Join Game while a co-op game runs:** steam_owner registers the 337 GameRichPresenceJoinRequested callback
    (`[steam] GameRichPresenceJoinRequested (337) callback registered`); `ParseJoinRequest` is strict (the exact prefix, one
    token, the code's host = the friend who was clicked). A guest already joined to that host: nothing to do; her own code:
    ignored; otherwise the code goes to the launcher the same way (at most one per 10 s) and one native info-log line says
    "Steam Join: the code is in the Stranded Together launcher. Quit the game, then press Join there." (no banner: the native-UI
    rule). A plain game (no co-op session) runs no mod code, so it ignores Join Game: quit it first, then Join Game starts it as
    above.
  * **The launcher:** polls `join-request.txt` once a second while no session runs, takes it once (deletes it; stale after 5
    minutes or a bad code: deleted, `join_request=refused reason=...` in launcher.log) and opens Play > Join with the code in the
    field (`LauncherModel::take_join_request`); the player still presses Join ([launcher.md](launcher.md) "Steam Join Game").
* **Voice chat (G125, docs only):** the mod has none of its own (voice_sync relays the game's own lines); players talk over
  Discord or Steam voice chat ([launcher.md](launcher.md) "Talking to each other").
* session.ini `pin_guest`, `log_redact`, `steam_invite` (each default 1; the launcher writes none):
  `[config] pin_guest=1 log_redact=1 steam_invite=1`.
* **Tests:** `st_link_security_tests` (151 checks): AES-256-GCM through CNG against the GCM spec's test cases 13-16, the channel
  seal (counters, replay, tampering of each part, direction, another session's keys, another channel, sizes, gaps), the seal key
  schedule, pinning with one host and two guests (REJECT pinned while she is connected and after she is lost, her reconnect, the
  old behaviour without the pin, both ends' seal keys equal crosswise), the redaction and the invite rules (presence, join
  decisions, join-request.txt, the command line Steam builds, the 337 payload); `st_launcher_core_tests` (join-request.txt parse,
  the real model taking it once, stale and bad ones deleted); `st_save_xfer_tests` with the 984-byte chunk.
* **Proof:** `20261206-135440-two-games-link-seal` PASS (docs/hidden-testing.md "Round 48 M14 G24"): both games `[link] UDP: ...
  sealed`, the session's seal started on both, the host's first sealed message sent (82 B -> 106 B), hers opened (106 B -> 82 B)
  and the other way, the host's 1762768-byte save in 1792 sealed chunks, `received ... in 4.9 s (351 KB/s), sha256 equal,
  checkpoint.dat valid` (an unsealed run took 5.4-6.6 s), she reached the world; no "did not open" line, no full SteamID64 in
  either log, the redaction sample masked; host saves unchanged, 0 game-server writes, the Steam stats guard on for both.
  **Not run (needs two PCs and two Steam accounts):** pinning over Steam (a second account refused), the rich presence on a
  friend's list, Join Game with the game closed (Steam's command line -> the launcher's Join) and with it running (337).

### Partner activity, the tag's gates, lifts and doubles (round 48, M14 G121 + G122 + G124 + G129)

The user's native-UI rule holds throughout: nothing here draws a panel, banner, pip or tag suffix. The partner's activity is
logged (and, opt-in, one line in the game's own info log); the name tag is only ever hidden; a partner body is only ever
taken away or swapped for another real body; the partner's name before a subtitle goes through the game's own subtitles.

* **The activity code (G122, `pose_wire.hpp` `Activity`, `presence_rules.hpp`):** every pose carries the sender's dominant
  activity in STP1 flags bits 8..11: photo mode (6), the system pause (1), the pause menu (2), the cuff map (3), a terminal (4),
  the cargo menu (5), the weapon selector (7), a radio call (8), else playing (0). Photo mode comes first: the game holds
  SystemPause while it is open (run 20261206-144444). While the sender's Sam sleeps in a menu the 2 Hz keepalive goes for any
  activity now (with kPoseStopped only when stopped); it never has kPoseValid, so an older build drops it as before, and a live
  pose's extra bits are ignored by it. The receiver logs `[sync] partner activity: <name> (on its live poses|its keepalive)
  (#n)` and `... playing again after <name>` once no pose carried it for 1.5 s. session.ini `partner_activity_notice=1`
  (default **0**, needs the user's choice) also posts one line in the game's own info log once one activity (not the weapon
  selector, not a radio call) lasted 30 s: `<name> is in the map` (loc_rules.hpp, the game's language where translated). The
  roadmap's tag suffix ('Host - map') and its 30 s banner are skipped (native-UI rule). Ours: `[sync] our activity: <name> (sent
  to the partner on the poses, code n)`.
* **The tag's own gates (G122, `nametags.cpp`):** the tag hides, with its own reason, for photo mode (`[tags] hidden: photo
  mode`), the weapon selector (WeaponSelector, bit 7: `hidden: the weapon selector`) and the game's own HUD hide (bits 44 / 45),
  before the stop mask's gate (photo mode also stops the game). Photo mode has no game-state bit: the photo-mode object
  [0x147BFCFC0] +0x10 (its update 0x142F12900 is called with it from 0x14263BE17; the toggle 0x142F11D10), two byte checks
  (`[tags] photo mode read from [0x147BFCFC0]+0x10 (2 byte checks ok)`; on a mismatch the tag is not hidden for it, one line),
  `[tags] photo mode ON|off`.
* **The lift (G121, `presence_rules.hpp` `LiftHold`, player_sync):** going down, the game sets PrivateRoom (requested) at the B
  press on the terminal's pad, before the lift moves, so the room's hidden poses (G65) take the body away on the partner's game
  before it sinks: proven now with the host riding down while the guest stands beside him (no body below the floor, no tag).
  Coming up, the lift brings Sam up after the room's state has gone: the hold keeps the room's hidden poses (kPoseRoom) going
  while Sam rises in place (more than 0.25 m/s up, less than 1.5 m away from where it began), until he has not risen for 0.5 s,
  walks off or 15 s are over: `[room] lift hold #n: ...` / `[room] lift hold #n ended (<why>) after <s> s, Sam rose <m> m: live
  poses again`. The way up has no scripted room exit (round 42), so the hold is built and unit-tested only. **Facility gates
  and doors** (kept open while the partner is inside the gate volume): not built, no RE of the gate component yet.
* **The partner's lines with the name (G124, `partner_voice.cpp`):** with `voice_subtitles=1` a partner line's subtitle shows as
  `<name>: <line>` through the same request (0x14361A6C0), with a LocalizedTextResource of the mod's in place of the line's own
  (sub_relay's layout: the vtable 0x143C1E730 byte-checked at the hook's install, the line's GUID, a refcount the game never
  brings to 1, the prefixed bytes, **the line's own subtitle mode**: the game's subtitles option still decides). The game's text
  bytes are UTF-8 (the text read 0x141DEBD70 decodes them with 0x141918FF0, whose step 0x141919200 is a UTF-8 decoder), so a
  CJK name shows in the game's own subtitle font. The name: the partner's STN1 name, else what its tag says ("Host" / "Guest";
  echo: our own). One of 16 resources, reused at least 20 s apart, claimed with a compare-exchange (the hook may run on any
  thread); none free: the line shows without the name. `[pvoice] the partner's name before its subtitle: on (...)`, `[pvoice]
  subtitle with the partner's name: "<text>" (#n)` (the first 20), the counts line `kept (n with the name, n slots busy, n no
  name, n unreadable)`. **The launcher** writes `voice_subtitles=1` by default with the voice (Debug options: "Show your
  partner's lines as subtitles (with their name)", settings key `voice_subtitles`; off writes nothing, the mod's default stays
  0). Text emotes for a silent Fragile partner: skipped (native-UI rule: custom text over the body).
* **The mod's lines by the game's language (G124, `loc_rules.hpp`, native_ui.cpp):** the game's written language is read every
  2 s ([0x14577D3F0] +0xB0 through GetWrittenLanguage 0x1435882E0 = `mov rcx, [..]; mov rax, [rcx]; jmp [rax+0xB0]` and the
  getter 0x141A12F50 `mov eax, [rcx+0xB0]; ret` on the text-language manager, vtable 0x143BA6488; byte-checked, read, never called): `[nativeui] the game's written language: <name> (<n>); the mod's notices use
  <lang>`. The co-op notices' formats (notice_rules.hpp: cutscene, link, story-follow, version and session lines; room_rules.hpp;
  the activity notice) come from one table: English, and Japanese for every line (each translation keeps the English line's
  conversions in order, unit-tested); any other language reads English. session.ini `notice_language=auto|en|ja` (default auto).
  The title label stays ASCII (coop_rules SafeHostName). The host's name reaches the guest's title in the handshake now: a
  game that sends no pose (the title, a load, a menu) sends its STN1 name alone once a second (`[tags] our name sent alone`).
* **CJK names on the tag (G124, overlay_font.cpp, game_font.cpp):** when the partner's label needs them, the game's own fonts
  are read from the installed game (memory only, a worker thread) and merged into the tag's ImGui font after the menu font:
  Japanese `interface/fonts/ds/sstjpproregular.core` (kana and Han), Simplified and Traditional Chinese
  (`mxiangheheiscprobook`, `mxiangheheitcbook`; Han after Japanese), Korean `seolsansbook`, Arabic `sstarabic`: `[tags] the
  game's Japanese font 'SSTJpPro Regular' (7170 glyphs, ...) merged into the tag font`. A font that cannot be read leaves those
  glyphs as boxes (one line).
* **NPC doubles (G129, `npc_double.cpp`, `presence_rules.hpp` `DoubleGuard`):** once a second, while a real partner body is
  shown whose character is a story NPC (the body path's code after `demo_`: not Sam, the porters, the guard or the medic), the
  receiver walks the World's entity list (World::AddEntity byte-checked, as the census) for an entity within 40 m of the
  partner body whose resource location names the character (a token match: `fgl` in `.../demo_part_fgl_body_holo_new`), is
  not another player's body or a part of one (with three or more players somebody else may play the same character), is shown (entity flag 0x2: a terminal keeps a stack of character holograms at one spot and shows one at a time, run
  20261206-151055) and is not the mod's own (the hologram stand-in, refused ones too, or a part of it). One within 30 m turns
  the guard on: the partner shows as the porter body (FollowPeerCharacter respawns it) until none has been within 40 m for 5 s;
  a new world or 10 s without a partner body resets it. `[double] guard on (#n): a story NPC of the partner's character ('fgl')
  <m> m from the partner body: <location> (entity <p>)`, `[double] guard off after <s> s ...`. session.ini
  `npc_double_guard=0` turns it off. Only this game's view of the partner changes: nothing is sent or written.
  Since 2026-12-08 (all characters, docs/real-partner-body.md section 48) the code skips the `apv` and `part` prefixes
  (`demo_apv_ppf_body_def_v00` is `ppf`, `demo_part_fth_...` is `fth`), and the crowd codes are never story NPCs
  (`StoryCode`: Sam's variants, porters, Bridges crews, guards, medics, security police, Demens, preppers, soldiers).
* **Tests:** `st_presence_rules_tests` (232 checks: the activity code's dominance and bits, the watch and its notice, the tag's
  gates, the lift hold, story codes, location tokens, the guard's hysteresis), `st_loc_rules_tests` (377 checks: every
  translation's conversions, the language parse, UTF-8 encode / cut / prefix, the font bits), `st_launcher_core_tests`
  (voice_subtitles written, parsed, saved, only with the voice).
* **Proof:** `20261206-152013-presence-echo` PASS: the 'Tag テスト' tag drawn with the game's Japanese font (shot 01), photo mode
  ON -> tag hidden, activity photo mode (6) (shot 03: no tag), START -> activity map (3), the subtitle `Tag テスト: ...got it
  tough!?` in the game's own subtitles (shot 05). `20261206-151738-two-games-presence` PASS (the launcher's Local test files): his
  map -> her `partner activity: map`, then `playing`; her config `voice_sync=1 voice_subtitles=1` from the launcher's file and his
  line in her subtitles as `Host: ...got it tough!?`; on his game a test double 10 m from her Fragile body -> guard on, her body
  the porter body, guard off 5 s after the test double went, her Fragile body back; he rides the South Knot lift down: his
  game's room hidden poses from the B press, her game took his body away (shots g10-g14: no body, no tag, the pad empty).
  Saves unchanged, 0 game-server writes, the Steam stats guard on. **Not run:** the weapon selector (RB held did not open it at
  the Mountain Knot or the South Knot pad), the lift hold coming up (no scripted room exit), a real story NPC double in
  gameplay (no seed with Fragile in gameplay known), a Japanese game's notices, Korean / Chinese / Arabic names.

### The partner's body while a game is stopped (round 13, 2026-12-11)

The Discord report "the guest appears as the hologram object and not a character": the host saw the Bridges guard hologram
for 10 minutes while the guest's game sat in a system pause after her late join, and the marker prop for 38 minutes after a
pause menu of his own. Three keys, default 1 (docs/real-partner-body.md section 53):

- `body_wait_stopped`: no hologram while the partner's game is stopped and her character is not known yet (no body; her
  real character at her first joint frame). This alone shows nothing instead of the hologram while she is stopped.
- `body_pause_defer`: no partner body load starts while this game is stopped or loading, and a load in flight does not count
  the stopped time toward its timeout.
- `body_recover`: a load timeout no longer refuses her character for the session (still at once, so the chain falls back
  after one timeout as before, but only until a new world or a new link session); the chain climbs back from the hologram
  or the marker to the real body (60 s, then 120 s, then 300 s; at once after a new world, a new link session, the end of
  this game's stop or her new character). A climb at a body that still cannot load shows no partner body for one or two load
  timeouts (about 20-40 s) before the fallback comes back, at most 5 times a world.

Why her game stayed 611 s in a system pause is not known (the host's log cannot tell; the guest's log of that session was not
sent). The hidden repro of the order (the host in his private room, the guest's late join) played 5 s after her load
(run `20261211-234423-two-games-late-room`).

### The partner's body at a terminal or postbox (round 17, 2026-12-19)

The report "player that interacts with postbox turns the other player into a hologram", permanent until reconnecting
(docs/real-partner-body.md section 56). A terminal, postbox, MULE post, locker, structure UI or the cargo menu puts that
player's Sam to sleep with short wake-ups between screens; a partner body load started on a wake-up and finished after he
slept again was refused for the whole session, so the other player stayed the hologram until F7 or a restart. Now:

- (no key) such a body is torn down and loaded again once Sam is up, not refused (bounded: 8 in a row while Sam was asleep at
  the realize, 2 while he was up with no skeleton published, then the old session refusal; review fix); with `body_recover` a new
  link session forgets every refusal and the climb back forgets them once per world, so no fallback outlives a reconnect. In
  v1.0.12 a link reconnect did not clear this refusal, so if the reporter's "until reconnecting" meant the link coming back, a
  load-timeout refusal or the starvation fallback is as likely a cause; `body_ui_hold` covers both.
- `body_ui_hold` (default 1): no partner body load while our Sam is in a terminal or the cargo menu or awake for under 1 s
  (the body comes back about a second after the menu closes); and the other game keeps the body of a player at a terminal
  where he stood (no "partner silent for 10 s" removal, no hologram on his first poses after it). Run
  `20261219-103303-two-games-body-terminal`, on the final DLL `20261219-125025` (docs/hidden-testing.md "r17: B1", "r17: review
  fixes").

### Hosting alone, and the mod's own cost (round 17, 2026-12-19)

A tester's game stuttered only when hosting, with no guest joined (their v1.0.12 logs: hosting alone). The mod did it: the
MULE table's registration walked the game's whole actor registry (12,156 actors) in one frame once a second on the host,
partner or not (8.5-9.5 ms here, about 23 ms on their PC, whose memory reads are about 2.7x slower), and the carriers', bots',
boss census's and enemy sync's walks did the same every few seconds. Three keys, default 1:

- `perf_alone`: with no partner (no HELLO from one), the MULE table's registration waits (`[enemy] tgt: registration waits
  for a partner (hosting alone; perf_alone=1)`; the partner's HELLO registers it at once) and a table left behind is retired
  after 5 s alone, so the enemy-target hooks pass straight through; our gear is read once a second while no partner and no self
  view (`[gear] no partner and no self body: our gear read every 1 s`); the carriers' walk of an empty world every 10 s unless
  the actor index is fresh.
- `actor_index`: one shared pass over the registry, a slice per frame (500 ms a pass with a partner, 2 s alone), read by enemy
  target, enemy sync (and its camp walk), the boss census, the carriers and the bots instead of their own one-frame walks
  (docs/enemy-sync.md section 42). A new MULE reaches them up to one pass later.
- `perf_log`: `[perf] machine:` once (CPU, the cost of one memory read) and `[perf] 60 s:` every minute in the world (the
  mod's tick mean / max, ticks over 2 / 4 / 8 ms, frames over 20 / 33 ms, the modules with calls over 2 ms) and `[actidx] 60
  s:`; the `perf` debug action (docs/debug-actions.md "Perf"). Log only.

Runs `20261219-110551-perf-host-alone` and `20261219-111434-perf-two-games` (docs/hidden-testing.md "r17: B2"), on the final DLL
`20261219-125845-perf-host-alone` and `20261219-125235-perf-two-games` ("r17: review fixes"). Hosting alone, the mod's tick on
the test PC: mean 0.5 ms, 0-2 ticks a minute over 4 ms, none over 8 ms (before: about 60 a minute over 8 ms). Hosting with a
partner the ticks over 8 ms fell from 146-178 a minute to 1-2, but ticks between 4 and 8 ms rose (about 345 a minute over 4 ms
in a steady linked minute, against about 70-136 in that band before), mostly our gear read (0.8 ms ten times a second): on a PC
with 2.7x slower reads those are 11-22 ms ticks, so hosting with a partner may still hitch there until the linked gear read is
cheaper (docs/open-work.md).

### Knocked-down MULEs during a menu (round 17, 2026-12-19)

The report (the user hosts): "using a mule postbox or interacting with any inventory thing like the vehicle cargos makes all
knocked down mules revive for the guest until I close the cargo menu, then they fall again" (docs/enemy-sync.md section 43). A
menu puts that player's Sam to sleep; in the host's menu his game removed her body and his enemy sync stopped sending, and in
hers her enemy sync gave every frozen mirror back at once, so the down MULEs (frozen mirrors posed lying, alive in her world)
stood up in her world until the menu closed. `enemy_menu_keep` (default 1): the host goes on sending from her place through
either menu and 6 s after it (her camps stay hers during hers), the guest keeps every frozen mirror as it is through her menu,
and a down mirror's silence release waits while the host's menu is fresh (a v1.0.12 host). The cap of one terminal or cargo
menu is the larger of `enemy_pause_keep_s` and 600 s; a pause menu or the map keeps `enemy_pause_keep_s` (review fix). Our Sam
asleep in the world with no menu state named (and no cutscene, load, private room or death) counts as a menu too, since which
game state a vehicle's cargo screen or a MULE postbox sets is not proven; after a menu the host holds her place up to 20 s while
her poses arrive (review fixes). Run two-games-enemy-menu (docs/hidden-testing.md "r17: B3", final DLL 20261219-124742); a real
postbox or vehicle cargo screen is not run (the START map's cargo menu stands in).

### Your own character's body no longer throws Sam (round 13, 2026-12-12)

The Discord report "the guest is flying in the air infinitely even after reloading save": with the self view on and a
cinematic character (hers: Cliff in flashback), her own Sam was pushed around at 15-30 m/s, thrown off the slope and died
21-25 m lower, and a reload put the same body back on him. The self body was a solid entity placed on Sam every update.
Two keys, both on by default (docs/real-partner-body.md section 54):

- `body_collision_off` (default 1): the self body's collision is turned off at its realize, before it is placed on Sam, and
  kept off.
- `self_throw_guard` (default 2): should a self body still move Sam (a fast jerky path, a drag across the ground, a lift),
  two seconds in a row on foot, the body goes for this world (Sam shown, one native info-log line); its second trip turns it
  off for the session. 1 logs only, 0 is off.

The partner bodies are unchanged (the partner capsule needs their collision flag). Runs: docs/hidden-testing.md "Round 13:
the flying guest".

### The partner's look: dirt, wet, the skeleton's light (round 48, M14 G120 + G128 + G86)

Presentation only, no UI of the mod's (the user's native-UI rule): the partner body itself changes, nothing is drawn over it.
Code: `native/mod/partner_look.{hpp,cpp}` (`plook::`), the rules in `native/mod/look_rules.hpp` (`BuildLook`, `Significant`,
`SendDue`, `ToVars`, `VarsMatch`, `ForceLights`; `st_look_rules_tests`), the message in `native/mod/scene_rules.hpp` (`LookMsg`,
`EncodeLook` / `DecodeLook`, SCN1 type 13, 54 B; strict: a field without its flag must be 0). session.ini `look_sync` (default
1; the launcher writes none); debug action `look_sync` ([debug-actions.md](debug-actions.md) "Look sync").

* **What is read** (fault-free, byte-checked once: `[plook] <role>: look_sync=1; byte checks: the look reads ok`): Sam's paint
  amounts through the game's own exported getters (DSPlayerSystem GetBloodAllPaintValue 0x1426E68E0 / GetMudsAllPaintValue
  0x1426E69D0 / GetTarAllPaintValue 0x1426E6C60: the paint object [Sam + 0x54F0], blood +0xA920, tar +0xA924 + 0xA92C, mud
  +0xA928 + 0xA930 + 0xA934), his suit battery (inventory [Sam + 0x54C8] +0x4810 / +0x4814, the refill 0x1427E1010 checked), and
  from his porter suit's ArtPartsShaderVariableComponent (ArtPartsData +0xF0; 107 parts): the skeleton's light (colour
  0x0978E0A1, intensity 0x2B11751D on the BatteryEmission / EmissionHeavy / EmissionSupport parts 33 / 39 / 51), the battery
  gauge (0x43FC0EA7, part 13, battery / 10) and the timefall wear (0x32D5AE44, all parts).
* **What is sent:** LOOK at most 4 times a second, at once on a significant change (battery 2 %, gauge 20, paint 5 %, wear 1 %,
  any light change) and every 5 s, only to a partner whose scene CAPS carry kCap2Look (0x10000000); a partner without it is
  logged once. `[plook] <role>: our look sent #n: battery .. % (gauge ..), skeleton light lit|DARK|none: part 33 (r g b) x I ...,
  timefall wear .., paint blood .. mud .. tar ..` (` (test)` on a test look).
* **What is shown:** the skeleton's light and the gauge go onto the partner's skeleton pieces (her exo carrier on the host's
  screen, the Sam body's own parts on hers) with gear_look's byte-checked shader-variable set, only on a 107-part porter suit,
  and are read back (`the partner's look on the exo carrier|body <p> (a new|a repeated apply #n): n variable(s) set; read back
  yes|NO; ...`); re-checked every 2 s. The game's own values go across as they are: a skeleton her game shows dark shows dark
  on his. The wear is put on as well; a look from an older link generation is dropped.
* **Wet:** nothing to send. The game's rain wetness is a global shader constant (WeatherSystem "Wetness", the frame constants at
  0xDC) that every character material reads, the partner body's included; WXBEAT makes the weather the same (the probe echo in
  rain: both wet).
* **Dirt, mud, tar, blood:** logged only. The game paints Sam through his mesh-paint textures (DSPlayerPaintEffectComponent); no
  path to put the amounts on the partner body was found.
* **Odradek scan marks (G86):** the host's scan already reaches her as the game's own scan (O3, `odradek_sync`: her wave
  restarted with its survey step at his origin, steps 0x7F), so her game draws its own ground and footprint marks around him.
  No result marks are sent and no overlay mark is drawn.
* **Not built:** the terrain stamp / snow trench at the partner's feet (SnowInteractionSystem's follow-position functions found,
  not wired), the particles on the hidden bones, the glide bit plus a prop, the hologram device (RTTI and strings only). Her game
  did not darken its own skeleton light at battery 0 within 4 s in the run, so a drained battery shows as the gauge and the
  0 % line, not a dark skeleton, unless her game darkens it.
* **Proof:** `look-probe-echo` (run 20261206-154536) and `two-games-look` (run 20261206-161536; [hidden-testing.md](hidden-testing.md)
  round 48 G120 / G128 / G86). Saves unchanged, 0 game-server writes, the Steam stats guard on.

### Difficulty between the two games (round 48, M14 G126; also the G127 and G119 findings)

No UI of the mod's (the user's native-UI rule): a mismatch is one line in the game's own info log on each game, never a banner.
Code: `native/mod/settings_match.{hpp,cpp}` (`setmatch::`), the rules in `native/mod/settings_rules.hpp` (`BuildSets`, `SendDue`,
`Compare`, `NoticeStep` / `NoticeText`, `FollowDecide`, `TestTarget`; `st_settings_rules_tests`), the message in
`native/mod/scene_rules.hpp` (`SetsMsg`, `EncodeSets` / `DecodeSets`, SCN1 type 14, 16 B, strict), the line in
`native/mod/loc_rules.hpp` (English and Japanese, with the difficulty names). session.ini `settings_match` (default 1) and
`difficulty_follow` (default 0); the launcher writes neither. Debug action `settings_match` ([debug-actions.md](debug-actions.md)
"Settings match").

* **Where the game keeps it (RE, ds.exe DC):** the player profile DSPlayerProfile (`[0x147BE6A48] + 0x260`, the getter
  0x142DD4170) holds its byte settings in an array at +0xA0 indexed by EDSPlayerProfileValueType (enum descriptor 0x144C66A40);
  `GameDifficulty` is value 6 (the key `"GameDifficulty"` of profile\game_settings.cfg), read by 0x142DC8EC0. The values are
  EDSDifficulty (0x144C73E20): 0 Very Easy, 1 Easy, 2 Normal, 3 Hard, 4 Very Hard. The game's difficulty getter 0x142E1EF10 (65
  callers: damage, the BT hunters, enemies) returns a forced value first when `[0x147BF83C0] + 0x614` is set (`+0x615`), else the
  profile's (above 4 reads Normal); 0x142E1EFC0 reads the profile's only. Each game plays its own player's profile: the guest's
  sandbox profile is hers, not the host's. 5 byte checks plus the three RIP targets; a failed one turns the module off with one
  line (`[settings] <role>: ... byte checks: the difficulty reads OFF - byte check FAILED: ...`).
* **What is sent:** our difficulty (read twice a second, read only) as SETS to a partner whose scene CAPS carry kCap2Settings
  (0x20000000): at once on a new link and on a change, then every 10 s. A partner without the bit (an older build or
  settings_match=0) is logged once and gets nothing. `[settings] <role>: our difficulty: Very Hard (profile byte 4)`, `our
  difficulty changed #n: a -> b`, `SETS sent #n: ...`, `the partner's difficulty rx #n: ... (its changes n)`.
* **The compare:** what each game plays by (the forced value when the game forces one). Every change of the result is logged on
  both games: `[settings] <role>: difficulty compare: ours Easy, the partner's Hard: MISMATCH|the same`. A mismatch that has
  lasted 3 s posts ONE line in the game's own info log on each game (`nativeui::Post`): "Difficulty differs: you play on Hard,
  the host on Easy. Shared fights use each game's own setting." (the host's names "your partner", or the partner's name; Japanese
  when the game is). The same pair stays quiet while it lasts; a new pair posts again, at most one line per 20 s; a passing
  mismatch (both players changing within seconds, the follow's round trip) posts nothing. `[settings] <role>: mismatch line #n
  queued for the info log: ...`; a match after a line: `the difficulties match again (no line posted)`. The line waits for a
  played world (the title has no info log). The partner's SETS are dropped with its link session (`the partner's difficulty
  dropped (...)`).
* **difficulty_follow=1 (opt-in, default 0: the user's choice is open; the roadmap's "optionally lock the guest's option"):** on a
  sandboxed guest (host_save=1) only, her sandbox profile's difficulty byte is set to the host's (his profile value) when they
  differ, at most once per 2 s, read back (`[settings] guest: difficulty follow #n: Easy -> Very Easy (the host's); read back
  yes`); her own change is set back the same way (the lock); off for the session after 3 failed writes; not while her game forces
  a value. When the host's SETS go (the link, the partner gone) or the follow is turned off, her own value is put back if the
  follow's is still there (`difficulty follow stopped (...): her own Easy back`). Never on the host, never on a real-save guest
  (host_save=0: compare and line only). The byte is written in memory only (the profile's dirty flag at `[0x147BE6A48] + 0x69D`
  is not set).
* **Not covered:** the options menu's own change was not driven in a run (the test op writes the same profile byte the menu
  stores); the game's forced value (+0x614) was never seen set; other settings (aim assist, the auto likes) are not compared:
  they do not change shared rules. Two PCs not run.
* **Proof:** `two-games-settings` (run 20261206-164534; [hidden-testing.md](hidden-testing.md) round 48 G126). Saves unchanged,
  0 game-server writes, the Steam stats guard on for both games.

**G127 (rankings, DC racing, the firing range, Bridge Link): RE notes, nothing built.** Rankings, race and strand writes of the
guest are failed locally by the online gate (G01, M1: a host_save=1 guest's OTGC writes are failed at the request send; `urn:otgc_put_ranking_records` is a write by its verb `put`, world_rules.hpp `OtgcWriteName`), so her sandbox races and
ranks without touching the server. The DC races are one mission resource, `ds/mission/race_mission/race_mission` (its
DSMissionResourceBase objects carry `MissionId`, `IsAutomation`, `IsBestRaceRecord`; the track is
`levels/worlds/_l200_area02/leveldata/gl_ld/gl_ld_common/race/race`, the system graph `ds/mission/system/race/race_mission_system`);
the firing range is `ds/mission/frange_mission/*` with `ds/mission/system/firing_range/firing_range_mission_system`. Their mission
ids were not decoded (no RTTI type JSON for the packfile reader's field decode), and the race's start / countdown / result path in
ds.exe is not reverse-engineered, so the co-op race start (one countdown on both games, the race car as a shared vehicle) and the
time compare are not built. The time compare would be native info-log lines; the Bridge Link overlay row is skipped (native-UI
rule).

**G119 (wildlife): not built.** The roadmap's approach is "the mirror pattern within 60 m, if ever wanted": cosmetic, and the
user has not asked for it (needs the user's choice).

### The host's cargo drawn with its own model (round 40, M6 G54)

The other half of the cargo model: the host's order cargo is drawn on his partner body on her screen (and hers on his),
now each piece with the model the game itself picks, not an approximate cutscene case
(docs/real-partner-body.md 39.10).

* **Setting** `session.ini cargo_exact` (default 1; with `waist_cargo` on). Each game's STC1 frames carry
  `kGearCargoExactCap` while it can draw them; the other game sends every carried piece (back, arms, hips, hands; deliveries,
  Delicate, ToxicGas, barrels, the weapon cases and the ladder) as `kExact | model` only then. An older build never sees the
  flag and keeps getting round 20's values. Case 13 (Delicate) is drawn as Normal by size either way (it was never drawn).
* **Fallback:** a model the receiver refused for the session (or `bag_model` off) is drawn as v0.7's cutscene case of the
  same model, where one exists.
* **Logs** (native UI only: nothing on screen): `[gear] our carried cargo: n piece(s) sent as the game's own baggage model to
  a partner that draws them all (kGearCargoExactCap): back a, arms b, hips c, hands d: <models>`; the receiver's
  `[gear] baggage model ... of the config's model 30 ('PoisonGas')`; `gear 36 2`'s `cargo_exact 1 (...)` line; `gear 36 8
  <0|1>` switches it.
* **Proof** (docs/hidden-testing.md "Round 40 G54"): `20261204-135740-two-games-cargo-exact` PASS (complete-100; dev_cargo's Normal M and
  ToxicGas cases on the host drawn on the guest's screen as models 2 NormalMiddle and 30 PoisonGas, all 7 then 19 pieces
  as their own model; her stills match his own).
* **Not proven:** cargo on the arms or hands (no way to put it there in a hidden run; complete-100's arms hold equipment);
  Delicate (no non-Personal case 13 item exists); the body bag (G51).

### The cargo's condition across the two games (round 40, M6 G55)

Each world still judges its own cargo's wear (falls, timefall, shots); what is new is that each side now knows the other's
(docs/real-partner-body.md 39.11).

* **Setting** `session.ini cargo_cond` (default 1; the launcher does not write it). Each game's STC1 frames carry
  `kGearCargoCondCap` (flag bit 7); to a partner whose frames carry it, each carried piece's contents life (`+0x34` over the
  list item's ContentsDurability) and coating (`+0x30` over CaseDurability) go in a versioned trailer after the items, one
  byte each (half-percent steps, 0xFF unknown). The reads are the game's own `GetContentsLifeRate` / `GetCoatingLifeRate`
  (byte-checked; a mismatch: no condition is read or sent). An older build never gets the trailer.
* **Shown:** log only (native UI only: no overlay mark, no banner). The damaged texture variant on the partner's drawn piece
  is not done: no damage shader or variant of the baggage models is known (open).
* **Logs:** `[gear] the partner's frames carry the cargo condition flag and carry its cargo's condition (ours sent, theirs
  taken)`; `[gear] partner cargo condition: n piece(s) in this layout, k worn`; one line a piece that moves 5 % or more
  (or reaches 0): `[gear] partner cargo condition: piece #23 (NormalMiddle): life 100.0% -> 60.0%, coating 100.0% -> 60.0%`;
  `gear 36 2` adds ` life 60% coat 60%` to each partner piece; `gear 36 10 <0|1>` switches it.
* **Rain spots:** `session.ini bt_rain_cargo` (default 1, as before). 0: a mirrored rain spot (real timefall here) is held
  while this game's Sam is within its radius + 110 m (or his distance is unknown), so it never wears his cargo
  (docs/enemy-sync.md 26.2).
* **Shot replays** never wear cargo: a replay's hit on a cargo-class receiver is dropped at the bullet, the aimed test's
  control included (docs/enemy-sync.md).
* **Proof** (docs/hidden-testing.md "Round 40 G55"): `20261204-142624-two-games-cargo-cond` PASS (complete-100; the host's
  dev_cargo Normal M case worn to 60 % then 25 % with `dev_cargo 7`; the guest's log: `life 100.0% -> 60.0%`, then
  `60.0% -> 25.0%`).

### The host's story cargo: the body bag, bombs, living cargo (round 40, M6 G51-G53)

What these are (the cargo catalogue, `dev_cargo 5`, runs `20261204-135740` and `20261204-145740-two-games-cargo-story`): **DSBaggage2 pieces with a
list item**, not attached entities. The body bag is case 6 (10 list items, volume 4+, 45-55 kg); living cargo is case 16
(7 items, volume 2, contents byte 6, 27-30 kg); a bomb is the contents byte 3 (2 items, case 1 volume 3, 80 kg).
`cargorules::StoryOf(case, contents)` names the kind.

* **Drawn on the partner with the game's own model** (docs/real-partner-body.md 39.12): the body bag is a new exact model 31
  (`cargorules::kBodyBag`, `ModelName` "DeadBodyBag"): the game's chooser draws case 6 from its config's
  `DeadBodyBagModelResources` (`+0x250` count, `+0x258` the array, entry 0; the branch at `0x142C5AE80` byte-checked when a
  body bag is first made). The sender sends it as `kExact | 31` (0x9F) to a partner whose frames carry `kGearCargoExactCap`;
  an older receiver's `ExactModel` refuses 31 (draws nothing, as before). A bomb of volume 3 is 22 BombBarrel and living
  cargo 3 NormalLarge, both through G54's path unchanged.
* **Her copy (G50's strip):** a piece with an order link is order cargo as before. New: a body bag or a bomb with no order
  link is `Verdict::hazard`, host-owned too (stripped / locked like order cargo): her copy would be a second corpse or a
  second bomb timer in her world. Living cargo with no order stays hers. This widens the user's "only ORDER cargo is
  host-owned" for these two kinds only; `strip_order_cargo=2` (lock) or `0` (log) still apply. Her census line names the
  kind: `#n: 0x... attr 0 case 6 vol 4 order 30 state 2 body bag: order cargo -> stripped`.
* **Relayed in ORD1** (`kFlagCargo` 0x80, a trailer of up to 4 pieces: NameCode, order, baggage slot, kind, state; only to a
  guest whose SCN1 HELLO says `kCapCargo` 0x800; `link::kOrdersMax` 304 -> 356): the host tracks each story piece his Sam
  has held (`orderrules::CargoTrack`): carried (held), put down (in its slot, not held), gone (its slot empty or another
  piece: the game deleted it: tar, the sea, the incinerator, a delivery that consumes it). A gone piece rides ORD1 15 s;
  more than 2 going at once is a load and is forgotten. The guest logs each change (`[orders] host's story cargo: bomb
  911769584 (#1117, order 0) carried`) and, for a gone body bag or bomb, her game's own info log gets one line, "<host>
  disposed of the bomb" / "... of the body bag" (`nativeui::Post`; a host_save=0 guest: log only; once per piece for the
  game's life). Living cargo is log-only. No overlay element.
* **The bomb's timer:** the mission timers already ride ORD1 (G46 `kFlagTimers`, held / synced by order_timers.cpp), so
  the nuke's timer reaches her if 00270 uses a mission event timer (not verified: no bomb seed).
* **Proven** (docs/hidden-testing.md "Round 40 G51-G53"): `20261204-145740-two-games-cargo-story` (complete-100, failed on its second dispose
  only, a dev_cargo bug since fixed): living cargo given to the host was relayed carried, drawn on his back on her screen,
  deleted and relayed gone; a bomb given to him was drawn on his partner body as `model 22 ('BombBarrel')` and relayed
  carried. **Not proven:** the body bag on a partner (the give does not put it on Sam: run `20261204-145322-two-games-cargo-story`), the
  'disposed' line in her info log (the run stopped before the bomb's dispose), the strip of a real body bag / bomb copy
  after a load (no post-pickup or bomb seed: two-games-cargo-body-bag and two-games-cargo-bomb are written, not run), the
  nuke's timer, real disposal (tar, incinerator), Mama / the artist (whether they are case 16 pieces is not verified).

### Steam networking (round 49, M15 G131 + M2 G07 / G09 / G10 / G11 / G15)

* **Send rate and buffer (G07).** session.ini `steam_send_rate_min_kbs` (default 256), `steam_send_rate_max_kbs` (1024) and `steam_send_buffer_kb` (1024; 0 = Steam's default, at most 65536) are set at Global scope through ISteamNetworkingUtils004 SetConfigValue (slot 16; SendBufferSize 9, SendRateMin 10, SendRateMax 11; Int32) when the transport starts, before any session of ours sends: `[net] steam=config; send_rate_min=262144; send_rate_max=1048576; send_buffer=1048576; result=ok` (a refused value is marked `(refused)`; no Utils: `send=not_set; reason=no_utils`; a fault in the call: the transport's fault path). `[config] steam_send_rate_min_kbs=.. steam_send_rate_max_kbs=.. steam_send_buffer_kb=..` in every game. Rules: `stcoop::lab::SanitizeSendConfig` (max raised to min, buffer at least 64 KB).
* **Pending bytes and pacing (G07).** The transport reads the peer session's quick status (GetSessionConnectionInfo's third argument, SteamNetConnectionRealTimeStatus_t, 0x78 bytes; offsets in steam_net_abi.hpp, decoded with range checks; guard bytes after 0x78: a touched guard turns the quick read off for good with `steam=quick; off; reason=guard`) every 250 ms: ping, quality, Steam's send-rate estimate, pending unreliable / reliable bytes, KB/s in and out. `SteamTransport::pending_bytes()` = the ring's depth plus Steam's pending bytes. On Steam the link's reliable burst (the save transfer) is paced from it: `PacedReliablePackets(cap, pending)` (48 KB pending: at most 4 packets a tick; 128 KB: 1). LimitExceeded (25) from SendMessageToUser is counted as `send_limit`.
* **Restart after a fault or a resolve timeout (G10).** A failed acquisition (Steam not ready, not logged on, resolve timeout) or a fault inside steamclient no longer ends co-op for the run: the link's restart thread stops the transport, re-arms the Steam owner (`steam::RetryAfterFailure`; a fault also clears the process-wide fault latch) and starts it again after 5, 10, 20, 40 s, then every 60 s (`RestartDelayMs`). A fault restarts at most once a run (`kMaxFaultRestarts`); a second fault stays off (`[link] steam transport: no restart after a second fault inside steamclient ...`). Lines: `[link] steam transport <why>: restarting it in N s (restart #n)`, `[link] steam transport restarted (#n): waiting for Steam`, `[link] steam transport back after n restart(s): the link runs again`. link-status.json `state` is `retrying` meanwhile; the launcher says "Waiting for Steam". Unit-proven (`TestRestart`); a hidden run cannot fault steamclient on purpose.
* **The host's code is kept (G09).** The launcher keeps the host secret in launcher-settings.json `host_secret` (never logged; Collect logs redacts the JSON value): Host gives the same code every time, so a guest's saved code works again after the host's game crashed or restarted. **New code** on the Host tab (not while a game runs) drops it; the next Host makes a new one (launcher log `host_code=new|kept|renewed`).
* **The version in the code (G11).** New codes end in `#<version>` (the launcher's numeric version, `JoinCodeVersion("0.52.0+git-..") = "0.52.0"`): `DST1-.....-CC@<SteamID64>#0.52.0`. The version is outside the checksum; old codes (no `#`) still parse everywhere; an older launcher does not parse a new code (both need the same version anyway). The Join tab refuses a code of another version before the game starts ("Your partner hosts with Stranded Together X, you have Y ..."). A bad suffix: "The part after # is not a version number".
* **Rejection reasons (G11).** When the host's game refuses the guest (bad_code, build_mismatch, proto_mismatch, busy, pinned, role_mismatch, mode_mismatch), the guest's game says it once a run per reason in the game's own info log (`nativeui::Post(netstats::RejectText(..))`, e.g. "Can't join: different Stranded Together versions (update both)"; `[link] rejection told in the game's info log: '...' (build_mismatch)`), the guest's title label says the short form (`RejectTitle`, at most 46 characters), and the launcher's status says the same reason.
* **Diagnostics (G15).** Every 10 s while the link runs: `[link] stats 10s: connected over udp|steam, rtt N ms, jitter N ms, loss N.N %, retransmits N.N/s, tx N.N KB/s (frames .., world .., speech .., vehicle .., save .., assets .., combat ..), rx N.N KB/s` and on Steam `; steam route relay|direct, pending N B, send rate N B/s, ping N ms, quality N, send_fail N (limit N), ring_full N, paced ticks N, restarts N`. link-status.json gains `"net":{loss_permille, jitter_ms, retransmits_per_s, tx_kbs, rx_kbs, kbs:{per channel}, connecting_s, reject, restarts, paced}` and on Steam `"steam":{pending, send_rate, ping_ms, quality, send_fail, send_limit, send_config}`. The launcher's in-game page shows one quality line ("Loss 0.2 %, jitter 3 ms, up 12.0 KB/s, down 2.1 KB/s"); a guest still connecting after 60 s (`ConnectingTooLong`) gets "Still connecting to ..." with a checklist (host past the title, the newest code, the same version, Steam online / the LAN address).
* **One-PC proofs of the Steam path.** `tests/steam_transport_tests.cpp` (`st_steam_transport_tests`, 500 checks): ref-ddt's transport and accept-policy tests ported (identity, gates, route, callbacks, ring, accept policy, guest filter, slots, release, fault, resolve failure, shutdown, host accept, poll rate, the connection leg, end to end through a fake steamclient, dispatch), plus DST1 vectors and the version suffix, the send config, the quick status, LimitExceeded, pacing, the restart and the diagnostics rules. In the real game: the **Steam selftest** debug op (steam_selftest.cpp; docs/debug-actions.md) on the user's logged-in Steam client, one account: (P) an in-process `CreateSocketPair` (no network loopback) with two of our transports on the connection leg; (M) SendMessageToUser to our own SteamID: **steamclient delivers it within one process** (result 1, received at once); (E) so two of our transports on the **Messages leg** (the link's real leg) run end to end through our own SteamID on test channels 0x5355 / 0x5356: handshake, frames, reliable messages in order, every message released, the quick status read. Not possible on one PC: two processes on one account (one identity, Steam has no second endpoint to route to; the network-loopback socket pair would bind UDP and is not needed); relay vs direct routes, NAT, real loss, the send-rate clamp's effect on a real route, reconnect after a host relaunch over Steam: two PCs and two accounts.
* **Hidden proof**: `two-games-link-stats` (`20261206-185010-two-games-link-stats` PASS).
* **The two-PC test** (round 49, M15 G134 = M2 G06's checklist): [friend-test.md](friend-test.md), the step-by-step
  script for the first session on two PCs (install, Host / Join over Steam relay then direct, the timed save transfer,
  story follow, riding, a camp, a delivery, link pulls, both quit paths, a host crash and rejoin, Collect logs on both
  PCs) with pass criteria, the log lines to read and what one PC could not prove.
* **Under loss and jitter (round 49, M2 G08).** The -net profile (docs/hidden-testing.md: each direction +100 ms, jitter 0..60 ms, 3 % loss in bursts of 2; a round trip of 200..320 ms, UDP lab impairment in hidden runs) passes join + save transfer + ride, the story follow save, a 20 s and a 75 s link pull with their reconnects, camp ownership and the delivery hand-over with no change to any time rule. Measured: the 1.76 MB save received in 25.2-28.0 s (about 68 KB/s; 9 s on loopback), her follow of his order start 20.2 s (17.9 s unimpaired), the link back 0.2-0.4 s after a pull ends, camp owner changes 1 a minute at most (no flip-flop). The save transfer is bound by the reliable channel's window (32 messages of 1 KB in flight, about 32 KB per round trip; st_net_tests simulates it: 38 s at a 400-520 ms round trip, over the 30 s gate there). Camp changes are counted per camp (`[enemy] camp .. -> guest|host (...); change #n, k in the last minute`, ` (FLIP-FLOP)` above 2; `enemy_camp 0`'s `own changes N, most in a minute M`; erules::CampChangeWindow). Not covered: the Steam path's own lag and loss (Steam's FakePacketLag / FakePacketLoss config values are not used: on one PC our two transports meet through one SteamID, which is no real route).

### New Game together (GitHub issue #3)

Goal: when the host starts a New Game, the guest gets the same first-run prompts in her own game, and the opening's first
cutscene starts on both only when both have finished them. Code: `native/mod/newgame_together.*` (the hooks and the state),
`title_wait.cpp` (the dialog on her title), `coop_session.cpp` (the gate, the join), `coop_rules.hpp` namespace `ngt` (the pure
rules, `st_save_xfer_tests`), STX1 kind 10 NGT (section 4). Keys (session.ini, launcher defaults): `newgame_together=1`,
`newgame_together_wait_s=180` (30..600: the longest a finished birthday page is held for the partner),
`newgame_together_adopt=0`.

* **Who takes it.** Both games byte-check every site below at start-up (`[ngt] New Game together ON (host|guest): N byte checks
  ok; ...`); any mismatch, a failed hook or `newgame_together=0` turns it off with one line, and then the scene CAPS leave out
  `kCap2NewGameTogether` (0x40000000, `scene_rules.hpp`). The host invites only a partner whose CAPS carry that bit
  (`scene::PeerTakesNewGameTogether`); otherwise everything is as before: "the partner joins at your first save".
* **The invite.** (Since GitHub issue #5 the default `newgame_together_auto=1` gives her no dialog and no pages: "The guest's New
  Game pages" below. This bullet is the `newgame_together_auto=0` way, and the way with a v1.0.2 host.) The host's new world
  (`0x1426393E0`, H_newworld) sends NGT INVITE (`[coop] host: New Game together #N: the partner is invited ...`). The guest's title label reads "<host> started a New Game: select to join" (`rules::InviteLabel`;
  "New Game with <host>: select to join" for a long name) and the title menu's next update opens the game's own "start a new
  game?" dialog (`0x14327B4A0`, kind 1, as OnNewGame does; once per invite; NEW GAME opens it again). She walks the game's own
  steps (OK, difficulty, confirm, text size). Her start passes the gate once (H_flow: `the title's New Game start passes the
  gate`; H_newworld takes the invite's ticket: `her own new world starts in the sandbox`): her world is a normal New Game in her
  sandbox. Her saves are redirected to the co-op folder and refused as always (3.1), the game server is gated as always: the
  dialog's "overwriting your previous save data" never reaches a real save (hidden runs: `saves: UNCHANGED`, 0 game-server
  writes). Back on the plain title for 1.5 s after the dialog is a decline (STAGE declined): the host does not wait for her.
* **The prompts.** Each game reports its stage (STAGE: title, loading, prompts; a 2 s heartbeat). The in-world prompts are menu
  pages: the HDR or SDR settings, then the birthday (`[ngt] page: HDR on`, `page: Birthday on`). The pages' per-frame Update
  (vtable slot 14, the shared no-op `0x1418E9B10`) is pointed at our function in these three vtables only, so the pages' own
  updates prove them alive and the release runs there, on the menu thread.
* **The hold.** The birthday page's decided press (`0x1430EE600`, the game's own "page finished") is the moment the opening
  starts. The first game to get there while the partner is still before it (stage title / loading / prompts, a message within
  10 s, the link up, the page's update seen within 1 s: `rules::ngt::ShouldHold`) does not call the original: the game's own
  confirmation panel stays (`[ngt] host: the birthday page is done: held for the partner (stage prompts, ...; at most 180 s)`).
  Its cancel (`0x1430EEFE0`) is consumed while held (the panel stays). Pressing A again while held does nothing.
* **The release.** The held page's own update calls the original decided action (exactly the game's own) once
  `rules::ngt::ReleaseNow` says so: the partner held or released (together), passed without a hold, declined or left (stage 0
  or 6), ABORT, the link down 20 s, no message for 20 s, or `newgame_together_wait_s`. The partner deciding second goes on at
  once (`not held (the partner is held); it goes on together`) and sends STAGE released; the held game releases on that
  message (`[ngt] host: released (together) after 37.3 s`). Hidden run 20261207-104002: both games' first cutscene began 2.1 s
  after their own release, and the two releases were the same moment (the second one's STAGE). A held page whose update stops
  for 3 s ends the hold without calling the game (the page went away by itself).
* **Two worlds until the first save.** While she plays her own opening the two games are not one world: no partner body,
  tag or collision on either game (`[sync] New Game together: the partner plays her own opening (not one world yet): no
  partner body`), her `story_guest_lock` lets her own Order 1 start (the opening's script: `[story] guest lock: the game's start
  of order id 10 runs: her own New Game opening ...`), her WorldReady stays false (no world features, the host's cutscenes are
  only a banner).
* **The first save.** The host's first save (the game's own Order 1 quick save after the opening; found by the 1 Hz read-only
  slot poll as before) sends NGT FIRST_SAVE right before its OFFER (reason 2). The guest writes it (manualsave5) and loads it
  at the story-follow gate: never into a cutscene, a movie or a menu (`story follow waits (Movie)` / `(Cutscene)` in the
  hidden run), then the in-world load, RESULT ok, `[ngt] guest: the host's save #N is loaded: the New Game together #M is
  done`, and the teleport to the host. The host logs `[ngt] host: the partner is in your world` and the body shows again.
  With `newgame_together_adopt=1` the save is adopted without a load when the worlds are provably the same (both pages went on
  together, her world not reloaded since, the host's story done crc equal to hers, she is playable: `rules::ngt::Adopt`);
  otherwise it is loaded. Off by default: the load is the safe way.
* **Leaving.** The host back at the title sends ABORT; the guest back at her title (she follows the host there as always)
  ends her co-start (STAGE declined).
* **Her suit colour pick (GitHub issue #6).** At the co-start (H_newworld, right after `her own new world starts in the
  sandbox`) the guest's remembered suit colour pick is forgotten (`[suit] guest: New Game together: her remembered pick 16
  forgotten (Fragile follows Sam's suit; the file emptied)` or `... no remembered pick`): a pick she made on another save is
  not for the new playthrough. Any later world in which her Sam wears the starting suit does the same (a Continue, a late
  join, a host who started alone; docs/real-partner-body.md sections 9.5 and 27.2). Fragile then wears the start row (light
  grey) while her Sam wears the starting suit and follows his colour (or a new pick) in the porter suit. Only a guest
  who plays Fragile keeps a pick (the launcher's default guest); scenario `two-games-newgame-together-auto` checks the line.
* **Debug action** `coop_session 10 0` (status) and `10 1` (hidden runs: the HDR / SDR page finishes at its next update; the
  settings page's accept is a pad hold, which a hidden run passes for HDR (`pad A 3000`) but not for the SDR page that follows
  it).

| Address | What | Bytes checked |
|---|---|---|
| 0x1430EE600 | the birthday page's decided press (OnPressAcceptDecidedBirthdayMenu body; held = not called) | `48 83 EC 28 E8 97 3F F2 FF 48 8B C8 48 83 C4 28 E9 CB EF F1 FF` |
| 0x1430EEFE0 | the birthday page's input cancel (consumed while held) | `40 53 48 83 EC 20 48 8B D9 33 D2 48 8B 89 C8 00 00 00 E8 59 78 A6 FE` |
| 0x1430EDDC0 | the birthday page's OnPageOn (+0x11 names the menu system `0x1457965F8`, checked) | `48 89 5C 24 10 57 48 83 EC 20 48 8B 59 50 48 8B F9 48 8B 0D` |
| 0x141B1EB60 | the menu's page finished (`coop_session 10 1`) | `48 89 5C 24 08 57 48 83 EC 30 48 8B F9 48 8D 0D 4C F8 D6 02 E8 77 27 ED` |
| 0x1418E9B10 | the pages' shared Update no-op (vt[14] of the three vtables, replaced) | `C2 00 00 CC` |
| 0x1430D7C70 / 0x1430D8840 / 0x1431070D0 | the Birthday / HDR / SDR page constructors: `lea rax` at +0x0E names the vtable 0x143E67890 / 0x143E67F28 / 0x143E6ABD0 (checked; vt[14] the no-op, vt[15] 0x1430EC4A0 / 0x1430EC800 / 0x143110180) | `40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 8D 05` |
| 0x14327B4A0 | open the title dialog (title_wait; kind 1 = "start a new game?") | `48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 0F B6 F2 48 8B D9` |
| 0x14327B0D0 | the dialog's OK branch (title_wait: the panel offsets +0xA8 / +0xB0 its plain-title check reads) | `40 53 48 83 EC 20 48 8B D9 33 D2 48 8B 89 A8 00 00 00 E8 69 B7 8D FE 48 8B 8B B0 00 00 00 B2 01` |

Hidden: `two-games-newgame-together` (the gate scenario; `ini host_save=1`) and `two-games-newgame-together-launcher` (the same
on the launcher's own Local test ini, `launcherini local-test`), both PASS (runs 20261207-104002 and 20261207-104339). The
first save in a hidden run is stood in for by an existing slot (`coop_session 9 4 18`: the opening outlasts a run); it proves
FIRST_SAVE, the OFFER, the guest's write and the gate holding the load during her opening. **Not verified:** the guest's load
after the opening ends (the gate's own path, as for a story follow), the decline, the timeout and the link-loss releases (unit
tests only), the adoption (`newgame_together_adopt=1`).

### The guest's New Game pages (GitHub issue #5)

Goal: the guest picks no difficulty of her own. When the host starts a New Game she gets none of the title's New Game pages
(the "start a new game?" dialog, the difficulty list, its confirm, the text-size list); her NEW GAME label shows where the host
is in his, and her new world starts with his difficulty when his starts. Her own text size is kept. The in-world prompts stay on
both games (HDR / SDR and the birthday, the hold above). Key (session.ini, the guest's): `newgame_together_auto=1` (default: the
launcher writes no `newgame_together` key, so its Local test and online files get this); `0` is the v1.0.2 way above (her own
dialog and pages). Code: `title_wait.cpp` (the host's watch, her start), `newgame_together.cpp` (HOST_TITLE, the INVITE's
difficulty, the claim), `coop_rules.hpp` namespace `ngt` (`TitleStep`, `HostStepLabel`, `AutoStart`, `TitleLabel`'s order; unit
tests in `st_save_xfer_tests`), `settings_match.cpp` (`ProfileDifficulty`, read only).

* **The pages are panels of one title menu.** Difficulty, its confirm and text size are not pages of their own: they are panels
  of DSUITitleMenuFunction (vtable `0x143E94BE8`): the menu `+0xA8`, the difficulty list's panel `+0xB0`, text size `+0xB8`, the
  dialog `+0xC0`, the root `+0xA0`, the lists `+0xE8` / `+0xF0`. NEW GAME (OnNewGame `0x1432799F0`) opens dialog kind 1 (3 with
  a save) through `0x14327B4A0`, which writes the kind to the title state `+0x83`. The dialog's OK `0x14327A370`: kind 1 / 3 ->
  `0x14327B0D0` (the difficulty list, opened on the profile's difficulty, byte 6); kind 2 (the difficulty's confirm) -> the
  text-size panel. The difficulty accept `0x143279DA0` opens confirm kind 2 and keeps the list index (= the difficulty 0..4) at
  `+0x131`. The text-size accept `0x143279DD0` is the New Game start: a cue `0x143284870(this, [this+0x110])`, the root's fade
  `0x141B56940([this+0xA0], [[this+0x50]+0xD0], 1)`, start type `+0x130 = 1`, the UI input lock `0x14300E240(UI, 0x63ED7512)`,
  profile byte 6 = `+0x131` (`0x142DCF930`), the text size (profile byte `0x23`, set and applied), then a tail jump to the
  settings save `0x142DCDAB0`. The fade's end runs OnStartGameFlowImpl `0x14327B1A0` (H_flow): the lock released, the root
  hidden, and with `+0x130 == 1` `_l000_area00` / `ds_world` (H_newworld). OnContinueGame `0x1432778F0` runs the same start from
  the plain title (`+0x130 = 0`): starting without the pages is the game's own pattern.
* **The host's progress.** At coop::Install the host's mod puts in `title_wait::InstallHostWatch` (its own byte checks below;
  `[title] host: New Game watch on (...)`). The title menu's Update post-hook (shared with the guest's title and the hidden
  runs' quickstart: one hook, whoever comes first; the quickstart's boot-logo skip is still armed when the host's watch went in
  first) reads, read only, the four panels' visible bytes, the dialog kind, `+0x130` and `+0x131`, and `rules::ngt::TitleStep`
  makes the step: start type 1 starting; the text-size panel text size; the difficulty panel with dialog kind 2 confirm; the
  difficulty panel difficulty; the dialog with kind 1 / 3 dialog; anything else (other dialogs: kinds 4, 5, 7, 9, 10, 11)
  none. Each change is logged (`[title] host: New Game step difficulty (difficulty not chosen)`). His game thread sends NGT
  HOST_TITLE (op 5, stage 1, `reason` the step, flags bit 1 with the difficulty from the confirm on, ng_id the number his
  INVITE will carry) on every change while no world is loaded, the link is up and the partner takes New Game together;
  repeated every 5 s while on a page (no more than 3 messages to a partner that sent no NGT on this link: a v1.0.2 partner
  drops op 5 with a shared 5-line decode-failure log budget); one step-0 message when he goes back to the plain title; none
  after his INVITE. `[ngt] host: HOST_TITLE difficulty (difficulty not chosen) to the partner's title`.
* **Her label.** `[ngt] guest: the host's New Game page: confirm (difficulty Hard)`; a step older than 10 s counts as none. Her
  NEW GAME label (`rules::TitleLabel`, after the link, the transfer and the host's state; after "first save" pending; only
  while his phase is title): "<host> is starting a New Game", "<host> is choosing the difficulty", "<host> chose Hard:
  confirming", "<host> chose Hard; text size..." (`rules::HostStepLabel`, at most 46 characters for any 16-character name and
  difficulty). Back on his plain title: "Waiting for <host> to start the game" again.
* **His INVITE carries his difficulty.** At H_newworld his text-size accept has already committed profile byte 6, so
  `setmatch::ProfileDifficulty()` reads it (read only; it needs only settings_match's byte checks, not `settings_match=1`); the
  difficulty his pages showed last is the fallback. INVITE flags bit 1, story_crc = the difficulty (`[ngt] host: INVITE #1
  carries your difficulty Hard (your profile)`). Neither known: no flag, and she gets the v1.0.2 dialog.
* **Her start.** With the flag, `newgame_together_auto=1` and her start's byte checks ok (`[title] New Game together: the start
  with the host's difficulty is armed (8 byte checks ok, every call target checked)`), her label reads "Starting the New Game
  with <host>" and the title menu's next update on the plain title (our label in it, once per invite) runs the text-size
  accept's own start without its two text-size lines and with his difficulty in place of her list: the cue, the fade, `+0x130 =
  1`, the input lock, profile byte 6 = his, the settings save (her sandboxed `profile\game_settings.cfg`, as her own v1.0.2
  accept wrote it). Every call target is read from the checked bytes of `0x143279DD0` (RipTarget), every pointer it passes is
  read structurally first. `[title] New Game together #1: started with the host's difficulty Hard (was Very Easy; text size
  kept 1): the text-size accept's own start, no pages`. Her game sends STAGE title (`[ngt] guest: auto-started for #1`); the
  fade's end passes the gate and takes the ticket exactly as her own accept did (`the title's New Game start passes the gate`,
  `her own new world starts in the sandbox`). Her settings_match then reads `our difficulty changed ... -> Hard` and the compare
  says the same on both.
* **Edge rules.** The decline rule (back on the plain title 1.5 s) never arms after her start (no dialog was opened). After her
  start the invite stays hers for 10 s whatever an ABORT or the lapse rule did meanwhile (`GuestInvite`, the ticket), so her
  fade's H_flow is never blocked with the start's input lock held; a later ABORT ends the co-start through the back-at-the-title
  rule. Not on the plain title when the INVITE came (another menu in front): "Starting ..." holds 5 s, then "<host> started a
  New Game: select to join"; her start runs once her title shows the plain title again (as the v1.0.2 dialog opened
  then), or at a NEW GAME press (no dialog). A fault before the fade was queued: the v1.0.2 dialog instead; after it: logged loudly (the fade runs). Her NEW GAME / CONTINUE while he walks his pages: ignored as
  always (EXIT GAME stays her way out). The link down before the INVITE: the step goes stale after 10 s, "Reconnecting...", and
  his INVITE is refused unlinked: she joins at his first save. A v1.0.2 partner in either role: the v1.0.2 page walk (a v1.0.2
  host's INVITE has no flag; a v1.0.2 guest drops HOST_TITLE and ignores the flag). The host side only reads; her only write is
  profile byte 6 and her sandboxed settings save; no save slot, never the host's save or her real one, never the game server.
* **Proof (hidden runs, 2026-12-07).** `20261207-161116-two-games-newgame-together-auto` PASS (96 steps, the launcher's Local
  test inis): the boot logos skipped on the guest, her label through `Taylor is starting a New Game`, `... is choosing the
  difficulty`, back to `Waiting for Taylor to start the game` after his B and in again (his `A, LEFT, A` after the B did
  land on NEW GAME), `Taylor chose Hard: confirming`, `Taylor chose Hard; text size...`, `Starting the New Game with
  Taylor`; then `started with the host's difficulty Hard (was Very Easy; text size kept 0): the text-size accept's own
  start, no pages`, no dialog line and no decline, her difficulty `Very Easy -> Hard`, the compare `the same`, both
  openings (stills `02-guest-label-difficulty`, `03-guest-label-textsize`: the label on NEW GAME, nothing else on her
  title). `20261207-161632-two-games-newgame-together` PASS (97 steps, `@guest ini newgame_together_auto=0`): the v1.0.2
  dialog opens on her title (`02-guest-newgame-dialog`) and she walks the pages. Both: saves unchanged, 0 game server
  writes. (The first try of the latter, `20261207-161410`, failed only at the issue #6 pick line, which a hologram guest
  never writes: that check moved to the auto scenario.)

| Address | What | Bytes checked |
|---|---|---|
| 0x14327B4A0 | open the title dialog: the kind to state `+0x83`, `+0x82 = 1` (the host's watch; its call names `0x1430125A0`) | `48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 0F B6 F2 48 8B D9 E8 DB 70 D9 FF B2 01 4C 8B 80 D0 02 00 00 41 88 B0 83 00 00 00 41 C6 80 82 00 00 00 01 48 8B 8B C0 00 00 00` |
| 0x14327A370 | the dialog's OK: the kinds and the panels `+0xB0` / `+0xB8` (the host's watch) | `48 89 5C 24 08 57 48 83 EC 20 48 8B F9 E8 1E 82 D9 FF 48 8B 98 D0 02 00 00 0F B6 93 83 00 00 00 8D 42 FF A8 FD 0F 84 8F 01 00 00 80 FA 02 75 6B 48 8B 8F B0 00 00 00 33 D2 E8 A2 C4 8D FE 48 8B 8F B8 00 00 00 B2 01` |
| 0x143279DA0 | the difficulty accept: confirm kind 2, `+0x131` = the list index (the host's watch) | `40 53 48 83 EC 20 B2 02 48 8B D9 E8 F0 16 00 00 48 8B 8B E8 00 00 00 E8 34 CF 8C FE 88 83 31 01 00 00 48 83 C4 20 5B C3` |
| 0x143279DD0 | the text-size accept, the New Game start (the host's watch: the first 0x5C bytes; her start: all 0x9C bytes, its calls at +0x14 / +0x2E / +0x3A / +0x47 / +0x4C / +0x61 and the tail jump at +0x97 must reach the rows below) | `48 89 5C 24 10 57 48 83 EC 20 48 8B 91 10 01 00 00 48 8B F9 E8 87 AA 00 00 ...` (title_wait.cpp `kAutoSites`) |
| 0x143284870 | the start cue (its RIP operand names the menu system `0x1457965F8`) | `48 8B 05 81 1D 51 02 48 8B 88 E0 00 00 00 48 89 51 40 C6 41 48 01 C3` |
| 0x141B56940 | the root's fade (its end runs OnStartGameFlowImpl) | `48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 30 48 8B` |
| 0x1430125A0 / 0x14300E240 | the UI globals getter / the UI input lock (`0x63ED7512`, released by OnStartGameFlowImpl) | `48 89 5C 24 08 57 48 83 EC 20 8B DA 48 8B F9 E8` (the lock) |
| 0x142DD4170 / 0x142DCF930 | the profile getter (names `0x147BE6A48`) / the profile byte set (byte 6 = the difficulty) | `48 8B 05 ?? ?? ?? ?? 48 05 60 02 00 00 C3` / `48 8B 81 A0 00 00 00 0F B6 D2 44 38 04 10 74 12 44 88 04 10 48 8B 05 FD 70 E1 04 C6 80 9D 06 00 00 01 C3` |
| 0x142DCDAB0 | the settings save (names `0x147BE6A48`) | `48 83 EC 28 48 8B 0D 8D 8F E1 04 E8 60 A2 7B 00 48 8B 0D 81 8F E1 04` |

Hidden: `two-games-newgame-together-auto` (the default, on the launcher's own Local test ini; the host Hard, the guest Very Easy
before) and `two-games-newgame-together` with `@guest ini newgame_together_auto=0` (the v1.0.2 page walk). **Not verified yet:**
neither has run on this build (the addresses and bytes were checked statically against ds.exe; the pure rules by unit tests).
Not covered by a run either: the link loss before the INVITE, a v1.0.2 partner in either role (unit tests of the protocol only),
the 5 s "select to join" fallback, and an ABORT during her fade.

### Fun modes (the host's `fun_*` keys)

Five optional modes, all off by default, chosen by the host alone. The table is `native/mod/fun_table.cpp` (the mod and the
launcher share it): `fun_tether` (bit 0), `fun_bonk` (2; bit 1 is not used), `fun_speed` (3), `fun_pain` (4), `fun_moon` (5), and each
mode's options `fun_<id>_<option>` (whole numbers, brought into the table's range). Without a key on the host there is no message,
no hook and no log line.

* The rule: the host's keys, less the modes this session cannot play (a visit: all of them; more players than the mode's row
  allows), go to every guest as FUN (SCN1 type 23, 32 bytes, reliable, kept for a late guest). Its epoch moves with every change.
  A guest's own `fun_*` keys are ignored (`[fun] start (guest): this game's own fun_ keys are ignored: the host decides`), and she
  gets the game's own info-log line "Fun modes on: ..." per change. The rule rides on the scene sync: with `cutscene_sync=0` on
  the host no mode ever acts.
* The state: while a mode is on, each game sends STF1 (48 bytes and up to four 16-byte events, unreliable): 2 Hz, 10 Hz while an
  event is under way, 30 Hz with the rope. An event is repeated in every frame for 2 s and taken once (its id and the link
  session's generation). Frames of another epoch keep the player's state but not his events.
* The gate (`fun_rules.hpp GateBlock`): a mode rests without the partner under the same rule for 3 s, during a load, a cutscene, a
  private room, a menu or photo mode, while down or fainted, in a boss fight and in a visit; the rope, the bonk and the moon boots also on
  a vehicle. The weapon wheel and a radio call do not count as a menu. Line: `[fun] gate: moon acts, tether rests (...)`.
* Lines: `[fun] start (host): modes ...`, `[fun] rule #n: ... (the host's setting; epoch 0x.., from the host | this game is the
  host)`, `[fun] rule sent to the guest`. Debug action `fun` (docs/debug-actions.md "Fun"). Code: `fun_rules.hpp` (pure),
  `fun.cpp` (the rule, the frames, the gate), `fun_modes.cpp`, `tether.cpp`, `rope_view.cpp`.
* The rope's rules are `tether_rules.hpp` (pure): the strength presets, the pull, the wall, the hang and the let-down, and each
  side's state (`LinkSide`). `st_tether_rules_tests -v` plays two to eight players over a bad network, on slopes and at a cliff, and
  prints the speeds and gaps; `-s <n>` gives the network another run of luck. Its players are a model: how the game's own legs
  behave on the rope is measured in the game, not there.

#### The rope and the mover

Measured with `fun-probe-solo`, `fun-pace-solo` and `two-games-fun-strike` (the numbers of each run: docs/debug-actions.md "Tether" says how to read the lines).

* `tether.cpp` hooks one function, `0x142689A10`, the step in which the game holds a walking or falling player's speed (mover+0x410)
  against ledges and walls. It runs once a frame on one of the game's job threads, never the game tick's and not always the same
  one, never twice at once; dt is 1/120 s and up. The tick hands it a snapshot and reads samples back; nothing in it locks or logs.
* His movement mode (vtable +0x158): 1 on foot (slopes, ledges, wading a river, held by the rope), 2 a jump's way down and the free fall after a
  jump, 3 a jump's start and the fall after a step off an edge. mover+0x110 is 1 on the ground; on rough ground it drops to 0 for a few
  updates, so it is debounced (150 ms).
* The walk is an animation. Held by the rope or by a wall his legs go on, and mover+0x410 keeps 1.7 to 3 m/s, so his speed does not
  say what the player wants. The stick does: DSPlayerController+0x2F00 (x right, y forward of the camera).
* A push goes through the game's own move: 1 m/s for 2 s is 2 m, into a wall 0 m, and over an edge the game's ledge guard stops it.
* The two trigger bits of param+0x5BC are L2 0x100 and R2 0x80: braced is both.
* Falls run at 39.2 m/s2, four times the earth's. In mode 2 the fall keeps its own speed and hands it to the mover new each
  update, so MOON BOOTS keeps a second, slower fall speed (`tether_rules.hpp MoonFall`) and gives the mover that one. The way up of a
  jump is an animation and stays as it is. The game takes health for how deep he fell, not for how fast he lands (from a 12.5 m edge
  about 240 of 1000 with or without the boots), so the health window of the rope is open in a fall of more than 2 m under the moon's
  gravity too, for at most 8 s: a fall without an end still ends (`fun-moon-solo`: 1000 with the boots, 762 without).
* Hanging holds: the fall is braked by the rope before the game's step, so the game never sees him land; held for 24 s his health
  does not change. A let-down does end in a landing the game counts as a fall from the edge, so `ride_together`'s fall guard drops the
  decreases of his health while he hangs and 2.5 s after (`[ride] fall guard: our Sam's health kept at ...`).
* The game walks whoever "falls" on the rope about at 1.8 m/s, in a circle of 3 m and in under the road. While the rope is tight his
  way along the ground is the mod's (`HangSwing`): he comes to rest below the edge.
* The bend of the rope at the edge is looked for once and again only when the one on top has walked half a metre. Looking all the
  time let it follow the swing, and he wandered along the edge.
* The game's time scale list (`fun_modes.cpp Pace`): an entry has a scale for the world, the player and the camera and runs out by
  itself (ours after 5 s, renewed every 4). The list is sorted from the highest priority number down and only its first entry counts.
  For the player alone (the debug action), 140 % and 60 % gave 1.40 and 0.61 times the way on the same 7 s of stick.
* Reactions (`0x1428DB9D0`, action 0x14), asked for on the walk: 0x1D and 0x1E are the game's trip, with its "Grip for Balance" for
  L2 and R2, and a fall that costs about 30 of 1000 health; 0xB stops him on his haunches for 5.5 s with the stick held and costs
  nothing; 0x16, 0x17, 0x18, 0x1C and 0x32 show nothing. The lean of param+0x41D8 is not visible at 10 or 30 (0.09 of the limit), so
  the rope does not lean anybody.
* The rope between two players (`two-games-tether` and its twins at 20 and 150 ms, `two-games-tether-hang`): tied half a second after
  both may (`[tether] link slack: tied`), 6 m, taut from there on, the wall at 7.5 m. A runner tows a standing friend of the same
  weight at 1.4 to 1.65 m/s; both triggers hold him where he is. A yank, the rope snapping tight at 6 m/s or more with half of it the
  other one's doing, trips him: two who run apart make 7 to 9, a run 4 to 4.7 and a jump off an edge up to 5.9, and those trip nobody.
* Over an edge: `link hang`, he hangs below the edge; the one on top is dragged toward it unless he braces, and hauls him up by
  walking away, about 1 m/s. At the edge he is put beside him (`put beside the partner`). Both triggers held for a second let him
  down (`link lower`, 1.5 m/s); so does whatever ends the hold (the other one's menu, a lost link, the other one falling as well): from the last good
  place, never dropped. In a menu of his own he hangs on, and its time does not count (`the rope waits for it`; photo mode opens in the air, the map does not: `two-games-tether-menu`). If the other one is far away when it closes (a load, a fast travel), he is let down
  from where that one stood before (`too far at once`: run `20261223-021231-two-games-tether-menu`, 166 m). A save waits for him (`save_guard`, `FollowSaveBlock`); the game itself refuses one in the air (reason 0x400).
* The rope rests on both sides, `link suspended: our gate | his gate`, whenever one of the two is in a state above or the game moves
  him itself (below); without news for half a second `no news from him`; farther than 60 m `parted`, tied again within 16 m. A long one comes in 1 m/s.
* **What the game itself moves a player by** (`Taken`, `[tether] the game moves our Sam: a scene | a load or a room | a ride | a climbing rope |
  a ladder | a zipline | not on foot`, then `no longer`): there his rope neither pulls nor holds, never lets him down and never puts him
  beside anybody, and it ties itself again half a second after. A friend who hangs on him by then is let down to the ground, not
  dropped. What says it: the state frame's bits, and three actions of the controller's list (+0x5370; an action's +0x8: it runs,
  +0xA: its number; `tether 12` lists the ones that run).

  | he | mover's mode | ground | action |
  | --- | --- | --- | --- |
  | has a climbing rope in his hands, standing or climbing | 1 | mostly none | 0x13 |
  | is on a ladder | 6 | none | 0x1A |
  | is on a zipline, getting on to getting off | 6, with a parent | none | 0x0C |
  | scrambles over rocks | 1 | none for seconds | 0x24 |
  | drifts down a river, about 2.5 m/s | 1 (never 5) | none | 0x14 |
  | is knocked down / dead / in a scene | 1 | yes | 0x11 / 0x09 / 0x02 |
  | falls | 2 or 3 | none | |

* A climbing rope is the one that went wrong before: its climb runs in the walk's own mode without ground, so after a metre down the
  rope took him for a faller, hung him, let him down and in the end put him beside the partner. Now the action says it, and besides only the
  modes 2 and 3 are a fall (`LinkIn::falling`): whatever else lifts him off the ground, a state nobody has met yet too, keeps the
  rope as it is or lets it rest. Scrambling and drifting leave it tied: the one on the bank does hold a friend the river has.
* The bend at an edge is looked for only while one of the two falls or hangs. For a drifter it was looked for too, and his rope went by
  way of the bank he had left: 77 m where the two were 13 m apart, and parted.
* What is no yank: his teleport, spread over some updates by the interpolation (`Leap`: his way within 50 ms; more than 3 m is one), the way that grows
  all at once when the bend is found, and a friend who falls over an edge (`he fell, he did not run`). Each of the three tripped somebody in a
  run, and one of them walked off the road's edge. A yank counts a tenth of a second late, and not at all if the rope rests by then.
* A story scene that begins while he hangs: the rope rests at once. The game lets his body fall behind the scene, 21 m in under 2 s in
  one run, without harm (health 1000), and he stands at the foot of the cliff when it is over. Should a scene leave him in the air where he hung,
  the rope takes him again and lets him down (unit test only: no scene did).
* A terminal and the private room: the rope rests on both sides. After the terminal it is tied again (her own game holds the guest still while
  his is open); while she is in the room he walks about freely.
* Whoever is down hangs on if he hung, and is not put beside anybody (`kStfDown`): his rescue is the game's or the co-op's own. A death
  rests the rope; it is tied again when the guest is back from the Seam, about 30 s later.
* Whoever has no ground under him is not tied anew before he stands again (put into a river by a teleport he drifts without a rope).
* Runs, all 75 ms late: `two-games-tether-states`, `-down`, `-scenes`, `-room` (docs/hidden-testing.md "v1.5.0: the rope and what the game
  moves a player by"). Not run: a death while hanging (the test's kill is refused while the health window is open), the way out of the private
  room, a guest tied to somebody who rides along on his vehicle, the host hanging when a scene begins with these fixes in one scenario
  (by hand: `20261223-032234`), three players in any of these states.
* The game's strike 343 (`friendly_fire 1 343`, the vehicle's tackle) knocks a standing Sam down over about 4 m, with the partner's
  body as its owner or with none, and costs 170 health at once and about 50 more from the fall. 351, the blast wave, only makes him
  stagger and costs nothing.
* BIG HEADS has no lever. The scale of the head joint (31) in the pose, which is enough to hide a foot, does nothing to a head: at
  300 % neither our Sam's nor the partner's body's grows, most likely since the facial rig poses the face and the hair on its own
  (update 0x1422D0C70; not followed further). On our own Sam it also tears the mesh of his
  suit, and that stays after the scale is gone. Never write it.

#### BONK, the pace and shared pain

The code is `fun_modes.cpp`, its rules `fun_rules.hpp`. Gate: `two-games-fun-modes`.

* BONK: friendly fire's query lane (it is in with `ff_melee=1`, the default, or with this mode) sees our own punch or tackle touch a
  partner's body, `[fun] bonk: our punch landed on pN: told`. No friendly fire hit (FHIT) goes out for it. His game strikes its own Sam
  with attack 343, from 0.4 m on the puncher's side. It refuses, with the reason (`[fun] bonk from pN: nothing happens: ...`), when they
  are more than 4 m apart, while he rides along or hangs on the rope, and within 8 s of the last one: getting up takes 5 s.
* No health is lost: `ride_together`'s fall guard is open for 2.5 s, and without its hook nobody is knocked down. In the gate the game
  tried to set 830 and 949 of 1000, both were dropped, and he slid 3.6 m. Cargo and Lou's stress are the game's own business.
* The hook goes in at the start on a host with `fun_bonk` and a guest with `fun_expected`, else at the title screen. A guest who gets the rule
  in a loaded world without it is not knocked down until his next start. The launcher writes `fun_expected` for every guest: the host's
  modes on the host's own PC, all of them for Join (docs/launcher.md "Fun modes"). No run had an online guest's file with all of them yet.
* OVERCAFFEINATED / MOLASSES: one entry for the world, the player and the camera alike, priority 0x10. The game's own slow motion has 0x80
  and wins, and ours counts again after it; a cutscene takes ours out. The entry comes and goes with the gate, so a menu of
  one player's own has the normal pace in his game only. `[fun] speed: the game's clock runs at N %` is the game's clock read back
  1.5 s after a change (GameModule +0x184). In the gate a steady walk was 5.3, 2.1 and 4.2 m/s at 140, 60 and 100 %.
* SHARED PAIN: each game adds up what its own Sam loses and tells the sum of each 250 ms as a part of the bar; the others take their share
  through the game's own health setter, never below 10 % of the bar. What a share took off is not told on, so nothing goes back and
  forth. `[fun] pain #n: our Sam lost X % ...: told`, `[fun] pain from pN: X % of the bar, our share S %: health a -> b`.

#### The drawn rope (`rope_view.cpp`, `rope_rules.hpp`)

A picture only, each game's own: nothing collides with it, nothing of it is sent, and what the players feel comes from `tether.cpp`.

* **The model** is the game's own ship rope `ds/entities/cinematics/demo_ship_rope_def` (143 joints: Root, Hips and 141 bones, each a
  stiff piece of rope 25 cm long and 2.8 cm thick), spawned by path while a rope is wanted, without collision, one for each pair of
  neighbours in the line of players. Its pose is replaced in its own model update (`real_body.cpp`, the detour's rope part): 14 bones
  for two turns round the first waist, 2 for the loose tail of the knot, the span, the same again on the other waist, the rest scaled to nothing.
  Who has a rope on both sides wears the two 6 cm apart, one over the other.
* **The pose is the local joints.** The game makes the finished matrices again from them for the picture, so matrices written over the
  finished ones are never seen (run `20261222-161920-rope-tmp`), and a bone's scale is one number for all three axes. The bones are
  therefore laid from point to point, equally far apart, and scaled to reach the next one: no gaps, one thickness (3.6 cm).
* **The colour.** The model is a dark steel grey cable, on a road by night or day black on black. It is painted with the game's own
  per-drawable texture-set override, the one the suit colours use (`suit_colour.cpp PaintModel`): the Color and Reflectance channels of
  its texture set become one plain orange (D8701C, `rope 5 <colour>` tries another), its normal map, occlusion and roughness stay, so
  the strands are still there. The set is called `inSampler_TextureSet` in this shader, not `inSampler_Main_TextureSet` as on the
  suits: with the wrong name the game answers with a binding that shows nothing. `[rope] p0-p1: colour D8701C on: 2 binding(s) over 1
  mesh(es)`; when it cannot be done the line says `NOT on (its own grey)` and why, and the rope is drawn all the same.
* **The pull says what it is** (`tether::Rope`, every frame): how long, tied, at rest or parted, how taut, and where it lies over an
  edge. For the rope between two others their state frames say it (STF1: the length, the state, how taut, `wrap`). The pull measures from
  hip to hip, the picture from knot to knot, so the drawn length is the pull's less that difference: straight just when the pull
  begins. It changes by 3 m/s at most. At rest (a menu, a ladder) the rope is given out as somebody walks away: it holds nobody then,
  and does not look as if it did. Parted it is gone, `not drawn: the two were parted`, and there again when the pull ties it. Only
  where the pull does not work at all (a failed byte check) the old rule counts: gone at 10 m over its length.
* **Over an edge** the rope runs from waist to edge to waist. The place comes from the pull (it bends 40 cm outside the edge, the
  picture lies on the edge itself), else from the frames, else from a look of its own five times a second (`FindEdge`: one of the two
  stands below the other). The rope lies on it only while the straight line between the two would pass under it, begins there with the
  point of the curve that is nearest, and a tight one leaves it along that straight line, so it neither jumps nor comes and goes
  (`rope_rules.hpp StepEdge`, `Under`; the slack lies with the upper one).
* **The curve**: 40 points, moved by a small rope simulation in the tick (gravity, length, stiffness, the two bodies), lying on the
  static ground (8 rays a tick). The tick hands it over; the model's update moves its ends on to where the bodies will be when the
  frame is drawn. The prop is moved by a hair every frame: the game draws a new pose only for a prop that moved.
* **When it is there**: the rule is on, both players are in the world and seen. Not on a vehicle, in a load, in a cutscene, in a
  private room, parted, or at rest more than 60 m apart: `[rope] p0-p1: not drawn: <why>`, then
  `drawn, 6.0 m long, 3.0 m between them`. Hidden for 15 s it is removed, and loaded again when it is needed.
* **Without the model** (three failed loads, a refused prop, collision that comes back, a pose step that faulted) it is a plain line in
  the overlay for the rest of the game run: `[rope] the rope's model is not used any more in this game run: <why>; a plain line instead`.
* Evidence every 10 s: `[rope] 10s: p0-p1: end gap max .. m (...), .. us per tick (max ..), pose .. us x n; ..`. Unit tests
  `st_rope_rules_tests`; debug action `rope`; hidden runs `rope-view-solo`, `two-games-rope-view`, `rope-look-solo` (the colour on road,
  grass and snow) and `two-games-rope-look` (pictures for a post).
* **What the runs showed** (by day, pictures on every screen; 75 ms in the two pull runs). `20261222-234248-two-games-tether`: straight
  and tight in both tows and in the yank, loose on the road when they are together again, no rope while he drives.
  `20261222-223020-two-games-tether-hang`: waist, edge, waist on both screens while she hangs, is hauled up and stands below. The knots
  sat on average under 5 cm from the waists, 0.2 to 0.4 m off for single frames of a fall.
* **As it moves** (`two-games-tether-burst`, a picture every 0.3 to 0.5 s on both screens, looked at in order; not a film): in a tow and
  in a yank it is one line from waist to waist in every picture, also on somebody who falls down; over the edge it lies on the road's
  rim and she comes up along it. Two things were seen. While she falls, a piece of it is inside the road's rim in one picture, and a wave
  runs along the upper part for up to a second: left as it is. And when she was put beside him, his screen had the rope run out to the
  edge and back for 0.7 s (run `20261223-042556`), because the drawn edge was glided back from at 6 m/s: a rope more than twice as long as the
  straight way now lets go of it at once (`StepEdge`) and lies in a loop between the two (`20261223-043037`). A flicker shorter than
  the time between two pictures would not have been seen.
* **Three players** (`20261222-231912-three-games-rope`, the mode's row allows three): the last one tows the middle one until the rope
  behind him is tight too and the two hold the runner; two together tow the third; the pull works from the other end as well; the
  last one leaves, his rope is gone on both screens and the other one stays tied. Every screen draws both ropes, the one between the two
  others from their state frames, with the same length everywhere; the middle one wears both, one over the other. About 0.27 ms a
  tick for two ropes. Not run: someone of three over an edge, three real PCs, and four or more, so the row stops at three.
* **After a gap in the news** (more than half a second, a stall of one game) a tight rope is tied again as long as the way is then. It
  comes in again as they walk toward each other, never by dragging somebody who stands (6 m was 6.9 and 9.0 m for the rest of the
  three-player run).
* **In deep snow** a loose rope sinks out of sight between the two: it lies on the ground under the snow.

### Friendly fire (the host's launcher toggle)

The host decides once, in the launcher: **Friendly fire** on Play > Host and on the Local test card, default off. Ticked, the
launcher writes `friendly_fire=1` into the host's `session.ini` only (`core::SessionIni::friendly_fire`; a guest or Solo test
file never gets it; `launcher_core_tests` FriendlyFireSettings). Code: `friendly_fire.*` (the rule, the relay, the debug
action), `ff_rules.hpp` (pure rules and the FHIT codec, `st_ff_rules_tests`), shot_sync's policy, enemy_combat's OnHit catch,
enemy_phit's query lane, scene_sync's CAPS3 / FHIT.

* **The rule over the link.** CAPS3 (SCN1 type 17) gained two bits: `kCap3FriendlyFireRule` 0x10 (this build knows the rule;
  both roles set it) and `kCap3FriendlyFireOn` 0x20 (only a host whose key is 1). The rule is on only when the partner's CAPS3
  carry the rule bit; the host uses his own key, the guest the host's on bit (`ffrules::Effective`). The guest's own
  `friendly_fire` key is ignored and logged (`[config] friendly_fire=1 ignored on the guest: the host decides (CAPS3)`,
  `[ff] start (guest): this game's own friendly_fire key is ignored`). A new link session is off until the partner's CAPS3.
  Lines: `[ff] the partner knows the friendly-fire rule (CAPS3 0x..)`, `[ff] friendly fire on|off (the host's setting; ...)`;
  the guest also gets the game's own info-log line "Friendly fire is on (the host's setting)." (native UI only).
* **Bullets.** The partner's replayed rounds (shots_sync) on our own Sam are kept when the rule is on and dropped when it is
  off (shot_sync's `DamageIn.friendly_fire` = `ff::BulletsHurt()`): `[shots] replay hit on our Sam: kept (friendly fire)`.
  `shots_friendly_fire=1` is only a dev override now (dev_tools=1 or a hidden run). **One rule for both players** (review fix,
  2026-12-09): bullets hurt only where the victim's own game replays the partner's shots, so a player with `shots_sync=0`
  ('Show my partner's gunfire' off, the launcher's Debug page) used to be immune while their own bullets still hurt the
  other. Now, while the host's rule is on, shots run on that game anyway (`shots::ForFriendlyFire`: the hooks are in for
  enemy sync on every host_save session; `[shots] on for friendly fire (the host's rule; shots_sync=0 here)`), and go back
  off when the rule does (`[shots] off again`). Only a game without the shots' hooks (shots_sync=0 and no enemy sync) stays
  immune, with a log note. Run `20261209-191053-two-games-ff-shots-hidden` PASS (the guest with `shots_sync=0`: her game
  kept 6 of the host's rounds on her Sam).
* **The partner aim (r13 ff, 2026-12-12; `shots_partner_aim`, default 1).** The game aims a round at the place its camera
  ray (the reticle) first hits and fires it from the muzzle toward there. The Sam partner body (`demo_sam_clean`) has 17
  physics shapes that ray hits (`[real] 'sam' collision at realize: flag 1, physics instances 17 of 63 parts`); Fragile
  (porter suit), the porter and the other characters have none (`0 of 1` / `0 of 2`), so the ray passed through a partner
  drawn as anyone but Sam and the round went toward whatever lay behind her. From the muzzle, below and left of the camera,
  that line passed her chest 0.6-0.8 m off at 4 m and no round hit (run `20261212-011012`: `[shots] geometry: our shot #n
  ... the partner body's chest (spine 4) 0.61 m off the line`, the host's Sam the same on his side). It surfaced when the
  launcher's Local test picks became host Fragile / guest porter (the 2026-12-08 passes had host Sam / guest Fragile, and
  her rounds met the camera ray at the Sam body: `the lines nearest 6.87 m along the camera`, the chest at 6.84 m, run
  `20261212-011455`); v1.0.7 failed the same way with those picks. Real players were affected whenever the partner was drawn
  as anyone but Sam (the default host sees his guest as Fragile). The fix: shot_sync's Enqueue detour re-aims our own Sam's
  record (velocity +0x70, before the game copies it, so our round and the one we send fly the same line) when the camera
  ray passes within 0.3 m of the partner's axis (root + 0.1 m to head + 0.12 m) and the game's round meets that ray more
  than 0.75 m beyond her: the round goes from the muzzle to the camera ray's place nearest her axis (`shotw::PartnerAimRule`,
  `st_shot_wire_tests` TestPartnerAim). Left alone: the game aimed nearer (a rock in front, the Sam body), the round not
  along the camera ray (over 0.5 m from it), or a change over 20 deg. The game thread publishes the camera
  (`nametags::CameraView`) and the axis (`realbody::HeadWorld`) every tick; the detour uses them while at most 150 ms old.
  Friendly fire on or off (off: her game drops the damage as before). Lines: `[shots] partner aim on (shots_partner_aim=1)`,
  the first 12 `[shots] partner aim: re-aimed (the camera ray through the partner at 7.03 m; the game's round met it at
  14.65 m, 0.00 m apart): turned 6.3 deg onto her`, and with `shots 0` `[shots] partner aim (shots_partner_aim=1, friendly
  fire on): re-aimed n; left: ...`. A round that reaches a part of the victim's Sam (an Entity child of him; the runs named
  it `ds/entities/player/ds_player_inventory`, an item he carries) is kept on that part under the rule, as from any bullet:
  `[shots] a replay hit a part of our Sam: kept (friendly fire) ...` and `[shots] parts of our Sam the partner's replays
  hit: n kept (friendly fire) of n; the newest ... '<resource>'`. **Most of the host's rounds at the guest land on the gear
  she carries, not on her**: her Sam carries her kit, the host's in these runs carried little. Run `20261212-013428` kept 1
  on her and 8 on her gear, `014647` 2 and 6, `012713` and `013053` 0 and 7 each, and the final run `20261212-023818` 4 and
  8 of two bursts (her stamina 1000 -> 956.3; the host's, from her 10 rounds, 1000 -> 941.8). Rounds on carried gear take
  none of her stamina. That is the game's own rule for any bullet (the 2026-12-08 passes, the game's own aim at a Sam body,
  had 4 of 9 on such a part), so the aim point stays the reticle's. Step C' of two-games-ff-shots now fires two bursts and
  needs at least one round kept on her Sam herself (the fixer's review: the builder's version also passed on gear hits
  alone). Defaults cited in config.hpp: the shipped version (friendly fire on or off) ran first in `20261212-013949`
  (two-games-ff-off) and `20261212-014647`; `20261212-013428` ran the earlier, friendly-fire-on-only version. Only the first
  partner body is aimed at (a third player's body is not). Not proven: the local tracer's line on the shooter's screen (only
  the replays' hits were checked), long ranges, a moving partner, shotguns, whether the gear itself is damaged by these
  rounds.
* **Melee, tackles, cargo, blasts: FHIT (SCN1 type 22, 32 B; `ff_melee`, default 1).** The attacker's game catches its own
  Sam's strike on the partner body and sends FHIT; the victim's game applies it to its own Sam. Two catches feed one ring:
  the **query lane** (enemy_phit's byte-checked sphere / capsule detours, `ephit::FfInstall` / `SetFfTarget`): our Sam's melee
  queries (owner ctx+0x68 == our Sam + 0x20) tested against a human-sized capsule at the partner body's root, a gap <= 0 a hit;
  and enemy_combat's byte-checked OnHit detour on the partner body (a thrown case or a grenade blast that reaches its
  receivers). The send: one per attack within 300 ms, at most 3 a second (`ffrules::LimiterAllows`), only to a partner whose
  CAPS3 carry the rule bit. The repeat window (the last 16 serials applied, `ffrules::RecentSerials`) is cleared on every new
  link session, with the pending strike and the send limiter (review fix: the attacker numbers its FHITs per process, so a
  restarted partner's first strikes were refused as repeats). The apply (`ff::Apply`): refused when the rule is off, no Sam, a repeat, a cutscene or load, a
  passenger, on a vehicle, already down, or more than 4 m from the strike (dodged); otherwise `ecombat::PhitApply` with the
  partner body as the attack's owner and the attack entry's own amount, kept on our Sam only. Full damage: the game's own
  effect of that attack. The punch (0x117) and the tackle (0x10B) are stun attacks: they take stamina (16 and 7.3 a strike),
  not health; enough of them and Sam bends over to catch his breath or sits down, as under a MULE. Lines: `[ff] query: our
  Sam's attack 0x117 (melee; sphere r 0.20) at the partner body: gap -0.17 m: a hit (FHIT)`, `[ff] FHIT sent #n ...`,
  `[ff] FHIT struck #n ...`, `[ff] FHIT applied #n attack 0x117 (melee): health a -> b, stamina c -> d (hurt: stamina)`,
  `[ff] FHIT refused #n ...: dodged (our Sam is over 4 m from the strike)`.
* **Deaths.** Allowed: a guest who dies reloads and is put back beside the host as after any death (when he rests in his
  private room, her teleport waits until he is out, at most 5 minutes: "Fewer teleports (issue #27)"); the host dies by the
  game's own rules. Vehicles are not part of this rule: each player's `partner_vehicle_damage` decides.
* **What pad X does.** At 0.8-1 m from the partner body pad X made no punch at all (no query); at 1.5 m Sam's punch steps in
  and reaches the body (probe run `20261208-201135`).
* **Runs** (all saves unchanged, 0 game-server writes): `20261208-203228-two-games-ff-shots` PASS (the rule on in both games
  from the host's ini; her rounds kept on his Sam, kept 7, stamina 1000 -> 941.8; his on hers, kept 5, stamina -> 956.3),
  `20261208-203750-two-games-ff-off` PASS (no key for the host, `friendly_fire=1` in the guest's ini ignored; her rounds
  dropped, our Sam 7, kept 0), `20261208-201606-two-games-ff-melee` PASS (each player's real punch caught, sent and applied
  on the other's own Sam, stamina 1000 -> 984; a strike 6 m off refused as dodged; `ff_melee` default 1 from here).
  Round 13 (the partner aim; the launcher's picks host Fragile / guest porter): `20261212-010541` / `-011012` FAIL (before
  the fix: no replay hit), `20261212-013428-two-games-ff-shots` PASS (`shots_partner_aim=1` pinned: the host kept 7 of her
  rounds; her game 1 on her Sam and 8 on a carried item, all kept; the default flip cites it), `20261212-013949-two-games-ff-off`
  PASS (her 9 re-aimed rounds reached him, our Sam 8 dropped, kept 0), `20261212-014155-two-games-shots` PASS,
  `20261212-014508-two-games-ff-melee` PASS, `20261212-014647-two-games-ff-shots` PASS (the default, no ini line: kept 9;
  her game 2 + 6 on the carried item).
* **Not proven in a run:** a real tackle, kick, swung or thrown case and grenade blast on the partner (the same relay; the
  tackle's apply was proven by the test op only), a death by friendly fire, and EX / electric / hematic grenades. The
  launcher's note says so (review fix: it promised tackles, thrown cargo and blasts; now "gunfire and fists, full damage;
  other attacks use the same path but are not tested yet"). A restarted partner's relink (the cleared repeat window) is
  unit-tested only. Bola and
  strand are not relayed (not in `ffrules::KindOfAttack`'s list: they restrain, they do no damage of their own).
* **Debug action** `friendly_fire` (Tools): `0` status (rule, CAPS3, counts, our Sam's health and stamina, the query lane);
  hidden runs / dev_tools only: `1 <attack> [owner 1 body | 2 none | 3 sam]` an apply test on our own Sam, `2 <0|1>` the 60 s
  probe (every lane query and every hit on the partner body logged), `3 <attack> [dx m]` a test FHIT to the partner.

### More than two players (stage 0: the link, 2026-12-10)

The user's choices: at most three players, presence first, the host as the hub (a star), late join allowed, two
players may play the same character. Stage 0 is the link only.

* **The star.** A host with `max_players=3` (session.ini, host only, default 2; `config.hpp`) runs
  `stcoop::link::SessionSet`: one `link::Session` per guest slot (`max_players` - 1 of them), each with its own handshake, keys,
  replay windows, reliable channel, RTT and stats. A datagram goes to its slot by endpoint (HELLO: the slot that owns or
  is pending for that endpoint, else a never-used free slot, else a lost one) or by session id (CONFIRM / DATA). With
  `pin_guest=1` (default) the host keeps the first accounts, one per slot: one more is refused (REJECT pinned), a pinned guest
  that drops gets her own slot back. The Steam accept policy holds the peer set (`SteamAcceptPolicy::SetPeerSlot`). A
  guest keeps one session to the host. With `max_players=2` none of this runs: `g_session` is slot 0 of the set and
  the two-player path is the same code as before.
* **Slots.** Guest 1 is whoever connects first (slot 0; every existing feature serves only it), guest 2 the next.
* **Presence relayed.** Frames the host receives from a guest whose magic is a presence frame (`pose_wire.hpp`
  `IsPresenceFrame`: pose STP1, joints STJ1, name STN1, gear STC1 / STR1 / STV1 / STK1, sound STA1, ride STM1; not the
  STS1 talk yet) go to every other guest as a RELAYED
  message (`link_protocol.hpp` `MsgType::relayed = 6`: an origin byte, 0 host / 1..7 guests, then the frame). The host's
  own presence frames go to every guest; drive and combat frames (STD1 and the rest) only to guest 1. A guest counts
  what arrives by origin and keeps the name.
* **Logs.** Host: `[link] max_players=3: this host takes up to 2 guests ...`, `[link] guest 2 CONNECTED ... (the star:
  guest slot 2 of 2)`, every 10 s `[link] star 10s: players=3 guests 2/2 connected | g1 ... | g2 connected rx=N
  relayed_from=N relayed_to=N name='...'`, then `[link] star 10s: further guests: g2 save sent=N received=N, messages=N
  waiting=N missed=N overflows=N | scene to further guests=N | not relayed (far away)=N | Steam send ring full=N | their
  messages dropped=N SCN1 N ...` (what was dropped, by kind). Guest: `[link] relayed 10s:
  frames from g1=N g2=N names g1='...' g2='...'`. `link::GetInfo()` carries `players`, `peers[]` and the relayed counts;
  `link::PeerName(slot)`.
* **What stage 0 does not do.** The second guest gets no save (her native waiting screen says "No reply from
  <host>'s save session"), no story follow, and the others are not drawn on her screen nor she on theirs (one partner
  body per game). Her reliable messages are acked and dropped. Enemies, BTs, vehicles, cargo and other interactions
  stay between the host and the first guest. docs/open-work.md "More than two players" lists the next stages.
* **Proof.** `st_net_tests` (two guests handshake, a third refused busy / pinned, per-slot replay windows, the
  RELAYED codec, the policy's peer set); hidden run `three-games-link` (`20261210-004913-three-games-link` PASS: three games, both
  guests linked, the host relayed 2004 frames from guest 1 to guest 2 and 40 from guest 2 to guest 1 in 90 s; saves
  unchanged, no game-server write; peak 11.3 GB working set and 9.1 GB dedicated GPU memory for the three games at low
  settings).

### More than two players: the link for up to eight (v1.5.0)

The link, its tables and its tests take a host and seven guests (`link_protocol.hpp` `kMaxGuests`, `kMaxPlayers`; session.ini's
range follows `kOfferedPlayers`, how many the launcher offers is its own choice). A player's number is 0 for the host and
the guest slot + 1 for a guest, on every screen. At `max_players=2` none of this runs: `st_link_star_tests two` compares the
ordered messages of every channel, both ways, with a transcript recorded from v1.0.18's link.

* **Whose message it is.** Every further guest has a receive queue of her own (`star_queue.hpp` `InFifo`). `PopWorldEvent`,
  `PopVehicleEvent`, `PopCombat`, `PopScene`, `PopLedger`, `PopDrive` and `PopCombatFrame` give the first guest's messages first and then
  the others' in turn; `link::RxSlot()` says whose the last one was and `link::RxCurrent(gen)` whether her link session is still the
  same. A new session of one guest clears her messages only. A full queue leaves the messages in the channel, which slows her
  sender; a kind on channel 6 that no module reads gives way after 10 s (SCB1 never).
* **What may pass** is in three tables (`players_rules.hpp`): `AcceptFromLater` (a further guest to the host), `Broadcast` (the host
  to every guest) and `MaskForLater` (what his HELLO, CAPS, CAPS3, SETS, BT hello and enemy beacon say to a further guest). Anything not
  named is refused. `kOpen` switches the parts on as their modules learn to use `RxSlot`. The story part, the world, the enemies
  and the vehicles are on (below). New with it: a further guest no longer sees the
  caps of parts the host does not do with her. Above all `kCap2CutRelay`: with it her own cutscenes waited for an answer that never came.
* **Sending.** A message for everybody goes to the further guests when the first one took it, or when he is not there; then
  `SendCombat` is true when any of them took it. (Before, a full window of the first guest gave the others a copy per tick.) Behind each
  window of 32 a further guest has 256 messages of room. Past that, messages to everybody skip her until she caught up; then the
  kept ones go to her again and `link::ResyncEpoch(slot)` moves: only she gets the whole state again. `SendWorldTo`, `SendVehicleTo`,
  `SendCombatTo` and `SendCombatFrameTo` reach one guest.
* **Presence.** One queue per player (`PopExtraPose(p)`, `PopExtraJoints(p)`, `PopExtraRaw(p)` for the gear frames, `GetExtraInfo(p)`).
  `FirstExtra()` says whether there is one at all (0 in every two-player game).
* **Thinned relay** (`relay_thin`, default 1; five or more players): guests more than 60 m apart get every 4th of each other's joint
  frames, past 250 m every 16th, and no gear frames past 100 m. Poses always go. The body then plays 1.5 joint periods late instead of
  `interp_delay_ms`, reached at a quarter of real time, so it does not stop and jump.
* **Slots.** The first slot is given to a new guest again once its guest is gone for 2 minutes; `SessionSet::Reserve` keeps a slot for
  one guest.
* **Steam.** The send ring holds 512 datagrams and drains while a received batch is forwarded. A send to a further guest that finds
  it full is counted.
* **Proof.** `st_net_tests` (seven guests, the eighth refused, nobody gets her own frames, `Reserve`), `st_players_rules_tests` (every message
  kind against the tables, the masks, the thinning, the queues), `st_link_star_tests` `two` / `three` / `open` / `eight` (the real
  `link.cpp` over loopback UDP), `st_steam_transport_tests` (768 forwarded datagrams out of one pass). Not proven: more than three real
  games, and more than two players over Steam.

### More than two players: everybody's save, one world, and who is there (v1.5.0)

* **A save session per guest.** `coop_session.cpp` `GuestSession g_gs[slot]` (slot 0 is still `g_sender`, `g_hw`, `g_ui`). A load of the
  host's is offered to every guest; a late join, her answers and her version are hers alone. A guest who was away or at her title while
  something went to everybody (`missed`) gets the newest save by a late join of her own.
* **The world's number.** The vehicles, structures and BTs of two games belong together only when both say the same world number
  (`coop::WorldReady`). A guest took it from her offer, and the host moved his with the first guest's late join only, so after any other
  late join somebody was in "another world": guest 2 after her own, guest 2 again when guest 1 came back. Now a late join never moves the
  host's number, and the STORY before the OFFER names it (`rules::GuestWorldCounter`). The OFFER waits until its STORY is queued, and in a
  new link session the STORY goes again before it. A guest of three or more who gets no STORY says so with `[coop] ERROR`. With two
  players nothing changed: no STORY comes with a late join and both count the offer.
* **One transfer of data at a time.** `rules::XferTurn`: the guests' save data takes turns, and a guest whose data stands still for 10 s
  loses hers. OFFER, WANT, STATE and ABORT never wait.
* **The story follow** goes to whoever can take it (`rules::StoryTargetsOf`): not to a guest who is not in the world, and not one she has already
  because she joined after it was written. A guest who is loading is waited for up to 45 s, then she counts as missed. The host's wait for
  "a partner" is over as soon as any guest is there, so guests 2 and up follow when guest 1 is gone.
* **The saved guest states** (`guest_state.cpp`) have a slot per guest.
* **The roster.** SCN1 type 24 (`player_roster.hpp`), host to each guest over her own channel 6, on a change, at the start of her link session and
  every 5 s: her number, `max_players`, who is connected, who is in the world, and the line. The line is the order of joining: who leaves is
  taken out, who comes back goes to the end. `roster::Get`, `roster::Neighbours`. With two players nothing is sent and both sides know the answer.
  Log: `[roster] from the host: 3 of 3 players, this game is p2, line 0 1 2, in the world 0x07 (epoch 5)`.
* **Proof.** `st_player_roster_tests`, `st_save_xfer_tests` (the world number, the turns, the story's targets). The game runs: docs/open-work.md
  "More than two players".

### More than two players: the story, weather and clock for every guest (v1.5.0)

* **Who listens.** `scene_sync.cpp` keeps `g_lp[slot]` for each further guest: her HELLO, CAPS and CAPS3, which reach the host now
  (`players_rules.hpp` `kOpen.story`). `g_ln` and the partner's cutscene stay the first guest's. What the host tells everybody asks `AnyCan`: the
  first guest **or** any further one takes it. That is the cutscene, its plan, pause and skip, the area, the story steps and tag, fast travel, the facts, the
  flashbacks, the Fun modes' rule, the difficulty, the orders, the subtitles, the bots, the host's pings and Hey, and the clock. So nothing stops for the
  others when the first guest leaves. With two players `AnyCan` is the old test.
* **A guest who joins late, or whose messages overflowed** (`link::ResyncEpoch`): `scene::StateEpoch` moves and the modules which send only
  changes send everything once more (cutscene, area, tag, steps, orders, difficulty, Fun rule, forecast). It is all absolute, so the others
  lose nothing. Log: `[scene] guest 2 listens: your cutscene, area and story steps go out again`.
* **Weather and clock.** The host's BTS1 HELLO is kept by the link and goes to every further guest with the weather and clock bits only
  (`MaskForLater`), so her game never waits for BTs of his. The host sends WXROW, WXBEAT and CLOCK while anybody listens, and his HELLO
  does not wait for the first guest.
* **What she is told he takes** (`kLaterCaps3`) is the facts, the resync, the forced cutscene, the flashbacks and the guest states. Health of enemies
  and BTs, carriers, lost cargo and likes are the first guest's, and a Hey comes to her without "my voice lines come too": they do not, and
  her game then plays the shout itself.
* **Her ask for a resync** (her copy of a cutscene was cut short) is heard: his next save is offered to those who asked, or to everybody when
  a story save was under way already.
* **The pause in a cutscene.** The host cannot see what a further guest plays, so his PAUSE and RESUME always go out in a cutscene and each guest's game
  decides whether it is hers. A further guest's own pause does not stop the others.
* **The bots** nearest to any player go first when there are more than one message holds (`link::GuestPlace`).
* **Still the first guest's only:** a cutscene she starts pulling the host, cargo of the orders, the down and revive, the New Game together,
  her likes, looks and pings.
* **Proof.** `st_players_rules_tests`, `st_scene_rules_tests`, `st_link_star_tests three` (her HELLO, CAPS and RESYNC come in, everything else of hers
  does not). Scenario `three-games-guest1-leaves`; the runs: docs/open-work.md.

### More than two players: structures, what the host pays, and enemies (v1.5.0)

* **Structures** (`world_share.cpp`, docs/world-sync.md). The host keeps `g_peer[slot]` for each guest: her HELLO, what her game shares, whether
  she is in his world, her duplicate window and an outbox of her own, so a slow guest holds up nobody. His census stays one. Who gets what is in
  `world_rules.hpp` (`GuestLine`, `ShareMask`, `InWorldMask`, `ContribMask`, `RemMask`): a new structure goes to every guest whose game shares
  that kind, a removal to everybody but the one who picked it up, and SUM, DIGEST, refusals and repeats to the one who asked. One guest's
  contribution changes the numbers in every world; what was left over is told to her alone.
* **Once only.** A request's key is her game's random number (`random_nonce.hpp`, was the clock and the process id) and her own count, never her
  slot: the same guest back in another slot is still herself, and two guests' first requests stay two.
* **Two guests pick up the same ladder:** the first one keeps it, the other hears of the pick-up and her game takes the piece back. A third
  one in the same moment too: the host remembers who was first (`FirstPicker`).
* **The game's own limit.** Each kind of structure has a limit per player in the game's settings, and the host's game removes his oldest when it
  is reached. A **further** guest's build is refused when his world is within 8 of it (an eighth of a small limit): her tool comes back, and his
  log says why. The first guest is not limited, as before.
* **What the host pays** (`res_ledger.cpp`): one queue (`ledger_rules.hpp` `SpendQueue`, 8 waiting per guest) and one log of the last 1024 paid
  spends. A spend that comes again, over any link, is answered "seen before". The answer goes to who sent it.
* **Enemies** (`shot_sync.cpp`, `enemy_sync.cpp`, `enemy_combat.cpp`, docs/enemy-sync.md). A beacon and a gate for each guest; his enemies go out
  while **any** guest mirrors his world. An enemy is near when the guest nearest to it is near. The id table and the corpses go out again when a
  guest comes or fell behind, and nothing starts over when the first guest leaves.
* **Her hits** are taken when her own beacon and gate say so, each guest with her own limit a second. They are applied as her own body's
  (`extras::Body`; with none, without an owner), answered to her alone (`NextAnswers`), and the defeat goes to everybody. One who missed some
  gets every defeat again.
* **The host keeps all his enemies:** `enemy_owner` is forced off with `max_players` above 2 (`cfgval::EnemyOwnerAllowed`).
* **Still the first guest's only:** tie-ups as tie-ups (a further guest's strand is a plain hit), carried down MULEs, the MULEs' health on her copies,
  her camp alerts. MULEs notice the host and the first guest; a further guest's hit makes them go for neither of the two.
* **Proof.** `st_world_wire_tests` (`TestGuests`, `TestOnceOnly`), `st_ledger_rules_tests` (`TestQueue`), `st_enemy_rules_tests` (`TestGuests`),
  `st_players_rules_tests`, `st_link_star_tests three`. Scenario `three-games-share`; the runs: docs/open-work.md.

### More than two players: vehicles (v1.5.0)

Every guest sees the shared vehicles move with whoever drives them. Only the host and the first guest drive them.

* **To a further guest every vehicle is the host's.** Her game runs the same follower as ever (docs/real-partner-body.md section 23) on
  frames of his. `vehicle_drive.cpp` `TakeSendTo` makes them for each further guest: what his Sam drives comes from his truck, what the first
  guest drives comes from **her** DRIVE frames as they play on his side (`vwire::RelayFrame`: the place between two frames, or carried on past
  the newest one). So it also reaches the others while his own game has no actor of that vehicle, because he is far away. Every tick within
  150 m of the vehicle, 10 a second beyond. Where it stopped is told however far away she is.
* **Who drives** is `DriveFrame::driver`: 0 the host, 1 to 7 a guest. It sits in the last of the 48 input bytes, which is the game's padding
  and 0 in every two-player frame. A frame with a driver never counts as the partner's: no seat for his body, no riding along, no hits. The body
  of the guest who drives sits on that vehicle's driver seat (`SeatTargetOf`).
* **Who owns** stays between the host and the first guest. A further guest's CLAIM is answered with DENY ("busy") before anything of the vehicle is
  looked at for a change (`vwire::HostOnLaterClaim`), so the first guest never loses hers over it. Her game puts her Sam off the seat again and
  the game's own info log says "Only the host and the first guest can drive the shared vehicles.", at most every 10 s.
* **The table** (`vehicle_share.cpp`): `g_further[slot]` has her world, her outbox, her requests and what she was told about the MULEs' trucks. A spawn
  or a removal goes to every guest in his world (`vwire::AnnounceMask`); a snapshot, a refusal and a request's answer to the one who asked. A guest whose
  outbox was full gets the whole table again. Her link session starting over touches nobody else, and with more than two players the first
  guest's does not reset the host's comparison either.
* **Not for further guests:** riding along (the prompt is off: the host takes one passenger, the first guest), the parking census of the garages, the battery messages,
  the cargo on a vehicle, hits by a vehicle, and a truck that a MULE of the host's drives (her own game's MULEs drive theirs, as with
  `vehicle_mule_v3` off).
* **Log.** Host: `[vdrive] host: truck 0x020005, which the first guest drives, goes to guest 2 (epoch 1; not spawned here)`, `[vdrive] host: guest 2 claims
  truck ...: DENIED`. Guest: `[vdrive] guest: truck 0x020005 is driven by guest 1 (the host sends her driving)`. `action vehicle_drive 0` and
  `action vehicle_share 0` have a line per further guest.
* **Proof.** `st_vehicle_wire_tests` (`TestFurtherGuests`), `st_players_rules_tests`, `st_link_star_tests three`. Scenario `three-games-vehicles`; the runs:
  docs/open-work.md.

### More than two players: everybody's body (v1.5.0)

Every screen shows every other player. The first partner is drawn by the code of a two-player game, unchanged. Each further player
(numbers 1 to 7; the host is every guest's first partner, so 0 is never one) has her own `Partner` in `player_sync.cpp` `ExtraTick`,
her own real body (`real_body.cpp`, slots 2 to 8, logged as `real1` to `real7`), her own watch slot in the destroy guard and her own
name tag. All of it goes by the player's number, so nobody's body changes hands when somebody joins or leaves.

* **One body loads at a time** (`players_rules.hpp` `SpawnGate`): a load costs a long frame, so the next one starts a second after the
  last one came up or failed, the nearest player's first. None starts while this game loads, is paused or removes its echoes.
* **When a body shows** is `ShowDecide`, as before: our Sam is up and not in a cutscene, her poses are newer than 5 s, live, and come with
  joint frames.
* **Outfits.** A body that is Sam wears the outfit in that player's joint frames (`partner_outfit.cpp`, as the first partner's does). A
  Fragile's suit colours and own textures are still drawn on the first partner only.
* **Late frames.** With five or more players a far guest's joint frames are thinned (above); her body then plays later, by
  `players::ExtraDelayMs`, reached slowly (`SlewDelay`).
* **For other modules:** `extra_bodies.hpp`. `Body(p)` and `Place(p)`; `PlaceOfSlot(slot)` on the host, for a message whose `link::RxSlot()`
  is known; `OnBodyGoing(fn)`, called before a further player's live body goes, to give back what was hung on it.
* **Logs.** The first further player a game hears of is still called "second partner" in the lines below, whatever her number; the
  others are "player N": `[players] player 4 body: real 'sam' is live for '<name>'`, `[players] player 4 10s: ...`, `[tags] player 4 label: ...`.
* **The destroy guard on a guest.** `rmhook` was installed by the host's enemy target or the boss puppet only. Now the first further body
  that comes up installs it too, on every game with three or more players.
* **Proof.** `st_players_rules_tests` (the slot and watch numbers, `SpawnGate` with seven players who all want a body at once). Hidden runs with
  three games: `20261222-162243-three-games-presence` PASS (both guests' bodies on every screen, walking, `torn +0 rejects +0`, `faults 0`,
  taken down and back over the story follow's load) and `20261222-174526-three-games-outfit` PASS (three Sams; guest 2 takes suit colour 9 and
  his body on the other two screens follows, the first partner's does not). Not proven: more than two bodies of others in one game.

### More than two players: what they carry, and walking into them (v1.5.0)

* **Collision.** Every further player's body has a capsule of its own, with the first partner's rules (`partner_collision.cpp`
  `TickExtra`; docs/real-partner-body.md section 11): within 4 m, on foot, not while she jumps or lags. The capsules of
  two other players do not meet each other: the game's layer matrix has 10 against 10 off (read in the run below).
  Logs: `[coll] player 2: ...`; `collision 0` logs all of them, `collision 2` traces all of them, `collision 4` and `5` change them all.
* **Backpack and cargo** (`extra_gear.cpp`, the rules in `extra_gear_rules.hpp`; `extra_gear=0` turns it off on that player's own
  screen, `partner_gear=0` does too). Her gear frames, resource names, looks and the backpack's pose come with her presence, so nothing new is sent
  (`link::PopExtraRaw`; of STK1 only the backpack's stream). The props are
  made and checked as the first partner's are (`gear::StillOf`, `StillBegin`, `StillAdopt`) and placed by the same detour, on her
  body's list (`realbody::GearSlotOf(p)`). They stand still on her, but look as hers do:
  * the **looks** (STV1, `gear::StillApplyLook`: the first partner's section 13.4 of docs/real-partner-body.md) give the colours, and which
    parts show. The big dark bag on the backpack is such a part: without the looks there is only the bare frame. One prop a frame,
    looked at again every 2 s;
  * the **backpack's pose** (STK1): how far its frame stands out for the load. Two pose targets of the detour (11 and 12), one for each of
    the two players with gear.
  * **Who.** Only the nearest two further players whose bodies stand here. Within 30 m everything, within 60 m the backpack alone,
    beyond nothing. What is drawn is kept 5 m longer, a player keeps her place until another is 5 m nearer, and every change waits
    until it held for a second.
  * **What.** The backpack with its bag, cover and pouches, the cargo, and the things of the game's own that hang on her: at most 24
    props a player; when there are more, the loose things go first and the backpack last. Not drawn: weapons, what is held in the
    hands, the Odradek, the BB pod, the look of the boots, the exoskeleton, the hood.
  * **What it may cost.** The module times itself. Over 500 us a frame (the mean of two seconds) it takes one step down: the second
    player's cargo goes, then the first one's, then the second one's backpack. A step comes back after half a minute under 250 us;
    if that was wrong, the next wait is twice as long. The time is the module's own on the game thread, not what the game needs to
    draw the props.
  * **Loading.** One prop is started per frame, at most four load at once, and none while a body loads or this game loads, stops or
    clears its echoes. All of them go before her body does (`extras::OnBodyGoing`).
  * **Logs.** `[xgear] player 2: everything drawn (4 m away, budget level 3)`, every 10 s `[xgear] player 2 10s: ...` and `[xgear] 10s:
    ... us a frame`, and one line for each refused or failed prop.
* **Proof.** `st_extra_gear_rules_tests` (distance rule, places, plan, budget), `st_link_star_tests` (whose STK1 comes through). Hidden run with
  three games `20261222-194503-three-games-gear` PASS (three Sams on the 100% save, 88 steps): on all three screens both other players
  are seen from behind with their bags, pouches and hip cargo, the further one like the first partner beside him (`G1`, `G1b`, `G1c`,
  `G2`, `G3`); 20 of 25 items drawn (18 of 23 of guest 1's), 0 failed, 0 refused, 0 partly; 54 to 156 us a frame (the mean of 2 s; longest single frame 1.7 ms). The host walked into
  guest 2 and stopped at 0.81 m. Guest 2 went off: the backpack alone, then nothing, then everything again.
  Two games after the change: `20261222-190506-two-games-collision` (67 steps) and `20261222-193338-two-games-gear-look` (93 steps) PASS,
  all props live, no `[xgear]` line (the folders of these two runs were deleted by mistake after they were read).
  Not proven: two further players with gear at once (that needs four games), the budget's steps in a game (its test only),
  a Fragile body carrying gear, gear while driving, Steam.

### More than two players (stage 1: presence, 2026-12-10)

The user's choices hold (at most three, presence first, the host as the hub, late join, two players may play the same
character). Stage 1 makes the second guest a player of the session, not only a linked game. Everything here runs only
with a host's `max_players=3`; at the default 2 no line of it runs (the two-player path is the same code as before).

* **Every guest gets the host's save.** The host keeps one STX1 sender per guest (`coop_session.cpp` `GuestSession`): every
  load of the host's (title Continue / Load, New Game's first save, in-world Load, Retry, the story follow) is offered
  to both guests, the second over her own channel 4 (`link::SendSaveTo(1)` / `PopSaveFrom(1)`, sealed with her own
  session's keys in UDP mode, her own window and receive queue). Her WANT / RESULT / GSTATE / STATE are hers only; the
  late-join rule runs for her apart (her own offer from the shared load counter; the host's world counter does not
  move, see above). A story-follow offer she already has (same sha256) is skipped for her. (Review, round 11:) a guest's
  own late join and the first guest's down ask (`HostEvent::to` 1 / 2) go to that guest only: the other guest never
  reloads because of them. Logs: `[coop] host: guest 2
  connected (link session #N): her own save session (STX1 sender 2) starts`, `[coop] host: guest 2: offer #N (xfer
  N): <slot> for <reason>`, `STORY for guest 2's offer #N`, `guest 2's RESULT for load #N: ok`, `guest 2 is in the
  world (loaded #N)`. The guest's own side is unchanged (she has one session, to the host).
* **The host's story, section and cutscene follow goes to every guest** (`link.cpp` `SendCombat`, `players_rules.hpp`
  `ToEveryGuest`): his SCN1 HELLO, CAPS / CAPS3, CUT, PAUSE, RESUME, SKIP, AREA, STORYTAG, CUTPLAN, NODE, FAST, SETS,
  FACTS and MOVIE are queued on the second guest's channel 6 too; his HELLO and CAPS are kept and given to a guest whose
  session starts later. So the host's cutscenes and section moves pull both guests. What answers or concerns the first
  guest only (CUTANS, the friendly-fire hit, LIKE, LOOK, RESYNC) and every other channel 6 message (enemies, BTs, orders,
  subtitles, cargo, ...) stay between the host and the first guest. The second guest's own channel 6 messages are still
  acknowledged and dropped: a cutscene she starts first does not pull the host (the guest-first pull chain is open).
* **Each screen shows the other two players.** The first partner is drawn as before. The second partner (a host's
  guest 2; a guest's other guest, whose frames the host relays) has its own presence queues in the link
  (`link::PopExtraPose` / `PopExtraJoints`, newer-seq filters, an epoch per source), its own `Partner` in `player_sync.cpp`
  (`ExtraTick`: its pose ring, hidden state, character debounce) and its own real body (`real_body.cpp` slot `real2`)
  with its name tag (name only). It shows while our Sam is up, not in our cutscene, and
  its poses are fresh (5 s), live and come with joint frames (`players_rules.hpp` `ShowDecide`). Logs: `[players]
  second partner '<name>': shown`, `[players] second partner body: real '<body>' is live for '<name>'`, every 10 s
  `[players] second partner 10s: '<name>' body '<body>' live at (x, y, z), N m from its newest pose, N m from our Sam |
  poses +N joints +N | applies +N updates +N forced +N | torn +0 rejects +0 aba +0 wpm +0 faults 0`, `[tags] second
  partner label`; the host's second `[link] star 10s` line carries `g2 save sent=N received=N` and `scene to further guests=N`.
* **What stage 1 does not do** (said on the Host tab's "3 players" note; outfit, backpack, cargo and collision came with v1.5.0,
  above): the second partner's voice, sounds, gear props, look, outfit, suit colour, textures and collision capsule are not drawn, and no NPC-double guard runs for it;
  enemies, BTs, vehicles, deliveries, handing over, world cargo, orders, subtitles, pings, Hey, likes and the ledger stay
  between the host and the first guest (the second guest's enemies, BTs and vehicles run in her own game, and her
  deliveries count only in her throwaway copy of the host's world). No slot promotion when the first guest leaves.
* **Launcher.** Play > Host has a "Players" choice (2 or 3; launcher-settings.json `"debug"` `"host_players"`, saved only
  when 3), written as `max_players=3` in the host's session.ini; the join code is unchanged (both guests use the same).
  docs/launcher.md.
* **Proof.** `st_players_rules_tests`, `launcher_core_tests` (`HostPlayersSettings`); hidden run `three-games-presence`
  (results in docs/open-work.md "More than two players").
* **Review fixes (round 11, 2026-12-10).**
  * The first guest's late join (her link back, her title) and her down ask are offered to her only (`ev.to = 1`); before,
    the second guest got them too and reloaded, losing her place.
  * A guest's second partner comes through the host's relay, which names only the origin slot. When the player behind it
    starts a new game (her pose seq from 0 again) or another player takes the slot, the frames used to be dropped as old for
    as long as the new seq stayed behind (about 28 min at 30 Hz). Now a seq more than 256 behind, or any old seq after 2 s
    with nothing taken, starts that source over (`players_rules.hpp TakeSeq`, unit-tested), and that origin's relayed
    name is dropped until its next STN1. Log: `[players] second partner (origin N): seq A after B: the player behind it
    started over ... (restart #N)`.
  * The second partner's name tag is never "Host" / "<name> (host)": it is a guest on every screen
    (`nametags.cpp`, `peer_is_host` false). Run 20261210-035013: both guests' tags are 14 B ("Taylor (guest)" on one Steam
    account), where 20261210-012331 had 13 B ("Taylor (host)").
  * The second partner's body (`real2`) gets the first partner's removal safety: its own destroy-guard watch slot
    (`rmhook::kWatchBody2`; the game's removal seen before the free drops the slot without touching the entity), and
    `ExtraTick` takes it down while the game removes its echoes or the collectors DB is freed or replaced (no spawn then).
    Only read while it has a body, so the two-player path is unchanged. Not provable in a run (no removal happened);
    `three-games-presence` 20261210-035013 passes with it.

### Friendly visits (matchmaking, link, controllers, the ruleset, the launcher, the thank-you; 2026-12-10)

A player who allows it (`visits=1`, a host of a host-held save session, two players only) takes one random Stranded
Together visitor at a time into its open world, with no prompt (the user's decision: auto-accept), for `visit_len_s`
(default 1200 = 20 min, 30..7200), then pauses `visit_cooldown_s` (default 600). A visitor (`visit=1` on a guest of the
coop-guest sandbox: the host's world is only a copy there) searches, joins, gets a per-visit code, loads the host's fresh
autosave through the existing late join, lands next to the host, and goes back to its title at the end ("Visit over"):
one visit per game run. Friendly fire is forced off on both games while a visit is set up or runs (`visit::ForceFfOff`,
`visit_rules.hpp FriendlyFireAllowed`, in `friendly_fire.cpp`'s rule: the host's toggle stays his for friends). With
`visits=0` and `visit=0` (the defaults) nothing of it runs.

* **The pure part** (`visit_rules.hpp`, `st_visit_rules_tests`): the lobby keys (`st`, `st_build`, `st_ep`, `st_open`,
  `st_selftest`) and their filter, the spoiler rule (a visitor sees only hosts at its own furthest episode or earlier:
  `visit_ep_max`; 0 = no limit given = no host ever matches), the block list (`visit_blocked`: SteamID64s), the host's
  machine (off / closed / open / matched / visiting / ending / cooldown: open only in the world, safe by the follow save's
  safety test (`FollowSaveBlock`), with the episode known and no friend linked or pinned; the timer from the visitor's
  arrival; the ends: the time, the host out of the world 10 s, the link lost 60 s, the visitor never connecting 90 s, the
  host 5 min where a visit cannot follow), the visitor's machine (searching / joining / connecting / loading / visiting /
  over), the end reasons, the ruleset table the second half applies, VIS1 (12 bytes on channel 6: INFO with the length,
  END with the reason), the chat line `STV1 <DST1 code>` and the test broker's lines.
* **The link** (`link.cpp`, `link_session`): a visitor's link is held back at boot (`[link] visit=1: the link is held back
  until a host is found`; session.ini's code is never used); `link::Retarget(host, secret)` starts it once with the
  per-visit code. The host's `link::VisitBegin(secret)` swaps in the per-visit key for new handshakes (`Session::Rekey`:
  the friends' code is refused `bad_code` while it runs), drops a lost old session and pins the visitor when it connects
  (`Session::Unpin(true)`, both transports); `link::VisitEnd` cuts the visitor's session (`Session::EndCurrent`), clears
  the pin (the hosting session's `pin_guest` rule back) and puts the friends' key back. The visitor's `link::Park` sends
  one CLOSE and stops its session for good. `st_link_security_tests` TestVisitRekey: the friend refused during a visit, the
  visitor pinned, a second visitor refused `pinned`, the first visitor's old session dropped after the end and not
  reconnected, the friend back afterwards, a second visit with a new key refusing the old one.
* **Steam lobbies** (`steam_lobby.cpp`, `visit_lobby=1`, transport steam): `SteamMatchMaking009` and `SteamUtils009`
  through `SteamInternal_FindOrCreateUserInterface` (the versions and pointers logged), the old flat exports of the game's
  steam_api64.dll (20, their first bytes checked against those read on 2026-12-10), every call on our own worker thread in
  a `__try` thunk with a fault latch, the async results polled with `IsAPICallCompleted` / `GetAPICallResult`, members and
  chat polled. The host's lobby is public, 2 members, `st_open=1` and joinable while open; the per-visit code goes ONLY into
  the members-only lobby chat after the visitor joined (never into lobby data); the visitor takes it only from the lobby's
  owner (`CodeFromOwner`) and leaves the lobby once the link starts. ds.exe itself never uses matchmaking.
* **The controllers** (`visit.cpp`, game thread, 4 Hz). Host: open (the broker's open line / the lobby), a visitor joins:
  a fresh random secret (BCryptGenRandom), `VisitBegin`, the code handed over, the late join held
  (`coop::HoldLateJoin`) until the game's own autosave asked at the next safe point is written (60 s at most), then the
  late join offers that newest save. The link up: VIS1 INFO and the info-log line "<visitor> has come to help you". END:
  the thank-you LIKE, VIS1 END, then (the visitor's CLOSE, or 10 s) `VisitEnd`, the lobby left, "Visit over". Visitor: the title label
  "Looking for someone to visit..." (the game's own title item, `title_wait`), the join, the code, `Retarget`, the late
  join's load, the move next to the host (automatic: the late join's teleport with the move fade, no hold-F offer), "You
  are helping <host>: <n> minutes"; at VIS1 END she stays 6 s more (`kEndLingerMs`, only with her like show path on) so the
  host's thank-you pops on her HUD, then (or at once on a lost link / failure) `coop::GuestQuitToTitle`, `link::Park`, the
  title label and the info-log line "Visit over". The host's episode: the story probe's episode; at the very start of the story the
  episode facts are not set yet ("episode unknown", no main order done): that counts as episode 1.
* **The test broker** (`visit_test_broker=1`, hidden runs only): instead of a lobby, `<game>\stranded_together\automation\
  visit-broker\open.txt` ("open <episode> <build>"), `join.txt`, `code.txt` ("code <secret>"; never in the log) on the
  UDP loopback link; the run's automation folder is removed at the end of every run.
* **Logs:** `[visit] host: ...` / `[visit] visitor: ...`, `[lobby] ...`, `[link] visit ...`, `[config] visits=... visit=...
  visit_len_s=... visit_cooldown_s=... visit_ep_max=... visit_lobby=... visit_test_broker=... visit_blocked=-|(set)`. The
  debug action "Visit selftest" (docs/debug-actions.md) gives the status (0) and the one-PC lobby proof (1).

Runs: `20261210-020900-visit-lobby-selftest` PASS (the lobby calls on one account: created, data read back, our own
membership and ownership, a chat line to ourselves read back; RequestLobbyList with the selftest filter answered 0: Steam
does not list the account's own lobby, so one account can never find its own host) and
`20261210-022316-two-games-visit-lifecycle` PASS (the whole visit through the test broker: open at episode 1, joined,
the code, the per-visit key and pin, the fresh autosave written, the late join (autosave0), the visitor in the world
7.2 s after, the move next to the host, the 60 s timer, END, the visitor's QuitGame to "Visit over" in 0.3 s, the
host's session cut, unpinned, the friends' code back, the partner body torn down, open again; saves unchanged, 0
game-server writes, the stats guard on in both games).

Not proven (one PC, one account): a real lobby search and join between two accounts, the code over a real lobby chat,
region / episode filters on real lobbies, Steam's own blocking; so `visit_lobby` stays 0 and no real visit is made yet.
Open (the second half): the launcher's switches (Host: allow visitors; Visit someone; the episode limit; the block list),
the ruleset overrides beyond friendly fire (vehicle damage, lethal hits, the REMREQ ownership check, the ledger, the
cutscene relay), rewards, a second visitor in one host run (`-two`), the two-PC test. (The second half, below, did the
first three.)

#### The second half: the visit ruleset, the launcher, the thank-you (2026-12-10)

**The ruleset, forced on both games and enforced on the host.** A visitor game forces on itself, whatever its ini says
(`config.cpp`, the `[config] visit=1 (a visitor): the visit ruleset forced here: ...` line): `friendly_fire`, `ff_melee`,
`shots_friendly_fire`, `partner_vehicle_damage`, `enemy_hits_lethal`, `resource_ledger`, `cut_pull`, `cut_relay`,
`story_guest_order_mirror`, `newgame_together` off and `store_guard` on. That alone would trust the visitor's game, so the
HOST refuses each rule itself from the accept until the link's next session after the visit's finish (`visit::RulesOn()`;
review, round 11: the visitor's messages still queued in the link when the finish cuts her are drained after the cut, so the
rules hold until a new session starts with empty queues, `visit_rules.hpp HoldEnds`; friendly fire is forced off from the
accept to the finish), whatever a modified visitor sends; each refusal is counted and logged as `[visit] host: refused (<rule>):
<why>: <detail> (<n> this visit)` (`visit_rules.hpp Rule`, `RuleName`, `RuleWhy`):

| Rule | Where the host refuses | What happens |
|---|---|---|
| `ledger` | `res_ledger.cpp OnSpend` | her LDG1 spend is acked refused and nothing is debited: the host does not pay for a visitor; her spending stays in her sandbox |
| `lethal` | `enemy_combat.cpp HostHit` | her HIT with the lethal flag, or an attack whose registry entry is lethal, is refused before anything is read (HITRES lethal) |
| `claim` | `vehicle_drive.cpp OnOwn` | every VOWN CLAIM (get on as the driver, a push) is DENIED (`kDenyHostDrives`): she rides as a passenger only; a vehicle she held comes back to the host |
| `cutask` / `pull` | `cut_follow.cpp OnAsk`, `PullTick` | her CUTASK is answered refused; the host never pulls her into his cutscene (a pull in progress goes back); she keeps playing while he watches one |
| `vehicle_hit` | `partner_tackle.cpp OnCrash`, `TryHit` | her vehicle never hurts his Sam (the host's `partner_vehicle_damage` is overridden for the visit) |
| `remreq` | `world_share.cpp` REMREQ | she dismantles only what she built during THIS visit (`visit::NoteBuilt` at her GBUILD's create, `BuiltSet`, 128 at most: a full list refuses, the safe side); anything else is refused and its ADD sent again |
| `blocked` | `visit.cpp HostStep` | a joiner on the launcher's block list or blocked / ignored on Steam (`ISteamFriends::GetFriendRelationship` 1 / 5 / 6, `SteamBlocked`) is refused; the visitor likewise never joins such a host |

Friendly fire stays as in the first half (`ff::On` with `ForceFfOff`). With `visits=0` and `visit=0` `RulesOn()` is false and
none of these branches runs: the two-player path is unchanged.

**Names and Steam.** During a visit the other player's name is shown only through `ISteamUtils::FilterText` (SteamUtils009
slot +0x100, its flat export's bytes checked like the lobby's, on the lobby worker's thread). Review, round 11: this now
covers every place the name shows, not only the two lines below: `link::SetShownName` makes every `link::PeerName` caller
(the name tag over her porter, the like, hand-over, ping, map and far-apart lines) get "A porter" until FilterText answers,
then its answer (`visit.cpp ShownNameTick`; the host while the visit's rules are on, a visitor her whole run). Logs:
`[visit] <side>: the other player's name is shown as "A porter" (name tag and info log) until FilterText answers`, then
`... the other player's name through FilterText`. The info-log lines: "<visitor> has come to help you"
(the host) and "You are helping <host>: <n> minutes" (the visitor); a name not known or not filtered within 3 s shows as
"A porter" / "another porter", never raw. `ISteamFriends::SetPlayedWith` (SteamFriends017 +0x100) puts the other account in
Steam's recent players on both sides (skipped with the test broker: no SteamID). Logs: `[lobby] social: ...`, `[lobby]
FilterText on the other player's name: done`, `[lobby] SetPlayedWith (...nnnn): done`, `[visit] <side>: the info-log line
"..." posted (the name through FilterText)`.

**The thank-you.** At the visit's end the host sends the visitor a LIKE (SCN1 type 12, the reverse of the guest -> host
relay; only to a visitor whose CAPS3 say `kCap3VisitLike` 0x80, which only a visit=1 game with its show path's byte checks
passed sets: two-player CAPS3 are unchanged). How many: `ThanksLikes` = 5 + 1 per 2 minutes + 3 per structure she built +
1 per hit of hers applied, 50 at most, none if she never reached the world. She shows it with the game's own like-counter
pop, presentation only (`like_relay.cpp` `OnHostThanks`, `[like] visitor: shown #1: ... the like counter pop queued`).

**The launcher.** Play > Host: "Allow friendly visitors" (off by default; needs Host holds the save) and the visit length
(10 / 20 / 30 / 60 minutes); with 3 players it says visitors are not taken, in LAN mode that none come. Play > Join: "Visit
someone" (role=guest visit=1 on the coop-guest sandbox like Join, no code; Steam only) with "Hosts up to" the episode limit
(review, round 11: it starts on "Choose your episode" and "Visit someone" refuses until an episode is chosen,
`core_text VisitEpisodeProblem`; the launcher cannot read the player's own episode, and "any episode" by default made the
spoiler filter do nothing). The Host page's note says a friend's code does not work while a visitor is in the world. Both pages: the block list (SteamID64s; players blocked on Steam are refused too) and the tally
("Visitors who helped you", "Porters helped") counted from `stranded_together\visit-tally.txt` (one line per finished visit
that reached the world, written by the mod: `helper <min>` / `helped <min>`; no names, no IDs). Both switches write
`visit_lobby=1`: the matchmaking between two PCs is new and has not been tested (the launcher says so).

**More than two players.** A visit never opens with `max_players=3` (`link::VisitBegin` refuses in star mode); a two-player
host opens only while no friend is linked or pinned. v1 therefore takes a visitor only when the host plays alone.

**Review fixes (round 11, 2026-12-10).**
* The rules hold after the finish until the link's next session (above).
* Names: every shown name filtered (above).
* The pin is bound to the joiner the host checked: `link::VisitBegin(secret, visitor)` keeps the joiner's SteamID; over
  Steam, a session that another account completes with the per-visit code is cut at once and the pin stays open for the
  visitor (`visit_rules.hpp VisitPeerOk`, unit-tested; `[link] visit: an account other than the joiner the host took ...`).
  Not run: it needs Steam lobbies (two PCs); the broker runs have no SteamID (0: any account).
* A lobby member who joins while the host is closing is dropped, never taken at a later open: `HostAdvertise(false)` clears
  the pending joiner, and `visit.cpp` drains it whenever the state is not open (`[visit] host: a lobby member came in while
  not open: dropped`).
* Lobby data goes out only through our keys and safe values: `TSetData` refuses anything else (`visit::IsLobbyKey`,
  `LobbyValueSafe`; `[lobby] SetLobbyData refused: ...`). Run 20261210-040159-visit-lobby-selftest passes with it.
* Runs on the final build: 20261210-035214-two-games-visit-lifecycle and 20261210-035521-two-games-visit-rules PASS (the
  latter also checks both "A porter" lines and, after the finish, Visit selftest op 3 still "rules on").

Runs: `20261210-031102-two-games-visit-rules` PASS (the visitor's rule probe, Visit selftest op 2: a forged LDG1 spend,
a lethal HIT, a VOWN CLAIM and a CUTASK straight to the host, each refused there; the host's postbox dismantled by her:
refused, ADD again; her own generator of this visit dismantled: removed on the host; the info-log lines; the refusal
totals at the end; the thank-you 10 likes shown on her HUD; saves unchanged, 0 game-server writes) and
`20261210-031752-two-games-visit-like` PASS (a 60 s visit: the thank-you 5 likes sent, received, the pop queued (+5 on her
HUD, screenshot L2), the 6 s linger, Quit Game, the tally lines on both sides).

## 6. Byte checks (coop_session.cpp `kSites`)

| Address | What | Bytes checked | Needed by |
|---|---|---|---|
| 0x142642A00 | ContinueLastSave (its operands name the session `0x147BE6318` and app `0x147BE6330` globals, checked) | `48 83 3D 10 39 5A 05 00 75 11 41 B0 FF 48 8D 0D 1C 39 5A 05 B2 0F E9 55 20 FE FF C3` | both |
| 0x141A13610 | game build string | `40 53 48 83 EC 50 65 48 8B 04 25 58 00 00 00 8B 0D` | both |
| 0x143635620 | SaveGame version | `B0 43 C3` | both |
| 0x1436355A0 | save flags | `48 89 5C 24 08 57 48 83 EC 20 0F B6 D9 33 FF E8` | both |
| 0x142624A70 | title load | `40 56 41 54 41 57 48 81 EC 90 00 00 00 48 8B 05` | host detection; guest load call |
| 0x142624C80 | converted load | `40 56 48 81 EC 80 00 00 00 48 8B 05 A0 C3 93 02` | host detection; guest gate |
| 0x1426393E0 | new world (New Game) | `48 89 5C 24 18 48 89 6C 24 20 56 57 41 54 41 56 41 57 48 83 EC 30 80 B9` | host detection; guest gate |
| 0x14362D750 | in-world load request | `48 89 5C 24 20 88 54 24 10 55 57 41 54 41 55 41 56 48 83 EC 30` | host detection; guest redirect |
| 0x1433FE6FF, 0x142DCACC6, 0x142636A1A, 0x143420087, 0x14263F98F | its callers (Game Over Continue, checkpoint Retry, pause / Game Over Load, mission retry, the load's follow-up): each `call 0x14362D750` (target checked) | `E8 ?? ?? ?? ??` | guest redirect (round 38, G32; optional) |
| 0x143635630 | slot name resolver | `40 55 53 56 57 41 55 41 56 41 57 48 8D 6C 24 F9 48 81 EC A0 00 00 00` | host detection |
| 0x14190AD20 | Decima string release | `40 53 48 83 EC 20 48 8B 19 48 8D 05` | host detection |
| 0x14327B1A0 | title menu start flow (OnStartGameFlowImpl) | `40 53 48 83 EC 20 48 8B D9 E8 F2 73 D9 FF BA 12 75 ED 63` | guest gate |
| 0x14324F4B0 | load page decision | `40 53 48 83 EC 20 48 8B D9 48 8B 89 B8 00 00 00` | guest gate |
| 0x141A00DA0 | slot cache refresh | `4C 8B DC 55 49 8D AB 28 FE FF FF 48 81 EC D0 02 00 00` | guest refresh |
| 0x1426376E0 | slot exists | `48 83 EC 68 48 8B 05 45 99 92 02 48 33 C4` | guest load call |
| 0x142636990 | pause-menu Load | `48 89 5C 24 10 48 89 6C 24 18 56 48 83 EC 40 41 0F B6 F0 0F B6 EA` | guest load call; host test op 5 |
| 0x142642B20 | QuitGame (its operand names the session global, checked) | `48 8B 0D F1 37 5A 05 45 33 C0 41 8D 50 01 E9 1D 30 FF FF` | guest follows to the title; test op 6 |
| 0x14362B4A0 | a checkpoint exists (session+0x2A0) | `48 8B 81 C8 00 00 00 48 85 C0 74 19 80 78 24 00 75 10 66 83` | test op 7 only |

The session needs "both" plus host detection (host) or the gate, the refresh and (outside hidden runs) the load calls
(guest). A failure there turns the session off for the run: `[coop] host-held save session OFF (...): this game build
differs (... byte check failed)` and one line in the game's info log "Co-op save session off: ..." (round 40: the banner box is the developer view only, overlay_banners=1; the reason stays in the F9 menu header).
The guest's load calls in hidden runs, QuitGame and the test guard are optional (fallback / stay in the world / test op
refused). The Steam calls of `steam::QuerySelfId` are steam_api64 exports by name (GetProcAddress), not game addresses. The smoke run: `17 byte checks, all ok`
on both games (the test guard was added after it).

**The guest's title screen** (title_wait.cpp `kSites`, 13 checks, plus the vtable slots DS vt[5] = `0x143273060`,
TMF vt[13] = `0x143278430` and vt[14] = `0x143278AB0`, and the two globals through the instructions that name them). A
mismatch leaves it off (`[title] byte check FAILED: ...`, `[title] the guest's title in the game's own menu is OFF
(...): the full-screen waiting panel is used`; the panel's last line says so too); the session itself is not affected.
The boot-logo skip has its own checks (`kSkipSites`, 6, plus the splash vtable's slot 14 = `0x143278770` and the RIP
operands: `0x1432787CC` -> `0x14577D3F0`, `0x1432787F2` -> `0x1457965F8`, `0x14327887B` -> `0x145558F78`); a mismatch
leaves only the skip off (`[title] boot-logo skip OFF: this game build differs (...); the logos play`), the native
title is unaffected. Armed: `[title] boot-logo skip armed: 6 byte checks ok`.

| Address | What (boot-logo skip) | Bytes checked |
|---|---|---|
| 0x143278770 | DSUISplashScreenMenuFunction::Update (vt[14]) | `48 89 5C 24 10 57 48 83 EC 30 C5 F8 29 74 24 20 48 8B D9 C5 F8 28 F1 E8 14 9E D9 FF C5 CA 58 83` |
| 0x1432787CC | its skip-all branch (platform check, SetFocus(+0xA8), menu system, jmp to "page finished") | `48 8B 0D 1D 4C 50 02 48 8B 01 FF 90 58 01 00 00 84 C0 74 28 48 8B 8B A8 00 00 00 45 33 C0 48 8B D1 E8 DE 5F 8D FE 48 8B 0D FF DD 51 02 48 8B 5C 24 48 48 83 C4 30 5F E9 58 63 8A FE` |
| 0x14327887B | state 1 reads the settings-reset dialog flag | `80 3D F6 06 2E 02 00` |
| 0x143277BC0 | OnFinishDecimaLogo (the same end call) | `C7 81 F8 00 00 00 00 00 00 00 48 8B 0D 27 EA 51 02 E9 8A 6F 8A FE` |
| 0x141B1EB60 | menu system: the current page finished | `48 89 5C 24 08 57 48 83 EC 30 48 8B F9 48 8D 0D 4C F8 D6 02 E8 77 27 ED` |
| 0x141B4E7D0 | SetFocus | `48 8B 0D 21 7E C4 03 45 0F B6 C8 45 33 C0 48 8B 89 B8 00 00 00 E9 16 27` |

| Address | What | Bytes checked |
|---|---|---|
| 0x143273060 | DSUITitleMenuDataSource::Update | `48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 41 54 41 55 41 56 41 57 48 8D AC 24 A0 FC FF FF` |
| 0x143278AB0 | DSUITitleMenuFunction::Update | `48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 40 C5 F8 29 74 24 30` |
| 0x143278430 | DSUITitleMenuFunction::Init (the field map) | `48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 20 48 8B D9 E8 54 A1 D9 FF` |
| 0x143278469 | in Init: names the menu system `0x1457965F8` (checked) | `48 8B 0D 88 E1 51 02 48 8B 55 30 E8` |
| 0x141B257D0 | data source find-or-create | `48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 49 8B F0 48 8B FA 48 8B E9` |
| 0x14191CBC0 | Decima String assign from char* | `40 53 48 83 EC 20 48 8B D9 49 C7 C0 FF FF FF FF 49 FF C0 42 80 3C 02 00` |
| 0x141B56850 | Tag SetVisible | `3A 91 B0 00 00 00 74 1F 48 8B 05 99 FD C3 03 4C 8B 80 B8 00 00 00` |
| 0x141B1DE10 | FindTagByResource | `48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B E9 49` |
| 0x1432778F0 | OnContinueGame | `40 53 48 83 EC 20 48 8B 91 08 01 00 00 48 8B D9 E8 6B CF 00 00` |
| 0x1432799F0 | OnNewGame | `40 53 48 83 EC 20 48 8B D9 E8 A2 8B D9 FF BA 03 00 00 00 B9 01 00 00 00` |
| 0x14327B010 | OnSelectLoadSlot | `48 83 EC 28 48 8B 91 18 01 00 00 E8 50 98 00 00 E8 3B 05 FD FF C6 40 30` |
| 0x143277AD0 | OnExitGame (not hooked: Quit Game must quit) | `48 83 EC 28 66 C7 05 7B E8 96 04 01 01 E8 BE AA D9 FF` |
| 0x1430125B9 | in GetUIGlobals: names the UI globals `0x147C00128` (checked; `+0x2D0` = the title state) | `48 8B 05 68 DB BE 04 48 85 C0 75 1B` |

## 7. Logs, debug action, overlay

Every step is one `[coop]` line: install and byte checks, each detected load (`host: title Continue (type 0xF, index
-1) -> manualsave0 (load #1)`), the follow-up rule, the read (`bytes, sha256, two equal reads in N s`), each offer
(xfer, slot, reason, bytes, sha), WANT / resumes, the transfer's end (chunks, bytes, seconds), the partner's RESULT
(with chunks, bytes, seconds, resumes, restarts, link retransmits for that offer), the guest's receive (`received N bytes
in N s (KB/s), sha256 equal ... dropped chunks, resumes, sha retries`), its write, refresh, load call and "in the world
after N s", gate blocks (the first 20, then every 50th), phases, link loss and return, QuitGame, version differences.
The guest's title: `[title]` lines (hooks in, or OFF with the reason; `lst_title_menu_list (title page #n): 8 items
(...); 3 to hide`; `native waiting title ON (title page #n)`; each new label, the transfer's percentage at most once a
second; presses ignored; `the game's own title menu is back`). `coop_session 0` on the guest adds `[coop] status:
native title installed; wanted 1, label in the menu 1, menu update 0.0 s ago, items hidden 3, presses ignored 0, faults 0;
boot logos skipped` (or `skip armed`, `not skipped`, `skip faulted`, `played`).

Debug action **Coop session** (`action coop_session <op> [a b]`): 0 status; 1 `<ms>` drop every received datagram for
ms (hidden runs only: the link-loss and late-join scenarios use it on both games); 2 offer the newest save of the
current world now (host);
3 accept the teleport offer (guest); 4 log the slots (host); 5 `<type> <index>` the pause menu's Load on the host
(hidden runs); 6 QuitGame on this game (hidden runs); 7 the checkpoint retry request as the Game Over screen's caller
`0x142DCAC60` makes it: `0x14362D750(session+0x2A0, 4, -2, 2, 5, -1, 1)` while `0x14362B4A0` says a checkpoint exists
(host, hidden runs; the -1 argument is a guess, the caller passes its own); `7 1` only asks whether a checkpoint exists
(always ok, for polling); `7 2` makes the request even without one (the game itself ignores a -2 / reason 5 request
without a checkpoint, so only the host's detection sees it); round 38: on a guest with the redirect on, 7 is her Retry as
the redirect sees it (`TEST: retry`: the host's save loads instead, then the teleport); 8 `<0|1|2|3>` (guest, hidden runs) 3: the game's own title
menu comes back (title_wait restores it), no panel, no input block, so the gate alone holds the title; 1 / 2 hide the
fallback panel / lift its input block too (with the native title there is no panel: "the native waiting title is on");
0: all as before; 9 `<type> <index>` a slot stands in for a New Game's first save: it is dropped from the New Game
baseline, so the read-only 1 Hz poll offers it (host, hidden runs; nothing is written).

The overlay draws the co-op screens only with its swapchain-creation hooks (like the name tags); with a host-save
session the overlay is installed even with `debug_menu=0`.

### Logs, session header and crash dumps (round 49, M15 G132 + M2 G13)

* **Rotation** (`native/mod/log.cpp`, names in `log_rules.hpp`): at start the last run's `stranded_together.log` becomes `stranded_together.prev.log` (the older ones `.prev2.log`, `.prev3.log`; the 4th goes). The current log is first renamed to `.rotating`; when that fails (a second ds.exe of the Local test holds it) nothing rotates. A log over 64 MB is closed, rotated and reopened with `[log] continued: ...`. Never truncated otherwise.
* **Session header**: `[session] ---- session header (round 49, M15 G132) ----`, then the mod build, pid, folder and the rotation count; `role <r>, host_save <n>, transport <t>, one_shot <n>, <k> session.ini key(s)`; `session.ini (i/n): ...` (every key; secrets `<redacted>`, names `<name, N chars>`, paths `X:\Users\<user>`, IDs and addresses as the log redaction writes them); `Windows a.b build c, GPU <name>, RAM <MB>, <n> logical CPUs`; an end line. Once linked: `[session] peer: mod build <b> (ours <b>: the same|DIFFERENT), link protocol <n>`, `[session] peer: scene hello caps 0x<caps>, role <r>`, `[session] peer: caps2 0x<caps2>`.
* **Minidump** (`native/mod/crash_dump.cpp`): no handler of its own. seh_guard's byte-checked H_Veh detour of the game's first VEH (`0x141A19B30`) first hands a fault inside a mod guard to that guard (as before); any other code the game reports (`log_rules.hpp GameReportsCode`) calls `crash::OnFatal` before the game's handler runs. A writer thread made at start (256 KB stack) writes `crash\crash-<yyyymmdd-hhmmss>-<pid>.dmp` (MiniDumpNormal + thread info + unloaded modules; dbghelp from System32) as `.partial`, renames it when complete, and a `crash-...txt` note (the code, module+offset, the AV's address); the faulting thread waits at most 20 s. Once per run, the newest 3 kept. Nothing during the process exit (RtlDllShutdownInProgress: the round 49 hidden run saw ds.exe report a first-chance fault in its own exit after WM_CLOSE, exit code 0; the writer is gone by then), only a count in the status. A hidden run's dumps go to `automation\out\crash` (collected with the run, the real mod folder unchanged). Lines: `[crash] minidumps on: ...`, `[crash] minidump written: crash\<name> (<KB> KB): <what>`, `[crash] minidump NOT written: <why>`.
* **Debug action Crash test** (`action crash_test <op>`, Dev tab; docs/debug-actions.md): 0 status; 1 the next per-frame tick faults (a null write inside the tick's guard: the emergency stop path); 2 a test minidump (`-test.dmp`, no exception; at most 3 a run). 1 and 2: hidden runs, or dev tools on a sandboxed save only.
* **Collecting**: the launcher's Tools > Collect logs, `StrandedTogether.exe --collect-logs`, or `stranded_together\Collect-Logs.bat` when the launcher does not start (docs/launcher.md "Collect logs"). The launcher's crash card after a new (non-test, non-empty) dump or a newer error.txt; no message in the game (native-UI rule).
* **Hidden proof**: `two-games-crash-test` (`20261206-180202-two-games-crash-test` PASS).
* **Debug action Steam selftest** (`action steam_selftest <op>`, Dev tab; docs/debug-actions.md): 0 the last verdict; 1 the one-PC proofs of the Steam path on their own thread (in a UDP game too). Hidden runs, or dev tools on a sandboxed save only. See "Steam networking (round 49 ...)".

## 8. Hidden tests (tools/testenv/scenarios)

All with `Start-TestRun.ps1 -Scenario <name> -SeedSaves complete-100 -GuestSeed profile-only` (the guest's scratch has
no slot; the host's has the 100% save; the `launcher` scenarios without `-GuestSeed`: the launcher's local-guest folder
is profile-only already), foreground, one at a time:

| Scenario | Proves |
|---|---|
| `two-games-hostsave-title` | the guest's title in the game's own menu, never the ImGui panel (`T0-guest-boot` black, `nolog [overlay] co-op waiting screen shown`), the boot logos skipped: only the label and Quit Game (`T1`), DOWN selects Quit Game (`T2`), A on the label ignored (no dialog, no gate block), a 12 s link loss ("Reconnecting to the host...", `T3b`), the transfer's percentage (`T4`) and "Loading the host's save..." (`T5`), then the world; the host's title the game's own (`T1-host-title`) |
| `two-games-launcher-local-title` | the same on the launcher's own Local test files (`launcherini local-test`, no `-GuestSeed`): the session ON from the launcher's `host_save=1`; the guest filmed from its first frame (`L0-guest-boot-00..07`, ~0.7 s apart, pad A / START between them: black, then the title, never the panel), the boot logos skipped, the title page's first frame (`L0-guest-title-first`), the native label and Quit Game (`L1`), A on the label ignored (`L1b`), no world, no player and no gate block before the host's Continue, transfer (`L2`), "Loading" (`L3`), the load 3 s after the page (`the title is ready for the load (the game's own title page is up)`), world (`L4`); the host's title and logos unchanged (no `[title]` line) |
| `two-games-hostsave-title-fallback` | `@guest ini coop_test_title_off=1` (hidden runs only): the native title not installed, so the old full-screen panel from the start with its reason line (`FB1-guest-panel`), the logos play, the load by the time rule (`the title is ready for the load (the time rule)`), the world |
| `two-games-hostsave-continue` | the guest's native title; A on the label ignored; with the game's own menu back for the test (`8 3`: every item and the "New Game" label restored, `02a`) the whole New Game path (OK, difficulty, OK, text size) ends at the gate (`gate: BLOCKED ... New Game`); the host's Continue over channel 4; the guest's title load from that state; both at the same spot (snapshots) |
| `two-games-hostsave-reload` | the host's in-world Load of autosave18 (`coop_session 5 4 18`) followed in the guest's world (manualsave6); then the host's QuitGame and the guest following it to the title (D1-4); its new title page (#2) hides CONTINUE / LOAD GAME although the guest now has manualsave5/6; A on the label ignored; Quit Game (DOWN, then `@guest quit pad`) ends the guest's game with exit code 0 |
| `two-games-hostsave-retry` | the -2 Retry request (`coop_session 7 2`: no checkpoint exists in a freshly loaded world, see 9), the approx newest-autosave offer, the guest's in-world load |
| `two-games-newgame-together` | GitHub issue #3: the host's New Game invites the guest; her own dialog opens and she walks it (`@guest ini newgame_together_auto=0` since GitHub issue #5: the v1.0.2 page path); both prompts (HDR held 3 s, SDR by `coop_session 10 1`); the host's birthday held 10 s with no cutscene (`03-host-held`); hers released both; both openings start; no partner body while apart; autosave18 standing in for the first save: FIRST_SAVE, the OFFER, her write, the gate holding it in her opening |
| `two-games-newgame-together-launcher` | the same on the launcher's own Local test ini (the keys' defaults, but `newgame_together_auto=0` for the guest) |
| `two-games-newgame-together-auto` | GitHub issue #5 on the launcher's Local test ini: the host Hard, the guest Very Easy; her label follows his pages (starting, difficulty, back out, confirm with Hard, text size); his INVITE starts her world with Hard, no dialog and no pages, her text size kept; settings_match "the same"; the prompts, the birthday hold and both openings as above |
| `two-games-hostsave-newgame` | the host's New Game (one DOWN, OK, difficulty, OK, text size), the guest's "you join at their first save" state for 35 s, then autosave18 standing in for the first save (`coop_session 9 4 18`): offered (reason 2) and loaded at the guest's title |
| `two-games-hostsave-linkloss` | a 20 s outage (banner, no reload), then a 75 s outage (back to the waiting screen after 60 s, the newest save on return) |
| `two-games-hostsave-late` | the host in the world before the link exists; the stale Continue offer cancelled; late join with the newest save; the teleport offer accepted |
| `two-games-hostsave-version` | `@guest ini coop_test_build=...`: both sides report the difference (the guest's title label, the host's banner with both builds; the guest's builds in its log), RESULT version, nothing written |
| `two-games-story-follow` (`-SeedSaves story-pack`) | round 32 D: the fake story change and the sandbox `story_save 1`: the reason 6 offer `load #2, world #1`, STORY before it, the guest's gate (clear for 3 s), the load, `in the host's world #1 again (save #2)`, verified, the teleport; no `a new world` on the host |
| `two-games-story-follow-gate` (`-SeedSaves story-pack`) | round 32 D: the guest's cuff menu (the pad's START) open when the save arrives: `story follow waits (HandcuffDevice\|PauseMenu\|SystemPause)`, nothing loaded for 10 s, the menu closed (A for the OK of a notice over the map, then START), `clear again`, the load after 3 s clear (not the wait cap), verified |
| `two-games-story-cap` (`-SeedSaves story-pack`) | round 39 G43: `story_follow_wait_s=10`, her cuff map open when the save arrives: `past the 10 s wait cap, but a load never cuts into HandcuffDevice`, nothing loaded for 20 s more, the map closed: `clear again`, the 10 s countdown and its banner, the load 10 s later `(the wait cap and its 10 s countdown; still clear)`, verified |
| `two-games-guest-gameover` (launcher ini) | round 38 G32: her Retry right after a fresh load (`coop_session 7 2` on the guest: the host's save she is in loads instead, teleport); a real Game Over (`dev_gameover`), pad A on its screen: the Load page's request redirected to the host's save that waited for her, teleport, no stuck screen |
| `two-games-road-devote` (`-SeedSaves story-pack`, launcher ini) | round 45 G80 phase B: her dev devote of metals at the nearest unfinished auto-paver goes to the host as a road spend; his paver gets it (AddOthers) and he pays it from his carried metals once; a resend is seen before; a refused devote changes nothing in his world and posts her native line; after his save and her follow load her paver equals his |
| `two-games-road-follow` (`-SeedSaves story-pack`, launcher ini) | round 44 G80 + G81: both games' road and sign censuses (`world_sync 18 -1`, `19 1`); the host's dev road completion (`world_sync 20 0`) arms a normal story follow and the follow save (`road completed (auto-paver id N ...): story follow armed; follow save: ...`); she follows and her road census reads complete; 0 game-server writes |
| `guest-refuse-unredirected` | the supervisor's `guest unredirected` directive: the guest's session.ini has `host_save=1` and no redirect; exit `0x53540006` and `sandbox-refused.txt` within 15 s (summary `guest_refused_as_expected`) |

Checks on every run (supervisor): real tree unchanged, 0 cloud uploads, restore complete; the guest's scratch diff
should hold only `incoming\`, `manualsave5/6`, its own autosaves and `profile.dat`.

## 9. Hidden runs (2026-11-19) and what is not verified

**2026-11-20, the guest's title screen** (all `pass`: game and guest exit 0, real saves unchanged, restored, 0 cloud
uploads, no violation):

| Run | Scenario | Result |
|---|---|---|
| 20261120-031041 | two-games-hostsave-title | first build: label, items hidden, A ignored, transfer, load, world |
| 20261120-031529 | two-games-hostsave-reload | title page #2 after QuitGame (CONTINUE / LOAD GAME stay hidden with manualsave5/6), A ignored, Quit Game: guest exit 0 about 4 s after A |
| 20261120-031830 | two-games-hostsave-version | the label "Game versions differ: update both games", the banner with both builds |
| 20261120-032248 | two-games-hostsave-title | + "Reconnecting to the host..." during a 12 s link loss, "Waiting for ..." again after it |
| 20261120-032439 | two-games-hostsave-continue | found: after `8 3` the restored NEW GAME label was empty (the saved label had been taken before the game wrote its own); fixed with the title state's `+0x81` (the game rewrites its labels) |
| 20261120-032712 | two-games-hostsave-continue | final build: the restore shows every item and "New Game" (`02a`), the New Game path ends at the gate, Continue, world |
| 20261120-032917 | two-games-launcher-local-title | final build, on the launcher's Local test files (`host_save=1`, `second_instance=1`, `my_character=fragile_suit`): native title, transfer, "Loading" straight after the transfer, world |

**2026-11-20 (later), native only** (all `pass`: game and guest exit 0, real saves unchanged, restored, 0 cloud
uploads, no violation):

| Run | Scenario | Result |
|---|---|---|
| 20261120-095126 | two-games-launcher-local-title | the launcher's Local test files: guest black from its first frame (no panel), logos skipped at 6.06 s, title page 6.14 s, "Waiting for the host to start the game" 6.19 s; pad A / START during the boot and A on the label: nothing; transfer, load 0.0 s after the save was written (the page had been up for 13 s), world |
| 20261120-095318 | two-games-hostsave-title | title page 5.86 s; label, Quit Game, A ignored, Reconnecting, transfer, load, world; no panel |
| 20261120-095458 | two-games-hostsave-continue | no panel; A ignored; `8 3`: the New Game path ends at the gate (`gate: BLOCKED ... New Game`); Continue; load; same spot |
| 20261120-095720 | two-games-hostsave-title-fallback | `coop_test_title_off=1`: the panel with the reason line, the logos play, the load by the time rule (31.4 s), world, the panel hidden |
| 20261120-095852 | two-games-hostsave-reload | title page #1 at 5.6 s; in-world reload; QuitGame back to the title (page #2, the label) |
| 20261120-100132 | two-games-hostsave-late | late join: the save written at 64.7 s, the load at once (the page up since 5.8 s), world |
| 20261120-100337 | two-games-launcher-local-test | regression on the Local test files: no panel (W1 the native title), transfer, vehicles, riding accepted |

Not verified for the title: a real mouse on the menu (the handlers are the same for a click); a non-English game
language (the label is our English text; the restored labels are the game's own); a host name other than "the host"
(the partner's name arrives with the pose frames, which the host sends only in the world, so at the title the label
says "the host"); the emergency stop's restore (the `8 3` restore uses the same path); a game notice (offline mode)
over the native title (none appeared in these runs).

All with `-SeedSaves complete-100 -GuestSeed profile-only` (the refusal without `-GuestSeed`), foreground, one at a time.
Every run: result pass, both games exit 0 (the refused guest: 0x53540006), real tree unchanged, restored, no violation,
0 cloud uploads; the host's scratch changed only by the game (profile.dat; its own autosave4 in the link-loss run); the
guest's scratch only by manualsave5/6, its own autosave0 and profile.dat (plus the empty slot folders the game creates).

| Scenario | Final run | Transfer | Position (host / guest snapshot) |
|---|---|---|---|
| continue | `20261119-081556` | 1,762,768 B in 4.2 s (408 KB/s, burst), RESULT 14.0 s after the offer; gate blocks 1 (New Game) | equal (-1100.18, 273.92, 352.49) |
| reload | `20261119-072416` | #1 439 KB/s; #2 (autosave18, in the world) 1,778,586 B in 4.2 s, RESULT 10.6 s; gate blocks 1 (Continue); QuitGame reached the title in 0.6 s | equal after both loads |
| retry | `20261119-073512` | autosave1 (approx) 1,767,433 B, RESULT 10.7 s | the host does not move (no checkpoint), the guest at autosave1: 2.2 m apart |
| newgame | `20261119-074529` | autosave18 as the first save, 191 KB/s (the host is "in the world" in the intro: no burst), RESULT 18.6 s | the guest at autosave18; the host in the intro |
| linkloss | `20261119-081221` | 20 s: banner, link back, no reload; 75 s: QuitGame after 60 s (title in 0.6 s), then late join of autosave4 (written by the host's game in the run), 191 KB/s | 0.64 m (the host moved after its autosave; teleport offered) |
| late | `20261119-080310` | the stale Continue offer cancelled on reconnect; manualsave0 for late join, 192 KB/s; teleport accepted | equal after the teleport |
| version | `20261119-080515` | RESULT version, 0 bytes sent, nothing written; both screens show the two builds | - |
| guest-refuse-unredirected | `20261119-080645` | the guest exits 0x53540006 after 0.09 s; `sandbox-refused.txt` names host_save | - |

Not-M1 regressions on the same build: `two-games-vehicle-state` (`20261119-080713`), `two-games` (`20261119-080949`),
`sandbox-alive -SandboxSession` (`20261119-081108`, ended by the supervisor as designed): pass.

**After the review fixes** (the account the game runs as, the current world's newest save, one load at a time, the
receiver's new link session, the title-ready wait, the offer after the title load returns, the reader's `.dattemp`
rule, the load calls required, the emergency stop, the BOM; same flags, foreground, one at a time), every run pass,
exit 0 / 0 (the refused guest 0x53540006), saves unchanged, restored, no violation, 0 cloud uploads:

| Scenario | Run | What the fixes changed in it |
|---|---|---|
| guest-refuse-unredirected | `20261119-085010` | as before (exit 0x53540006 after 0.09 s) |
| continue | `20261119-085035` | `the game runs as Steam account N` on both (transport udp); equal snapshots |
| late | `20261119-085258` | late join: `nothing written since this world's load: its own slot, manualsave0`; equal after the teleport |
| retry | `20261119-085501` | the approx offer is the world's own slot (manualsave0), not an older autosave: host and guest now at the same spot |
| linkloss | `20261119-085659` | rejoin: `the newest save of this world is autosave4`; title load 22 s after QuitGame reached the title |
| reload | `20261119-090027` | as before |
| newgame | `20261119-090241` | the baseline from the game's own account folder |
| version | `20261119-090457` | as before |
| two-games (old mode) | `20261119-090615` | regression: pass |

**Bugs the runs found (fixed):**

* A profile-only guest's title has NEW GAME selected; A opens "Starting a new game ... overwriting" with **Cancel**
  selected, then a difficulty page, a second confirmation (Cancel selected) and Change Text Size before the start flow
  (runs 20261119-071338, -071826). The old scenario's presses never reached the gate. The scenarios now walk it.
* The game writes its own saves with leftovers after the NUL of each size field: every in-session autosave of the host
  failed `ValidateCheckpoint` (`bad_size_field`), so a late join or a rejoin after a lost link offered nothing (run
  20261119-074751). Fixed in `SizeField`; unit test added.
* A link back after an outage keeps its link session: the coop layer never saw a new session, so the stale Continue
  offer went to a late guest (run 20261119-080005). Fixed (section 5).
* A newest save that cannot be read is now skipped for the next newest.
* Testenv: the guest's scratch diff used the host's "before" manifest (a profile-only guest showed every stripped slot as
  removed); the supervisor now writes `saves-guest-scratch-before.txt`.

**Infeasible in a hidden run, and what is proven instead:**

* **Retry with a real checkpoint.** Every load request except (-2, reason 5) clears the checkpoint record
  (0x14362D750: `memset(session+0x2A0+0xC8, 0, 0x200)`), so a freshly loaded world has none until play passes a
  checkpoint; runs 20261119-072858 and -073105 polled 0x14362B4A0 for over 3 minutes (standing and walking): absent.
  0x14362D750 with (-2, 5) checks 0x14362B4A0 itself and returns without acting, so `7 2` is safe: it proves the
  detection (`host: Retry ... -> the newest autosave`), the approx offer and the guest's in-world load; the host stays
  where it is. Where a real retry puts the host (versus the newest autosave) is still unmeasured.
* **A New Game's first save.** The intro stops at HDR Settings (START / A did not pass it in 150 s, run
  20261119-074037; since GitHub issue #3 a 3 s pad A hold passes it, the SDR page after it needs `coop_session 10 1`) and its
  opening runs far longer than a run. Proven instead: the New Game detection, the "you join at
  their first save" state on both screens, the baseline, and the poll -> offer -> guest load path with an existing slot
  standing in (`9 4 18`).

**Still not verified:** the virtual-pad fallback (every byte check passed, so it never ran); a host read colliding with
the game's own rename of the same slot (the game's MoveFileExW fails while our handle is open, proven on scratch files;
the reader now skips a slot with a `checkpoint.dattemp` and holds its handle only for one read, but a save that starts
during those milliseconds can still lose its rename; no collision seen); the title-ready wait is time, not a signal
from the game (a guest whose title takes longer than ~30 s to come up, or a notice left open, is not covered); an
emergency stop and the several-accounts refusal (unit logic only, no hidden run makes the tick fault or seeds two
accounts); the guest's online features (D1-8); the host's real Retry spawn versus the newest autosave; a real New
Game's first autosave. Leave closes the game with WM_CLOSE. (Before 2026-11-20, behind the full-screen panel, A on
CONTINUE, a guest back at its title with manualsave5/6, was refused by the gate and the title stayed black behind the
panel, run 20261119-072416; the native title now hides CONTINUE and ignores A.) The waiting screen's host line ("The host is in the game") is the last state
heard while the link is down.
