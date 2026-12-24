# Features in detail

The per-feature notes that were in the README up to v0.51.0, moved here in round 49 (M15 G135) when the README became a
short player page. They are kept as written then (round numbers included); the README lists what is synced in short,
[coop-session.md](coop-session.md) is the reference for the session itself and [development.md](development.md) holds the
developer material.

## Together in one world: every synced feature

- Two players connect over Steam (Steam Networking Messages, relayed, no port forwarding)
  with a join code `DST1-XXXXX-XXXXX-XXXXX-XXXXX-CC@<host SteamID64>`.
- **More than two players** (v1.5.0; two is the default, eight the most): Play > Host, "Players". Every guest joins with the same code. Five and
  more are marked experimental and need a fast upload on the host's side. The first guest to join has everything two players have.
  *Every guest* gets the host's save, story, sections, cutscenes, weather and clock; shares structures (the host pays) and
  enemies (hits count); sees the shared vehicles move with their drivers; and sees every other player's body, name and outfit,
  with a backpack and cargo on the two nearest. Nobody can walk through anybody.
  *Only the host and the first guest:* driving and riding, BTs and bosses, order cargo and deliveries, handing things over, friendly
  fire, and hearing each other's character (voice lines and sounds). A later guest fights BTs of her own, a
  package she picks up is only in her copy of the world, and the MULEs notice only the host and the first guest.
  Tried with three real games on one PC, and with eight players as two real games and six simulated guests that only stand or walk: the
  host's game stayed as fast (one frame 13.0 ms with one friend, 13.8 ms with six more) and sent about 960 KB/s (8 Mbit/s).
  Not tried: more than three real games, and more than two players over Steam. See
  [coop-session.md](coop-session.md) "More than two players".
- **Split screen** (v1.5.0): two players on one PC, Play > Split screen. Side by side, top and bottom, or a monitor each. Player 1
  plays the real save (a backup is made first), player 2 is a guest without a save, so one copy of the game is enough. In a story
  cutscene both are in, player 1's picture fills the whole screen; afterwards both halves are back. The game runs twice: a graphics
  card with 8 GB is less than two games use. Not tried yet with two real controllers. See [launcher.md](launcher.md) "Split screen".
- **Fun modes** (v1.5.0, all off by default): the launcher's Fun page. The host decides, everyone in the game gets them.
  *REALLY STRANDED TOGETHER* ties two or three players with an orange rope: they pull each other, stand firm with both triggers, hang
  when they fall over an edge and haul each other up. Three make a chain in the order they joined; with four or more the rope stays off.
  *BONK:* your punch knocks a friend flat. *OVERCAFFEINATED / MOLASSES:* the world runs too fast or too slow. *SHARED PAIN:* when one gets hurt, everyone does, but a share never kills. *MOON BOOTS:* you fall slowly
  and landing no longer hurts. See [coop-session.md](coop-session.md) "Fun modes".
- New, not yet tested between two PCs: friendly visits. Play > Host "Allow friendly visitors" (off by default) takes one
  random Stranded Together visitor into your world with no prompt for the visit length (20 minutes by default) while no
  friend is linked; Play > Join "Visit someone" finds such a host at the episode you choose or earlier (you must choose
  it first: the launcher cannot read your own episode, so no host further on spoils your story). While a visitor is in your
  world, your friend's code does not work until the visit ends. The visitor
  loads the host's fresh autosave, appears next to the host and goes back to the title at the end, with a thank-you like
  from the host. A visitor can't hurt the host, take apart the host's structures, spend the host's materials, drive the
  host's vehicles or pull anyone into a cutscene; the host's game refuses all of it, whatever the visitor's game sends. A
  block list (and Steam's own blocks) keeps players out. Tested on one PC; matchmaking between two real Steam accounts is
  not proven yet. See [coop-session.md](coop-session.md) "Friendly visits".
- Each player sees the other in their world, moved to the partner's position and facing
  at 30 Hz with 100 ms interpolation.
- **Experimental:** the partner is a solid character that copies the other player's real
  animation (walking, running, stopping). **Who you play as:** each player, host or guest, picks any of 80 characters
  (the launcher's **Your character**: Recommended Sam, Fragile in her porter suit and the Porter, then **All characters
  (experimental)**: every story character and NPC in every outfit, e.g. Cliff's uniforms, Higgs, Amelie, Bridget,
  soldiers, Demens, preppers; by default the host is Sam and the guest Fragile), and both may pick the same one. Cutscenes always show Sam on both screens. A
  partner shown as Sam wears the other player's own suit and colour (porter, silver or gold), and since GitHub
  issue #6 his starting suit (the prologue and Episode 1 outfit) too. In the starting suit the guest's Fragile wears a
  light grey on both screens; once Sam wears the porter suit she follows his colour (or the colour the guest picked).
  A raised hood is always tinted, also when the other player's Sam is not in the porter suit (silver and gold then show as
  light grey and mustard).
  A player who is not Sam appears as their character on their own screen too. If the real character cannot be shown, the partner appears as a hologram
  instead. See [real-partner-body.md](real-partner-body.md).
  Using a terminal, postbox, MULE post, locker or the cargo menu no longer turns the other player into the hologram for the
  rest of the session; while one player is at a terminal the other still sees them standing there, and their body comes back
  about a second after the menu closes (round 17, `body_ui_hold`; tested with a structure's UI and a test trigger that forces
  the timing, not yet with a real postbox; real-partner-body.md section 56).
- The partner's name floats above their head (your co-op name, or your Steam name), in the
  game's own menu font, read from your installed game (Segoe UI for characters it lacks).
- Players cannot walk through each other: on foot, your partner's body stops you like
  another character does. You cannot climb onto your partner.
- The other player's movement stays smooth at high frame rates: both bodies get a new pose
  every frame (tested up to about 113 fps).
