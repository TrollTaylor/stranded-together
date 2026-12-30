# Open work after v1.0.19, and what v1.5.0 leaves open

What v1.0.19 ships unfinished or unproven, by area, so the next round can pick it up. Each item says why it is open. What v1.5.0 adds:
"Fun modes", "Split screen" and "More than two players" below.
(GitHub #38, open, cause not found: RX 7900 GRE with an AMD iGPU and a virtual display, v1.5.0 / v1.5.1: the GPU hangs (0x887A0006) minutes
into a session as host or guest, never without the mod. The crash at ds.exe+0x18F7D85 is the game's own fatal error handler 0x1418F7CE0
(a null write on purpose), not a fault of the mod. In the one log nothing was loaded, bound or freed near the hang; the overlay's name tag
was being drawn each frame. The mod's own D3D12 work is that overlay draw alone: its barriers, queue and descriptors were read and hold; two
faults that need a GPU more than 2 s behind were fixed on the way (a late fence event taken for the next wait, a teardown that freed after 2 s
regardless). New: `[gpu] ...` lines on a lost device (native/mod/gpu_report.cpp), with D3D12's DRED breadcrumbs when the game is started with
its own option `-enable_dred`. Next: his log with name tags off, with Sam instead of Fragile, without the virtual display, and with that
option. The report lines have not been seen on a real lost device.)
(the null clip in a private room scene, after v1.5.2: a split-screen guest crashed at ds.exe+0x1D8A0B1, read 0x48, on a worker thread.
The game's StartAnimation 0x142447320 takes a clip that is not loaded (null) and the sequence animation's update 0x1424488D0 then reads
through it: proven from the code and her error.txt. The same place as the four `cut_room_exit` runs of 2026-12-08 (docs/coop-session.md),
not the rare guest crash after a far jump (ds.exe+0x38F8EDB). That her room's scenes ran out of the game's order because of the cut relay
and the mirrored `..._end` facts is the likely reason the clip was missing, not proven. Fixed at the crash: `seq_null_guard=1`
(native/mod/seq_null_clip.cpp): such a track shows the reference pose until its event ends. Open: not run in the game (unit test and byte
checks only); a figure may stand in the reference pose for that event; why the clip was not loaded was not traced. A `[seqnull] a sequence
animation runs without its clip` line in a bundle shows where to look.)
(round 25 / r25, from testers' logs: a load that brings the same Sam counted as failed and made the host's cargo hers; a Sam she emptied herself was
filled again; the host's quick save was never offered; docs/coop-session.md "A load that brings the same Sam (r25)" and the two sections after
it. Unit-tested only, **no game run**: the same-address load (the log shows it twice, both v1.0.15; that the GUID was the same too is by
elimination), the emptied Sam after a real terminal, a follow by a quick save, the boss end with the catcher flag up. Open: a kit already
filled with the host's things by an older version is not cleaned; whether a guest whose Order 3 is still open can leave the private room to
load the save; loads of his save while she stands at a terminal wait for it with his cargo on her (about a minute in one log). Crashes in those
bundles not looked into: ds.exe+0x2C5F5FA (v1.0.14), ds.exe+0x235CAE7 (v1.0.17).
The split screen guest's (v1.5.2) is ds.exe+0x1D8A0B1, the address of a known crash in a private room exit driven by the mod (docs/coop-session.md, `cut_room_exit`), here
in a player's session in the private room, about 4 s after the host's cutscene there ended; the cutscene / private room work should look at it.
Notices went off in one log after a fault of the info log call: the player then sees no reason why a locker or the recycler refuses.)
(v1.5.3, the guest in the void and the dead private room; docs/coop-session.md "The void and the private room (v1.5.3)". Open from it: nothing
of it was run in a game. Not known: whether the placement 2 km away lands on loaded ground at the first try (it is tried again up to 8
times), whether standing near the lead-in's trigger again plays the lead-in a second time (then she is put back again), and how Order 2's chain
goes on for her once its three plans reach her (her order's completion is refused in the middle: the stall rescue and the host's save are
to take it from there). Not touched, in the same logs: her copy of cs01_s00700 died with no sequence (the known dead copy, r18; the escape
freed her after 2.3 s, then she waited 53 s more behind the host); cs02_s01900 and cs67_s00100 were not in her registry within 3 s, after she had
played cs02_s01910 alone when its 20 s hold ran out; the guest's game crashed once at ds.exe+0x1D8A0B1 (read 0x48) in the private room, not
looked into.)
(round 24 / r24, v1.5.1: a guest stuck in `BossBattle|AfterBeatBoss` after the first boss, and the Prologue's end played twice for the
guest; docs/coop-session.md "Her boss state after the host's boss (r24)" and "A scripted Seam (r24)", docs/hidden-testing.md "r24". Open from
the first: no real boss was fought in a run (the state came from the game's own notifies, the completions from `story_order`); a boss with a
second phase, more than two players and an older host are unit-tested or read in the code only; that the refused completion is what keeps
the state up is the likely reading, not traced; if the game's BT catcher flag stays up after a catcher boss is dead (the reported one is a
catcher; not known), the 3 s clean gate holds on and she loads only by the cap, up to 120 s + 10 s; the answer to her down ask carries his
story of that moment, not the newest save's own, so such a save can pass for one made after the boss (she would load twice); when the host completes the order while her
own unlinked copy still fights, his save still waits for her fight; when he never saves, nothing ends her state (clearing it in her
game at once was left out: it is not known what else the result flow does). Open from the second: his next save after it was not run (his
private room refuses a save and no script leaves it); after her own Seam she stands free at the crater with Order 1 still open in her game
until then; Order 2's scenes cs01_s00300 / s00400 / s00500 showed no CUTPLAN in the testers' logs, so she may miss them; a real New Game up
to here was never run, and before the host's first save a New Game together is two separate worlds. The player who reported it sent
no logs: that the Seam ask was their cause is the likely reading. On the way: once she had the scene twice, skipping it ended in a black
screen (`20261224-092616`), not looked into, as the second showing no longer comes.)
(round 23 / r23, hotfix: a tester's host crashed on the results screen at ds.exe+0x3250844 and ds.exe+0x3409FEB after the guest had
delivered a lost package; docs/coop-session.md "A lost job's leftovers (r23)", docs/hidden-testing.md "r23". Both crash addresses reproduced
with the fixes off, 0x3409FEB with a planted value: that the lost job was the tester's cause there is the likely reading, not proven. Open
from it: a save that holds a bad entry was never loaded in a run, the tester's own included (it was not in the bundle): a next bundle should
show `[route] guard: act ...` with the old value once an order's route is erased; if a host still crashes there, that line, or its absence,
says more. Read in the code only: a lost job while his terminal is open (his order then lives until the terminal closes), a completion later
than 20 s or held back by an area change, a load right after a lost job (no route erase then). His results screen leaves the route of an
order that is running (attempt +0x2C 4): seen after a partial relayed delivery, whose order ran again 0.5 s after it completed (why was not
looked into); the guard drops such a route when empty, one with nodes is harmless and stays. A relayed delivery whose order stays finished
was not followed to its results screen. The kept-out record is not freed (about 1 KB per lost delivery). Two runs failed at the start
because the guest's game had not loaded the mod after 10 s; cause not found.)
(round 22 / r22: a lost package beside his cargo menu is one package again; docs/coop-session.md "A lost package beside his cargo menu
(r22)", docs/hidden-testing.md "r22". Open from it: he takes the package in his menu while hers is already in a vehicle or on a
carrier: her game refuses TAKE there, both have one (older than r22; TAKE would have to look into her vehicles). Unit-tested or
code-read only: his menu putting the listed package into a carrier or delivering it at a terminal, the MULE postbox and terminal menus,
her PICK just after her census dropped the slot (`her_last`), the guest's guard against making a copy, his game deleting a held
package on an area change or far away (`kPickedWhyGone`, state 9), her put-down settling while her game refuses TAKE (the 15 s wait
`kTakeRefusedKeepMs`; after it, a later unloading from her vehicle is refused as "he has it" and both still have one), an older partner on either side, his autosave and reload with a package held
under a menu. Seen on the way: after the debug op for her terminal (`delivery 5`) her game keeps the delivered piece on her Sam, marked
delivered, and guest_kit lists it as her cargo; a real terminal removes it as its screen closes, which no hidden run has driven.)
(round 21 / r21: the guest's `mule_guard` was off in every guest log since r15 (v1.0.11): ShareCanMove hooked 0x142CD2390 first, the
guard's byte check read our own jump. Fixed and moved to the MULE's own question 0x142AA48E0, for frozen mirrors only;
docs/coop-session.md "The guard's place (r21)", docs/hidden-testing.md "r21". Open from it: a frozen mirror never asked by itself in
four runs at one camp, so the guard has only been seen to work when the debug op asks; whether the freeze alone stops a theft is not
proven (MULEs she owned asked by themselves in only one of the four); a MULE that becomes a mirror in the middle of a pick-up, the
question asked with the piece out of its post (0x142ACC050) and a MULE postbox's menu were not seen in a run; MULEs she owns still
take her loose cargo in her sandbox (as in the normal game).
Found on the way, not fixed: (a) the **story lock** sits on the can-move check 0x142CD2390, which the game's real add 0x142C7E280 and
the slot rebuild 0x142CA6D40 ask too, with the pieces already out of their slots: a rebuild of her Sam's own slot could make a story
piece she already carries look like one lying by her (read in the code; no run or report shows it). The adder's flag [0x147BF4947]
marks those calls, but a pick-up may be decided only there, so it needs its own look; (b) three `[bt] r31 probe` byte checks (weather,
crater, catcher) fail for the same hook-order reason: only lab probe ops (15, 16, 18, 28, 30-33) are lost, no feature.)
(round 20 / r20, B1: a tester's host crashed twice at ds.exe+0x3124365 in a cargo menu at a MULE postbox while a piece was held for
the guest; docs/coop-session.md "Cargo menus and held pieces (r20)", docs/hidden-testing.md "r20: B1". Fixed: `cargo_hold_menu=1`
(default since run 20261221-210404-two-games-hold-menu on the launcher ini; reproduced with 0). Open from B1:
the MULE postbox and delivery terminal menus were not driven (the START menu's cargo screen was); the menu's direct take of a held
piece under a real menu (its refusal ran in menudrop's H5 only, with the menu closed), a piece taken into another carrier's slot by
the menu, a MULE or a delivery taking a held piece, the guest's side (her keep's twin; story cargo under the force flag, logged
only) and the row guard's hiding (it scanned 24 rows in the run and had nothing to hide) are unit-tested or code-read only.
From the review: her GONE of a held piece waits for his menu too (run, leg M8). Unit-tested or code-read only: more than a few of
her messages waiting (room for 64 of each kind, 16 before), a GONE overtaken by her next pick-up of that slot, and a lost job's
fallback, the five-minute link loss and her world's re-check under an open menu.
**One older gap the first real-menu run showed, not fixed:** while his cargo menu is up his census is empty, so her copies of
pieces he carried in and dropped are deleted from her world and made again after it, with new session ids; sending the last census
again while `MenuIsUp()` looks right, but it changes the table's merge, so it needs its own run. The two others are fixed in r22.)
(round 19 / r19, B1: the same tester's guest crashed at ds.exe+0x319A0C0 when a story-follow load of the host's terminal-entry
autosave put her back inside his terminal and the after-load strip deleted her copy of his order cargo under the hand-over
screen; docs/coop-session.md "The baggage-edit gate (r19)", docs/hidden-testing.md "r19: B1". Fixed: `bag_edit_gate=1`
(default since run 20261220-113451-two-games-cargo-strip-terminal on the launcher ini): no mod DeleteBaggage while a terminal /
cargo menu / map is up (or 1.5 s after), the after-load work waits (also for a cutscene or load), the callers' deletes are
deferred until the screen closes. Open from B1: the real hand-over screen was never driven in a hidden run (its pad route is not
calibrated), so the crash shape itself rests on the tester's log and RE, and no control run (`bag_edit_gate=0` under the
hand-over) reproduced it; the deferred deletes (a DLV answer, a hand-over end, the host's spend under his own terminal) are
unit-tested and code-read only; the 1.5 s settle after a screen closes is a guess (the hand-over's teardown was not measured); a
guard on the hand-over row binder (0x1431B7B00) for a game-internal delete is not built (only worth it if a bundle shows the crash
with the gate on); the host still offers his pre-delivery terminal autosave for story follow (she loads twice; harmless now);
the minidump (crash-20261220-190748-4992.dmp) was not in the bundle.)
(round 19 / r19, B2: the same tester's guest watched the first cutscene after the knot arrival, then about a minute of black
(sometimes with the host's subtitles) while the host watched the rest of the chain; docs/coop-session.md "The host's chained
sequence (r19)", docs/hidden-testing.md "r19: B2". Cause: her own copy of the chain played on to the end of sqCs01S00810, whose
graph asks for Order 3's success; the guest lock refused it and her game stalled (gs 0x40, no root, request 0x0015DF5D, black)
until the stuck-copy escape after his whole cut; his row 12 plan was held "a cutscene is playing". Fixed: `cut_stall_rescue=1`
(default since run 20261220-131439-two-games-cutscene-chain-knot on the launcher ini): 8 s after her refused completion (or when the host's next plan
meets the stall of a copy that played) what her game was left holding is dropped through the game's own end call, the black
lifted, and the waiting plan started; never back to the title for it. Open from B2: no run had a real host plan meet a played
copy's stall (story point 13's scene chains row 19 into row 48 in both games and then spawns no other network; the only S4 act in a
run was the pre-fix false one on row 59's rootless network, which also proved the act + start path end to end); S5 (re-opening a
held plan), the host-moved path, `cut_stall_rescue=0` and `cut_req 3` are unit-tested or code-read only; the row 12 half of the
tester's chain never ran in the lab (the host's results screen stays black and takes no pad); her chain can still run ahead of
the host's (the rescue frees her, it does not keep both chains in step); the private-room parts stay per player; the resync it
asks still says "her copy was stuck and skipped here (the stuck-copy escape)" (reason 5's shared text); the tester's crash at
the terminal is B1's.)
(round 19 / r19, B3: the same tester's "sometimes there were subtitles from the current cutscene ... sometimes I see them,
sometimes I don't"; docs/coop-session.md "The host's subtitles on the guest" (her stalled cutscene state), docs/hidden-testing.md
"r19: B3". Cause: the relay refused every host line while her cutscene kind was non-zero, and her stalled rootless Cutscene
state (nothing drawn) is kind 1: 14 of 14 lines refused during the black, 30 shown while she was held with kind 0. Fixed:
`sub_stall_show=1` (default since run 20261220-134153-two-games-sub-relay-stall on the launcher ini): her cutscene state refuses
a line only while something of hers plays (a movie / in-game cutscene, a root, Sam bound, a line of her own under 4 s
ago, her followed copy under 6 s old, the rootless state under 3 s old, or under 8 s while still linked). Open from B3: the run used B2's stand-in stall
(`cut_req 2 1`), not a real refused completion; her own in-game cutscene / movie / chained-network gap meeting a host line
(K17's live cases) and `sub_stall_show=0` are unit-tested only; a cutscene of her own with Sam unbound (no root read) and no line
of hers for 4 s would let a host line through (with the 1:1 follow, his line of the same cutscene); the first 3 s of a stall
still refuse; the r19 testenv change: `cut_follow` is now a launcher-ini override in scenarios (the stall run's held guest).)
(round 19 / r19, the review fixes (docs/hidden-testing.md "r19: fixes"): fixed: a deferred delete is no longer dropped after
120 s while the screen stays up (it waits, logged once past 120 s; only a new world drops it); the drain also waits through a
load, an area change, Game Over, a faint, a movie or an in-game cutscene; an unreadable game state refuses a delete instead of
queueing it; world cargo's ignore of her just-deleted copy lasts while its delete waits; an in-game cutscene of hers is never a
stall (no soft trigger can end it); S4 waits 15 s for any chain plan (a helper network may bridge her own chain); S5 remembers
only a hold made while her copy was stalled and forgets a plan started by another path; the subtitle relay's "linked" counts as
live only for the first 8 s of a rootless state (the presence stayed linked through the tester's whole real stall); the
next-plan scenario is select: probe. Still open from the review: the drain re-checks a slot by index, NameCode and state only (a
same-NameCode piece that reused a freed slot while the screen was up, common materials share one code, would be deleted
instead, and a proxy she moved into a locker or onto a carrier during the screen still passes ProxyCheck): no per-piece identity
is known in the baggage slot (its list item at +0x28 is per type: NameCode +0x34, volume +0x3E), and adding the holder (+0x90 / +0x28) or held flag to the check
could drop a legitimate delete (a proxy the hand-over screen itself moves), turning it into a duplicate; needs RE of a per-instance
id first. A host line shown over a LINKED stall is unit-tested only (the chain-knot run checks the guest's status verdict in the
real linked stall; the lab host sends no line there). The drain's transition wait, the unreadable refusal and the long-wait line
are unit-tested and code-read only.)
(round 19 / r19, later (the design's "Later" list, with the reason): letting her own completion of an order the host just
completed run inside a followed cut (a true 1:1 chain; her results screen is unknown ground: the lab host's results screen
stays black, and it would write her order state and Steam stats; needs a probe run with `story_guest_lock` relaxed for one id);
the host's private-room cuts after row 12 (sqCs50S00811, sqCs71S00720_02, the Amelia movie, BindPlayer) shown 1:1 (room cuts
stay per player since GitHub issue #27; she waits behind them, now with his lines shown); why her copy of row 10 (the
cremation) dies (lead H2, the terminal camera; needs an ep1-order03 seed); why the host sent no CUTPLAN for rows 7/8/9 at the
first knot arrival (the v1.0.13 prev log; needs the host's log, asked in the reply); the resync after a stall never served (300
s cap, no host save came); the hand-over row binder guard (only if a bundle shows the crash with `bag_edit_gate=1`); the host
holding back the follow offer of a save written at a terminal; the fact mirror's [P order state] writes while her copy has a root
(a 0.3-0.6 s load hitch); the deferred DLV delete under the real hand-over screen in a run (its pad route is not calibrated); the
host's at-most-4 plans per host cut (`g_host.planned[4]`); a stall that begins after her run already ended (S3/S4 need an open
run; the r18 nets still apply).)
(round 18 / r18, B1: a tester's guest saw a black screen and stayed in her game's cutscene state while the host watched and
skipped (Order 3's cremation, row 10 cs01_s00700; "host in cutscene, waiting 60s", the debug menu still "cutscene" after the
host was back in the world); docs/coop-session.md "The dead copy (r18)", docs/hidden-testing.md "r18: B1 the dead copy". Fixed:
`cut_dead_escape=1` (default since runs 20261219-190829-two-games-cutscene-dead-copy, 20261219-191106-two-games-cutscene-dead-skip
and 20261219-191325-two-games-cutscene-dead-quit on the launcher ini): her followed copy that died with no sequence (no root, no
binding, frame 0) while her game kept a cutscene request has that request dropped through the game's own end call 2 s after its
watch (or at the host's skip, the stuck-copy deadline or the 10 min cap), the black lifted, the follow ended and the resync asked;
still in the state 3 s later, she goes back to the title and the host's late-join offer brings her back. Open from B1: why her
copy of row 10 dies at all is not known (the bundle shows the network AutoDestroyed on another branch 0.3 s after its play fact;
her game's language differing from the host's was the tester's guess and is not addressed by B1, but they saw it with both
games in English too); B1's own runs used a stand-in request (0x5354DEAD) with a test black fade, and B2's runs then read the
real one (id 0x28018AA5 in the Cutscene map, owner none, no black fade); the stuck-copy and 10 min cap triggers on a rootless
copy, `cut_req 1`, an id owned by another live network, more than four new ids and `cut_dead_escape=0` are unit-tested or
code-read only; her native lines were queued, not seen on screen; with the escape she still misses the host's cutscene (she
waits behind it and gets his next save), which is the containment, not 1:1 playback; the host's following cuts after the escape
(in the tester's log cs01_s00750, the private room, then sqCs01S00760) are not run.)
(round 18 / r18, the review fixes: the dead-copy state is keyed on the run and its copy, not on the host's cut number (a stale
act from an earlier copy or link session could have sent a healthy copy to the title); the quiet trigger waits 15 s while a
plan of the same cut waits to start or the host has no root yet; the black-screen lift waits for a plan that has not started
(15 s), never runs without a local player / in a load / after the fallback's QuitGame, and reads the fade object before the
game's fade get; the cremation probe's end makes no game call on an AutoDestroyed network's facts or during a load; a later
guest's SETS has no language; the guest profile refresh never deletes the only old copy. Open from them: no run has a chained
cut whose first network dies and whose second plays (the per-copy reset is unit-tested and code-read only), and no run had a
helper network that holds the request for its successor (the 15 s chain hold is a guard, not an observed case). The black lift
can still fire on a game-owned story fade of more than 5 s within 30 s after a followed copy when no plan is pending (no such
fade seen; kept: log-and-lift once per 30 s).)
(round 18 / r18, B2: the same tester; docs/coop-session.md "The cremation probe (r18)", "The black screen of a sequence
(r18)", docs/hidden-testing.md "r18: B2". Fixed: `cut_black_lift=1` (default since run
20261219-194502-two-games-cutscene-black-lift on the launcher ini): a guest screen left black for 5 s with no cutscene in her
game right after her followed copy ended (or under a cut relay hold of hers) is faded back in (report 2: "a black screen with
subtitles until the host finished all the cutscenes"); the dead-copy drop also clears a dev `story_cut` copy's leaked request.
Proven in run 20261219-195730-two-games-cutscene-follow-cremation: her real copy of row 10 dies in the lab too (AutoDestroy
1.3 s in, id 0x28018AA5 left in the Cutscene map) and B1's escape clears it. Open from B2: why her row 10 network takes its
ending branch is not known: with and without the body bag in her world (H1) it dies the same way; the model request (H3) reads
equal on both sides; the terminal camera (H2, MenuCameraHold) is 0 on both but neither player stood at the cremator's terminal,
and in that lab state the host's own copy hangs too (no sequence, gs 0x40), so the tester's state (the host's real delivery at
the cremator) is not reproduced: a seed saved at Order 3's pickup (an ep1-order03 story point, the bag carried to the
cremator) is the next probe, then a 1:1 fix (her copy started from the host's terminal step, or a stand-in for what her
network checks). The owner walk of the dead-copy rule found no owner for the real id (the request id is not a network's or an
entity's +0x20): its "owned by another live network" keep is a no-op in real play and the root / binding / frame checks carry
the safety. Report 2's black is a theory (the session's log was rotated out of the bundle): which fade it was, and whether the
lift's 5 s (and its two contexts) cover the tester's sequence, is not seen in their logs; the lift was proven on a test fade
(`cut_black_test`), not a chain's real fade-out; the language difference is not addressed and not shown to matter.)
(round 18 / r18, B3: the same tester's language; docs/coop-session.md "The host's subtitles on the guest" and the guest's seed
(launcher), docs/hidden-testing.md "r18: B3". Fixed: (a) the launcher refreshes the co-op guest's copy of her profile when
her real one changed (`coop-guest\profile-source.txt`; DS DC takes its text and voice language from `profile.dat`, so the copy
made at her first Join kept her co-op game in that day's language: the tester's "my game is still in English"); a copy from
before r18 is refreshed once at the first Join after the update; unit-tested only (st_launcher_core_tests), no hidden run (the
testenv seeds the guest scratch itself). (b) `sub_lang=1` (default since runs 20261219-204028 and
20261219-205013-two-games-sub-relay-language on the launcher ini): each game's written language rides SETS (`kCap3SetsLang`
0x800000) and the guest gets one native line saying the host's subtitles reach her in his language; the relay's log text is
UTF-8. Open from B3: the host's relayed lines still show in HIS language (her game cannot look its own string up: the host
cutscene's text resources are not loaded in her game); OPTIONS stays hidden on the guest's title (a run must prove the title
load copes with the Options page open); the design's font check was removed because Kana + Han drew as glyphs in an English
game (Hangul and Arabic not tried); a co-op-only setting (text size, an NGT difficulty) is replaced by her real profile's after
a solo session; the refresh was not seen in a real Join (check `profile=refreshed-no-record` in the next guest bundle's
launcher.log, then `[nativeui] the game's written language` in her log); her native line was posted to the game's ring but not
caught on a screenshot; a second guest gets no language note (her CAPS3 view lacks the bit and the host's SETS on her slot has
its language stripped: unit-tested, no three-player run). Language did not cause the stuck cutscene state or the black
screen (B1 / B2).)
(round 17 / r17, B1: R1 "player that interacts with postbox turns the other player into a hologram", permanent until
reconnecting; docs/real-partner-body.md section 56, docs/hidden-testing.md "r17: B1". Fixed: a partner body realized while this
game's Sam sleeps in a terminal UI is torn down and loaded again, never refused for the session (no key); with body_recover=1 a
new link session forgets every refusal and the climb forgets them once per world; `body_ui_hold=1` (default since run
20261219-103303-two-games-body-terminal PASS on the launcher ini): no partner body load in a terminal / the cargo menu or in
our Sam's first second awake, and the other game keeps the body of a player at a terminal (no 10 s silence removal, no
starvation hologram just after it). Open from B1: which screen the reporter saw and whether this race is what they hit are
inferred (no log; the refusal line was never seen in any log): the run replaces the natural race with `body_chain 7`; the
structure's UI stands in for a real postbox / MULE post / locker / delivery terminal (assumed to put Sam to sleep the same way,
not run); in the run her top-level UI had no wake-ups between screens, so the 1 s awake gate was exercised only at the UI's
end (one line, the body back 1.0 s after her Sam woke); the F1b forgets (a new link session, the climb's once per world), the
second partner's no-count retry, the self view's realize-while-asleep path, the starvation hold after a UI and the stuck-bit
guard (10 s awake with a terminal code) are unit-tested or code-read only; a v1.0.12 partner keeps its own refusals (the fix is
on the viewer's game).)
(round 17 / r17, B2: R3, one tester's game stutters only while hosting; docs/coop-session.md "Hosting alone, and the mod's own
cost", docs/enemy-sync.md section 42, docs/hidden-testing.md "r17: B2". Fixed: the whole-registry walks in one frame (the MULE
table's registration once a second on the host even alone: 8.5-9.5 ms here, about 23 ms on their PC) now read one shared index a
slice per frame (`actor_index`), the work nobody needs while hosting alone is off (`perf_alone`), and the log carries the mod's own
cost every minute (`perf_log`, the `perf` debug action); all three default 1 since runs 20261219-110551-perf-host-alone and
20261219-111434-perf-two-games. Open from B2: not run on the tester's PC (the x2.7 is read from their bundle's read cost); the
linked steady cost left is our gear read (about 40 reads a node: mean 0.8 ms a tick linked here, about 2.2 ms there; the linked
host's tick mean 1.82 ms missed its 1.5 ms target) and enemy sync's own work (max 5.6 ms twice a minute; target 3 ms); not on
the index yet: bt_sync, enemy_combat, war_gimmicks, truck_v3, actor_census, enemy_l1_probe; MULE trucks driving cost vdrive up to
10 ms a tick (two-games-enemy-camp, 76 calls over 2 ms a minute); a body's first realize is one 85-165 ms frame (the game's own
load: realbody); the index's mid-pass group move and dedupe are unit-tested only; a new MULE reaches enemy sync / target up to one
pass (0.5-1 s) later; the boss census finding a boss on the index is unproven (the WW1 run used its own walk after the jump). An optional
step's failure fails a run (two-games-boss-share-ww1).)
(round 17 / r17, B3: R2 "using a mule postbox or ... the vehicle cargos makes all knocked down mules revive for the guest until I
close the cargo menu, then they fall again"; docs/enemy-sync.md section 43, docs/hidden-testing.md "r17: B3". Fixed:
`enemy_menu_keep=1` (default since run 20261219-121410-two-games-enemy-menu PASS on the launcher ini): the host goes on sending
SEN1 (SEP1 only while his world runs) from her live pose place (else her last place) while either game is in a menu and 6 s after, and her camps stay hers
during hers; the guest keeps every frozen mirror through her own menu (a down one's silence waits 6 s after it); a down mirror's
silence / host-hidden release waits while the host's menu is fresh (a v1.0.12 host); the cap is the larger of
`enemy_pause_keep_s` and 600 s (the review: for a terminal / cargo menu only; see below). Open from B3: a real MULE postbox, delivery terminal, locker or vehicle cargo screen was not run
(the START map's cargo menu stands in; that those screens put Sam to sleep the same way is inferred from B1's watchtower UI);
the backstop, the post-keep tail, the first-frames grace, the cap and a load / cutscene inside a menu never fired in a run
(unit-tested); no v1.0.12 partner was run on either side; the host's SEP1 stops from his map on (his game's poses pause), so a
standing mirror keeps its last pose while SEN1 still places it during his menu (a down one keeps lying, as wanted); the pause
regression's last nolog fails on the stale guest mtheft byte check (above).)
(round 17 / r17, the fixer's review; docs/hidden-testing.md "r17: review fixes", final DLL 74b99c11. Fixed: the menu keep's cap
by the run's kind (a terminal / cargo menu up to 600 s; the pause menu / map `enemy_pause_keep_s`, default 120 s, as before
round 17); the keep no longer hangs on the activity code alone: our Sam asleep in the world with no menu state named and none of
the not-a-screen states (a cutscene, a load, the private room, death, ...) counts as a screen (`erules::ScreenSleep`), since which
state a vehicle's cargo screen or a MULE postbox sets is unproven; the host holds her place up to 20 s after a menu while her
live poses arrive (her body back after a stall or retry); the realize-while-asleep retry is bounded (8 in a row asleep, 2 with
our Sam up but no skeleton published, then the old session refusal) and Sam's skeleton read but not 77 joints is a refusal
again; the actor index drops duplicates after every pass and the MULE table keeps a registered MULE one missed pass while the
manager lists it (no pick reset). Open from the review: the unnamed-screen rule, the 20 s host tail, the pause-menu cap and the
retry bound are unit-tested only; the partner's side of an unnamed screen is not covered (her keepalive goes only with a stop
state or a named activity: the host sees silence or hidden poses; her own keep holds her mirrors, the host does not keep her
camps or place); "until reconnecting" in R1 may mean a link reconnect, which in v1.0.12 did NOT clear the Validate refusal B1
blames, so a load-timeout refusal or the starvation fallback is as likely (both covered by `body_ui_hold`; the tester is asked);
the linked host's 4-8 ms band rose: in a steady linked minute (20261219-125235-perf-two-games) ticks over 4 ms were 345 (over
8 ms 2), against about 70-136 in the 4-8 ms band before (20261219-094051), mostly our gear read (mean 0.81 ms, max 4.3 ms, ten
times a second); at the tester's x2.7 those are 11-22 ms ticks, so hosting WITH a partner may still hitch on their PC until the
linked gear read is cheaper (not changed this round: it feeds the partner's gear sync every 100 ms and needs its own runs); the
MULE table's one-pass grace fired 13 times in 2 minutes in 20261219-130538 (also a MULE leaving the realized set, then dropped a
pass later).)
(v1.0.12, round 16 / r16, B1: the guest's held lost cargo across a load of the host's save, `cargo_hold_keep`, and the teleport
to the host's side after such a load, `follow_tp_beside`; docs/hidden-testing.md "r16". Open from B1: a held piece whose twin
her new world lacks comes back as a fresh copy with no lost-cargo id (its delivery in her sandbox is not run: what it credits
and whether his held piece ends with it are unproven); a twin in the cargo menu's ground column waits for the game to release it and fails after 45 s; the visibility of a
re-taken twin is set, never read (no checked getter); a riding host's side place uses the vehicle's side transform, not run;
a second guest's holds are not kept (lost_take is the first guest's only).)
(r16, B2: menu drops in both roles, `cargo_menu_ground` (a piece in the cargo menu's ground carrier lies on the ground for every
read; the mod's moves of it wait for the release), run 20261217-120004-two-games-cargo-menudrop PASS; docs/hidden-testing.md
"r16: menu drops". Open from B2: the real pad-driven menu was never driven (the run calls the game's own carrier functions);
a mod move that waits for the release and her DROP that waits for his menu ran once in the fixer's H6 (61 s, menu closed); the
earlier 10 min / 60 s give-up is gone (r16 fixer, below); the menu's own drop-all and drops from a case or an equipment slot
are not run (the run's "drop all" is two single put-downs); the stand-in
add once left her held lost piece loose (run 114152; it then went as a plain drop); R2-A (Sam's notification and likes when he
delivers the lost piece she handed him) rests on his piece's order key after his pick-up (0x200000000098EDAC: his own
lost-cargo order), the delivery at his terminal is not run; a piece released by the menu has no entity for a moment and the
census counts it for 3 s only (`MenuLyingAt`).)
(r16, B3: lost cargo she delivers is delivered by his game too, `delivery_lost=3` (his own lost-cargo order made by the game's
handler 0x1433AF510, the terminal path at its point, his Likes, one native line, her receipt); docs/hidden-testing.md "r16: lost
cargo delivered by his game". Open from B3: the fallback paths (a refused piece, the order not made or not running, the builder
or the evaluation refusing, the 120 s timeout: his piece shown again) and the online refusal are unit-tested only; the pin while
his own terminal holds the lists (`ListsBusy`) is unit-tested only (no cheap way to hold his lists open in a run); a re-taken
twin without her lost-cargo order (her `LostOrderMake` after the keep) never happened (the add-by-id made it); the "Put it down
for <host> to deliver" line for a fresh copy is not run; the result screen's success refuses a dynamic lost order (the order
completes anyway), and its result record is not the layout `RecordLikes` reads (one run read 6124726100831: a lost job's
Likes come from the counter's growth, so a like from elsewhere in those 1.5 s would be counted too); her GONE's answer still reads "nothing of his to change" (no wire change); the real terminal menu is not
driven (`delivery 5` calls the same builder and evaluation).)
(r16 fixer, the round's review; docs/hidden-testing.md "r16: the fixer's review runs", final DLL 3862a995, all four runs PASS:
menudrop 143218 with the new H6, lost-take 143835, delivery-lost 144314, region-follow 144557. Fixed: a 'released' after his
reload is matched to her restored piece by his sid (it carries her pre-load slot); the keep runs only for a host whose CAPS3
say kCap3CargoCarry (a v1.0.10 host with lost_take=1 by hand keeps the old behaviour); takes / gives the game runs late are
watched 60 s past the keep's cap (adopted, or deleted when the hold ended or a copy is on her Sam) and a late twin is never
taken for the given copy; the twin scan keeps only usable candidates (the cap of 128 is never spent on far pieces); a refused
twin's refusal is tied to its cargo id and ends when it leaves its slot; no baggage call during a cutscene in her game (the cap
moves on, at most 3 min); a piece is in the menu's column only when its slot's carrier is the menu's ground carrier; a move
never goes ahead on a piece still in the carrier (open menu: it waits; closed 60 s: the game's own release, 3 tries); her DROP
waiting for his menu is kept by his game (her outbox gives up after 180 s); `LostOrderMake` only with delivery on; the
lost-order handler is checked right before its call and turned off for the session after a fault (its SRW lock); a lost
job's Like count past 2000 shows no number; the area follow's and the arrival snap's landing go to his side with
follow_tp_beside. Open from the fixer: everything in the fixer table's "Not run" list (unit tests only: a late landing, a
v1.0.10 host, the cutscene wait, a wait past 180 s, the arrival snap at his side, the area follow with held cargo); no move-fade
gate for the keep (the fade has no checked "active" read; the cutscene gate covers the story pulls); the lost job's Likes are
still the counter's growth over about 1.5 s (a smaller batch of others' likes in that window would still be added).)
(v1.0.11, round 15 / r15: the guest's drops become real pieces in the host's world (the cargo ledger, `cargo_drop`), the guest's
deliveries (her whole entry as one delivery, `delivery_group`; lost cargo delivered once, `delivery_lost=2`), lost cargo on by
default with her CARRY (`lost_take`), the guest's backpack customization kept (`guest_state_backpack`), with the r15 review
fixes; final regressions of 2026-12-14 in docs/hidden-testing.md "r15: the fixer's review runs". Keys off in v1.0.11:
`cargo_gone_delete` (the r15 review: only a dev stand-in proves it), `cargo_hold_keep` / `guest_order_relay` /
`delivery_likes_credit` (not built), `carrier_ride`, `carrier_copy` (not built), `carrier_spares`. Vehicle beds and floating
carriers: "Later" below.
v1.0.10, round 14 / round 50 r14: the Discord reports on carriers and sledding, the passenger's backpack, the guest's Odradek
scan, the delivery's Likes, lost cargo, the prepper's deliverables, and the user's request for the guest's saved state, with the
round 14 review fixes; final regressions of 2026-12-14 in docs/hidden-testing.md "Round 50 r14: the fixer's review runs and the
final regressions". Keys off in v1.0.10: `carrier_ride`, `carrier_copy` (not built), `carrier_spares`, `lost_take` (on by default since 2026-12-14,
the user's decision, r15), `delivery_likes_credit` (not built), `guest_state_backpack` (reserved; built and on by default in r15, B4).
v1.0.9, round 13: two Discord reports (the guest shown as the hologram or the marker on the host's screen; the guest's own
character body throwing her Sam into the air), friendly-fire gunfire against a partner drawn as anyone but Sam
(`shots_partner_aim`), and the round 13 review fixes; final regressions of 2026-12-12 in docs/hidden-testing.md "Round 13:
the fixer's review runs".
v1.0.8, round 12: GitHub #32 (the stuck "connecting" icon), #36 (the host picks up the guest's drops), #37 (order cargo once,
her pack across loads, no reload on his order start), shared MULE and BT health, and the round 12 review fixes; final
regressions of 2026-12-11 in docs/hidden-testing.md "Round 12 review fixes and final regressions".
v1.0.7: GitHub #33, #34, #35, the cargo pick-up fix, the #27 follow-ups, three players (presence first), friendly visits,
and the round 11 review fixes; final regressions of 2026-12-10 in docs/hidden-testing.md "Round 11 final regressions".)
The research notes and run ids behind them are in the session notes; the run directories are under `build-testenv/runs/`.

## The guest crash after a far jump from an enemy camp (seen twice, cause open)

* The guest's game died about 1 s after a 440 m teleport away from a MULE camp with mirrored enemies: ds.exe+0x38F8EDB, read of
  0xFFFFFFFFFFC00060 (run `20261223-072700-two-games-enemy-hit`, v1.5.0's code; its rerun passed). The same stack in
  `20261206-100320-two-games-enemy-own-lethal` (0.51.0, 464 m). No other run of about 58 of this kind had it. Left open on purpose
  for a later release.
* Read in the code, not proven: the game's allocator is asked to free the pointer -1, from the clearing of a D3D12 command context's
  hash map (entries of 0x48 bytes, the pointer at +0x18) around Present. Who writes the -1 is not known, nor whether the mod does.
* A stress scenario (the jump there and back, over and over) went through 8 cycles on v1.5.0's code without the crash (its run then
  ended on its own check that no mirror is left). It, the dump and the scripts are in the main checkout's
  `build-testenv/crash-38F8EDB` and `build-testenv/runs` (not in git). Not compared with v1.0.19 yet.
* v1.5.0 was released without repeating `three-games-rope` on its last code (not enough free memory); last pass:
  `20261222-231912-three-games-rope`, before the last rope fixes.

## Later (the user's decision, 2026-12-14): shared cargo on a vehicle's bed or a floating carrier

- Not in v1.0.11: cargo either player puts on a vehicle's bed or a floating carrier is synced as in v1.0.10 (nothing new).
  The user stopped this part of round 15 ("keep that for later"). The stopped work is saved outside the repo (session
  scratchpad `r15/b5saved`: `b5-only.diff`, the holder probe scenario); the CAPS3 bits and BAG1 types it used are not
  reserved. Her DROP how 3 / 4 (unloaded / off a carrier) exists on the wire but no run covers it.

## r15 cargo ledger (B2: `cargo_drop`; coop-session.md "Cargo she drops, picks up or loses")

Built and on (runs in docs/hidden-testing.md "r15: cargo ledger"): her PICK / DROP / GONE, the host's ledger, made / moved
pieces for any drop at any distance with her condition and a material's amount, his_first, the story lock, the pack clean.
Open:
* **Not built**: the host's store guard on his own shared pieces and the guest's refusal of shared pieces into a vehicle,
  locker, post or MULE (the line "Cargo you share with <host> can't go in there yet" exists, nothing posts it; mule_theft's
  detour is shared and ready for a second pre-test); `cargo_hold_keep` (HOLDS re-sent, a grace on her reload; kCap3HoldKeep
  0x20000 allocated, never set) and `cargo_hold_order`; GONE "spent by the resource ledger" (B3's ledger never tells B2); the
  census' centre pass (her census still centres on her Sam).
* **Not proven by a run**: a real throw (world_cargo 11 stands in), a vehicle unload / carrier take-off (DROP how 3 / 4 are
  read from her holder at the drop), a material amount other than the fresh piece's (both were 200 in the run; a made piece
  now takes at most his fresh piece's amount), the ledger full (192) and the outbox overflow (unit tests only), her pick-up of
  a piece made for her drop (unmade; the census path did this before and is skipped now).
* **Off by default** (r15 review): `cargo_gone_delete` (her GONE used up / destroyed deletes his held piece). Only a dev
  stand-in proves it (run `20261214-142835` leg F: dev wear to 1 % and a dev delete); no hidden step really uses up or destroys
  a held piece. Off: his piece is shown again where it lay (a used-up consumable can then exist twice). Needs the user's yes
  and a run with a real use-up / destruction before it goes on. 'destroyed' now also needs her slot gone (a worn piece she
  stored in her sandbox's locker is not destroyed).
* **r15 review fixes not run in a game** (unit tests and code reading only): the host keeps her holds across a link drop
  (hidden, his pick-up refused, re-checked by her first CARRY after the link is back, released after 5 minutes without it) and
  across a reload of his world (his piece found again where it lay and held again, re-checked by her next CARRY); the per-slot
  sequence now counts per game process of hers (a reused slot after her world changed is decided again, never answered from
  an old record); held entries free themselves when the hold ends and a full ledger never deletes her copy when he has nothing;
  her PICK while the piece for her DROP is being made deletes the made piece when it arrives; the 256 nearest ground pieces are
  read (was: the first 256 in slot order); her CARRY reads each storage piece once (a per-slot memo). Run in a game: the
  per-process sequence (her PICKs numbered 1, 2, 4, 5, 6 across tracks, run 20261214-170919) and the story lock's co-op gate
  (run 20261214-172023). Not hit by a run: the PICK bound by the table's piece where hers lay (the leg D race of run
  20261214-171320; the final leg D's PICK came while her census still listed her slot).
* **Residual duplicate paths** (not fixed): a pick-up her 4 Hz read of the ground pieces within 8 m misses (a piece that came
  that close between two 1 Hz census reads) is tracked silently, and her later DROP of it makes a second piece while his
  original stays (fix: send a PICK with where it was first seen, or a twin check before a make). The copies of his
  non-consumable kit each load gives her are made real for him when she drops them (B2 made this any distance; before 120 m).
* **Server (not fixed, needs RE)**: whether his game later uploads a piece made for her drop as lost cargo
  (`otgc_put_wasted_baggages`) when it is destroyed. RE (docs/world-sync.md "Cargo she drops"): only the destroy handler
  0x142C692C0 appends, and only for a piece with +0x204 0x100 / 0x200 or +0x20C 0x4000; the mod sets none and every made piece's
  bits are logged (none was set in the runs). Not known: whether the game sets those bits on a made piece it loses later (the
  same as for his own lost cargo). The gate is not installed on a host in real use, so a host-side drop of that request needs
  a gate change first; setting the exclusion bit +0x208 0x1000000 needs RE of its other uses. Not done for v1.0.11.

## r15 guest delivery (B3: `delivery_group`, `delivery_lost`; coop-session.md "Deliveries (r15, B3)")

Built and on (runs in docs/hidden-testing.md "r15: guest delivery"): her whole entry as one delivery (DLV2) with his Sam's
pieces joined at the point, the reason lines and the order hint, lost cargo delivered in her sandbox with his held piece
deleted, the proxy tag retry, 32 hand-over pieces, F11's give-up rules and job timeout, mem::Rd / WriteProcessMemory in
delivery.cpp. Open:
* **Not built**: `guest_order_relay` (her own orders counting for the host; OREQ / OANS BAG1 23 / 24 and CAPS3 0x80000
  allocated, never set): his game would have to accept and run an order it does not have. `order_mirror_all` and the shelf
  share (his order cargo taken straight from a shelf by her): she takes it from his ground. (`delivery_lost` mode 1 is no longer
  needed: r16 B3's mode 3 has his game deliver his held piece through his own lost-cargo order, made by the game's own
  handler.) The Likes credit for lost cargo through CRD1 (`delivery_likes_credit` 0, unbuilt; mode 3's completion credits
  the destination's Likes in his world instead): a lost-cargo completion credits the order's client (0x142E12C80) or an
  online account (0x142E12DE0); a host-side add has no client and 0x142E07580 also writes the likes stat 0x1A. Standard
  orders with keys past 32 bits are not proxied (`OrderIdOf`).
* **Not proven by a run**: the real terminal menu (pad-driven; the dev ops call the same builder and evaluation through the
  same detour), a DLV2 with her pieces from the default pick-up (the DLV2 run sets `cargo_spawn=0` on the guest, so her pieces
  came through the request path), the online lost-cargo refusal ("<host> delivers this lost cargo") and the guest-lock deselect (unit tests
  only), the 120 s job timeout, a late completion after she gave up, her own kept copies (sid 0) in a group,
  `two-games-delivery-likes` after r15 (pinned to `delivery_group=0`, not rerun).
* **Case B of the Likes report** (her own standard order completed in her sandbox gives the host nothing) stays open with the
  relay above.

## GitHub #32: the host's "connecting" icon stays on (round 12: cause found and fixed; one case still open)

- **Fixed in round 12** (`login_ticket_guard=1`, default; docs/world-sync.md "The connecting icon (#32)", round 12).
  - The cause: the game's Steam login manager sets its login state 3 on any Steam ticket answer. Its callback 0x1434714A0
    checks neither the handle nor that it waits for one.
  - Two games on one Steam account see each other's answers. So the guest's login turned the host's state 7 (online) into 3
    while his login task was already done.
  - The next login retry then started an attempt that never ran: +0x309 stayed 1 and the icon stayed on. The retry comes
    when Sam enters another region (a teleport, leaving a shelter, driving), once the game's retry delay has passed.
  - The guard lets the handler run only for the game's own ticket while it waits for it.
  - Runs: `20261211-184017-two-games-login-stuck` (guard off) reproduces the user's stuck icon of 2026-12-10 15:41 (login
    state 3, login task 3, still ON after 60 s, gate dropped 0). `20261211-184405-two-games-login-ticket` (guard on): the
    guest's answer is ignored on the host, his login stays 7 and the icon stays off on both games. Saves unchanged and 0
    game-server writes in both. Final regression: `20261211-220143-two-games-login-ticket` PASS.
  - The gate's `gate dropped 1` in the user's log was a ladder's RegisterNew 86 s earlier, unrelated.
- **Still open.**
  - The original Discord reporter played on two machines and two accounts (as far as we know); their log was never seen.
    - The fix covers the case we reproduced: two games on one account, as in the Local Test.
    - A game alone on its account gets a stray ticket answer only if something else in that process asks Steam for a ticket.
      This was not observed.
    - If a reporter's log still shows `still ON` with `ticket answers ignored 0`, it is another cause; the probe line names
      the input and the login task state.
  - An attempt that is already stuck is not cleared (no recovery path was added; the guard stops the stray state 3 that
    causes it).
  - `gate_host_vanilla` is built but stays 0, because no run drives a structure call inside a mod scope on the host.
  - The generic-send backstop still only logs and drops; it does not give the task the game's own failure path.
  - HUD page 0x15 is not identified.

## GitHub #36: the host picks up the guest's drops (round 12: fixed, `cargo_give=1`)

- Proven: a drop of her kit item (made in his world) and of his handed-over piece (his real piece moved), each picked up
  with his pad, her copy gone (`20261211-200053-two-games-cargo-give`; again after the review fixes in
  `20261211-215159-two-games-cargo-give`, which also shows a case of hers that is not gear staying a prop).
- Round 12 review fixes (docs/coop-session.md "Her drop, a real piece for the host"): a piece is made only for gear from her
  kit, once per piece of hers (`GivenSet`); a piece naming one of his pieces is never made; his piece taken onto another
  carrier sends TAKE too; a link drop keeps the gives; her reload leaves a made piece in his world (never deleted then); her
  kit / pack snapshot forgets a piece he took. Unit-tested; only the "not gear" refusal and the snapshot line were seen in a run.
- Open:
  - Throws, vehicle and cart cargo, drops outside the census radius (still props); a real two-PC session.
  - Her cargo that is not gear (materials, a case she picked up in her copy of his world) stays a prop for him even near
    him, unless it names one of his pieces (then his piece is moved). Moving his piece from where she picked hers up (her
    pick-up place sent with the census) would close this; not built.
  - A piece he never picks up stays in his world (accepted game state), also after her reload or a link drop.
  - Whether his game later uploads a made piece lying in his world as lost / wasted cargo (`otgc_put_wasted_baggages`) is not
    known: no run reached such a write and the request's builder was not traced (Ghidra: the request type registers at
    0x1432B5040; its callers 0x142DECAE0 / 0x142DD9680 / 0x14348BEF0 are generic). A made piece carries no mark.
  - A pack piece she picked up in her copy of the save comes back after a load although her new world has it lying too.

## GitHub #37: order cargo once, her pack across loads (round 12: fixed, three keys default 1)

- Proven (`20261211-195859-two-games-order-once`): her load copy of his order cargo deleted; her start of his Order 3 refused;
  her pack back after his follow save, his extras removed; his order start makes no follow save.
- Open:
  - Her real terminal's accept was not driven (the run calls the game's own order start, which her terminal uses).
  - Sub / standard orders were not run (same id list).
  - A material piece's amount and a piece's wear are not kept (a piece comes back new).
  - The user's 15:36 rollback was a down-rejoin load (his pack copied): covered by the same pass, not run as a down-rejoin.
  - An order start no longer syncs her story at once: her game gets his order with the next follow save another change arms
    (his next completion, fail, section or world progress; not a plain save of his). The D2 mirror covers main orders; a
    sub / standard order has **no native order-list entry, map marker or compass destination** in her game until then.
  - She accepted an order before the host did: its cargo stays hers when he accepts it too (round 12 review fix, `OnceHersFirst`,
    10 s on her Sam while his ORD1 lacked it); both then carry that order's cargo. Unit-tested only.

## GitHub #27 follow-ups (teleports)

- Done 2026-12-10 (b-open):
  - Her own Game Over / the host's Retry / New Game together teleport is HELD while the room guard refuses, at most 5 min
    (`GuardedTpStep`, `kGuardHoldMaxMs`; it was already in v1.0.6, this note was stale). Rerun: `20261209-234502-two-games-guest-gameover` PASS
    (under the fade). The hold itself is unit-tested only (a hidden run cannot leave a room).
  - The fast-travel follow when the host SITS in his own private room after his trip (still in it 30 s after his FAST end):
    `ft_room_offer=1` makes it the hold-F offer once he is out, never a late automatic teleport (it waits at most 5 min; no 90 s
    offer while he is in there). Built, unit-tested; **default 0**: no hidden run gets a fast travel to its end (the host's game
    stays black in PrivateRoom|FastTravel|Setup, runs `20261204-155036` / `-160842`). Flip it after a Local Test: the host
    fast-travels, sits in the room over 30 s, walks out; the guest should get the offer, not a teleport.
  - The fade over the faint regroup: `20261210-001451-two-games-host-faint` PASS (both regroups covered, faded in 0.71 s).
  - Reruns after the v1.0.6 change, all PASS: pull-kind1, pull-beat, relay-kind1, relay-script and relay-script-alone (these
    two now set `cut_short_s=0`: their row 59 is 14 s, under the default 15, runs `-235606` / `-235726` FAIL on that),
    pull-guest-first, follow-prologue, fragile, fragile-host, follow-rows3, guest-gameover, section-follow (run ids in
    tools/testenv/protected-runs.txt).
  - The launcher's Local test files carry the launcher's own character choice (`my_character`; runs of 2026-12-10 had the
    host as Mama and the guest as the child Sam), so scenario lines must not name the character: `two-games-host-faint` and
    `two-games-fasttravel-follow` (the only scenarios with such lines) now take any character.
- Still open:
  - A pending move dropped by the room guard as someone leaves a private room is covered by unit tests only. A hidden run cannot leave a room.
  - The fade over the fast travel follow and the section arrival's snap is built but not seen in a run: fast travel never ends
    in a hidden run, and in `20261210-000556-two-games-section-follow` she landed at his position (no snap, so no cover).
  - The host's story-cutscene plan (CUTPLAN) still teleports the guest across the map for long story cutscenes.
    - This is by design for 1:1 story sync.
    - `cut_follow_max_m` is built, default 0 = no limit. Set it if players find long cutscene pulls unwanted.
  - The game's FadeOutScreen leaves some HUD lines visible over the black (game behaviour).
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

## MULE and BT health sync (round 12, r12-health)

- **Fixed in round 12:**
  - MULE health, stamina and sleep are mirrored by the game that runs the MULE (`enemy_vitals=1`, default).
  - A hurt gazer is lowered in the other game (`bt_hp=1`, default). Release round 20 adds both players' damage up (below).
  - Details in docs/enemy-sync.md section 41. Runs `20261211-205606` / `-210503` (MULEs) and `20261211-205812` /
    `-210653` (BTs); final regressions `20261211-220516-two-games-enemy-vitals`, `20261211-220705-two-games-bt-hp`,
    `20261211-221349-two-games-enemy-hit` (enemy_vitals=0 pinned) and `20261211-221055-two-games-bt-kill`, all PASS.
- Not seen by a person in a real two-PC fight.
- MULEs: not tested with real weapons (test hits and test writes, not a rifle burst). BTs: see release round 20 below.
- WW1 soldiers: their vitals are read only and never written.
- A guest on her own real save gets no gazer health, the same as kills.
- **Release round 20 (r20, B2), "BTs health isnt synced between players":** both players' damage to a gazer adds up in both games
  (`bt_damage=1`), a partner's kill counts next to you (`bt_kill_near=1`), the Octopus is linked like the Quad and her catcher ends
  with his (`catcher_end=1`). docs/enemy-sync.md 41.4, docs/coop-session.md "Catcher fights after a capture", docs/hidden-testing.md
  "r20: B2". Open:
  - **A catcher only one player has: the user must decide.** Sharing it means making a catcher in the partner's world; on the host that is
    his real world. Today only the guest sees a body for his Quad (no fight).
  - Whale and Ghost catchers: never seen live, no body on her screen, their life field only assumed. Not in the default types.
  - The Titan stays opt-in (the user's decision), and no seed reaches one.
  - Hunters (the tar figures): the mod has no shared life for them.
  - The Octopus body on her screen when only he has one (`catcher_puppet=2`) was never seen in a run.
  - Both players hurting the same gazer while the connection is down: both copies end at the lower health, not the sum.
  - No gun was fired in the runs and no person has watched a shared fight. Real calls of the game's damage function: each player's
    blood bullet and the guest's blood grenade on a gazer, and the guest's two blood grenades on each catcher. Test writes: the hits
    that crossed on the link, the combined kill of a gazer, the host's own damage to a catcher and the hits that brought the
    catchers down. So not run: a real host hit on a catcher reaching the guest, and a combined kill by real hits.
  - A link drop only one side notices (the review's phantom kill, fixed in `btrules::DmDecide`) is unit-tested only.
  - A second guest: no BTDM and no catcher link, as for all BT and enemy sync.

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
- A piece he carried in, or whose copy she had taken, is now made in her world as a real piece (`cargo_spawn=1`, the v1.0.6
  Local test report). Proven with her pad pick-up (Y, twice), his pick-up deleting it, and his second drop.
- Not tested:
  - a real throw
  - his piece rolling on
  - a piece he picked up from the ground where her copy had gone (unit-tested only)
  - non-order cargo she picks up from a made copy (a free copy in her sandbox; the host does not grant it)
  - a world reload or link drop during a follow or while a copy is being made
- Origins are learned only from pieces first seen on the ground, never from a piece he carried in and dropped (review fix, unit-tested).
- The host still sees the guest's moved pieces as props, by design.

## GitHub #35 follow-ups (the guest's title from its first frame)

- Fixed and proven hidden on the launcher's Local test files (`guest_title_early`, default 1; runs `20261209-223100` / `20261209-223524-two-games-guest-title-early`).
- Not proven: a real two-PC session, and a guest whose mod stops before its first tick (EmergencyStop puts the game's menu back; unit-level reasoning only, no run).
- The title page's fade-in frame (E0) shows no items at all; the label and Quit Game appear as the menu fades in. That is the game's own fade.

## GitHub #34 follow-ups (the rain hood only on porter suits)

- Fixed: Sam's raised hood is drawn only on a porter-suit body (`hood_suit_only`, default 1; docs/real-partner-body.md
  section 50). Proven hidden on the launcher's Local test files with Fragile (porter suit) and Mama on both screens, and on
  the self view of Deadman and Die-Hardman (runs `20261209-225204`, `20261209-230442`).
- The porter-suit list (`body_fit.hpp kPorterSuitIds`: 1, 2, 15, 16, 23, 46, 52, 53) comes from the table and the tour
  frames. Not run under the gate: the porter (2) and its variants (52, 53), Higgs' porter disguise (46), `sam_mule_flutter` (23).
- Not proven: a real two-PC session; a hat other than cap00 in the rain on a non-suit body.
- The hat in the rain is decided from `my_character`, not from a body shown through a debug self-view swap: in run
  `20261209-230442` (`S2`) Mama's cap prop showed on a swapped-in Die-Hardman, whose own mask should hide it. Players
  cannot swap bodies that way (the room outfit swaps Fragile's bodies only, which keep it), so it is left as is.

## The guest shown as the hologram or the marker (round 13, Discord report: fixed, three keys default 1)

- Fixed (`body_wait_stopped`, `body_pause_defer`, `body_recover`; docs/real-partner-body.md section 53): no hologram while her
  game is stopped and her character is not known; no partner body load while this game is stopped, and the stopped time not
  counted; load timeouts transient and the chain climbs back to the real body. Runs in docs/hidden-testing.md "Round 13".
  Review fix: a partner slot's failed load still falls back at once (transient refusal), not after 3 tries of 20 s each.
- Open: a climb at a body that still cannot load removes the hologram or marker before the real load proves itself, so each
  such climb shows no body for one or two load timeouts (about 20-40 s), up to 5 times a world and again after every new
  world or link session. Loading the real body while the hologram stays up (swap on live) would remove that; not built.
- Not run: the second partner's slot with a forced load timeout under `body_recover` (unit-tested only).
- Not known: why her game sat 611 s in a system pause after her late join (host 127-738 s). Our scene hold blocked input only
  during his cutscenes (658-704, 720.66-728.95) and lets pad A, Enter and Space through; her pause ended 0.33 s after his lift
  cut-in ended, which may be a coincidence or a press of another key our hold swallowed. Needs her log of such a session. The
  hidden repro of the order played after 5 s; a room cutscene (his flashback) during her loading screen was not tried.
- Not proven: a real pause menu (a hidden run cannot open it by pad; `body_chain 5` only marks this game as stopped), so a real
  streaming stall and the held load clock never ran in game; a real 20 s load timeout; a two-PC session.
- With `body_wait_stopped` the host sees no body (not the hologram) while she is stopped with her character unknown: her real
  character could come sooner only if it were sent before her first joint frame (not built).

## The guest flying in the air (round 13, Discord report: fixed, `body_collision_off` default 1, `self_throw_guard`)

- Fixed (docs/real-partner-body.md section 54): the self body's collision is turned off at its realize (it was solid, spawned at
  Sam and placed on him every update: cliff_fbk and security_v02 threw Sam; runs in docs/hidden-testing.md "Round 13: the flying
  guest"). The throw guard turns a body that still moves Sam off for the world, then for the session.
- Open: the partner bodies keep their physics instances (17-18 on these cinematic bodies) because the partner capsule needs the
  entity's collision flag. Whether they push the other player's Sam besides the capsule was not measured; a fix would turn off
  only the parts' physics and keep the flag (a new key, checked with the `collision` scenarios).
- Not run: the reporter's 118-194 fps solo; bodies beyond the four measured; a false guard trip on a real fast move on foot.
  Review fixes: the guard's jerk test now compares velocities and skips steps around an uneven frame (one hitch counted two
  jerks before; unit cases with hitches, no run with real hitches); a body whose collision cannot be kept off respawns at most
  once a world, then waits for a new world; the self body's use of the collision switch no longer turns off the solid
  vehicle copies on a fault.
- Not built: the self body's collision switch shares the solid copies' byte check, so a fault on a vehicle copy still turns
  the self body's switch off too (the other direction is separated).

## Co-op session: a Retry whose new player lands at the same address (found in round 13)

- `coop_session.cpp` `wait_world` takes a load as done only when the player entity's pointer or guid differs from the one
  before the load. In run `20261212-023233-two-games-self-body-reload` her Retry 2 loaded in 4 s but the new player came back
  at the same address (`0000041AA3524000`), so "in the world" was never logged and the teleport to the host did not follow
  (the step timed out at 90 s). The same scenario passed before and after (`-004656`, `-023621`). A real guest would stay
  where the checkpoint put her after such a Retry. A fix would also accept "a load seen (game::LoadOrSetup) and over" after the
  player gap; not built (it needs its own runs).

## GitHub #33 follow-ups (the character body slow to appear)

- Cause (the user's v1.0.6 Local tests): not the partner body (0.03-0.35 s loads) but each player's OWN character. Its first
  spawn started inside the world's load and either hung (the 20 s timeout, then 10 s: 25.7-26.7 s) or was removed with the
  old world (then 10 s: 8.2-8.6 s). docs/real-partner-body.md section 8.9.
- Fixed (`body_load_fast`, default 1): the self spawn waits for the load's end; a load resident but unfinished for
  `body_stall_ms` is a stall; 0.5 s after a body the game removed. Proven hidden with the host Higgs and the guest the
  Prepper: 7.89 s -> 0.47 s (runs `20261209-232441` v1.0.6, `-232611` pinned, `-232923` default).
- Not proven: the 20 s hang itself never happened in a hidden run, so the new resident-stall check (the safety net for it)
  has not fired in game; a real two-PC session; the other bodies (only Higgs and the Prepper were run).
- Not done: preloading the partner's body before the link (the partner body waits only for the first joint frame,
  0.1-1.9 s after the load; no case for it in the logs).

## Private room together (GitHub #2, dropped)

- Dropped at the user's request in #27. The code was removed in v1.0.6.
- Route L (a follow-load of the host's in-room save) is the known working way in, if it is ever wanted again.

## Friendly fire

- **Gunfire hits on the partner (fixed in round 13, 2026-12-12; was open since 2026-12-11).** A partner drawn as anyone but
  Sam has no physics shape the reticle's ray hits, so the game aimed past her and the rounds missed by 0.6-0.8 m (real
  players too, whenever the partner was not drawn as Sam). `shots_partner_aim` (default 1) re-aims our rounds onto her:
  `two-games-ff-shots`, `two-games-ff-off`, `two-games-shots` and `two-games-ff-melee` pass again (docs/coop-session.md
  "Friendly fire", the partner aim). Still open: the shooter's own tracer line was not checked on screen; long range, a
  moving partner and shotguns not run; a third player's body is not aimed at; rounds that reach an item the victim carries
  (`ds_player_inventory`) are kept on that item, not on Sam (the game's own rule for any bullet). That is most of the host's
  rounds at the guest in every run (0-4 on her of 7-12 that reached her; her stamina 1000 -> 956 at best), so friendly
  gunfire at a guest carrying cargo does little to her. Whether the item takes damage from them was not looked at. The
  scenario's C' now needs at least one round on her Sam (review fix); with the earlier hit rates (2 of 4 runs had none on her
  in one burst) it fires two bursts and may still fail by chance.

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

- `carrier_ride` stays 0. Round 50 (r14): the game's own ride now runs in hidden runs: the dev realize (`carriers 11`, the game's
  place mode setter, mode 1) puts a stored carrier into the world; the prompt shows only while Sam pulls; pad A is "Ride Carrier".
  Run `20261213-174731` had the host sled 39.9 m with the guest seeing it and his body seated on her copy.
- Open: once the partner body was seated on her copy (carrier ride's SEAT), no carrier slides under the guest any more, on the slope
  or the flat, mirrored or her own, re-realized or not (runs `20261213-175456` .. `181534`); without the seat hers slides
  (`20261213-180759`, `-182000`, `-182258`). Not known yet: what the seat placement (player_sync's realbody::Move onto the carrier
  through `carshare::RiderTarget`) leaves behind. Ideas: the realbody standing in the cart's collision; the game counting the
  partner body as a cart rider. Next: read the cart's ride / slide update for what a second character on the seat changes, or
  seat the body with its collision off; then two-games-carrier-sled (it fails at D today) and flip the default.
- Open: her ride on a copy his frames pose (one rides while the other drags, decision (d)) ended after 0.9 s (run
  `20261213-174731`).
- Open: carrier_copy (the host sees a carrier only she has out): not built. The guard only stops her frames from moving his
  stored copy; a display copy would need a carrier actor spawned in his world (no safe spawn found this round).
- Open (r14 review): **a carrier taken out during the session is not shown to the other player in either direction.** The mirror
  needs the carrier deployed in BOTH worlds; one the host takes off his back, out of a garage or builds is still stored (or does
  not exist) in her copy, the guard drops his frames for her stored copy, and spare adoption needs `carrier_spares` (0). So a
  player sledding on a carrier just put down is seen sledding on nothing. Next: prove carrier_spares alone (her side), then
  carrier_copy (his side).
- Unit tests only: the guard's take-back after her frames stop, the apart deny, and (r14 fixer) the apart resume (her frames
  after a stall over 3 s are posed again when she already owns the carrier). A leg that mutes her CAR1 (`carriers 14`) while she
  pulls 20 m would prove it.
- carrier_spares (her spares for his new carriers) is its own key now (default 0); regression `20261213-183455` PASS with it on.
- The game's pad X attach on a carrier builds an OTGC `set_mission_progress` write (vanilla; the gate drops it in hidden runs, and
  it fails a run's 0-writes check), so the scenarios use the dev pull. In real play it is the game's own request.

## The passenger's backpack and cargo (round 50, Discord report: partly fixed, three keys default 1)

- Fixed: the carried passenger's own pack is hidden on both screens (`ride_pass_pack`); the cargo menu refuses his moves to the
  ground, onto the vehicle and off it (`ride_cargo_guard`); the driver's own pack in the vehicle's slot type 69 is no longer vehicle
  cargo (`vehicle_cargo_seat`). Runs `20261213-191549` and `20261213-211035-two-games-ride-truck-pack` (defaults) PASS;
  regression `20261214-010607` PASS. r14 fixer: the host's dev load (`vehicle_cargo 3`) skips its byte check of the menu move
  when store_guard's detour is on it (`storeguard::Hooked`; seen in `20261214-010115`), dev and hidden runs only.
- Open: the grab / throw / put-down actions outside the menu are not guarded. Reachable only with a pad the game reads itself
  (DualSense, Steam Input, HID): the carry mask covers XInput, the keyboard and the mouse. Next: find the cargo actions' TryStart
  through the action context's slots (0x1427A4970), as the ride action was found, and refuse them while carried; or zero the pad
  state after the game's pad reader while carried (C2, keeping the Start tap and the X / B exit).
- Open: the driver's own pack drawn in the passenger seat on the driver's screen (B2: needs a per-slot hide, not RE'd), the
  passenger's screen drawing the driver's slot-69 cases as STM1 props (B3), the tumble spill of a carried passenger's cargo (never
  reproduced).
- Ask the reporter: the cargo menu or a button press in the seat; truck or roadster; who drove; keyboard or which pad; did cargo
  land on the road, in both worlds or one; a Collect-logs bundle.

## The guest's Odradek scan (round 50, Discord report: cause not found, watch on)

- In hidden runs the guest's real RB scan works every time, as Fragile with the self view and as Sam (runs `20261213-192611`,
  `20261213-192755`). `odradek_scan_watch` now ships on, so a tester's Collect-logs bundle shows each press (`R1 press #n: own scan
  started` or `R1 pressed, no scan ...` with the native trigger's gates) and each scan's steps.
- r14 fixer: a start the partner's scan made on her Odradek in the same tick is no longer counted or credited to an RB press
  (run `20261214-010819`), so a bundle no longer shows a scan of hers that did not happen.
- Seen, not proven harmful: the host's scan arriving while her marks are up restarts her wave and survey at his origin (`own marks:
  the partner's scan ... was started over our own marks`). With both players at the same spot it looked the same. If a bundle shows
  her marks vanish when his scan lands far away, the critique's fix is a key that makes a partner scan wait until her marks end.
- Not testable here: a DualSense / Steam Input pad (the R1 probe reads XInput only), the keyboard scan key, the tester's story
  state (a blacked-out BB pod disables the scanner).
- Ask the tester: no arm animation at all, a pulse but no marks, or the host does not see it; did the host's scan work at the same
  moment; pad or keyboard (which pad); which character; a Collect-logs bundle after a few presses.

## The delivery's Likes (round 50, Discord report: case A fixed, `delivery_likes_show` default 1; case B not built)

- Case A (her terminal delivers HIS order): his game always counted the Likes, silently (probe `20261213-213528`: 592). Now
  shown on both games (run `20261213-214513`; regression `20261214-005652`). The result record his completion pushes stays in his results list until his
  next result screen (the game's own; not cleared by the mod: watch a tester's bundle for a late result screen).
- Case B (a standard order she accepts and completes in her own sandbox): nothing credits him. Planned: a guest detour on the
  completion wrapper 0x143348EE0 (her counter before / after; never an order DLV1 touched, never his ORD1 orders), CRD1 on BAG1
  type 16 with a ledger deduped across loads, his game adding them through 0x142E131E0 with the game's own info-log / pop
  flags. Only the key `delivery_likes_credit` exists (a stub, default 0). A test needs a standard order she can start at story
  13 (none proven in the story pack).
- Ask the tester: was it his order she delivered at the terminal (case A, now shown), or an order she took herself (case B);
  a Collect-logs bundle from both.

## Lost cargo (round 50, Discord report: built, `lost_take` default 1 since 2026-12-14, the user's decision)

- Cause: the table refused her claim for anything but his order cargo, so his copy stayed on his ground. `lost_take=1` holds
  his piece for her (hidden, his pick-up refused, her drop moves it there): run `20261213-221453` PASS; regressions cargo-give
  `221743` and cargo-follow `221953` pass.
- Default 1 (the user decided 2026-12-14: "Turn it on"; r15 runs in docs/hidden-testing.md "r15: lost_take on by
  default"). Known gaps that stay: it widens "only ORDER cargo is host-owned" to every world piece; his game still draws the held piece's floating
  "Lost Cargo" label (the model is hidden, the label is a separate HUD element, not found); her copy gains an order key at her
  pick-up (her game's dynamic lost-cargo order: cargo_strip / order_cargo_once may treat it as order cargo at her next load, not
  run).
- r14 fixer: the can-move detour reads the game's move list fault-free (mem::Rd / mem::Read) and stores the refusal with
  WriteProcessMemory (run `20261214-005242`). The guest's saved pack leaves out a held piece only when her piece in that slot is
  itself a pack piece (unit-tested; no run had a same-code pack piece).
- r15 (B1): the case fix (every case but story cargo is held: materials and toxic gas were refused before), her CARRY (BAG1
  type 17, CAPS3 kCap3CargoCarry 0x8000) decides each hold, the world epoch re-check (her reload or a world-ready edge keeps a
  hold she still carries; her reload with a hold open is handled, type 15 stays reserved), 32 holds, the second guest's CAPS3
  masked (runs `20261214-115201-two-games-lost-take`, `20261214-115631-two-games-cargo-follow` PASS). Unverified: the carrier code 5 is never produced (vehicle and cart carrier types not known; each non-Sam carrier type
  is logged once), a natural world-ready edge without a reload (only `world_cargo 9` stood in), whether WorldReady drops on a
  native death retry, a held piece in her own vehicle.
- Fixed in r15 (B3, `delivery_lost=2` default): her delivery of a held copy in her sandbox deletes his held piece (delivered
  once; a piece made from server data is shown again instead): run `20261214-153928-two-games-delivery-lost` PASS.
  r16 (B3, `delivery_lost=3` default): his game delivers his held piece instead (his Likes, her receipt); "r16" in the top
  section.
- r15 review fixes (run in "r15: the fixer's review runs"): a hold survives a link drop and his reload (see "r15 cargo ledger").
- Not built: her pick-up from a MULE post / locker. (Crediting her lost-cargo delivery to him: r16 B3, `delivery_lost=3`.)
- Two PCs: each game reads its own account's online lost cargo, so many of her pieces may not exist in his world (PICKED "not
  his": nothing to sync). No hidden run can show it (both games share one account).
- Ask the tester: which piece (a lost-cargo case, a material, his order cargo); was the host near; a Collect-logs bundle.

- v1.5.3 (split screen report): with more than four picked-up pieces on the host's back a new pick-up left her copy on her
  ground; fixed by `cargo_pick_newest` (default 1), unit tests only, no in-game run. The report's second half is the label gap
  above: his held piece is hidden but its name tag stays and his pick-up is refused (1280 refused moves in one go). Not fixed:
  the label's source in the game is still not found.

## Deliverable highlight (round 50, Discord report: notices built, `deliverable_notice` default 1)

- The game's outline is the carrier's (probe `20261213-222623`: a teleport into the destination's area raises it). The cargo
  exists once, so the other player's game has nothing to outline. Now each game posts a native line when its Sam arrives at the
  facility of an order the OTHER player carries cargo for (run `20261213-223857`). r14 fixer: a line the shared 10 s limit
  refuses is tried again next tick while still there (run `20261214-005505`; two orders at one facility not run).
- Needs the user's choice: mirroring his SUB / STANDARD order starts into her world so her proxy gets the game's own outline
  (`order_mirror_subs`, `order_mirror_std`; sub orders can come with terminal cut-ins, which must stay per player; a standard
  order start outside a terminal is unproven and stalled the D2 terminal flags before). Not built.
- Ask the tester: which player lacked the highlight, and what that player carried (his order cargo, a proxy handed over, an
  order of their own); a Collect-logs bundle.

## The guest's saved state (round 50, user request + Discord report: built, `guest_state` and `guest_state_pos` default 1)

- Built: coop-session.md "The guest's saved state" (her look, kit, pack, battery, health, stamina, BB, boots and spot kept on the
  host's PC per host account and guest; put back after her first load in a new game process; an earlier save gets only what it
  has unlocked). Runs `20261213-234412` (cold rejoin) and `20261213-235044` (earlier save).
- r14 fixer (the review): the forced PUT before a load stopped every later PUT (a 1e18 clock); fixed and proven
  (`20261214-004041`: a periodic PUT after the forced one). A host that cannot answer yet (account unknown, file locked) answers
  RETRY, so a fresh state never replaces her stored one (unit-tested; not run). A rollback during her session now records that
  world's play time (`20261214-004350`). A damaged file is kept as `.bad`; a newer build's file is never written over (unit-tested).
- Open: the silver / gold suit colour lock on an earlier save does not work yet: guestcos restores her own look about 3 s after
  the load, before guest_state's verdict (8 s or later) reads "the world's" colour, so nothing is skipped. Needs guestcos to keep
  the world's look from before its restore and put the world's colour back; no run has a suit-colour leg.
- Her spot comes back only with exactly the same story key (episode, main and sub orders done): one order completed while she
  was away blocks it (by design; say so to testers).
- Done (r15, B4; `guest_state_backpack` default 1): the pack's customization (the paint, the patches, the pouches / chargers /
  balancers / loaders, the figure, the cover) is kept with her state on the host's PC and put back after every load of his save
  through the game's own commit; an earlier save takes only what it has unlocked (coop-session.md "The guest's saved state",
  her pack; docs/hidden-testing.md "r15: guest backpack"). r15 review fix: the commit runs only on a live block that reads as
  a pack layout (a lifted option waits; anything else is not written). Still open: a change she makes in the real menu (the runs
  drive the same commit from a debug action, not the menu; her menu close is the snapshot's trigger; ask testers), the partner's view of her paint and
  patches on the host's screen (gear_look), a second guest (the CAPS3 bit is first-guest only), the rain cover's level 2 item
  (the unlock test maps it to level 1's; not seen in a save).
- Question for the user (critique 28, next to the "grey starting suits" decision): a guest with NO stored layout keeps the host's
  save's pack (his patches, figure, pouches) until she changes it herself; nothing is reset to a plain pack. Keep that, or give
  a first-time guest a plain pack (the game's starting layout) instead?
- Not proven: guest 2, two PCs, health below full, a New Game, the host restarting his game between her sessions, the RETRY
  answer, a pack with pieces in it.
- Ask the tester: which parts of the pack they changed (colour, patches, the cover, attachments) and on which character; a
  Collect-logs bundle from a rejoin.

## Two players at terminals (v1.5.3, split screen report: built, `cutscene_terminal_free` default 1)

- Cause proven from the report's logs, fix unit-tested only: no in-game run. To check: both at one terminal, both delivering at
  the same time, the host's result screens while she walks (docs/coop-session.md "Two players at terminals").

## A postbox order that did not count (v1.5.3, split screen report: open)

- Order 6: neither player's postbox completed it. Likely the order needs the host's own Sam inside the marked site; not proven
  (docs/coop-session.md "A postbox order that did not count"). Next: a test at story point 13 with the host inside / outside
  the site, or the next report's `[world] host: hid N at` lines.

## Fun modes (v1.5.0, built and run on one PC)

docs/coop-session.md "Fun modes". Runs on the merged build or its lanes, all PASS: `20261222-234248-two-games-tether`,
`20261222-223020-two-games-tether-hang`, `20261222-212007-two-games-tether-menu`, `20261222-231912-three-games-rope`,
`20261222-232929-two-games-fun-modes`, `20261222-214402-two-games-fun-off`. Open:

- Nothing of it was run between two PCs. An online guest's own `session.ini` (`fun_expected` with every mode) was in no run.
- The rope is for two or three players (`fun_table.cpp`); four or more switch it off, no run has tried them. Not run: Soft and Strict, other
  lengths than 6 m, very different loads, swimming, ladders and ziplines (the rope should rest there), keyboard and mouse, one of three over an
  edge, a load while the rope is drawn, a refused "put beside the partner" while he hangs, the guest hanging in photo mode.
- Nobody has watched the drawn rope move, and it was judged by day only. It passes through rocks and cargo. A loose one sinks into deep snow.
- After a stall of more than half a second a tight rope is tied again as long as the way is then, and comes in only as they walk together:
  6 m stayed 6.9 and 9.0 m in the three-player run.
- The hold on saves while somebody hangs has only unit tests: the game itself refused the one save forced in the air.
- BONK, the pace, SHARED PAIN and MOON BOOTS were not run with three or more players. BONK not beside a cliff, in water or with loose cargo;
  the pace not against the game's own slow motion or a cutscene; the 10 % floor of SHARED PAIN has unit tests only.
- `20261222-232622-two-games-rope-look` counts as failed: the host's game built a server request of its own (`otgc_set_mission_progress`) after a
  teleport and the gate of the hidden runs dropped it. What triggered it was not found.
- There is no BIG HEADS mode: the game gives no way to do it (docs/coop-session.md "The rope and the mover").

## Split screen (v1.5.0, built and run on one PC)

docs/launcher.md "Split screen", docs/sandbox-and-local-test.md "Split screen". Runs, all PASS: `20261222-234135-two-games-split`,
`20261222-234624-two-games-split-cutscene`, `20261223-012415-two-games-split-launchervalues` (the launcher's window places, volumes and characters
on test saves). Open:

- Not run: the launcher's own `host.ini` on the real save (no save redirect, so the hidden runs cannot take it), player 1 started through Steam,
  two real controllers and above all two PlayStation ones, Steam Input, clicks and the order of the windows on a real desktop, monitors of
  different scale, and what one hears.
- Not run: the real launcher closed and opened again beside two games, controllers and volumes changed from it, the mouse lock after a swap
  (hidden runs switch the lock off).
- What the Low picture saves is not measured. Two games peaked at 8.5 to 9.6 GB of graphics memory on a 16 GB card.
- Steam Cloud and the real `game_settings.cfg` during a split session were not looked at.

## More than two players (v1.5.0: up to eight; what is shared, what is not, what no run has shown)

Stage 0 (2026-12-10, hidden run `20261210-004913-three-games-link` PASS): the host runs one link session per guest (the star,
`stcoop::link::SessionSet`), `max_players=3` (default 2, unchanged two-player path), the presence frames relayed between
the guests (link message type 6, RELAYED), the launcher's Local test option "A second guest", the hidden harness's third
game (`players 3`, `@guest2`). docs/coop-session.md "More than two players".

Stage 1 (2026-12-10, hidden run `20261210-012331-three-games-presence` PASS; two-player regressions story-follow,
cutscene-mirror, body-load-time PASS at max_players=2): every guest gets the host's save and story follow (one STX1 sender
per guest), the host's story / section / cutscene follow goes to both guests, every screen draws the second partner (real
body slot `real2`, a second name tag), and Play > Host has a "Players" choice (2 / 3 then, up to 8 since v1.5.0, default 2). Open:

- v1.5.0, eight players (`20261223-005515-players-load-8-short` PASS, a shortened copy of `players-load-8`): two real games and six simulated guests,
  every body live on both screens for two minutes. The host's tick went from 1.4 to 1.6 ms (p99 5.1 to 5.4), its upload from 26 to 959 KB/s
  (about 8 Mbit/s, over loopback). `players-load-8` as first written failed twice (`20261222-204121`, `20261223-001345`): after about five minutes
  the host's world progress moved, he sent his save, the guest loaded it, and the last checks fell into that load; his game also built a server
  request, which fails a hidden run. Not shown: the bodies coming back after that load with eight players, more than three real games, a real
  upload of that size, and real guests in slots 3 to 7.
- v1.5.0, the merged build with three games, all PASS: `20261223-003323-three-games-share`, `20261223-012726-three-games-vehicles`,
  `20261223-004126-three-games-guest1-leaves`, `20261223-004559-three-games-gear`.
- v1.5.0 draws up to seven other players (docs/coop-session.md "More than two players: everybody's body"), with Sam's outfit. Where this
  list says "second partner" it holds for each of them.
- The second partner body has no weapons, Odradek, BB pod, exoskeleton, suit colour of a Fragile body, textures, hood,
  look, face, NPC-double guard of its own (the first partner's guard knows it is a player) or enemy stimulus (its backpack, cargo and capsule: docs/coop-session.md "what they carry, and walking
  into them"; gear on the nearest two only); no hologram fallback (a body that cannot load leaves her undrawn). player_sync's first-partner
  singletons are not a `Partner` per player (the further players are a separate, smaller path: `ExtraTick`).
- Speech (STS1 talk) is not relayed yet; the relayed sound frames (STA1) play for one partner only (no voice or sound
  emitter for the second partner).
- A cutscene the second guest starts first does not pull the host (her SCN1 messages are acked and dropped at the host), so
  the "guest-first pull chain" is open; the host's cutscenes pull both guests.
- New Game together, the down / revive save, likes, look, settings answers and the friendly-fire hit stay host + first guest.
- v1.5.0, stage 2 (2026-12-22, hidden runs `20261222-183458-three-games-presence` PASS, `20261222-183038-three-games-guest1-leaves` PASS,
  `20261222-181655-three-games-guest1-leaves` for East): a save session per guest, one world number, the roster, and the host's story, orders,
  weather and clock for the second guest, also after the first one's game quit (she got Order 39, loaded his autosave, followed his area change).
  Her copy of his bot was posed as a mirror (log only: it was 1.2 km away). Seen in no run: the subtitles, his Hey and pings on the second guest's game, a cutscene with her alone, her RESYNC,
  the first guest coming back, and more than three real games.
- v1.5.0, structures, what the host pays and enemies (2026-12-22, hidden run `20261222-192655-three-games-share` PASS, 169 steps): guest 2's
  watchtower stood once in all three worlds; her 32 crystals for it were debited once from the host's, a resend was "seen before", and a spend of
  guest 1 with the same number was paid as its own; guest 1 dismantled the tower everywhere. In a MULE camp with guest 1 far away guest 2 had 10
  copies of the host's MULEs, her 11 hits and guest 1's one were applied and answered each to the one who hit, and the faint reached both. Not seen
  in a run: the refusal near the game's limit, two guests picking up the same ladder, a guest who comes back in another slot, a real shot of guest
  2's (the hits were the test action's). Unit tests only. In the merged build her hits have her own body as their owner (`20261223-003323`).
- v1.5.0, the sight of the shared vehicles (2026-12-22, hidden run `20261222-202821-three-games-vehicles` PASS, 164 steps; an earlier PASS is
  `20261222-202229`): guest 2 saw the truck the host drove, the truck guest 1 drove, and that one again with the host 3 km away ("not spawned
  here" on the host); the drivers' name tags stood over the cabs. Her truck was mostly 0.05 to 0.4 m from the owner's while driving, 0.74 m at
  worst, and more only where the test itself moved a truck. Her claims were DENIED while guest 1 owned the truck (epoch unchanged, guest 1 not put
  off), she was put off with the info-log line, and after guest 1's game quit she still followed the host's truck. The two-player drive
  (`20261222-201655-two-games-veh-drive-guest` PASS) has no further-guest line in its log.
  Not seen: guest 1 herself through the cab window in guest 2's pictures (the host could be made out in his; her body is placed at the seat and
  her tag stands over it), a trike or the roadster, a third guest or more (unit tests only), a Steam run.
- v1.5.0, the load of eight players (2026-12-23, hidden runs `20261223-005515-players-load-8-short`, today's `players-load-8`, and
  `20261223-020344-players-load-8`: both PASS): two real
  games and six fakes (`st_fakepeer`), low graphics, no frame cap, everybody within 15 m. The host with 0 / 2 / 4 / 6 fakes: the mod's tick 1.4 /
  1.4 / 1.5 / 1.6 ms (p99 5.1 / 5.2 / 5.3 / 5.4), a frame 13.0 / 13.0 / 13.5 / 13.8 ms (p99 18.5 to 19.0), upload 26.5 / 191 / 503 / 959 KB/s, GPU
  memory 4554 to 4875 MB. The second run differs by at most 0.3 ms of tick and 1 ms of
  frame p99. The guest's figures are the same, her upload stays 23 KB/s. The gate holds, so up to 8 are offered; 5 and more stay
  "experimental: needs a fast upload". The first run also showed the story NPC guard taking the sixth fake's Fragile for an NPC (the host stood there as a
  porter on the guest's screen); fixed after it (the second run: no such line), and the gate fails on it now.
  Not proven: more than three real games, a real internet upload of that size (this was one PC), and that every body comes back after the save
  that all guests load when the host's world progress changes (about five minutes in; at most one in 120 s, 1.8 MB to each).
- v1.5.0, after the last review (2026-12-23): with the first guest gone the host's faint reaches guest 2 again, with the offer to go to him
  (`20261223-022702-three-games-guest1-leaves` PASS, new part L5). Two guests' hits with the same number get two serials in the host's game
  (`20261223-023128-three-games-share` PASS: 0x5D000001 and 0x5D200001; two such hits on one MULE within 4 s were not tried). Three guests who
  take one ladder in the same half second: unit test only, it needs four games. `20261223-023459-three-games-vehicles` PASS.
- Of the vehicles only the sight is shared with a further guest. Driving, riding along, hits, the battery and the garages' lists stay guest 1's,
  and a truck a MULE drives is left to each game. While she tries to push a shared vehicle her game asks again every 2 s and is refused again.
- A further guest is not noticed by the MULEs (only the host and guest 1 are), her strand is a plain hit, and carried down MULEs and the MULEs'
  health on the copies stay guest 1's.
- No slot promotion: if guest 1 leaves, guest 2 stays the host's second slot. Since v1.5.0 she keeps the whole follow, the weather and the clock
  (docs/coop-session.md "the story, weather and clock for every guest"); what is the first guest's only stays off until somebody takes his slot.
- The third local game shares the pad split with the first guest (`local_input=guest`) and the right window slot.
- Steam: the accept policy holds a peer set and the unit tests pass (`st_net_tests` star tests), but no Steam run with
  three accounts has been done. The default stays 2 players; the launcher offers up to `core::kOfferedSessionPlayers`
  and its note says that more than two players over Steam have not been tried.
- BTs, cargo, driving a shared vehicle and other interactions stay between the host and the first guest.
- Round 11 review fixes (2026-12-10; `three-games-presence` 20261210-035013 PASS on them). Not proven in a run:
  - The first guest's late join and down ask now go to her only (`HostEvent::to = 1`): no three-player run drops the first
    guest's link or lets her go down, so the routing is checked by reading only.
  - The relay's seq restart (`players_rules.hpp TakeSeq`): unit-tested; no run restarts a guest's game or swaps the player
    in a slot. After a restart the second partner's name is dropped until its next STN1 (a few seconds without a name).
  - `real2`'s destroy guard (now `rmhook::WatchOfPlayer`) and its echo-removal / DB-change teardown: no run removed it that way.
    Since v1.5.0 the first further body that comes up installs the guard, on guests too.
  - The Local test text no longer says the second guest hears the others (her voice and sounds are not relayed).

## Friendly visits (both halves built, 2026-12-10)

Built and proven on one PC (docs/coop-session.md "Friendly visits"): the rules and their unit tests, the link's per-visit
key / pin / retarget / park, the Steam lobby calls (`visit-lobby-selftest`), the controllers with the test broker
(`two-games-visit-lifecycle`), the visit ruleset enforced on the host (`two-games-visit-rules`), the thank-you like and the
tally (`two-games-visit-like`), the launcher's switches (launcher core tests only). Left open:

- Two PCs and two accounts (step 8): a real lobby search and join, the code over the lobby chat, the filters, Steam's own
  blocking (`GetFriendRelationship`), `FilterText` on a real other name and `SetPlayedWith` (skipped with the broker).
  Steam does not list an account's own lobby, so one PC can never do it. The mod's `visit_lobby` default stays 0; the
  launcher writes `visit_lobby=1` when a player opts in and says the matchmaking is untested.
- The launcher's visit switches are covered by `st_launcher_core_tests` only; no hidden run started a game from its Host
  with "Allow friendly visitors" or from "Visit someone" (those need Steam lobbies, i.e. two PCs).
- The episode limit is the player's pick ("Hosts up to"); since round 11 the page starts on "Choose your episode" and
  "Visit someone" refuses until one is chosen (core tests only). Reading the visitor's furthest episode from her real save
  (read-only) is not done.
- Round 11 review fixes, not run in game (they need Steam lobbies, i.e. two PCs, or a race no run can force):
  - The pin bound to the joiner the host checked (`VisitPeerOk`: another account with the per-visit code is cut): unit-tested;
    the broker runs have no SteamID.
  - A lobby member who joins while the host closes is dropped, never taken at a later open: code reading only.
  - Lobby data through `IsLobbyKey` / `LobbyValueSafe` only: `visit-lobby-selftest` 20261210-040159 PASS.
  - The rules hold after the finish until the link's next session: proven that they hold (`two-games-visit-rules`
    20261210-035521: op 3 "rules on" after the finish); the lift at a friend's new session is not run (no friend joins
    after a visit in any run). `res_ledger`'s queue drain still ignores the message's link generation (changing it would
    change the two-player path); the hold covers the visit case.
  - Every shown name filtered during a visit (`link::SetShownName`): proven that both games switch to "A porter" and then the
    FilterText answer (`two-games-visit-rules` / `-lifecycle`); the name tag itself was not read on screen.
  - A friend's code does not work while a visitor is in the host's world: now said on the launcher card; no grace period
    after Host game and no button to end a visit early were added.
- In game, refusals proven by forged messages and the dev REMREQ path: `vehicle_hit`, `pull` and `blocked` are proven only by
  their code paths and unit tests (no run crashed a vehicle into the host, played a host cutscene or joined blocked).
- While the host watches a cutscene the visitor keeps playing (no pull, no wait screen); what she sees of his body then
  (the friend path's handling) was not checked in a visit run.
- A second visitor in one host run (the `-two` run) is proven only by the unit tests (TestVisitRekey), not in game.
- Visits into a 3-player session: v1 never opens with `max_players=3` (`link::VisitBegin` refuses in star mode).