- **Experimental:** what each player carries shows on their character on the other screen:
  the backpack with its bag, rain cover and pouches, stowed weapons, shoulder shields, hanging
  boots, delivery cases, the Bridges cap, the BB pod (a stand-in model) and Sam's exoskeleton
  parts (on a Sam body; the skeleton stays on the body while running, on both screens:
  session.ini `exo_track`, default 15), in the colours the owner sees (a gold or silver cap, the backpack's
  paint); the backpack frame extends with the load as on the owner's screen. A partner shown as
  Sam has the other player's own hair and head (cap hair, the metal face lines).
  When you appear as another character, your own real gear, cap, glasses, equipped boots and
  weapons show on you, fitted to your character's body (the cap and glasses placed for
  Fragile's head; on a character with its own helmet or cap, such as the Porter or the soldiers, Sam's cap and glasses
  are hidden on both screens). Sam's raised rain hood shows only on a character in a porter suit (Sam, Fragile in her
  porter suit, the Porter, Higgs in his porter disguise); every other character keeps the rest of the gear and wears
  Sam's cap in the rain instead (GitHub issue #34, session.ini `hood_suit_only`, default 1), and the cargo menu (Manage Cargo) shows your character instead of Sam. Fragile
  keeps her own boots on both screens, painted with your boots pictures of the equipped boot type
  (or, with Tools > Fragile's textures > "Sam's boots on her feet", Sam's real boots over hers).
  GitHub issue #29: as the guest of a host-held save, your own cosmetics (glasses and cap colours, the glasses, cap or hat
  you wear, and the suit colour) come back a few seconds after every load of the host's save, whatever character you
  play, on your screen and the host's (coop-session.md "Her own cosmetics across loads"; session.ini `guest_cosmetics`).
  Round 50: your state as the guest is kept on the host's PC (one file per host and guest, never in a save): your look, your
  gear and pack, suit battery, health, stamina, BB stress, boots' wear and where you stood come back when you join that host
  again, even after restarting your game; on an earlier save of his only the gear that save has unlocked comes back and the
  rest waits for a later save (coop-session.md "The guest's saved state"; session.ini `guest_state`, `guest_state_pos`).
  Your spot comes back only on the same save point (same area, near the host, no order completed since you left).
  r15: your backpack customization as the guest (the paint, the patches, the pouches and chargers where you put them, the
  hanging figure, the rain cover) is kept the same way and put back after every load of the host's save; on an earlier save
  only what that save has unlocked goes on, the rest waits. A guest who never changed the pack keeps the host's save's pack
  (session.ini `guest_state_backpack`, default on; coop-session.md "The guest's saved state").
  A silver or gold suit colour is not yet hidden on an earlier save. Changing the pack in the real backpack menu was not tested
  in our runs yet (the tests used the same save path from a debug action).
- **Experimental:** weapons in hand show on the other screen: the assault rifle, handgun,
  shotgun, multi rod and the grenades (as the game's cutscene models, in their own colours).
- **Experimental (round 6):** whatever else is in a player's hand shows in that hand on the other screen too: the
  ladder (folded, and unfolded over the shoulder while aiming it), the PCC, the climbing anchor, the container repair
  spray and any other tool or weapon, drawn from the item's own model (real-partner-body.md section 31;
  session.ini `held_items`, default 2).
- **Experimental:** the weapon cases and folding ladders a player carries show on the other screen, on the hips and,
  since round 20, stacked on the backpack too (session.ini `waist_cargo` and `cargo_cases_any_slot`, both default on);
  not yet on the arms or in the hands.
- **Experimental (round 20):** when Fragile wears Sam's BB pod, backpack or hip gear, the porter suit's own straps and
  mounts now hold them to her body on both screens: the pod sits on its chest mount with its pipe, and her backpack has
  its shoulder straps and hip belt on the other player's screen (on her own screen the game draws its own belt). Before,
  the pod and the frame hung next to her with nothing joining them (session.ini `exo_rig`, default on).
- **Experimental (round 20):** Fragile's raised porter hood and her Bridges cap say **FRAGILE express** instead of
  BRIDGES, on both screens. Each PC makes the picture from its own copy of the game (nothing is downloaded or sent); the
  host's Sam keeps BRIDGES, and silver or gold caps keep it too (session.ini `fragile_logo`, default on). Each PC needs its
  own extracted textures for this: if only one of you has them, only that screen shows the logo, and a guest without them
  cannot turn it off on the host's screen.
- **Experimental:** structures either player builds with the PCC (postboxes, watchtowers, generators, shelters,
  bridges, ...) appear in both worlds with the build-up on both screens, a dismantle removes them from both, and they
  stay in the host's save (world-sync.md; on with **Host holds the save**, Debug option **Share structures,
  ladders, ropes and ziplines**). Both players can pay materials into the same structure (upgrades, repairs) from their own
  inventories toward one shared total, and the level-up plays on both screens. Ladders and climbing ropes either player
  places appear in both worlds, both players can climb them, and collapsing / recovering one removes it from both
  worlds (the item goes back to whoever picked it up). Ziplines either player builds appear in both worlds, connect to
  the same ziplines in both, can be upgraded by either player and stay in the host's save. Nothing the mod creates is
  sent to the game's online servers.
- **Experimental:** vehicles are shared (with **Host holds the save**, the default): every
  vehicle is **one real vehicle**, the same one on both screens, never a copy and never a
  hologram. Each of you can summon your own (the guest's summons come from the host's garage
  stock); when your partner drives, the vehicle drives in your world too, with them seated in
  it, and when they park it, it stands there for you as well. One driver at a time: while
  your partner drives a vehicle you cannot get in (if you both press X at once, the host
  gets it). The driver's game decides the damage; the other world copies it. Cargo your
  partner put on the vehicle shows on it (cannot be picked up yet). Online vehicles of other
  players are hidden during co-op. Without **Host holds the save** you see a solid copy of
  your partner's trike or truck (no roadster, no hologram).
- **Experimental:** riding together (with the shared vehicles): walk up to the vehicle your
  partner drives; the game's own **Use Vehicle** is available on it while it stands still.
  Press it (F on the keyboard, X / Square on the pad) to ride along in the passenger seat
  (the trike: on the pillion behind the driver). Press X / F again to get off (below walking
  pace; at speed you get off as soon as it slows down, a second press jumps off). If this
  game build differs, a short line in the game's info log says so and you hold X / F beside the passenger door
  instead. You are put off by yourself if the
  link drops, the driver gets off, the vehicle crashes, flips or breaks, or the game needs
  your Sam (a cutscene, a load). While you ride you can look around but not move or act;
  you sit in your partner's driving pose (hands on a wheel that is not there).
  Round 31: the truck side spots of round 30 are gone; you ride in the passenger seat only.
  No banner tells either player that someone is riding any more.
  Round 50 (r14): while you ride as the passenger your own backpack and cargo stack are hidden (both screens) and the
  cargo menu refuses moves to the ground, onto the vehicle or off it (one line in the game's info log: "Co-op: you cannot
  handle cargo while riding as a passenger. Nothing was moved."); the driver's own pack in the vehicle's passenger-seat
  slot no longer counts as vehicle cargo (`ride_pass_pack`, `ride_cargo_guard`, `vehicle_cargo_seat`: all three on by default). Not yet blocked: the quick grab / throw /
  put-down buttons outside the menu (on a pad the mod cannot mask, such as a DualSense or Steam Input).
- **Floating carriers** (with **Host holds the save**): a carrier one of you pulls moves in both worlds; whoever pulls it
  owns it. A guard keeps the other player from taking it: a carrier stored as cargo on one side (on a back, in a
  garage or a vehicle) is never moved on that side, the guest cannot claim a carrier the host has stored, and putting a carrier
  away or losing it hands it straight back (`carrier_guard`, on by default). Sledding: each of you can ride a carrier down a slope
  as in the base game. The other sees the carrier move only when it was already out in the save you both loaded: **a carrier
  taken out during the session (off your back, out of a garage, newly built) is not shown to the other player yet, in either
  direction.** **Off by default:** your partner's body sitting on the carrier (`carrier_ride`): it works for the rider's partner
  to watch, but after it the watcher's own carriers stop sliding, so it stays off.
- **Experimental:** your partner's vehicle hits you like an enemy MULE truck: drive into
  your partner above about 15 km/h and they are knocked down and hurt on their screen (the
  game's own hit; you see them fall on yours). It never kills at once, however fast. A
  passenger thrown off in a crash is knocked down the same way. The truck hits only you in
  your world (not the NPCs or the cargo lying around you); the trike and the roadster use the
  game's own hit area. Vehicles bump into each other on both screens. Turn it off for
  yourself on the launcher's Debug page: **Partner's vehicles can knock me down** (each
  player decides for their own Sam).
- **Experimental:** your partner's gunfire: every bullet their gun fires appears on your
  screen from their body's gun, with the game's own muzzle flash, tracer and impacts. It is
  visual only: their bullets do nothing in your world (your vehicles, cargo, structures
  and enemies take no damage from them; you only when the host turned on **Friendly fire**). Your enemies do not react to being hit, but the
  noise of the impacts can still alert them: when your partner shoots up a camp, your own
  copy of that camp may wake up and come at you. Grenades, bolas and launchers are not shown
  yet. The gunshot sound plays at the replay; with **Hear your partner's footsteps and
  sounds** on, the game may also play your partner's own gunshot. Turn it off for your own
  screen on the launcher's Debug page: **Show my partner's gunfire**.
- **Friendly fire** (the host's choice, off by default): on Play > Host or the Local test card
  the host ticks **Friendly fire**, and for that session both players can hurt each other at
  full damage: gunfire, punches, kicks, tackles, swung or thrown cargo and grenade blasts. A
  player can die (the guest reloads and comes back beside the host; the host dies as in the
  game). The guest's game follows the host's setting and says so in the game's own info log.
  Non-lethal rounds and punches take stamina like a MULE's do. Vehicles keep their own
  setting (**Partner's vehicles can knock me down**). Proven in hidden runs: gunfire both ways
  (again since round 13: a partner drawn as Fragile, the porter or another character used to let
  your rounds fly past her; now they go where your reticle is on her. Many rounds that reach a partner
  carrying cargo hit the cargo she carries, as any bullet does in the game, and take none of her
  stamina: in this round's runs 0 to 4 of the 7 to 12 host rounds that reached the guest hit her herself) and real punches both ways; tackles, kicks, cargo and grenade blasts use the same relay but
  were not run. One rule for both: while it is on, the partner's gunfire is shown and can hit
  you even with **Show my partner's gunfire** off.
- **Experimental:** shared enemies (when the host holds the save): the host's MULEs are the
  real ones. Near the guest, her own MULEs stand where the host's are and move like them, and
  when the host's MULEs fire at the host, the guest sees those shots too (muzzle flash and
  tracer from her copy of the MULE). The guest's hits count: when she shoots one of those
  MULEs with non-lethal rounds, her hit is sent to the host and the host's game applies it to
  its own MULE with the game's own damage, so the MULE flinches and faints on both screens
  (tested; falling asleep is coded but not yet tested in co-op) and lies where it fell on both
  for the 6 MULEs nearest to her (a farther one she downs is placed but not posed: it may stand
  on her screen). A takedown counts as the host's, in the host's save. Her lethal rounds kill
  too (the default since 2026-12-06; tested with test hits, not yet with a real lethal weapon):
  the host's MULE dies in his world and its corpse lies on both screens, and a MULE she runs
  herself that she kills is dead on the host too when it goes back to him (session.ini
  `enemy_hits_lethal=0` refuses them again). On her screen the MULE's reaction comes from
  the host's frames a fraction of a second later; its pain voice, her own copy's hit reaction
  and her HUD's markers for a downed MULE are not shown, and grenades, bolas, melee and truck
  rams are untested. Tying a MULE up with the strand is now passed on as a tie-up, not a
  knock-out, in both directions: the game that runs the MULE ties it up, and it lies tied up on
  both screens (new in round 23; tested with a test action, not yet with a real strand; the
  host's game may let it get up again after about 20 seconds). A MULE that goes down stops
  shooting on the other screen at once. Fights near the guest run in her own game (new in round 21):
  when she is nearer to a MULE camp than the host, the whole camp is handed to her game, so
  its MULEs see her, chase her, shoot at her and steal from her exactly as they do to the host,
  and her hits on them are her own game's. On the host's screen those MULEs follow her game's
  moves and their rounds are replayed. When the fight is over and she walks away (or the host
  comes nearer), the camp goes back to the host. A MULE she knocked out, put to sleep or tied
  up is then down the same way on his screen (tested with a knock-out). A MULE she killed is
  only knocked out on his screen, so it gets up again there later while it stays dead in her
  world. His hits on her MULEs are passed on to her game, so the MULE turns on him there
  (tested with his rifle); his melee is untested. When the
  host's game saves while one of her fights is loaded near him, every fight Fragile runs in
  her game is handed back to the host's game:
  her enemies there freeze and copy the host's, which return to their posts on alert, and her
  game takes the camp back after 15 seconds if she is still nearer. Away from the camps her game
  runs, it is not the same for both players yet: a MULE she has not
  hit ignores her and goes only for the host. Once she hits one, it turns on her: on the
  host's screen it goes for her body, on hers her copy of it follows the host's frames, and
  its gunfire at her can reach her and hurt her, and its melee can now hurt her too (new in round 28:
  a stun baton swing, tested; kicks and pushes untested); its thrown spears and tackles cannot.
  The host's MULE rounds can also hurt the guest if they cross her, and the host's MULEs' melee
  strikes that reach her are passed on and hurt her (new in round 28; both players need this
  version); thrown spears, cargo theft and truck rams never reach her. A downed MULE that she walks
  away from stands up again in her world until she comes back (it then lies with the host's
  again). In her fist fights her Sam no longer walks into the host's MULE and out at its back
  or side: her copy of it now gives way to her body as a MULE does in the normal game (issue
  #30; her punches still count on the host as before). If the host goes far away (a teleport, or the game moving him after he faints), her
  copies of his MULEs are handed back to her own game within a few seconds instead of hanging
  frozen in the air; when he comes back they follow his again. When one player's Sam dies or
  goes to the Seam, the MULEs near the other player now stay where they are, frozen (a downed
  or tied-up one stays down), until that Sam is back, instead of all getting up and walking off
  (new in round 23; tested with a test trigger, not yet with a real death). Knocked-down MULEs no
  longer stand up on the guest's screen while either player has a menu open (a terminal, postbox, MULE post, locker, vehicle
  cargo, the cargo menu, the pause menu or the map) or just after it closes (round 17, `enemy_menu_keep`; tested with the
  cargo menu, not yet with a real postbox or vehicle cargo; enemy-sync.md section 43). MULE trucks are no
  longer dragged across the other screen: each game's MULEs drive their own truck, so a truck a
  MULE drives off can be in a different place on each screen. A MULE that gets into a vehicle is
  left to each game the same way. There is no launcher switch yet.
- New in round 28: when either player scans with the Odradek, the scan shows on both screens (both need this
  version). Round 50 (r14): a log-only watch of your own scan and of each scan button press that starts no scan
  (`odradek_scan_watch`, on by default), for the "guest's Odradek scan does not work" report. In the hidden tests the
  guest's real scan button worked every time, as Fragile and as Sam: the cause of the report is not found yet.
- New in round 49: enemy health is shared. A MULE's health, stamina and sleep read the same on both screens: when one
  of you hurts it, the other player's copy shows the same damage. A camp that changes hands keeps its damage instead of
  coming back fresh. Knock-outs still go across as before. Both need this version (`enemy_vitals=1`, on by default).
- **BT health is shared, and both players' damage counts (new in r20):** what either of you does to a normal BT is added up in both
  games, so it dies after your combined damage, in both. Before, only the lower health was copied across, so hits you both landed at the
  same time counted once, and damage was forgotten after a load or a lost connection. A BT your partner kills now also dies at once when
  you stand right next to it. The big catcher BTs: the Octopus (the one with tentacles) now shares its health as the Quad (the four-legged one) already did, when both
  of you have it in your world, and the guest's copy dies together with the host's instead of standing on and pulling the guest under.
  Both need this version. Not shared yet: the Whale, the Titan, a catcher only one of you has, and the tar hunters.
  `bt_damage=0`, `bt_kill_near=0`, `catcher_end=0` or `catcher_link_types=quad` in `session.ini` turn the parts off.
- New in round 31: the BTs are shared much more fully. The guest gets the host's weather; rain
  falls around a BT hunt on your partner, and you sink into its tar if you are inside it; a BT
  that notices your partner turns and stirs on your screen too; a voidout's blast shows in both games, with a
  white flash when you are near; a catcher's rise and fall are marked; a BT either of you kills dies the same way
  in both games; and when the host's BTs come back, the guest's do too. A guest playing her own save gets only the
  look of these (no weather, rain, tar or anything else that could change her save). Voidout craters and the
  tarred sky are not in this version. Both need this version.
- New in round 30: when BTs notice, hunt or catch your partner you see small markers on your screen (the BT, the
  tar around them, the catcher's health), and a BT either of you kills dies in both games. Both need this version.
- New in round 29: the partner's Odradek is shown on their left shoulder, and it opens, flaps, points and folds as
  theirs does (both need this version).
- New in round 28: the BTs compare their fields across both games; when the host's BTs reset, the guest's do too
  (only when Host holds the save), and when a BT senses one player, the other is told. Both need this version.
- Performance (round 17): hosting no longer stutters once a second (tested on the test PC, not yet on the reporter's; hosting
  with a partner still costs about 0.8 ms ten times a second for the gear read, see coop-session.md). The mod used to walk the game's whole actor list (about
  12,000 actors in every world) in a single frame several times a minute, and once a second on the host even with no guest
  joined; on a PC whose memory reads are slow that cost a dropped frame each time. Now the mod reads that list a slice per frame
  into one shared index (`actor_index`), skips the work nobody needs while you host alone (`perf_alone`: no enemy-target table,
  your gear read once a second instead of ten times), and writes its own cost to its log every minute (`perf_log`: the
  `[perf] machine:` and `[perf] 60 s:` lines; nothing on screen). A log from a stuttering game now shows which part of the mod
  (if any) took the time. All three are on by default.
- Not yet: the tools' effects (the PCC's and anchor's build holograms, the spray), the cuff device,
  the chiral cylinder, the exoskeleton on non-Sam characters,
  facial animation, the partner's gear sounds (footsteps, movement and
  rifle handling are heard, experimental), thrown grenades, bolas and launcher rounds, the game's own passenger animation, a vehicle
  camera for the passenger, shared cargo on vehicles, carts (and for the copies without Host holds the
  save: a roadster, the Kusanagi's own look, mud / snow, the light the lamps throw, damage),
  world/mission sync, and BTs that react to the partner (round 28 compares the BT field and passes on a BT reset and BT
  noticing).

## Download

Get `StrandedTogether-<version>.zip` from [Releases](https://github.com/TrollTaylor/stranded-together/releases). Everyone who plays together needs the **same version**.

The launcher updates itself: when a new version is out, Play shows **Update now**, which downloads it, checks it, installs it and restarts the launcher (not while the game runs). **About → Check for updates** looks again; the check when the launcher opens can be switched off there. The launcher's only network access is that check against this repository's releases and, on **Update now**, the download of the new zip.

## Install

1. In Steam, right-click DEATH STRANDING DIRECTOR'S CUT and choose **Manage → Browse local files**. This opens the game folder, the one with `ds.exe`.
2. Extract **everything** from `StrandedTogether-<version>.zip` into that folder: `StrandedTogether.exe`, `winhttp.dll` and the `stranded_together` folder.
3. Run **StrandedTogether.exe**.

The launcher checks that it sits next to `ds.exe` (otherwise it shows where Steam has the game, with **Open my game folder**), the game version, and that `winhttp.dll` is the one from the zip (`stranded_together\package.json`). Another program's `winhttp.dll` is reported and never replaced.

Starting the game from Steam on its own runs it unmodded: each start from the launcher writes a one-shot `stranded_together\session.ini` that the mod uses up.

## Play

1. **Host:** **Play → Host → Host game**. The game starts through Steam and a join code is copied to your clipboard; send it to your partner. **Your character** picks Sam (the default), Fragile (porter suit), the Porter or any other character for you; the host keeps every host job (the save, the story, the cutscene plans) whichever he plays.
2. **Join:** **Play → Join**, paste the code, **Join game**. You play **Fragile (porter suit)** by default; **Your character** also offers **Sam** and the **Porter**, and under **All characters (experimental)** every other character in every outfit (Die-Hardman, Cliff, Deadman, Higgs, Amelie, Bridget, soldiers and others). You may pick the same character as the host. The host sees you as that character when both games use the real character (Debug → Partner body), and on your own screen you appear as it too (Debug → See yourself as your character); after a load your own character appears about half a second after the world does, with Sam shown until then (GitHub #33). Your own character's body no longer pushes Sam: some cinematic bodies (Cliff in flashback, the security police variants 2-4) used to throw Sam into the air and over cliffs, again after every reload (round 13: their collision is now turned off; should a body still move Sam, it is turned off for the area and Sam is shown, with a line in the game's info log). Unless you play Sam, his voice (lines, grunts, breathing) is silenced on your own game (Debug → Mute Sam's voice when you are not Sam). Your partner hears nothing of Sam from a player who is not Sam, and you hear a Sam partner from his body (Debug → Hear your partner's voice). Each of you also hears the other's footsteps, movement and weapon sounds from their body (Debug → Hear your partner's footsteps and sounds; experimental), at the volume set by Debug → Partner sound volume. **Advanced** switches to LAN / VPN (UDP) and sets your name.
3. **Solo test:** **Play → Solo test** starts the game with an echo, a copy of you that replays your movement. No partner, no network.

Keep the launcher open to see the connection on **In game**; closing it is safe (a hidden helper tidies up after the game exits).

### One world: the host holds the save (new, experimental)

With **Debug → Host holds the save** (on by default, for the host; joining always plays on the host's save) there is one world, the host's. See [coop-session.md](coop-session.md).

- **Host:** you play on your own saves, exactly as in single player. Pick **Continue**, **Load** or **New Game** on your title screen as usual; your partner joins the world you start. Co-op progress is saved into **your own save** by the game itself. Before each co-op session the launcher copies your saves to `stranded_together\backups` (the newest 5 are kept; **Debug → Back up my saves before co-op**).
- **Guest:** your game never opens your own saves. It skips the boot logos and opens on the game's own title screen, whose menu has only **Waiting for <host> to start the game** and **Quit Game** from the moment it appears (GitHub issue #35: it no longer shows the normal New Game / Continue / Load options for the first few seconds; `guest_title_early=0` in the guest's `session.ini` brings back the old timing); that line follows the connection, the transfer ("Receiving <host>'s save: 45%") and the load. It cannot enter a world by itself, and it never has a save of its own: it plays only on the host's save, in a dummy folder wiped each session (your graphics and controls are kept), and its own saves are refused as in a flashback. When the host starts, the host's save comes over the connection and your game loads it: you appear where the host's Sam was when that save was made. **Quit Game** quits the game.
- **Cargo the guest drops, anywhere (r15; Discord "player 2 drops things but player one cant pick it up"):** every package the guest puts down is now a real package in the host's game, at any distance (before, only her kit gear and his own packages within 120 m of him; everything else stayed see-through). Materials keep her amount (never more than a full piece) and every package keeps its damage. A real throw and unloading from a vehicle use the same path but were not tested yet; cargo on a vehicle's bed or a floating carrier is not shared yet (planned for later). If the host already picked the same package up first, hers disappears and her screen says so. Story cargo (body bags, bombs, living cargo) stays the host's: her game will not let her pick it up and says so. A guest joining for the first time no longer starts with a copy of the host's backpack. `cargo_drop=0` in `session.ini` turns it off.
- **Cargo dropped from the cargo menu (new in r16; the user's report "if the guest drops cargo from the menu it doesnt let the host pick it up"):** a package either player puts down through the cargo menu (one item; "drop all" and drops from a case or an equipment slot use the same menu slot but were not tested yet) now counts as lying on the ground while the menu is still open. A guest's menu drop becomes a real package in the host's game, exactly like a hand drop, and the host can pick it up; a held lost package she puts down from the menu moves the host's package there instead of reappearing where it first lay. The host's menu drop shows up in her game at once. Opening the menu next to a shared package no longer makes the other game think it was picked up. `cargo_menu_ground=0` in `session.ini` turns it off. The real menu (driven by the pad) was not tested yet: the test calls the game's own menu functions directly.
- **No crash in the cargo menu next to a package the guest picked up (new in r20):** when the guest picks up a package that lies in both worlds, the host's own copy stays where it was, hidden, until the guest puts theirs down. If the host then opened a cargo menu within about 4 m of that hidden copy (a MULE postbox, a terminal or the normal cargo menu) and moved any item, the host's game crashed. Hidden copies now stay out of the menu. While the host's cargo menu is open, the hidden copy stays as it is: if the guest puts the package down, stores it or loses it meanwhile, that is carried out when the menu closes. `cargo_hold_menu=0` in `session.ini` turns it off. The normal cargo menu was tested with real button presses; a MULE postbox and a delivery terminal were not.
- **No crash on the host's results screen after the guest delivered a lost package (new in r23):** when the guest delivers a lost package that lies in both worlds, the host's game completes that delivery in the background. It left two leftovers behind, and one of the host's next results screens could crash the game, for one host again and again from the same save. The leftovers are not made any more, and a save that already holds a broken one should be cleaned up by itself the next time the game clears a finished order's route, normally at the end of a results screen (not tested with such a save). The host sees no results page for the guest's lost packages; the message and the Likes stay. The host needs the update.
- **A lost package next to the host's cargo menu stays one package (new in r22):** when the host opened a cargo menu within about 4 m of a lost package, or had it open while the guest picked that package up, both players could end up with a copy. Now the host's copy is kept hidden for the guest, as for any lost package she picks up. If the host takes the package in the open menu, it is theirs and the guest's copy goes. Order cargo and story cargo work as before. The host's game decides this, so the host needs the update. One case is left: the host takes the package in the menu while the guest already has it in a vehicle; then both keep one. The normal cargo menu was tested with real button presses; a MULE postbox and a delivery terminal were not.
- **MULEs and the guest's cargo (new in r21):** in a camp the host's game runs, the guest's copies of his MULEs stand frozen; in the one camp tested they never tried to take her cargo. A second lock against that (`mule_guard`, on by default) was switched off by mistake from v1.0.11 to v1.0.16; it works again, and it now says no only to those copies, so a camp's own cargo, MULE posts and cargo menus are never touched by it. When a camp is handed to the guest's game (above), its MULEs can steal from her as in the normal game. `mule_guard=0` in the guest's `session.ini` turns it off.
- **Cargo the guest drops (GitHub issue #36):** a package the guest puts down near the host is now a real package in his game too, and he picks it up with the normal "Carry on Back" prompt. If it was one of his (a package he handed her, or her copy of one lying near him), his own package moves to where she put it; if it was gear from her own kit (a ladder, an anchor, a weapon), one is made there, once. Since r15 every drop of hers becomes a real package (above); only with `cargo_drop=0` or an older partner does other cargo of hers stay see-through for him. When he picks it up, hers disappears from her game, so there are never two. `cargo_give=0` in `session.ini` turns it off.
- **No crash when a load drops the guest into a terminal (new in r19):** after the guest's game loads the host's save (a story follow, a rejoin), the mod no longer removes her copy of his order cargo while a terminal, its delivery screen, the cargo menu or the map is open on her screen; it waits until she closes it (the v1.0.14 crash at the delivery terminal after the host had just delivered). Removals the mod makes during play (hand-overs ending, deliveries) wait for the screen to close the same way, and for any load, area change or Game Over after it; they are kept until then, never dropped while the screen stays open. `bag_edit_gate=0` in `session.ini` turns it off.
- **Order cargo exists once (GitHub issue #37):** an order the host accepted no longer gives its cargo to the guest too. Her game refuses to start an order the host has in progress (the game's own "can't accept" path), and a copy of his order cargo that ends up on her Sam is removed after 5 seconds unless he handed it to her. He can still hand it over or drop it for her. `order_cargo_once=0` in the guest's `session.ini` turns it off.
- **Her own cargo after a reload (GitHub issue #37):** when the guest's game loads the host's save (story follow, rejoin), she keeps her own carried cargo and materials, and the host's pieces she never carried are removed (before, her cargo became an exact copy of his). The host accepting an order no longer makes her reload at all; her game gets the order with his next completion or fail (a standard order has no marker in her game until then). If she accepted an order before the host did, she keeps its cargo. `follow_keep_pack=0` (guest) and `follow_skip_order_start=0` (host) turn these off.
- **What the guest's progress means:** the guest plays a **disposable copy of the host's world**. Orders, deliveries, porter grade, likes, equipment, materials, structures and story progress made only on the guest's side are **not kept**: they are gone at the host's next load and when the session ends. The guest spawns as a copy of the host's Sam at save time (the same cargo and orders); delivering that cargo on the guest's side changes nothing for the host. Your settings and controls changed during co-op are kept for the next co-op session (in the co-op folder only). Your real saves are never touched.
- **Cargo you both see on the ground (GitHub issue #31):** a package lying in the world (lost cargo, materials) lies in both games, because the guest plays a copy of the host's save. When the host picks one up, the guest's copy disappears from where it lay; when he puts it down or throws it somewhere else, her copy appears there as a real package she can pick up (not a see-through copy). If she takes it, it is hers in her copy of the world; the host's own package stays his. The host's world is never changed by this. `cargo_follow=0` in the guest's `session.ini` turns it off. **New:** a package the host carried in (from his back, hands or inventory) and put down, or one whose copy she had already taken, now also appears on her screen as a real package she can pick up (the game's own "Carry on Back" prompt); it was a see-through copy she could not pick up before. Order cargo she picks up this way is handed over to her as before; when the host picks his up again, hers goes. `cargo_spawn=0` in the guest's `session.ini` turns this part off.
- **Likes for the guest's deliveries (new):** when the guest delivers the host's order cargo at her terminal, the host's game counts the Likes as before and now shows them: the game's own like counter pop and the count in the info-log line ("... delivered the cargo for ...'s order: 592 Likes"). The guest gets a receipt with the same count (her like pop and one info-log line). `delivery_likes_show=0` turns it off. An order the guest takes and finishes on her own still gives the host nothing (not built).
- **Lost cargo the guest picks up (on by default since 2026-12-14; `lost_take=0` in either game's `session.ini` turns it off):** a package lying in both worlds that the guest picks up disappears from the host's world too (hidden, not deleted) and the host cannot pick it up; when she puts it down, his package is moved there and shown. Materials, toxic gas and every other case count too (before v1.0.11 only plain cases did), the guest can carry many held packages at once and walk anywhere with them, and her own reload gives the host's package back only when she really no longer carries hers. His order cargo, body bags, bombs and living cargo keep their own rules. Known gap: the host still sees the package's floating "Lost Cargo" label. When the guest delivers such a package at her terminal, the host's game delivers his package too (**new in r16**, `delivery_lost=3`): the host gets the delivery's Likes and a line in his info log, and the guest gets a receipt with the host's Likes; if his game cannot deliver it, his package shows again where it lay instead of being lost (in v1.0.11 his package was deleted and he got nothing; before that, it showed again and each player had one). **New (r16):** when the guest's game loads the host's save while she carries such a package (she follows the story, retries, gets a Game Over or rejoins), the package is put back on her back after the load instead of disappearing, and the host still cannot pick his up; `cargo_hold_keep=0` in the guest's `session.ini` turns this off. After such a load, and when her game follows the host into another region or snaps her to him after a far landing, the guest is also put next to the host, at his side, instead of behind him (`follow_tp_beside=0` turns that off).
- **The guest delivers the host's orders (r15; the tester's "player 2 cant deliver the cargo"):** the guest's terminal now delivers ALL of the host's cargo for one order in one go: every piece she carries for that order, with the pieces the host carries when both of you stand at that terminal. When it cannot, her screen says why in one line ("<host> carries the rest of this order: deliver it together at the terminal", "<host>'s order needs all its cargo delivered together", "Deliver this at the order's destination", and so on), and the first piece she gets of one of his orders says where it goes. `delivery_group=0` goes back to one package per delivery. See "Cargo in co-op" below.
- **Deliverable notices (new):** when your Sam arrives at the facility of an order the other player carries cargo for, one line in the game's own info log says so ("... carries cargo for this facility: <order>"). The game's own highlight still shows only on the cargo you carry yourself. `deliverable_notice=0` turns it off.
- **The "connecting" message that would not go away (GitHub issue #32), fixed in round 12:** the game's own "connecting" icon could stay on for good, for example after leaving a safe house, after a teleport, or while driving into a new region. The cause is in the game's Steam login. When the other game on the same Steam account logs in (both games of a Local Test use one account), its answer from Steam reaches this game too. This game took it as its own and dropped its online state. Its next login retry then started but never ran, so the icon never cleared. Now each game takes only its own answer (`login_ticket_guard=1`, the default; `0` turns it off). The mod writes nothing for this: it ignores the stray answer. A hidden run reproduces the stuck icon with the fix off and shows it gone with the fix on, saves unchanged. Not proven: a player alone on their account on two separate PCs (the original report) was never logged, so if it still happens there, the mod's log (`[gate] net: ... still ON`) names what holds it. The read-only icon watch (`net_probe=1`) and the other v1.0.6 notes stay as they were: `gate_host_vanilla=1` is opt-in, default 0, and not proven in a run.
- **The black rain cover over the backpack wears out in timefall** (single player does the same). Both games load the host's save, so both Sams' covers wear out at about the same time; when one breaks, the game removes it from that Sam, so it also disappears from Fragile's back on both screens. Fabricate and equip a new one to get it back. The log says so: `[gear] wear: the backpack's rain cover broke`.
- **When the host...** loads another save, retries after a Game Over or quits to the title, the guest follows: it loads the same save (a Retry uses the host's newest autosave, which can differ slightly from the exact retry point), or goes back to its title and waits again. A **New Game** host: the guest starts a New Game of her own at the same time (since GitHub issue #3, see the next point), or, when her game cannot (an older mod, `newgame_together=0`), waits until the host's first save. A guest who joins while the host is already playing loads the host's newest save and is offered **Teleport to host** once (in the F9 menu).
- **New Game together (new, GitHub issue #3):** when the host picks **New Game**, the guest's title opens the game's own "start a new game?" dialog by itself (her title's first line reads "<host> started a New Game: select to join"); she picks the same steps (OK, difficulty, text size). Her New Game runs in her co-op folder only: her own saves are never touched, whatever the dialog says about overwriting them. Both games then show the first-run prompts (the HDR / SDR settings, the birthday). Whoever confirms the birthday first stays on the game's own confirmation screen until the other has confirmed too, then both openings start together. While each plays her own opening the partner's body is not shown (the two worlds are not one yet); at the host's first save (the game's own quick save after the opening) the guest loads it as soon as no cutscene is running, and from then on both are in the host's world. If the guest declines the dialog or takes too long (`newgame_together_wait_s`, 180 s), the host's opening starts without her and she joins at his first save as before. Keys: `newgame_together` (1), `newgame_together_wait_s` (180, 30..600), `newgame_together_adopt` (0: the guest always loads the host's first save).
- **The guest no longer picks her own difficulty (GitHub issue #5):** in a New Game together the guest gets none of the title's New Game screens (the "start a new game?" question, the difficulty, its confirmation, the text size). While the host picks, her title's first line follows him ("<host> is starting a New Game", "<host> is choosing the difficulty", "<host> chose Hard: confirming", "<host> chose Hard; text size..."), and when he starts, her New Game starts by itself with his difficulty ("Starting the New Game with <host>"); her own text size is kept. The HDR / SDR settings and the birthday still show on both games. Both games need this version: with an older host she walks the screens herself as before. `newgame_together_auto=0` in the guest's `session.ini` brings the screens back.
- **Connection lost:** the guest keeps playing with a "Reconnecting..." notice; after 60 s it goes back to the waiting screen and rejoins the host's world when the connection is back.
- **Game versions:** both games must be the same version; otherwise both screens say "Game versions differ" and the guest does not load anything.
- **Not verified yet:** achievements, Steam stats and online features (likes, shared structures) on the guest's account may still react to events in the host's world.
- Turn the option off for the old mode: each player on their own save. That mode has no waiting screen, no shared vehicles (the partner's vehicles are see-through copies), no riding together and no vehicle hits: the launcher says so on the Play page and both games show an amber "Co-op features OFF" notice.
- **Debug → Test saves → Local two-player test** (two games on one PC) plays this same session since v0.19: the guest window waits for the host and loads the host's save, the vehicles are shared, you can ride together. Both games run on copies of the test save, never on your own saves.
- **Local test controls:** the mouse stays inside the game window you play in (Debug option **Lock the mouse to the focused game window (Local test)**, on by default): **F10** jumps to the other game's window (F11 when your menu key is F10), **Alt+Tab** or the Win key leave, **F9** opens the debug menu in the game in front. The hint at the top left says so when you are in the world.

### Cargo in co-op

The host's game holds the real world; the guest plays a copy of it. Cargo works like this:

- **Give anything to the other player:** put it down. Whatever the guest puts down becomes a real package in the host's game,
  and the host picks it up with the normal prompt. What the host puts down appears in the guest's game. Cargo on a vehicle's
  bed or a floating carrier is not shared yet (planned for later).
  Putting it down through the cargo menu works the same (r16).
- **Carry the host's order:** the host puts the order's cargo down; the guest picks it up (the normal prompt). It is still his
  order: her screen says "<host>'s order: deliver it at <destination>". She can carry many of his pieces at once.
- **Deliver the host's order:** at the order's destination terminal, the guest delivers as usual. Her game sends the whole
  order to the host's game, which delivers it in his world (his order completes, his Likes count, her receipt shows them).
  An order with several pieces is delivered together: either she carries all of them, or the host stands at that terminal
  with the rest on his back. If a piece is left on his ground, in a vehicle or in storage, or he is elsewhere with the rest,
  her screen says what to do and she keeps the cargo.
- **Lost cargo:** a lost package the guest picks up disappears from the host's world; when she delivers it, his copy is
  removed, so it is delivered once. Lost cargo from another player's online world is the host's to deliver.
- **Not yet:** the guest taking an order of her own that counts for the host, taking his order cargo straight from a shelf,
  and Likes for lost cargo she delivers (they stay in her copy of the world). Story cargo (body bags, bombs, living cargo)
  and story-scene deliveries are the host's.
- **If something goes wrong:** send both players' `stranded_together.log` (in the game's `stranded_together` folder) from
  the session; the lines starting `[dlv]`, `[hand]` and `[wcargo]` show each step.

### Story and cutscenes together (new in v0.46)

With **Host holds the save** on, both players stay on the host's story. See [coop-session.md](coop-session.md).

- **Story follow:** when the host's story moves on (an order done, a new episode), the game's own next save is sent to the guest, who loads it once their game is free for 3 s (never during a cutscene, a menu or the cuff device; at the latest after 2 minutes) and is then put next to the host. No save is ever forced.
- **After a boss (new in r24):** when the host finishes the order of a boss fight, the guest's game now loads the save the host makes after that, even while it is still in its "boss beaten" state. Before, the guest could be left unable to move or open a menu until the host reloaded. A fight that still runs is never cut off. `boss_end_follow=0` in the guest's `session.ini` turns it off.
- **The end of the Prologue (new in r24):** the guest no longer gets the last cutscenes a second time, alone, after watching them with the host. They come out of the Seam by themselves, can walk again after about a minute and a half, and wait there for the host's next save. `down_story_seam=0` in the guest's `session.ini` turns it off.
- **Sections and regions (the guest follows the host everywhere):** when the host goes into a flashback (WW1, WW2, Vietnam), the Beach, Frange, a nightmare, or another open region (East, Central, West), the guest's game makes the same area change about 2 seconds later and lands next to the host (or at the area's start point); the game's info log shows a short line ("<host> is in the Beach: you follow them in"). The guest is not held while it follows; it waits only when the area change cannot run yet (a cutscene, a load, a menu). When the host comes back out, the guest follows back the same way, and the host's next save brings the guest's story and missions up to date. `section_follow_area=0` in `session.ini` restores the older behaviour (only the flashbacks are followed this way, the other sections by the host's next save).
- **Cutscenes:** when the host's game starts a cutscene, the guest's game starts the same cutscene a moment later (if the cutscene's place is not loaded in the guest's game yet, the guest is moved to the ground there first), so both watch it together. Only the story's own cutscene scenes are followed this way. When the guest's game cannot play it (its scene is not loaded there, or the mission started it in a way the mod cannot see), the guest waits as before, and the game's info log shows a short line saying so. Either player can pause, and the pause opens on both screens; only the host can skip, and a skip ends the cutscene on both screens. `cut_follow=0` in `session.ini` turns the shared playback off (the guest always waits).
- **A guest cutscene that cannot play (round 18):** when the guest's copy of the host's cutscene dies at once in her game (no picture, no sound: a black screen, and her game stays in its cutscene state while the host watches or skips), the mod now ends what her copy left behind 2 seconds later (or at the host's skip): the black lifts, she waits behind the host's cutscene as usual, and the host's next save brings her up to date; her info log says "Your copy of <host>'s cutscene could not play here: you wait until it ends". If her game still stays in the cutscene state, she goes back to the title and joins the host's newest save again by herself. `cut_dead_escape=0` in `session.ini` turns this off (logged only).
- **The host's subtitles during a stuck black screen (new in r19):** when the guest's game sits in a "cutscene" state that plays nothing (the black screen in the next item, in the seconds before the mod clears it), the host's relayed cutscene subtitles are now shown on it instead of being held back as if her own cutscene were playing: after 3 seconds of nothing, or 8 seconds while her copy is still linked with the host's cutscene. While a cutscene, movie or in-game scene of her own really plays, her game's own subtitles stay alone as before. `sub_stall_show=0` in `session.ini` turns this off.
- **A black screen in the middle of the host's cutscene chain (new in r19):** when the guest's own copy of a chain of cutscenes plays on to a step that would complete the host's order in her game (refused: the order counts on the host's game), her game used to stall in a black cutscene state until the host's whole chain was over. Now the mod clears what her game left behind 8 seconds later (or once the host's next cutscene is ready to start in her game and she has been stuck 3 seconds, 15 seconds for the next part of the same chain) and lifts the black; the host's next cutscene is then meant to start for her so she watches it with him (the clear and the lift are tested; the start of his next cutscene afterwards is expected but not yet tested in a hidden run). It never quits her to the title for this and never touches her own playing cutscene or in-game scene, a terminal or a private room. `cut_stall_rescue=0` in `session.ini` turns this off (logged only).
- **A black screen after a guest cutscene (round 18):** when the guest's screen stays black for 5 seconds right after her copy of the host's cutscene ended (or while she waits for the host's next cutscene) and her game is not in a cutscene, the mod fades her screen back in, at most once every 30 seconds (`cut_black_lift`, default on). It never touches a fade while her own cutscene, a movie, a terminal or a private room is up. Why her copy of the Order 3 cremation cutscene dies at once in her game is still not known; the stuck cutscene state it leaves is cleared (also for a developer's cutscene test copy).
- **The co-op guest's language follows her own game (round 18):** the joined player's co-op game uses its own copy of her game settings (text and voice language, options, controls). The launcher now copies them again whenever she changed them in her own game (or played solo since), so a language set in the game without the mod reaches her co-op game at the next Join; before, the copy made at her first Join was kept for good. A setting changed only inside co-op is replaced by her own after a solo session.
- **The host's subtitles in another language (round 18):** the host's cutscene subtitles reach the guest in the host's language (his game's own text: hers cannot look up its own). When the two games' text languages differ, the guest's info log says so once per session ("<host>'s game is in Russian: the subtitles of their cutscenes reach you in their language"; `sub_lang=0` in `session.ini` turns it off). Japanese and Chinese characters draw in an English game's subtitles. Both players need this version.
- **One trigger, one cutscene (GitHub issue #2, partly fixed):** a story scene that starts with a short in-game scene and runs on into the full cutscene (the prologue's rain shelter) now sends the host's plan to the guest too, so his trigger starts it for her when her game has that scene ready. Her game makes some scenes only when she reaches their trigger herself (the prologue's rain is one): if she is elsewhere, she still waits behind the host's cutscene and plays her own copy later. When the guest reaches a story cutscene's trigger first, her cutscene waits for the host instead of playing alone; the info log tells her "Waiting for your partner to reach this cutscene" and tells the host "Your partner is waiting at a cutscene". When the host gets there, it starts for both: with the pull below (the default) he is moved there as her cutscene begins, so she waits only seconds; with `cut_pull=0` she waits until he walks in himself. If he does not come within 2 minutes (`cut_relay_wait_s`; up to a minute more while his own cutscene is still running), says it cannot be his (he has already seen it), goes to another area or the connection drops, she plays it alone as before. A story cutscene she has already watched with the host does not play for her a second time. Nothing is written to the host's save for her. `cut_relay=0` in `session.ini` turns the waiting off.
- **Cutscenes for both players (GitHub issue #2):** when either player walks into a story cutscene, the other player's Sam is moved to the same spot at once and their game plays the same cutscene, so both watch it together; the info log shows "Joining your partner's cutscene". If nothing starts within 5 seconds, Sam is put back where he was. Nobody is moved while down, in a boss fight, in the private room, carried, in a cutscene of their own, or in another area. `cut_pull=0` in `session.ini` turns this off.
- **Fewer surprise teleports (GitHub issue #27):** nobody is moved for a partner's cutscene more than 120 m away (`cut_pull_max_m`) or for a cutscene shorter than 15 seconds (`cut_short_s`); no automatic move happens while either player is in a private room or safe house, in its lift, or for 10 seconds after leaving one (`move_room_guard`), and a move that was waiting then is dropped, not made later. Three moves the guest expects wait instead: after her own Game Over, the host's Retry or a New Game together she is taken to the host once he is out of his room (at most 5 minutes; her info log says "You join the host when he leaves his private room"), and the follow of the host's fast travel (every fast travel ends in a private room) still places her beside him once he is out, within 90 seconds of his trip (opt-in `ft_room_offer=1`, off by default and not yet tried in game: when he stays in that room over 30 seconds, she gets the hold-F offer once he is out instead of a late teleport). A long story cutscene of the host's (15 seconds or more) still takes the guest to it from anywhere, on purpose, so both see it together (`cut_follow_max_m` in `session.ini` sets a distance limit; 0, the default, is none). After the story follow's load the guest is not moved when she is already within 30 m of the host (`story_follow_near_m`). The moves that remain are hidden behind the game's own fade to black and back (`move_fade`), as the game does for its own scene changes. The private room together (entering and leaving the room with the host) was removed with this fix; the flashbacks together stay.
- **Private-room flashbacks together (GitHub issue #2):** when the host leaves his private room and the game plays one of its flashback movies, a guest who is in her own private room watches the same flashback at the same moment (his skip and pause reach her too). In the base game a flashback is part of leaving the room, so after the movie both players ride the lift out together, each by their own room's exit. A guest who is not in her private room at that moment does not see it, and nothing puts her there for it (the private room together was removed for issue #27), so in practice she sees his flashback only when she is resting in her own room at the same time. `cut_movie_follow=0` in `session.ini` turns this off.
- **Cutscenes show Sam:** cutscenes show Sam on both screens, never Fragile in his place, whichever character each player picked (host or guest). A player who is not Sam is their character again in the playable private room and in the world.
- **How the guest looks to the host in a New Game's opening (known limits):** while the guest's game loads the host's save or is paused, the host sees no body where she stands (her character comes with her first animation frame; before round 13 a Bridges guard hologram stood in during her first load, and since GitHub issue #1 no body in a later load or pause). The hologram stands in only for a partner that plays and sends no animation. A body that could not load (for instance during the host's own pause menu) is no longer given up for the session: the partner goes back from the hologram or the marker to her real character by itself. While the story's own Fragile is within 30 m (the opening is full of her) the guest is shown as a Bridges porter so there are never two Fragiles (`npc_double_guard`), and during the opening's many cutscenes she is not shown at all. She is the real Fragile again as soon as none of these apply.
- **The guest sees herself as Fragile from the first load (fixed in GitHub issue #1):** before, a stalled load of her own body during the host's New Game first save turned her own view to Sam for the rest of the session. Her body's load is now kept when the game swaps the player during a load, a stalled load is retried at once, and a body that fails to load (3 times, `body_load_tries`) is tried again in the next world.

### Fragile's textures: paint her suit and boots (new)

The launcher copies Fragile's porter suit and boots pictures, and every Sam suit style (palette, silver, gold) and boot type for reference, out of your own game into `Documents\Stranded Together\Textures` as PNG files you can paint: one folder per Sam suit colour (`00 Default` ... `16 Gold`) and per boot type. It does this by itself in the background the first time it starts (and after an update that changes the pictures; about 8 seconds, you can play meanwhile), or with **Tools → Fragile's textures → Extract textures**. Extracting again never overwrites what you painted; **Check my edits** lists what you changed. In a co-op session the Fragile player's Fragile (host or guest; both when both play her) wears the suit pictures she edited for her Sam's suit colour, on her screen and on her partner's (sent over the link, then cached); a saved picture shows a few seconds later. A colour you did not paint shows a **ready-made Fragile colour** made on your PC from her own pictures: her navy fabric in your Sam's colour, a polished gold or silver for `16 Gold` / `15 Silver`, `00 Default` her own suit (the card's **READY-MADE COLOURS: Off** gives her own navy suit instead; the v0.23 colour tint is an option, `fragile_suit_colour=1`). Her boots wear the pictures you painted for the boot type the Fragile player's Sam has equipped (her own boots' shape, on both screens; worn-out boots use `Worn\`); the card's "Her boots" choice switches to Sam's real boots on her feet instead. See [textures.md](textures.md).
