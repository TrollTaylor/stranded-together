# Co-op roadmap: what is not synced yet, and the milestones to get there

Status: audit of **v0.51.0** (round 35), made 2026-12-03. Read-only research: 25 agents read the mod, the docs, the
round notes, the user's real play-test logs and recent hidden-run logs, then ran 3 hidden probe runs (story-pack seeds
10-13, two games). Every gap below was checked by a second agent that tried to refute it; refuted claims are listed in
"Dropped or corrected" at the end. Labels: **[verified]** = read from code/data/a run, **[general]** = general game
knowledge, not yet checked against the game data. File:line references are as of commit e4b91a0.

Counts: 128 gaps (merged from ~280 raw findings) in 14 milestones. Severity: 3 blocker, 55 major, 57 minor, 13 polish.
Severity scale: **blocker** = a co-op playthrough cannot go on / soft-lock / account or save risk; **major** = the core
loop is clearly wrong; **minor** = noticeable; **polish** = cosmetic. Effort: S < M < L < XL.

## Summary

Stranded Together v0.51.0 covers a lot of co-op already: bodies, poses and gear, shared vehicles and riding, PCC structures, enemy mirrors and camp ownership, BT field, weather and voidout events, story, section and cutscene follow, the shared Cliff, and the puppet Higgs. All of that is proven only in hidden two-game runs on one PC. Nobody has played it on two real PCs with two Steam accounts, and the Steam transport cannot be exercised in a hidden run at all (steam_transport.cpp:674 drops messages from the PC's own Steam id).

The largest gaps follow from the session model. The guest is a disposable copy of the host's save, and story follow fires only when a mission is COMPLETED and the host then saves (story_rules.hpp:108-112). As a result:
(1) Starting an order, its steps, its timer and its cargo never reach the guest. The probes show she does get orders that were already accepted before the host's last offered save: R2 gave byte-identical orders and carrier contents. But she gets them as a DUPLICATE. Her copy of the cargo is a second body bag or bomb, it runs in her world, and she can deliver it alone, because story_guest_lock is off by default and protects main orders only.
(2) Her deliveries, gear, materials and grade are wiped at every load. Her resource payments come from a refilled copy of the host's stock.
(3) Her open-world death, Game Over, Retry and faint have no co-op handling. She can soft-lock in the Seam, and while she is down the host's follow saves are blocked behind her KnotSpace state.
(4) Any game-server write her sandbox makes that is not one of the few hooked sites goes out under her account (online_gate.cpp:189-211). This includes mission progress, rankings, wasted cargo and highway devotes.

Your guesses are right. Buddy bots, delivery bots and floating carriers have no code at all: each world runs its own copies of the saved bots. Mission cargo is broken: the Episode 1 Order 3 body bag is duplicated onto the guest and is never drawn on the partner (partner_gear.cpp:968-972 'bodies: not drawn'), and bombs are duplicated with their own timers. The catcher bosses and the Titans (Octopus, Quad, Whale, Higgs part 1, Amelie) are not synced. Fast travel, a partner on the map, pings, and handing cargo to each other are also missing.

The audit merged about 280 findings into 128 gaps across 14 milestones. The order is:
- Guest account safety first.
- Then a real two-PC baseline and test seeds.
- Then deaths and Game Over.
- Then story and order awareness, mission cargo and regrouping.
- Then the core loop: guest inventory, then shared cargo and deliveries.
- Then bots, carriers and vehicles.
- Then combat, projectiles and BTs.
- Then bosses.
- Then world and social polish.

Several milestones depend on design choices only you can make; they are listed under decisions.

## Your examples

* **Buddy bots and delivery bots** (G75, major, M10): You guessed right: there is no bot code (only shot_wire.hpp:497 classes a bot hit as npc). A bot the host summons after his save is invisible to her. A saved follow-bot follows HER Sam in her world [inferred], so the same bot follows different players. Riding a bot shows the partner seated in mid-air. Delivery bots on a route keep running and delivering in her sandbox (any writes covered by G01). Her dispatches are thrown away. Bot cargo is duplicated.
* **Floating carriers** (G76, major, M10): The carrier (DSHoveringCartEntity / DSCartGameActorUnit) is logged once as 'another parent type' and never sent. The partner pulls or rides nothing, and the cargo on it is invisible. Saved carriers exist in both worlds and her copy can be moved alone. Cart counts already differ (18 vs 17). A hitched carrier is missing from the vehicle copy.
* **The Episode 1 corpse to the incinerator** (G51, major, M6): Episode 1 Order 2 (story library ep1-order02, manualsave11; mission 00020 per demo-scenes cs01 rows) [verified]. Carrying the body to the incinerator is [from general game knowledge]. Both players carry a body bag after a post-pickup load. partner_gear lists 'bodies: not drawn', so neither sees the other's bag. If she incinerates hers first, her world completes Order 2 alone. Whether her copy necrotizes is unknown. Probe: slot 11 is pre-pickup (1 piece of 1.5 kg), so the bag's case and model are still unknown. places.txt has only incinerator-lkc (area 200), while this order's incinerator is in the East (area 100) [general]. Round 37 (G26): the body bag is Order 3 "[TOP SECRET] Cremation: President's Body" (id 30), not Order 2; Order 2 (id 20, mission 00020) is "Morphine Delivery: Isolation Ward" (the save titles of points 11 and 12, the HUD at point 11, run 20261203-233152-probe-body-bag), and its incinerator is the Incinerator West of Capital Knot City (area 100, places.txt `incinerator-ckc`).
* **Bomb / hazardous cargo** (G52, major, M6): After a load she carries her own copy, whose timer runs in her world: it can explode on her back after the host disposes of his, or she disposes of hers alone. Model 22 'blx0 (bomb)' exists, but ModelFromCase never returns it, so the bomb is not drawn. The Order Nos. of bomb orders are unverified in the repo (mission 00270 facts start_nuclear_timer and is_bomb_in_tar_swamp from data). If the bomb is created on acceptance after the save, she simply lacks it.
* **Mission cargo in general** (G50, major, M6): Probe R2: identical carriers after a follow (9 pieces, the same NameCodes). Her copies of order cargo are real in her world. She can deliver them (lock off), drop them, lose them, or have them time out. Nothing strips or marks them, and nothing tells her the cargo menu is a copy.

## Milestones at a glance

| # | Milestone | Size | Needs | Gaps | Worst |
|---|---|---|---|---|---|
| M1 | Guest account safety: the guest's game never writes to the game server | M | - | 5 | blocker |
| M2 | First real two-PC session and session robustness | L | M1 | 18 | blocker |
| M3 | Test infrastructure: story seeds, dev cargo, census probes, playthrough plan | M | - | 5 | major |
| M4 | Deaths, Game Over, faint and holds for both players | L | M3 | 9 | blocker |
| M5 | Story progression and order awareness | XL | M1, M3 | 10 | major |
| M6 | Mission-specific cargo: no duplicates, drawn correctly, host-owned | L | M3, M5 | 6 | major |
| M7 | Navigation and regroup: fast travel, map, pings, arrival points | M | M2 | 5 | major |
| M8 | Guest inventory and progression | L | M6 | 5 | major |
| M9 | Shared cargo and deliveries (the co-op porter loop) | XL | M5, M6, M8 | 8 | major |
| M10 | Bots, carriers, vehicles and structures | XL | M9, M3 | 11 | major |
| M11 | Enemy combat correctness | XL | M4, M3 | 14 | major |
| M12 | Projectiles, held gadgets and BTs | L | M11 | 5 | major |
| M13 | Bosses and section content | XL | M12, M3 | 9 | major |
| M14 | World presentation, UI and social polish | L | M7 | 18 | minor |
| M15 | Two-PC test package and the v1.0 release: install, Steam networking, log collection, README | L | M1-M14 (folds the one-PC parts of M2) | 7 | blocker |

Order: guest account safety first, then a real two-PC baseline and test seeds, then deaths, story/order awareness and
mission cargo, then the porter loop (inventory, shared cargo, deliveries), then bots/carriers/vehicles, then combat,
projectiles and BTs, then the remaining bosses, then world/UI/social polish. M1 and M3 need nothing else and can start
together.

## Decisions for you

These change the design of a milestone; the recommended option is written first where there is one.

1. Cargo ownership model: should the host hold the one authoritative cargo table, with the guest's pack only proxies (recommended, M9)? Or should the guest keep her own disposable copy and only order cargo be host-owned (cheaper; G50 strip plus G62 carry-over)?
2. Can the guest take orders? (a) Refuse all guest order accepts and deliveries with a banner (cheap, M5). (b) Relay her deliveries so they complete the host's orders (XL, M9). (c) Let her run standard orders in her sandbox and lose them, as today.
3. story_guest_lock: turn it on by default for main AND sub orders once a scenario proves the terminal UI does not hang? Should the launcher expose it? **Done in round 39 (G41): on by default (3) and in the launcher's debug options.**
4. Story follow catch-up: may the mod make the host's game take a quick save right after an order completion or start, so the guest follows within seconds? It breaks the current rule 'No save is ever forced'. The alternative is a 'Sync guest now' button and banner.
5. Guest progression: carry her loadout across story-follow loads only, or also keep a per-guest kit file across sessions? Should her deliveries and likes ever credit the HOST's save?
6. Resource duplication: accept that the guest pays from a refilled copy of your materials (a co-op bonus), or build a ledger that debits your stock?
7. Guest death and Game Over: always reload your newest save and teleport her to you, or try to revive her in place? Should a voidout or Game Over of one player affect the other (a shared Seam)?
8. Online for the guest: run her game fully offline in sessions (closes the server-write risk and the differing online world, but she sees no other players' structures), or mirror your online world to her?
9. Achievements and Steam stats on the guest's account from your story: allow, block, or decide after measuring?
10. Open-world lethal play: enable enemy_hits_lethal (needs the corpse and necrosis work, G90), keep it off with an in-game notice, or turn lethal hits into staggers? **Decided 2026-12-06: she can kill every enemy (enemy_hits_lethal=1 and boss_hits_lethal=1 by default; her kills count as the host's, in his save). The notice and the stagger stay as opt-outs with enemy_hits_lethal=0 (round 47 D1, G89 / G90).**
11. Bosses: may the guest land the killing blow (boss_hits_lethal)? Revisit Higgs phase 4 (his rounds hitting her) and the guest boss health bar, both currently off by your choice?
12. Stealth levers K1/F1/C1/R2 are on by default at your request, and they make a single-taken MULE attack her even when it should not know about her. Keep them, or switch them off once R1 is proven?
13. Pause policy: should either player's pause pause both games, or only show 'Paused by <partner>' while fights keep their owner?
14. Guest's own fast travel: refuse it ('the host leads travel'), or allow it and offer the host a teleport?
15. Host Knot Space or Game Over while she is in the open world: banner only (she keeps playing), or hold her input as today?
16. Bots and carriers: owned by whoever summons them (like vehicles), or always host-owned with the guest's summons as requests?
17. Difficulty: lock the guest's difficulty to yours, or only warn?
18. Optional and DC features priority: racing together, firing range, 'listen together' music, built-in voice chat (vs Discord), real map markers on the host's save. Which matter to you?
19. Seeds: you need to play Local-test sessions to capture story-library saves (Episode 1 Order 3 just after the body-bag pickup is the first one needed; the steps are in docs/playthrough-plan.md "Seeds to capture"). When can you do that?

## What the probe runs found

* R2 (two games, story_load slot 13): after a story-follow load the guest gets the host's in-progress orders identically. Order 6 (sub, id 65) reads 'attempt 0x2C=4 flags 0x30=0x14C' on both sides, and both carriers read '16 slots, 9 pieces' with the same pieces and positions within 0.01 m. So orders accepted BEFORE the host's last offered save do exist in her world, as her own copy with her own cargo. Orders accepted after that save are missing. Whether her delivery of that copy completes anything on the host is not answered (it does not: no relay exists in code). [verified from data/code]
* Carrier dump (R1): personal equipment and cases have list-item attribute=1, a nonzero case (ladder 12, weapon case 2) and model byte 1. Order or other cargo has attribute 0, case 0, model 0. This supports '+0x3A Personal=1 vs order cargo=0' as a strip rule, but attribute 0 alone does not prove order cargo: the point-10 1.5 kg pieces also have attribute 0. DeleteBaggage safety was not tested.
* No body bag was found at any probed point. Point 11 (ep1-order02) is a pre-pickup save: Order 2 (main, id 20) is in progress and the carrier holds 1 piece of 1.5 kg. The Episode 1 Order 2 corpse case type, its model and necrosis questions stay open until a post-pickup save exists (Story-Library -FromSandbox). Round 37 (G26): the body bag is Order 3 (id 30), not Order 2; a lab Order 3 start at point 11 makes no body bag either (run 20261203-233152).
* Point 10 (Prologue Order 1): 6 pieces, one of 15.0 kg with attribute 0, case 0, model 2. That is presumably the Order 1 cargo [unverified].
* IMPORTANT tool bug: 'story_order 0 N' resolves a MAIN Order No. to a different record than the one in progress. Order 2 reads id 25320 while the in-progress record is id 20, Order 5 reads 25610 vs 60, Order 1 reads 25130 vs 10. Sub orders match (Order 6 = id 65). Any order HUD or test gate must read the 'story 0' probe, not story_order 0, until this is fixed. Lab results for main orders (story_order 1/2/4) may have acted on the 25xxx record. Round 37: fixed (G29); the 25xxx records are the DC nightmare boss rematches, and the R3 start / complete below did act on 25500.
* R3 (round 37: re-checked on the right record, id 50, in run 20261203-222930; the conclusion holds, see G29): starting a main order creates NO cargo. 'story_order 1 4' at point 12 left Sam with 0 pieces even though the log says 'order 4 attempt 1 -> 4, order state 1 -> 2 ... running'. Order cargo comes from the world, a postbox or the order's pickup scene, so a guest following a pre-pickup save sees the same pre-pickup state.
* R3 lab complete of Order 4 (id 25500; round 37: 25500 is the DC nightmare WW2 rematch, not Order 4, so this measured a nightmare record, not a main order; not re-run): 'attempt 4 -> 1, state 2 -> 4, done_crc 0xD4CBA8A1 -> 0x84144258, graph tail skipped'. done_crc moves for a forced main completion, and the end cutscene, next order and episode change are skipped, as documented. Standard orders were not tested (CARGO-05 stays open).
* In all 3 runs the gate logged only OTGC READS (rankings, find_qpid_objects, find_missions, lookup, get_wasted_baggages) and no write and no drop. Hidden runs drop writes, so what a real terminal delivery sends to the server, and whether the game tolerates a dropped write, is still unmeasured. This needs the fix in milestone M1 plus a non-lab delivery.
* Not probed, because the tooling does not exist yet: bots and carriers (no census action), bomb and hazard orders (no seed), the body bag (no post-pickup seed), order timers (no timer reader), guest death and Game Over (no lethal scenario), and real-network questions (need two PCs). These are scheduled in milestones M3 and M2.

## M1: Guest account safety: the guest's game never writes to the game server

Size **M**. Needs: nothing.

**Status (round 36): implemented, two hidden runs pass; not yet tested in a real two-PC session.**
* G01: every OTGC write a locked guest builds is failed locally at the request task send (the game's own no-response
  path), with a backstop at the generic send. Proven in the real game with `gate_test_late=1`: the guest's
  `urn:otgc_create_road` was failed once, with no retry, and the private room was playable 60 s later.
* G02: the gate goes in for every host-save guest, world sync on or off (`two-games-gate-writes-nosync`).
* G03: `steam_stats.cpp` hooks ISteamUserStats012 in both games. Hidden runs block; a real guest uses `guest_stats`
  (default 1, log and pass; the decision is still open).
* G04: the Net census logs count and crc at the join and every 10 min. The launcher's Local test on the 100% save shows
  870 Net structures with crc 0xB77E8985 on both games, so at the join both worlds see the same Net set. A real two-account
  session is still to be measured.
* G05: in a hidden run the host's real-use rules log "would send" lines.
* Supervisor fields: `game_server_writes_blocked`, `game_steam_stat_writes`, and the unresolved "built, never seen at a
  send" writes.
* Runs: `20261203-214000-two-games-gate-writes`, `20261203-214250-two-games-gate-writes-nosync`.

**Goal.** A guest sandbox can play orders, deliveries, voidouts, roads, signs and DC activities without sending one write under her account. The host's own real-use uploads stay vanilla.

**Why now.** Every later milestone puts the guest into order and delivery play. Today any OTGC write outside the hooked sites leaves under her account with the host's world data. Running real two-account tests before this is fixed risks the testers' real profiles.

**Deliverables**

* Generic OTGC write drop for a host_save guest at the request send or dispatch point (after the ctor at 0x141B91D30), with an allow-list for reads and '[gate] dropped OTGC write <name>' logged once per name
* Gate installed and locked for every host_save guest, independent of world_sync
* Steam stats and achievement call logger on the guest, plus the policy you choose
* Net-structure census comparison host vs guest, and a decision on an offline guest
* Hidden-test key that runs the host's real-use gate with passes turned into 'would send'
* game_server_writes_blocked counter in link-status.json

**Exit criteria**

* Hidden two-game run: the guest completes a sub order (story_order 2), pays an auto-paver, places a sign, and is annihilated by a lab catcher. Supervisor game_server_writes=0, the guest log shows the dropped names, and her game is still responsive 60 s later (no retry storm or error dialog)
* Hidden run with world_sync=0 on the guest: '[gate] dropped RegisterNew' and 0 writes
* Unit tests: GateDrops(role 2, sync off, host_save) true; OtgcWriteName covers otgc_set_mission_progress, put_ranking_records, put_wasted_baggages, set_recycle_materials, devote_highway_resources, set_strand, add_mission_order
* Host real-use gate run: the host's own build is logged 'would send' and the guest's is 'dropped'

**Risks**

* After construction a request may already be queued, so dropping it may stall the online manager's state machine. A 'failed' completion path has to be found, as offline mode does it
* Some writes may come from paths that never pass the OTGC ctor
* Forcing the guest offline may show connection-error prompts

### Gaps in M1

#### G01: Guest's game-server writes are only logged, not dropped (mission progress, order, rankings, wasted cargo, recycle, strand, highway devote, profile)

*Session; blocker; effort M; confidence high.*

* **Now:** H_otgc calls the original request ctor and then only counts and logs '[gate] OTGC WRITE request'. Only RegisterNew, drain, telemetry, the materials upload, sendLike and create-road are dropped. In real play any other write built in the guest's sandbox is sent under her account with host-world data. One was seen: urn:otgc_set_mission_progress after a crater record. That CR path is now refused, but her native catcher annihilation would produce the same write. Hidden runs only catch it because the supervisor fails on game_server_writes, and probe R3 saw no writes because hidden runs drop them.
* **Approach:** On a host_save guest (role 2, g_guest_locked), drop every request whose name passes wrules::OtgcWriteName at the send or dispatch point after the ctor, or return a request the sender treats as failed. Keep reads. Log once per name. Keep the per-site drops as defence in depth. Publish a blocked counter. Interim: launcher hint to the guest to use the game's offline setting [unverified option].
* **Test:** Hidden two-game run: guest sub-order completion (story_order 2), standard delivery (after G27), auto-paver payment, sign placement, lab catcher annihilation on the guest. Gate: game_server_writes=0, dropped names logged, game responsive 60 s later.
* **Evidence:** native/mod/online_gate.cpp:189-219 (logs and returns r), 52-67 and 221-244 (only these sites drop); world_rules.hpp:295-327; bt_void_rules.hpp:32-41; build-testenv/notes-round35/r35-catchers.md section 0; docs/world-sync.md:571 (devoteHighwayResources not gated); docs/coop-session.md:70-71 (D1-8)
* *Merged from:* SESS-11, CARGO-21, PS-09, STORY-05, EQ-27, UI-13, BT-06, WORLD-ENVIRONMENT-M1, CARGO-18 (OTGC part), CARGO-20 (OTGC part), EQ-03 (online part), WORLD-05 (devote upload)

#### G02: A guest with 'Share structures' off gets no online gate at all

*Session; major; effort S; confidence high.*

* **Now:** With world_sync=0, world_share leaves wanted=false and gate::Install returns 'not needed' before hooking anything. Her builds, likes and road uploads in the host's copied world reach the server under her account.
* **Approach:** Install and lock the gate for every role=guest, host_save=1 game, independent of world_sync. Unit test GateDrops(role 2, sync off).
* **Test:** Unit test. Hidden world build with world_sync=0 on the guest: '[gate] dropped RegisterNew', 0 writes.
* **Evidence:** world_share.cpp:3355-3361; online_gate.cpp:256-262, 307; world_rules.hpp:295-299; launcher_model.hpp:107
* *Merged from:* SESS-12

#### G03: Steam achievements and stats on the guest's account from the host's story (follow loads, sandbox completions, boss fights)

*Session; minor; effort S; confidence medium.*

* **Now:** No mod code touches ISteamUserStats. Whether the guest's game unlocks story or boss achievements after loading a host save past an achievement point, or after a sandbox delivery or followed cutscene, is unverified (D1-8).
* **Approach:** Log first: hook steam_api64 SetAchievement, IndicateAchievementProgress, SetStat and StoreStats through the GetProcAddress pattern of steam_owner.cpp, on the guest only. Then apply your policy (allow, block, or defer to the host). Add a game_steam_stat_writes counter to the supervisor.
* **Test:** Hidden two-game run with story follow, cut follow and a lab completion on the guest: count calls. Real two-PC check of the guest's profile.
* **Evidence:** grep SetAchievement|StoreStats|UserStats in native/: none; docs/coop-session.md:70-71, 564-566
* *Merged from:* PS-10, SESS-13, UI-16, STORY-MISSIONS-M2

#### G04: The guest's game pulls its own online world (others' Net structures, signs, lost cargo) with her account

*Session; minor; effort M; confidence medium.*

* **Now:** OTGC reads (find_qpid_objects, lookup, get_highway_resources, get_wasted_baggages; seen in probe R3) run under her account. Net structures keep their own numbers in each world, so the host and guest may see different online bridges, ladders, signs or lost cargo. No run has measured how large the divergence is.
* **Approach:** Measure with a Net-structure census on both sides at join and at +10 min. Then either force the guest offline (also closes G01 at the source) or drop her fetch reads and mirror the host's Net set as offline copies (W1 pattern).
* **Test:** Real two-PC: census near Capital Knot City at join and after 10 min. Gate after the fix: equal sets and no new find_qpid_objects on the guest.
* **Evidence:** docs/world-sync.md:85-100, 582-583; online_gate.cpp:211-218 (reads pass); probe R3 read list
* *Merged from:* SESSION-ROBUSTNESS-M2, WORLD-07, UI-SOCIAL-M1

#### G05: The host's real-use gate rules never run in a game (hidden runs drop everything)

*Infrastructure; minor; effort S; confidence medium.*

* **Now:** g_automation makes GateDrops true for every call. The host's real rule (vanilla for his own builds, likes and roads; drop mod-made and mirrored structures) is tested only as pure logic. A bug could upload guest-made structures under the host's name.
* **Approach:** Add a hidden-test key that runs the real-use rules with every pass turned into a logged 'would send' drop.
* **Test:** Two-game world build: the host's own build is 'would send', the guest's build is 'dropped', 0 real writes.
* **Evidence:** world_rules.hpp:295-303; online_gate.cpp:224, 236, 309-310; docs/world-sync.md:94-123
* *Merged from:* SESSION-ROBUSTNESS-M3

## M2: First real two-PC session and session robustness

Size **L**. Needs: M1.

**Goal.** Two friends on two PCs with two Steam accounts can host and join through the launcher, play 2 hours with reconnects, and get clear messages for every failure.

**Why now.** Every proof so far is from one PC over UDP loopback. The Steam transport, real RTT and loss, Steam send limits, the DualSense path and a fullscreen host have never run. Every later feature is meaningless if the session does not hold on real hardware.

**Deliverables**

* docs/friend-test.md: a scripted two-PC checklist with pass criteria
* Ported Steam transport and accept-policy unit tests from ref-ddt
* Steam SendRate and SendBufferSize configured, save burst paced from pending bytes, per-channel KB/s in status
* -net variants of 7 key scenarios at 2 impairment profiles
* Persistent host secret (re-Host keeps the code) plus a 'New code' button
* Restartable Steam transport
* In-game reject and version text, version in the join code, feature-parity table
* Leave, quit and drop notices, and an F9 Leave co-op entry
* Log rotation (.prev.log), a mod minidump, an emergency-stop scenario
* [perf] per-subsystem tick timing and a 60-min soak
* Pad-safe input blocking at the game's input manager, and a pad-usable co-op menu
* Default ship/kill table for off-by-default keys, plus launcher 'Co-op systems' switches
* Cross-feature SYNC digest with an 'out of sync' banner and Resync
* Save backup restore in the launcher

**Exit criteria**

* Two PCs, two accounts, Steam relay: connect, save transfer under 30 s, story follow, ride, camp fight, link pull and reconnect, both quit paths. Both Collect-logs bundles are clean and the guest has 0 game_server_writes
* The same checklist passes on a second network (mobile hotspot)
* The -net batch passes at 200 ms, 60 ms jitter and 3% loss, with no camp ownership flip-flop above 2 per minute
* Host game killed and relaunched: the guest reconnects without relaunching
* DualSense Edge on the guest during a cutscene hold and a ride: Sam does not move. The co-op menu is usable by pad
* Soak: tick p99 under 2 ms, working-set growth under 100 MB/h

**Risks**

* Steam relay behaviour may expose timing rules that need redesign rather than tuning
* The DualSense input path may need deeper decoding
* It needs a second PC and a second account (the user's friend)

### Gaps in M2

#### G06: Never played on two real PCs over Steam with two accounts

*Session; blocker; effort M; confidence high.*

* **Now:** Every proof is a hidden one-PC UDP loopback run or your Local test. The Steam transport drops messages from its own id, so two games on one account cannot test it. The installed copy is v0.42.0, so no real-install log exists for rounds 31-35. docs/testing.md has only a 4-line how-to.
* **Approach:** Write docs/friend-test.md with a checklist and pass criteria (relay and direct connect, save transfer time, story follow, ride, camp, link pull, both quit paths, Collect logs). Port the ref-ddt Steam unit tests. Use the launcher's real Host and Join (launcher-generated ini).
* **Test:** Two PCs, two accounts, a mid-game host save, Steam relay, then a mobile hotspot. Gate: connected, transfer done, 0 guest writes, no reconnects in 30 min.
* **Evidence:** steam_transport.cpp:674; docs/testing.md:87-96; dist/release-notes-0.50.0.md:10; tests/net_tests.cpp (only TestLinkHandshake)
* *Merged from:* SESS-01
* **Status (round 49):** checklist written with M15 G134: docs/friend-test.md, the two-PC script in order (install; Host / Join over Steam, relay then direct; the timed save transfer under 30 s; story follow; riding; a camp; a delivery; 20 s and 75 s link pulls; both quit paths; a host game killed and relaunched with the same code; 30 min free play; a second network; Collect logs on both PCs) with pass criteria, the log lines to read and the list of what one PC could not prove. The ref-ddt Steam unit tests are ported (G131). Not done: the two-PC session itself (needs your friend and a second PC).

#### G07: Steam send rate and buffer never configured; no global bandwidth budget

*Session; major; effort S; confidence medium.*

* **Now:** All traffic is unreliable SendMessageToUser. A LimitExceeded (25) is counted as send_fail and the message is dropped, while the link's reliable layer retransmits into the same buffer. The save burst (16 packets per tick at the title, 4 in the world) measured 190-440 KB/s on loopback, possibly above Steam's defaults. Correction: saves stay about 1.7 MB (save_xfer.hpp:52); they do not grow late in the game. Some prioritisation exists already (save-burst drop, a retransmit byte budget). About 28 KB/s at a camp.
* **Approach:** Set SendRateMin/Max and SendBufferSize at transport start. Read pending bytes from the quick connection status and pace the save burst from it. Publish send_fail, pending bytes and per-channel KB/s.
* **Test:** Unit test with the fake ABI returning 25. Two PCs: host offers a save at a camp. Gate: send_fail stays 0, transfer under 30 s, pose rate unchanged.
* **Evidence:** steam_transport.cpp:625-654; steam_net_abi.hpp:186, 351; link.cpp:912-933, 1738; save_xfer.hpp:52; docs/enemy-sync.md:775
* *Merged from:* SESSION-ROBUSTNESS-M1, SESS-03
* **Status (round 49):** built with G131. session.ini steam_send_rate_min_kbs / steam_send_rate_max_kbs / steam_send_buffer_kb (256 / 1024 / 1024 KB) set at Global scope through Utils004 SetConfigValue when the Steam transport starts (`steam=config; ...; result=ok`); the peer session's quick status (pending bytes, Steam's send rate, ping, quality) read every 250 ms; the reliable burst paced from pending bytes on Steam (`PacedReliablePackets`: 48 KB -> 4 packets a tick, 128 KB -> 1); LimitExceeded counted as send_limit; per-channel KB/s in the 10 s `[link] stats` line and link-status.json. Unit-proven (st_steam_transport_tests 500 checks: the fake ABI returning 25, pacing, the config); SetConfigValue accepted by the real steamclient in hidden `20261206-185010-two-games-link-stats` (the Steam selftest). Not proven: the Gate's save transfer time and send_fail over a real Steam route (two PCs).

#### G08: Network impairment tested for vehicles only

*Session; major; effort M; confidence high.*

* **Now:** Only two-games-veh-route-net sets test_net_*, and the impairment works on the UDP link only. Time-based rules (3 s camp silence, the 250 ms fact window, 1 s pose freshness, the 5 m / 3 s truck release, the 30-frame cutscene lag) have never run under loss or jitter.
* **Approach:** Add -net variants of hostsave-late, hostsave-linkloss, camp ownership, boss Cliff share, cutscene-follow, world-build and story-follow at two profiles. Scale time rules by measured RTT where possible.
* **Test:** Batch at 80 ms / 20 ms / 1% and 200 ms / 60 ms / 3% bursty loss. Gate: clean-run criteria, camp flip-flop at most 2 per minute, save under 30 s.
* **Evidence:** tools/testenv/scenarios/two-games-veh-route-net.txt; link.cpp:1075-1089; config.hpp:660-664
* *Merged from:* SESS-02
* **Status (round 49):** done with G131 at one profile. The -net profile (both games' sends +100 ms, jitter 0..60 ms, 3 % loss in bursts of 2: a round trip of 200..320 ms, measured 227-257 ms; the test_net_* keys now allowed on top of the launcher's own files) on five scenarios, each run once, all PASS with no time rule changed: `two-games-launcher-local-test-net` (join, the 1.76 MB save received in 25.2 s, vehicles, the ride; `20261206-190300`), `two-games-follow-save-net` (his order start -> her verified follow in 20.2 s, 17.9 s unimpaired; `20261206-191728`), `two-games-hostsave-linkloss-net` (20 s and 75 s pulls: the link back 0.2 / 0.4 s after each pull ended, the late-join save in 28.0 s; `20261206-191902`), `two-games-enemy-camp-net` (a take, a 60 s dwell hers with a relayed HIT, the calm back: 2 changes, at most 1 in a minute, no silence back, no-owner>1s 0, two-thinking 0; `20261206-191350`; the first try failed on the scenario) and `two-games-handover-net` (granted, returned exactly once at the link drop; `20261206-192336`). Every run: saves unchanged, 0 game-server writes, the stats guard on. New: a per-camp change counter (erules::CampChangeWindow: `change #n, k in the last minute`, `FLIP-FLOP` above 2; st_enemy_rules_tests) and a save transfer simulation in st_net_tests (the link's own reliable channel through the lab loss chain: 25.1 s at this profile, 38.4 s at +200 ms each way). Found: the save transfer is bound by the reliable window (32 x 1 KB per round trip), so it passes the 30 s gate up to a round trip of about 300 ms; an early-retransmit change gained about 1 s in the simulation and was not kept. Not done: the 80 ms / 20 ms / 1 % profile, the cutscene-follow, boss-share and world-build variants, Steam's own FakePacketLag / FakePacketLoss (one PC has no real Steam route).

#### G09: After a host crash or relaunch the guest can never reconnect (a new secret on every Host)

*Session; major; effort S; confidence high.*

* **Now:** core_model.cpp:341 calls NewSecret() on every Host click. The guest's game keeps the old secret, so after the host relaunches she gets bad_code until she quits and joins with the new code. The launcher text 'They can join again with the same code' is wrong in this case. session.ini is one_shot, so a host who restarts from Steam plays vanilla.
* **Approach:** Keep the secret for the session lifetime in launcher settings, plus a 'New code' button. Guest title text: 'Host's game closed: waiting for them to Host again'.
* **Test:** Unit: Host twice gives the same code. Hidden linkloss variant: host killed and relaunched with the same secret; the guest reconnects and gets the late-join offer.
* **Evidence:** core_model.cpp:333-356; core_text.cpp:589-592; coop_session.cpp:108; docs/launcher.md:411-414
* *Merged from:* SESS-04
* **Status (round 49):** built. The launcher keeps the host secret (launcher-settings.json `host_secret`, never logged, redacted by Collect logs): Host gives the same code each time, so the guest's code works after the host's game crashed or restarted; 'New code' on the Host tab (not while a game runs) makes a fresh one. Launcher core tests (the secret kept and redacted, New code refused while a game starts). Not proven: the reconnect itself over Steam after a host relaunch (two PCs).

#### G13: Crash evidence is lost: log truncated on relaunch, no minidump, emergency stop only unit-tested

*Session; major; effort S; confidence high.*

* **Now:** log.cpp opens the log with 'w' and no size cap. No MiniDumpWriteDump. The game's VEH crash-reports even guarded faults. The tick-death emergency stop has never run in a game.
* **Approach:** Rotate to .prev.log, keep 3, cap the size. Mod exception filter that writes a minidump into Collect logs. Scenario that forces a tick fault. Audit seh_guard coverage of the round 31-35 hooks.
* **Test:** Hidden 'fault in tick' op: session STOPPED logged, game alive 30 s later, previous log kept.
* **Evidence:** log.cpp:44-51; core_install.cpp:337; docs/coop-session.md:886; memory note game-veh-vs-mod-seh
* *Merged from:* SESS-21
* **Status (round 49):** done with G132. log.cpp rotates at start (the last run's log kept as `stranded_together.prev.log`, `.prev2`, `.prev3`; skipped when another game holds the log) and caps a log at 64 MB (closed, rotated, reopened). A minidump on a crash the game reports (crash_dump.cpp, called from seh_guard's existing H_Veh detour, so no second handler fights the game's VEH; a pre-created writer thread; once per run, the newest 3 kept; not at the process exit). The tick-death emergency stop ran in a game: hidden `20261206-180202-two-games-crash-test` PASS (the forced tick fault on the guest: `[mod] EXCEPTION in the per-frame sync`, `session STOPPED (guest)`, the fault absorbed by the guard, no dump; the game alive and rendering 30 s later, exit 0; the host's previous log kept as .prev). Not proven in a game: a real (unguarded) crash's dump (unit-proven in st_log_rules_tests). The seh_guard coverage audit of the round 31-35 hooks was not redone here.

#### G14: CPU, frame-time and memory cost of all sync systems unmeasured

*Session; major; effort S; confidence high.*

* **Now:** No per-subsystem tick timing. Hidden runs use low graphics on an RTX 5080. A weaker PC or a leak over a 2-hour session would go unnoticed.
* **Approach:** QPC buckets per subsystem in sync::Tick, a '[perf]' line every 10 s, values in Status and the JSON. A 60-min soak scenario at a camp in rain with textures on.
* **Test:** Soak gate: tick p99 under 2 ms, working set growth under 100 MB/h. One real session on a mid-range PC.
* **Evidence:** dllmain.cpp:150-200; enemy_census.cpp:928, 1057; docs/hidden-testing.md:443-448
* *Merged from:* SESS-20

#### G16: The PlayStation pad (your DualSense Edge) bypasses the mod's input blocks, and the F9 menu is keyboard-only

*Session; major; effort M; confidence high.*

* **Now:** Wait, hold and carry blocks filter XInput, keyboard and mouse only. scePad/HID pads reach the game: she can move during a cutscene hold, and X can press RideOff. ImGui has only NavEnableKeyboard, so a pad-only guest cannot accept 'Teleport to host' or Leave.
* **Approach:** Zero buttons and sticks at the game's input manager (kInputMgr 0x147BE6330, device-neutral; already used by ride_together) while a hold or carry is active. Feed ImGui gamepad nav from the same state. Pad chord to open a co-op radial.
* **Test:** Test op injecting pad state during a hold. Local test with the DualSense Edge during a cutscene hold and a ride: Sam does not move, and the menu works by pad.
* **Evidence:** overlay_input.cpp:20-35, 155-175; overlay.cpp:233; ride_together.cpp:278-283; docs/debug-menu.md:265-266; docs/real-partner-body.md 24.11
* *Merged from:* SESS-18, UI-24 (pad part)

#### G21: Off-by-default and probe-only features need a ship/kill decision before real players

*Session; major; effort M; confidence high.*

* **Now:** Off by default (story_guest_lock is on since round 39, G41; enemy_hits_lethal and boss_hits_lethal are on since 2026-12-06, the user's decision): friendly fire, shots_bt_drop, bt_crystals, bt_sky, boss_puppet_life_line, vehicle_real_native, the Higgs mirror, story_movie (hangs). Meanwhile the K1/F1/C1/R2 stealth-breaking levers are ON at your request.
* **Approach:** A decision table with one row per key: ship ON, ship OFF with a launcher checkbox, or delete. Record it in coop-session.md. Each flip to ON gets one targeted scenario.
* **Test:** Per-flip lean scenario, for example the story_guest_lock refusal run.
* **Evidence:** config.hpp:163, 275, 280, 326, 331, 461, 581, 583, 690, 697; docs/enemy-sync.md:2563-2580
* *Merged from:* SESS-22
* **Status (round 49):** proposal written with M15 G134, no default changed: docs/friend-test.md "Proposed defaults for off-by-default keys" (pointer in coop-session.md) has one row per off-by-default key (23 rows: default, what it does, proposed ship on / keep off / remove, why), the probe-only and test-only keys, and the keys that are on but still need your choice (the stealth levers K1 / F1 / C1 / R2 with T1 / R1 / V1 and enemy_m2_probes; guest_stats). Proposed to ship on after one targeted run each: shots_bt_drop, bt_sky. Proposed to remove: boss_puppet_life_line, overlay_banners, bt_markers (custom UI, against the native-UI rule), the higgs option of boss_shared_classes (the puppet replaced it), story_movie (hangs). Needs your choice: boss_puppet_fight_hits, difficulty_follow, partner_activity_notice, mule_theft, the stealth levers, guest_stats; pause both and the offline guest have no key. Not done: the launcher's 'Co-op systems' switches (G22).

#### G10: A Steam transport fault or resolve timeout kills the link for the rest of the run

*Session; minor; effort M; confidence high.*

* **Now:** g_failed is latched and never cleared. Players must quit and relaunch. This is rare: Steam is required and the launcher checks for it.
* **Approach:** Tear down and re-resolve on the transport thread with backoff. Latch SEH faults per attempt. 'Steam not ready: retrying' label.
* **Test:** Unit test with the fake ABI faulting once. Hidden test op that forces SteamFailed, then connected within 60 s.
* **Evidence:** link.cpp:951-955, 1107, 1890; steam_transport.cpp:551-581; steam_transport.hpp:189
* *Merged from:* SESS-05
* **Status (round 49):** built. The link's restart thread restarts a failed Steam transport (resolve timeout / Steam not ready: re-armed acquisition; a fault inside steamclient: the fault latch cleared once a run) after 5, 10, 20, 40, then every 60 s; link-status.json `retrying`, the launcher's 'Waiting for Steam'. Unit-proven (TestRestart: a faulting attempt, then a ready one on the same object; a failed resolve, then ready). Not proven in a game: a hidden run cannot make steamclient fault on purpose.

#### G11: In-game reasons for a link rejection are missing, and update coordination is weak

*Session; minor; effort S; confidence high.*

* **Now:** The launcher shows 'The connection was refused' with the reason, and a game-version mismatch has an in-game banner. In game, though, a mod build mismatch, bad code or busy guest shows only 'Connecting...' forever. The join code carries no version. A ds.exe patch can turn features off on one side only, and the pair silently degrades.
* **Approach:** Map RejectReason to the title label and banners. Put the mod version in the DST1 code so Join warns before launch. Add a feature-parity table (both sides' HELLO parts bits) to the In-game page and F9 Status.
* **Test:** Hidden mismatched build id and wrong secret: waitlog the label text. Unit test of join-code parsing.
* **Evidence:** coop_rules.hpp:129-159; coop_session.cpp:2133-2137; link.cpp:538-541, 1014; core_text.cpp:593-597; core_model.cpp:341-342
* *Merged from:* SESS-06, SESS-07
* **Status (round 49):** built. The mod version in the DST1 code (`...@<SteamID64>#0.52.0`, outside the checksum; old codes still parse); the launcher's Join refuses another version with both versions named; a rejection by the host's game is said once a run per reason in the guest's own info log (nativeui::Post, the one line), on her title label (short form) and in the launcher. Unit-proven (DST1 vectors and version round trips, CheckJoinCode, RejectText/RejectTitle, the launcher's status text). Not run in a game: a real version mismatch (both hidden games run the same build). Not done: the version in the Steam invite / rich-presence code (old form; the HELLO still refuses a mismatch). Round 49 (M15 G130): done, the invite code carries `#<version>` and the Join tab also refuses a code with no version (an older Stranded Together).

#### G12: Partner leave and drop notices are thin; no in-world Leave

*Session; minor; effort S; confidence high.*

* **Now:** Host banners run only while connected, so the host sees nothing when the guest leaves. On the guest, a host game exit or crash looks the same as a network drop. Correction: a host quit-to-title and a game-version mismatch ARE shown. No F9 Leave; a relaunch within 3 s gets REJECT busy.
* **Approach:** CLOSE carries a reason. Host banners '<guest> left' and '<guest> lost connection'. Guest label '<host> closed the game'. F9 'Leave co-op'.
* **Test:** Hidden variants: guest quits, then the host banner; host process exits, then the guest label within 5 s.
* **Evidence:** coop_session.cpp:2131-2228; link.cpp:956-964; link_session.hpp:45
* *Merged from:* SESS-08, UI-31

#### G15: Link diagnostics: no loss, jitter or bandwidth; 'connecting' never escalates

*Session; minor; effort S; confidence high.*

* **Now:** Status shows RTT, rx, tx, route and reason only. rel_retransmits is computed but not shown. The launcher card says 'a few seconds' forever.
* **Approach:** Add loss %, jitter, retransmits per second and per-channel KB/s to status. After 60 s, a checklist card. Host notice 'a guest is trying to connect'.
* **Test:** Unit test of the status JSON. Guest started without a host for 90 s: the card escalates.
* **Evidence:** status.hpp:8-21; link.hpp:18-42; core_text.cpp:577-580; link_session.hpp:43-45
* *Merged from:* SESS-24
* **Status (round 49):** built and proven on UDP. A 10 s `[link] stats` line (rtt, jitter, loss, retransmits/s, KB/s per channel, rx; on Steam the route, pending bytes, send rate, ping, quality, send_fail / limit, ring_full, paced ticks, restarts); link-status.json `net` and `steam` objects; the launcher's quality line; 'connecting' over 60 s becomes 'Still connecting' with a checklist. Hidden `20261206-185010-two-games-link-stats` PASS (both games' stats lines, the host's link-status.json net object). The Steam suffix is unit-proven only (two PCs for a real route).

#### G17: Platform, overlay and install matrix untested (Steam overlay, fullscreen, HDR, GPUs, AV, non-ASCII paths, Win10, Proton, Epic store)

*Session; minor; effort M; confidence medium.*

* **Now:** HDR draws the overlay as plain UNORM (very bright). Swapchain recreation while the menu is open can fail. A fullscreen host broke a previous Local test. The binaries are unsigned. The log mangles non-ASCII text. An Epic or non-Steam DS install gets no clear 'unsupported' message.
* **Approach:** Clean-PC checklist in docs/packaging.md. HDR colour conversion. Rebuild the ImGui backend on ResizeBuffers. UTF-8 log. AV submission or signing. Launcher store detection.
* **Test:** Fresh VM or second PC run through the checklist. Two-PC matrix with the Steam overlay, alt-tab and HDR.
* **Evidence:** docs/debug-menu.md:261-278; docs/launcher.md:742-775; online_gate.cpp:200-201; core_model.cpp:336-339; hidden-testing.md:35
* *Merged from:* SESS-25, SESS-26, SESSION-ROBUSTNESS-M6

#### G18: Edge cases: several Steam accounts on the host PC, the host's read racing the game's own save rename, the title-ready time rule

*Session; minor; effort S; confidence medium.*

* **Now:** All three are unit logic only or never seen in a run. A slow first-launch title (shader build over 30 s) may receive the load too early.
* **Approach:** Wait for steam::QuerySelfId. Watch MoveFileExW for dattemp. Replace the 30 s rule with a game signal that the title page is active.
* **Test:** Hidden two-account-folder tree; a guest with a 45 s title delay.
* **Evidence:** docs/coop-session.md:257-263, 881-886
* *Merged from:* SESS-33

#### G19: No cross-feature desync digest or one-button resync

*Session; minor; effort M; confidence medium.*

* **Now:** Features heal themselves on their own (the world CHECK every 2 s, enemy RESYNC, story mismatch on load). Nothing compares the whole state or shows 'out of sync'.
* **Approach:** SYNC digest every 10 s: done_crc, episode, area, structure crc, vehicle set, boss phase, weather slot, feature bits. Guest banner. F9 Resync offers the newest save, then a teleport.
* **Test:** Forced divergence: banner within 15 s, digests equal after Resync.
* **Evidence:** world_share.hpp:14; world_share.cpp:1356-1363, 1842-1848; coop_session.cpp:1330; enemy_combat.cpp:1727-1735
* *Merged from:* SESS-19

#### G20: Late join into special host states (section, boss, cutscene, vehicle, private room)

*Session; minor; effort M; confidence medium.*

* **Now:** She gets the newest saved state, which may not contain the host's section or boss. The teleport offer lasts 90 s, is one-time and lives in F9 only. There is no landing spot next to a vehicle.
* **Approach:** After a late-join load, run FollowDecide and auto-teleport. When the host rides, seat her as passenger or place her beside the vehicle. Keep the offer until it is used, and make it pad-acceptable.
* **Test:** hostsave-late variants with the host in WW1, on a trike, in a cutscene: the guest within 20 m or in the same area within 60 s.
* **Evidence:** coop_session.cpp:112, 1844, 2183-2186; docs/coop-session.md:491-516
* *Merged from:* SESS-29

#### G22: Players cannot switch sync systems or co-op rules: the launcher regenerates session.ini on every launch

*Session; minor; effort S; confidence high.*

* **Now:** The launcher exposes only host_save, share_world, vehicle damage, gunfire, voice, sound, tags and collision. No switches for enemy sync, boss share, cut, section or story follow, voice_subtitles (story_guest_lock has one since round 39, G41), story_follow_wait_s, riding, BT or Odradek. Hand edits are lost (one_shot). That also blocks the stealth workaround the docs give players.
* **Approach:** An Advanced 'Co-op systems' and 'Co-op rules' page plus a persisted 'extra ini lines' box. Show the partner's per-feature state.
* **Test:** Unit test of the writer. Launcher-ini hidden run logs '[config] story_guest_lock=1'.
* **Evidence:** launcher_model.hpp:50-108; core_model.cpp:109-171; docs/launcher.md:411-437
* *Merged from:* SESS-23, UI-SOCIAL-M4

#### G23: Host save backups have no restore path

*Session; minor; effort S; confidence high.*

* **Now:** The launcher keeps the 5 newest backups, but there is no restore button. Players must copy folders by hand.
* **Approach:** Tools > Restore a save backup, with a pre-restore backup, refused while ds.exe runs. Optional session-end summary of mod-made content in the save.
* **Test:** Launcher unit tests with the fake Env.
* **Evidence:** docs/launcher.md:55-63, 763
* *Merged from:* SESSION-ROBUSTNESS-M4
* **Status (round 49):** built (unit-tested, no hidden run: launcher only). Launcher Tools > **Save backups**: the host backups newest first (time, Before co-op / Before a restore (undo), slots, size; another Steam account's greyed out), Restore... asks once, refused while any ds.exe, a session, the Local test or an update runs. `core::RestoreHostBackup`: the account folder backed up first (`backup.json` `"reason":"restore"`, `"from"`; the restored backup never pruned), then the account folder becomes exactly the backup's (Steam's `steam_autocloud.vdf` kept, `remotecache.vdf` and every other folder untouched) by a copy beside it and two renames (a failed rename puts the old folder back; an interrupted one is repaired next time), compared by SHA-256; refused with nothing changed for a link, another account's backup or a name that is not ours. `launcher.log` `save_restore ok=1 from=<stamp> undo=<stamp> ... verified=1` (no account or path). Built under M15 G133. Tests: st_launcher_core_tests 1278/1278 (new `HostSaveRestore`: own temp LOCALAPPDATA and game folder, real junctions, the undo restore byte-identical to the folder before, the model's rows and refusals); screenshot scene `46-tools-save-backups`. Docs: coop-session.md "Undo a session", FRIEND-GUIDE.txt 7, launcher.md. Not done: the optional session-end summary of mod-made content in the save.

## M3: Test infrastructure: story seeds, dev cargo, census probes, playthrough plan

Size **M**. Needs: nothing.

**Status (round 37): G27-G30 built and proven by hidden runs; G26 (the seeds) waits for your Local-test play.**
* G29 fixed: `story_order N` picks the running story record, not the DC nightmare rematch that shares its Order No.
* G27 partial: dev_cargo gives, drops and picks up order cargo by NameCode; delivery at a terminal is not provable with it (a NameCode piece belongs to no order).
* G28: bots, carts and world cargo census in both games with an offline match helper; collectibles not built. Review fix after the runs: the cargo walk read 8000 slots, but the baggage array has 7832 (the rest is the manager's own lists, read as 2 fake pieces); all four walks (actor census, dev tools, shot sync, BT tar) now stop at 7832, byte-checked at the range query 0x142CA898B; re-run 20261203-234807-two-games-actor-census passes (13/13 byte checks, host cargo 1569 = the earlier 1571 minus the 2 fakes; bots and carts 100 %, cargo 97.3 %).
* G30: docs/playthrough-plan.md and protected runs (protect.txt / tools/testenv/protected-runs.txt).
* G26: blocked in hidden runs; the body bag is Episode 1 Order 3 (id 30), and the capture steps are in docs/playthrough-plan.md "Seeds to capture".

**Goal.** Every later milestone can be proven: seeds at cargo-heavy and boss points, a sandbox dev_cargo tool, bot, carrier and cargo census actions, a correct order probe, and a per-episode playthrough plan.

**Why now.** The probes could not answer the body bag, bomb, bot, carrier, timer or death questions because seeds and census tools are missing. The story library has 5 of 10 slots used and no Episode 3-14 saves. Can run in parallel with M1 and M2.

**Deliverables**

* Story-library entries made from real Local-test play: Ep1 Order 3 after the body-bag pickup (round 37: the body bag is Order 3, not Order 2), a bomb order in progress, a timed premium order, a floating-carrier and bot unlock point (DC), and Ep 5, 9, 12 and 13 boss points
* dev_cargo op: CreateAndAddBaggageToPlayer by NameCode, sandbox-only, with an allow list
* Census actions: DSDeliveryBotGameActorUnit, DSCartGameActorUnit, world DSBaggage2 (NameCode, position), collectibles
* FillOrder fixed to pick the in-progress record, and the 25xxx record explained
* docs/playthrough-plan.md: one row per episode with seed, expected guest experience, gap ids and gate
* A 'protected' tag in Prune-TestRuns for runs that docs cite

**Exit criteria**

* Re-run of R1 and R2 on the post-pickup seed shows the body bag's case, model and attribute on both carriers
* 'story_order 0 2' at point 11 reports id 20, the same as the 'story 0' line
* dev-cargo-solo hidden run: give, drop, pick up and deliver a Normal M case at a terminal. Saves unchanged, 0 writes
* Census actions list bots and carriers in both worlds of a two-game DC seed, with match rates logged

**Risks**

* Seeds need real play time from you in the Local test
* CreateAndAddBaggageToPlayer may not create delivery cargo the terminal accepts

### Gaps in M3

#### G26: Story library has no seeds for Episodes 3-14 or cargo-heavy points

*Infrastructure; major; effort L; confidence high.*

* **Now:** 5 of 10 entries are used: Prologue Order 1, Episode 1 Order 2 (pre-pickup, per probe R1), Episode 2, Episode 2 Order 5, post-game Episode 15. Bomb orders, the post-pickup body bag, bots and carriers, and the Octopus, Quad, Titan, Whale and Amelie points cannot be reached in hidden runs. story_order 1 N helps for linear areas only.
* **Approach:** Capture saves in Local-test play with Story-Library -FromSandbox: Episode 1 Order 3 right after the body-bag pickup (first), a bomb order, a timed order, a DC bot and carrier point, and Episodes 5, 9, 12 and 13 boss approaches. Raise the library limit if needed.
* **Test:** Each seed loads and reports its episode and orders. R1 and R2 re-run on the body-bag seed.
* **Evidence:** docs/dev-tools.md story library table; build-testenv/notes-round35/map-catalogue.md section 1, 4; probe R1 point 11 (1 piece of 1.5 kg)
* **Status (round 37):** not feasible in hidden runs today; the seeds wait for your Local-test play, with exact steps. The body bag is Order 3 "[TOP SECRET] Cremation: President's Body" (id 30), not Order 2 (Order 2, id 20, is the morphine delivery that point 11 holds): the corrected label is `ep1-order03-pickup`. Probe run 20261203-233152-probe-body-bag (story-pack, solo; the verdict reads FAIL only because two optional steps failed: Order 3 has no order point to go to; 46 steps, saves unchanged, 0 game-server writes): at point 11 Sam is 7 m from the Capital Knot City terminal with the morphine; a lab `story_order 2 2` + `story_order 1 3` left Order 3 running (attempt 4) but no body bag anywhere (world-cargo census 35 pieces before and after, carrier 0 pieces), because the bag comes from Order 3's scripted scenes; the real route needs the terminal's delivery UI by blind pad input plus Order 2's four cutscenes, too many uncalibrated steps for two runs. Order 3's scenes: cs01_s00500 at (1719, 1091), cs01_s00700 at the Incinerator West of Capital Knot City (525.7, 329.0; now places.txt `incinerator-ckc`, with `ckc`). docs/playthrough-plan.md "Seeds to capture" has the step-by-step for the body-bag seed (load point 11 in Play with test save, deliver the morphine, play on until the bag is on Sam, save, quit, `Story-Library.ps1 -Add -FromSandbox test -Label ep1-order03-pickup`, `-Pack`) and the other 12 seeds with labels and stop points; the new scenario `story-seed-bodybag` checks the captured seed (Episode 1, Order 3 running, a held order piece; `gear 0` gives the bag's case, model and attribute). Not done: every seed (needs your play), and the library limit (10 entries; 18 needed).
* *Merged from:* STORY-29, CARGO-31 (seed part)

#### G27: No cargo test path: dev_give refuses cargo, and no delivery, order or locker scenario exists

*Infrastructure; major; effort M; confidence high.*

* **Now:** give_rules excludes cargo. The 100% save carries no delivery cargo. No scenario covers delivery or drop.
* **Approach:** Sandbox-only dev_cargo by NameCode through CreateAndAddBaggageToPlayer (0x142CD6A60) or CreateBaggage at Sam's feet, with an allow list. Scenarios two-games-cargo-drop, -order-deliver and -locker. Reuse the byte-checked AddBaggageToTemporaryList and PlaceTemporaryListBaggagesAroundPlayer.
* **Test:** dev-cargo-solo: give, drop, pick up and deliver at a terminal. Saves unchanged, 0 writes.
* **Status (round 37):** give, drop and pick-up proven in hidden run 20261203-225142-dev-cargo-solo (complete-100, solo, PASS, saves unchanged, 0 game-server writes): dev_cargo (sandboxed saves only, dev_give's gate, switch and budget) creates one of 6 verified order-cargo NameCodes on Sam through CreateAndAddBaggageToPlayer (the list item checked as non-Personal, delivery case), drops it with AddBaggageToTemporaryList + PlaceTemporaryListBaggagesAroundPlayer(1) (the u8 must be 1: 0 skips held pieces, the old shots 6 bug), and picks it up with AddBaggageToPlayerByGameActorId; piece #837 went on Sam -> on the ground (entity 123, the game's Carry on Back prompt) -> on Sam. Rules in dev_cargo_rules.hpp (154 checks). Delivery is NOT proven: a NameCode-made piece belongs to no order and HasCanDeliveryBaggage (0x1433CE970) is per order, so no terminal lists it; a delivery test needs an order's own cargo (story_order or a story-library point), not dev_cargo. The two-games drop / deliver / locker scenarios are not written.
* **Evidence:** docs/dev-tools.md:59-61; give_rules.hpp:8-12; dev_tools.cpp:85, 192-195; shot_sync.cpp:72-75
* *Merged from:* CARGO-31

#### G30: No end-to-end playthrough plan; run evidence is pruned after 3 days

*Infrastructure; major; effort L; confidence high.*

* **Now:** There are 361 scenarios, 204 of them two-games, and none plays an order's accept-carry-deliver loop. Cliff run folders have been pruned. Correction: the corpse delivery is Episode 1 (not Episode 2), Order 3 (id 30; round 37 G26: not Order 2, which is the morphine delivery of story library ep1-order02).
* **Approach:** docs/playthrough-plan.md with one row per episode: seed, required features, expected guest experience, gap ids, gate. Run as Local-test sessions. Protect cited runs from pruning.
* **Test:** Per row: a Local test with the launcher ini. Two-PC repeats of Episode 1 Order 2, the WW1 Cliff fight and the finale.
* **Evidence:** tools/testenv/scenarios; Prune-TestRuns.ps1:26; tools/testenv/cutscenes.txt cs00/cs01 rows
* **Status (round 37):** plan written and pruning protection in place; no Local-test or two-PC row played yet. docs/playthrough-plan.md has one row per episode (Prologue, Episodes 1-15): story content (Order No., mission id, area from cutscenes.txt / demo-scenes.txt / map-catalogue), the seed (5 existing library entries; about 14 needed, in a capture order), required co-op features, what the guest sees today, the gaps that bite, and the gate (existing or to-write hidden scenario, Local test with the launcher ini, two-PC repeats for Episode 1 Order 2, the WW1 Cliff fight and the finale). Prune-TestRuns.ps1 now never deletes a protected run: one holding protect.txt or named in tools/testenv/protected-runs.txt (an unreadable list stops the prune); Test-PruneTestRuns.ps1 covers it (st_testenv_prune_tests, all pass). The M1 runs 20261203-214000-two-games-gate-writes, 20261203-214250-two-games-gate-writes-nosync and 20261203-221005-two-games-gate-writes are listed and carry a protect.txt; the list also names the other cited runs still on disk (the G27 / G28 / G29 round-37 runs, the probe runs 204052 / 204541, the G109 FAIL runs 184329 / 184550). A dry run with a clock 7 days ahead keeps exactly the newest run and those listed. Not done: the Local-test and two-PC rows themselves, the to-write scenarios the plan names, and the seeds (G26).
* *Merged from:* SESS-32

#### G28: No census actions for bots, carriers, world cargo and collectibles; cargo actor ids differ between worlds

*Infrastructure; minor; effort M; confidence high.*

* **Now:** The probes could not answer the bot and carrier questions because no action lists them. Cargo actor counts differ between two loads of the same save (DSBaggageGameActor 1571 vs 1576, carts 18 vs 17), so actor ids cannot key a shared table.
* **Approach:** Census actions for DSDeliveryBotGameActorUnit, DSCartGameActorUnit (id, GUID, transform), world DSBaggage2 (NameCode, position, via the shot_sync baggage-manager walk) and collectibles. Match rates logged per world.
* **Test:** Two-game load of complete-100 and a DC seed: matched and unmatched counts logged.
* **Evidence:** docs/enemy-sync.md:139-148; shot_sync.cpp:72-75
* **Status (round 37):** done for bots, carts and world cargo; collectibles not built (no manager or actor class to walk:
  docs/debug-actions.md "Actor census"). `action actor_census <tag> [kinds] [radius]` (read only, no tier gate; 12 byte checks)
  logs one line per item and a per-kind count and CRC over keys without actor ids (locator GUID, else class and 1 m place; cargo
  NameCode and place, or Sam's slot while held); `tools/testenv/actor-census-compare.py` gives the match rates offline.
  Two-game runs on complete-100 (`two-games-actor-census`, both pass). `20261203-231551`: bots 1/1 (by GUID) 100 %, carts
  17/17 100 % (none has a locator: keyed by place), cargo 1571 vs 1576 pieces, 97.3 % matched. `20261203-231138`: carts 17
  vs 18 (94.4 %; the guest's extra cart at 0,0,0), cargo 1572 vs 1575. Both counted 2 fake pieces past the array's end (the
  walk read 8000 slots; the array has 7832, fixed after the runs: the counts above are 2 high in each world). The
  unmatched pieces sit on holder kind 8 and move (10-20 m apart between the worlds), plus pieces the guest's world adds after
  load. Not done: the DC-seed load, collectibles, a supervisor line (the helper runs by hand), what holder kinds 6-9 are.
* *Merged from:* CARGO-ORDERS-M06, probe suggestion 2

#### G29: story_order resolves a main Order No. to a 25xxx record instead of the in-progress one

*Infrastructure; minor; effort S; confidence high.*

* **Now:** At point 11 the in-progress record for Order 2 is main id 20, but story_order 0 2 reports id 25320. Order 5: 60 vs 25610. Order 1: 10 vs 25130. Sub orders match. Lab start, complete and fail of main orders may act on the wrong record, and any order HUD built on story_order would show main orders as not started.
* **Approach:** FillOrder prefers the record with attempt 4 or state 2, or lists all records with that Order No. Explain what the 25xxx record is. Re-check the R3 conclusions on the correct record.
* **Test:** story_load 10, 11 and 13: story_order 0 N reports the same id as 'story 0'. Repeat R3.
* **Evidence:** native/mod/story_jump.cpp:1009-1060; probe runs 20261203-204052, -204541
* *Merged from:* CRIT-04, probe item 5
* **Status (round 37):** fixed and proven in hidden run 20261203-222930-story-order-pick (story-pack, solo, PASS). The 25xxx records are the DC nightmare boss rematches (DSMainMissionResource, EpisodeId -1, no order point, ds/mission/nightmare_mission): 25130 / 25320 / 25430 / 25500 / 25610 / 25630 / 25640 carry Order No. 1-7 and 20130 / 20430 / 20610 / 20615 / 20640 carry their base orders' 16 / 46 / 64 / 65 / 68; they sit before the story orders in the main / sub list (DSMissionSystem +0x618B0), and FindOrder took the first DisplayNo (+0x40) match. FindOrder now collects every record with that Order No. and storyrules::PickOrderRecord picks (running first, then a story id over a nightmare id, then a DSExMissionResourceBase record; tests in story_rules_tests); op 0 logs '[story] order N record: ...; also with this Order No.: ...'; the order watch follows the acted-on record by id. Run: point 11 Order 2 -> id 20, point 10 Order 1 -> id 10, point 13 Order 5 -> id 60 and Order 6 -> id 65 (25630 also carries Order 6), each the 'story 0' id; point 12 Order 4 -> id 50 (not 25500). R3 change: the old start and lab complete were on 25500. Re-run on id 50: the start works (attempt 1 -> 4, state 1 -> 2, 'story 0' lists Order 4 id 50) and gear 0 still reads 0 resources 6 s later, so 'a main order start creates no cargo on Sam' holds on the right record. The R3 done_crc result for a main completion was on 25500 and is not re-measured.

## M4: Deaths, Game Over, faint and holds for both players

Size **L**. Needs: M3.

**Status (round 38): built, and each gap passes hidden runs except a Retry with a real checkpoint (none met) and New Game (Local test). Not yet tried on two PCs.**
* G33: the host's Knot Space / Game Over and his death cutscenes are a banner only for the guest in the open world (held only inside linear sections); cutscene holds release after `cutscene_hold_max_s` (60) or Keep playing.
* G31 / G32: her death, Seam, Game Over Retry / Continue / Load all end in the host's newest (or waiting) save plus a teleport to him; her Seam no longer blocks his follow saves.
* G35: faints are banner moments both ways; her far faint brings her back, his opens a one-time regroup offer (never across sections or regions).
* G36: partner vitals and down state under the name tag (STN1 capability bit), below every co-op notice. Reverted at the user's request (2026-12-04): native UI only; the nametag shows the name only.
* G34 / G37: his real death is a repatriation without a load (regroup offer); his Retry reloads her and teleports her once he is back; the enemy hold starts at the death; her death while owning a camp rejoins her (ownership returns to him).
* G38 (craters) and G39 (New Game) are not done.

**Goal.** Any death, voidout, Game Over, Retry or faint of either player ends with both players back in the same world, near each other, within 30 s, with a notice on both screens. No soft-lock, no stale save, no minutes-long input block.

**Why now.** These are the most common failure paths in a real playthrough (Demens rounds, falls, catchers, MULE knock-outs), and today they can soft-lock the guest or block the host's story saves behind her KnotSpace state. They block a full two-player playthrough.

**Deliverables**

* Open-world DownStep: when the guest is down, run the host's waiting save or request the host's newest save, then Teleport to host. StoryLoadWhileDown armed outside sections
* Guest H_wreq on 0x14362D750: her Retry and Continue redirect to the host's newest save, then teleport. Type-2 quick-save slots removed from coop-guest after each load
* Host KnotSpace/GameOver moment as banner-only in the open world (or a grace period plus death guard), and a 'Keep playing' choice on cutscene holds
* Host Retry and repatriation measured. Guest held until the host's post-retry save, then teleported
* Faint moment plus a regroup offer after a relocation over 200 m. Faint code in the SEH1 beacon
* ~~Partner-down and vitals line under the name tag~~ (G36, reverted 2026-12-04 at the user's request: native UI only, the name tag shows the name only), and host-side '<guest> is down' banners (G31 / G33 / G35 keep their own)
* Real-death scenarios with enemy sync

**Exit criteria**

* Hidden: guest killed in the open world (lethal test op or 300 m dev drop): back beside the host within 30 s, the host's pending follow save not blocked, 0 writes
* Hidden: guest Game Over then Retry, right after a fresh load with no checkpoint: no stuck screen, she loads the host's newest save
* Hidden: host Knot Space while the guest walks: her position keeps changing and a banner shows, with no 'guest held' line
* Hidden: host faints at a camp: the guest gets a banner and offer and ends within 10 m of the host
* two-games-enemy-camp real host death and real guest death: the down hold works, no MULE walk-off, sync back on after the reload
* Local test: real New Game, the guest enters the Prologue at the first autosave within 1 min

**Risks**

* The Seam may not use a load at all, so a different hook point would be needed
* Swallowing the guest's Retry could confuse the Game Over UI
* A real New Game cannot be done in a hidden run

### Gaps in M4

#### G31: Guest death in the open world: the Seam has no co-op handling, and her KnotSpace blocks the host's follow saves

*Player state; blocker; effort M; confidence medium.*

* **Now:** Her down timeout, fall rescue and death guard need a linear section (rescue_rules DownStep in_section gate). In the open world she waits in her own Seam, whose way back is a load of her own save, which she does not have. StoryCapBlock lists KnotSpace, and StoryLoadWhileDown is armed only by the section DownStep, so host story saves queue behind her. Sources: lethal Demens rounds (enemy_shots_hurt=1), big falls (a 520-damage fall in your play test), crashes. Correction: DS has no drowning.
* **Approach:** Let DownStep run in open regions. While she is down: load the waiting host save, or request the host's newest save (GSTATE, OFFER reason like late join), then teleport to the host. Send a down code to the host for a banner. Optional open-world fall rescue as a setting.
* **Test:** Hidden open-world guest death (health setter 0x1427400F0 set to 0, or a 300 m dev drop): she is back beside the host within 30 s, and a fake host story change during her down loads within 25 s. 0 writes.
* **Evidence:** rescue_rules.hpp:141-211; coop_rules.hpp:372-386; scene_sync.cpp:2074-2079; config.hpp:298; ride_together.cpp:541-556; docs/coop-session.md:632-663
* *Merged from:* PS-01, PLAYER-STATE-M04, COMBAT-16, PS-25, WORLD-15 (death part)
* **Status (round 38):** Open-world death done and proven; Game Over and voidout left to G32 / G35. rescue_rules DownStep now runs in open regions (`DownIn.open`; a section keeps its 20 s): after 3 s down (KnotSpace or PlayerDied) the coop gate loads a waiting host story-follow save even in the Seam (`SetStoryDownForce(on, open_world)`, StoryLoadWhileDown), so her KnotSpace no longer blocks the host's follow saves; with none waiting, at 6 s (then every 30 s) she asks for the host's newest save. New SCN1 message DOWN (type 8, 20 B, cap `kCapDown` 0x40: code up / died / Seam / Game Over, a want-save flag, area, down time, ask number; strict decoder `DownMsgOk`), sent on change, 1 s while down, 5 s while up. The host's HostStoryTick answers an ask with the save already on its way, the queued story save, or an offer of his newest save as a story follow (HostEvent `down`: skips the same-sha skip); the guest then verifies and teleports to him (StoryFollowLoaded). The host's banner "<guest> is down (in the Seam): she rejoins you at your newest save" (it overrides the partner-in-cutscene banner). Switch `down_rejoin` (session.ini, default 1). New sandbox-only op `dev_kill` (world class, refused on a real save; the health setter 0x1427400F0 with flag 1, byte-checked entry / write / PlayerDied request / RecoverFull's call, `__try`, turns itself off on a fault). Unit tests: rescue_rules_tests TestDownOpen (222 checks in all), scene_rules_tests TestDownMsg (540), testenv_tests (down_rejoin allowed). Proof: 20261204-003528-two-games-guest-down-open PASS (guest killed beside the host on the highway in Central: ask #1 at 6 s, load #2 offered at once, loaded from the Seam, verified, teleported 23.6 s after her death, 0 m from the host; then the host's story save (load #3) during her second death loaded 15.0 s after it; banner in `01-host-guest-down.png`; host saves unchanged, 0 game-server writes, Steam stats guard on); 20261204-003245 the same run before the banner fix. Not proven by a run: a real lethal Demens round or fall (only dev_kill), the 30 s re-ask, `down_rejoin=0`. Not done: her Game Over screen, Retry / Continue and voidouts (G32; StoryCapBlock still holds a load during Game Over), a guest-side banner, the optional open-world fall rescue; the down offer's STORY carries the host's current story (a verify mismatch is possible if his newest save is older), and it is not counted in StoryDue's 20 s gap.

#### G32: Guest Game Over, Retry and Continue (including mission Game Overs) are invisible to the session and may soft-lock or load a stale state

*Player state; major; effort M; confidence medium.*

* **Now:** On the guest, only the title flow, the load page, the converted load, New Game and the title load are hooked. The in-world load request 0x14362D750 is host-only. Her autosaves are refused and every load except (-2,5) clears the checkpoint record, so a Retry right after a load may do nothing (stuck Game Over), or reach a title load that the gate blocks. Type-2 quick saves are not refused and land in coop-guest. Mission Game Overs from her own copy (broken body bag, nuke timer, 00550 gas, Heartman timeup) take the same path. World counters, teleport and story verify are not re-run.
* **Approach:** Install H_wreq on the guest. Swallow her Retry and Continue, request the host's newest save, then teleport. Remove her non-host slots after each load (file side) or find a safe type-2 refusal bit. Also confirm whether the pause-menu Load is already blocked by H_decide.
* **Test:** Hidden: guest Game Over after a fresh load with no checkpoint (dev catcher or forced GameOver), then her Retry. Gate: '[coop] guest: in-world load request -> host's newest save #N', no stuck screen, world counter moved on both, teleport line.
* **Evidence:** coop_session.cpp:532-583, 611-632, 2336-2349; docs/coop-session.md:61-64, 148-170, 870-875; bt_sync.cpp:1051-1095
* *Merged from:* PS-02, PLAYER-STATE-M05, SESSION-ROBUSTNESS-M5, SESS-09, STORY-09, STORY-30, PS-24, SESS-10, UI-SOCIAL-M2, SESS-17 (in-world Load)
* **Status (round 38):** Done and proven for her Retry and the Game Over screen's Load; Continue and a mission retry built (same path, not hit by a run). H_wreq (0x14362D750) is now installed on the guest too (`g_guest_wreq`; needs kGuestReq: the entry plus five `call 0x14362D750` sites byte-checked (E8 + RipTarget): Game Over Continue 0x1433FE6FF, checkpoint Retry 0x142DCACC6, pause / Game Over Load 0x142636A1A, mission retry 0x143420087, the load flow's follow-up 0x14263F98F; a failed check leaves her Game Over the game's own and the session on). The hook tells callers apart by the return address (coop::rules::DecideGuestReq, unit-tested): her Continue / Retry / Load / mission retry are swallowed and the host's save that waits for her (received, not loaded: e.g. the G31 down offer), else the host save she is in (`g_world_job`), loads instead through the game's own pause-menu load 0x142636990 (the call the Game Over screen's Load makes; its GameOver branch picks the flow argument), so the Game Over UI always gets a load and never sticks; a load already on its way swallows the request; the follow-up and unknown callers pass. The tick waits for the new world (GuestLoadTick wait_world; RESULT only for a waiting save), then teleports her to the host (StoryGuestTick, log "Game Over: teleport to the host"; a story-follow save also verifies). H_decide no longer blocks the Load page in the world while the redirect is on (still blocks at the title). Quick saves: none was ever written by the guest in any recent run (30 runs' guest scratch listings: quicksave folders empty; why the post-load quick save never lands is not proven); a file-side sweep is in anyway (10 s after each load reaches the world, then every 60 s, never while the save system is busy: plain files in `quicksave<N>` only, below the co-op folder, logged). New sandbox-only op `dev_gameover` (the game's DSMissionLogicCommand GameOver 0x1433C9A60, byte-checked with its flow manager / request targets: type 1, reason 13 as a voidout's); Command 7 (`coop_session 7 2`) now also runs on the guest as her Retry. Proof: 20261204-011014-two-games-guest-gameover PASS (A: her Retry 1 s after a fresh load with no checkpoint -> "in-world load request #1 (TEST: retry ...) -> the host's newest save #1 (manualsave5, the one you are in)", new world 5.8 s later, teleported 0 m from the host from 370 m away; B: dev_gameover -> the voidout's Seam, cutscenes and Game Over screen (~95 s), pad A -> Load page -> "in-world load request #2 (Load ...) -> the host's newest save #2 (manualsave6, it was waiting for you)" (his G31 down offer, held at the GameOver gate until then), new world, verified, teleported 0.01 m from him; screenshots 03/04 in the world, not stuck; host saves unchanged, 0 game-server writes, Steam stats guard on, no quick-save file in her folder). 20261204-010541 the same run before the scenario regex fix (functionally identical). Not proven by a run: the Game Over Continue item (pad A landed on Load), the checkpoint Retry with a real checkpoint, a mission Game Over (body bag, timers), the sweep removing a real file. Not done: a faster Game Over than the voidout's for tests; the host's down banner for her Game Over (RescueTick still sends DOWN only for KnotSpace / PlayerDied); the redirect keeps her world counter (the host's world did not change; only her local world serial moves).

#### G33: Holds block the guest's input for up to 10 min while her world keeps running (host Knot Space or Game Over, unfollowed host cutscenes)

*Player state; major; effort S; confidence high.*

* **Now:** SectionHold returns hold for the host's GameOver or KnotSpace moment before any section rule, in the open world too. A host cutscene the guest cannot follow holds her with block_input. Her game is not paused: replayed rounds, BTs and timefall can hurt her while she cannot move, and she may be held while driving.
* **Approach:** Open world: banner only for KnotSpace and GameOver, or a grace period that holds only when she is not alerted or riding, with the death guard and ride shield while held. A 'Keep playing' choice and an elapsed timer on cutscene holds. Show the host's subtitles (G48).
* **Test:** Unit test of SectionHold for an open-world host KnotSpace. Hidden: host down while the guest walks by pad script: her position keeps changing and there is no 'guest held' line.
* **Evidence:** scene_rules.hpp:1284-1313, 1398-1405; scene_sync.cpp:808, 2131, 2205; coop_session.cpp:2239-2240; config.hpp:298
* *Merged from:* PLAYER-STATE-M02, UI-SOCIAL-M3
* **Status (round 38):** Open world done and proven: SectionHold holds for the host's Game Over / Knot Space only inside a linear section (the host's, or one the guest is still in: scenerules::MomentHoldsIn); in the open world it is a banner only, the input free; the staff roll still holds. Cutscene holds the guest cannot follow: released after `cutscene_hold_max_s` (default 60 s; 0 = the 10 min cap only) or at once by the F9 menu's **Keep playing** (`scene 9` in hidden runs); the banner counts down while held and says "you keep playing" after. Unit tests: scene_rules_tests TestSectionHold (open world vs section vs left vs countdown vs region), TestHoldKeep, TestText. New hidden-run op `scene 8` (the host's AREA carries a fake Game Over / Knot Space; nothing in the host's game changes). Proof: 20261204-000411-two-games-host-down-banner PASS (fake Knot Space 40 s: guest `[scene] host Knot Space: banner only (...)`, banner "The host is in Knot Space" on screen, two pad walks of 2.33 m and 1.42 m inside it; fake Game Over 15 s: banner, a 1.28 m walk; no `guest held` / `section hold on` line; saves unchanged, 0 game-server writes, Steam stats guard on). Not proven by a run: the Keep playing release (choice or timer) behind a real uncatalogued host cutscene, and a real (not faked) host death; the host's subtitles (G48) not done. Correction (review): the proof above fakes only the AREA bits and sends no CUT, so it missed the cutscene path: a real host death in the open world still held her through his death's and his wake-up's cutscenes (kind 1, GUID zero at first; run 20261204-025829: `host cutscene kind 1 (...): guest held` at 79.8 s for 13 s, again at 104.1 s). Review fix (built, not yet proven by a run): `HoldIn.host_down` / `linear` make every host cutscene while the guest's down tracker of the host is on (his AREA's Knot Space / Game Over until he is back; latched per cutscene, `Episode.down`) a banner only ("the host is down in the open world") unless he or she is in a linear section (scene_rules_tests TestHoldHostDown); `two-games-enemy-camp-host-death` now checks no `guest held` line after his death. Until that run passes, a real host death may still hold her; no death guard / ride shield while held was added. Proven (round 38): `20261204-035230-two-games-enemy-camp-host-death` PASS, a real host death (`dev_kill`) at the MULE camp: `host Knot Space: banner only`, his death's cutscene (81.1 s) and his wake-up's (104.6 s) both `host cutscene kind 1 (...): banner only (the host is down in the open world)`, no `guest held` line in her log (`nolog`). Still not proven: a host death inside a linear section (still a hold there), Keep playing behind a real uncatalogued cutscene.

#### G34: Host Retry and repatriation: the guest is sent to the newest autosave, not the host's checkpoint, and the real path is unmeasured

*Player state; major; effort M; confidence medium.*

* **Now:** Correction: the guest DOES get '<host> is in Knot Space' and Game Over banners plus a hold. The host's Retry is followed approximately with the newest autosave, which may predate the order, so her cargo and timer state differ. Whether a non-voidout repatriation is a load at all has never run.
* **Approach:** Measure with a real host death. Hold the guest until the host's post-retry save and offer that one, or teleport her to the host's post-retry pose and mark her mission state stale. A distinct 'repatriation' reason.
* **Test:** Story point 11 with the host in Order 2: story_order 4 fail, then coop_session 7. Gate: guest within 20 m of the host, story tag matches after the first host save.
* **Evidence:** docs/coop-session.md:61-63, 248-252, 870-875; scene_rules.hpp:883-905; docs/real-partner-body.md:4646
* *Merged from:* PS-03, STORY-MISSIONS-M3, SESS-16 (retry part)
* **Status (round 38):** Measured, built, partly unproven (docs/coop-session.md "The host's death and Retry"). Measured in hidden run 20261204-025829 (FAIL at a later step, kept): `coop_session 7 1` found no checkpoint before or after a host manual save; the host's real death (`dev_kill` at the MULE camp SW of Lake Knot City) went bit 42 -> Knot Space 4 s later -> a 13 s death cutscene -> the Seam -> (1.1 s after a pad A) a loading screen and back at his last save's place 3024 m away after 53.8 s, with **no load request** (no 0x14362D750 call, no world change seen by the mod): a non-voidout death without a checkpoint is a repatriation, not a save load; the guest got only the Knot Space banner and stayed 3028 m from him. Built: (1) scene_sync `DownWatchTick` logs every down of both games and the host's down on the guest (where, how long, how far back, whether a game loaded); (2) his far repatriation (no load on her side, a jump over 200 m, she over 30 m away) opens G35's one-time regroup offer with its own text "<host> died and was repatriated 3.0 km away: hold F or the pad's X to join them (60 s)" (`RegroupOffer.repat`, `RegroupText(..., repat)`); (3) his Retry (index -2) is a "repatriation": `[coop] host: repatriation (load #n)` and her banner "<host> retried from a checkpoint: you rejoin them (repatriation)"; she still loads his newest autosave (approx; keeps the world counters in step), then is teleported to his post-retry position once his STATE says world (`coop::rules::RepatriationTpStep`: 2 s, then up to 60 s, else his last known position), and his game's next save is armed as `SectionArm::repatriation` (offered at once, no gap, whatever the story: it carries his retry's mission state; none is forced); (4) `coop_session 7 2` without a checkpoint now clears the host's pending load (the game ignores it, he stays in the world). No new ds.exe call site or hook. Unit tests: save_xfer_tests 518 (repatriation arm, RepatriationTpStep), scene_rules_tests 600 (the offer's text), all 71 ctest targets pass. Not proven by a run: the regroup offer after his repatriation, a Retry with a real checkpoint (none met), the repatriation teleport and story-follow offer, the gate (her within 20 m, story verified after his first save). Blockers met: the game refuses every save at the MULE camp (refusal 0x2 for autosave and manual; runs 20261204-025209 / -025604), so the scenario saves on the highway; the run budget (3) was spent. Scenario `two-games-enemy-camp-host-death` is updated to the measured path for the next run. Review fix (built, no run yet): StoryGuestTick's generic teleport no longer runs while the repatriation's waits for his world (`!s.tp_repat`): before, 2 s after her load it teleported her to his stale (pre-retry) position and the 'go' teleport never came; the scenario now needs the ", back in the world," (or the 60 s "late") line and refuses the generic one. Proof (round 38, after the review fixes): `20261204-035230-two-games-enemy-camp-host-death` PASS: his real death without a checkpoint, the death cutscene (it comes only with his stick input in the Seam: none in 60 s without it, run 20261204-033942), a pad A in the Seam, back at his last save's place 3024 m away after 52.2 s with no load; her `down over: the host is back after 48.1 s, 3024 m ... no load here; the regroup offer opens (his repatriation)`, offer #1 "The host died and was repatriated 3.0 km away: ...", `scene 10` accepted after 12.5 s (the presses before were dropped while his wake-up cutscene ran), placed 3028 m, check 0.0 m from him; host saves unchanged, 0 game-server writes, Steam stats guard on. 20261204-034301 (FAIL: the check line raced its step) and 20261204-034632 (every required step passed; two optional steps watched the wrong window) are the same path. The Retry part (R) is now its own scenario `two-games-host-retry` (on the highway: `coop_session 7 2`, her repatriation load, the ', back in the world,' teleport, the "repatriation" offer of his next save, verified, the teleport; gate within 20 m by log_positions): run 20261204-040424-two-games-host-retry PASS (43 steps): her repatriation load (save #2, approx) at 55.4 s, the ', back in the world,' teleport 2 s later, no early generic teleport (nolog), and his next save offered as `(manualsave1, repatriation)` at once; host saves unchanged, 0 game-server writes. Still not proven: the Retry with a real checkpoint (none met), the roadmap's story point 11 test.

#### G35: A faint (knocked out by MULEs) moves the player about 2 km away with no follow and no notice

*Player state; major; effort M; confidence medium.*

* **Now:** Faint (gs bit 14) is not a scene moment, so there is no banner either way, and the beacon down code is never a faint. The game teleports the fainted player away; the other is left at the camp with mirrors released as 'host far'. Relayed PHIT melee may faint the guest.
* **Approach:** Faint as a banner moment. After the faint ends with a jump over 200 m, a one-time regroup offer or an automatic guest teleport. Faint code 3 in SEH1 byte 22.
* **Test:** Hidden camp run with a forced host faint: banner, position jump in the log, guest within 10 m after the offer.
* **Evidence:** docs/enemy-sync.md:868-873; scene_rules.hpp:883-892; enemy_rules.hpp:1656-1670; coop_rules.hpp:356
* *Merged from:* PLAYER-STATE-M01, PS-14 (faint part)
* **Status (round 38):** Done and proven for a forced faint both ways. A faint is a banner moment (`kMomFaint`, "<name> fainted (knocked out)"): the host's AREA carries gs bit 14 (only to a peer with the new HELLO cap `kCapFaint` 0x80, `AreaGsFor`), the guest's DOWN has the new code `kDownFaint` 4 (never with a save ask; to an old host she sends up). SEH1 beacon byte 22 carries the faint as code **5** (`PlayerDown::faint`, `kBeaconDownMax` 5), not 3 as planned: 3 and 4 are already the test fakes; a faint never holds enemies (`DownHolds`), and a peer without kCapFaint gets 0 (`BeaconDown`). The regroup (scene_rules FaintStep / RegroupAfter / OfferStep, scene_sync FaintTick; `faint_regroup`, session.ini, default 1, only with `host_save=1` and cutscene_sync; otherwise a banner only): a faint is over 2 s after bit 14 clears (no readable position 20 s after: no regroup); a jump over 200 m (`kFaintJumpM`) with her more than 30 m from the host then either takes the guest back to him at once (her faint) or opens a one-time 60 s offer on her screen after his ("The host fainted and woke up 1.7 km away: hold F or the pad's X to join them (60 s)"; held 0.8 s; closed when she is within 30 m, the link / session / open world is gone, or after 60 s; `scene 10` in hidden runs); the teleport goes through game::PlacementGate, retried 1 s for 15 s, with a distance check 3 s later. New sandbox-only op `dev_faint [x y [z]]` (dev tools world class, refused on a real save, once per 30 s: the flow manager's Faint request 0x14341F3D0 with the game's wake point 0x14269B150 logged, both byte-checked with the Faint flow's record id 5 / gs request and Sam's faint state's four calls; `__try`; off on a fault); a long faint move ends on the loading screen's "Resume Game" (gs bit 41), which the op presses for the hidden player 2.5 s in through story_jump's checked OnPressAccept (`storyjump::PressLoadingAccept`). Unit tests: scene_rules_tests TestFaint and TestDownMsg (595 checks), enemy_rules_tests (1129), shot_wire_tests (2605), testenv_tests (faint_regroup allowed). Proof: 20261204-015347-two-games-host-faint PASS (A: host dev_faint on the highway in Central, wake 1661 m away at Distribution Center North; guest banner "Your partner fainted (knocked out)" / "The host fainted ..." from his AREA and beacon code 5; his faint over after 21.2 s, 1662 m jump in both logs; offer #1 on her screen (`02-guest-offer.png`), pad X held -> accepted after 1.4 s, placed 1663 m, check 0.1 m from the host; B: her dev_faint 1662 m back to the highway: the host's "the guest fainted" banner (`04-host-guest-fainted.png`), her faint over after 22.2 s, taken back at once, check 0.3 m; host saves unchanged, 0 game-server writes, Steam stats guard on). 20261204-014549 the same scenario before the Accept press (the host stood on the loading screen until the end). Not proven by a run: a real MULE knock-out (the game's own wake point was Sam's own position, 0 m, in both games: the dev op uses an explicit point), the F key, the offer's expiry / nearby cancel, an old peer without kCapFaint, `faint_regroup=0` / host_save=0. Not done: relayed PHIT melee fainting the guest is unchanged; a real player presses the loading screen's Resume Game himself (the mod presses it only for dev_faint). Review fix (built, unit-tested, no run yet): a regroup teleport (her faint's or an accepted offer's) runs only when both are in the same open region (`scene_rules::RegroupPlace`: not while his fresh AREA says a section, another region or an area change, nor while she is in a linear area), checked at her faint's end and again before each placement try; log `no regroup (the host is in a section)` and the like (scene_rules_tests TestFaint).

#### G37: A real player death in combat with enemy sync has never run

*Combat & bosses; major; effort S; confidence high.*

* **Now:** The down hold and the 'MULEs walk off when the host dies' fix were proven only with the enemy_sync 9 fake. Unknown: whether sync comes back cleanly after the host's Game Over reload, and what happens to camps she owns while she is down.
* **Approach:** Scenario steps that kill each player for real during a camp fight in a sandbox.
* **Test:** two-games-enemy-camp variants A (host dies, retries) and B (guest dies while owning the camp): hold works, sync back on, no walk-off, no stuck KnotSpace.
* **Evidence:** docs/enemy-sync.md:1640, 1921, 2337-2342; docs/coop-session.md:61-63
* *Merged from:* COMBAT-REMAINING-M3
* **Status (round 38):** A measured, a fix built, B not run. A (run 20261204-025829, the host killed for real at the MULE camp with her mirrors on): her mirrors were released 0.02 s before her hold came (`mirror refused ...: hidden or asleep on the host`, then `[enemy] host Sam down (KnotSpace ...; its beacon): holding 0 mirrors`): his game hides / puts to sleep his enemies in the same tick its Knot Space bit comes, while his beacon's down code (Knot Space / Game Over only) came 4 s after his death. Fix: `erules::DownOfState` counts PlayerDied (gs bit 42) as down (sent as the Knot Space code 2, old peers know it), so the hold is in force at the death itself, 4 s before the hide (enemy_rules_tests 1133). His back: `[enemy] host Sam back: resuming 0 (... down 50.7 s)`; no stuck Knot Space (his down over after 53.8 s), no FAULT; the reload question did not arise (no reload: he was repatriated 3 km away to his last save's place with no load, see G34). B (the guest dies while owning the camp) did not run: the forced take found no camp (`enemy_own 0 2`: no candidate) with the host 3 km away; the scenario now regroups and returns both to the camp before B. Not proven by a run: the hold with bit 42 (no run since), sync back on after a reload, B. Host saves unchanged, 0 game-server writes, Steam stats guard on in all three runs. Proof (round 38): `20261204-035230-two-games-enemy-camp-host-death` PASS. A: `[enemy] host Sam down (...; its beacon): holding 6 mirrors` at the death itself (bit 42; 4.1 s before his Knot Space), the 6 near mirrors held 53.2 s (`host Sam back: resuming 6 (held 6 ...)`), only the 4 beyond 120 m released `host hidden` on the Knot Space tick (the usual rules): no walk-off; after him back 3 km away they are released `host unrealized` (his MULEs unloaded); back at the camp, mirrors on again. B: the forced take (`camp cp 04004 -> guest (forced: n=10 of 10`), her `owned here: n=10`, her `dev_kill`: the host's `guest Fragile down (...): holding 6 followers, hiding 3` at once, her G31 ask at 6 s, his newest save offered (load #2), her load from the Seam, her `sync on (guest)` and mirrors on again 5.0 s after her load reached the world, `guest Fragile back: resuming 0`, her teleport to him; the host's sync goes off at her reload (`sync off: fingerprints not ready`) and every guest-owned MULE comes back to him (`OWN ... back here (epoch 3; mirroring off ...)`), then `sync on (host)` 12.5 s later: her camp ownership does not survive her reload (as enemy-sync.md 14.9 says of a death's reload); no FAULT; host saves unchanged, 0 game-server writes, Steam stats guard on. Not proven: the host's reload after a real Retry with a checkpoint (none met: his death was a repatriation with no load), a death in a real fight (only dev_kill, MULEs idle).

#### G39: Starting from New Game and the Prologue is unproven

*Player state; major; effort M; confidence medium.*

* **Now:** The guest waits at the title for the host's first autosave. That path was proven only with an existing slot standing in (op 9). Hidden runs stop at HDR Settings, and the Prologue's long no-save stretch could keep her at the title for a long time.
* **Approach:** Local test first. If the wait is long, show an ETA banner and let her watch the host's catalogued cutscenes from the title wait.
* **Test:** Local test New Game with both games: the guest is in the world within 1 min of the first autosave.
* **Evidence:** docs/coop-session.md:245-247, 876-879
* *Merged from:* SESS-16 (New Game part)

#### G36: No partner status: health, blood, stamina, BB, cargo condition, battery, down

*UI & social; minor; effort S; confidence high.*

* **Now:** Name tags carry a name only (STN1). The host gets nothing when the guest is down, only a voidout toast. The guest gets host GameOver and KnotSpace banners only.
* **Approach:** A 1 Hz vitals block on STN1 with a capability bit: health, blood, stamina, skeleton and vehicle battery, boots, down code. A bar under the tag and banners '<partner> is down / in the Seam / back'. Display only.
* **Test:** Codec unit test. Hidden: damage op on the guest, the host status shows the change, a fake down shows the banner.
* **Evidence:** nametags.cpp; pose_wire.hpp; link.hpp:30, 67-70; bt_sync.cpp:1085-1095; scene_sync.cpp:2130-2131
* *Merged from:* PS-04, UI-26, EQ-31, PS-20 (display)
* **Status (round 38):** Done and proven for health, blood, stamina, battery, boots and the down code; display only. STN1 flag bit 1 `kNameVitalsOk` (every STN1 of this build) and bit 2 `kNameVitals`: an 8-byte block after the name (down code, valid bits, five percents), sent only after the partner's STN1 said it takes it, so an old decoder (size 8 + len, unknown flags cleared) still decodes every frame it gets; ~1 Hz with STN1, the next datagram after a down code change; STN1 now also goes with an empty name when the block is sent (no name in hidden runs). Values read only, 13 byte checks in three groups (status / battery / boots; a failed group sends unknown); the down code from the game state bits (`vitals::DownOf`, SCN1 DOWN's codes plus faint 4). The partner's tag gets a health bar and a line ("blood 100%  ·  stamina 100%  ·  battery 100%  ·  boots 31%", or "DOWN: in the Seam" / "FAINTED"); the banner "<partner> is down / in the Seam / down (Game Over) / fainted (knocked out)", then "<partner> is back" for 6 s, at the lowest priority in scene_sync's Presence (only where the G31 DOWN, G33 moment, G35 faint and cutscene banners do not speak: no duplicates). New pure header `vitals_rules.hpp`; new hidden-run ops `name_tags 4` (log) and `name_tags 5 <code> [s]` (automation only: fake our down code in the block); `dev_kill <h>` (sandboxed saves only) sets his health to h (a damage; he lives). Unit tests: net_tests TestVitals (old-decoder compatibility both ways, round trip, clamping, strict decode, Pct / DownOf / TagLine / Describe / the banner sequence), overlay_tests, testenv_tests. Proof: 20261204-022352-two-games-partner-status PASS (the guest's dev_kill 400: the host's `partner vitals: health 42%` 1.6 s later; her faked Seam: the host's banner "Your partner is in the Seam" and her tag "DOWN: in the Seam" with a half bar (`02-host-guest-in-seam.png`), back, ended; his faked faint on her screen; host saves unchanged, 0 game-server writes, Steam stats guard on). 20261204-021840 (no STN1 without a name) and 20261204-022201 (a scenario race) failed before the fixes. Not proven by a run: a real death / Seam / faint feeding the block (only the fake; the codes are SCN1 DOWN's), a peer without the bit (unit test only; HELLO rejects mixed builds anyway). Not done: BB state, cargo condition, the vehicle battery. Review fix (built, no run yet): the lowest priority held only inside scene_sync (coop_session laid the scene banner over its own notices and cleared the late-join teleport offer); the status now goes in `scene::View::status` and coop shows it only where no banner of its own nor a scene banner speaks (`[coop] partner status '...' under the co-op notice '...'` when one does), so "<host> is back" no longer replaces "<host> retried from a checkpoint ..." and never clears the teleport offer.
* **Status (2026-12-04): reverted at the user's request: native UI only; nametag shows the name only.** The tag's health bar and status line, the "<partner> is down / in the Seam / back" banner, the STN1 vitals block (bits 1 / 2; STN1 is the v1 frame again), `vitals_rules.hpp`, net_tests TestVitals and the `name_tags 4` / `5` ops are removed; `two-games-partner-status` is retired (its run 20261204-022352 stays protected as history). The partner's down moments keep their own banners (G31, G33, G35). The Sam field offsets it read stay recorded in docs/real-partner-body.md section 10.7 for a later native display, if any.

#### G38: Voidouts are a blast on the other screen only; craters are never shared

*Player state; minor; effort M; confidence medium.*

* **Now:** The blast is mirrored (bt_void=1) with a toast. The crater record is dropped (kCraterDropped) because it made a mission-progress server write. The host's crater reaches the guest only through a later save. A guest voidout's crater stays in her sandbox. No shared game-over rule.
* **Approach:** Arm story follow on a host crater-list change. After G01, consider applying the crater without its write. Decide the voidout rule with you.
* **Test:** Lab host voidout: VB on the guest, 0 writes, crater on the guest after the next follow.
* **Evidence:** bt_void_rules.hpp:32-51; config.hpp:569-581; docs/enemy-sync.md:4400-4402, 4896-4930
* *Merged from:* PS-11, BT-05, WORLD-20

## M5: Story progression and order awareness

Size **XL**. Needs: M1, M3.

**Status (round 39, part A): G40 to G44 built and proven in hidden runs (story-pack point 13). Part B (G45 to G49) follows. Not yet tried on two PCs.**
* G40: the host's orders and his order pieces reach the guest (ORD1, `order_relay`), shown in a "Host's orders" panel with real order names. Proof 20261204-043243-two-games-host-orders. Reverted at the user's request (2026-12-04): native UI only; the orders panel is gone, ORD1 stays for logs and follow.
* G41: `story_guest_lock` on by default (main and sub), in the launcher; her lab completes are refused with a banner. Proof 20261204-045759-two-games-guest-lock.
* G42: an order start (also fail / complete, unit tests only) arms the follow and the host's game makes its own quick save (`story_follow_quicksave`); the guest verified Order 39 about 18 s after the start. Proof 20261204-053009-two-games-follow-save.
* G43: the follow and cap blocks cover boss fights, results, riding, terminals, the private room and the game's save refusals; a 10 s countdown before a cap load. Proof 20261204-054907-two-games-story-cap (menu case only).
* G44: world progress (connection levels, Q-pid units) folded into the story key as a low-priority follow. Proof 20261204-061841-two-games-world-progress. Review fix: a queued normal save replaced by a low-priority one keeps its priority (and a section's offer-at-once); save_xfer_tests covers it.
* Open: a pad accept, a real delivery or order failure in a run, a real fight at the cap, the ORD1 piece scan's cost per tick (it copies about 4.5 MB once a second). (two-games-host-orders was re-run with the follow save after the native-UI revert: 20261204-080256 PASS.)

**Goal.** The guest always knows what the host is doing (orders, destinations, timers, cutscene dialogue), cannot advance the story alone, and catches up quickly when the host starts or finishes a mission.

**Why now.** Today the guest follows blind between saves. She can complete main or sub orders in her sandbox and diverge, and missions the host starts never reach her. This is the backbone that mission cargo (M6) and shared deliveries (M9) build on.

**Deliverables**

* ORD1: the host's in-progress list (progress_order, progress_id, main, already read by story_state.cpp) plus destination and timer once decoded, reaching the guest's log, her follow and her holds, and her game's own order list and markers (no custom panel: native UI only, 2026-12-04)
* story_guest_lock on by default with bits for main and sub, a scenario proving it, a terminal banner for the guest, and a launcher option
* Story trigger armed on a main order start (state 1->2) and on order failure, plus a 'Sync guest now' prompt or an optional host quick save
* StoryFollowBlock and StoryCapBlock extended: BossBattle, Result, riding, the terminal, radio, Onsen, HeartmanRoom, Renovation, the combat alert. A 10 s countdown before a cap load
* World-progress CRC (connection stars, prepper joins, Q-pid) arming a low-priority follow
* Guest mission-node and arrival logging, then a hold or refusal while the host leads
* Order timer census and display
* Subtitle relay (SUB1) for unfollowed cutscenes, radio and telops. Cutscene catalogue extended to main-order networks plus WW2 and Vietnam
* Summary diff after followed cutscenes
* world_anim 'loaded' mirrors on the guest (no mission event)

**Exit criteria**

* Story point 13, two games: the guest's log lists 'Order 5 (main), Order 6 (sub)' within 3 s; an order the host starts reaches her own order list (follow) with her game's 'Order undertaken' line
* Lock scenario: the guest's main and sub deliveries are refused with a banner, her done_crc is unchanged and no terminal UI hang (screenshot)
* The host accepts an order and autosaves: the guest follows and has the order active within 30 s of that save
* Unit tests for every new block bit. Story-follow-gate run: no load while riding past the cap
* An uncatalogued host cutscene: the guest overlay shows the host's subtitles

**Risks**

* A refused success call at a real terminal may hang the result UI
* No safe mission start is known, so a real mission mirror stays out of reach and only information is mirrored
* Arming follows on order starts adds more full reloads

### Gaps in M5

#### G40: The host's accepted and in-progress orders are never relayed or shown to the guest

*Story & missions; major; effort M; confidence high.*

* **Now:** Probe R2: orders accepted before the host's last offered save exist identically in her world (attempt 4, same cargo). Orders accepted after it are missing (no cargo, waypoint or scripted content) until the host completes one and saves. The host's story probe already reads progress_order, progress_id and main (up to 6), but StoryTagMsg carries none of it. The guest has no 'host is on Order N' HUD.
* **Approach:** Phase 1: ORD1 carrying the in-progress list (from story 0, not story_order, see G29) plus the carried pieces' NameCodes at 1 Hz and on change. On the guest: the log with localized names, her game's own order list (after each follow) with the host's tracked / hidden choice mirrored and her game's own 'Order undertaken' / 'Order completed' lines; destination markers are the game's own (G59). Phase 2: arm a follow on order start (G42). A real mission mirror stays out of scope until a safe mission start is found.
* **Test:** Story point 13, two games: the guest's log shows 'Order 5 (main), Order 6 (sub)' within 3 s. The host accepts an order by pad: her log takes it, her game posts 'Order undertaken', and after the follow it is in her own order list.
* **Evidence:** story_rules.hpp:95-113; scene_rules.hpp:142-146; story_state.cpp:321-326; probe R2
* *Merged from:* CARGO-01, STORY-01, UI-06, STORY-MISSIONS-M6
* **Status (round 39):** Phase 1 built and proven (docs/coop-session.md "The host's orders on the guest's screen"). ORD1 (order_rules.hpp, behind the SCN1 HELLO bit kCapOrders 0x100; config `order_relay`, default 1) carries the host's in-progress list as 'story 0' reads it (sorted main first) and the NameCodes of the order pieces his Sam holds, at 1 Hz and on a change; the guest logs `[orders] host: ...` and shows a "Host's orders" panel with the names looked up in her own game (DescriptionText +0x50, MissionName +0x8; 5 new byte checks in the story tools). Hidden run `20261204-043243-two-games-host-orders` PASS: story point 13, her log listed "Order 5 (main, id 60), Order 6 (sub, id 65)" before she was in the world and the panel came 0.2 s after it, with "carrying 6" (six rare-metal pieces); a sandbox `story_order 1 39` on the host put Order 39 (main, id 320, "Escape the Battlefield") on her panel within a second. Host saves unchanged, 0 game-server writes, Steam stats guard on. Not done: the roadmap test's order accepted by pad (the run starts it with the sandbox op), destination pins (G59), phase 2 (G42); not run: Sam's pieces changing, a completed / failed order, a peer without kCapOrders.
* **Status (2026-12-04): reverted at the user's request: native UI only; the orders panel is gone, ORD1 stays for logs and follow.** The guest's "Host's orders" overlay panel (overlay::SetOrdersPanel, its drawing, its publishing in order_relay.cpp, the G46 timer rows in it, orderrules::PanelRow) is removed. ORD1 itself stays: the `[orders]` log lines (and the order names in her log), the follow-wait flag (G42), the world progress (G44) and the order list (G45 mission hold, G46 timers). Where she sees the orders: her own game's order list, which holds the host's accepted orders after each follow. The deliverable / exit criterion "guest panel" now reads "guest log". Proof after the revert: see docs/hidden-testing.md "Round 39 G40 revert".
* **Status (round 40): her native order list follows his, and her game posts the order notices.** ORD1 now carries each order's hidden bit (the game's getter 0x1433423D0, DSMissionInfo +0x30 bit 19, the cuff's "show / hide in the order list") and up to 4 "left the list completed" ids for 30 s (link::kOrdersMax 304). On the guest (`order_track_mirror`, default 1) a differing bit is set with the game's own setter 0x143344CE0 when the order is in progress in her world too (state 4), at most 3 tries a minute, never a main order the cuff itself cannot hide (resource kind 0) and never one whose "never toggled" bit 4 is set; the setter refreshes the destination list itself (0x1433E1270). Her game posts its own localized 'Order undertaken: "<name>."' for an order the host starts after she is in the world (the orders already running at her join are a baseline; more than 2 new at once is a load and posts nothing) and 'Order completed' for one she saw in progress that the host's ORD1 says left completed; deduped across reconnects. The G46 timer hold is a log line plus at most one info-log line (no banner). Proof: `20261204-093939-two-games-host-orders` and `20261204-094441-two-games-host-orders` PASS (docs/hidden-testing.md "Round 40: orders in her native order list"): the host hid Order 6 (sub, id 65) with the sandbox `order_track 1 65 1`, her copy followed within a second (flags 0x0008014C) and its diamond destination marker left both screens, then came back on the show; her info log reads 'Order undertaken: "Escape the Battlefield."' for Order 39 (`02a-guest-undertaken.png` of the second run). Host saves unchanged, 0 game-server writes. The log's marker count (the user-marker pool) stays 0: mission markers are not in it; the screenshots are the marker proof. Not run: 'Order completed' (unit tests only), the bit across a save and reload, a reconnect.

#### G41: The guest can accept and complete orders alone in her sandbox (lock off by default, main orders only, unproven)

*Story & missions; major; effort S; confidence high.*

* **Now:** story_guest_lock defaults to off and no scenario has proven it. Story-follow scenarios set it to 0. Even when on, it refuses only main orders (kind 1 or less, category 0). Sub orders feed done_crc, and standard orders, fabrication, lockers and bots stay sandbox-only with no warning at terminals.
* **Approach:** Scenario first, including what the terminal UI does when success returns 0. Then on by default with bits (1 main, 2 sub), written by the launcher. Banner on the guest's TerminalOperation. Refuse a main order accept by the guest.
* **Test:** Story point 11 and point 13: the guest delivers her main and sub copy, gets the refusal banner and lines, her done_crc is unchanged, the terminal screenshot shows no hang, 0 writes.
* **Evidence:** config.hpp:156-163; story_lock.cpp:23-24, 52-67, 79, 108; story_state.cpp:295-315; tools/testenv/scenarios/two-games-story-follow.txt:23; docs/coop-session.md:446-459
* *Merged from:* CARGO-03, STORY-04, WORLD-ENVIRONMENT-M4, CARGO-ORDERS-M01, UI-08
* **Status (round 39):** Built and proven with the lab stand-in (docs/coop-session.md "The guest lock"). `story_guest_lock` is on by default (3: bits 1 main, 2 sub; storyrules::ParseLockBits / LockKindOf / LockRefusesSuccess / LockRefusesStart, st_story_rules_tests), written by the launcher into every host_save guest's file (debug option "Orders complete only in the host's game", settings `guest_orders_lock`, default on; st_launcher_core_tests). The guest's game refuses the success 0x1433B82D0 of her main and sub orders and the start 0x1433B80A0 of her main orders (the main accept: the existing hook is the safe one, no caller of either tests the return), logs the refusal and what the relay would carry (the order, the pieces her Sam carries for it, her done crc; the relay itself is M9 G67), checks 5 s later that her done crc is unchanged, and shows "Deliveries count on <host>'s game; relay comes later" for 8 s (also on reaching a terminal). Hidden run `20261204-045759-two-games-guest-lock` PASS: story point 13, her lab completes of main Order 5 and sub Order 6 both refused, the relay line with Order 5's six rare-metal pieces, the banner in both screenshots, done crc 0xD841EB8A unchanged and both orders still in progress, her pad walk after each (no hang); host saves unchanged, 0 game-server writes, Steam stats guard on. Not proven: a real terminal walk (the terminal UI is static RE only: the delivery evaluation runs apart from the success, so nothing waits on it; whether her delivered cargo is consumed is not known), story point 11, a main accept by pad, the relay (M9 G67).

#### G42: Story follow depends on the host's next save; a mission start never arms it and nothing prompts a save

*Story & missions; major; effort L; confidence high.*

* **Now:** Only completed ids, the episode and section changes arm the follow. No save is forced. The host banner appears after 180 s. Near MULE camps the game refuses forced auto saves. A late joiner gets the newest saved state only.
* **Approach:** Arm the trigger on a main order start (state 1 to 2) and on order fail, coalesced with the 20 s minimum gap. Host 'Sync guest now' (F9 plus hotkey) that asks for the game's own save at a safe point, or an optional host quick save after done_crc changes (your decision: it breaks 'no save is ever forced'). Guest banner 'waiting for <host> to save'.
* **Test:** The host accepts an order (story_order 1, sandbox) and autosaves: the guest has the order within 30 s of that save. With the quick-save option on, the follow happens within 30 s with no manual save.
* **Evidence:** story_rules.hpp:108-112; coop_rules.hpp:197-204; config.hpp:155-170; docs/coop-session.md:404-417; docs/enemy-sync.md 13.8
* *Merged from:* STORY-03, SESS-15
* **Status (round 39):** Built and proven for an order START (docs/coop-session.md "Order changes and the host's follow save"). The host's story key now folds his orders in progress (`ProgressKey` over the in-progress ids), so a main or sub order start and a fail or cancel arm story follow like a completion (coalesced, the same 20 s gap). Your decision (a): with `story_follow_quicksave=1` (new key, default 1; the launcher's Debug option "Save after an order changes so your partner follows", written for every host_save host) an order edge starts the follow save: at the host's next safe point (no cutscene, menu, terminal, private room, radio call, boss fight, load, ride or drive, no save of the game's own running; settled 3 s, safe for 2 s) the mod asks the game for its OWN autosave (DSCreateSaveGame type 4, what the mission scripts post, already byte-checked in save_guard), only after the game's own refusal reasons (its query 0x1433FEA20: enemy territory and combat, no-save areas, the autosave cooldown) allow one; refused: again in 10 s; given up after 5 min. The mod never writes a save file. The host's ORD1 carries a new flag (8, "his story follow waits") and the guest's banner reads "Waiting for <host> to save: you follow their story then"; her verify line lists her orders in progress. RE: the game has no in-world player quick save (the type-2 posters are the post-load save and the title menu's), so the game's autosave request is the one to use. Hidden run **`20261204-053009-two-games-follow-save` PASS** (56 steps, 74 s; story-pack point 13, launcher Local test inis): the sandbox `story_order 1 39` started Order 39 (main, id 320); the host's game made its own quicksave0 (type 2) at the start, then the follow save posted one request 3.0 s after the order change, the game wrote autosave0 0.1 s later, it was offered at once; the guest showed the waiting banner (screenshot `02-guest-waiting-banner`), loaded it and verified with "Order 5, Order 39, Order 6" in progress about 18 s after the order start (supervisor clock), then was teleported to the host. Exactly 1 request, 0 refused; host real saves unchanged (the game's saves went to the run's redirected copy: no supervisor allowance needed), 0 game-server writes, Steam stats guard on (both). Earlier runs `20261204-052531` and `20261204-052752` FAIL only on scenario regexes / a status line that misreported a finished request (fixed). Not proven: a fail / cancel and a completion edge in a run (unit-tested only), the refusal path (enemy territory, combat, MULE camps: the game's own reasons, logged and retried), a boss fight or a ride blocking it, a late joiner. Note: `two-games-host-orders` (G40) now also triggers a follow save and a guest reload after its order start (re-run after the native-UI revert: 20261204-080256 PASS, the guest verified Order 39 and was teleported).

#### G45: Mission steps run separately in each world; a guest ahead of the host fires arrival scripts alone; a loaded mission runs twice

*Story & missions; major; effort XL; confidence medium.*

* **Now:** No mission-fact census or wire exists. An order in the host's save runs in both worlds after a load (seen in WW1 and WW2, and the story-pack seeds), with independent objectives, NPCs and set pieces. The lock touches only order start and success, so her arrival nodes and cutscenes fire alone.
* **Approach:** Log first: hook the mission node advance (from the StartMission and CompleteMission wrappers 0x1433C9C30 / 0x1433C9C80) on the guest and count divergences. Then hold her at triggers with a banner while the host leads, or refuse the advance. Long term: a per-mission fact whitelist delta from the host.
* **Test:** ep1-order02 seed: the guest teleported to the destination ahead of the host. Log node and cutscene starts and the story crc, then repeat with the hold.
* **Evidence:** docs/coop-session.md:514-516, 574-581; story_lock.cpp; map-catalogue.md section 1
* *Merged from:* STORY-02, CARGO-ORDERS-M02, STORY-06
* **Status (round 39):** Partial: built, the refusal never seen (docs/coop-session.md "Mission steps and the guest's hold"). `mission_watch` (default 1) hooks the mission graph's handler run 0x1433A5B50 (one mission graph reacting to one message; the graph programs are native code, so it is the only generic step point; 5 byte checks with RIP targets) on both games of a host_save session, resolves each run to its mission through the DSMissionGraphService map, and logs `[mission] node: <order> msg 0x.. run #n` with the story crc, plus `[mission] cutscene start` lines. The host relays his steps (SCN1 NODE, HELLO bit kCapNode 0x200); the guest counts hers that run ahead of him, and with `mission_hold` (default 1 when built; default 0 since the round 39 review, see below) refuses a step of an order he leads (his ORD1) that his game has not run (never a call that wants a return value, never in her first 30 s; both callers ignore the result, so a refusal drops that one message), with the banner "<host> leads this order"; the relay of what she would have done is M9 G67. Unit tests: st_mission_rules_tests, st_scene_rules_tests (NODE). Hidden runs `20261204-070104`, `20261204-070715` and `20261204-071319-two-games-mission-hold` (story-pack point 13; each FAIL only on the optional node / REFUSED / banner steps; host saves unchanged, 0 game-server writes, Steam stats guard on): the hook, the service, the NODE feed and the hold's settle are proven, but **0 handler runs on either game** in all three: the title and world loads, her teleport ahead of the host to Order 5's destination and a walk there, a cargo give / drop / pick-up, and the host's start of Order 39 (she followed it). So these steps do not go through the message path: Order 5's arrival has no graph trigger (a delivery order; its terminal delivery is already refused by G41), and an order start runs its graph directly. Review fixes: `mission_hold` is now off by default (a step both games take within one NODE delay was refused in hers and never retried; needs a grace window or replay first), and a full table on either side marks his feed incomplete (no refusal). Not done: the real node-advance point for arrivals and story triggers (leads: the graph program run FUN_141ba2340's callers, the progress exports 0x1433CA500 / 0x1433CA550, a main order with an arrival cutscene); a refusal and the banner in a run; offline log comparison (no nodes to compare yet).

#### G46: Order timers and outcomes are separate per world and invisible to the partner

*Story & missions; major; effort M; confidence medium.*

* **Now:** Timed missions (00020, 00050, 00070, 00270 nuke, 00360, 00510 hourglass, 00530, 00590, 00650 [fact names from data]) count down in each world. A host fail moves no done_crc, so her copy keeps running and can fail or succeed differently.
* **Approach:** Census the host's active DSMissionEventTimer and DSCountTimer (remaining seconds, mission id) and show it in ORD1. Arm a follow on host order fail. Suppress guest timer expiry while a host mission is mirrored.
* **Test:** Timed-order seed (G26): the guest overlay matches within 1 s. Host lab fail, then the guest follows.
* **Evidence:** story_rules.hpp:108-111; ds_archive 00510 graphs; RTTI DSCountTimer
* *Merged from:* STORY-08, CARGO-10
* **Status (round 39): built; proven in hidden runs with Order 5's timer started by a test op; no real timed order reached.** `native/mod/order_timers.{hpp,cpp}`, `orderrules::TimerHold` / `TimerSync` (st_order_rules_tests 270 checks). The host's mission event timers and count timers go into ORD1 (kFlagTimers, up to 4) and her log (no panel: native UI only). Her game's own copy of each of his mission timers is set to his with the timer's own SetCurTime when it is more than 0.5 s off (`timer_sync`, default 1; same state and limit, an order he leads, not within 2 s of his end, at most once per 5 s). Her timer's end (the CountEnd post of the per-timer update 0x143356720, hooked) is held while he runs the order and his copy has time left (`timer_hold`, default 1), with one info-log line. A host order fail arms the follow since G42. 14 + 3 byte checks, SetCurTime slot checked at each call. Proof `20261204-104533-two-games-host-orders` PASS: her native timer, read from her game, matched his within 0.01 s after the sync (wall-clock ends 33 ms apart); a 34 s offset was set back; her end was held 44 s until his ended. Probe `20261204-103147-order-timers-probe`: no listed timed order has a running timer at the reachable story points (Order 2 none; Order 4's and Order 5's wait in stand-by), so the proof's timer was started with the hidden-run op. Not proven: a real timed order with a HUD countdown (G26 timed seed), her graph after a held end, a host fail in a run, the count timers' values (logged only), two PCs.

#### G48: Only 51 of 611 cutscene networks are followable; radio calls, telops, BB flashbacks and in-field dialogue never reach the guest

*Story & missions; major; effort L; confidence high.*

* **Now:** Correction: for an uncatalogued cutscene the guest is HELD behind a banner, not left playing. She sees nothing. Mission radio and telops run only on the host. Boss cutscenes are deliberately never followed. BB flashbacks (bit 51) are not shared. The WW2 and Vietnam cutscenes are missing from demo-scenes.txt.
* **Approach:** SUB1 subtitle relay through partner_voice's subtitle hook (text resource id plus speaker), shown as a 'Host's story' box during holds. Extend the catalogue to every main-order network (a generator from cutscenes.txt, verified per entry). Catalogue the radio calls later.
* **Test:** Uncatalogued host cutscene: guest overlay shows the lines and '[sub] rx n'. One newly catalogued scene followed within 2 s.
* **Evidence:** tools/testenv/demo-scenes.txt (51 rows); cutscenes.txt (611 rows); partner_voice.cpp:44-48; docs/coop-session.md:535-541, 567-573; map-catalogue.md R2/R3
* *Merged from:* STORY-15, UI-22, STORY-18
* **Status (round 39):** Subtitle relay built and proven; the catalogue extension not done (docs/coop-session.md "The host's subtitles on the guest"). Native UI only, so no 'Host's story' box: the host's subtitle request 0x14361A6C0 (partner_voice's hook, now with an observer) and removal 0x143618BA0 (hooked) go out as SUB1 (channel 6; SCN1 HELLO bit kCapSub 0x400; config `sub_relay`, default 1) with the text GUID, his localized bytes, the mode, the speaker GUID and name, the line key and his context (cutscene kind, radio call); the guest decides each line (sub_rules.hpp `Decide`: never while her own game plays a cutscene, has the same text up or loads; else when the host is in a cutscene, a movie or a radio call, or she is held) and shows it through HER game's own subtitle request with a LocalizedTextResource of the mod's (mode 1: always shown), removed by his removal, after 15 s, or when the link drops. 9 byte checks; a mismatch turns the relay off with one log line and no kCapSub. Unit tests: st_sub_rules_tests (103 checks: the strict codec, the decision, the books). Hidden runs: `20261204-110259-sub-relay-probe` PASS (solo: cs02_s00850's 4 lines go through 0x14361A6C0) and **`20261204-113438-two-games-sub-relay` PASS** (story point 13; the guest's cut_follow=0, so the host's cutscene is one she does not follow and she is held): her test line, then all 4 of his lines shown in her native subtitles and removed by his removals, `[sub] rx 1..4 ... -> shown in her game's own subtitles`, screenshot `01-guest-line-1` ("Something wrong, Sam?" at the bottom of her screen); host saves unchanged, 0 game-server writes, Steam stats guard on. Not done: the demo-scenes.txt generator from cutscenes.txt and the WW2 (mission 00500) / Vietnam (mission 00630) rows (their archive paths and sequence networks are located, the per-entry network GUID / play fact / scene binding is not verified, so no row is added); a radio call in a run (the radio context is unit-tested only); telops and BB flashbacks (not seen going through the request); a host in another language (she shows his bytes). Review fix: the relay no longer turns itself off with voice_sync=0 (it asks partner_voice for the subtitle hook before its byte checks; before, the checks read a flag only set when voice_sync=1 installed the hook). Not yet seen in a voice_sync=0 run.

#### G43: After 120 s the story-follow cap loads into boss fights, the result screen, terminals, rides, radio calls, the private room or a fight

*Story & missions; minor; effort S; confidence high.*

* **Now:** StoryFollowBlock lacks bits 4, 21, 23, 24, 25, 27, 30 and any combat alert. StoryCapBlock ignores TerminalOperation, PauseMenu, PrivateRoom, HandcuffDevice, BossBattle, Result and riding. After story_follow_wait_s the full reload cuts in, and her vitals are reset to the host's mid-fight.
* **Approach:** Add the missing bits plus an 'alerted or in camp combat' reason. Put BossBattle, AfterBeatBoss, Result, the terminal and riding in the never-cut set, or show a 10 s countdown banner before a cap load.
* **Test:** Unit test per bit. story-follow-gate with story_follow_wait_s=10 while riding or in a terminal: no load until she leaves.
* **Evidence:** coop_rules.hpp:348-396; game_actions.hpp:208, 216-221; config.hpp:157-162
* *Merged from:* STORY-MISSIONS-M4, UI-19, PS-12, PS-17 (cap part)
* **Status (round 39):** Built and proven for a menu (docs/coop-session.md "Story follow"). `rules::StoryFollowBlock` (the 3 s clean gate) now also names bits 30 DirectIntoPrivateRoom, 23 HeartmanRoom, 24 Renovation, 25 Onsen, 27 CallingRadio, 4 BaggageSelect, 21 RelocateBaggage and 34 HiggsFight, then `driving` (her own vehicle) and the new `combat` / `BT catcher` reason: the game's own in-danger flags (manager [0x147BF83C0] +0x60F combat, +0x60E a BT catcher; the flags the game itself checks before a save or fast travel), read through its query 0x14339DF50 (byte check of the query and its RIP target; on a mismatch a `[coop] byte check FAILED` line and the reason is off). The cap set is split: `rules::StoryCapHardBlock` (the old set: cutscenes, KnotSpace, GameOver, Faint, loads; the round 35 S0 down load keeps using it) and `rules::StoryCapBlock` = the hard set plus BossBattle, AfterBeatBoss, HiggsFight, Result, TerminalOperation(Simple), PauseMenu, PrivateRoom, DirectIntoPrivateRoom, StayPrivateRoom, HandcuffDevice, riding and driving (never cut). Past the cap every load waits a 10 s countdown with a banner ("Syncing story with <host> in N s: their save loads then"); a never-cut state stops it and it restarts from 10 s afterwards. Combat holds the clean gate only (a fight can last), the countdown warns her. Unit tests: a check per added bit in both sets, riding / driving / combat / BT catcher and their order, the countdown sequence and banner (st_save_xfer_tests 686 checks, st_rescue_rules_tests 222). Hidden run **`20261204-054907-two-games-story-cap` PASS** (72 steps, 138 s; story_follow_wait_s=10): the save reached her with the cuff map open (HandcuffDevice); past the cap the gate logged that it never cuts into it and nothing loaded for 23 s; she closed the map, the countdown banner showed ("... in 6 s" in the screenshot) and the load came 10.0 s later ("the wait cap and its 10 s countdown"), verified. Host saves unchanged, 0 game-server writes, Steam stats guard on (both). An earlier attempt `20261204-054820` was refused by the supervisor before start (`launcherini` does not take `story_follow_wait_s`; the scenario now uses plain `ini` lines like two-games-story-follow-gate). Not proven in a run: riding, driving, a terminal, the private room, a boss fight or the result screen at the cap (unit tests only), the combat / BT catcher reason in a real fight; not covered: the host's enemies are frozen mirrors on her screen, so a fight against them may not set her own combat flag, and camp alerts relayed from the host do not count.

#### G44: Standard orders, connection stars, prepper joins and chiral network coverage do not arm story follow

*Story & missions; minor; effort M; confidence medium.*

* **Now:** done_crc folds main and sub resources of kind 0-1 (main 60, sub 37). Standard orders are not in that list [inferred]. Connections made through numbered orders do move it. Host progress made only through standard orders reaches the guest at the next main or sub completion, or at a section or load. Her PCC may refuse at sites the host just connected.
* **Approach:** A 'world progress' CRC (delivery-point levels, prepper facts, Q-pid areas) that arms a low-priority follow with a larger minimum gap.
* **Test:** complete-100: the host completes a standard order, done_crc is checked, the progress CRC arms the follow, levels match after the follow.
* **Evidence:** story_state.cpp:41-44, 292-341; docs/dev-tools.md:116-131; probe R3
* *Merged from:* CARGO-05, WORLD-03 (step 1), STORY-13, WORLD-04
* **Status (round 39):** Built and proven for a connection-level change (docs/coop-session.md "World progress"). `story::ReadProgress` (story_state.cpp, read only) folds the residents' friendship table (`[0x147BFD948]`+0x18: each household's id, points, level, delivered flag; `GetFirendshipOfHousehold` 0x142F3FF70) and the Q-pid units (`[0x147BFDFF0]`: id, `EDSQpidUnitState` at +0x4E, bandwidth; `CheckQpidStateById` 0x1433CAB50) into an order-free CRC-32C (`storyrules::ProgressCrc`). The prepper joins and the chiral network areas are Q-pid state changes. Byte checks: 8 sites and 5 RIP targets; a mismatch turns it off and the trigger works as before. The host's story key mixes it in (`storyrules::ProgressMix`). `rules::StoryTrigger` keeps the major key (the key without it); an arm by the world progress alone is low priority (`rules::StoryLow`): no follow save, no guest banner, no 180 s host banner, offered at most once per `story_progress_gap_s` (default 120 s, 30..3600, 0 off) after the last story offer. ORD1 gains flag 16 with the host's crc, stars and joined units; after a follow the guest's verify logs whether her world progress matches his. Sandbox test op `story 5 n`: the game's own `SetForceFirendshipOfHouseholdByGGUUID` 0x142F410A0 (byte-checked; DecideJump sandbox tier, never the guest); `story 4` dumps each place. Unit tests: st_story_rules_tests 437 checks (`TestProgress`: order-free CRC, every field counts, summary, line, mix, the raise pick), st_save_xfer_tests 709 (`TestStoryLowRules`: low arm, the 120 s gap, upgrade by a story change, never low for sections / re-arms / gap 0), st_order_rules_tests (`TestProgress`: the flag's round trip, strict size, content change, 200-byte max). Hidden run **`20261204-061841-two-games-world-progress` PASS** (65 steps, 81 s; story-pack point 13): `story 5 0` raised place 1 from level 2 to 3; the progress crc moved 0x653400AF -> 0xE0870F4C with done crc 0xD841EB8A unchanged; the low-priority arm came 0.3 s later; `story_save 4`'s autosave0 was offered as "world progress, low priority"; the guest verified and her world progress matched (crc 0xE0870F4C); all 73 place lines identical on both games afterwards. Host saves unchanged, 0 game-server writes, Steam stats guard on (both). Not proven in a run: a real standard-order delivery on complete-100, a prepper join or a new network area (the Q-pid part is read and in the CRC, but no run changed it), the 120 s gap after an earlier offer and a story change joining a low arm (unit tests only).

#### G47: Followed cutscenes drive the guest's own copy of the mission graph (next orders, granted items, writes)

*Story & missions; minor; effort M; confidence medium.*

* **Now:** cut_follow sets the host's play fact in her sandbox. Her graph may continue past the scene, start sub orders, grant items such as the Q-pid, cuffs or Odradek upgrades, or build writes. All unverified.
* **Approach:** Summary and inventory diff before and after each followed scene. If it moves, extend the lock to all categories for 30 s after a followed scene.
* **Test:** two-games-cutscene-follow-mission with the diff: progress and done_crc unchanged after 30 s, 0 writes.
* **Evidence:** docs/coop-session.md:545-548, 560-566; docs/real-partner-body.md:8565-8581
* *Merged from:* STORY-MISSIONS-M5, CARGO-32
* **Status (round 39):** Built and proven in one two-game hidden run (docs/coop-session.md "After a followed cutscene"). `cut_diff.cpp` (guest of a cut_follow session; `cut_diff=1`, `cut_diff_lock_s=30`, both default, 0..300) snapshots her game right before cut_follow starts the host's cutscene, at its end and 30 s after: her story (`story::ReadNow`: episode, done crc, orders in progress, main started, available, state crc), every piece her Sam holds (`orders::SamHeld`: count, order pieces, an order-free CRC) and her chiral crystals (DSPlayerSystem `[0x147BE7980]`+0x1B7C, byte check of `AddChiralCrystalCount 0x1426E6530` and its RIP global; a mismatch leaves them unread with one line); a load of the host's save in between is not compared. The pure part (`storyrules::SceneSnap`, `DiffScenes`, `FormatSceneDiff`, `SceneLockExtends`, `LockRefusesSuccessIn` / `LockRefusesStartIn`) is in story_rules.hpp (st_story_rules_tests 513 checks, `TestSceneDiff`). The wide lock: for `cut_diff_lock_s` after each followed cutscene's end the guest lock (`storylock::SetWide`) refuses every order's start and success whatever its bits (sub starts, standard orders, missions without an Order No. too), each refusal logged; once more when the 30 s diff shows anything moved; it needs story_guest_lock's detours. Hidden run **`20261204-115808-two-games-cutscene-follow-mission` PASS** (94 steps, 226 s; story-pack point 13, launcherini): before, at the end (9.8 s) and 30 s after the followed cs02_s00850 her done crc 0xD841EB8A, Orders 6 and 5 in progress, state crc, 11 held pieces (crc 0x21531030) and crystals all unchanged; her lab completion of sub Order 6 in the window was refused (by the bits too) and counted by the window's end line; 0 OTGC write requests while the scene ran, 0 game-server writes, host saves unchanged, Steam stats guard on (both). Not proven in a run: a refusal by the wide lock alone (story_guest_lock below 3 is not a launcherini switch; unit tests only), a moved diff and the extension, a real mission's own cutscene (the play fact is set by `story_cut`, as the mission would), crystals above 0, the diff after a section intro or a cutscene the guest's game ends on its own.

#### G49: Build orders: world_anim=645 fires the mission event in both worlds; material drops into construction areas are not shared

*Story & missions; minor; effort S; confidence medium.*

* **Now:** Partly synced: a guest build becomes a GBUILD, and the host's 645 creation completes the host's 'build X' order (wanted). A host build mirrored on the guest with 645 may complete her copy of the order, or write online. Guest material drop-offs into a construction area stay local. world_anim=bits is not built.
* **Approach:** Keep 645 on the host and use 'loaded' (+0x644, no event or stats) for mirrors on the guest. Material drop as a host-side donation event later (G67).
* **Test:** Build-tutorial seed: the host builds, and the guest log shows no mission event and no writes.
* **Status (round 39):** Built and proven for the host's builds and her GBUILDs (docs/world-sync.md "Build orders (G49)"). The host keeps world_anim 645 (his builds and her GBUILDs post the game's 'structure created' 0x62136E62 in his world: his orders complete); the guest creates every mirror 'loaded' (+0x644; new key `world_mirror_loaded`, default 1, wrules::CreateModeFor, st_world_wire_tests) and a byte-checked detour on the game's message post 0x1433BACF0 drops her mirrors' 'level-up started' / 'level reached' (a loaded mirror of a structure still building runs its build timer too, found in run 20261204-121905). Hidden run **`20261204-122833-two-games-world-build-orders` PASS**: 'structure created' 2 in the host's world, 0 in hers, her 4 level messages dropped, both mirrors `mode loaded`, the postbox level 1 in both worlds; 0 game-server writes, host saves unchanged, Steam stats guard on. Not done: a real build order on a build-tutorial seed (which message the order waits for is in the game's data; all three are kept out of her world), `world_mirror_loaded=0` and the W1-W4 scenarios not re-run with the new default, her build-up / printer visuals are lost (the trade-off), material drop-offs (G67). Review fix: the new message-post detour (0x1433BACF0) made boss_share's gauge byte check fail (13/14) in every world-sync session, so the shared Cliff's gauge stopped posting; boss_share now checks that prologue before world_share hooks it (`bossshare::PreHookChecks`), and the scenario fails on any `byte check FAILED` line.
* **Evidence:** docs/world-sync.md:28, 49, 573-574, 602-603
* *Merged from:* CARGO-ORDERS-M03, STORY-11, WORLD-ENVIRONMENT-M3 (645 part)

## M6: Mission-specific cargo: no duplicates, drawn correctly, host-owned

Size **L**. Needs: M3, M5.

**Goal.** Story cargo (the Episode 1 Order 2 body bag, bombs and the nuke, living cargo and carried NPCs, delicate and special cases) exists once, carried by the host, drawn on his partner body for the guest, with no second timer or necrosis in her world.

**Why now.** You flagged this. Every load currently gives the guest a working duplicate of the host's mission cargo, which can resolve, explode or deliver on its own. That breaks story missions from Episode 1 on.

**Deliverables**

* After a guest load, a carrier walk with a pure rule header (cargo_rules style, unit-tested) that strips or locks order cargo (attribute 0 plus a mission link, not equipment), together with the lock from M5, and a banner
* Body bag, BombBarrel and living cargo drawn on the partner with the exact baggage-model path. Case 13 (Delicate) mapped
* The host's bomb timer and disposal relayed in ORD1
* Cargo life and coating bytes in STC1
* An Episode 1 Order 3 incinerator place entry in places.txt (round 37 G26: added, `incinerator-ckc` (area 100, 525.71 329.02 237.49) from dev_places at point 11)

**Exit criteria**

* Post-pickup Episode 1 Order 2 seed, two games: the guest carrier census shows no body bag, the host's guest-side screenshot shows the bag on the host, the host incinerates, the guest follows and both read Order 2 done, no 'crater record added', 0 writes
* Bomb seed: the guest has no bomb after the load, sees the barrel and timer, the host disposes of it in tar, and the guest gets the 'disposed' notice
* Control run with stripping off shows the duplicate (proves the rule is what acts)

**Risks**

* Stripping cargo from her copy of an in-progress order may fail or abort that order in her world
* The body bag and Mama may be entities, not DSBaggage2
* Order numbers of bomb and living-cargo orders are unverified in repo tables

### Gaps in M6

#### G50: The guest spawns with a duplicate of everything the host carries, mission cargo included, at every load

*Mission cargo; major; effort M; confidence high.*

* **Now:** Probe R2: identical carriers after a follow (9 pieces, the same NameCodes). Her copies of order cargo are real in her world. She can deliver them (lock off), drop them, lose them, or have them time out. Nothing strips or marks them, and nothing tells her the cargo menu is a copy.
* **Approach:** After every guest load, walk her carrier (partner_gear ReadItems: +0x3A attribute, +0x3B case, +0x3E volume) with a pure unit-tested rule: attribute 0 plus a mission link means order cargo. Strip it with DeleteBaggage, or lock it. Only together with G41, and test what her in-progress order does without cargo. Banner: 'The host carries the order cargo'.
* **Test:** Post-pickup ep1-order02 seed: her census shows the order pieces stripped and equipment kept, cargo-menu screenshot. Control run shows the duplicate.
* **Evidence:** docs/coop-session.md:55-60; bt_tar_rules.hpp:163-199; shot_sync.cpp:72-75; probe R1/R2 attribute data
* **Status (round 40):** built and proven by two hidden runs on story-pack point 11 (cargo_strip.cpp, cargorules::Classify / Decide, `strip_order_cargo` default 1 from the launcher). After each load her Sam's order cargo (attribute 0 + an order link, not a gear case) is deleted through the game's own DeleteBaggage (0x142CD1460, 15 byte checks, under __try). Run 20261204-131359: Order 2's morphine (0x2A49BC9E, order 20) gone 1/1, the boots kept 1/1, her Order 2 still in progress (state 4 at +3 s and +15 s, 'story 0'), cargo menu empty on her back, one info-log line "<host> carries the order cargo". Control 20261204-131920 (strip_order_cargo=0) shows the duplicate. If a strip ever takes her order out of progress, that order's cargo is locked for the session (logged BROKE). Open: the body bag and bombs (no seed; two-games-order-cargo-bodybag written for later), a story-follow / repatriation load in a hidden run, a real two-PC session.
* *Merged from:* CARGO-02, PS-06, STORY-MISSIONS-M1, UI-07

#### G51: The Episode 1 Order 2 corpse (body bag to the incinerator) is duplicated, never drawn on the partner, and can resolve or fail alone

*Mission cargo; major; effort M; confidence medium.*

* **Now:** Episode 1 Order 2 (story library ep1-order02, manualsave11; mission 00020 per demo-scenes cs01 rows) [verified]. Carrying the body to the incinerator is [from general game knowledge]. Both players carry a body bag after a post-pickup load. partner_gear lists 'bodies: not drawn', so neither sees the other's bag. If she incinerates hers first, her world completes Order 2 alone. Whether her copy necrotizes is unknown. Probe: slot 11 is pre-pickup (1 piece of 1.5 kg), so the bag's case and model are still unknown. places.txt has only incinerator-lkc (area 200), while this order's incinerator is in the East (area 100) [general]. Round 37 (G26): the body bag is Order 3 "[TOP SECRET] Cremation: President's Body" (id 30), not Order 2; Order 2 (id 20, mission 00020) is "Morphine Delivery: Isolation Ward" (the save titles of points 11 and 12, the HUD at point 11, run 20261203-233152-probe-body-bag), and its incinerator is the Incinerator West of Capital Knot City (area 100, places.txt `incinerator-ckc`).
* **Approach:** Strip her copy after the load (G50) with the lock on (G41). Draw the host's bag with the exact baggage model (bag_model.cpp; add BodyBag to SendModel). Incineration on the host plus story follow is the whole sync. Catalogue the incineration scene if one exists. Add a place entry.
* **Test:** Post-pickup seed (G26): her bag is stripped, the guest's screenshot shows the bag on the host, the host incinerates by pad, both read Order 2 done, no crater line, 0 writes.
* **Evidence:** native/mod/partner_gear.cpp:968-972; cargo_rules.hpp:46-50; docs/enemy-sync.md:3997-3999; tools/testenv/places.txt:26; tools/testenv/demo-scenes.txt cs01 rows; probe R1 point 11
* *Merged from:* CARGO-06, STORY-07 (body bag)
* **Status (round 40):** Partial: built and unit-tested; the bag on a partner not seen. The body bag is a DSBaggage2 piece (case 6; the catalogue: 10 list items, 45-55 kg). Drawn: model 31 'DeadBodyBag' = the baggage config's `DeadBodyBagModelResources[0]` (`+0x258`; the chooser's case 6 branch `0x142C5AE80` byte-checked), sent as `kExact | 31` (older receivers draw nothing), read OK on both games in runs 20261204-145322-two-games-cargo-story / 20261204-145740-two-games-cargo-story. G50's strip: a body bag with order 30 is order cargo; one with no order link is `Verdict::hazard`, host-owned too (her census names the kind). ORD1 `kFlagCargo` (cap `kCapCargo`) relays his body bag carried / put down / gone and her info log says '<host> disposed of the body bag' when it goes (unit-tested; the bag path not run). Blocked on: a give does not put a body bag on Sam (run 20261204-145322-two-games-cargo-story: 1262 m away, no holder, a 0.3 s Loading flash); `dev_cargo 3 1` (any-distance pick-up) is built, not run; `two-games-cargo-body-bag` is written for the `ep1-order03-pickup` seed (G26), not run. Incineration, necrosis and the incinerator place entry are open. Review follow-up (run 20261204-151900-two-games-cargo-story): the given body bag (55 kg) is put on Sam by `dev_cargo 3 1` (any distance), relayed carried, the guest makes model 31 'DeadBodyBag' for it, and after `dev_cargo 9` her game's info log posts "<host> disposed of the body bag". Seed scenarios now dispose with `dev_cargo 9 1` (the story piece Sam holds, a seed's too).

#### G52: Bombs and hazardous cargo (the nuke in mission 00270, BombBarrel and Danger cargo) are duplicated with their own timers

*Mission cargo; major; effort M; confidence medium.*

* **Now:** After a load she carries her own copy, whose timer runs in her world: it can explode on her back after the host disposes of his, or she disposes of hers alone. Model 22 'blx0 (bomb)' exists, but ModelFromCase never returns it, so the bomb is not drawn. The Order Nos. of bomb orders are unverified in the repo (mission 00270 facts start_nuclear_timer and is_bomb_in_tar_swamp from data). If the bomb is created on acceptance after the save, she simply lacks it.
* **Approach:** Host-only: strip after load, draw the barrel, relay the timer and disposal in ORD1. Optionally replay the explosion effect without damage.
* **Test:** Bomb-order seed (G26): she has no bomb after the load, sees the barrel and timer, the host dumps it in tar, and her log shows 'disposed'.
* **Evidence:** partner_gear.cpp:179; cargo_rules.hpp:30-43; archive scn_00270_nuclearweapon_script
* *Merged from:* CARGO-09, STORY-07 (nuke)
* **Status (round 40):** Partial: drawn and relayed carried (run 20261204-145740-two-games-cargo-story); the strip and disposal unproven. Bombs are DSBaggage2 pieces with the contents byte 3 (2 list items: case 1 volume 3, 80 kg); a volume-3 bomb is drawn as 22 BombBarrel (G54's chooser mirror): the host's bomb given by `dev_cargo 8 2` was made on the guest as `model 22 ('BombBarrel')`, shown on his partner body (still C1), and ORD1 relayed it `carried`. G50's strip treats a bomb with no order link as `Verdict::hazard` (host-owned). Disposal: ORD1 `kFlagCargo` marks a piece gone when its slot empties; her info log gets '<host> disposed of the bomb' (`nativeui::Post`); the run's dispose step was refused by a dev_cargo slot-reuse bug (fixed, not re-run), so the line is unit-tested only. The timer rides G46's `kFlagTimers` if 00270 uses a mission event timer (unverified). `two-games-cargo-bomb` is written for the `ep3-bomb` seed, not run. The explosion replay is open. Review follow-up (run 20261204-151900): the bomb's disposal now proven: her game's info log shows "<host> disposed of the bomb" (screenshot C2). Open policy point: a body bag or bomb with NO order link is treated as host-owned (stripped on her copy), which goes beyond 'only order cargo is the host's'.

#### G53: Living cargo and carried NPCs (LivingThing contents, Mama in 00430, the artist in 00240) are not drawn and are duplicated

*Mission cargo; minor; effort M; confidence low.*

* **Now:** The partner shows an empty back. Her world either has her own copy or no NPC at all, and the dialogue and tiredness triggers fire only for the carrier. Which orders use LivingThing is unverified. 00430 maps to Order 46, Episode 5 [map-catalogue]; the Mama carry facts and the 00240 mapping are unverified.
* **Approach:** Find whether these are baggage or attached entities. Draw them with the exact model or a puppet body on the partner's back. Strip her copy.
* **Test:** Episode 5 seed: the guest's screenshot shows the NPC on the host.
* **Evidence:** cargo_rules.hpp:30-43; map-catalogue.md:55; RTTI DSDBBMamaComponent
* *Merged from:* CARGO-12, STORY-10
* **Status (round 40):** Partial: generic living cargo drawn and relayed; Mama / the artist unverified. LivingThing cargo is DSBaggage2 baggage (case 16; 7 list items, volume 2, contents 6, 27-30 kg), not an attached entity, drawn as 3 NormalLarge: run 20261204-145740-two-games-cargo-story gave the host one (`dev_cargo 8 3`), the guest drew it on his back (stills A1 / A2, `gear 36 2` 6 of 6 own model) and ORD1 relayed it carried, then gone after `dev_cargo 9` (log-only for living cargo, no notice). With an order link G50 strips her copy; without one it stays hers. Not verified: that Mama (00430) and the artist (00240) are case 16 pieces (no Episode 3 / 5 seed); a puppet NPC body is not built.

#### G54: The partner's cargo is drawn approximately; real terminal cargo never seen; Delicate (case 13) never drawn

*Mission cargo; minor; effort M; confidence high.*

* **Now:** Cutscene props are used. Models 7-9, 11-12, 14, 23-26 and 28 have no prop. Arms and hands slots (2, 3, 6, 7) are not sent. DeliveryCase accepts case 13, but ModelFromCase returns kNone for it, so delicate cargo is invisible.
* **Approach:** Move every piece to bag_model's exact-model path, map case 13, send arms and hands after a drawn run.
* **Test:** With dev_cargo (G27): real cases on the back, arms and hands, screenshots from both sides.
* **Evidence:** cargo_rules.hpp:30-71; partner_gear.cpp:160-185; docs/real-partner-body.md:3538-3541
* *Merged from:* CARGO-15, STORY-07 (drawing part)
* **Status (round 40):** Partial: built, unit-tested and proven on the back and hips; the arms and hands are built but not seen with cargo (docs/real-partner-body.md 39.10). The game's own model chooser (FUN_142C5AD70) is mirrored as `cargorules::GameModel` (NameCode, case, contents byte +0x3C, volume, the piece's personal bit DSBaggage2 +0x204 bit 5; byte-checked). Case 13 (Delicate) is drawn as Normal by size, as the game does, in both the old and new paths. A new STC1 flag `kGearCargoExactCap` (bit 6; config `cargo_exact`, default 1; older builds clear it) makes the sender send every carried piece as `kExact | model` on any carrier slot 1..7 (the arms and hands too; a ladder in a hand stays the held clone's); without it the old values are sent. The receiver draws each with bag_model's exact path and falls back to the cutscene prop of the same model when a model is refused. Proof run `20261204-135740-two-games-cargo-exact` (complete-100, PASS, saves unchanged, 0 game-server writes): dev_cargo gave the host a Normal M case and a ToxicGas case; the guest made `model 2 ('NormalMiddle')` and `model 30 ('PoisonGas')`, and her `gear 36 2` listed all 7 (then 19) of his pieces `(own model) ... shown`, 0 on the fallback; her stills match his own. Not proven: no Delicate (case 13) list item outside Personal exists in the catalogue (unit-tested only); the arms in complete-100 hold equipment (case 4, not sent) and dev_cargo pieces only ever land on the back, so no run has drawn cargo on the arms or hands; the SmallDelicate example lands in the world, not on Sam; the per-NameCode override table (manager +0x46DFB0) and the body bag model (G51) are not mirrored.

#### G55: Cargo condition, contents rules and wear are judged separately per world and never shown on the partner

*Mission cargo; minor; effort S; confidence high.*

* **Now:** Life (+0x34) of carried pieces is already read for gates (bt_tar CargoSnap) but not sent. Contents types (Delicate, keep horizontal, Cool, timefall-sensitive) are not read. A mirrored rain spot is real timefall in the receiver's world. Whether a shot replay hits cargo is untested.
* **Approach:** Two bytes (life and coating) per STC1 cargo item, versioned. A damaged texture variant on the prop. Make bt_rain cargo wear optional. Shot replays ignore cargo.
* **Test:** Wire unit test. A dropped dev case: the guest sees its life fall.
* **Evidence:** bt_tar_rules.hpp:163-199; cargo_rules.hpp:13-16; docs/enemy-sync.md:515, 521-529, 4641-4642
* *Merged from:* CARGO-11, CARGO-27, PS-19
* **Status (round 40):** Partial: three of four parts built, unit-tested and proven where a run can (docs/real-partner-body.md 39.11). STC1 now carries each cargo item's contents life and coating (flag bit 7 `kGearCargoCondCap`, a versioned trailer sent only to a partner that takes it; `session.ini cargo_cond`, default 1; read through the game's own rate getters, byte-checked); proven by `20261204-142624-two-games-cargo-cond` (the host's dev case worn with the new `dev_cargo 7 <percent>`; the guest's log `life 100.0% -> 60.0%`, then `-> 25.0%`; 0 writes). `bt_rain_cargo` (default 1) holds rain spots near our Sam when 0 (unit-tested only). Shot replays drop every hit on cargo (unit-tested). Open: the damaged look on the partner's drawn piece (no damage shader or variant known; an overlay mark is ruled out), contents types (Delicate, keep horizontal, Cool) not read, and a kept hit on our own Sam may still wear his cargo.

## M7: Navigation and regroup: fast travel, map, pings, arrival points

Size **M**. Needs: M2.

**Goal.** The players never lose each other: fast travel and region changes bring the partner along, the partner is on the map and the compass, and either player can ping a spot.

**Why now.** From the mid-game, fast travel and cross-region travel split the pair constantly. The only fix today is F9 Teleport, which a pad player cannot open. This is cheap, high-value glue for a whole playthrough.

**Deliverables**

* Host fast-travel detection (gs bit 12 end plus a jump over 500 m) leading to an automatic guest teleport. A policy for the guest's own fast travel (refuse with a banner, or announce it)
* Arrival points for open regions (the facility nearest the host), Frange 700 and nightmares 1100/1200/1400. A vehicle-pose landing beside the vehicle
* Partner marker on the guest's map (sandbox marker pool). Overlay pip on the host. Off-screen edge arrow and distance
* MKR1 shared route pins, PNG1 pings and a quick-chat wheel
* A 'partner far, not synced' indicator

**Exit criteria**

* Hidden: the host fast-travels inside one region: the guest is within 10 m within 20 s, with mirrors re-established
* Cross-region fast travel and drive-off: the guest is within 20 m within 30 s, with no 10-min hold
* Guest map screenshot shows the host marker following within 2 s. The host's real save contains no extra marker after a save and reload
* A ping at 60 m is drawn within 1 m on the partner's screen and gone after 15 s

**Risks**

* Marker writes on the host's real world must never persist
* Map projection for an overlay pip is not decoded

### Gaps in M7

#### G57: Fast travel is not followed in either direction

*World; major; effort M; confidence high.*

* **Now:** The follow keys on area only, so host fast travel inside a region never fires it. FastTravel (bit 12) counts as 'asleep', so the partner vanishes and vehicle and enemy mirrors are released as 'host far'. Cross-region fast travel is followed only as an area change, which is unproven. The guest's own fast travel is not touched and can strand her.
* **Approach:** Host: detect the end of FastTravel with a jump over 500 m and send SCN1 FAST. Guest: a banner, then an automatic Teleport to partner once the host's pose is fresh and on foot, with a 90 s fallback offer. Your rule for the guest's own fast travel: refuse with a banner, or announce it to the host.
* **Test:** two-games-fasttravel-follow on complete-100: the guest within 5 m within 20 s, mirrors re-established. A guest fast travel is refused or announced.
* **Evidence:** scene_rules.hpp:907-925; player_sync.cpp:239-246; vehicle_sync.cpp:165-167; docs/coop-session.md:67, 395; docs/debug-actions.md:2452
* *Merged from:* PLAYER-STATE-M03, STORY-MISSIONS-M7, WORLD-08, WORLD-10, SESS-17 (fast travel)
* **Status (round 41):** Partial: built and unit-tested, the follow not proven in a run. SCN1 FAST (type 10, 44 B, cap `kCapFast` 0x1000; `session.ini ft_follow`, default 1, not written by the launcher): each game's bit 12 start / end (a move over 500 m) goes to the partner; on the guest the host's end posts one native info-log line ("<host> fast-travelled 1.7 km: you are taken to them") and the regroup teleport places her at his live pose once it is fresh, near his FAST `to` and on foot (`scenerules::FastFollow`, unit-tested), the faint's hold-F / pad X offer after 90 s; her own fast travel is never refused (the user's rule) and posts "<guest> fast-travelled ... away" on the host's info log; while the host travels (at most 60 s) enemy mirrors are not released as host far / hidden / unrealized, a game's own parked vehicle stays reported, and the partner-body removal says 'fast travelling'. Banner: none built (the native info log instead). Proof runs 20261204-155036 and 20261204-160842-two-games-fasttravel-follow FAIL before the follow: the new sandbox op `dev_fasttravel` (DSMissionLogicCommand FastTravel 0x1433C9A10, byte-checked) from the open world leaves the host black in PrivateRoom|FastTravel|Setup|DirectIntoPrivateRoom (90 / 140 s; the flow goes through the destination's private room, the point's +0xC0), so no FAST end; FAST start and her 'host began' line were seen; saves unchanged, 0 game-server writes. Also seen: the host's own game resets enemy ownership on entering the room, outside the guest's hold. Open: a fast travel from a private room's terminal plus a scripted room exit (G65), the cross-region case (G58), the 90 s offer.

#### G58: No landing spot in open regions or next to the host's vehicle; no arrival point for Frange 700 or nightmares 1100/1200/1400

*World; major; effort M; confidence medium.*

* **Now:** The region follow lands her at the host's pose only if it is under 1 s old and on foot. Arrival points exist for 500, 510, 520 and 600 only. A host who drives off at once leaves her waiting under a hold (cap 10 min). Riding only delays the follow. Frange and the nightmares need a fresh on-foot pose, unproven. The firing-range challenge does not run on her side, and scores could be written (covered by G01).
* **Approach:** Arrival points at the facility nearest the host's last pose. A vehicle-pose landing 3 m beside the vehicle (ground snap). Arrival points for 700, 1100, 1200 and 1400 from data. For Frange, decide between 'no follow, banner' and 'follow'.
* **Test:** two-games-region-follow-ft: Central to East fast travel then drive-off: same area within 30 s, under 20 m after the snap, no hold. The host enters Frange: no stuck load.
* **Evidence:** docs/coop-session.md:485-516; story_rules.hpp:245-285; scene_rules.hpp:917-925
* *Merged from:* WORLD-09, STORY-27, STORY-23 (arrival), STORY-26, EQ-29
* **Status (round 41):** Done for the open regions and the vehicle, proven; Frange and the nightmares built and unit-tested only. `scenerules::ChooseFollowPose` now: the host's fresh on-foot pose; his fresh riding pose: 3 m beside his vehicle (`VehicleSideTransform`); his pose in that region but not fresh: the facility nearest his last position (`storyrules::kFacilities`, 44 delivery points / game arrivals of Central, the West, the East and area00 from run 20261204-162244-probe-region-places and `ds/resident/area_change_locators`); the area's arrival point; in a linear area without one (the nightmares: no arrival in the game's data) his last on-foot pose there under 5 min; the way back; the region's default facility. After a vehicle / facility / last-pose landing the arrival snap (`ArrivalSnapDecide`, 60 s) places her beside him past 20 m, else onto the ground when a ray says she is off it. Riding no longer waits under a hold. Frange: `frange_follow=0` (default, the safe one): not followed, a banner only ("<host> is in Frange (the firing range): you stay here"), no hold; 1 lands at the game's `firing_entrance_start`, unproven. New: `storyjump::FollowAreaAtPose`, hidden-run op `scene 11`. Proof `20261204-164442-two-games-region-follow-ft` PASS: the facility (Capital Knot City, 8.6 s after her request, 3.9 m from the host) and the truck (beside his vehicle, 8.3 s, 10.4 m, no hold); saves unchanged, 0 writes. Fast travel was not used (G57's `dev_fasttravel` is blocked); the snap's placements and the Frange / nightmare paths are not proven in a run (seed `two-games-frange-follow`). Review fix: one placement beside the host per landing (`ArrivalSnapIn::placed_host`; before it, a host driving on at speed was chased every second for the 60 s window).

#### G59: The partner is not on the map or compass, there is no off-screen indicator, and route pins are not shared

*UI & social; major; effort M; confidence high.*

* **Now:** Each map shows only its own Sam. Tags are hidden on the map (HandcuffDevice is in the stop mask), fade from 150 m, are gone at 300 m, and are not drawn off-screen. The marker pool read and add are byte-checked (dev_tools) but used only by dev tools in hidden runs.
* **Approach:** Guest: a reserved sandbox user marker following the host from STP1 at 1 Hz. Host: an overlay pip, or a marker removed before every host save. Overlay edge arrow plus distance and a compass strip. MKR1 shared pins stored in the host's world, with guest pins re-applied after each load.
* **Test:** Two games 500 m apart: the guest's map screenshot shows the marker following within 2 s, the host's real save has no extra marker after a reload, an off-screen partner gives an edge arrow '800 m'.
* **Evidence:** dev_tools.cpp:1534-1793; debug_actions.cpp:493; game_actions.hpp:208; docs/real-partner-body.md 10.4/10.5
* **Status (round 41):** Guest side done and proven; host side deliberately off; custom UI not built (the user's native-UI rule). The guest (`host_save=1`, config `partner_map_marker`, default 1) gets one of the game's own user markers on the host (partner_map.cpp, partner_map_rules.hpp, `st_partner_map_rules_tests`): its own route letter (E first), placed and moved with the game's add 0x142F22C90 into the same slot (never a second), removed with the game's own remove 0x142F378B0 (new byte check) under 50 m, on a stale pose, another map, a save of hers, the session's end; one info-log line "<host> is on your map: route E". Her game draws it on the map, the compass and in the world (no overlay). The host gets none: user markers are saved with the world, no non-persistent kind is known and a removal before each of his saves is not proven (logged at start). MKR1 shared pins: not built (same persistence rule; open item). Overlay pip / edge arrow / compass strip: not built (needs the user's choice). Proof `20261204-171541-two-games-partner-map` PASS: 508 m away, placed 0.9 s after his teleport, moved 1.0 s after the next (1.6 m), the E marker on her map screenshots, never stacked, off / near removals, his pool 7 -> 7, saves unchanged, 0 writes. Not run: her save + reload with the marker, the game's reached removal.
* *Merged from:* UI-01, UI-02, UI-03, WORLD-21

#### G60: No pings, quick-chat or text chat

*UI & social; major; effort M; confidence high.*

* **Now:** There is no way to point at a spot or send a message in the game. Players need Discord.
* **Approach:** PNG1 ping: camera ray plus the existing ground snap, a 3D overlay pin with distance for 15 s, and a known UI sound. A quick-chat wheel of fixed localized phrases. Optional overlay text chat.
* **Test:** Host pings a rock 60 m away: the guest draws the pin within 1 m, gone after 15 s. A ping while the map is open is queued.
* **Evidence:** grep chat/ping in native/mod: none (automation voice_ping only)
* **Status (round 41):** Ping done and proven, native only; quick-chat, text chat and the overlay pin not built (the user's native-UI rule: need the user's choice); the Hey relay not built. A user marker a player places on the map pings the partner (`ping_relay.cpp`, `ping_rules.hpp`, `st_ping_rules_tests` 110 checks; PNG1 32 B on channel 6, cap `kCapPing` 0x2000, `session.ini ping_relay` default 1): the `host_save=1` guest gets one of her game's own user markers at the spot for 15 s (the game's add with its ground snap, its own route letter, the game's remove; dropped on the session's end or a save of hers; queued 30 s while her world is not played) plus one info-log line "<host> marked a spot 60 m north of you: route E, 15 s"; the host gets no marker (his real save keeps user markers, as G59) and one info-log line "<guest> marked a spot 60 m west of you". The 'Hey': Sam's shout is one talk path partner_voice already plays from the partner body with `voice_sync=1` (default 0, not run). Proof `20261204-174554-two-games-ping` PASS: placed 0.00 m from the host's marker 0.0 s after it came (0.56 s after his add), on her map screenshot, removed 15.2 s after it was placed (gone in the next shot); her ping on his info log; saves unchanged, 0 writes. Not run: a real map-screen pin (the run uses the game's same add), a ping during a load, her save with the marker shown. Odradek marks and Like: not used. Review fix: the sender skips the partner marker's slot only while that marker is in the pool (its route letter outlived a removal, so a marker of hers in that slot was never sent).
* **Decision (2026-12-04):** the user wants the Hey call synced (a narrow Hey relay played from the partner body, independent of `voice_sync`; built after M8), and no custom UI items at all: the quick-chat wheel, text chat, the overlay pin, and G59's pip, edge arrow and compass strip are dropped, not open.
* **Status (round 42, the Hey relay):** built and proven in one direction each way (`hey_relay.cpp`, `hey_rules.hpp`, `st_hey_rules_tests` 115 checks; HEY1 20 B on channel 6; the new scene CAPS message SCN1 type 11 carries `kCap2Hey`, the HELLO's u16 caps being full; `session.ini hey_relay` default 1, the launcher does not write it). Two byte-checked return-address-filtered detours see this game's own shout (on foot: the game's enqueue called from the shout handler `0x1428C51F0`; on a zipline: from `0x14285B750`); the partner's game plays the same situation from the partner body through partner_voice's `PlaySentence` on the echo (positional, the game's own subtitle path). Not played: a non-Sam partner, a duplicate, under 1.5 s, and `voice_sync=1` on both games (the STS1 talk already plays it; the relay then logs that it was heard once). No icon, banner or info-log line. Hidden run `20261204-220410-two-games-hey` PASS: host -> guest heard once through STS1 (the launcher's Local test has `voice_sync=1`), the HEY1 not played again; guest -> host played from her body 35 ms after her shout (sent as Sam: test). Open: the pad button itself and the zipline / 0x6F / gesture calls not run; the host -> guest HEY1 play with `voice_sync=0` unit-tested only; a Fragile partner's call is not played at all (her shout would be Sam's voice): any of her own lines instead is the user's choice.
* **Status (round 45, the user's decision (d) of 2026-12-05: a Fragile-suit guest's Hey):** done and proven. When the receiving game draws the partner body as Fragile's porter suit (`realbody::SlotIsFragileSuit(partner)`; no new wire flag), her call plays Fragile's radio line "Hey Sam." from her body (`heyrules::Verdict::fragile`; never Sam's voice from her body, whatever the Sam flag says). The line (SentenceResource `e2369193-9b86-eb43-9d75-4de548a3ce94`, voice `vr0040_frg`, in `localized/sentences/ds_lines_mission/lines_m00210/sentences`) is loaded on demand with a StreamingRef {path, GUID} (story_jump's MovieRef pattern: String ctor / dtor, StreamingRef copy / release, the manager's register; 5 byte checks, SEH-guarded calls), RTTI- and GUID-checked, played through `pvoice::PlaySentenceRes` (the same gates and `PlaySentence` on the echo), held 15 s after the last play and released; a failed or late load plays nothing (log only; 3 failures or a fault: off for the session). `st_hey_rules_tests` 167 checks (Decide with the Fragile body, the loader's state machine). Hidden run `20261205-212538-two-games-hey` PASS: her call loaded the line in 0.05 s and played it from her body 73 ms after her shout (PlaySentence = 1, the game's own subtitle `Fragile: "Hey Sam."`), her second call played from the held reference (no second load), released 15 s later; her own Sam's call muted on her game (`self_voice=auto`); host -> guest unchanged (heard once as his STS1 talk); saves unchanged, 0 game-server writes, the Steam stats guard on. Open: a Fragile partner in another body (the leather jacket) still plays nothing; load failures are unit-tested only.
* *Merged from:* UI-04

#### G61: Players far apart run unsynced worlds with no 'too far' indication

*World; minor; effort S; confidence high.*

* **Now:** With the partner body in another region, nothing is mirrored and her enemies run their own AI. Parked vehicles are reported within 250 m only, truck follows end past 300 m, and her diverged copies snap when the host comes close.
* **Approach:** Distance on the tag. Banner '<host> is in the West: enemies and vehicles not shared'. Extend snap-and-rebind to vehicles. Long term: far camps owned by her, with outcomes carried back.
* **Test:** Region-follow with section_follow_area=0: the banner shows, and reconciliation happens within 5 s of rejoining.
* **Evidence:** docs/enemy-sync.md:769-781; vehicle_sync.cpp:165-167
* *Merged from:* WORLD-19, COMBAT-17
* **Status (round 41):** Done and proven for the far / back lines and the return, native only (no banner: the info log); another open region built and unit-tested only. The `host_save=1` guest (`far_apart.cpp`, `far_rules.hpp`, `st_far_rules_tests` 85 checks; `session.ini far_notice`, default 1, not written by the launcher) gets one line in her game's own info log when the host is beyond `enemy_mirror_radius` + 100 m for 5 s ("<host> is far away: enemies and vehicles are not shared") or in another open region for 20 s ("<host> is in the West: ..."), and one when he is back within the radius for 1 s ("<host> is back in range: enemies and vehicles are shared again"); undecided during loads, fast travel, sections or a stale pose; the same line not again within 2 min. On every return the shared vehicles ask for the host's table at once and clear his vehicles' re-place cooldowns (`vshare::Regroup`, the snap-and-rebind for vehicles: the binding re-places one he moved); the enemy mirrors re-enter by themselves; a `[far]` line 5 s later counts both. The host gets no line (logged). The v0.14 copies need nothing (a parked vehicle is reported by its owner's distance only). Distance on the tag: the existing suffix, nothing added. Proof `20261204-180505-two-games-far-apart` PASS: far 439 m (the line on her info log), back by Teleport to partner: 10 mirrors on 0.6 s after her placement, the back line 1.9 s, the host's table 2.1 s (20 bound); saves unchanged, 0 writes. Not run: another region (needs section_follow_area=0 and a cross-region move), a regroup that re-places a moved vehicle. Long term (her far camps carried back): not built. Review fix: the guest's coop loads (story follow, the death reload) count as busy, not a session end, so the decided zone and the 2 min repost window survive them (before: the far line again after each story follow, and no back line after a reload that landed her near him); `st_far_rules_tests` TestCoopLoadKeepsState.

## M8: Guest inventory and progression

Size **L**. Needs: M6.

**Goal.** The guest keeps her own loadout (weapons, gadgets, PCC, consumables) across story-follow loads and sessions, resource payments are fair, and BB and private-room state make sense.

**Why now.** Every completed order wipes what the guest fabricated, carried and spent, so her play never counts. This must exist before shared cargo (M9) can give her lasting items.

**Deliverables**

* Snapshot her equipment before a follow load (excluding order cargo per the M6 rule), then restore with CreateAndAddBaggageToPlayer after the load, outside the dev gate for this co-op use. Later a per-guest kit file in coop-guest
* A verified remove path for consumables
* A session materials ledger or a debit on the host (your choice)
* BB stress gate (kAgitOnHost) settled, and a BB state byte for the pod look
* Private-room partner hide and an 'in private room' tag. Room exit scenario
* Player-tab Heal and time rows gated in real host_save sessions

**Exit criteria**

* Hidden: the guest dev_gives a sticky gun and 2 hematic grenades, the host follows a fake story change, and her inventory still has them while the host's order cargo is not on her
* Hidden: world-contrib-ui extended, the guest's materials after the reload equal the host's minus her session spend (if the ledger is chosen)
* Private-room run: no floating partner on the host's screen, and the tag shows

**Risks**

* Restoring weapon level GUIDs exactly
* There is no known safe remove path for consumables
* Balance choices need your input

### Gaps in M8

#### G62: The guest's loadout and gains reset to a copy of the host's Sam at every load

*Player state; major; effort M; confidence high.*

* **Now:** Weapons, gadgets, PCC charges, ammo, grenades, crystals, materials, boots wear, hot-spring and cryptobiote boosts, EX grenades from the private room, and mail read flags all revert at every story-follow load and every session. Her loadout is always the host's. CreateAndAddBaggageToPlayer is proven for equipment (dev_give run 20261125-130606), and the guest is sandboxed, so the add path is plausible.
* **Approach:** Before a follow load, snapshot her equipment (NameCodes and counts from the give_rules allow list, excluding order cargo per G50). After the load, re-apply the difference with CreateAndAddBaggageToPlayer outside the dev gate for this co-op use. Later, a per-guest kit file in coop-guest so it survives sessions, and a verified remove path for consumables.
* **Test:** Hidden: the guest dev_gives a sticky gun and 2 hematic grenades, a fake follow plus save, then she still has them (minus thrown ones). No real-save write, 0 writes.
* **Evidence:** docs/coop-session.md:55-60; docs/dev-tools.md:59; give_rules.hpp:1-12; dev_tools.cpp:85
* *Merged from:* CARGO-19, PS-05, GADGETS-BOTS-M01, UI-09, COMBAT-REMAINING-M4, PS-18, PS-20 (wear), PS-21, UI-28
* **Status (round 42):** built and proven by one hidden run on story-pack point 11 (guest_kit.cpp, kit_rules.hpp + st_kit_rules_tests, `guest_kit` default 1 from the launcher, the launcher option "Keep your own gear when the host's save loads"). Her kit (dev give's allow list minus `cargorules::HostOwned`) is snapshotted every 2 s and right before coop_session's in-world load call; after each load, once G50's strip settled, missing pieces are added through the game's CreateAndAddBaggageToPlayer (0x142CD1440 -> 0x142CD6A60, 12 byte checks, __try) and surplus consumables deleted through G50's verified DeleteBaggage (cargostrip::KitDelete); a surplus weapon or equipment piece is kept and logged. Only the host_save=1 guest with redirected saves. Run 20261204-184827-two-games-guest-kit: the guest's sticky gun and 2 hematic grenades came back after the host's story-follow save (load #2), the 2 blood bags his save added were deleted, her census at +3.0 s matched her snapshot (ok), 0 order cargo on her Sam, the host kept his morphine; host saves unchanged, 0 game-server writes. Not kept: ammo, PCC charges, wear (pieces come back new), materials and crystals (G63), non-allow-listed cargo; no per-guest kit file across sessions (the coop-guest folder is fresh each session). Not run: late join / rejoin / Game Over loads, the guest_kit=2 control, two PCs.

#### G63: Resource duplication: the guest pays from a refilled copy of the host's materials, crystals and PCC

*Player state; minor; effort M; confidence high.*

* **Now:** Her payments and builds are applied to the host's real structures, while her stock refills from the host's save at every load. Effectively unlimited materials. A balance issue, not a broken mechanic.
* **Approach:** Your choice: accept it as a co-op bonus, or build the session ledger (debit the host's stock, or a separate guest wallet tracked by the host).
* **Decision (2026-12-04): the host pays.** Her material, chiral crystal and PCC spend is debited from the host's stock in his game (once per spend, never below zero); no free refills, no guest wallet.
* **Test:** world-contrib-ui extended: after the reload the guest's materials equal the host's minus her spend.
* **Evidence:** docs/world-sync.md:245, 461, 584; docs/hidden-testing.md:675-686
* *Merged from:* CARGO-17, PS-07
* **Status (round 42):** built and proven by one hidden run on complete-100 (res_ledger.cpp, ledger_rules.hpp + st_ledger_rules_tests, `resource_ledger` default 1 from the launcher for every host_save host and guest, the launcher option "The host pays for what the guest spends"). Her payments are read in world_share's AddOwn / AddRepair detours (only the terminal and repair commits' call sites; the amounts and the request's consumed material pieces: index, NameCode, material, amount), sent as LDG1 spend records (nonce + sequence id, kCapLedger 0x4000) and resent until answered; the host applies each id once on the game thread: crystals through AddChiralCrystalCount(-n), pieces through G50's DeleteBaggage of the matching pieces his Sam carries, never below zero (the shortfall logged), `[kit] host paid for <guest>: ...` with the session total, and answers; a resend gets "seen before", no second debit. Run 20261204-192259-two-games-host-pays: she paid 32 crystals through the game's upgrade UI, his count went 18753 -> 18721 (his log and his status read), her debug resend was answered seen before (still 18721), after his story save and her follow load her crystals were 18721 = his; real saves unchanged, 0 game-server writes. With guest_kit=1 her PCCs are her own kit (G62), so a PCC build is not paid by the host; with guest_kit=0 her held PCCs are diffed around her build. An old host pays nothing (one log line). Not proven in a game: material pieces (unit tests and byte checks only), a repair, a PCC build with guest_kit=0, a shortfall, an old peer, two PCs. Review fix: the host's piece debit never takes his order cargo or a hazard (body bag, bomb); a spend that only such a piece would match is logged as shortfall.

#### G64: BB state: the mirror may stress the host's BB; story BB states and the pod look are not shared

*Player state; minor; effort S; confidence medium.*

* **Now:** kAgitOnHost=true is pending the Stage 5 gate (an unattributed 'Lou's stress level' notice was seen). Story-driven BB changes reach her only with the next follow. The partner's pod is an orange, tilted stand-in with no BB state.
* **Approach:** Run the gate and set kAgitOnHost=false if needed. A BB state byte for the pod look (it was to ride in the G36 vitals block, which was reverted on 2026-12-04: it needs a small STN1 field or a frame of its own, shown on the pod only, no UI). Probe the 'BB working' field before any sync.
* **Test:** Gazer mirror scenario with a control leg. Pod look check with a stressed BB on the host.
* **Evidence:** bt_mirror_rules.hpp:35-37; docs/hidden-testing.md:2031, 2206; docs/real-partner-body.md 12.7/13.7; audio-research.md 15.7
* *Merged from:* PS-15, PS-16, CARGO-33
* **Status (round 42):** gate run and the BB state built; proven by one hidden run on complete-100 (`two-games-bt-gazer-bb`; bb_state.cpp, bb_rules.hpp + st_bb_rules_tests, session.ini `bb_state` default 1). The gate, run the other way round (the host mirrors the guest's gazer 40AB1A93, his own BB watched for 20 s in a control and a mirror leg): the mirror held the agitation pair for 33-40 s at 29.4 m and his stress stayed flat (rise 0) in the mirror leg in all three runs; every stress step followed a fall from the (-1026, 40) ledge. Verdict "no effect": **kAgitOnHost stays true** (bt_mirror_rules.hpp comment). The 'BB working' probe (read only, 7 byte-checked sites): DSPlayerParamComponent +0x4334 / +0xFB0 stress, +0x433C danger, +0x7F71 at max, +0x45DD rising; the pod entity (inventory +0x4D48, a DSBBPodComponent) and the pod-black bit (inventory +0x4C81 0x08); working = a pod not blacked out. The state (percent, flags, tier calm / uneasy / stressed / not working) rides its own channel-6 frame BBS1 (32 B, sent only to a peer whose SCN1 HELLO says kCapBb 0x8000; an older build drops the tag) and shows ONLY as the partner body's pod light (the emissive colour and intensity shader variables on the pod prop, read back): no UI. Run 20261204-200306-two-games-bt-gazer-bb: her stress set to 90 % in her sandbox (the game's SetBBStressByRate, a debug action refused on the host) reached the host as `partner BB: stress 90 % (stressed)` and the stressed look was applied and read back in 0.2 s; calm again at 0 %; saves unchanged, 0 game-server writes. Not proven in a game: that the pod prop's material shows the variables (no shot framed her pod), a stressed BB on the host (the test stressed hers; the path is symmetric), a blacked-out pod, story-driven BB changes (still only with the next follow), an old peer, two PCs. Review fix: the scenario's stressed and calm steps now wait for new lines only (`waitnew`), so the calm look coming back is really checked.

#### G65: Private room: what the partner sees, room exit, and room gains thrown away

*Player state; minor; effort S; confidence medium.*

* **Now:** Entry runs the bed cutscene and a load, so the partner is probably hidden on entry, but whether it stays hidden while in the room is unknown. The room-to-field path has no scenario. Rest, shower grenades and BB time are lost at her next load. The host's room resets enemy ownership.
* **Approach:** Hidden poses while PrivateRoom or DirectIntoPrivateRoom is set, plus an 'in private room' tag. A room-exit scenario for both roles. Room gains kept through G62.
* **Test:** two-games-private-room extended: no partner body on the host's screen, the tag shows, the body reappears within 1 s after exit.
* **Evidence:** coop_rules.hpp:359; docs/real-partner-body.md:6754, 33, 35.4, 43.2; player_sync.cpp:1193-1211; docs/enemy-sync.md:274, 570
* *Merged from:* PS-17, WORLD-11, UI-21
* **Status (round 42):** Partial: the hide and the line proven for the guest in the room; the room exit not found. Hidden poses carry the new kPoseRoom flag (0x20) while PrivateRoom / DirectIntoPrivateRoom / StayPrivateRoom (bit 39) is set and not FastTravel (`roomrules::InRoom`); the partner's game removes the body after 0.2 s and posts one native info-log line "<name> is in the private room" after 1 s (once per visit, none within 60 s of the last, none on leaving); the respawn after the first live pose waits 0.3 s and is measured (`[room] partner body back`). `session.ini partner_room_hide` (default 1). The nametag tag: not built (the user's native-UI rule; the info-log line instead). Proof `20261204-204535-two-games-room-hide` PASS: her body gone from the host's screen for the whole ~100 s stay, the line queued once, saves unchanged, 0 game-server writes. Room exit (G57): not scriptable so far: the room's prompts follow the camera (Fragile Jump on A at the umbrella; no exit prompt seen) and injected pad A / B / D-pad / triggers / LS / View did nothing; RE named ExitPrivateRoom 0x4C / DirectExitPrivateRoom 0x4D (enum 0x143E384D0) and EDSPrivateRoomEventType (0x143DCFC18) but no callable exit, so no dev_tools op. Shower EX grenades are kept by G62's allow list; rest / BB time are not items. Open: the exit and the body back after it, the host in the room, his room resetting enemy ownership.

#### G66: F9 Player-tab Heal, Teleport and time of day work on the host's real save

*Player state; polish; effort S; confidence high.*

* **Now:** No sandbox gate on these rows (unlike Dev rows). The debug menu is on by default for real sessions. A guest's time change fights weather sync.
* **Approach:** Gate Heal and time to sandboxed saves in host_save sessions. Keep Teleport to partner. Disable the guest's time change while bt_weather=2 (or under G115 sync).
* **Test:** Unit test of the availability rules.
* **Evidence:** debug_actions.cpp:311-330; launcher_model.hpp:55; config.hpp:451
* *Merged from:* PS-26, SESS-31
* **Status (round 42):** built and proven by one hidden two-game run (player_tab_rules.hpp + st_player_tab_rules_tests; debug_actions.cpp `PlayerRowOff`, set at boot from the role, host_save, bt_weather and bt_sync). Heal: off on the host's real save in a host_save session (the guest's sandbox and a sandboxed host keep it; solo / own-save sessions unchanged). Time of day and Freeze time: off on any real save (unchanged) and on the guest while weather sync is at level 2 (bt_weather=2 with bt_sync 2). Teleport to partner: both games. Each off row is drawn disabled in the F9 menu with its reason as the row's text (Player tab Heal, its Time of day block, the Dev tools page's time buttons); the refused action logs the same reason; `log_status` and `dev_status 0` print the rows' availability. Run 20261204-210627-two-games-player-rows PASS (50 steps, 69 s): the host under the real-save override got `Heal: FAILED: heal off on the host's real save ...`, the time refusal, Teleport to partner ok, and Heal again once back on the sandbox; the guest got Heal ok, `Set time of day` / `Freeze time` refused with the weather reason, Teleport to partner ok; saves unchanged, 0 game-server writes, Steam stats guard on both. Not run: a real (non-override) host save, a guest with bt_weather=1, the menu rows in a shot (the 720p menu clips the Heal row and the reason lines; the time controls show greyed). The weather rule reads session.ini, not the live WX link state.

## M9: Shared cargo and deliveries (the co-op porter loop)

Size **XL**. Needs: M5, M6, M8.

**Goal.** Two porters can carry one order together: the host holds a cargo table, the guest can pick up, hand over, drop and deliver the host's cargo, and her deliveries credit the host's save.

**Why now.** This is the core Death Stranding co-op fantasy, and it is XL. It needs the order relay (M5), no duplicates (M6) and guest inventory (M8) first.

**Deliverables**

* Host-held cargo table with host-assigned ids (actor ids differ between worlds), matched by NameCode and position
* BAG1 world-baggage census and props for dropped, thrown, spilled and lost cargo, and pick-up arbitration
* GIVE and proxy carry using CreateAndAddBaggageToPlayer on the guest. The piece returns to the host on link loss
* DLV1 delivery relay: the guest's delivery commit is detoured and the host completes the order through its success path
* Locker, postbox and MULE-post take/store refused with a banner first, then host-authoritative
* Vehicle carrier contents owned by the host. Guest load and unload become requests
* MULE theft of her proxies into the host's MULE posts
* Co-op result banner

**Exit criteria**

* Hidden: the host hands an order case to the guest, she delivers it at the terminal, the host's order completes and is saved, 0 writes, and a link drop mid-carry returns the piece
* Hidden: the host drops a case and the guest sees the prop within 1 m. A pick-up race leaves exactly one owner
* Guest standard delivery: the host's delivery count rises

**Risks**

* The delivery commit function and its terminal dependency on the local Sam are unknown
* Whether CreateAndAddBaggageToPlayer creates order cargo the terminal accepts
* There are many cargo paths (catapult, bots, vehicles, MULEs)

### Gaps in M9

#### G67: The guest's deliveries (standard, premium, lost cargo, story) never count: no delivery relay, grade, likes or connection credit

*Cargo & orders; major; effort XL; confidence high.*

* **Now:** Her deliveries complete only in her sandbox and are thrown away. The host's terminal never gets them, so two porters cannot split a workload.
* **Approach:** Host-authoritative DLV1: detour her delivery commit (the DSDeliveredBaggageArgs / MsgMissionDeliveryPointNotify path) into a request {delivery point, piece NameCode, condition}. The host validates it against the cargo table (G68/G69) and completes the order in its world (AddBaggageToDeliveryPoint 0x142CD1350 plus its success path). Her local completion is refused. Until then, refuse with a banner (G41). Guest ledger file for display.
* **Test:** Proxy piece (G69): the guest delivers, the host log shows the order completed, the host's next save has it, the guest follows. Standard order: the host's delivery count rises.
* **Evidence:** docs/coop-session.md:55-66; docs/world-sync.md:563-568; grep AddBaggageToDeliveryPoint in native/mod: none
* *Merged from:* CARGO-04, PS-08, STORY-14, SESS-14, WORLD-03 (step 2)
* **Status (round 43):** Partial: built, proven on the host's side with a dev request (docs/coop-session.md "Deliveries"; delivery.cpp, delivery_rules.hpp + st_delivery_rules_tests 125 checks, session.ini `delivery` default 1, the scene CAPS bit `kCap2Delivery` = 8, caps2 `0xF`: an older build gets nothing, logged). Her side: a byte-checked detour on the delivery evaluation 0x1433B28E0 takes the host's pieces (her G69 proxies) out of her request, so her sandbox never completes his order with them, sends one DLV1 request per piece (BAG1 type 6: delivery id, sid, NameCode, point, his order) and logs one native info-log line ("<host>'s game delivers this cargo"). His side: the request is checked against G69's hold (open, carried by her, his piece at its slot) and his order (running, not completed, that delivery point), then his game delivers HIS piece through the game's own terminal path (the request builder 0x1433BD3B0, the evaluation, the post) and ends it as the terminal does (the result's order success 0x1433B79D0 / 0x1433B8C80, the leave's list resets 0x1433A1760 / 0x1433A1500 and the deletion of the pieces taken 0x1433B55E0; 10/10 byte checks, each call under SEH): without that end his game dropped every later save (the mission system's lists at MS+0x814F0 stayed non-empty; the save processor 0x14341C350 gives up after 120 frames). Exactly once per delivery id: his ledger records the id before the run; a resend is answered from it (proven, try 200). Refusals (his world unchanged, her proxy kept, one line in her info log): no hold, not her proxy, the order not running or completed, another point, an entry that wants more of his pieces, the order's cargo elsewhere in his world (the completion deletes every piece of the order); it waits while a delivery of his game's own is open. Never-lose scheme: the mod never deletes or makes a piece of his; only his game's own delivery consumes it, after the ledger entry; until the answer her proxy stays on her and his piece in his world, so a link drop before the run changes nothing and she asks again. Proof: `20261205-010608-two-games-delivery` PASS (story point 13, Order 5 id 60, point 105): his rare metal handed over, her dev request, his order 60 completed in his world, her proxy deleted on his answer, the game's own quick save and his forced autosave written, loaded with her following: completed in both worlds, 0 pieces in both; saves unchanged, 0 game-server writes, the Steam stats guard on. Open: her real terminal reaching the detour (her builder leaves her proxy out of the order's entry; the pad and terminal UI not driven); a real (non-dev) request and a one-piece order; a link drop or crash between his run and her answer (the ledger is in memory); orders without a delivery point (a scene of their own) refused; standard orders she takes herself complete only in her sandbox (her main and sub orders refused by the G41 lock): crediting the host for them, likes, grades and connection credit need the user's choice (HOST PAYS). Review fix (round 43): a dev request (`kReqDev`) is refused on the host unless his dev tools are on and his saves redirected (`dev::HostRefusesGuestDev`, `SavesRedirected`; final `dev_on_real_save`, her proxy kept): a guest with dev_tools=1 can no longer complete his real order from anywhere; a real request at another point than his order's delivery point (`wrong_point`) or for another order than his piece's (`wrong_order`) is refused (final); her detour takes out only her proxy's own order's entry and sends that order (another order's entry keeps its delivery, the proxy only deselected there); the exit criterion's terminal path: his HAND carries his piece's cargo slot, and in her sandbox only her proxy becomes that cargo of his order (+0xB0 order key, +0x18 cargo id = order | slot << 48, RE'd in the builder 0x1433BD3B0), so her own terminal builder lists it, her evaluation reaches the detour and asks his game (`delivery 2`); G50 / G62 keep the proxy (by slot), nothing in her sandbox completes his order (no lock refusal, her order 60 not completed until his save loads); the scenario is strict (completed only, both worlds state 4 after the reload, not completed before); st_delivery_rules_tests 154 checks, st_handover_rules_tests 194; proof `20261205-042007-two-games-delivery` PASS (her terminal path took Order 5's entry out and asked; his order 60 completed; saves unchanged, 0 writes, the stats guard on). Not run: the three new refusals (unit-tested only); the game's terminal menu and pad not driven.

#### G68: Dropped, placed, thrown, spilled and lost cargo exist only in one world

*Cargo & orders; major; effort L; confidence high.*

* **Now:** A dropped piece is invisible to the partner. Cargo swept by a river or spilled in a fall vanishes from her drawn back and appears nowhere on the host. Cargo dropped before a save can be picked up twice. Lost cargo found in one world stays in the other. Actor ids differ between worlds.
* **Approach:** Phase 1: a BAG1 census of world DSBaggage2 near each player (NameCode, model, transform), drawn as collision-off props. Phase 2: a host-held table with session ids and GBUILD-style pick-up requests. Lost cargo goes in the same table.
* **Test:** The host drops a case and the guest sees the prop within 1 m. The guest drops one and the host sees it. A pick-up race leaves one owner.
* **Evidence:** docs/world-sync.md:563-568; docs/enemy-sync.md:143; shot_sync.cpp:72-75, 2434-2439
* *Merged from:* CARGO-13, PS-13, CARGO-20, WORLD-15 (cargo loss), GADGETS-BOTS-M02 (landing)
* **Status (round 43):** Done for G68's scope; built and proven by two hidden runs on complete-100 (`two-games-world-cargo`; world_cargo.cpp, world_cargo_rules.hpp + st_world_cargo_rules_tests 109 checks, session.ini `world_cargo` default 1, the scene CAPS bit `kCap2WorldCargo` = 2: an older build gets nothing, logged). Phase 1: once a second each game sends a BAG1 census (link channel 6) of up to 24 pieces lying within 120 m of its Sam (the baggage manager `[0x147BF4968]`, no holder, not held, an entity of its own; NameCode, the game's model, position, rotation, condition) and the partner's game draws each within 150 m as a collision-off bag_model prop (partner_gear `MakeBagProp`), never a real piece; pieces both saves hold (the same NameCode within 1.5 m) are not drawn twice. Phase 2: the host's table (96 entries) gives each piece a session id (matched by NameCode and place), where it lies and exactly one owner; his pick-up claims it, a guest pick-up is a request (BAG1 types 2 / 3) the host answers; a grant needs G69 (`wcargo::SetGrantHandler`; the API `RequestPickup` / `ReleaseGrant` / `TableEntry` / `SetAnswerHandler`), until then refused with one line in her own info log ("The host's cargo cannot be handed over yet"). Lost cargo goes in the same table. Proof: `20261204-224851-two-games-world-cargo` and `20261204-225129-two-games-world-cargo` PASS: the host's dropped case drawn on the guest 0.000 m from his piece, hers on the host 0.000 m, the race (a table-only test grant, then his pick-up) ends with one owner (the host); saves unchanged, 0 game-server writes, the Steam stats guard on. Open: no pad trigger for her pick-up of a prop and no real grant until G69 (the debug op `world_cargo 2` only); lost cargo is not told apart beyond "from this Sam"; props are not tinted; a reload with pieces down, a river / fall spill and two PCs not run. Skipped (native-UI rule): any pin, marker or banner for the pieces. Review fix (round 43): the host's answered requests are keyed on the link session and dropped when her session goes (the link, her world reloaded, a new link session), her request ids carry a per-process nonce (a rejoined guest never gets the last session's answers; an older host keys on the id alone), one clock (`link::NowMsPrecise`) for every request stamp (a resend after 3 s, never every tick), her game ignores a second answer to an answered request (no second info-log line), and "on his Sam" for a request is a live read of his piece (`wcargo::LiveWhere`: held, its holder slot's carrier and type, Sam's carrier wins; byte check 0x142CA050D); st_world_cargo_rules_tests 169 checks; proof `20261205-040452-two-games-world-cargo` PASS (each request processed once, one line each, the race decided by the live read).

#### G69: No hand-over: players cannot give cargo, gear or PCCs to each other or carry one order together

*Cargo & orders; major; effort XL; confidence medium.*

* **Now:** Inventories are separate and hers is a copy. Correction: an inventory-add path exists (CreateAndAddBaggageToPlayer, thunk 0x142CD1440, used by dev_give with arbitrary baggage codes). world-sync.md:573 'no inventory-add path' is stale. Missing: a remove path, order-cargo identity, arbitration.
* **Approach:** Host-authoritative proxy carry: the host moves a piece into holding, the guest gets a proxy by NameCode in a pure rule table, her delivery becomes DLV1, and on link loss the host takes it back. Start with equipment and materials, then order cargo. Reuse for refused-build refunds.
* **Test:** Test op gives a proxy weapon case. ep2-order05: the host hands over an order piece, she walks it to the terminal, the host's order completes. A link drop returns it.
* **Evidence:** docs/dev-tools.md:59-61; dev_tools.cpp:85, 192-195; debug_actions.cpp:495-497; docs/world-sync.md:573
* *Merged from:* CARGO-14, UI-29
* **Status (round 43):** Done for order cargo; built and proven by one hidden run on the story pack (`two-games-handover`, `20261204-233043-two-games-handover` PASS, first run; handover.cpp, handover_rules.hpp + st_handover_rules_tests 175 checks, session.ini `handover` default 1, the scene CAPS bit `kCap2Handover` = 4: an older build gets nothing, logged). The never-lose scheme: the mod never deletes, moves or makes a piece of the host's; his piece stays on the ground where it lies, the hand-over is the table's owner (the guest) plus a proxy in her sandbox, so a crash, a link drop or a save at any moment keeps it once in his world. Trigger: G68's pick-up request (`world_cargo 2`), granted by `wcargo::SetGrantHandler` for order cargo on the ground only; BAG1 HAND (type 4) to her, her proxy by the game's CreateAndAddBaggageToPlayer with his NameCode and his condition (contents life / coating, the getters byte-checked), PROXY states (type 5) back; her census names it by his sid, partner_gear draws it on her body on his screen; G50 keeps it, guest_kit skips it. The grant ends on the link going, her world reloaded, his pick-up, her proxy gone, no proxy in 12 s, the session's end: her proxy deleted with the game's DeleteBaggage, his return logged exactly once (`GiveBack`). Proof: his morphine (Order 2, NameCode 0x2A49BC9E) put down, her request granted, her proxy on her Sam (1 on her Sam, his 1 on the ground), drawn on her body (B1), one native info-log line each; a 6 s link drop: her proxy deleted, his return exactly once (1 of 1), his world 1 on the ground; his save after it, loaded: 1 piece in his world (and hers). Saves unchanged, 0 game-server writes, the Steam stats guard on. Open: his piece still visible in his world during the grant (hiding it needs entity RE); no native pad trigger for her pick-up and no dedicated give action (needs the user's choice); the proxy has no order id, so delivery at a terminal waits for G67's DLV1; equipment, materials, story cargo and PCCs not proxied (needs the user's choice); carrying one order together not done; her death reload and two PCs not run. Skipped (native-UI rule): any marker, banner or pin for the handed-over piece. Review fix (round 43): the offer's time stamp is on the tick's clock (`link::NowMsPrecise`; it was GetTickCount64 against the tick's QPC clock, so an offer could expire at once or never), and the grant of a piece "in his shared vehicle" is decided by a live read of the piece (`wcargo::LiveWhere`: its holder slot's carrier and type now, Sam's carrier wins), never the 1 Hz vehicle census (a piece he had just unloaded onto his Sam could be granted: two owners); proof `20261205-040245-two-games-handover` PASS (request processed once, granted from the live read, the link drop returned it once, his save after: 1 piece; saves unchanged, 0 writes, the stats guard on).

#### G71: Cargo in shared vehicles is per world (props only); loading and unloading are not shared

*Vehicles; major; effort L; confidence medium.*

* **Now:** The STM1 cargo block draws case props. No safe call puts a piece into a vehicle carrier. The same truck has different contents in each world, and her loads vanish at a reload.
* **Approach:** The host's census of the vehicle carrier is the truth. Guest load and unload become requests (proxies, G69). Her copy of the carrier is cleared after a load.
* **Test:** With dev_cargo: the host loads the shared truck, the guest drives it and sees props. Phase 2: an unload request completes the host's delivery.
* **Evidence:** docs/real-partner-body.md:3506-3514, 3538-3544; pose_wire.hpp:666-667
* *Merged from:* CARGO-22
* **Status (round 43):** built, partly proven. `vehicle_cargo.{hpp,cpp}` + `vehicle_cargo_rules.hpp` (101 unit checks): the host's
  1 Hz census of each shared vehicle's carrier (session ids in world_cargo's table), VCAR (BAG1 type 8, scene CAPS
  `kCap2VehicleCargo`, caps2 0x1F; an old guest is sent nothing, logged), her sandbox copy of the carrier cleared of his pieces
  (DeleteBaggage via `cargostrip::CarrierDelete`, memo per world load), collision-off props in her copy, her unload as a hand-over
  request (the grant accepts a piece in his shared vehicle; G69 proxy), her proxy's load into his vehicle and a take of his
  uncleared piece refused through the store guard's detour with one native info-log line. Proven in `two-games-vehicle-cargo`:
  CAPS, VCAR exchange, both carriers read, the load refusal (3, nothing moved, the line). Not proven: no safe call puts a piece
  into a vehicle carrier in a hidden run (the menu move `0x142D1A590` on a truck's Default slot is the capacity check
  `0x142CE30A0` only), so props of real truck cargo, the clearing and the unload grant from a vehicle are unseen in a game. A real
  load of her proxy into his carrier (a change to his save outside G67 / G69 / G63) is refused and needs the user's choice.
  Review fix (round 43): `vcargo::InSharedCarrier` (the hand-over's grant of a piece in his vehicle) is now a live read of the piece (`wcargo::LiveWhere`: its `+0x90` holder slot's `+0x28` carrier matched against the live shared vehicles' carrier components, Sam's carrier type 1 wins), the census only a hint; a piece he unloads onto his Sam is never granted in the census' 1 s lag. Not run with real truck cargo (no safe load into a vehicle carrier in a hidden run, as above); unit checks in st_world_cargo_rules_tests (`WhereOf`).

#### G73: MULE cargo theft: the host's MULEs cannot rob the guest, and her own MULEs rob only her sandbox

*Cargo & orders; major; effort XL; confidence medium.*

* **Now:** The host's MULEs see a cargo-less stimulus body. Tackles and theft never reach her. Grabs at her body are only logged. In a camp she owns, theft goes into her disposable world.
* **Approach:** After the cargo table exists: a host MULE grab at her body steals her proxy pieces into the host's MULE post. Meanwhile, suppress the theft step in her world inside host-owned camps.
* **Test:** Camp seed, the guest carries proxy cargo, a MULE grab: the host's post lists the piece and her baggage loses it.
* **Evidence:** docs/enemy-sync.md:225, 770, 1577-1578; dist/release-notes-0.40.0.md
* *Merged from:* CARGO-28, ENEMY-04, PS-14 (theft)
* **Status (round 43):** Partial: built, opt-in (off by default: needs the user's confirmation); the full scenario passed after the review fix (below) (docs/coop-session.md "MULE cargo theft"; mule_theft.cpp, mule_theft_rules.hpp + st_mule_theft_rules_tests 74 checks, session.ini `mule_theft` default 1 at first, now 0, the scene CAPS bit `kCap2MuleTheft` = 32, caps2 `0x3F`: an older build gets no THEFT and nothing is stolen, logged). The host: enemy_phit's grab detour (MeleeAttackEventInstance start 0x1424BAA70) is now on for his game; a grab engaged at her partner body, or the dev op `mule_theft 2` (the same path), picks her first carried G69 proxy (not dropped), checks his piece still lies on the ground (state 1 / 2 / 8), and asks the game to move it into his nearest live MULE post (the construction point list, type 20, carrier 9 slot 0x13; 800 m for a real grab) with the game's own script export AddBaggageToDeliveryPoint (thunk 0x142CD1350 -> 0x142CD6270: a queued type 1 request naming the post by its GGUUID [cp +0x300] +8; the baggage manager's update 0x142C95530 carries it out); only once the piece is seen in the post's slot (5 s at most) does the hold end as stolen and BAG1 THEFT (type 9) go to her: her proxy deleted with the game's DeleteBaggage, one native info-log line in each game. Her own pack is never stolen into his world (log only). The guest: a byte-checked detour on the game's baggage can-move check 0x142CD2390 (the cargo menu and the MULE pack code 0x142AA48E0 / 0x142AA4980 ask it before a move) returns the game's own refusal 3 for a move into a MULE (carrier 8) or a MULE post (9) while her enemies are host-owned mirrors (held 5 s). (RE: 0x142CD2390 / 0x142CD21D0 move nothing; the first build called them and nothing moved, `20261205-032306`, fail-safe: nothing changed.) Never-lose: the mod never makes or deletes his piece; it is moved once by his game, and the hold ends only after the move is seen; a failed or late move changes nothing else (his piece in his world exactly once, on the ground or in the post); a link drop during the move returns the hold as G69 does (her proxy deleted), no THEFT follows. Proof: `20261205-033214-two-games-mule-theft` (story pack, point 11): her suppression check refused (3, the piece did not move); his morphine #34 (state 1) moved into MULE post #540 303 m from her after 15 ms (the post 0 -> 1 piece, his world 1 piece: 0 on Sam, 0 on the ground, 1 elsewhere), the hold ended once (stolen), THEFT sent, her proxy deleted, both info-log lines queued; saves unchanged, 0 game-server writes, the Steam stats guard on. That run FAILED on a scenario step (a `waitnew` for a line logged in the same burst; fixed to `waitlog`, not re-run), so its steps E (counts, a second grab: her own pack, log only) and F (his save with the piece in the post, reloaded) are not proven. Open: a real MULE grab at her body never engages (her capsule on layer 10, a MULE's melee filters 0x1D) and no enemy test op forces one; whether her sandbox MULEs' theft asks 0x142CD2390 (the pack code's take check does) is not seen in a game; moving his piece into his MULE post changes his real save outside G67 / G69 / G63: the gap asks for it, but it needs the user's confirmation (`mule_theft=0` turns it off). Skipped (native-UI rule): none needed (one info-log line each). Review fix (round 43): the theft is now OPT-IN and needs the user's confirmation; off by default: session.ini `mule_theft` default 0 (set on both games to turn it on; the launcher never writes it, checked in st_launcher_core_tests); off, the host puts in no grab detour for it, a MULE's grab at her body changes nothing in his world (log only), the dev op answers `no theft: the MULE theft is off`, and the guest says no kCap2MuleTheft (caps2 0x1F by default). The guest's suppression in his camps is independent and stays on by default under its own switch `mule_guard` (default 1; her sandbox only, it never touches his world; `GuardGateOf`, st_mule_theft_rules_tests now 90 checks). `mule_theft` / `mule_guard` are allow-listed scenario ini keys (also over launcherini); two-games-mule-theft sets `ini mule_theft=1`, reads the refused second grab with `untilnew`, and uses `waitnew` for every repeated line and `waitlog` only for once-per-run lines. Proof: `20261205-043657-two-games-mule-theft` PASS (127 steps): D as before; E: his morphine 1 (elsewhere), hers 0, hold status `1 stolen`, a second grab her own pack (log only), thefts 1 / refused 0 / moves failed 0; F: his forced save after the theft reloaded (the guest followed): his morphine still exactly once, in the post (1 elsewhere); saves unchanged, 0 game-server writes, the Steam stats guard on. Not run: the default-off path (unit-tested gates and code read only). **r21 (v1.0.17):** the guest's suppression described above is gone: it was off from v1.0.11 to v1.0.16 (a hook-order bug), and `mule_guard` now sits on the MULE's own question 0x142AA48E0 and answers no only for a MULE that is a frozen mirror of the host's; moves into a MULE post are no longer refused (docs/coop-session.md "The guard's place (r21)").

#### G70: Lockers, postbox contents and MULE-post or camp loot are per world (duplicates and losses)

*Cargo & orders; minor; effort M; confidence high.*

* **Now:** Her private locker is a copy: she can take the host's stored items, and what she stores is lost. A stored-cargo list (+0x670) is never copied. MULE posts (type 20) are excluded from sync, so she can loot her copy again. The host is never harmed.
* **Approach:** Phase 1 (S): refuse guest locker and post take or store with a banner (detour the menu commit, sandbox only). Phase 2: host-authoritative lockers and posts through the cargo table.
* **Test:** complete-100: the guest opens a private locker and a camp post and gets refusal banners. The host's contents are unchanged.
* **Evidence:** docs/world-sync.md:563-568; world_rules.hpp:26, 41-50; docs/enemy-sync.md:225
* *Merged from:* CARGO-16, CARGO-ORDERS-M04, ENEMY-05
* **Status (round 43):** Phase 1 done for the cargo menu; built and proven by hidden runs on complete-100 (docs/coop-session.md "Lockers, posts and recycling"; store_guard.cpp, store_guard_rules.hpp + st_store_guard_rules_tests 83 checks, session.ini `store_guard` default 1; guest of a host_save=1 session only, the host hooks nothing; no wire message, so no CAPS bit). A byte-checked detour on the cargo menu's move 0x142D1A590 (the function every take, store and swap of the menu at a terminal, a postbox or a MULE post goes through; every read under SEH, a fault leaves the move to the game) returns the game's own refusal 3 for a move into or out of her private locker (slot 0x13 / carrier 0x11), the shared locker (0x14 / 0x15), a postbox (carrier 6) or a MULE post / MULE pack (carriers 9 / 8): nothing moves, one line in her game's own info log ("Co-op: the private locker belongs to the host's world. Nothing was taken.", etc.; the same box not again within 5 s). Proof: `20261205-015608-two-games-store-guard` PASS: a private locker take and store, a postbox take and a MULE post take (camp SW of Lake Knot City) with real pieces and slots through the game's own menu move, each refused, nothing moved (her census fingerprint unchanged), the lines in her info log ring; the host's Sam and private locker unchanged, his game refused nothing; saves unchanged, 0 game-server writes, the Steam stats guard on (also `20261205-014847-two-games-store-guard`, `20261205-015355-two-games-store-guard`). Open: the pad-driven menu not driven (the debug op calls the same function the menu's actions call); ground pickups in a MULE camp and a downed MULE's cargo in the field not refused; phase 2 (host-authoritative lockers and posts through G68's table) not started; her storing into his locker: needs the user's choice. Skipped (native-UI rule): the refusal banners (info-log lines instead).

#### G72: Recycling and terminal material storage are per world

*Cargo & orders; minor; effort M; confidence medium.*

* **Now:** Guest recycling adds materials only to her terminal and is lost at the reload. Its OTGC recycle write is covered by G01.
* **Approach:** Refuse with a banner until the ledger (G63) exists, then a host RECY request.
* **Test:** complete-100: the guest recycles and gets the refusal, 0 writes.
* **Evidence:** online_gate.cpp:207-211; grep recycle in native/mod: none
* *Merged from:* CARGO-18
* **Status (round 43):** Refusal done (phase 1); built and proven with G70's detour (docs/coop-session.md "Lockers, posts and recycling"). The terminal's Recycle (the top menu's Top_Recycle screen 0x14341D180 and the cargo menu's own) moves the pieces onto the terminal shelf's TerminalShelfDonation slot (0x1E) through the cargo menu's move 0x142D1A590, and the terminal turns that shelf into materials when the menu closes (0x1433BBEA0, then the material upload 0x142C6D470); the guest's detour refuses any move onto 0x1E (and the Bridges donation slot 0x1F): nothing reaches the shelf, so nothing is recycled, one line in her info log ("Co-op: recycling belongs to the host's world. Nothing was recycled."). Proof: `20261205-015608-two-games-store-guard` PASS: a piece on her Sam moved onto the real recycle slot (carrier 0xE slot 0x1E) through the game's own menu move: refused (3), the piece did not move; saves unchanged, 0 game-server writes (the OTGC recycle upload stays dropped by the online gate). Open: her Recycle screen not driven by pad; a host RECY request (crediting the host with her recycling's materials) needs the user's choice (HOST PAYS); terminal material storage itself stays per world. Skipped (native-UI rule): the refusal banner (an info-log line instead).

#### G74: No co-op credit or result summary after deliveries

*UI & social; polish; effort S; confidence high.*

* **Now:** The host's result rates only his delivery. Her help (carrying, enemies downed, structures) earns nothing visible.
* **Approach:** An RES1 summary plus a co-op banner after the host's Result (her carried cargo from the table, OUTCOME counts, W1 builds). Never write grade fields.
* **Test:** Host delivers after the guest downed 3 MULEs: both screens show the summary.
* **Evidence:** online_gate.cpp:221-229; docs/coop-session.md:55-56
* *Merged from:* CARGO-30, UI-10
* **Status (round 43):** Done as native info-log lines (docs/coop-session.md "Deliveries"): after the host's final answer to her delivery (G67) one line in each game's own info log, "<guest> delivered the cargo for <host>'s order" (`nativeui::Post`, `dlvrules::DeliveredLine`); the mod writes no grade field. Proven in `20261205-010608-two-games-delivery` (both games queued the line). Skipped (native-UI rule): the RES1 summary box, the co-op result banner, any delivery banner. Credit for her carrying, enemies downed and structures: needs the user's choice.

## M10: Bots, carriers, vehicles and structures

Size **XL**. Needs: M9, M3.

**Goal.** Buddy and delivery bots, floating carriers, garages, catapults, roads, signs and the rule-only structures behave as one world for both players.

**Why now.** Director's Cut gadgets are used constantly from the mid-game, and today each world runs its own copy of every saved bot and carrier. They depend on the cargo table (M9) for their cargo.

**Deliverables**

* Interim: hide or freeze the guest's copies of host-owned bots and refuse guest bot dispatch with a banner
* Bots as shared units (census, VOWN owner, frozen mirror posed from a new 32-joint frame), BotRiding attached
* Floating carrier as a fourth vehicle kind (STM1 cargo, ride and hitch)
* Garage store, fabricate, repair and recycle as host requests. Parking slot census
* Battery copy at ownership hand-over
* Road completion arming follow, then a GCONTRIB relay. Sign census and mirror
* Catapult launch relay and cargo pod mirror
* dev_build runs for the catapult, jump ramp, chiral bridge, bridges and safe house. PCC refund, ladder pick-up arbitration, world_anim=bits

**Exit criteria**

* Hidden DC seed: the host calls a buddy bot and walks 50 m. The guest census shows the bot placed with p95 under 0.5 m and no bot following the wrong Sam, 0 writes
* Hidden: the guest pulls a loaded carrier 40 m and the host sees it within 0.3 m with case props
* Garage scenarios A to C: unit counts and parking slots equal in both worlds
* Six dev_build structure scenarios pass ADD, mirror, DUR, REM and a reload
* Host road completion: the guest gets the road after the follow, 0 writes

**Risks**

* Bot and carrier unit ids may not match between worlds (carts already differ, 18 vs 17)
* The highway system is not decoded
* The garage store function is not found

### Gaps in M10

#### G75: Buddy bots and delivery bots (DC) are not synced: each world runs its own copy of every saved bot

*Gadgets & bots; major; effort XL; confidence high.*

* **Now:** You guessed right: there is no bot code (only shot_wire.hpp:497 classes a bot hit as npc). A bot the host summons after his save is invisible to her. A saved follow-bot follows HER Sam in her world [inferred], so the same bot follows different players. Riding a bot shows the partner seated in mid-air. Delivery bots on a route keep running and delivering in her sandbox (any writes covered by G01). Her dispatches are thrown away. Bot cargo is duplicated.
* **Approach:** Interim: hide or freeze her copies of host-owned bots and refuse guest dispatch with a banner. Then shared units like vehicles: census DSDeliveryBotGameActorUnit by id and GUID, a VOWN owner (whoever the bot follows), frozen mirrors posed from a new 32-joint bot frame, dispatched bots on her map at 1 Hz, BotRiding attached via PartnerSeatAt, bot cargo through the cargo table.
* **Test:** DC seed (G26): the host calls a bot and walks 50 m. The guest census shows the bot with place p95 under 0.5 m and no bot following the wrong Sam. Her bot is visible to the host. 0 writes.
* **Evidence:** grep DeliveryBot in native/mod: shot_wire.hpp:497 only; docs/character-catalog.md:136, 248; vehicle_share.cpp:54-57; enemy_sync.cpp:60; docs/real-partner-body.md:4281, 4630, 4898
* *Merged from:* EQ-01, EQ-02, EQ-03, EQ-04, CARGO-25, CARGO-26
* **Status (round 44):** Partial: the interim is done and proven; phase 2 is built as far as census, owner and frozen mirrors (docs/coop-session.md "Bots"; bot_share.cpp, bot_rules.hpp + st_bot_rules_tests 85 checks, session.ini `bot_sync` default 1, the scene CAPS bit `kCap2Bots` = 64, caps2 `0x7F`: an older build gets nothing, logged). Interim (her sandbox only): while linked every bot of her world that is out of its hangar is held hidden and asleep (the bot's own SetHidden vt+0x48 and SetSleeping vt+0x50; only the bits not already set, released when the link goes), so no bot of hers follows her Sam; a bot that comes out after her world settled is her own dispatch: REFUSED (held the same way) with ONE line in her game's own info log ("Bot dispatch is on hold in co-op: the bots belong to <host>'s world"; the roadmap's banner: native-UI rule). Phase 2: both games census DSDeliveryBotGameActor (vtable 0x143DC2790) by id and locator GUID; the host sends BOT1 (link channel 6, 5 a second, the nearest 8 out within 1500 m: GUID, id, AI mode, riding mode, dock, owner = the Sam it follows, place, rotation, velocity); her copy is matched by GUID (then the sticky id, then the nearest out copy within 25 m), shown, kept asleep and posed every tick at his (extrapolated) place through the game's actor teleport 0x1422F8D90: a frozen mirror; her copy still in her hangar is placed at his bot and launched with the game's own launch 0x142B93E80 (RE'd this round) first. The place error is logged. Proof: `20261205-052729-two-games-bot-follow` PASS (complete-100; her dev dispatch refused with one info-log line, held a88 0x3; the host's dev call launched his bot, Follow; he walked 51 m, his bot followed; her copy mirrored by GUID at the same place; place error p50 0.06 / p95 0.48 / max 1.00 m over 112 samples; wrong-Sam bots after the hold 0; saves unchanged, 0 game-server writes, the Steam stats guard on) and `20261205-052411-two-games-bot-follow` PASS (her hangar copy launched and mirrored; p95 0.65 m). Open: BotRiding (PartnerSeatAt) and bot cargo through M9's cargo table not built; the 32-joint bot frame not sent (posed by transform only); her bot is not visible to the host (refused instead); the dispatch refusal is hold-on-appear (the terminal / cargo dispatch path is not hooked: cargo she loaded on it stays on her held bot); the release on unlink, an older peer and several bots not run.

#### G76: Floating carriers: deploying, pulling, riding downhill and hitching to vehicles are not synced

*Gadgets & bots; major; effort L; confidence high.*

* **Now:** The carrier (DSHoveringCartEntity / DSCartGameActorUnit) is logged once as 'another parent type' and never sent. The partner pulls or rides nothing, and the cargo on it is invisible. Saved carriers exist in both worlds and her copy can be moved alone. Cart counts already differ (18 vs 17). A hitched carrier is missing from the vehicle copy.
* **Approach:** A fourth vehicle kind in vehicle_share and vehicle_sync: census, VOWN, follower posed at 30 Hz, the collision-off rule, STM1 cargo props, the partner placed relative to it while riding, the hitch state carrying the towing vehicle id. Prove identity matching first (G28).
* **Test:** Two games: the guest deploys and loads a carrier and pulls it 40 m, the host sees it within 0.3 m. Ride down a slope with foot offset under 0.15 m. Tow with the trike for 300 m with p95 under 0.5 m.
* **Evidence:** docs/real-partner-body.md:3049; vehicle_sync.cpp:672-681; docs/enemy-sync.md:143; partner_gear.cpp:175; give_rules.hpp:8-9, 118
* *Merged from:* EQ-05, EQ-06, EQ-07, CARGO-23
* **Status (round 44):** Partial: identity matching, ownership, the owner's frames and the other world's posed copy are built and proven; cargo props, riding and the trike tow are not built (docs/coop-session.md "Floating carriers"; carrier_share.cpp, carrier_rules.hpp + st_carrier_rules_tests 84 checks, session.ini `carrier_sync` default 1, the scene CAPS bit `kCap2Carriers` = 128: an older build gets nothing, logged). Identity (G28 first): both games walk their world's carriers (DSCartGameActor, vtable 0x143D5F5F8; the entity DSHoveringCartEntity 0x143D5FED0: puller +0x77C, chain +0x774) and record each one's home (its first place after the world load); a partner's carrier is ours when the actor id and the home agree within 2 m (17 carriers in both complete-100 worlds, three pairs share one spot: the id decides; an origin home is never matched). Hold: the world whose Sam pulls it (the root of the puller chain is Sam), rides it, or whose shared vehicle tows it (the hitch: the towing vehicle's host id goes in every frame) holds it. Ownership is the VOWN pattern, a host-validated request: the guest's CLAIM is granted unless his own Sam / vehicle holds his copy; her RELEASE 2 s after her hold ends at rest; the host takes every guest-owned carrier back when her frames stop. CAR1 (SVM1 type 53): 15 frames a second while it moves, then 3 at rest once a second (hold, flags, tow id, home, place, rotation, velocity); the other world poses its matched copy every tick with the actor teleport 0x1422F8D90 (extrapolated up to 300 ms), held asleep (only the bit we set; released 3 s after the last frame). The roadmap's 30 Hz follower is this every-tick pose fed at 15 Hz. Proof: `20261205-061726-two-games-carrier-pull` PASS (complete-100; her dev deploy put carrier 0x012011 beside her Sam (a stand-in: her world's saved carrier teleported, since a fresh deploy has no copy in his world); the game's cart attach 0x14265A260 made her Sam its puller; CLAIM granted at epoch 1; the host's copy matched by id + home (0.00 m apart) and mirrored; she walked 47.8 m and the carrier moved 46.5 m in both worlds; place error p50 0.00 / p95 2.29 / max 3.22 m over 198 samples; saves unchanged, 0 game-server writes, the Steam stats guard on). Honest limits: the game's own pull moved it 0.0 m in that run: the attach sets the puller but the drag needs the player's pull state, so the 46.5 m came from 32 dev tow steps (the carrier put 2.5 m behind her whenever over 4 m away), counted apart in the log; the p95 / max are those 2-4 m tow steps, not the 0.3 m the test asked for. Open: STM1 cargo props on a carrier, the partner placed relative to a carrier while riding (and the slope ride), the trike tow run, a drawn copy for a carrier with no match (a fresh deploy: log only), collision-off on the posed copy (no switch on a real carrier: it is held asleep instead), a real pull by the game's own controls.
* **Status (round 45):** Review fix (stale ownership views): the host's take-back on the partner's absence now sends BACK once she is back; her FRAME / RELEASE of a carrier he owns gets BACK with his epoch (once a second); she takes his GRANT / BACK at any epoch and his FRAME unless she owns it at that epoch (his world reload restarts his epochs at 0); her RELEASE is capped at 5 tries. Pure part in carrier_rules.hpp (`GuestOnHost`, `HostOnReleaseMsg`, `HostOnGuestFrame`, `GuestReleaseGiveUp`; st_carrier_rules_tests 109 checks). Proven by `20261205-192138-two-games-carrier-pull` (two-games-carrier-pull step D, the host's dev op `carriers 6 0|1` standing in for his reload / a link drop); a real host reload or a new link session was not run (a `coop_session 1` outage keeps the link session).

#### G80: Auto-paver roads are not shared (a road built by the host is missing for the guest; her devotes are lost)

*World; major; effort L; confidence high.*

* **Now:** Roads are not a story change, so her world keeps bare terrain until a later follow. The shared truck can drive over a road that does not exist in her world. Her paver devotes build only in her sandbox. The devote upload is ungated (G01).
* **Approach:** Phase A: the host watches Stage type 36 completion and arms a follow, with a banner. Phase B: decode the highway manager (0x147C173B0) and relay a GCONTRIB to the host, then set her copy complete with the road effect, never uploaded.
* **Test:** Unfinished-road seed: the host pays, the guest follows, the road is present, 0 writes. ride-truck along it before and after.
* **Evidence:** docs/world-sync.md:569-572, 582; online_gate.cpp:24-39, 207-210
* *Merged from:* WORLD-05, STORY-12
* **Status (round 44):** Partial: phase A done and proven; phase B not built (docs/coop-session.md "Roads and signs"; world_share.cpp census + dev op, coop_session.cpp `RoadMix` / `HostRoadEdge`, road_rules.hpp + st_road_rules_tests 59 checks, session.ini `road_follow` default 1; no new message, no caps bit: the road reaches her through the story follow's own save). The auto-paver is a levelled Stage construction point (type 36; level 1 of 2 for all 52 at story point 13; level 2 = built; cp+0x5ED is the road's wear, not its completion). The host's 1 Hz story probe reads the pavers; the first read of a world is its baseline; the CRC of the pavers seen complete folds into the story key's major part, so a newly completed one arms a NORMAL story follow and the follow save. The guest gets the story follow's existing native info-log lines (the roadmap's banner: native-UI rule). Proof: `20261205-065601-two-games-road-follow` PASS (story-pack 13, the launcher's Local test files; the host's `world_sync 20 0` took paver 2051 from level 1 to 2; his watch armed the follow and the follow save; she followed (verified) and her census then read the host's line, 1 complete; saves unchanged, 0 game-server writes, the Steam stats guard on) and `20261205-064939-two-games-road-follow` PASS. Open: phase B (her devotes relayed to the host as a request, host pays; round 45: built and proven, the user's decision (b), see below), the ride-truck along the road before and after, road_follow=0 not run; a road built in a hidden run reads "worn" at once (no server highway entry).
* **Status (round 45):** Phase B done and proven (the user's decision (b) 2026-12-05: roads work like structures under HOST PAYS; docs/coop-session.md "Roads and signs"; session.ini `road_contrib` default 1, the scene CAPS bit `kCap2Roads` = 4096, caps2 `0x1FFF`). Her paver devote (the terminal commit's AddOwn on a type-36 point, read in world_share's detour) is one spend of G63's ledger: LDG1 kind 5 (`road`) with the paver's id, road id and place, sent until answered, applied once per spend id. The host's game applies it to HIS paver of the same id (road_rules.hpp `DecideDevote`: the same road within 5 m, not built, no level-up running; `ClampDevote`: what it still needs) through the game's own AddOthers (the silent "others contributed" bucket: no stats, likes or telemetry, nothing online) and Status -> QueueLevelUp, then pays it through the ledger (his carried pieces via DeleteBaggage, never below zero, the shortfall logged, his order cargo and hazards never taken; `TrimToApplied`: the excess his paver did not need is not paid). Refused (off, no paver, another road, built, a level-up running, nothing needed, a dev devote on real saves, a fault): nothing applied, nothing debited, the reason in the answer, and ONE native info-log line on her side ("Road contribution not taken by <host>'s world: ..."); an older host (no kCap2Roads): not sent, not paid, the same line. Her paver keeps her devote until the follow. The answer carries his paver's numbers; after her next load her game logs her paver against them (`equal (her paver follows his)`). Pure part: road_rules.hpp (st_road_rules_tests 84 checks) and ledger_rules.hpp (`Kind::road`, the road tail, the answer's reason byte and paver tail, `TrimToApplied`; st_ledger_rules_tests 100 checks). Dev / test ops: `world_sync 20 <id | 0> [material]` on the guest (sandboxed saves; her pieces of that material that fit, taken off her Sam, sent as a dev road spend), `world_sync 21 <n>` (hidden runs, host: refuse her next n devotes), `dev_cargo 11 <material> [n]` (the game's raw material piece), `resource_ledger 3` (the material pieces on Sam). Proof: `20261205-202251-two-games-road-devote` PASS (story-pack 13, the launcher's Local test files; complete-100 has all 52 roads built): both Sams given one metals piece (NameCode 28921446, 200); her devote of 200 metals at auto-paver 2051 (road 165989191, level 1/2); his paver invested 0/0/0/0/0/0 -> 0/0/200/0/0/0 (the game's AddOthers); he paid metals 200 (1 piece deleted, exact match; gone from his Sam 2 s later; his metals 200 -> 0); her resend answered seen before (applied 1, paid once); her next devote refused by the test op: nothing applied or debited, her native line posted; after his story save and her follow load her paver 0/0/200/0/0/0 = his (her refused 200 gone with the load); saves unchanged, 0 game-server writes, the Steam stats guard on in both games. Not run: a real terminal devote through the paver UI (the detour path; the dev op stands in), a devote that completes a road (the level-up and the follow it arms are phase A's, proven), an older host, the shortfall (his stock below hers: unit-tested), crystals in a devote (story-pack Sams carry 0).

#### G82: Garage lifecycle: storing, the stock, fabricate, repair, recycle and the lift are unproven or unsynced

*Vehicles; major; effort M; confidence high.*

* **Now:** A guest summon is relayed. Her store removes the vehicle in her world, but the host applies a guest REM only when she owns it and is within 5 m, so it may come back. Her garage UI can show stock the host never changed. Fabricate, repair and recycle are per world. The garage-store function is not found.
* **Approach:** Find the store counterpart of 0x142D5CB20 and make guest stores a host-validated request. Fabricate, repair and recycle as requests or greyed out. A parking-slot census in the STATE join check.
* **Test:** Mountain Knot garage scenarios A to C: unit counts and parking slots equal in both worlds, no FAULT.
* **Evidence:** docs/real-partner-body.md:3716-3719, 3800-3801, 4076-4077; vehicle_wire.hpp:142-146
* *Merged from:* CRIT-01
* **Status (round 44):** Partial: the census and the guest's store guard are built and proven; the host-validated store request, fabricate and recycle are not built (docs/coop-session.md "Garages and online vehicles"; garage_share.cpp, garage_rules.hpp + st_garage_rules_tests 63 checks, session.ini `garage_sync` / `garage_guard` default 1, the scene CAPS bit `kCap2Garage` = 512: an older build gets nothing, logged). The store counterpart of 0x142D5CB20 is the script export StoreVehicleToParking 0x142D6EEA0 (thunk 0x142D6DC80; mode 0 lowers the lift vehicle: 0x142D421D0, repair + charge 0x142D567B0, unit +0x19C |= 0x10; mode 1 commits the slots 0x142D33260 and moves the cargo 0x142D32560); the parking manager [0x147BF5798] (facility +0x38, mode +0xC8, 9 slots of 0x58 at +0xD0, the menu's copy +0x478, lift unit +0x460); 6 sites byte-checked. Census: both games read the manager and the shared units per kind (and the in-garage bit) at 1 Hz; the host sends PARK (SVM1 type 55) on change and every 30 s; the guest logs `census vs the host: EQUAL|DIFFER` (slots compared when both serve the same facility). Store guard (guest): a store of a vehicle bound to the host's is refused in her sandbox (the export returns 0) with ONE native info-log line ("Garage storing is on hold in co-op: this vehicle belongs to <host>'s world"); her own vehicles store as before. Proof: `20261205-073817-two-games-garage` PASS (complete-100: 6/6 byte checks; census EQUAL at 22 units, then EQUAL again at 23 after her trike summon, both dumps 23 bound; her store test refused the shared trike with the native line, his passed; saves unchanged, 0 game-server writes, the Steam stats guard on). Open: the host-validated store request is blocked (the host's game has no path that stores into a garage he is not using); fabricate / repair / recycle not located as separate paths (repair and charge are inside the store); the guard on the real garage menu is unproven (hidden runs cannot drive it; proven through `garage 3`); the slot compare inside a garage not run (the start is outdoors: facility -1); the "greyed out" garage UI: skipped (native-UI rule).

#### G77: Cargo catapult launches and landed pods (category 15) exist only in the launcher's world

*Gadgets & bots; minor; effort L; confidence medium.*

* **Now:** The catapult structure is shared. The shell flight and the landed pod (category 15, excluded from SyncedCategory) are not. A guest launch sends sandbox cargo the host never gets.
* **Approach:** Refuse guest launches with cargo until the cargo table exists. Flight drawn as a prop along the owner's frames. Mirror the landed pod as a W1 construction point (offline bit) with host-owned contents.
* **Test:** dev_build 12: the host fires, and the guest sees the flight and a pod at the landing site.
* **Evidence:** world_rules.hpp:30, 34, 41-53; docs/debug-actions.md:2232
* *Merged from:* EQ-08, CARGO-24, WORLD-ENVIRONMENT-M2
* **Status (round 44):** Partial: the pod mirror and her pods kept local are built, not proven with a real launch (docs/coop-session.md "Structure leftovers"; world_share.cpp `GuestPodsTick` and the pods' ADD path, world_rules.hpp `GuestPodIsHers` + st_world_leftover_tests, session.ini `world_pods` default 1, the scene CAPS bit `kCap2WorldPods` = 2048). The host's landed pods (type 37) are a tracked type: ADD, an empty copy in her world (the contents stay his). Her own pods stay in her world (never sent; one native info-log line); her GBUILD of a pod type is refused by the rules. Found (`20261205-185138-world-pod-probe-solo`): an empty dev-built pod is removed by the game at once (the removal bits within 0.1 s, gone within 2 s), so `dev_build 37` is never ADDed; the run `20261205-185411-two-games-world-structures` checks that nothing is sent. Not built: refusing her launch itself (her pod stays hers instead), the flight drawn as a prop, the contents as host-owned cargo in M9's table. Not run: a real launch (a hidden run cannot drive the catapult UI).
* **Status (round 45):** Review fix: `GuestPodsTick` took a pod as hers by elimination (not bound, not mirror-pending, not local), but her binding set is not complete (a digest binds only the buckets that differed), so the host's pods in equal buckets of her copied world would have been taken as hers (a false native info-log line, the id kept out of her buckets: endless re-requests). Now hers only with positive evidence (world_rules.hpp `GuestPodWho`, st_world_leftover_tests 60 checks): her enqueue's pod branch saw the id (`g_pods_launched`), or it was first seen after this world's first snapshot and was not in the world-load census; never a world-load pod (the copied save), never one bound / mirror-pending / judged his before, never one whose hid was in his digest / ADD / REM or whose bucket equals his last SUM's; not judged on a census the binding predates. Proof: `20261205-194726-two-games-world-structures` PASS (173 steps; her world-load count line, 'hers kept local 0'; saves unchanged, 0 game-server writes, the Steam stats guard on). The complete-100 seed has no Player pods (0 in her census; the net census's 2 pods are other players' online ones), so the equal-bucket case with real host pods is unit-tested only; a real launch is still not run.

#### G78: Catapult, jump ramp, chiral bridge, 30 m and 45 m bridges and the safe house are shared by category rule only and never built in a run

*Gadgets & bots; minor; effort S; confidence high.*

* **Now:** Probably mirrored like the proven types, but placement, printers, bridge extend, chiral bridge runtime state and jump-ramp launches with shared vehicles (airborne follower, ride kept) are unproven.
* **Approach:** dev_build runs per type and one real PCC UI build each for the DC types. A jump-ramp vehicle run. Probe DSChiralBridgeComponent state.
* **Test:** two-games-world-build-{catapult,jumpramp,chiralbridge,bridge30,bridge45,safehouse}: ADD, mirror, DUR, REM, reload, 0 writes. Jump ramp with a passenger: p95 under 1 m and the ride is not ended.
* **Evidence:** world_rules.hpp:31, 41-50, 80-83; docs/world-sync.md:578-581
* *Merged from:* EQ-09, EQ-10, EQ-11, WORLD-22
* **Status (round 44):** Partial: the dev_build runs pass for all six types in one scenario, `two-games-world-structures` (`20261205-185411` PASS, complete-100, the launcher's Local test files): catapult, jump ramp, chiral bridge, bridge 30 m, bridge 45 m and safe house each ADD, mirrored by the host's id ('loaded'), equal counts, level 1 -> STATE, DUR (the catapult 359975 -> 596 s in her world), REM manual (the dismantle animation in hers); saves unchanged, 0 game-server writes, the Steam stats guard on. Not run: reload per type, the PCC UI build of each, the jump-ramp vehicle run (p95, ride kept), the chiral bridge state probe.

#### G79: Structure-sync leftovers: no refund for refused builds, one print at a time, ladder pick-up arbitration, evictions and decay unproven, contributor names

*Gadgets & bots; minor; effort M; confidence high.*

* **Now:** A refused GBUILD loses her PCC item, though a refund path now exists via CreateAndAddBaggageToPlayer. A partner's print blocks your own hologram for about 18 s. An unknown removal path near her body can remove the host's ladder. A double pick-up gives two items. REM evicted and decay have never run. The contributor list (+0x228) is not synced.
* **Approach:** Refund on refusal through dev_tools' add path. Mirror without the printer queue. Pick-up evidence detour plus host arbitration. Eviction and decay runs. Contributor entry in W2 STATE.
* **Test:** Refused GBUILD: PCC count unchanged. Simultaneous ladder pick-up: one item total. two-games-world-evict and -decay pass.
* **Evidence:** docs/world-sync.md:28, 519, 573-603; dev_tools.cpp:85; give_rules.hpp:81-82
* *Merged from:* EQ-22, EQ-23, WORLD-ENVIRONMENT-M3, UI-12, PS-23 (contributor part)
* **Status (round 44):** Partial (docs/coop-session.md "Structure leftovers"; world_share.cpp `ToolsTick`, `GuestRefund`, `PickGainTick`, `GiveBackGain`; world_rules.hpp `FindGone`, `FindNew`, `RefundFor`, `BothPickedUp`, `PartnerPrinter` + st_world_leftover_tests 52 checks; session.ini `world_partner_printer`, `world_refund`, `world_pickup_one`, all default 1). Refund: her refused build's tool (the PCC, ladder or anchor piece missing since the snapshot before it) goes back to HER Sam, once per request id; the run proved the REJ path and the once-only step with a dev build (no tool taken), not a real PCC refund. Printer: without the queue her structure starts its build-up but stays at level 0 in his world (`20261205-081623`), so the queue stays the default; with it her shelter reached level 1 in 26 s. Pick-up: both at once = she gives back the piece her game gave (one item in all); built, not run. Decay: DUR 0 reached her, the removal-bits stand-in (`dev_build_remove 0 2`) was classed decay and REM decay removed her copy (`20261205-185411` PASS); durability 0 alone did not make the game remove it within 40 s (`20261205-184246`). Contributors: log lines only; a UI row is skipped (native-UI rule). Not run: eviction, the simultaneous pick-up, a real PCC refund. With guest_kit=0 the host's PCC ledger debit is not credited back (needs the user's choice).

#### G81: Signs (the game's player-to-player messages) are not shared

*World; minor; effort M; confidence high.*

* **Now:** Signs stay in the placer's world. Possibly already dropped on the guest via RegisterNew, which is unproven.
* **Approach:** Gate check run first. Then decode the sign list (callers of 0x142D4C4B0 and the 0x5E handler) and apply the W1 census, mirror and GSIGN pattern.
* **Test:** two-games-sign-gate: 0 writes. two-games-sign-share: both worlds show both signs, kept after a reload.
* **Evidence:** docs/world-sync.md:91-98, 557-562; world_rules.hpp:295-303
* *Merged from:* WORLD-06, UI-30
* **Status (round 44):** Partial: the sign list is decoded and censused read only; the mirror and GSIGN are not built (docs/coop-session.md "Roads and signs"). The online sign manager [0x147C12F10] (+0x28 count, +0x30 DSNetSignboard* array, vtable 0x143EDCF50; +8 place, +0x74 kind: 0 own, 1 online, 2 others' from the save; +0x80 type), byte-checked (group signs = 256). `[world] sign census: N signs (own W, online O, saved S), crc ...` at each world load, new link session, every 10 minutes and on `world_sync 19`; the CRC covers the own and saved signs on a 1 m grid with their type. Proof: in `20261205-065601-two-games-road-follow` both games read crc 0x512B9440 (own 1, saved 9; the online signs differ per game, as expected). Blocked: `two-games-sign-gate` and `two-games-sign-share` need a sign placed, and the create call 0x1434660F0 takes the sign menu's resource objects: no programmatic placement found yet (the 0x5E pad path is not decoded). Her sign uploads are covered by the existing guest OTGC drop (every write dropped on the guest), not proven with a sign.

#### G83: A shared vehicle's battery is not copied between worlds

*Vehicles; minor; effort M; confidence high.*

* **Now:** Each world drains or charges its own battery. On hand-over the vehicle may be empty or full when it should not be, or stop in one world only. The battery write and notify exist only in the dev repair.
* **Approach:** Apply the owner's battery (+0x898 plus CallBatteryNotify) at each VOWN grant and at 1 Hz while parked.
* **Test:** The host drains the truck to 20% and the guest takes it: her readout shows 20%. She charges, and the host reads her value.
* **Evidence:** vehicle_share.cpp:60, 310, 3064-3065, 3171-3173; docs/real-partner-body.md:3891-3899
* *Merged from:* EQ-12
* **Status (round 44):** Done for the host-to-guest direction and proven; her charge was refused on the host by default in round 44 (round 45: it reaches his world, the user's decision; see below) (docs/coop-session.md "Vehicle battery"; vehicle_battery.cpp, vehicle_battery_rules.hpp + st_vehicle_battery_rules_tests 47 checks, session.ini `vehicle_battery_sync` default 1, the scene CAPS bit `kCap2VehicleBattery` = 256: an older build gets nothing, logged). Offsets verified in Ghidra: entity +0x898 is the battery object (+0x08 current f32, +0x0C max f32, +0x48 flags bit 0 = notify pending); the notify is 0x142F5A260 (byte-checked with the race reset's full-charge site 0x142D6EE21 that writes the same fields). VBT1 (SVM1 type 54): the VOWN owner sends the battery of its shared vehicles within 600 m (nearest 16) once a second, and once at each ownership change (the old owner sends: the host at his grant, the guest at her handback); the other world writes the same fraction of its own maximum and calls the game's notify, only when it differs by more than 0.5 %, and only when its VOWN view agrees (an older epoch is dropped; our own echo is ignored). Round 44 applied the guest's battery in his world only downwards (a rise from her log only unless `vehicle_battery_guest_charge=1`); superseded in round 45 (the user decided on 2026-12-05 that charging reaches the host's world). Proof: `20261205-061927-two-games-vehicle-battery` PASS (complete-100; the host's dev op drained truck 0x020005 from 100 % to 20.0 % (4500 -> 900 / 4500, the game's notify); his 1 Hz VBT1 took her copy 100 % -> 20.0 %; she got on, his grant at epoch 1 sent the handoff (20.0 %, hers already); she read 20.1 % as its owner; saves unchanged, 0 game-server writes, the Steam stats guard on) and `20261205-060936-two-games-vehicle-battery` (the same, all steps but the last read's too-tight range). Open: her charge read on the host ("She charges, and the host reads her value") is built as unit-tested rules only (her drop applies on the host; in the run her 20.1 % was within the 0.5 % tolerance, so nothing was written) (round 45: her charge is proven, see below); the unit's stored battery (unit+0x154) read 0.000 for the truck in both runs: the live object is what is copied, the stored value is not written.
* **Status (round 45):** The user decided (2026-12-05): the battery belongs to the vehicle and the host's world is authoritative, but charging is free (generators), so her charge reaches his world; not a HOST PAYS item. `vehicle_battery_guest_charge` now defaults to 1 (0 is the opt-out: her rise log only; the launcher writes neither). Her rise is applied only from the VOWN owner at the agreed epoch, only for his shared vehicles, never above his maximum, and once per change (the host's `GuestMemo` per vehicle and epoch: the same value again is `charge_done`, never written twice); st_vehicle_battery_rules_tests 61 checks. Proof: `20261205-195623-two-games-vehicle-battery` PASS (the round-44 steps, then D: she owned truck 0x020005 at epoch 1, her dev op charged it in HER sandbox 20.1 % -> 60.0 %; his world applied it once, `(her charge, once)`, 20.1 % -> 60.0 %; both games read 60.0 % (2701.0 / 4500); his status `her charge applied 1 (again skipped 0, refused 0)`; saves unchanged, 0 game-server writes, the Steam stats guard on). The test's "She charges, and the host reads her value" is met (with the dev op standing in for a generator charge). Open: a charge by the game's own path while she drives, her handback after a real drive.

#### G84: Long-trip leftovers: driving out of streaming range, persistence across a real save and reload, native lamps and sounds

*Vehicles; minor; effort M; confidence high.*

* **Now:** A vehicle out of the other world's range has no actor there and teleports back on return. No run proved a parked place survives a real host save and reload. Lamps and engine sound come from the STA1 mirror (vehicle_real_native=0).
* **Approach:** A 2 km drive-away scenario, a forced host save, a guest follow, then compare the persisted entry. Decide on vehicle_real_native after a screenshot run.
* **Test:** The guest parks 2 km away, the host saves and reloads, the guest follows: the unit is within 0.5 m in both worlds, one unit per id.
* **Evidence:** docs/real-partner-body.md:4029-4034, 4070-4084, 4609-4620
* *Merged from:* CRIT-02
* **Status (round 44):** Not built, not run: a 2 km drive-away plus a forced host save, reload and her follow does not fit one 360 s hidden run (docs/coop-session.md "Garages and online vehicles"). The pieces exist: `vshare::SetPlaceOverride` keeps her far place for a host vehicle out of his streaming range (23.23), `save_guard 1` forces a host save in hidden runs, and the garage census (G82) compares the unit counts per kind after a follow. Open: the long-trip scenario (split into a drive-away run and a save / follow run, or a longer timeout: needs the user's choice), vehicle_real_native stays 0.
* **Status (round 45):** Built, not proven. The user decided (2026-12-05) on a longer hidden-run limit instead of a split run: a scenario's `timeout` may be 30..1200 s (default 360) and the game's lifetime cap follows it (`testenv_core.hpp` `RunLifetimeSeconds` / `StepsSeconds`; supervisor, Start-TestRun.ps1, Run-Batch.ps1, Start-TestSession.ps1, Test-TextureExtract.ps1; Run-Batch and Start-TestRun pass `-TimeoutSec` only when given; st_testenv_tests). New test-only pieces: `vehicle_drive 22 <x> <y>` (the long trip: hops of the game's vehicle teleport onto the static ground, following the terrain, the truck's life kept whole; hidden runs with the save redirect) and `vehicle_share 10` (one unit per id within 0.5 m: the guest against the host's table, the host against his own mark from before his save; `vwire::CompareById` / `TripPick`, st_vehicle_wire_tests 929 checks). Scenario `two-games-long-trip` (complete-100, Local test ini, `timeout 900`): 2 km trip, forced host save, his reload, her follow, per-id compare in both worlds. Runs: `20261205-205155` FAIL (the straight hops crossed a 700 m ridge and the game ruined the truck), `20261205-205941` FAIL (the terrain follower swung around a steep waypoint for 300 s; it did prove the new cap: steps limit 855 s, lifetime 900 s, steps ran to 357 s). Fixed after it (a bearing must bring the truck a quarter hop nearer), not rerun (two runs this round). Both: saves unchanged, 0 game-server writes, Steam stats guard on. Open: a passing run of two-games-long-trip (the save / reload / follow / per-id part has not run), the guest-parks-far case, vehicle_real_native stays 0.
* **Status (round 45, M11 carry-over):** Proven: `20261205-224132-two-games-long-trip` PASS (complete-100, Local test ini, `timeout 1200`, 83 steps in 353 s): the host's truck went 2069 m (to 0.9 m of (-370, 2170), the Incinerator West of Lake Knot City) in 105 hops / 243 s, its persisted entry at the far place, forced save, his reload, her follow, per-id EQUAL in both worlds (his 17 / 17 within 0.15 m, hers 18 / 18 within 0.00 m), the truck at the far place in both dumps; saves unchanged, 0 game-server writes, Steam stats guard on. Root causes fixed: a hop more than 8 m down ruined the truck at once (the game's fall damage; 38-45 m drops in runs 205155 / 213728), so `vwire::TripChoose` never drops more than 8 m (hops of 60 / 45 / 30 / 15 / 8 m); the level placement on slopes made it slide 20-55 m back and swing around steep waypoints, so it now weighs the landing's own slope (four probe rays) and tilts the truck to the ground; detours had crossed bt209's keep-out (its field went live), so no hop goes deeper into a 300 m keep-out (BT fields, Terrorist Camp Northwest); 15 hops without 5 m nearer end a trip (stalled). The route: a solo survey (`long-trip-survey`, `vehicle_drive 23`: the static ground every 20 m on five 1.2 km squares, run `20261205-215809`) and a gentle path on it (west of bt209, over the pass, the lowland, the valley to the incinerator: route 1, 76 via points, `vehicle_drive 25 1`; a via not reached in 6 hops is skipped). The per-id compare now leaves out the units his save does not write (the game's writer 0x142F7CF20 asks 0x142F70020, which drops an unowned world vehicle more than 150 m from the player: six at Mountain Knot City were gone after his reload in run 221303) and logs its whole line. st_vehicle_wire_tests 996 checks. Runs this round: 221303 / 222306 / 223049 / 223509 FAIL (the compare, the extra area-100 trike, a stall on steep vias, a cut log line), each fixed. Open: the guest-parks-far case (she drives away, he saves), vehicle_real_native stays 0.

#### G85: Other players' online vehicles are dropped from both worlds while vehicle sync is on

*Vehicles; minor; effort M; confidence medium.*

* **Now:** Requests with flag 0x800 are dropped on both games. Neither player finds other porters' abandoned trucks. No one is told.
* **Approach:** The host admits its own online vehicles and announces them with ADD. The guest mirrors by id and keeps dropping her own. Until then, a note in the co-op docs and the launcher.
* **Test:** Online seed with Net vehicles: the host count is unchanged, the guest mirrors each at 0.0 m, no duplicates.
* **Evidence:** docs/real-partner-body.md:3729-3730 (23.5, D2-3)
* *Merged from:* CRIT-03
* **Status (round 44):** Built and proven for the save's online vehicles; a runtime online request on the host is built but none came in a run (docs/coop-session.md "Garages and online vehicles"; vehicle_share.cpp, vehicle_wire.cpp `Gate::admit_online`, garage_rules.hpp `AdmitOnline` / `EntryOnline` + st_garage_rules_tests and st_vehicle_wire_tests, session.ini `vehicle_online_share` default 1, the scene CAPS bit `kCap2OnlineVehicles` = 1024 sent by the guest). The host's enqueue admits flag-0x800 requests while no partner is known or the partner takes them (an older guest: dropped as before, logged); his diff announces each with ADD tagged `ONLINE (another player's)`; the guest mirrors it by id as LOCAL in her sandbox and keeps dropping her own. Proof: `20261205-073315-two-games-garage` (failed later at a scenario step, since fixed): the host announced the save's 9 online trucks and she mirrored all 9 (her census DIFFER truck 10 -> EQUAL truck 16, no duplicates); `20261205-073817-two-games-garage` PASS: 22 / 23 units in use and bound in both worlds, her gate dropped 2 of her own online requests, host admitted 0. Open: a runtime 0x800 request admitted on the host (none in the runs), the online seed with Net vehicles at 0.0 m, an older-peer run; online vehicles the host admitted before the partner was known are mirrored as LOCAL only by a new build (an old one ignores them, logged).
* **Status (round 45):** The review was right: round 44's G85 proof was a false pass. Its wait matched the start-up line `admitted (no partner known yet)`. Its counters read admitted 0: `Gate::admit_online` never ran. The save's 9 online trucks came through the save load and the exact-id mirror, which existed before round 44 (round 44 only tagged them `ONLINE` in the log lines). Fixes:
  * The admission line is logged on each change of `garagerules::AdmissionState`, so `admitted (the guest mirrors them)` follows her CAPS.
  * The game makes no runtime online request in a hidden run: the producers `0x1434B3C20` / `0x1434B4660` place other players' vehicles from server data. A new dev op, `garage 4 [kind] [m]` (host; dev tools and redirected saves only), shapes the game's own spawn request like those producers' at the host's enqueue (`OnlineShapedFlags`: `0xC0A`, category 2) before the gate decides.
  * two-games-garage waits for the post-CAPS line and has a new step D.

  Proof: `20261205-193424-two-games-garage` PASS (64 steps). In step D the flags went `0x0004 -> 0x0C0E`, then `ADMITTED (online admitted 1)`, then `ADD truck 0x020000 (our spawn, entry, ONLINE (another player's))`. The guest logged `ADD from the host: ... mirrored as LOCAL` and an exact-id mirror OK (a complete truck 0.01 m from his spot). The status lines read admitted 1 / mirrored >= 1. Saves unchanged, 0 writes, Steam stats guard on. `st_garage_rules_tests` 72 checks.

  Open: a request made by the game itself (needs a server-fed online session). The host's admitted dev unit has no actor (state 0, life -1000), because the request has no online handle; his world holds an unbuilt unit while her mirror is a complete truck. The online seed with Net vehicles. An older-peer run.

## M11: Enemy combat correctness

Size **XL**. Needs: M4, M3.

**Goal.** Fights with MULEs, Demens and MULE trucks stay synced through mission spawns, pauses, saves and deaths, and the guest's non-lethal toolkit works for real.

**Why now.** The core enemy sync is shipped but rests on test triggers. Real strand and bola, melee, rams, Demens camps, mid-session spawns and pauses have never run, and actor-id keying can bind a mirror to the wrong MULE.

**Deliverables**

* Per-GUID IDTAB in the open world, a print recompute on census changes, host-only enemies logged and drawn (puppet or marker)
* Demens camp runs of the hit, camp and shots scenarios
* Real strand and bola relay, and the cause of the 22 s untie
* Melee, tackle, vehicle-ram and thrown-cargo hit capture
* Pause-aware ownership (the stop state on the pose), ownership kept across a host save
* Stealth: R1 proven, then levers K1/F1/C1 off by default if you agree. Sensor-pole POLE relay. Aural stimuli
* Hit feedback on her screen. Replay noise suppressed. Muzzle flash
* MULE truck rams, exits and player-boarded MULE trucks
* Carried-MULE state on the enemy wire
* Corpse and necrosis P5 (if lethal is chosen)

**Exit criteria**

* Hidden: dev_enemies on the host only after sync is on: no mirror binds a differing GUID
* Hidden at terrorist-camp-nw: sync on, non-lethal HIT applied, Demens rounds replayed, ownership handed over and back, 0 writes
* two-games-enemy-restrain-real: the host's MULE is tied 60 s or more by her real strand and by a dev_give bola
* The guest owns a camp and opens the map for 10 s: ownership kept, no reset
* A host MULE truck rams the guest: hit relayed

**Risks**

* Actor-id pools may collide often
* The bola's restraint is not its damage message (enemy-sync.md:1057)
* Stealth defaults were set by your explicit request

### Gaps in M11

#### G87: The all-or-nothing enemy fingerprint gate and actor-id keyed mirrors break with mission spawns and reinforcements

*Combat & bosses; major; effort L; confidence medium.*

* **Now:** Host-only mission enemies present at world start switch ALL enemy sync off. Once sync is on the print is never recomputed, so enemies spawned mid-session (order ambushes, reinforcements, dev_enemies trucks) are never mirrored, or bind by actor id to an unrelated enemy in her world (no per-actor GUID check). Reinforcements are per world. Sections already use an id map.
* **Approach:** A per-GUID IDTAB (or the section IDMP map) in the open world. Bind only on a GUID match and log host-only ids, drawn as a puppet or marker. Recompute on census changes. Suppress the guest's reinforcement calls while synced.
* **Test:** Hidden: dev_enemies on the host only after sync is on: no binding with a differing GUID. A host order with spawns: matched GUIDs stay mirrored.
* **Evidence:** enemy_sync.cpp:5121-5167; enemy_rules.hpp:599-607, 622-679; enemy_census.cpp:795-876; docs/enemy-sync.md:143-148
* *Merged from:* ENEMY-01, COMBAT-REMAINING-M1, COMBAT-14
* **Status (round 45):** Built; the open-world binding proven, the mid-session spawn path proven only by a test fake. A per-GUID id table (docs/enemy-sync.md 34; docs/coop-session.md "Enemies: the per-GUID id table"): the host's census keeps every enemy's {actor id, GUID} pair (`ecensus::IdGuids`) and sends it as IDMP (SCB1 type 13) at the link start, on each census change and every 30 s; the guest judges each id (`erules::Idtab`: bind / host only / moved / collide / dup) and binds a mirror ONLY on the same GUID in both worlds (`LocalActor` returns nothing for any other id; a mirror whose verdict changes is released at once; each refused id logged once). Once her table is complete she adopts the host's print in her beacon and SCB1 headers, so his FingerprintGate needs no change, and her gate is `IdtabGuestGate` (no sync before the table). Recomputed on census changes (the enemy walk's ids hashed each tick: a change brings the census forward to 300 ms; QPC 4-5 ms). Host-only ids are logged only (no marker or puppet: the native-UI rule). Her reinforcement calls are refused while her sync is on in the open world (MinHook detours on `RequestMuleReinforce` 0x142B2DCE0 / `RequestReinforceForEachRoute` 0x142B2EB70, 2/2 byte checks via the exports' registration LEAs; a failed check: the guard off with a log line). Scene CAPS `kCap2EnemyIdtab` = 8192 (caps2 0x3FFF; an older peer: nothing sent, logged, the old gate); session.ini `enemy_idtab`, `enemy_reinforce_guard` (default 1); debug action `enemy_sync 10`. Pure part: `st_enemy_rules_tests` 1163 checks (TestIdtab), `st_scene_rules_tests` 737. Proof: `20261205-231448-two-games-enemy-demens` and `20261205-231931-two-games-enemy-demens` PASS: table #1 150 pairs in 4 packets, hers bound 150 / host only 0 / moved 0 / collide 0, adopted, sync on with the idtab text, 13 mirrors bound by GUID; a test GUID differing for one mirror's id (`enemy_sync 10 1 -1`): released at once and refused (`ANOTHER GUID: the id alone would have bound the wrong enemy`), cleared: bound again; `dev_enemies 1` on the host only after sync on: `frozen mirrors 13: every one the same GUID in both worlds`, nolog `NOT the same GUID` held; the reinforce guard's dev check refused; saves unchanged, 0 game-server writes, the Steam stats guard on. Open: `dev_enemies 1` keeps every id and GUID (ResetAndResurrect), so a really new host enemy after sync and a host order with spawns were not run (the fake and the unit tests stand in); `moved` ids are refused, not translated; no real reinforcement call came in a synced run; sections keep the equal-print gate.
* **Status (round 45, review fix):** Fixed and re-proven. `esync::Gate().guids` is each game's OWN world print again (bt_sync KILL / `ProcessKills` `world_equal`, bt_void VOID2, odradek_sync scans: the world key, incl. the host's gates on his real save); the adopted host print is a separate `GateView::key_guids` used only by enemy sync's beacon / SCB1 headers and enemy_combat / enemy_phit (HIT, RES, OUT, PLACE, PHIT). Adoption hardened (`enemy_rules.hpp`, unit-tested): `IdtabBoundEnough` (>= 1 pair and 50 % of the host's and of her pairs bound, kept down to 25 %) and `IdtabHostMoved` (his SEH1 beacon now carries his world load counter in bytes 16..19; once his counter, or from an older host his print, differs from the one she adopted in her current world, the adoption is dropped and refused until her own world changes). Debug `enemy_sync 10 3 <1|0>` (hidden runs, a test of the moved world). Proof: `20261206-024901-two-games-enemy-demens` PASS (new leg G87 G: dropped, sync off, re-adopted, 13 mirrors same GUID), `20261206-025116-two-games-bt-kill` PASS (KILL both ways, `world 55AD7620 / here 55AD7620`); `st_enemy_rules_tests` 1465 checks; ctest 95/95. Open: the real late-follow path ran only through the fake; with the world key back to her own print, BT / VOID2 / Odradek relays between worlds whose enemy prints differ are refused again as before G87.

#### G88: Demens (terrorist) camps have never run with enemy sync

*Combat & bosses; major; effort S; confidence high.*

* **Now:** Their lethal rounds replayed on her can kill her in the open world (G31). Hits, outcomes, ownership and fire replay are unverified for them.
* **Approach:** Run the hit, camp and shots scenarios at terrorist-camp-nw and fix what differs.
* **Test:** Sync on, non-lethal HIT applied, rounds replayed, ownership round trip, 0 writes.
* **Evidence:** docs/enemy-sync.md:1089; tools/testenv/places.txt:27-28; config.hpp:298
* *Merged from:* COMBAT-REMAINING-M2
* **Status (round 45):** Done and proven (no Demens-specific code change was needed). `two-games-enemy-demens` at terrorist-camp-nw, runs `20261205-231448` and `20261205-231931` PASS: sync on (150 enemies, the Demens camp's 13 mirrored, 5 seated in V3 trucks); the host's non-lethal test HIT 0x47 on Demens 02066 applied (stamina 1500 -> 1346.2; her HITRES applied; lethal refused 0); his Demens' rounds replayed in her game (n=134 / n=109 by the last status, muzzle all); ownership round trip: camp cp 04000 forced to her (8 of 13 members, epoch 1) and forced back (all 8, OWNACK); saves unchanged, 0 game-server writes, the Steam stats guard on. Open: the replayed Demens rounds hit her Sam (kept 61-76 a run; she was invulnerable by dev_god): in the open world they can hurt her (G31); `enemy_hits_lethal` / `boss_hits_lethal` / the stealth levers stay at their defaults (the user's choice).
* **Status (round 45, review fix):** In `two-games-enemy-demens` the rounds checks (`[shots] enemy sent` / `enemy replayed`) matched lines from 15-17 s before his rifle leg (the camp fires from the HIT legs on): they are `waitnew` now. After each forced ownership change her line is a `waitnew` right after the action, then his. Run `20261206-031024-two-games-enemy-demens` PASS (123 steps; the G87 legs pass too).

#### G90: Corpses, necrosis and incineration are per world

*Combat & bosses; major; effort L; confidence medium.*

* **Now:** Her owned-camp kill leaves a corpse in her world and a fainted MULE on the host. The host's kill hides her mirror. A host carrying a corpse shows nothing. A host necrosis voidout reaches her as a blast only. A gazer RESET cancels her pending corpse voidout. Corpses matter only once open-world lethal is on.
* **Approach:** P5: the host decides every death, a corpse state on the wire (lying pose), carried corpse drawn on the partner (G51 path), incineration and necrosis relayed as events, never a crater on the guest.
* **Test:** Demens camp: host kill shows a corpse on the guest. Guest-owned kill shows dead on the host. Necrosis on the host gives VB only, 0 writes.
* **Evidence:** enemy_sync.cpp:3576-3580, 4450-4462; enemy_rules.hpp:634-639; docs/enemy-sync.md:225, 1577-1578, 4008-4015
* *Merged from:* ENEMY-03, CARGO-07
* **Status (round 45):** Partly done (docs/enemy-sync.md 35). The host decides every death: his 2 Hz walk sends each dead enemy's state as CORPSE (SCB1 type 14, the scene CAPS bit `kCap2EnemyCorpse` = 16384, caps2 `0x7FFF`; lying, carried (his entity's parent chain reaches his Sam), hidden, unloaded, gone, alive again; where it lies). Her mirror stays a corpse lying where his lies, posed with his SEP1 lying frame (kept on her side), frozen again lying when she comes back (re-entry of a corpse this game hid), hidden while he carries it (never a standing corpse), released hidden once his is hidden, unloaded or gone. Incineration and voidouts reach her as `gone`; his corpse's necrosis voidout reaches her as the blast only (bt_void VB; craters dropped): never a crater on the guest. Her lethal rounds on the enemies she owns are dropped before her game applies them while lethal rounds are refused (`enemy_owned_lethal_guard=1`): her world makes no corpse of its own. Pure part: enemy_rules.hpp `HostCorpseState`, `CorpseLease`, `CorpseEntry`, `CorpseNewer`, `OwnedLethalDrop`, `CarryOutcome(.., lethal)` (st_enemy_rules_tests), enemy_wire `EncodeCorpses` / `DecodeCorpses` (st_enemy_wire_tests). session.ini `enemy_corpses` (default 1); debug `enemy_sync 11`. Proof: `20261205-235925-two-games-enemy-corpse` PASS (Demens camp: the host's kill of 02066 lies on her mirror at the same place, frozen again lying after she went 398 m away and back, carried / lying / gone by test states, alive again after his revive; saves unchanged, 0 game-server writes, the Steam stats guard on). Not done: the carried body drawn on his partner body (G51's bag path), a real carry, a real incineration or necrosis of a host corpse, her owned-camp drop in a run, and the lethal-on parts (her kill showing dead on the host; the outcome setter's k 3 carry, built behind `enemy_hits_lethal=1`) wait for the user's choice on enemy_hits_lethal. The screenshots do not show the corpse clearly (the logs are the proof).
* **Status (round 45, review fix):** The proof's re-entry `kept lying` check was a whole-log `waitlog` that matched the first kill's line, before she left. Each corpse entry is now numbered and its first act line after that entry ends `(corpse entry #n)` (enemy_sync.cpp, log only); the scenario checks no entry happened before she leaves (`nolog`), then waits for `frozen again lying ... (corpse entry #1)` and `kept lying (the host's ...) (corpse entry #1)`. Run `20261206-030400-two-games-enemy-corpse` PASS (saves unchanged, 0 game-server writes, the Steam stats guard on).
* **Status (round 47, M13 D1):** The lethal-on parts are done and proven (the user decided 2026-12-06: `enemy_hits_lethal=1` by default). Her kill of an enemy SHE owns: her SEN1 says dead and the host keeps it until the return (`erules::HerDeadSticky`, enemy_sync.cpp `g_her_dead`: her newest frame alone lost it when her copy unloaded first, run `20261206-100320`: `her kill kept: her newest frame no longer says dead (state 0x12)`); at the return his copy gets the outcome setter's k 3 and reads back dead, his OUTCOME says dead, and his corpse walk sends it lying. Her corpse is mirrored again only once his copy is dead too (`erules::HerCorpseRefused`: a MULE corpse need not carry the entity dead bit, run `20261206-100745` mirrored her corpse 60 ms before his OUTCOME dead), then it is his corpse: kept lying where his lies, frozen again lying on her return. The guest's `enemy_hit` now applies on an enemy she owns (hidden runs). Proof: `two-games-enemy-own-lethal`, run `20261206-101234` PASS (MULE camp SW of Lake Knot City: her six 0x01 test hits killed 02029 in her world, `dead on her side (her kill #1 ...)`, the forced back, `outcome carried: her dead -> dead here (k 3)`, `readback: k 3 -> now dead`, `OUTCOME 02029 none -> dead (state 3; cause host)`, `corpse id=02029 on the host: new -> lying`, her `mirror entry ... mirrored as his corpse`, after a 463 m trip `frozen again lying ... (corpse entry #1)`; no HIT of hers applied on the host, no second kill or carry, no revive; saves unchanged, 0 game-server writes, the Steam stats guard on). The opt-out: `two-games-enemy-own-lethal-off`, run `20261206-101527` PASS (`enemy_hits_lethal=0`: her lethal hits on her owned MULE dropped by `enemy_owned_lethal_guard`, nothing carried). Still not done: the carried body drawn, a real carry, incineration or necrosis of a host corpse.

#### G91: Real strand and bola tie-ups on mirrors are unproven; tied MULEs get up after about 22 s

*Combat & bosses; major; effort M; confidence high.*

* **Now:** Only the test action ran. The relay and the weapon-41 fallback exist, but the bola's restraint is not its damage message (0x102 as damage never restrains), so whether a real bola produces a HIT at all is unknown. The untie at about 22 s is unexplained.
* **Approach:** Real-input strand and a dev_give bola with logging. Fix the bytes. Mirror the untie authoritatively from the host, or re-apply.
* **Test:** two-games-enemy-restrain-real: the host MULE is tied 60 s or more by her real strand and by her bola, with native evidence.
* **Evidence:** docs/enemy-sync.md:1049-1057, 1658-1694, 1744-1755, 2324-2350; enemy_rules.hpp:1511-1526
* *Merged from:* ENEMY-10, EQ-17, EQ-14 (relay part)
* **Status (round 45):** Partly done (docs/enemy-sync.md 36.1-36.3, 36.6). The untie is explained: the game's own restraint-gauge decay (`DSMuleDamageComponent` +0x1F8 gauge / +0x1E8 maximum; the decay at 0x142B25E94 runs on a full gauge only when the type's byte +0x6D4 is set, at [+0x20C] x factor; the camp's MULEs: flag 1, rate 16.000, a full gauge lasts about 21 s). The owner now keeps a tie his game applied for the partner: the gauge filled once (the strand's own fill) and kept full for `enemy_tie_keep` s (session.ini, default 60, 0 = the game's decay; 3/3 byte checks, raise-only SEH-guarded writes), then the game's decay. A bola HIT (attack 0x102 within 60 m) is now fallback evidence for her restrain watch (`BolaFallback`); `enemy_restrain <id> 3` sends a synthetic bola HIT through the capture path. Pure part: `TieKeep`, `ClampTieKeep`, `TieGaugeOk`, `BolaFallback` (st_enemy_rules_tests 1347 checks). Proof: `20261206-003427-two-games-enemy-restrain-real` PASS: her synthetic bola tie on host-owned 02029, his readback restrained, the gauge 972.4 -> 1000.0 (decay flag 1), `t=60 s: still restrained` (118 top-ups), her OUTCOME still restrained after 60 s, the keep over after 60.5 s, untied in the game 0, faults 0; saves unchanged, 0 game-server writes, the Steam stats guard on. `20261206-003015` (FAIL only on optional real-input steps): her equipment wheel showed the tools page, the dev_given Bola Gun Lv2 (1/1 arrived) never came to her hands. Open: a real strand (the virtual pad cannot drive it) and a real bola shot reaching OnHit are still not seen; whether the 60 s keep beyond the game's own decay should be the default needs the user's choice.

#### G92: Guest melee, tackles, vehicle rams and thrown cargo on mirrors are untested

*Combat & bosses; major; effort S; confidence medium.*

* **Now:** Her pad melee was proven only on the puppet Higgs. A ram on a frozen mirror may do nothing or apply twice.
* **Approach:** Scenario steps for pad-X melee, a roadster ram at 30 km/h and a thrown case. Fix what is dropped.
* **Test:** two-games-enemy-hit extended: HIT sent and applied, OUTCOME faint, no local damage on her copy.
* **Evidence:** docs/enemy-sync.md:1082-1084, 1571-1572, 6169-6191
* *Merged from:* COMBAT-12
* **Status (round 45):** Built and proven for melee; rams and thrown cargo by their capture rules only (docs/enemy-sync.md 37.1). Her hits are classed (enemy_rules.hpp `HitSourceOf`, `MeleeAttack` (round 45 included 0x15E as her "pad X Push": wrong, see review fix 2), `RamAttack`, `CargoAttack`; logs and a status line), a case whose attacker is the case itself counts as hers within 40 m of her Sam (`ThrownOurs`; before, dropped), and a ram sends ONE HIT per mirror per 800 ms (`RamDedupe`); st_enemy_rules_tests. Proof: `20261206-010709-two-games-enemy-melee` PASS: her real pad X at 0.8 m from a mirror captured as melee (`her hit on mirror 02029 (OnHit, depth 0; melee): attack 0x15E`), sent and applied on the host, her copy's health and stamina unchanged at 1000; the capture rules on 0x117 (melee), 0x106 (cargo) and 0x157 sent twice (one refused as lethal with the native line, the second `the same ram`); saves unchanged, 0 game-server writes, the Steam stats guard on. Not run: a real roadster ram and a real thrown case. Rams (0x157 / 0x158) are lethal by their entries and refused by the default `enemy_hits_lethal=0`: whether a ram may knock a MULE out needs the user's choice.
* **Status (round 45, review fix):** The proof above overstated the pad X leg: its whole-log `until` ended at once on the capture test's `HIT sent ... 0x117 ... (melee)`, so no X was pressed, and the OnHit 0x15E line was the push her Sam made when put 0.8 m from the mirror. The step is an `untilnew` now. Run `20261206-030559-two-games-enemy-melee` PASS: one real X press sent `0x117 kind sphere/job (melee)` through OnHit (`her hit on mirror 02029 (OnHit, depth 0; melee): attack 0x117 serial 0x243`), her copy still 1000 / 1000. `two-games-enemy-attacks`: its `tgt melee face 64` check is a `waitnew` right after `enemy_tgt 8` (not rerun; the action logs that line itself).
* **Status (round 45, review fix 2: the push):** "Her pad X at a mirror is the Push 0x15E" was wrong, and so were `MeleeAttack` incl. 0x15E and the 010709 proof line above. 0x15E with her Sam the attacker is her body against the mirror (one long-lived context, serial 0x5; it fires the frame she is placed 0.8 m into it, before any press, and every frame she stands there); her pad X lands as 0x117 with a new serial per punch (`010032` already sent 10 real 0x117 punches from 20 presses; its FAIL was the 4-line OnHit log spent on the snap's pushes). Every push was sent as a HIT and shoved the host's MULE (16 in 010709). Fixed: `MeleeAttack` without 0x15E; new pure rule `erules::PushRelayed` (`kPushWithPunchMs` 250 ms): her push is dropped at the detour (never a HIT; `[enemy] her body contact on mirror X ... dropped here, not a HIT`, first 3) unless a punch of hers was captured on the same mirror in the last 250 ms; counted in the status line (`her pushes 0x15E: body contact dropped n, with a punch n`); st_enemy_rules_tests. No RE was needed: the punch does land on a frozen mirror. The scenario now proves a press (no pad X / contact / 0x15E HIT before it; `untilnew` on a melee HIT with part >= 0; the detour's 0x117 line as `waitnew`; the host's `HIT applied ... 0x117 ... part [0-9]+`). Run `20261206-032042-two-games-enemy-melee` PASS (127 steps): 3 contact lines at the snap and nothing sent; one press, `her hit on mirror 02029 (OnHit, depth 0; melee): attack 0x117 serial 0x243` 210 ms later, applied on the host with one same-frame push; `body contact dropped 220, with a punch 15` (one push HIT after dedupe); saves unchanged, 0 game-server writes, Steam stats guard on.
* **Status (round 45, review 2):** The 250 ms punch window let one body-contact push (the same serial-0x5 contact) through per punch: `032042`'s HIT #5 0x15E was applied on the host. Now every push of hers is dropped (`PushRelayed` and `kPushWithPunchMs` removed; the scenario has `nolog` on any 0x15E HIT sent or applied). G87: adoption is also refused while his beacon's world counter differs from hers (`erules::IdtabWorldsDiffer`; the same counter, coop::WorldReady), so a reload of his before her first adoption or during a too-few-bound spell no longer lets her stale world adopt his print (the pin rule alone missed it).

#### G94: No co-op pause policy: menus, the map or a pause over 3 s hand fights back; ownership breaks on host saves and two camps

*Combat & bosses; major; effort M; confidence medium.*

* **Now:** The host's pause freezes every mirror, Cliff and the puppet on her screen. Her map or menu over 3 s hands an owned camp back. A host save resets ownership (rare: the game refuses saves near camps). Two camps at once and a link loss mid-fight are untested. F9 does not pause the game.
* **Approach:** Send the stop state in the pose. Ownership keeps its owner while that state is fresh. Optional 'pause both' via the cutscene pause mirror. Keep ownership across a save. Visible hold banners.
* **Test:** The guest owns a camp and opens the map for 10 s: owner kept. Host pause with pause-both on: 'paused by host', then resume.
* **Evidence:** docs/enemy-sync.md:1557-1583; docs/real-partner-body.md 43.2, 10.5
* *Merged from:* UI-17, SESS-30, COMBAT-15
* **Status (round 45):** Partly done (docs/enemy-sync.md 38.1, 38.2). The stop state is in the pose: PauseMenu, the cuff map (HandcuffDevice) or SystemPause sets `kPoseStopped` (0x40) on her live poses, or a 2 Hz keepalive while her Sam sleeps in a menu (`wire::StopState` / `StopFresh`, fresh 1.5 s); her body is not removed while it is fresh. On the host, while her stop is fresh and at most `enemy_pause_keep_s` old (session.ini, default 120, 0..600; 0 the old rules), her camps stay hers (`CampIn::paused`: no take, no silence / range / unrealized / proximity back; only her refusal, a forced back or an ack timeout end it), her place is held and the follower guard waits. The visible hold banners became ONE native info-log line per stop on the game that waits ("Co-op: your partner paused: the fight near her waits" / "Co-op: the host paused: the enemies near you wait"; `nativeui::Post`; a custom banner is skipped under the native-UI rule). Pure part: `PauseKeeps`, `HoldGuestPlace`, `PauseGuardHide`, `PauseNoticeDue`, `PauseNoticeText`, `CampDecide` with `paused` (st_enemy_rules_tests 1410 checks), `kPoseStopped` / `StopState` / `StopFresh` (st_net_tests). Debug `enemy_sync 13`. Proof: `20261206-015208-two-games-enemy-pause` PASS: the guest owns cp 04004 (n=10) and opens the map for 17.9 s: `pause keep on`, the native line on the host's screen, `kept by the guest ...: her game is stopped (the pause keep)`, guest-owned n=10 after 10 s, `pause keep over after 19.3 s: her game runs again`, no back. Not built: ownership across a host save (the reset stays: no run can reach it, the game refuses saves near camps, and it needs an unfreeze / re-freeze with two thinking copies); 'pause both' (needs the user's choice; no key). Not run: the keepalive (her Sam stayed awake in the map), the host's pause notice on her screen, the 120 s cap, two camps at once, a link loss mid-fight.

#### G99: MULE trucks: rams on the guest, MULE exits, player-stolen MULE trucks, chases

*Vehicles; major; effort L; confidence high.*

* **Now:** Only MULE-driven host trucks are shared (V3). Rams never reach her. Chase redirect bits are off. A MULE getting out and a player in a MULE truck are not built. The follow ends past 300 m.
* **Approach:** Relay truck contacts through the partner_tackle vehicle-hit path. A boarded MULE truck becomes a shared vehicle (VOWN). Build the MULE exit as a seat verdict. Chase redirect after a gate.
* **Test:** A host MULE truck rams the guest: the hit is relayed. The guest drives a parked MULE truck and the host sees it.
* **Evidence:** docs/enemy-sync.md:2342-2345, 2667-2722; config.hpp:417-427
* *Merged from:* COMBAT-13
* **Status (round 45):** Mostly done (docs/enemy-sync.md 39). Rams: on the guest a truck the host's MULE drives (her V3 follower) hits her Sam through the vehicle hits' direct path (VehicleTackle 0x157, amount 100, only her Sam; `trules::NpcTruckDrives`, `PathForRam`; session.ini `enemy_truck_rams`, default 1), and each hit is reported to the host (STH1 crash 2, only to a host whose scene CAPS say `kCap2TruckRam` 0x40000, caps2 `0x7FFFF`; an older host: not sent, logged once); log only on her side (the knock-down is the game's own feedback). MULE exits as a seat verdict: a seated mirror whose host place stands clear of her truck with no occupant record for 1 s counts as out though his ride fields still name the truck (`V3GotOut`: they stayed set 10+ s in run 021328 while the MULEs shot at her), the exit keeps it hidden until clear (`LeaseVerdict::seat_exit`, at most 3 s), and a follower lag over 5 m keeps it seated within 30 m (`SeatLagKeeps`). Her drive of a parked MULE truck needed no change (the hold ends for a player; VOWN owner guest; kept shared after). Pure part: st_tackle_rules_tests 221, st_enemy_rules_tests 1447, st_scene_rules_tests. Proof: `20261206-022239-two-games-truck-ram` PASS: two real rams (22.9 km/h 1000 -> 881, 29.4 km/h 845 -> 726) and a forced one, each `the partner's game reports (#n, ram #n) our MULE truck 0x02000F` on the host; four MULEs `got out of V3 truck 0x02000F on the host`, shown at his frames, 0 'in a vehicle' releases; `20261206-022105-two-games-truck-board` PASS: she drove 0x020010 (owner guest), his follower attached (over the follow mean 0.022 max 0.257 m), detached at her exit, kept shared on both. Saves unchanged, 0 game-server writes, Steam stats guard on. Not built: the chase redirect (enemy_target_redirect bit 16) stays off by default (no gate run with it); a ram while she drives or rides; a lethal ram (the game's 10000 above 30 km/h; needs the user's choice).
* **Status (round 45, review fix):** The forced ram's checks matched ram #1's lines (whole-log `waitlog`). The guest's check now needs the forced call's own `seen by the test (one call)` line and the host's report is a `waitnew` from there. Run `20261206-030758-two-games-truck-ram` PASS: a real ram #1 (21.1 km/h), the forced #2 and the host's `the partner's game reports (#2, ram #2)`.

#### G89: The guest's lethal rounds are silently refused in the open world

*Combat & bosses; minor; effort S; confidence high.*

* **Now:** Near host-owned enemies her lethal rounds do nothing (one log line only). They are allowed in sections. Non-lethal works.
* **Approach:** Your decision on enemy_hits_lethal (it needs G90). Meanwhile, an in-game notice, or converting a lethal hit to a non-lethal stagger.
* **Test:** Lethal-on variant at a Demens camp: OUTCOME dead, a corpse on the host, 0 writes.
* **Evidence:** config.hpp:319-331; enemy_combat.cpp:1519-1522; dist/release-notes-0.48.0.md
* *Merged from:* ENEMY-02
* **Status (round 45):** Done for the default (docs/enemy-sync.md 35.2). `enemy_hits_lethal` stays 0 (the user's choice). The first refused lethal round of a session posts ONE native info-log line, "Co-op: lethal rounds have no effect on enemies here (non-lethal weapons work)" (`nativeui::Post`; the same line for her dropped lethal rounds on enemies she owns). Opt-in `enemy_hits_lethal_stagger=1` (default 0; needs the user's choice): her lethal round goes as the non-lethal rifle's 0x47 with no damage (a stagger; its line "Co-op: lethal rounds only stagger enemies here"). Pure part: `LethalPolicy`, `LethalNoticeDue`, `LethalNoticeText` (st_enemy_rules_tests). Proof: `20261205-235925-two-games-enemy-corpse` PASS (her lethal test HIT refused, the line posted once, not again on the second). Not run: the stagger opt-in, and the lethal-on variant (an opt-in run with `enemy_hits_lethal=1`, which waits for the user's choice).
* **Status (round 47, M13 D1):** Decided by the user (2026-12-06): she can kill every enemy, `enemy_hits_lethal=1` and `boss_hits_lethal=1` are the defaults (config.hpp); her kills count as the host's, in his save. Her lethal HIT on a host-owned enemy is applied until his OUTCOME dead (`two-games-enemy-corpse`, run `20261206-085122` PASS). Her kill of an enemy SHE owns is carried to the host as dead at its return (`erules::CarryOutcome` k 3; G90 below): `two-games-enemy-own-lethal`, run `20261206-101234` PASS. The refusal, the one native line and the stagger are now opt-outs that act only with `enemy_hits_lethal=0`: `two-games-enemy-own-lethal-off`, run `20261206-101527` PASS (`enemy_hits_lethal=0`: her 10 lethal test hits on her owned MULE all dropped by `enemy_owned_lethal_guard`, the native line posted once, nothing dead, nothing carried). Not run: the stagger opt-in (unit-tested); a real weapon kill (no hidden-run op equips a lethal weapon on her; her pad rifle in the complete-100 seed is the non-lethal one).

#### G93: MULE melee relay gaps (push 0x15E, ElectricZone 0x17B, grabs, tackle 0x171, spears)

*Combat & bosses; minor; effort M; confidence high.*

* **Now:** The baton works (her health 1000 to 988 in a run). Kick and push are relayed but were never exercised. Her push, the electric rod and grabs are not relayed. The tackle path is unproven. Mode 1 logs 0 but hurts.
* **Approach:** Add the attack-select and grab sites. Relay a grab as a 'held' escape. Fix the mode 1 reading. Spears go with G101.
* **Test:** enemy-attacks extended with forced ids: '[phit] relayed' for each and her state changes.
* **Evidence:** docs/enemy-sync.md:3879-3916; config.hpp:386-392
* *Merged from:* ENEMY-08
* **Status (round 45):** Done except spears (G101) and real-field proof (docs/enemy-sync.md 37.2). The relay carries a MULE's push 0x15E, the ElectricZone 0x17B (with a MULE attacker id) and grabs (PHIT kind 4: a held escape, MulePush 0x170 on her real Sam; the host's grab detour is in by default) to a guest whose scene CAPS says `kCap2EnemyMelee` (0x10000, caps2 `0x1FFFF`; an older guest gets none, logged once); session.ini `enemy_melee_more` (default 1). The mode 1 reading: her `PHIT applied` line gives her health before / after and `dealt`, and names the message's -1 amount (resolved by the game). Pure part: enemy_phit_rules.hpp, enemy_wire (st_enemy_phit_rules_tests, st_enemy_wire_tests, st_scene_rules_tests). Proof: `20261206-010709-two-games-enemy-melee` PASS, forced strikes through the relay's send path (`enemy_tgt 14 9 <attack | 0>`): 0x16D 1000 -> 988.1 (hurt), 0x15E, 0x17B, a grab (`grab relayed`, 0x170 1000 -> 994.0 hurt) and the tackle 0x171, each applied on her Sam; `20261206-011034-two-games-enemy-attacks` PASS with the grab detour on. Not seen: a real grab, push or ElectricZone in the field.

#### G95: Stealth and detection are per player: stealth-breaking levers, sensor poles, alert zones, cargo sensing, smoke and noise

*Combat & bosses; minor; effort M; confidence medium.*

* **Now:** K1, F1, C1 and R2 are on by default but act only on single takes, which only the debug action starts (automatic hand-over is whole-camp). R1 is on and unproven. Poles and alert zones ping only the local Sam, so she walks through host-owned pole fields unseen. Whole-camp ownership covers camps near her. The partner stimulus is visual only: no aural cue and no smoke occlusion.
* **Approach:** Prove R1, then turn the levers off by default if you agree. A POLE relay to the host's camp alert. Aural stimuli for her shots and steps. Smoke via G101.
* **Test:** BEHIND setup: no turn within 10 s. The guest with cargo crosses poles: the host's camp alert rises.
* **Evidence:** config.hpp:395-425; enemy_sync.cpp:4249-4286; docs/enemy-sync.md:27, 1127-1129, 2557-2589
* *Merged from:* ENEMY-07, ENEMY-06, EQ-25, WORLD-14, CARGO-ORDERS-M05, EQ-19 (occlusion)
* **Status (round 45):** Partly done (docs/enemy-sync.md 38.3). The POLE relay is built on her CP's phase: when her world alerts (Caution or above) a camp whose members are all her frozen mirrors of the host's, within 150 m of her Sam, her game sends SCB1 type 15 ALERT (at most one per camp per 10 s) to a host whose scene CAPS carry `kCap2EnemyAlert` (0x20000, caps2 `0x3FFFF`; an older host gets none, logged once). The host raises his own calm, realized members to Caution, never higher (RisePhase: escalation only). session.ini `enemy_camp_alert` (default 1); debug `enemy_sync 13 1 [phase]` (hidden runs, guest: a TEST ALERT). The sensor pole itself is not reverse engineered (its strings have no code xrefs): any sensing of her by that camp's machinery is relayed. Pure part: `AlertBlock`, `AlertRaiseTo`, `AlertRaises` (st_enemy_rules_tests), ALERT encode / decode (st_enemy_wire_tests 660 checks), `kCap2EnemyAlert` (st_scene_rules_tests 738). Proof: `20261206-015208-two-games-enemy-pause` PASS: her TEST ALERT for cp 04004 (phase 3): `raised 10 to caution`, `id=02029 phase 0 -> 3`. Not proven: a real alert from her world, a real pole crossing with cargo. Not built: R1's proof (it needs a BEHIND run); the levers' defaults stay as they are (needs the user's choice); aural stimuli (no perception lever found; a stimulus on her agent was ignored in section 12); smoke (M12 G101).

#### G97: The guest gets no hit feedback on mirrors (no hit marker, pain voice or stagger); only the nearest 6 are posed

*Combat & bosses; minor; effort M; confidence high.*

* **Now:** Shooting a mirror feels like shooting a statue until the OUTCOME arrives.
* **Approach:** On HITRES, play a local stagger with zero damage and the HUD marker. Raise the posed count when bandwidth allows.
* **Test:** '[enemy] hit feedback played' and a still showing the stagger.
* **Evidence:** docs/enemy-sync.md:1084-1088; config.hpp:285-295
* *Merged from:* COMBAT-11
* **Status (round 45):** Partly done (docs/enemy-sync.md 37.3). On HITRES her game logs `[enemy] hit feedback played` (`FeedbackDue`, one per mirror per second; session.ini `enemy_hit_feedback`, default 1), and the mirror she hit within 5 s gets a 500 m lead in the host's pose ranking (`HitPoseBoost`), so his MULE's own native hit reaction reaches her screen on its frames first. Proof: `20261206-010709-two-games-enemy-melee` PASS (`hit feedback played ... this mirror posed here`; played 4, posed 4). Not built: a local zero-damage stagger on her copy (it would fight the posed frames) and the native HUD hit marker (no native marker call found yet); no custom marker (skipped, native-UI rule). The posed count stays 6 (the boost instead of more bandwidth).

#### G98: Bullet replay leftovers: replay noise alerts her MULEs, rounds stop on frozen mirrors, no muzzle flash, cargo and BT hits unproven

*Combat & bosses; minor; effort S; confidence high.*

* **Now:** Correction: weapon 92 was fixed in round 21 (wide attack ids). About 1 in 10 MULE rounds stops on a mirror. shots_bt_drop=0 has never run.
* **Approach:** Exclude mirrors from the ray, suppress replay AI noise, spawn a muzzle effect, run the BT-drop and cargo steps.
* **Test:** two-games-shots plus a cargo piece and a gazer in range.
* **Evidence:** shot_wire.hpp:43-56; shot_sync.cpp:1176-1178, 1565; docs/enemy-sync.md:436-447, 548-552, 851-853
* *Merged from:* COMBAT-18
* **Status (round 45):** Partly done (docs/enemy-sync.md 38.4). The replay AI noise is dropped: a detour on the bullet's post-hit update 0x1429440B0 clears the impact-noise flag +0x460 (the type-3 noise call at 0x142944424) on our replays' bullets only (`shots_replay_noise=0`, the default; 1 keeps it; 2 byte checks). It installs in both games (`[shots] replay noise: dropped (... byte checks 2/2 ok)`, run `20261206-015208-two-games-enemy-pause`). `two-games-shots` step E now checks the install line and, optionally, the drop count; it was not run this round, so no drop has been counted in a run. Not built: excluding mirrors from the ray (needs the ray filter's RE); a new muzzle effect (the replay counts `muzzle n` already; only the visual is unproven). Not run: the BT-drop and cargo steps (they need a gazer and a cargo setup).

#### G100: Knocked-out or tied MULEs carried as cargo are not drawn or shared

*Combat & bosses; minor; effort M; confidence medium.*

* **Now:** The host carries a MULE while her mirror stays put. Her carry stays in her world.
* **Approach:** A 'carried by host' state on the enemy frames: hide the mirror and place it at the drop. Refuse her pick-up of host-owned mirrors.
* **Test:** The host restrains and lifts a MULE: the mirror is hidden and then placed at the drop.
* **Evidence:** cargo_rules.hpp:46-71; docs/enemy-sync.md 14.7
* *Merged from:* CARGO-08
* **Status (round 45):** Built; proven by test states (docs/enemy-sync.md 36.4, 36.6). The host's 2 Hz walk tracks each knocked-out, asleep or tied MULE (lying / carried by his Sam (the parent chain) / unloaded / gone) and sends the changes as CORPSE entries flagged `kCorpseDown` (16) to a partner that takes them (scene CAPS `kCap2EnemyCarry` = 32768, caps2 `0xFFFF`). Her mirror is hidden (kept frozen) while his Sam carries it and shown at the drop, where his frames place it. Her pick-up of a host-owned frozen mirror is refused (hidden again) with ONE native info-log line per session. session.ini `enemy_carry` (default 1); debug `enemy_sync 12`. Pure part: `HostDownCarryState`, `HostDownTrack`, `DownCarryLease`, `HerPickUpGuard` (st_enemy_rules_tests), `kCorpseDown` (st_enemy_wire_tests 629 checks), `kCap2EnemyCarry` (st_scene_rules_tests 738). Proof: `20261206-003427-two-games-enemy-restrain-real` PASS: the tied 02029 reported carried by a test state: her mirror `hidden here while the host's Sam carries it (restrained there; kept frozen)`, put down: `shown again at the drop`; her status hides 1, shown again 1. Open: a real host carry (next to a tied MULE the game offered only "Kick"; likely a knocked-out MULE is needed), her pick-up refusal never triggered (her mirror is never down in her game), and her carry of MULEs she owns is not covered.

#### G96: Single-MULE take anomalies (walk-away to a fixed spot near 1650, 1092; slow notice from behind)

*Combat & bosses; polish; effort M; confidence high.*

* **Now:** Only on debug-forced single takes. Automatic whole-camp takes fought correctly in 4 of 4 runs.
* **Approach:** Probe the DSMuleCPPositionHolder. Copy the host's goal on a take.
* **Test:** Round-25 scenario: 0 of 6 walk-aways.
* **Evidence:** docs/enemy-sync.md:2530-2555, 2582-2584
* *Merged from:* ENEMY-09
* **Status (round 45):** Not done (docs/enemy-sync.md 36.5). RE only: `DSMuleCPPositionHolder` is in the type table (near 0x144C16420); its code entries (0x142B311E0, 0x1419208E0) are not functions in the Ghidra database and no use by the take path was found. No goal copy on a take was built; no run.

## M12: Projectiles, held gadgets and BTs

Size **L**. Needs: M11.

**Goal.** Grenades, launchers, bola ropes, sticky shots, hematic and smoke grenades are seen on both screens, and BT encounters can be shared: host BTs sense the guest, scripted BT scenes and open-world catchers are visible and helpable.

**Why now.** Combat from Episode 3 is grenade- and BT-heavy, and today the partner sees nothing fly and cannot help in a catcher fight. The catcher work is also the stepping stone for the boss milestone.

**Deliverables**

* P3b throwable replay (THROW frames from the DSThrowable spawn, damage-less copy) for grenades, launchers, bola, sticky gun, smoke, hematic and decoy
* Damage-less replay of a smoke throwable on the host side, so the host's AI vision is occluded
* Held-item fallback props, maser gun classification
* Gazer stimulus for the partner body (B2)
* Host-only scripted BT fields drawn as markers or mirrors, plus a banner
* Catcher pairing (PairCatchers) and a puppet for one-sided catchers

**Exit criteria**

* two-games-grenades: lethal, electric and hematic grenades visible on the other screen. An electric grenade stuns a host MULE. A hematic kill is gone in both worlds
* bt-field-mknot-s: the guest alone in gazers, the host's gazers notice the partner, toast and hunt on both
* boss-probe-catcher run, then a two-game pair: her relayed hits lower the host catcher's life, 0 writes

**Risks**

* One spawn path for all throwables may not exist
* Gazer detection may not accept a second position

### Gaps in M12

#### G101: Throwables and projectiles are invisible on the other screen (grenades, launchers, bola rope, sticky gun, smoke, hematic grenades, decoys, thrown cargo, MULE spears)

*Combat & bosses; major; effort L; confidence high.*

* **Now:** Only bullets are replayed. Effects cross only through HITs on mirrors and bt_kill=2 (gazers die with no visible cause). Smoke and decoys work only in the thrower's world. The host's MULEs see her through her smoke.
* **Approach:** P3b: hook the DSThrowable / GrenadeEjector / bola rope / sticky bullet spawn and send THROW {type, origin, velocity, fuse}. Replay a damage-less copy (cutscene grenade props exist). Area damage only in the owner's world. A real smoke throwable on the host for her throws.
* **Test:** two-games-grenades: arcs and explosions visible, an electric grenade stuns a host MULE, a hematic kill is gone in both worlds, smoke breaks 'engaging her'.
* **Evidence:** docs/enemy-sync.md:89-90, 223, 436-440, 770, 1083; partner_gear.cpp:108-111, 857, 1659; give_rules.hpp:54-74; config.hpp:278-280
* *Merged from:* WEAPON-01, EQ-18, EQ-14 (visual), EQ-15, EQ-19 (visual), GADGETS-BOTS-M02, BT-04
* **Status (round 46):** Partly done (docs/coop-session.md "Throws"). One byte-checked MinHook detour on DSThrowable's MsgEntityInit handler 0x14292CB20 (it also sees DSJavelin, a MULE's spear) notes each throwable; the game thread reads its class, the weapon id +0x430, the ammo byte +0x431 and the thrower +0x358. This game's Sam's throws and, in the world that runs them, its enemies' spears and grenades go as THR1 samples (channel 6, 52 B, every 100 ms in flight, then an end) to a partner whose scene CAPS carries `kCap2Throw` (0x80000, caps2 `0xFFFFF`; an older peer gets none, logged). The receiver draws each as a collision-off cutscene prop of its model (w_grenade, w_blood_grenade, w_electric_grenade, w_smoke_grenade, w_multi_rod; a stand-in for EX grenades, shells and enemy grenades) along the streamed arc, hidden at its end (`ended (burst)`); nothing is created there that can hurt: area damage stays in the thrower's world. Her grenade's blast on a host MULE's mirror is named hers by the HIT capture's throw rule (her newest throw within 15 s and 30 m) and goes through the existing HIT relay. session.ini `throw_sync` (default 1); debug `throw_sync 0 | 1 <kind> | 2`, capture test `enemy_hit_send <attack> -4`. Pure part: throw_rules.hpp (st_throw_rules_tests), `kCap2Throw` (st_scene_rules_tests). Proof: `20261206-040844-two-games-grenades` PASS and `20261206-041413-two-games-grenades` PASS (final build): test arcs drawn both ways (109 placements, 3.17 m apex, burst), her electric grenade's blast 0x11 applied on the host's MULE 02029 through the relay (stamina 1000 -> 423.1, state 1 -> 2; NOT hers before any throw), a real MULE DSJavelin seen on the host, sent and drawn on the guest as w_multi_rod. Not built: the burst's explosion effect on the receiver (RE leads only: MsgTriggerProjectileExplosion -> 0x1435FA650, the ExplosionResource), a real smoke throwable on the host for her smoke, the bola rope, sticky bullets, rockets, DSShell shells and thrown cargo in flight. Not proven: a real grenade thrown from the pad, a hematic kill in both worlds, smoke breaking 'engaging her'. A lethal grenade blast (0x0D, damage 2000) is refused by the default enemy_hits_lethal=0 (needs the user's choice). The screenshots do not clearly show the small props (the logs prove the placements).
* **Status (round 46, M12 review):** four review findings fixed. (1) throw_sync: a throw prop the game destroyed (a world load, her death reload) is now dropped before it is hidden or placed (PollProps runs before DrawTick, and HideProp checks holo::SpawnAlive), so no SetVisible reaches a freed entity. (2) two-games-grenades: the smoke-prop step matched any end of the throw (a stray space in its regex); it now needs the prop shown or the end line saying its prop was drawn. (3) bt_catlink: `catcher_link 1` and the host taking her kind-4 test hits now need a hidden run or the dev tools on redirected saves, never a real save. (4) bt_catlink: her "already retreated" list is keyed by record key and component and cleared on a load, so a later bring that reuses the keys 0E001.. pairs again. Confirming runs: see docs/hidden-testing.md.

#### G104: Scripted BT encounters in missions exist only on the host

*Combat & bosses; major; effort XL; confidence medium.*

* **Now:** The follow brings the area but not the mission, so mission-only fields and scripted reveals exist on the host only, and keyed fields have no match on her side. Which Prologue and Episode 1-3 fields are mission-only is unverified.
* **Approach:** Short term: show host-only gazers as marker or mirror copies plus a banner. Long term: relay scene activation facts.
* **Test:** Story points 10 and 11: the host plays the first BT encounter, both censused, markers drawn on the guest.
* **Evidence:** docs/coop-session.md:406-416, 514-516; docs/enemy-sync.md:3927; map-catalogue.md row M
* *Merged from:* BT-02
* **Status (round 46):** Partial: the short term is built, the host-only path proven with a test entry only (docs/coop-session.md "BTs that sense the partner", docs/enemy-sync.md 26.8; bt_sense.cpp, bt_sense_rules.hpp + st_bt_sense_rules_tests 122 checks, session.ini `bt_sense` / `bt_sense_marker` default 1, the scene CAPS bit `kCap2BtSense` = 0x100000, kCap2Known `0x1FFFFF`: the BTS1 hello's u16 is full; an older build gets nothing). The host sends HGZ (BTS1 type 17, 32 + 24 B per gazer, at most 8) once a second while any: his live gazers within 60 m of her body (field, locator, place, "senses her", his own NEAR, realized), then one end message. Her game compares each with its own census by field + locator: live in her world too, or host only. Host-only gazers start an episode: ONE line in her game's own info log ("BTs in <host>'s world near you, not in yours: route D"; the roadmap's banner: native-UI rule) and, on a host_save=1 guest with `bt_sense_marker=1`, ONE of her game's own user markers (the map's route pins, as the ping: dev_tools' byte-checked add / remove, a route letter none of hers uses, never sent as a ping) on the nearest one, moved at 10 m, removed 5 s after the last host-only gazer, on a load, link loss, a save of hers or the session's end; never on the host or a real-save guest (user markers are saved). Proof: `20261206-051339-two-games-bt-sense` PASS (step D, the host's test entry `bt_sense 1 20`, loc 7E570001 20 m north of her): `NOT in your world (host only)`, host-only episode #1, her marker D0 placed on it, both info-log lines, no ping sent either way, removed 15.1 s after it was placed (the test's 10 s plus the 5 s hold), the episode ended; saves unchanged, 0 game-server writes, the Steam stats guard on. Not proven: a real mission-only field (story points 10 / 11 not run: not cheap this round). Not built: mirror copies of host-only gazers in her world (spawning a gazer is not reverse engineered: the marker stands in), the long-term relay of scene activation facts.

#### G105: Open-world catcher fights after a capture are not shared

*Combat & bosses; major; effort L; confidence medium.*

* **Now:** The partner gets edges and a marker (class sent as 0). They cannot help. Her grab ends in an annihilation in her world. Pairing is designed only.
* **Approach:** S3 link-kind catcher and Quad profiles, PairCatchers, a puppet for one-sided cases, never a guest write (G01).
* **Test:** boss-probe-catcher, then a two-game pair: her hits lower the host catcher's life, 0 writes.
* **Evidence:** r35-catchers.md:9, 125-159, 208; docs/enemy-sync.md:4189, 5019ff; config.hpp:580
* *Merged from:* BT-03
* **Status (round 46):** Partial: the link is built and proven with test hits; the puppet is not built (docs/coop-session.md "Catcher fights after a capture", docs/enemy-sync.md 26.9; bt_catlink.cpp, bt_catlink_rules.hpp + st_bt_catlink_rules_tests 138 checks; session.ini `catcher_link` default 0, opt-in; the scene CAPS bit `kCap2CatcherLink` = 0x200000, kCap2Known `0x3FFFFF`). The host takes her relayed hits on his catchers (BHT1 class catcher_base / quad, kBhtMeasured): applied once per seq, gated (live record, not dismissed, 10 a second, capped to min(25, max / 4)), floor 1 (0.01 with boss_hits_lethal=1), read back, the result back to her. Her side (host_save=1 only): PairCatchers / KeepPairs by class and place (60 m, one to one, sticky), her paired catcher's life follows his, her hits measured in a byte-checked detour on the apply 0x142A68DA0 and relayed, and her paired catcher retreats once through the game's single-target DsNotify 0x3DC0213F when his is gone or the link drops. She never writes to the game server (G01). Proof: `20261206-052553-boss-probe-catcher` PASS (3 Quads, record type 1, life 100 / 100); `20261206-054245-two-games-catcher-link` PASS (three Quads paired, three relayed measured test hits 100 -> 85 on the host's 0E001 applied once each, her follow to 85, the single-target retreat: dismiss 1 on hers, GONE on both; saves unchanged, 0 game-server writes, the Steam stats guard on). Not proven: a real hit of hers through the detour (no blood weapon hit in a hidden run); the automatic retreat when his catcher ends. Not built: the one-sided puppet (no catcher cutscene body is known: G106); design35b guards 1-3 (G01 blocks her writes and the follow keeps her copy's life at 1 or above). Needs the user's choice: `catcher_link` on by default; `boss_hits_lethal`.
* **Status (round 47, M13 D2):** Done for the Quad, proven in two games. The user decided (2026-12-06): `catcher_link=1` by default (config.hpp; 0 is the opt-out; the default types are `catcher_link_types`' quad; the Titan and the story catchers stay opt-in), and `boss_hits_lethal=1`: her relayed hit may finish his catcher, through the game's own apply 0x142A68DA0 and never a raw write (a raw 0 skips its killed flag 0x200, the death action and DEFEAT 0x4C8F5A9D). The host writes the life down to 0.01, then hands one real hematic DamageInfo (her own attack first, else 0x168 BloodGrenadeBlast, then 0x0E; no owner: a blast falls off from its owner's place) to the catcher through `ecombat::BossApply` (the game's OnHit), up to 3 tries 1 s apart, cleared on load; `boss_hits_lethal=0` keeps the floor of 1. Her detour now relays her hit's attack id (BHT1). Test op `catcher_link 6` hands a real game DamageInfo to her paired catcher. bt_catlink_rules.hpp `HostPlanOf`, `FinishNext`, `FinishAttackOf`, `TitanGameHitDue` (st_bt_catlink_rules_tests 321 checks). Proof: `20261206-104925-two-games-catcher-finish` PASS (the defaults with no ini line; her real game hits measured 4.17 and applied as kind 3; the finish in 34 ms; the game's own DEFEAT 10.6 s later on the host and as her partner DEFEAT; saves unchanged, 0 game-server writes, stats guard on); solo `boss-catcher-finish` `20261206-104248` (the finish steps passed; failed only on an optional solo-absent notify step, since dropped). Needs `enemy_hits` on the host (the default in two-game play). Not proven: a blood grenade or bullet thrown by her own Sam. Skipped (native-UI rule): a boss bar for her. Needs the user's choice: other types in the default `catcher_link_types` (resolved: `catcher_link` on by default).

#### G102: Held gadgets missing from the receiver's inventory are not drawn; the maser gun is unclassified

*Gadgets & bots; minor; effort M; confidence high.*

* **Now:** Her inventory drifts from the host's, so the partner's hands look empty. It is unknown whether maser shots go through the bullet enqueue.
* **Approach:** Stream weapon resources by GUID, or use a class fallback prop. shots_echo probe for the maser gun.
* **Test:** The guest holds a sticky gun the host lacks: a prop is drawn. Maser: the sent counter rises.
* **Evidence:** held_items.hpp:5-11; docs/real-partner-body.md:6506-6508; shot_sync.hpp:1-12
* *Merged from:* EQ-26, EQ-16
* **Status (round 46):** Done (docs/coop-session.md "Held items the receiver does not own"). An item in the partner's hand (or on the partner's backpack) that the receiver does not own is streamed by its STR1 path + GUID through the game's streaming manager (held_items.cpp: the Hey relay's byte-checked StringCtor / StreamingRef copy / release calls; the loaded object must be a DSWeaponEntityResource with that GUID; kept for the game run, 8 at most, a 20 s timeout) and drawn as the held clone made from it (no DSWeaponEntity is made); where that cannot work, its class's cutscene prop (`w_hand_gun` for the sticky and maser guns and handguns, `w_assault_rifle` for long guns and launchers, `w_grenade`; none for a tool). session.ini `held_stream` (default 1; 2 the fallback only; 0 off), `gear 26 5 <mode>`, hidden runs `gear 26 4 1` (our own ignored). The maser gun is classified: each game's shots module logs, per item held, the rounds captured through the bullet Enqueue and sent (`[shots] our hand weapon ...`): the maser gun fired (its arc on her screen) puts NO record through the Enqueue (0 in 9.2 s; the rifle's control 6 captured, 6 sent), so its discharge is not drawn on the other screen by shot sync; the coating spray's mist goes through it and is filtered (attack 0, never sent). Pure part: held_rules.hpp (`PickSource`, `StreamStep`, `Streamable`, `ClassOf`, `FallbackPropKey`, `UseFallback`, `ClassifyShots`; st_held_rules_tests 113 checks). Proof: `20261206-043748-two-games-held-stream` PASS (story point 11, the host owns neither gun: her dev-given sticky gun and maser gun streamed by GUID on the host and drawn in her hand, still `14-host-sees-guest-down`), `20261206-044552-two-games-maser-shots` PASS (complete-100: the maser's 0 vs the rifle's 6, the fallback `w_hand_gun` on `held_stream=2`, then the streamed clone; `20261206-044209` the same without the fallback step). Not built: the maser's discharge (or the sticky gun's shot) drawn on the other screen (the weapon's own DSElectricDischargeComponent / a DSStickyBulletEntity; RE needed). The roadmap's test line "Maser: the sent counter rises" turned out not to hold: the maser sends nothing (classified, not a gap in the capture).

#### G103: The host's BTs do not sense the guest; the partner cannot rescue or react

*Combat & bosses; minor; effort L; confidence high.*

* **Now:** Each world runs full BT gameplay for its own Sam. Fields, weather, markers, toasts, rain, tar and kills are shared. B2 (stimulus injection) is not done.
* **Approach:** Gazer stimulus for the partner body in the host's world (as M2 did for MULEs).
* **Test:** bt-field-mknot-s: the guest alone among gazers is noticed by the host's gazers, with a toast and hunt on both.
* **Evidence:** docs/enemy-sync.md:3917-3928, 4076-4134
* *Merged from:* BT-01
* **Status (round 46):** Done for sensing and the copy's reaction; the hunt is not (docs/coop-session.md "BTs that sense the partner", docs/enemy-sync.md 26.8; bt_sense.cpp, bt_sense_rules.hpp + st_bt_sense_rules_tests 122 checks). ds.exe's near test measures the local player only (the gazer update FUN_142995210: +0x204 from FUN_14283EC70 +0x270, NEAR 0x1000 set at 0x142995C6A), so there is no stimulus to inject; bt_sense (both roles, 4 Hz, reads only) applies the game's own near rule to the partner's body (`Sense`: state 0 or 2, not dead, not skipped by +0x1B4 0x400000, her body within the trigger radius [+0x388] +0x98, released beyond it + 2 m). A sensing gazer goes to bt_mirror as a local entry (`mirror::LocalSense`), so this game's realized copy reacts as for her GZST2: the agitation pair, kind, the turn toward her body, its FOUND / catch / caught dropped (no hunt, no catch, no GameOver: the host's real save is touched only by the mirror's cosmetic writes, read back after). The host posts one info-log line ("A BT senses <guest>", at most one per 30 s); her side gets "senses her" in HGZ and posts "A BT in <host>'s world senses you" only when her own copy does not sense her (her game warns her itself then). The roadmap's toast is the info-log line (native-UI rule). Proof: `20261206-051339-two-games-bt-sense` (final build) and `20261206-051114-two-games-bt-sense` PASS (bt-field-mknot-s with her own GZST2 off, `@guest bt_gazer_mirror=0`): control, no rise; her body 9.1 m from 40AB1A93 (bt211_01, trigger 20.0 m), the host 46.7 m away: rise, `mirror: on: ... (source: this game's own gazer senses the partner's body)`, the turn, the pair (+0x80 1 +0x7C 10.0), his info-log line; her side `live in your world too; it senses you in his world` and `your own copy of it senses you` (her own NEAR bit seen in a run for the first time); she leaves: the fall, the mirror off, the pair back. Saves unchanged, 0 game-server writes. Open: a hunt on both from the host's sensing (her own world's hunt already reaches him through HUNT / tar; a real hunt in the host's world from her body would be a new effect on his real save: needs the user's choice); the game's own Odradek / BB warning in place of the info-log line (no call found). Seen once: "Lou's stress level is increasing" on the host's still beside his line (the round 42 BB gate attributed such steps to falls from that ledge; unattributed here).
* **Status (round 47, M13 D3):** Built, the start proven, the hunt itself does not last (the user's decision (b) of 2026-12-06: a real hunt in the host's world from her body; docs/coop-session.md "A real hunt from her body"). A gazer of his world that senses her body 5 s in a row (or whose FOUND the mirror dropped) starts a hunt through the game's own hunt start FUN_1429B8D60 (the one the gazer's FOUND case in FUN_1429C49D0 calls, hm = [0x147BECBD0]) at her body with that gazer's own gold / arg; 5 byte checks, SEH, off for the session on a fault; at most one per sensing episode and per 60 s, never with a hunt up, in a load / cutscene / carry / game-state hold, a section / nightmare / Frange / boss area, in another area than hers, while she is down / loading / travelling / in trouble, while he is hunted or within the gazer's trigger + 5 m, nor for a real-save guest (`sense::HuntDecide`, st_bt_sense_rules_tests 199 checks). His info-log line `BTs found <guest>`; her side gets HGZ's kHfHunt (scene CAPS `kCap2BtHunt` 0x2000000) and `BTs in <host>'s world found you`. session.ini `bt_sense_hunt` (default 1). Her body is never pulled (the grab, the hands and a catcher's bring act on the local player only). Proof: `20261206-112456-two-games-bt-sense-hunt` PASS (HUNT START #1 and #2, hm+0x140 0x0 -> an area, one per episode, the 60 s gap held) and `20261206-111604` (FAIL on a scenario step; her side logged the kHfHunt line and its info-log line). Found: the game ends that hunt itself after 0.3 s (its crowd targets the local player, his Sam, 16-50 m from her body in both legs; the hunter tick FUN_1429E29E0 ends a crowd whose target is outside its radius with no members), so no HUNT / tar reached her. Needs the user's choice: keep it as is, start only when his Sam is within the crowd's reach of her body, or make the crowd target her body (not done: too invasive). Not replicated: the FOUND case's announce event, comp+0x50 and the group-8 broadcast. Skipped (native-UI rule): none (info-log lines only).
* **Status (round 48):** Done (the M13 D3 carry-over): the hunt from her body LASTS in the host's world. RE: the crowd keeps its target as an actor id at comp+0x140 (the player's, written once at the start by FUN_1429BEB50); the crowd tick FUN_1429E29E0 flags "outside the radius" (+0x228) only for an id the actor registry resolves, and the decision FUN_1429E5D50 ends a flagged crowd with no members. The host's HOLD (bt_sense `HoldStep`, `bt_sense_hunt_hold` default 1) writes the crowd constructor's own "no actor" id 0x1FFFFF there while her body is within the crowd's reach (its radius, at least 20 m, + 5 m), so the crowd hunts round its own place (her body's), and writes the player id back when she leaves, is down / stale / in another area, after 2 min, on a link drop, bt_sync 0 or an emergency stop (a load drops it without a write); 9 byte checks, read-back on each write, off for the session on a failure. Her partner body cannot be the target (a cutscene-actor entity, not a registry actor). His `BTs found <guest>` and HGZ's kHfHunt (her `BTs in <host>'s world found you`) only once the hunt lasted 3 s; a shorter one logs `started and ended by the game`. st_bt_sense_rules_tests 241 checks. Proof: `20261206-120809-two-games-bt-sense-hunt` PASS (hunt #1 held 13.2 s with his Sam 47-55 m away, radius 3 -> 15 m; her partner hunt UP, bt_tar's record in at her body and `+12.3 s: Sam inside yes ... +0x844 0.985`, her line at 3 s; she left: HOLD off, the game ended it 0.14 s later, her CLEAR; hunt #2 with his Sam 16 m away held, radius 30 m, still up at +14.4 s) and the rerun `20261206-121135-two-games-bt-sense` PASS (bt_sense_hunt=0); saves unchanged, 0 game-server writes, the Steam stats guard on. Not run: a hunt the game ends by its own other rules while held (the kind-0/1 gazer query, members), his Sam walking into a held crowd (its player-only steps are skipped while held: no grab of him from it), a gold crowd, the 2 min cap, a link drop while held. Skipped (native-UI rule): none (info-log lines only).
* **Status (round 47, M13d review):** one finding fixed: the test op `catcher_link 6` (and `ecombat::TestHitEntity`) is hidden-runs only, because her detour relays its hit as an ordinary kind-3 hit the host applies (and finishes) without his tools gate. Reruns `20261206-114756-two-games-catcher-finish` PASS and `20261206-114918-two-games-bt-sense` PASS (bt_sense_hunt=0). The lasting hunt (the game ends it after 0.3 s) is carried into M14.

## M13: Bosses and section content

Size **XL**. Needs: M12, M3.

**Goal.** Every story boss can be fought by both players (shared, linked or puppet), and section and finale content runs for the guest.

**Why now.** Titans and catchers are the next planned item. They need the BOSS-11 infrastructure, catcher pairing (M12) and new seeds (M3). Cliff and Higgs are only partly proven.

**Deliverables**

* design35b S3: S3-0 census, link profiles for the Titan, Quad and catcher, BossActors beyond Cliff and Higgs, PairCatchers, clamp-to-phase-floor
* Octopus (Order 16, m130), Quad (Order 46, m430), Whale (Order 68, m640): link or puppet, plus tar-sea mirroring
* Higgs Titan (Order 64, m610) and Amelie (Order 69, m650): a puppet Titan plus the tar sea
* Higgs story fight (Order 65, m615): puppet through phase 3 and the fistfight. A seed past m610
* Real Cliff fights to defeat in WW1/WW2/VW, hide-after-freeze, WW2 and VW cutscene rows
* War gimmick freeze and replay. Rematch arrival points. Section content for TarBelt m590, Heartman m510, DC factory m800-820, ending m660
* Guest boss bar and the boss_hits_lethal decision

**Exit criteria**

* For each boss: a hidden two-game run where the boss census sees it, the guest sees a paired copy or puppet, her hits lower its life, the host's mission completes, and 0 writes
* Real Cliff defeat in WW2 and Vietnam: her copy is sane after NotifyBeatBoss
* Higgs rematch through phase 3: never 'hidden: phase 3'

**Risks**

* Boss fights are mostly unreachable with the current order tools
* No Titan freeze lever exists
* The guest's world has no mission, so arenas may be empty

### Gaps in M13

#### G106: Boss infrastructure knows only Cliff and Higgs (no Titan or catcher link profiles, census or pairing)

*Combat & bosses; major; effort L; confidence high.*

* **Now:** Built in S2: the profile table, BST1 byte 7, kBhtMeasured, the link slot, and classes reserved (titan 3, quad 4, catcher 5, warrior 6). Not built: link rows, PairCatchers, the S3-0 census, and BossActors beyond classes 1 and 2. The rename debt is already paid (kGsPlayerDied).
* **Approach:** design35b S3 in order. Keep these classes out of the defaults until a two-game run passes.
* **Test:** S3-0 census in boss-probe-catcher and P-T1/P-T2. A catcher pair run.
* **Evidence:** boss_share_rules.hpp:169-171, 357-378; boss_rules.hpp:25, 461-466; enemy_census.cpp:999-1030; build-testenv/notes-round35/design35b.md
* *Merged from:* BOSS-11
* **Round 46 note (from G105, for M13):** built: the catcher link rows (BHT1 class catcher_base 5 / quad 4 taken by bt_catlink), PairCatchers / KeepPairs in bt_catlink_rules.hpp, the host's gated apply, her follow, the measure detour and the single-target retreat (docs/enemy-sync.md 26.9). Left here: the one-sided puppet (reuse boss_puppet once a catcher body is known), design35b guards 1-3, a real-hit proof and an automatic-retreat proof, the other catcher classes (Octopus, Whale, Titan), the S3-0 census entries in BST1, and turning `catcher_link` on by default (the user's choice).
* **Status (round 47):** Partial: the S3-0 census, the catcher type table and the one-sided puppet are built and proven for the Quad (docs/coop-session.md "Catcher fights after a capture", round 47). Built: the type table (bt_catlink_rules.hpp TypeOf / ParseTypes: Octopus 1, Quad 2, Whale 3, Titan 4, Ghost 5 by the record's type+1, with the cutscene body of each catcher that has one), `catcher_link_types` (default quad; a Titan is never paired or taken: its life is its own, G108), CensusLifeOf (base +0x13C/+0x138, Titan [dmg+0x880]+0x50/+0x54, record % fallback), the boss census lists the catcher records (boss_sync: class quad / titan / catcher, read only, `boss_link_census=1`) and sends them in BST1 only to a peer whose scene CAPS say kCap2LinkCensus 0x400000, "[boss] link mode pair|puppet|local|host_only" per host catcher, and the one-sided puppet (bt_catpuppet.cpp, `catcher_puppet=1`, the guest with host_save=1): the host's catcher that has none of its class near her gets a collision-off, AI-less cutscene body (Quad demo_ctq_main_def, Octopus demo_cto_main_knot, Titan demo_ctt_main_def_new; found in the packfiles) placed at his catcher facing her Sam, removed when it pairs, one of hers comes near, he loses it or she is beyond 350 m. Proven: boss-probe-catcher 20261206-063103 (census: 3 Quads, base +0x13C, 100/100, in the solo census line after the bring) and two-games-catcher-puppet 20261206-062813 (host-only Quad in BST1 to the guest, link mode host_only then puppet, the body loaded and shown 177 m from her, her test hits 100 -> 90 applied on his 0E001 from the one-sided state, her bring pairs and removes the puppet, his catcher gone -> her catcher told to retreat by itself: the G105 automatic retreat is now proven). Not done: a real hit (not a test hit) through the measure detour, hits on the puppet itself (it is a body only: her test path uses catcher_link 2), the Octopus / Whale / Ghost life lookup at run time (no seed has one; the census logs their components when one appears), Titan pairing (G108), design35b guards 1-3 (no real-hit run showed a need), and `catcher_link` on by default (the user's choice).
* **Status (round 47, F0 review fix):** The guest's catcher pass compares his CATCH places with hers only in the same area (bt_catlink_rules.hpp AreaMatchOf: her area vs his scene AREA and his BST1; PickPuppetsIn / KeepPairsIn; boss_sync's link mode says "guest in another area"): another or an unknown area gives no pair and no puppet, ends the pairs held (no retreat) and removes the bodies up. Unit-tested (TestArea); `20261206-094818-two-games-catcher-puppet` PASS again (no area-mismatch removal). The mismatch itself is not run live.
* **Status (round 47, M13 D2):** The link's default is on (`catcher_link=1`, the user's decision 2026-12-06); the census and the puppet are unchanged; with `boss_hits_lethal=1` her hit may finish his catcher through the game (G105's D2 status; docs/coop-session.md "Her hit may finish his catcher").

#### G107: Story catcher bosses are not shared: Octopus (Order 16, m130, Episode 2, area 100), Quad / lion (Order 46, m430, Episode 5, bt213 area 200), Whale (Order 68, m640, Episode 12, area 100)

*Combat & bosses; major; effort XL; confidence medium.*

* **Now:** These are open-world mission bosses on the host only. The guest's world has no mission, so no boss and probably no tar flood [inferred]. She sees at most the bt_catcher marker, cannot help and is never hurt. The whale's bombs and attack paths are invisible. The Octopus and Whale have no DamageComponent, so their life lookup is unresolved. All three are unreachable with the current order tools. Order and mission numbers verified from map-catalogue rows F, G and H.
* **Approach:** Link profiles via DSCatcherBaseComponent (apply 0x142A68DA0), or a puppet stand-in posed from SBS1, plus the tar mirror (bt_tar=2) and bomb replay (G101). Seeds from G26.
* **Test:** Per boss seed: census sees it, the guest sees a pair or puppet, her hits reach it, the mission completes on the host, 0 writes.
* **Evidence:** build-testenv/notes-round35/map-catalogue.md rows F, G, H, section 4, 6; enemy_census.cpp:1003-1030; tools/testenv/scenarios/boss-probe-catcher.txt (never run)
* *Merged from:* BOSS-01, BOSS-02, BOSS-04, STORY-21
* **Status (round 47):** Blocked on seeds; the shared parts are built. The G106 type table carries all three (Octopus 1, Quad 2, Whale 3); `catcher_link_types=octopus,quad,whale` lets the link pair and take them through DSCatcherBaseComponent (apply 0x142A68DA0, the same gated host apply), and the one-sided puppet draws the Octopus with demo_cto_main_knot and the Quad with demo_ctq_main_def (no Whale body was found in the packfiles: a host-only Whale is census and log only). Not built: the story tar mirror and the Whale's bomb replay (they wait on a seed to measure; bt_tar=2 and G101 are the paths), and nothing is proven on a story boss: there is no seed at or before Order 16, 46 or 68 (G26), the area-100 BT field coordinates are unknown, and the Octopus / Whale have no DamageComponent, so whether their life is the base +0x13C is unverified (the census logs their components and life source when one appears).

#### G108: Titan fights are not shared: Higgs part 1 Titan (Order 64, m610, Episode 9, area 400), Amelie's Beach (Order 69, m650, Episode 13, area 600)

*Combat & bosses; major; effort XL; confidence medium.*

* **Now:** Release notes: 'Not done yet: the giant catcher fights'. The guest sees no Titan or tar sea, and Amelie's beach is empty in her world (follow without mission). There is no Titan freeze lever, so only a life link is possible. The m650 cutscenes are not followed. Amelie needs story point 12 plus story_order 1 69. The m610 route has no seed. Section follow into 600 lands at the host's pose or locator_00650_knot_space_sam_position.
* **Approach:** Titan link profile (life [dmg+0x880]+0x50) or a puppet Titan posed at 2 Hz plus the tar-sea mirror. An Amelie cutscene body. Measured hits relayed. Catalogue the m650 scenes.
* **Test:** Point 12 plus order 69 plus area 600: the host's census sees the Titan, the guest's puppet is shown, her test hits apply.
* **Evidence:** map-catalogue.md rows D, I, R5; r35-amelie.md sections 0-1b; story_rules.hpp:253, 259-285; dist/release-notes-0.50.0.md
* *Merged from:* BOSS-03, BOSS-05, STORY-17 (Amelie part)
* **Status (round 47):** Partial: the Titan link is built and its handshake proven; nothing is proven on a live Titan, because no hidden run reaches one (docs/coop-session.md "The Titan link"). Built: `titan` in `catcher_link_types` (opt-in; the default stays quad) turns on the host's Titan apply in bt_catlink (BHT1 class titan now taken from boss_share's drain; the same gate as a catcher hit: once per seq, rate, cap, test hits only in hidden runs / sandboxed dev tools), which writes his Titan's own life [DSCatcherTitanDamageComponent+0x880]+0x50 as `TitanHostApply` (bt_catlink_rules.hpp, 254 checks in st_bt_catlink_rules_tests): never across its current phase entry, the game's own strict path read from its update 0x142A5EC50 (phase table [dmg+0x8A8], floor lo x max + 100; design35b's "bit 29 bypasses" is the other way round: a set bit 29 forces the clamp), never below 1 (0.01 with boss_hits_lethal=1), read back; 5 byte checks of their own (a failure turns only the Titan off); the scene CAPS bit kCap2TitanLink 0x800000 (kCap2Known 0xFFFFFF): her test hits on his Titan go only to a host that says it (else not sent, logged); her one-sided Titan puppet (demo_ctt_main_def_new, placed at his record at 2 Hz) with titan in the mask; `catcher_link 0` dumps a Titan record's life, flags and phase table. The m650 scenes are catalogued (coop-session.md: the cs09 sequences 00030-00510, cs67s10000, cs98, the fake credits, the game over, the launcher presets; the Titan's model already lists Amelie's meshes, so no separate Amelie body is planned). Proven: `20261206-065750-two-games-titan-link` PASS (both games Titan link on, caps2 0xFFFBDF / 0xFFFFDF, the guest sees the host take it, the changed host apply still takes her test hits on his Quad 100 -> 95 -> 90; saves unchanged, 0 game-server writes, the Steam stats guard on). Blocked: a Titan in a hidden run. Route T-A (point 12, Order 69 started, id 650, episode 13) stops in the private room (`story_area` refused: no scripted room exit, G65; run 20261206-065202); route T-B (`boss-probe-titan-rematch`: point 14, area 1400, 20610 started with BossBattle 1) spawns no Titan (empty nightmare 4, census empty; run 20261206-065410). Needs a seed inside Episode 9 or 13 (G26). Not built: her measured hits on a Titan (her world has none; the puppet takes no hits), the tar-sea mirror (waits on a seed to measure), part breaks from her hits (design35b X5), the guard against her own Titan's annihilation (X4), the m650 cutscene follow (G48 / G58). Skipped (native-UI rule): the boss bar / banner for her. Needs the user's choice: `titan` in the default catcher_link_types (stays opt-in until a live run proves it). boss_hits_lethal is decided: 1 by default since 2026-12-06 (the user's decision; 0 is the opt-out).
* **Status (round 47, M13 D2):** Built, not run: with `boss_hits_lethal=1` her hit at his Titan's phase floor goes to the game's own damage path (BossApply, no owner, at most once a second, `TitanGameHitDue`), so the Titan's own update decides its phases and its end (HitR `game_hit`); with 0 the phase floor holds as before. No seed reaches a live Titan; `titan` stays opt-in in `catcher_link_types` (the user's decision).

#### G109: Higgs story fight (Order 65, m615, Episode 9): the puppet is proven only on the rematch; tar phase, fistfight, gimmicks and cutscenes are missing for the guest

*Combat & bosses; major; effort L; confidence medium.*

* **Now:** The puppet is hidden in his phase 3. The fistfight (gs bit 34) is not handled. He never shoots her (your decision). Whales, web and tar are not in her world. Fight cutscenes are never followed, and the intro run fails (cs07_00800 condition false). Her real pad punch on the puppet has not landed in a run.
* **Approach:** Keep the puppet in phase 3 with the tar mirror. Show a puppet pair during the fistfight. Optional phase 4 if you change your mind. A seed past m610.
* **Test:** Rematch through phase 3 and the fistfight: never 'hidden: phase 3', a puppet during gs 34.
* **Evidence:** boss_puppet_rules.hpp:344-364; docs/enemy-sync.md:5958-5980, 6207-6231; runs 20261203-184329/-184550 FAIL
* *Merged from:* BOSS-06
* **Status (round 47):** Partial: the puppet's side is built and proven with a stand-in for his frames; a real m615 fight is not reached (docs/coop-session.md "The Higgs story fight for her puppet", docs/enemy-sync.md section 33 "Round 47: the story fight"). Built: no phase hides the puppet (RE: his phase byte 3 is a one-update reset to Higgs_SetInitialPhase's value; his tar phase is his phase 2 [I]); the tar mirror (boss_puppet_tar=1, r 30 m, a stand-in disc at his place [I]) through bt_tar's boss source (episodes 0xE000+, its own gate; the hunter manager's +0x138 not needed for it after two byte checks on the locomotion's tar read); the fistfight from his gs bit 34 in his BST1 entry: the puppet stays shown beside his partner body (the pair), even behind his cutscene, the tar off, her hits not armed (boss_puppet_fight_hits=0). Pure rules in boss_puppet_rules.hpp (TestStoryFight), bt_tar_rules.hpp (NextBossEpisode); st_boss_puppet_rules_tests 463 checks, st_bt_tar_tests 121, all pass. Proof: run 20261206-072913-two-games-boss-puppet-story PASS (boss_puppet 5 phases 3 / 2 / 3 / fistfight / his own: never hidden, the tar record in and Sam in it, out on the fistfight; saves unchanged, 0 game-server writes). Not done: a real fight with his own phase 2 / fistfight frames (test hits take him to life 0 with his phase at 0; run 20261206-072132), the seed past m610 (G26), the intro cs07_00800, the whales and web, the fight cutscenes. Phase 4 stays as is. Needs the user's choice: boss_puppet_fight_hits (default 0). boss_hits_lethal is decided: 1 by default since 2026-12-06 (the user's decision; 0 is the opt-out).
* **Status (round 47, F0 review fix):** The boss tar no longer sticks: bt_tar counts it up only while its view is boss_puppet's and fed (BossTarHolds: expired after 3 s without a feed, replaced, or a load: down, a partner's HUNT is taken again), and boss_puppet sends its CLEAR when it stops while the tar is up (Off). Unit-tested (TestBossTarHolds); `20261206-094951-two-games-boss-puppet-story` PASS again. The expiry and load paths are not run live.

#### G110: Cliff WW1, WW2 and Vietnam (Orders 39, 54 and 67; m320, m500, m630; areas 500, 510, 520): shared only by test hits; real fight, end and cutscenes unproven

*Combat & bosses; major; effort M; confidence high.*

* **Now:** The shared Cliff passed WW1, WW2 and Vietnam hidden runs with area jumps and boss_hit. Not done: hide-after-freeze, pose blending, the 77-joint check. The WW2 and Vietnam cutscenes are not catalogued. Mission completion and exit on her side, and the tank and napalm events, are unproven. She cannot finish him (boss_hits_lethal=0).
* **Approach:** Full sandbox fight to defeat per section, the freeze-hide fix, catalogue rows, your decision on boss_hits_lethal.
* **Test:** WW2 and Vietnam: real rounds until defeat, her copy's life at 0, end cutscene followed or held, 0 writes.
* **Evidence:** docs/enemy-sync.md:5500-5508, 5697-5700, 5826-5836; map-catalogue.md rows A-C, R2/R3; config.hpp:671-702
* *Merged from:* BOSS-07, STORY-16
* **Status (round 47):** Partial: WW2 fought to his defeat in a sandbox with boss_hits_lethal=1 (an opt-in at the time of the run; the default since 2026-12-06, the user's decision) and her relayed test hits (amount 400), not with real rounds (docs/coop-session.md "Cliff to his defeat", docs/enemy-sync.md "Round 47: to his defeat"). Built: the defeat hold (boss_share_rules.hpp HostDefeated / DefeatLatch / GaugeValue / DefeatHide, GuestStep's defeat branch; Cliff's profile defeat_hold): his SBS1 carry the dead flag (state 2), her frozen copy is held to the section's end (never killed there, her copy's own life 1, her gauge 0, never her defeat or BeatBoss), hidden by vt+0x48 when his frames stop for 3 s, released only by her follow's area change or unload, the link's loss or a 5 min cap; the boss watch sees the held copy as fresh (no B2 fallback). The freeze-hide fix: Cliff's hidden_follow is on (his hide while frozen is followed; the release undoes it). Test hits get an amount (boss_hit_send [amount], at most 500) and the real-save gate (automation or sandboxed dev tools, sender and host). The WW2 / Vietnam cutscenes are catalogued (cs05_s00900-s01300, cs08_s00500-s01000). st_boss_share_rules_tests 365 checks pass. Proven: `20261206-080545-two-games-boss-defeat-ww2` PASS (her hit #495 takes his 21000 to 0 through his escapes at 15750 / 10500 / 5250, his state 2, her hold, gauge 0, her copy hidden then released at the section's end; saves unchanged, 0 game-server writes, her gs bits never BeatBoss 1). Not done: real rounds to his defeat (`shots 4` aims at the partner body in a two-game run), Vietnam and WW1 to the defeat, the opt-out boss_hits_lethal=0 to the defeat, the end cutscene (a `story_area` section has no mission: needs a seed inside Order 54 / 67, G26), his hide during an escape (WW2's escapes never hid him), the tank and napalm events, pose blending, the 77-joint check, demo-scene rows for the new cutscenes.

#### G111: War-section gimmicks run separately per world (airplanes, shell launchers, fixed guns, mortars, napalm, towers); wave soldiers spawn 20-60 m apart

*Combat & bosses; minor; effort L; confidence medium.*

* **Now:** Only soldiers are mirrored. About 1 in 4 enters more than 20 m off. The gimmicks target their own Sam and hurt her locally.
* **Approach:** Census gimmicks in sections, freeze her copies, replay the host's shells (G101).
* **Test:** WW1: her launchers fire 0 times and the host's shells are replayed.
* **Evidence:** map-catalogue.md row A census; enemy_rules.hpp:629-633
* *Merged from:* BOSS-08
* **Status (round 47):** Partial: the shell launchers are frozen on her side and the host's shells are drawn on her screen, built and proven in WW1 (docs/coop-session.md "War-section gimmicks"). Built: war_gimmicks.cpp (`war_gimmicks=1`, default on): a read-only census of DSShellLauncherGameActor / DSAirplaneGameActor / DSFixedGunGameActor every 5 s in a war section (WW1 500, WW2 510, Vietnam 520); one byte-checked detour on the launcher fire 0x142DF9460 (called by its update 0x142DFEC00 at 0x142DFEE8B) that, on a host_save=1 guest in the same war section as the host (war_rules.hpp FreezeOf; held until she leaves the section), does not call the original: her launchers make no shell; throw_sync's second detour on DSShell's MsgEntityInit 0x142DFB8E0 sends the host's launcher and mortar shells within 400 m as THR1 Kind::war_shell (10) to a guest whose scene CAPS say kCap2WarShells 0x1000000 (kCap2Known 0x1FFFFFF), drawn as the w_grenade stand-in prop along the streamed arc; `war_gimmicks 0|1` (status and census; a gated test burst); st_war_rules_tests 61 checks, st_throw_rules_tests 191. Proven: `20261206-084847-two-games-war-gimmicks-ww1` PASS (37 launchers, 13 airplanes, 3 fixed guns in both worlds; her launchers fired 0 times, held 13 incl. her 4-shot test burst; the host's 17 fires, his DSMortarShells sent and drawn on her screen; released on leaving WW1; saves unchanged, 0 game-server writes). Not built: her airplanes' bombs and the fixed guns (counted, not frozen: no lever reversed), the shell's blast on her screen (the damage stays in his world), the WW2 / Vietnam gimmicks run (napalm, towers: no run yet), the wave soldiers' 20-60 m spread at entry.

#### G112: Scripted story content beyond the follow: TarBelt and Annihilation (m590), Heartman's hourglass (m510), the DC factory (m800-820), the ending (m660, Order 70, Episode 14)

*Story & missions; minor; effort L; confidence low.*

* **Now:** Correction: area 1400 is nightmare 4 (the 20610 arena), not Heartman's lab. The lab is an open-world facility [general], so no section follow happens, and the 00510 hourglass and handcuff-menu logic runs per world. The factory is open world (area 100). Its cuts (Orders 78 and 79) are catalogued, but doors, the maser unlock and fights are unverified. m590's episode and boss state are unverified. The staff roll holds the guest. The ending has no catalogued rows.
* **Approach:** Catalogue the cuts. Mirror the hourglass and factory door state. Re-enable the guest's handcuff menu after Heartman's lab. A forced follow at the post-game return.
* **Test:** Seeds per point (G26): the guest gets cuts or banners, doors open within 2 s, she lands in post-game.
* **Evidence:** scene_rules.hpp:113-117, 707-710; story_rules.hpp:209; tools/testenv/demo-scenes.txt (Orders 78/79, no Order 70); coop_rules.hpp:356, 380
* *Merged from:* STORY-19, STORY-20, STORY-24, STORY-22
* **Status (round 47):** Partial. Built and proven: the catalogue and the post-game return; the mirrors are not built (docs/coop-session.md "Story content and rematches"). Built: section_content.cpp with content_rules.hpp (st_content_rules_tests). The catalogue has 6 story items with their order, episode and area: m510, m590, m660 (Order 70, Episode 14), m800, m810 (Order 78) and m820 (Order 79). Their packfile scripts are listed as the starting points for a mirror. A read-only watch of the host's orders in progress logs each start and end on both games. A host_save=1 guest gets one native info-log line for his start of a catalogued item that has notice text. The post-game return (postgame_follow=1, default on): when his staff roll (gs bit 52) ends, it waits for the first 5 s out of the private room, cutscenes and loads, then arms his story follow whatever the story (SectionArm::postgame) and asks his game for its own autosave. Her story follow then loads it. The follow save also waits out gs bits 51 and 52. Proof: 20261206-092009-two-games-postgame-follow PASS, a stand-in roll: the return came 5.0 s after the end, autosave0 was offered, and she verified and was teleported. Not built (no seed, no RE): the m510 hourglass and door mirror, the factory doors and the maser unlock, and a cut follow for these scenes. Her handcuff menu: no mechanism that turns it off was found. The real staff roll is unproven because there is no Episode 14 seed (G26).

#### G113: DC rematches and Frange VR combat are not synced (except the Higgs rematch puppet)

*Combat & bosses; minor; effort L; confidence low.*

* **Now:** Cliff rematches are shared only if both worlds spawn him. Catcher and Titan rematches have nothing. Enemy sync deliberately excludes 700, 1100, 1200 and 1400. Ranking writes are covered by G01.
* **Approach:** Reuse the per-class profiles. Arrival points (G58). A Frange spectator banner.
* **Test:** Story point 14: each rematch, the guest follows, both censused.
* **Evidence:** enemy_rules.hpp:622-625; map-catalogue.md rows K, M; docs/coop-session.md:515-516
* *Merged from:* BOSS-09, STORY-23 (rematch part)
* **Status (round 47):** Partial. The rematches are watched and given their co-op path; no new boss path was built (docs/coop-session.md "Story content and rematches"). The catalogue has 12 rematches: Octopus 20130 / 25130, Quad 20430 / 25430, Titan 20610 / 25610, Higgs 20615, Whale 20640 / 25640, and Cliff 25320 / 25500 / 25630. The host's start is one line on both games with the path from that game's session.ini (contentrules::ProfileOf): shared Cliff, puppet Higgs, catcher pair (or her puppet), Titan link, or his world only. A host_save=1 guest gets one native info-log line 4 s later. It is not posted while she is in his synced fight: the game's HUD hides its info log there (run 20261206-092310). Frange keeps G58's native line (frange_follow=0). Proof: 20261206-092817-two-games-rematch-content PASS: the Higgs rematch 20615 on both games (path puppet), and her line posted with HUD suppression 0. Not done: a guest-side spawn or census for the catcher, Titan and Cliff rematches beyond the existing profiles (catcher_link stays 0 by default), and nightmare arrival points (area_change_locators has none).

#### G114: The guest has no boss UI and cannot land a killing blow

*Combat & bosses; polish; effort S; confidence high.*

* **Now:** boss_hits_lethal=0 and boss_puppet_life_line=0, both by your choice. If the host goes down the fight stalls.
* **Approach:** Prove boss_hits_lethal=1 in a sandbox (the host applies the final hit). Revisit the bar with you.
* **Test:** WW1 with lethal on: her hits take Cliff to 0, the host's mission completes, the guest gets no BeatBoss.
* **Evidence:** config.hpp:687-697; docs/enemy-sync.md:6220-6222
* *Merged from:* BOSS-10
* **Status (round 47):** Partial: boss_hits_lethal=1 (the default since 2026-12-06, the user's decision; an opt-in when the run was made) is proven in a sandbox on WW2 (not WW1): her relayed hit is the final one, the host applies it (`applied (life 18 -> 0)`, his Cliff state 2), she gets the result (`applied on the host (life 18 -> 0)`), her copy is held (never killed, her gauge 0) and her gs bits never show BeatBoss 1 (run `20261206-080545-two-games-boss-defeat-ww2`). The host's mission completion is not proven (the `story_area` section has no mission). The default is boss_hits_lethal=1 since 2026-12-06 (the user's decision; 0 is the opt-out): the WW2 proof ran with the now-default value. Skipped (native-UI rule): the guest's boss bar (her own native gauge shows his life, 0 at his defeat).

## M14: World presentation, UI and social polish

Size **L**. Needs: M7.

**Goal.** The worlds look and sound the same (time, weather, pickups, music, lifts), and the social layer feels like a co-op game (likes, subtitles, partner activity, invites, settings).

**Why now.** These items do not block a playthrough but are what players notice once everything works. Many are S effort and can be picked up between larger milestones.

**Deliverables**

* Host-authoritative clock sync
* Scripted weather probe and relay
* Collectible pickup table (memory chips, crystals, cryptobiotes)
* Music cue relay, optional 'listen together'
* Facility lift and gate state, and the partner hidden on lowered lifts
* Partner activity on the tag, photo-mode gating, weapon selector gating
* Partner-to-partner likes (presentation only), contributor names
* Partner subtitles option, localization string table, CJK fonts
* Difficulty mismatch warning
* Rankings, racing and firing-range co-op rules
* Steam invite and rich presence, code pinning, UDP encryption for the save transfer
* Odradek scan marks, gadget looks, duplicate-NPC guard

**Exit criteria**

* two-games-time-sync: guest within 0.05 h of the host within 5 s
* The host collects a crystal and it is gone in the guest's world within 1 s
* The terminal lift with the host on it: no body under the floor on the guest's screen
* Steam 'Join Game' starts the guest's launcher Join with the code (real two-PC)

**Risks**

* Many items need RE of systems not yet decoded (music, map icons, lifts)

**Status (round 40): the native info-log path built and proven solo; the co-op banners now use it (next line).** The user's rule
(2026-12-04: native game UI only) gets its channel: `nativeui::Post` / `PostLocalized` (native/mod/native_ui.*) put the
mod's lines into the game's own info log (`0x1430929F0`, the `{0}` item `0x3F549218` for text, five localized order /
delivery items), from a queue drained on the game thread, with de-duplication (10 s), a burst limit (3 in 2 s), 9 byte checks,
`__try` and session.ini `native_notices` (default 1); a line the HUD holds back (its suppression mask, e.g. the Continue's
episode title) waits in the queue. Unit tests `st_native_ui_rules_tests` (163 checks). Proof `20261204-083614-native-infolog-solo`
PASS (solo, complete-100: the held line posted when the hold ended, a test line and 'Order undertaken: "Stranded Together
test order."' on screen in the info log, the repeat dropped, 0 faults; docs/hidden-testing.md "Round 40: the native info
log"). Not done: G12 leave / drop notices and G48 subtitles on it; a post during a cutscene or the private room not
measured.

**Status (round 40, task 2): the co-op banner box replaced by info-log events; proven in two two-games runs.** Each banner
is now one line when its situation starts (and one when it ends where useful), with a stable text (no counters) never
reposted while it lasts or within 30 s (native/mod/notice_rules.hpp, `st_notice_rules_tests` 153 checks; channels session /
scene / story in coop_session.cpp). The box stays behind `overlay_banners=1` (dev; default 0) and its text in the F9 menu
header. Diagnostics are log / menu only (features OFF, enemy sync off, textures, vehicle feature-off); the version mismatch
and session stopped keep one line. The late-join offer is one line naming the key and takes a hold of F / the pad's X
(0.8 s; the F9 button stays); the ride prompt one line; boss health only at 75 / 50 / 25 % and defeated; BT events as lines
(8 s apart) with `bt_markers` now default 0; `startup_hint` default 0 (the Local test keeps it). Proof:
`20261204-090934-two-games-guest-lock` PASS and `20261204-091121-two-games-host-down-banner` PASS (the line at the left,
no box, in the screenshots; docs/hidden-testing.md "Round 40: co-op notices as info-log lines"). Built, not run: the
late-join hold, the ride line, the boss steps, the BT lines, the cutscene start / end lines.

**Status (round 48, M14 review):** seven findings fixed. Redaction: `redact_rules.hpp` now masks every individual SteamID64 (the launcher's `IsIndividualSteamId64`, so the newer `765612...` accounts too), not only `7656119...` (st_link_security_tests 151 checks). Steam invites: the whole-mod emergency stop now clears the rich presence (`invite::EmergencyStop`: 'connect' with the DST1 code and 'status'), since `invite::Tick` never runs after it. Likes: the gate drops sendLike, so her likes manager's entry stays cumulative; `NoteGameLike` now reports only the growth per key (`likerules::NewLikes`, 64 keys; st_like_rules_tests 192 checks), so an automatic like on a structure she already liked no longer re-sends the earlier likes. Docs: launcher.md documents `voice_subtitles=1` and its Debug checkbox; hidden-testing.md's two look commands (a TAB in the path) and the presence nologs (the `[double]` ones run on the host only); coop-session.md's st_loc_rules_tests count (377). Reruns `20261206-172156-two-games-like-relay` PASS and `20261206-172308-two-games-link-seal` PASS. Not run: the emergency stop's presence take-down (needs the Steam transport and a forced tick fault), a real game like through the gate's drop.

**Status (round 49, M15 review):** seven findings fixed. Collect logs now also removes the 32-bit Steam account number (the SteamID3 [U:1:N], so the SteamID64 is 76561197960265728 + N): `DeathStrandingDC\<n>`, `Steam account <n>` and `(account <n>` become `<account>` in the launcher's `RedactSensitive` and in Collect-Logs.ps1, and the mod's own two account lines (coop_session.cpp) log only the last 4 digits (st_launcher_core_tests; Test-Package.ps1 checks both zips). Collect-Logs.ps1 no longer throws on a Windows 10 before 20H2 (no DisplayVersion / UBR under StrictMode). Test-Package.ps1's update test writes launcher-settings.json with its product tag, so `textures.auto_extract=false` and the scratch textures dir are honoured. A fault inside steam_api / steamclient during Steam acquisition now latches the fault (`steam::Halted`), so the link counts it against kMaxFaultRestarts (one restart a run) instead of re-arming the faulting call every 60 s. README.txt (package-readme.txt) says Skip for a foreign winhttp.dll on a first install, as FRIEND-GUIDE.txt does; the 1.0 notes no longer claim bolas are drawn and give the right reconnect steps (link drop: wait; host's game closed: Host again; guest's game closed: Join again). Reruns `20261206-213020-two-games-hostsave-continue` PASS and `20261206-213232-two-games-link-stats` PASS; Test-Package.ps1 21/21 on a scratch package with the 0.50.0 update. Not proven in a game: the acquisition-fault restart limit (a hidden run cannot make steamclient fault).

### Gaps in M14

#### G86: Odradek scan marks are not shared (only the wave is)

*Gadgets & bots; minor; effort M; confidence medium.*

* **Now:** Each player sees only their own terrain, cargo and BT marks.
* **Approach:** Send the result marks with SOD1 and draw them as overlay marks for the scan duration.
* **Test:** The host scans: the guest's screenshot shows the marks within 1 s.
* **Evidence:** docs/enemy-sync.md:3789 (19.1)
* *Merged from:* EQ-24, UI-27
* **Status (round 48):** the native path only; overlay marks skipped (native-UI rule). The host's scan already reaches her as the game's own scan: O3 (odradek_sync) restarts her Odradek's wave and runs its survey step (steps mask 0x7F, with the survey bit 64) at his origin, so her game draws its own terrain / footprint marks around him. Proven in two-games-look section D (run 20261206-161536: his `odra 2` -> her `[odra] partner scan shown ... mode=full steps=0x7F`, shots 10-12: the wave, the ground dots and the footprint marks on her screen). Not shown: cargo and BT marks from his scan (the survey marks what her own game finds at his origin; no marks are sent). Sending his result marks for her game to place is not built: needs the user's choice (no native place-a-mark path found; an overlay mark is not allowed).

#### G115: Time of day is not synced

*World; minor; effort S; confidence high.*

* **Now:** Each clock runs from its own load, so skies differ. Mission time sets reach her only by save. A sandboxed guest can set her own time.
* **Approach:** The host sends {hours, day, cycle} every 5 s (piggybacked on WXBEAT). The guest applies SetTimeOfDay when drift exceeds 2 game-minutes, outside cutscenes. Refuse her own set while linked.
* **Test:** two-games-time-sync: within 0.05 h within 5 s, plus a 10-min drift soak.
* **Evidence:** game_actions.cpp:40, 410-413, 768-792; debug_actions.cpp:150-152, 328
* *Merged from:* WORLD-01
* **Status (round 48):** built and proven by one hidden two-game run. bt_clock (BT feature module; pure part `bt_clock_rules.hpp`, `st_bt_clock_rules_tests` 109 checks): the host reads his clock at 4 Hz and sends WXCLK (BTS1 type 18) every 5 s with the WX beat and at once on a jump of his clock or a change of his cycle flag, only to a guest whose scene CAPS carry the new kCap2Time (0x4000000; nothing to an older build, logged). A sandboxed guest follows when more than 2 game minutes off (his sample moved on by his measured rate), only while her world is played, with no scripted transition and both in the same area: forward through the game's SetTimeOfDay, back by writing the hours (SetTimeOfDay would add a day); her day counter and cycle flag follow his (her own cycle back when the following stops). Her own F9 time set is refused while time_sync is on (`player_tab_rules.hpp` kTimeSyncReason, consistent with G66: the weather reason first). session.ini `time_sync` (default 1). Proof `20261206-124739-two-games-time-sync` PASS: three host sets (12:00 -> 04:45 -> 04:15 -> 05:00): her steps back / back / forward, each checked within 0.000 h 1.6-1.7 s after his change (the exit criterion: 0.05 h in 5 s); his cycle on: hers followed, his clock runs at 0.013 h/s (47 game minutes per real minute), in step 30 s later with both running; saves unchanged, 0 game-server writes. Not run: the 10-minute soak, a mission's own time set or a rest, a real-save guest (compare only), an older peer, two PCs.

#### G116: Scripted mission weather may not be in the WX rows (for example weather_after_whale_battle)

*World; minor; effort M; confidence medium.*

* **Now:** WX copies forecast rows only when the slot and mask are equal. Forced weather events probably run on the host only.
* **Approach:** Probe whether forced events change the eff rows. If not, relay the event GUID and offset and replay it on the guest.
* **Test:** Solo probe then bt-weather with the seed: raw rain equal at both Sams.
* **Evidence:** bt_wx.hpp:1-21; bt_rules.hpp:1501-1557; map-catalogue.md:46
* *Merged from:* WORLD-02
* **Status (round 48):** RE finding, nothing built, runtime probe blocked on a seed. The forecast job FUN_142E183F0 builds each row's eff[32] (+0x2C) from its base (+0x0C), its forced block (+0x4C mode, +0x50 progress, +0x54 seconds; inferred: slots in its window become rain 2) and its bits (+0x58 bit 1 dry, bit 2 force). WX already writes the host's eff as her base and clears her forced block and bits 0 / 2, so any forced weather that acts through the rows reaches her as it is; what WX does not carry is a change outside the rows (a WeatherSetup swap that changes the slot or region mask: WX holds, logged; ResetWeather 0x141ACAF10 sets ws+0x3A0). No event GUID relay built (no evidence it is needed). The solo probe and the bt-weather check at weather_after_whale_battle need an Episode 12 seed before Order 68 (G26), which does not exist. docs/coop-session.md "The host's clock of day" (G116 paragraph).

#### G117: Collectibles and pickups (memory chips, crystals, cryptobiotes, material caches, supplies) are consumed per world

*World; minor; effort L; confidence high.*

* **Now:** Items the host took stay on her map. Her pickups are lost. Memory chips she finds never reach the host's collection.
* **Approach:** A pickup table (bt_kill-style): the host reports collected ids and the guest hides them. Her pickups become requests the host collects. A banner first if no grant path exists.
* **Test:** Crystal cluster: the host takes one and it is gone for the guest within 1 s. A guest pickup gives the host +n, 0 writes.
* **Evidence:** config.hpp:571-581; dev_tools.cpp:41, 158-159; docs/coop-session.md:55-60
* *Merged from:* WORLD-12, WORLD-13, CARGO-29
* **Status (round 48):** RE finding, nothing built: blocked. The collectible manager DAT_147BF5F68 registers one record per DSCollectibleLocator instance (FUN_142D7F0C0 -> FUN_142D7F4C0: transform, GUID, crc32; id rec+0x48, type rec+0x54); the pickup handler FUN_1428E8490 takes on event 3 (handler+0x50: the collectible's runtime object, type +0x12, id +0x60); crystals go in through FUN_142789D80. Not found: the 'collected' state the save keeps and a path that hides one record in her world, and no seed has a known crystal cluster position for the proof (the host takes one, gone for her within 1 s). Her pickups as requests: no safe grant path (the game's own collect on the host needs his Sam at the item), so they would be refused with one native info-log line; crediting the host with her pickups: needs the user's choice (HOST PAYS). The roadmap's 'banner first' is skipped (native-UI rule): an info-log line instead. docs/coop-session.md "Pickups (G117 ...)".

#### G121: Facility lifts, gates and doors react only to the local Sam

*World; minor; effort M; confidence medium.*

* **Now:** The host riding the terminal lift sinks through the floor or hovers on her screen. Gates are open in one world only. It happens many times per session.
* **Approach:** A 'partner at the terminal lift' state: hide or fade the body and tag it. Keep facility gates open while the partner is inside the gate volume.
* **Test:** The host on the Capital Knot lift: the guest's screenshots show no body below ground.
* **Evidence:** No lift or gate code in native/mod; docs/real-partner-body.md:3008
* *Merged from:* CRIT-05
* **Status (round 48):** Partly done (lifts), gates not built. Going down the game sets PrivateRoom (requested) at the B press on the terminal's pad, before the lift moves, so the room's hidden poses (G65) take the body away on the partner's game: proven by `20261206-151738-two-games-presence` (the host rides the South Knot lift down; the guest's screenshots g10-g14 show no body below the floor and no tag). Coming up, a lift hold (presence_rules.hpp `LiftHold`, player_sync) keeps the hidden room poses while Sam rises in place (> 0.25 m/s up, < 1.5 m away) until he stops rising for 0.5 s, walks off or 15 s pass (`[room] lift hold #n ...`): built and unit-tested (`st_presence_rules_tests`), not run (no scripted room exit). No tag change (the native-UI rule: the tag is only hidden). Facility gates and doors kept open for the partner: not built (the gate component is not reverse-engineered). docs/coop-session.md "Partner activity, the tag's gates, lifts and doubles".

#### G122: Partner activity is not shown (menu, terminal, paused, map); tags stay over the weapon selector; photo mode untested

*UI & social; minor; effort S; confidence high.*

* **Now:** A frozen body with a normal tag. Weapon selector bit 7 is not in the stop mask. Photo mode's flag is unknown.
* **Approach:** A dominant stop-state byte, shown as a tag suffix and a banner after 30 s. Hide tags on bit 7. Find the photo-mode flag and gate the overlay.
* **Test:** The host opens the map: tag 'Host - map'. Photo mode screenshot shows no tag.
* **Evidence:** pose_wire.hpp:16-25; game_actions.hpp:208, 216-221; docs/real-partner-body.md 10.5
* *Merged from:* UI-18, UI-SOCIAL-M5, UI-20
* **Status (round 48):** Done except the tag suffix and banner (skipped: native-UI rule). Every pose carries the sender's dominant activity in flags bits 8..11 (pose_wire.hpp `Activity`: photo mode, system pause, pause menu, map, terminal, cargo menu, weapon selector, radio call; photo first because photo mode also sets SystemPause); the 2 Hz keepalive goes for any activity; the receiver logs `[sync] partner activity: <name> ...` and, opt-in (`partner_activity_notice=1`, default 0, needs the user's choice), posts one line in the game's own info log after 30 s. The tag hides on the weapon selector (bit 7), the game's HUD hide (bits 44/45) and photo mode (RE: [0x147BFCFC0]+0x10, two byte checks), with its own reason before the stop mask. Proven: `20261206-152013-presence-echo` (photo mode ON -> `hidden: photo mode`, screenshot with no tag; START -> map) and `20261206-151738-two-games-presence` (his map / cargo menu / keepalive -> her `partner activity` lines). The weapon selector gate is unit-tested only (RB held did not open it in the knot cities).

#### G124: No partner subtitles by default, Fragile is silent, and the mod UI is English-only with no CJK glyphs

*UI & social; minor; effort M; confidence high.*

* **Now:** voice_subtitles=0 with no launcher key. A Fragile guest sends only 'muted'. Banners and the title label are English. Non-Latin names render as boxes.
* **Approach:** A launcher subtitle option with a name prefix. Text emotes for Fragile. A string table by game language. Merged game fonts. The host name in the title handshake.
* **Test:** Launcher ini voice_subtitles=1 shows '<name>: ...'. A Japanese game shows translated banners. A 'テスト' tag renders.
* **Evidence:** config.hpp:596-604; core_model.cpp:109-171; docs/real-partner-body.md 10.5; docs/coop-session.md:812-816
* *Merged from:* UI-23, UI-24 (localization part)
* **Status (round 48):** Mostly done; Fragile text emotes skipped (native-UI rule). The launcher writes `voice_subtitles=1` with the voice by default (Debug options checkbox, settings key `voice_subtitles`; the default needs the user's choice), and a partner line's subtitle shows as `<name>: <line>` through the game's own subtitles (partner_voice.cpp: a LocalizedTextResource of the mod's in place of the line's, the line's own mode kept). RE: the game's text bytes are UTF-8 (0x141DEBD70 -> 0x141918FF0, step 0x141919200), so CJK names show. The co-op notices read from a string table by the game's written language (loc_rules.hpp; GetWrittenLanguage 0x1435882E0 byte-checked; English and Japanese; `notice_language=auto|en|ja`); the game's own fonts (Japanese, Chinese, Korean, Arabic) are merged into the tag font when the name needs them; the host's STN1 name is sent alone while no pose goes (the title). Proven: `20261206-152013-presence-echo` (the `Tag テスト` tag in the game's Japanese glyphs; `Tag テスト: ...got it tough!?` in the subtitles) and `20261206-151738-two-games-presence` (the launcher's own file, her subtitle `Host: ...`). Not run: a Japanese game; the title label stays ASCII (coop_rules SafeHostName).

#### G126: Difficulty and settings are not matched between the two games

*UI & social; minor; effort S; confidence low.*

* **Now:** Each player can change difficulty. Shared fights then use different damage rules. Where difficulty is stored is unknown.
* **Approach:** Compare in HELLO, show a mismatch banner, optionally lock the guest's option.
* **Test:** The guest changes difficulty: both logs report it and the banner shows.
* **Evidence:** grep difficulty in native/mod: none; docs/coop-session.md:56-57
* *Merged from:* UI-25
* **Status (round 48):** built and proven by one hidden two-game run (`two-games-settings`, run 20261206-164534). settings_match.cpp (pure part settings_rules.hpp): each game reads its profile's GameDifficulty (EDSPlayerProfileValueType 6 at [[0x147BE6A48] + 0x260 + 0xA0], read by 0x142DC8EC0) and the game's forced value (0x142E1EF10: [0x147BF83C0] + 0x614 / 0x615), all byte-checked, read only; it sends SETS (SCN1 type 14) to a partner whose scene CAPS say kCap2Settings (0x20000000), at once and every 10 s; on a mismatch that lasts 3 s each game posts ONE line in its own info log ("Difficulty differs: you play on Hard, the host on Easy. Shared fights use each game's own setting.", English and Japanese) and logs `difficulty compare: ... MISMATCH`. The mismatch banner is skipped (native-UI rule): the info-log line replaces it. Locking her option: not built; the opt-in `difficulty_follow=1` (default 0) sets a sandboxed guest's profile to the host's difficulty (her sandbox only), proven in the same run: needs the user's choice (default, or lock). Not run: the options menu itself (the test op writes the same byte), two PCs. Docs: coop-session.md "Difficulty between the two games", debug-actions.md "Settings match".

#### G127: Rankings, DC racing, firing range and Bridge Link have no co-op meaning

*UI & social; minor; effort L; confidence medium.*

* **Now:** Each world races or ranks alone. Ranking, race and strand writes are covered by G01. The race reset sequence touches vehicle-share state. The partner is not in Bridge Link.
* **Approach:** After G01: a co-op race start (RCE1 countdown) with the race car as a shared vehicle and a time-compare banner. A session-only Bridge Link row in the overlay.
* **Test:** Both on the track: the same countdown within 100 ms, no guest ranking writes.
* **Evidence:** story_rules.hpp:359, 376; vehicle_share.cpp:3064-3074; RTTI DSRaceMissionResource
* *Merged from:* UI-14, STORY-25, EQ-28, UI-15, PS-23 (Bridge Link part)
* **Status (round 48):** RE notes only, nothing built. The guest's ranking, race and strand writes are already failed locally by the online gate (G01). The races are the mission resource `ds/mission/race_mission/race_mission` (track `_l200_area02/.../race/race`, system graph `race_mission_system`), the firing range `ds/mission/frange_mission/*`; their mission ids, and the race's start / countdown / result path in ds.exe, are not reverse-engineered, so the co-op race start (one countdown, the race car as a shared vehicle) and the time compare (it would be native info-log lines) are open. Skipped (native-UI rule): the Bridge Link overlay row and the time-compare banner. Notes in coop-session.md "Difficulty between the two games" (G127 paragraph).

#### G24: The join code is the only credential, UDP mode is unencrypted, and the raw log shows the peer IP and SteamID

*Session; polish; effort M; confidence high.*

* **Now:** Anyone with the code can take the guest slot while she is offline. The code expires per hosting session. Steam traffic is encrypted by Steam, but LAN/UDP sends the host's save readable (HMAC only).
* **Approach:** Pin the first guest SteamID per session. Encrypt channel 4 in UDP mode. Redact IDs in the raw log.
* **Test:** Unit: pinning rejects a second id. Crypto vectors.
* **Evidence:** core_model.cpp:341-342; link_session.cpp SendOn/WriteTag; link.cpp:1100
* *Merged from:* SESS-27
* **Status (round 48):** built; the UDP part proven by one hidden two-game run. Pin: on the Steam transport the host pins the first guest's SteamID for the link session (session.ini pin_guest, default 1); a HELLO from another account gets REJECT pinned (reason 7, under K_hs) and one rate-limited log line; the UDP link does not pin (its credential is the code). Seal: in UDP mode every channel 4 (STX1 save transfer) message is sealed with AES-256-GCM through Windows CNG (stcoop/link_seal.hpp): keys seal-g2h / seal-h2g derived per session with the link's own KDF from K_psk and both nonces, a 96-bit nonce of a direction tag and a 64-bit counter (never reused: the counter is spent even when CNG fails), the AAD names the channel, an opened counter must be above the last; a message that does not open is dropped and counted; nothing goes in the clear when the seal is off. STX1 chunks are now at most 984 B (24 B of seal room; same-build peers only, as before). Redaction: every raw log line passes redact_rules.hpp (SteamID64 -> 7656119XXXXXX1234, public IPv4 -> a.b.x.x, DST1 codes hidden; loopback and private addresses shown), session.ini log_redact (default 1). Unit: st_link_security_tests 145 checks (GCM vectors TC13-16, seal, key schedule, pin, redaction). Proof `20261206-135440-two-games-link-seal` PASS: 1762768 B in 1792 sealed chunks, 4.9 s, sha256 equal, the redaction sample masked on both, no full SteamID in either log; saves unchanged, 0 game-server writes. Not run: the Steam pin with a second account (two PCs).

#### G25: Steam invite, Join Game and rich presence code exists with no callers

*UI & social; polish; effort M; confidence high.*

* **Now:** Players copy and paste the DST1 code. SetRichPresence, TakeJoinRequest and ParseJoinRequest are never called.
* **Approach:** Host: rich presence 'connect' and 'status'. Guest: handle the join request or +connect in the launcher.
* **Test:** Real two-PC: Steam Join Game opens the launcher Join with the code.
* **Evidence:** steam_owner.cpp:122, 263; steam_net_callbacks.cpp:142; steam_join_code.cpp:183, 237
* *Merged from:* SESS-28
* **Status (round 48):** built, unit-tested; the real two-PC Join Game not run. steam_invite (pure part steam_invite_rules.hpp): the host sets rich presence 'status' (a fixed line, never a name or code) and 'connect' = "+stranded_join <code>" only while it waits for its first guest (taken down once a guest is pinned or connected: the code is visible to every Steam friend); a guest sets 'status' only. Her side: a ds.exe Steam started with +stranded_join hands the code to the launcher (stranded_together\join-request.txt, read once, at most 5 min old) and starts it, then closes; a running co-op game takes 337 GameRichPresenceJoinRequested the same way and posts one native info-log line. The launcher's Join tab opens with the code filled in (core_text ParseJoinRequestFile, RealModel PollJoinRequest). session.ini steam_invite (default 1). Unit: st_link_security_tests (invite rules), st_launcher_core_tests (join-request file and the Join tab). Not run: rich presence on a friend's list, Join Game with the game closed and running (two PCs). A plain game with no co-op session runs no mod code: it ignores Join Game (quit it first). Skipped (native-UI rule): no in-game invite or join UI.

#### G118: Music: scripted songs, BGM phases, combat music and the DC music player are per world

*World; polish; effort M; confidence medium.*

* **Now:** Mission songs and BGM run on the host. Frozen mirrors never alert, so there is no combat music for her.
* **Approach:** Relay the host's cue or phase on SCN1. Drive her combat BGM from 'engaging her'. Optional 'listen together'.
* **Test:** Scripted song on the host: the same cue posted on the guest within 1 s.
* **Evidence:** docs/audio-research.md:78; grep bgm/music in native/mod: none
* *Merged from:* WORLD-18, EQ-30
* **Status (round 48):** not built: the BGM system needs RE first (not cheap). Leads recorded in docs/coop-session.md (G118 paragraph): MsgMissionBgmPhaseChanged / MsgDSUpdateBgm / DSBgmComponent / DSBgmManagerResource RTTI; the DC music player's DSGetMusicPlayerPlayingMusicId 0x143420D20 is a cheap pointer-chain read, but DSOpenMusicPlayerTrack 0x143421840 only sets a track's unlock bits (no play path for 'listen together' found). Open: the scripted cue / BGM phase relay, her combat BGM from 'engaging her', 'listen together' (opt-in, the user's choice).

#### G119: Wildlife is simulated separately in each world

*World; polish; effort M; confidence medium.*

* **Now:** Cosmetic: different animals in different places.
* **Approach:** The mirror pattern within 60 m, if ever wanted.
* **Test:** Animal census on both near a river.
* **Evidence:** shot_wire.hpp:495-499
* *Merged from:* WORLD-16
* **Status (round 48):** not built: cosmetic, "if ever wanted", and the user has not asked for it (needs the user's choice).

#### G120: The partner leaves no snow trench or footprints, always looks clean and dry, and Sam's particles float on invisible bones

*World; polish; effort M; confidence medium.*

* **Now:** No partner terrain stamping and no wetness, mud, tar or blood mirroring. Rain and dust particles stay on the hidden skeleton.
* **Approach:** Find Sam's wet, dirt and tar shader variables and send them in the look block. Stamp terrain at the partner's feet. Re-parent or suppress particles.
* **Test:** Echo in rain and in snow: screenshot comparison.
* **Evidence:** docs/real-partner-body.md:794; partner_source.cpp:23-25
* *Merged from:* WORLD-17, CRIT-06
* **Status (round 48):** partly built. partner_look (pure part look_rules.hpp, st_look_rules_tests 77 checks): each game reads Sam's look (the paint amounts through the game's own exported getters GetBlood/Muds/TarAllPaintValue 0x1426E68E0 / 0x1426E69D0 / 0x1426E6C60, the suit battery, the timefall wear 0x32D5AE44 and the skeleton's light entries, all byte-checked) and sends it as LOOK (SCN1 type 13, 54 B) to a partner whose CAPS carry the new kCap2Look (0x10000000); session.ini `look_sync` (default 1), debug action `look_sync`. Wet: needs nothing (the rain wetness is a global shader constant every character material reads, the partner body's included; the probe echo in rain, run 20261206-154536, shows both wet). Dirt / mud / tar / blood: logged only (the game paints Sam through his mesh-paint textures; no path to the partner body found). Not built: the terrain stamp / snow trench at the partner's feet (SnowInteractionSystem follow-position functions found, not wired) and the particles on the hidden bones.

#### G123: No likes between players; the guest's likes are silently dropped

*UI & social; polish; effort M; confidence medium.*

* **Now:** Mirrored structures are 'own' in both worlds, and her sendLike is dropped (correct for safety). There is no feedback.
* **Approach:** LKE1: her like becomes a local presentation-only like on the host (counter plus Sam's ReceivedLike line). A one-time banner explaining it.
* **Test:** The guest likes the host's ladder: '[like] rx 1', counter pop, 0 writes.
* **Evidence:** online_gate.cpp:221-230; docs/world-sync.md:109-114
* *Merged from:* UI-11, PS-22, WORLD-23
* **Status (round 48):** built and proven by one hidden two-game run. like_relay (pure part like_rules.hpp, st_like_rules_tests 113 checks): the guest's likes as LIKE (SCN1 type 12, 20 B) only to a host whose scene CAPS carry the new kCap2Like (0x8000000); her game's likes are read in the online gate's sendLike drop (the likes manager's queue entry as the sender's lookup 0x142E0BEB0 reads it). The host shows them presentation only: the game's own like counter pop (the HUD record 0x142E07580 builds, queued with 0x143092810), Sam's ReceivedLike line (at most every 30 s) and once a session one native info-log line (not a banner: the native-UI rule); his likes manager is only read, nothing goes to his save or the game server. session.ini like_relay (default 1); debug action like_relay. Proof `20261206-131847-two-games-like-relay` PASS: her test like -> his '[like] rx 1 (... 23 ms after she sent it): taken', the pop queued (the counter 476762 + 1, HUD queue 0 -> 1), ReceivedLike check 1 queued 1 (Sam's 'Feels good.' in the screenshot), the info-log line and the native like counter showing +1 over 476762 in the next screenshot, his counter 476762 3 s after each pop; two more summed (rx 2), no second line; saves unchanged, 0 game-server writes. Not run: a real like of hers through the gate's drop (her game sees the host's mirrored structures as her own: it gives no like to them; only another player's structure would), a full HUD queue, an older peer, two PCs.

#### G125: No voice chat between players

*UI & social; polish; effort L; confidence medium.*

* **Now:** voice_sync relays game lines only. Players use Discord or Steam.
* **Approach:** Document Discord and Steam voice in the launcher. A built-in option via ISteamUser voice plus a positional emitter only if wanted.
* **Test:** Two-PC only.
* **Evidence:** config.hpp:596-604; partner_voice.cpp
* *Merged from:* UI-05
* **Status (round 48):** docs only, as the approach says: docs/launcher.md "Talking to each other" (Discord or Steam voice chat beside the game). The built-in voice option (ISteamUser voice plus a positional emitter) is not built: only if wanted (the user's choice).

#### G128: Gadget looks: exo battery and broken state, stabilizer glide, hologram device

*Gadgets & bots; polish; effort S; confidence low.*

* **Now:** The partner's skeleton always looks fully powered. The glide is pose-only. Whether a hologram decoy item exists is unverified (RTTI only).
* **Approach:** Battery and broken state in the outfit block driving the emission parts. A glide state bit plus a prop. Hologram probe first.
* **Test:** The guest drains her skeleton and the host sees a dark emission.
* **Evidence:** exo_parts.hpp:19-25; pose_wire.hpp:88-106; grep Glider/FakeHolo in native/mod: none
* *Merged from:* EQ-13, EQ-21, EQ-20
* **Status (round 48):** the skeleton's light built and proven; the rest not built. LOOK carries her skeleton's emission (the game's own colour 0x0978E0A1 / intensity 0x2B11751D entries on the porter suit's parts 33 / 39 / 51) and the battery gauge (0x43FC0EA7, part 13); the host puts them on her exo carrier (or the Sam body's own parts) with gear_look's shader-variable set and reads them back. two-games-look (run 20261206-161536): both looks lit, read back yes; her `look_sync 4 0` (test: intensity 0) -> his carrier DARK, read back yes (shot 02 against 01 / 02b: the hip and knee glow off); her battery 0 -> his rx 0 %. Her game did not darken its own skeleton at battery 0 within 4 s, so a drained skeleton shows dark on his screen only when her game darkens it. Broken state: the game unequips a broken skeleton and the outfit's part bits already mirror that (not tested). Not built: the glide bit plus a prop (GliderControllerComponent found by name only) and the hologram device (RTTI and strings only, no probe in play).

#### G129: The partner's chosen character can be a second copy of a story NPC present in gameplay

*UI & social; polish; effort S; confidence low.*

* **Now:** partner_cutscene_hide acts only in cutscenes. Two Fragiles can stand side by side in in-engine scenes.
* **Approach:** When a matching NPC is within 30 m, fall back to the porter body or a hologram.
* **Test:** A story spot with Fragile present: no two identical characters in frame.
* **Evidence:** docs/real-partner-body.md:8119; docs/character-catalog.md
* *Merged from:* CRIT-07
* **Status (round 48):** Done, proven with a test double. npc_double (pure part presence_rules.hpp `StoryCode` / `LocationMatches` / `DoubleGuard`): once a second the receiver walks the World's entity list (byte-checked) for a shown entity, not the mod's own, within 40 m of a story-NPC partner body whose resource location names the same character; one within 30 m shows the partner as the porter body until none has been within 40 m for 5 s (`[double] guard on/off ...`, session.ini `npc_double_guard`, default 1; debug action `npc_double`). A terminal's stack of hidden character holograms (Mountain Knot) is not counted (only shown entities). Proven: `20261206-151738-two-games-presence` (a test double 10 m from her Fragile body on his game -> guard on, the porter body, guard off after 9.1 s, her Fragile body back; no false guard at the knot). Not run: a real story NPC double in gameplay (no seed with Fragile in gameplay known).

## M15: Two-PC test package: install, Steam networking, log collection

Size **L**. Needs: M1-M14. Added at your request (2026-12-05) as the final milestone; it takes over every part of M2 that can be built and proven on one PC.

**Goal.** Everything is packaged and ready for the first real test on two PCs with two Steam accounts: the other player installs it without help, the Steam connection is as proven as one PC allows, and either player can collect their logs with one click (or one double-click when the launcher will not start) and send them to you, as in Diamond Dogs Together.

**Why now.** All earlier proofs are one-PC UDP loopback runs. The first two-PC session must not be wasted on install trouble, a transport that never ran, or logs that are missing or truncated.

**Deliverables**

* A friend package: the release zip audited, a plain-language FRIEND-GUIDE.txt, install / update / uninstall checked on a scratch copy of the game folder, a version check between the two players (the version in the join code, one native line or a launcher message on a mismatch)
* Steam networking readiness (G07, G09, G10, G15, G08): send rate and buffer configured, a restartable transport, reconnect after a host relaunch (a host secret that survives re-Host), loss / jitter / bandwidth in the logs, impairment runs, and every one-PC proof of the Steam path that exists (ported ref-ddt transport tests, fakepeer, a loopback or socket-pair test), with the exact list of what only two PCs can show
* Log collection (G13): DDT-style Collect logs in the launcher's Tools AND a Collect-Logs.bat in the package; rotated mod logs (.prev, keep 3, size cap), a mod minidump, the game's crash report, launcher logs, session ini / record / link status, versions and file hashes, a system summary; redaction of SteamIDs, user names and join-code secrets; the zip named with role and time; after a crash the launcher offers Collect logs on its next start; a session header in the mod log
* Save backup restore in the launcher (G23), so the host can undo a bad session on his real save
* docs/friend-test.md: the step-by-step two-PC script with pass criteria and how to send logs, plus one final lean regression batch with the launcher-generated ini and a release dry run (nothing published until you ask)
* A concise README with a screenshot of both players together (made in a hidden two-game run, no dev overlay, no real names)
* v1.0.0 as a full, fully packaged release: version everywhere, player-facing release notes, the package and `release.ps1 -Version 1.0.0 -DryRun` passing, docs/release-1.0.md with the publish command (you publish it)

**Exit criteria**

* A clean install from the zip on a scratch game copy starts a Local test that links; uninstall restores the folder
* Collect logs (launcher and .bat) produces a redacted zip with every listed file, also after a forced crash
* The impairment batch passes at 200 ms, 60 ms jitter and 3 % loss
* The Steam path's one-PC proofs pass, and docs/friend-test.md lists what is left for two PCs

**Risks**

* The Steam transport drops messages from its own id, so the real Steam path between two accounts can only be proven on two PCs

#### G130: The package is not checked for a friend's install

*Session; blocker; effort M; confidence high.*

* **Now:** tools/package.ps1 and release.ps1 build the zip, but no clean install, update or uninstall from it is tested, and there is no plain guide for the other player.
* **Approach:** Audit the zip, test install / update / uninstall on a scratch game copy, write FRIEND-GUIDE.txt, put the mod version in the join code and refuse or warn on a mismatch (native line or launcher message only).
* **Test:** A clean install from the zip links in a Local test; uninstall leaves the game folder as before.
* **Status (round 49):** done. (1) Audit: the zip is the exe and the dll at the root and everything else under
  `stranded_together\` (the only layout every released updater accepts): package.json, README.txt, THIRD_PARTY_NOTICES.txt,
  the new FRIEND-GUIDE.txt, Collect-Logs.bat/.ps1 and the new Uninstall.bat/.ps1; no game-derived file (Fragile's textures are
  extracted on the player's PC). package.ps1 now audits the stage before zipping: exactly that list, ASCII text files, no
  file (binaries included) holding the builder's user name or profile path, no text file naming testenv / devdash paths
  (negative-checked once). (2) Built locally, never into `dist\` (it holds the released 0.51.0 zip of the same number):
  StrandedTogether-0.51.0.zip, build 0.51.0+3f0a51-87, 10 entries, verify-zip ok. (3) `tools\Test-Package.ps1` on a scratch
  copy of the game folder's own files: install, `--selftest` (mod matches package.json), `--write-session local-test`,
  `--collect-logs`, Collect-Logs.ps1 in PowerShell 5.1, Uninstall.bat leaves the folder hash-identical (also with kept save
  backups, a disabled mod, a foreign winhttp.dll kept, refused while the launcher runs); in the real game, `Start-TestRun.ps1
  -PackageDir` deploys the package's own DLL and launcher ini: hidden `20261206-194359-two-games-package-local-test` PASS
  (both games build 0.51.0+3f0a51-87 = package.json, CONNECTED, save to the guest, both in the world, partner bodies; saves
  unchanged, 0 writes, stats guard on). (4) Update path run for real, not only unit tests: the released 0.50.0 (its updater is
  0.51.0's, unchanged) installed in a scratch folder updated itself to this build through `--update-feed` (loopback) `--update-now`
  on a private desktop: checked, start, installed, handed_over, the new launcher's update=finished, every file matches, no
  leftovers; then Uninstall.bat, folder as before (20/20 checks). (5) FRIEND-GUIDE.txt (tools/launcher; requirements, install,
  Join, what to try, Collect logs, limits, update, uninstall). (6) Version check: the game's Steam Join Game / invite code now
  carries `#<version>` too (link::BuildJoinCode; InviteOf keeps the host's version when handing it to the launcher), and the
  Join tab refuses a code without a version ("comes from an older Stranded Together than yours (x.y.z) ...", every code of
  0.52+ has one) as it refuses another version: one launcher line before launch, nothing silent (st_launcher_core_tests
  1206/1206). Not covered: a fresh PC without developer tools (the CRT is static), SmartScreen on a downloaded zip,
  antivirus, a 0.51.0 launcher pasting a 1.0 code (it cannot parse `#1.0.0` and says "The part after @ is not a Steam
  account": its own update banner and the guide's "same version" cover it).

#### G131: Steam networking never ran end to end

*Session; blocker; effort L; confidence medium.*

* **Now:** See G06, G07, G08, G09, G10 and G15 (M2): no send-rate config, no restart, no reconnect after a host relaunch, thin diagnostics, impairment tested for vehicles only.
* **Approach:** Build those parts of M2 that need no second PC, and every one-PC proof of the Steam path available.
* **Test:** Unit tests, impairment runs, the Steam path's one-PC proofs; two PCs for the rest.
* **Status (round 49):** transport part done (G07, G09, G10, G11's version text, G15 above). One-PC proofs: ref-ddt's transport and accept-policy tests ported (st_steam_transport_tests, 500 checks); in the real game, the Steam selftest op on the user's logged-in client: an in-process CreateSocketPair with two of our transports (500/500 frames, 64/64 reliable), SendMessageToUser to our own SteamID delivered within one process, and therefore two of our transports on the Messages leg (the link's real leg) end to end through our own SteamID (300/300 frames, 32/32 reliable, the quick status read): hidden `20261206-185010-two-games-link-stats` PASS. Not possible on one PC: two processes on one account (one identity), relay vs direct, NAT, real loss, the send-rate effect on a real route, reconnect after a host relaunch over Steam.
* **Status (round 49, impairment part):** G08 done at the -net profile (200..320 ms round trip, 60 ms jitter each way, 3 % bursty loss each way): five -net scenarios PASS once each (join + save transfer + ride, story follow save, link pull and reconnect, camp ownership, delivery hand-over; see G08). Measured: save transfer 25.2-28.0 s for 1.76 MB, follow 20.2 s, reconnect 0.2-0.4 s after a pull ends, camp flip-flops 0 (at most 1 change a minute). Nothing in the mod's time rules needed changing; the save transfer's window bound is documented (over 30 s beyond a ~300 ms round trip).

#### G132: Logs are hard to collect and lose crash evidence

*Session; blocker; effort M; confidence high.*

* **Now:** Collect logs exists in the launcher (core_install.cpp CollectLogs) but the mod log is truncated on relaunch (G13), there is no minidump, no .bat when the launcher fails, and no crash prompt.
* **Approach:** Port Diamond Dogs Together's Collect-Logs (ref-ddt docs/friend-test.md "Collect-Logs") to this mod's files, with rotation, a minidump and redaction.
* **Test:** A forced fault in the tick, then Collect logs from both the launcher and the .bat: every file present and redacted.
* **Status (round 49):** built and proven. The mod: log rotation and cap, the session header ([session] lines: build, role, host_save, session.ini's keys masked, Windows, GPU; the partner's build and caps as `[session] peer:` lines), the minidump (see G13). The launcher: Tools > Collect logs makes `stranded-together-logs-<host|guest|local|none>-<stamp>.zip` on the Desktop (Documents as fallback) with the current and rotated mod logs of the mod folder and both Local test instances, the launcher logs, session.ini / session.last.ini, link-status.json, session-record.json, package.json, join-request.txt, error.txt, settings.cfg, the minidumps' notes, `manifest.txt` (installed files, SHA-256 against package.json and the tested ds.exe / steam_api64.dll), `saves.txt` (the sandbox's names and sizes only) and `summary.txt`; minidumps listed, packed only with the 'Include crash dumps' box (default off; they may hold identifiers); every text through Redact + the Windows user name (SteamIDs 7656119XXXXXX+last 4 incl. 765612..., public IPv4 a.b.x.x anywhere, DST1 codes, secrets, invites, e-mail, X:\Users\<user>). The crash card on the next start after a new dump or error.txt (once; Collect logs or Dismiss). `StrandedTogether.exe --collect-logs [--out <dir>] [--game-dir <dir>] [--include-dumps]`. `stranded_together\Collect-Logs.bat` + `Collect-Logs.ps1` (PowerShell 5.1, ASCII, CRLF) in the package do the same without the launcher (under stranded_together\ because the updater takes only the exe, the dll and stranded_together/* from a release zip). Tests: st_log_rules_tests 86/86, st_launcher_core_tests 1184/1184, st_launcher_update_tests 216/216; hidden `20261206-180202-two-games-crash-test` PASS, then `--collect-logs` and the .ps1 on a scratch copy of that run's files: 13 entries each, no full SteamID, user name, secret or code in any. Not done: a crash notice in the game (the native-UI rule: the launcher says it).

#### G133: Host save backups have no restore path

See G23 (M2). Built here so the first two-PC session on the host's real save can be undone.

* **Status (round 49):** built (unit-tested, no hidden run: launcher only). Launcher Tools > **Save backups**: the host backups newest first (time, Before co-op / Before a restore (undo), slots, size; another Steam account's greyed out), Restore... asks once, refused while any ds.exe, a session, the Local test or an update runs. `core::RestoreHostBackup`: the account folder backed up first (`backup.json` `"reason":"restore"`, `"from"`; the restored backup never pruned), then the account folder becomes exactly the backup's (Steam's `steam_autocloud.vdf` kept, `remotecache.vdf` and every other folder untouched) by a copy beside it and two renames (a failed rename puts the old folder back; an interrupted one is repaired next time), compared by SHA-256; refused with nothing changed for a link, another account's backup or a name that is not ours. `launcher.log` `save_restore ok=1 from=<stamp> undo=<stamp> ... verified=1` (no account or path). Tests: st_launcher_core_tests 1278/1278 (new `HostSaveRestore`: own temp LOCALAPPDATA and game folder, real junctions, the undo restore byte-identical to the folder before, the model's rows and refusals); screenshot scene `46-tools-save-backups`. Docs: coop-session.md "Undo a session", FRIEND-GUIDE.txt 7, launcher.md. Not done: the optional session-end summary of mod-made content in the save.

#### G134: No two-PC test script

*Session; major; effort S; confidence high.*

* **Approach:** docs/friend-test.md (checklist, pass criteria, how to send logs), the final lean regression batch, a release dry run.
* **Status (round 49):** done except the release dry run (left to G136). (1) docs/friend-test.md: the two-PC script for you and your friend in the order to run it (see G06), each step with what to do, the pass criteria, what it proves and what to watch for; what to write down; Collect logs on both PCs and sending both zips; a table of the log lines to read; what one PC could not prove (from G130 / G131 / G132: the Steam route between two accounts, relay vs direct, NAT, real loss, send_fail under a real burst, reconnect after a host relaunch over Steam, the transport restart, pinning and invites, a real version mismatch, a real crash's dump, a fresh PC, Steam-side impairment); the M2 items not built (G12, G14, G16-G20, G22) so they are not filed as bugs; the G21 ship/kill proposal (see G21). The hand-over (G69) and her delivery for him (G67) have no in-game trigger (the debug op only), so the script skips them on two PCs. Pointers in coop-session.md and testing.md. (2) Final lean regression, nine protected two-game scenarios once each with the launcher-generated ini (`m15-g134-regression`): launcher-local-test, gate-writes, enemy-camp, catcher-finish, host-pays, guest-gameover, follow-save, delivery, boss-puppet-story: 9/9 PASS on the first run, nothing to fix; saves unchanged, 0 game-server writes, the stats guard on, no fault line (docs/hidden-testing.md "Round 49 M15 G134"). (3) A clean full rebuild of every target (no compiler warning; the two known LNK4104 export notes) and `ctest -C Release -E "e2e|probe_private"` 109/109.

#### G135: The README is long and has no picture of the two players

*Presentation; minor; effort S; confidence high.*

* **Approach:** A concise player-facing README (what it is, a screenshot of both players, install, Host / Join, what is synced, limits, logs, uninstall); developer material moved to a short section or docs/development.md.
* **Status (round 49):** done. README.md rewritten for players (319 -> 134 lines): what it is, the screenshot of both players near the top, requirements, install, Host / Join, a short 'What is synced' list, known limits (honest about the partly shared bosses and the guest's Steam stats), Collect logs, undo a session, uninstall, links (FRIEND-GUIDE.txt, docs/friend-test.md, docs/coop-session.md, docs/launcher.md) and a short 'For developers' section. The old README's developer material (how it works, build, tests, the Debug page, dev tools) is kept in the new docs/development.md, its per-feature notes as written (links adjusted) in the new docs/features.md; every relative link checked. Screenshots from the new hidden scenario `two-games-readme-shot` (launcherini local-test, 1920x1080 through `-SettingsCfg` / `-GameSettings`, clear sky and 10:00 from the host, both at the river SW of Lake Knot City, the guest 2.4 m to his left, both cameras round to the fronts): exploration `20261206-203616` (4 places) and `20261206-204432` PASS; `docs/images/readme-two-players.png` (the host's view, 'Guest' over Fragile) and `docs/images/readme-both-views.png` (the same moment on both screens). No real name, SteamID, F9 menu or dev overlay on screen; the game's own HUD stays. docs/hidden-testing.md 'Round 49 M15 G135'.

#### G136: v1.0.0, the first full release

*Release; blocker; effort S; confidence high.*

* **Approach:** Version 1.0.0 everywhere, release notes for players, the package and the release dry run passing, docs/release-1.0.md with the exact publish command. You publish it.
* **Status (round 49):** ready for you to publish; nothing committed, tagged, pushed or published. (1) Player release notes in `dist\notes-next.md` (git-ignored, ASCII, CRLF, not starting with '## Changes since'): what 1.0 is, playing together, a first two-PC session, sending logs, known limits, the open choices; no round numbers; the first two lines fit the launcher's update card (139 characters). (2) 1.0.0 flows from the one CMake project line the release bumps (build id in both binaries and the HELLO, package.json, the launcher's Version line, the join code's `#1.0.0`); the updater's SemVer puts 1.0.0 above 0.51.x (new checks in st_launcher_update_tests, 221/221: `IsVersionNewer("1.0.0", "0.51.0+3f0a51-87")`, a v1.0.0 / v0.51.0 / v0.50.0 feed). (3) `release.ps1 -Version 1.0.0 -DryRun -Notes ...` PASS on the first run in a throwaway clone holding the working tree as one local commit (preflight refuses this checkout's uncommitted work): fresh build of every target with no compiler warning, ctest 111/111, the G130 audit, verify-zip ok, `StrandedTogether-1.0.0.zip` 5,131,556 bytes (build 1.0.0+4e81675-87), CMakeLists.txt put back; the zip re-scanned (10 entries, no private or dev-only file). `Test-Package.ps1 -OldZip dist\StrandedTogether-0.51.0.zip` 20/20 with the released 0.51.0 launcher updating itself to 1.0.0. (4) docs/release-1.0.md: the checklist (commit everything, the untracked files to decide on, CRLF, gh auth, the per-window `GIT_CONFIG_COUNT` credential helper `!gh auth git-credential`), the exact command `.\tools\release.ps1 -Version 1.0.0 -Notes (Get-Content -Raw dist\notes-next.md)`, what it does, the dry run's results. The dry-run zip and notes are kept in `dist\dry-run-1.0.0\` for an optional two-PC test (never upload it).

## Gap index by area

**Cargo & orders**

* G67 (major, M9): The guest's deliveries (standard, premium, lost cargo, story) never count: no delivery relay, grade, likes or connection credit
* G68 (major, M9): Dropped, placed, thrown, spilled and lost cargo exist only in one world
* G69 (major, M9): No hand-over: players cannot give cargo, gear or PCCs to each other or carry one order together
* G73 (major, M9): MULE cargo theft: the host's MULEs cannot rob the guest, and her own MULEs rob only her sandbox
* G70 (minor, M9): Lockers, postbox contents and MULE-post or camp loot are per world (duplicates and losses)
* G72 (minor, M9): Recycling and terminal material storage are per world

**Combat & bosses**

* G37 (major, M4): A real player death in combat with enemy sync has never run
* G87 (major, M11): The all-or-nothing enemy fingerprint gate and actor-id keyed mirrors break with mission spawns and reinforcements
* G88 (major, M11): Demens (terrorist) camps have never run with enemy sync
* G90 (major, M11): Corpses, necrosis and incineration are per world
* G91 (major, M11): Real strand and bola tie-ups on mirrors are unproven; tied MULEs get up after about 22 s
* G92 (major, M11): Guest melee, tackles, vehicle rams and thrown cargo on mirrors are untested
* G94 (major, M11): No co-op pause policy: menus, the map or a pause over 3 s hand fights back; ownership breaks on host saves and two camps
* G101 (major, M12): Throwables and projectiles are invisible on the other screen (grenades, launchers, bola rope, sticky gun, smoke, hematic grenades, decoys, thrown cargo, MULE spears)
* G104 (major, M12): Scripted BT encounters in missions exist only on the host
* G105 (major, M12): Open-world catcher fights after a capture are not shared
* G106 (major, M13): Boss infrastructure knows only Cliff and Higgs (no Titan or catcher link profiles, census or pairing)
* G107 (major, M13): Story catcher bosses are not shared: Octopus (Order 16, m130, Episode 2, area 100), Quad / lion (Order 46, m430, Episode 5, bt213 area 200), Whale (Order 68, m640, Episode 12, area 100)
* G108 (major, M13): Titan fights are not shared: Higgs part 1 Titan (Order 64, m610, Episode 9, area 400), Amelie's Beach (Order 69, m650, Episode 13, area 600)
* G109 (major, M13): Higgs story fight (Order 65, m615, Episode 9): the puppet is proven only on the rematch; tar phase, fistfight, gimmicks and cutscenes are missing for the guest
* G110 (major, M13): Cliff WW1, WW2 and Vietnam (Orders 39, 54 and 67; m320, m500, m630; areas 500, 510, 520): shared only by test hits; real fight, end and cutscenes unproven
* G89 (minor, M11): The guest's lethal rounds are silently refused in the open world
* G93 (minor, M11): MULE melee relay gaps (push 0x15E, ElectricZone 0x17B, grabs, tackle 0x171, spears)
* G95 (minor, M11): Stealth and detection are per player: stealth-breaking levers, sensor poles, alert zones, cargo sensing, smoke and noise
* G97 (minor, M11): The guest gets no hit feedback on mirrors (no hit marker, pain voice or stagger); only the nearest 6 are posed
* G98 (minor, M11): Bullet replay leftovers: replay noise alerts her MULEs, rounds stop on frozen mirrors, no muzzle flash, cargo and BT hits unproven
* G100 (minor, M11): Knocked-out or tied MULEs carried as cargo are not drawn or shared
* G103 (minor, M12): The host's BTs do not sense the guest; the partner cannot rescue or react
* G111 (minor, M13): War-section gimmicks run separately per world (airplanes, shell launchers, fixed guns, mortars, napalm, towers); wave soldiers spawn 20-60 m apart
* G113 (minor, M13): DC rematches and Frange VR combat are not synced (except the Higgs rematch puppet)
* G96 (polish, M11): Single-MULE take anomalies (walk-away to a fixed spot near 1650, 1092; slow notice from behind)
* G114 (polish, M13): The guest has no boss UI and cannot land a killing blow

**Gadgets & bots**

* G75 (major, M10): Buddy bots and delivery bots (DC) are not synced: each world runs its own copy of every saved bot
* G76 (major, M10): Floating carriers: deploying, pulling, riding downhill and hitching to vehicles are not synced
* G77 (minor, M10): Cargo catapult launches and landed pods (category 15) exist only in the launcher's world
* G78 (minor, M10): Catapult, jump ramp, chiral bridge, 30 m and 45 m bridges and the safe house are shared by category rule only and never built in a run
* G79 (minor, M10): Structure-sync leftovers: no refund for refused builds, one print at a time, ladder pick-up arbitration, evictions and decay unproven, contributor names
* G86 (minor, M14): Odradek scan marks are not shared (only the wave is)
* G102 (minor, M12): Held gadgets missing from the receiver's inventory are not drawn; the maser gun is unclassified
* G128 (polish, M14): Gadget looks: exo battery and broken state, stabilizer glide, hologram device

**Infrastructure**

* G26 (major, M3): Story library has no seeds for Episodes 3-14 or cargo-heavy points
* G27 (major, M3): No cargo test path: dev_give refuses cargo, and no delivery, order or locker scenario exists
* G30 (major, M3): No end-to-end playthrough plan; run evidence is pruned after 3 days
* G05 (minor, M1): The host's real-use gate rules never run in a game (hidden runs drop everything)
* G28 (minor, M3): No census actions for bots, carriers, world cargo and collectibles; cargo actor ids differ between worlds
* G29 (minor, M3): story_order resolves a main Order No. to a 25xxx record instead of the in-progress one

**Mission cargo**

* G50 (major, M6): The guest spawns with a duplicate of everything the host carries, mission cargo included, at every load
* G51 (major, M6): The Episode 1 Order 2 corpse (body bag to the incinerator) is duplicated, never drawn on the partner, and can resolve or fail alone
* G52 (major, M6): Bombs and hazardous cargo (the nuke in mission 00270, BombBarrel and Danger cargo) are duplicated with their own timers
* G53 (minor, M6): Living cargo and carried NPCs (LivingThing contents, Mama in 00430, the artist in 00240) are not drawn and are duplicated
* G54 (minor, M6): The partner's cargo is drawn approximately; real terminal cargo never seen; Delicate (case 13) never drawn
* G55 (minor, M6): Cargo condition, contents rules and wear are judged separately per world and never shown on the partner

**Player state**

* G31 (blocker, M4): Guest death in the open world: the Seam has no co-op handling, and her KnotSpace blocks the host's follow saves
* G32 (major, M4): Guest Game Over, Retry and Continue (including mission Game Overs) are invisible to the session and may soft-lock or load a stale state
* G33 (major, M4): Holds block the guest's input for up to 10 min while her world keeps running (host Knot Space or Game Over, unfollowed host cutscenes)
* G34 (major, M4): Host Retry and repatriation: the guest is sent to the newest autosave, not the host's checkpoint, and the real path is unmeasured
* G35 (major, M4): A faint (knocked out by MULEs) moves the player about 2 km away with no follow and no notice
* G39 (major, M4): Starting from New Game and the Prologue is unproven
* G62 (major, M8): The guest's loadout and gains reset to a copy of the host's Sam at every load
* G38 (minor, M4): Voidouts are a blast on the other screen only; craters are never shared
* G63 (minor, M8): Resource duplication: the guest pays from a refilled copy of the host's materials, crystals and PCC
* G64 (minor, M8): BB state: the mirror may stress the host's BB; story BB states and the pod look are not shared
* G65 (minor, M8): Private room: what the partner sees, room exit, and room gains thrown away
* G66 (polish, M8): F9 Player-tab Heal, Teleport and time of day work on the host's real save

**Session**

* G01 (blocker, M1): Guest's game-server writes are only logged, not dropped (mission progress, order, rankings, wasted cargo, recycle, strand, highway devote, profile)
* G06 (blocker, M2): Never played on two real PCs over Steam with two accounts
* G02 (major, M1): A guest with 'Share structures' off gets no online gate at all
* G07 (major, M2): Steam send rate and buffer never configured; no global bandwidth budget
* G08 (major, M2): Network impairment tested for vehicles only
* G09 (major, M2): After a host crash or relaunch the guest can never reconnect (a new secret on every Host)
* G13 (major, M2): Crash evidence is lost: log truncated on relaunch, no minidump, emergency stop only unit-tested
* G14 (major, M2): CPU, frame-time and memory cost of all sync systems unmeasured
* G16 (major, M2): The PlayStation pad (your DualSense Edge) bypasses the mod's input blocks, and the F9 menu is keyboard-only
* G21 (major, M2): Off-by-default and probe-only features need a ship/kill decision before real players
* G03 (minor, M1): Steam achievements and stats on the guest's account from the host's story (follow loads, sandbox completions, boss fights)
* G04 (minor, M1): The guest's game pulls its own online world (others' Net structures, signs, lost cargo) with her account
* G10 (minor, M2): A Steam transport fault or resolve timeout kills the link for the rest of the run
* G11 (minor, M2): In-game reasons for a link rejection are missing, and update coordination is weak
* G12 (minor, M2): Partner leave and drop notices are thin; no in-world Leave
* G15 (minor, M2): Link diagnostics: no loss, jitter or bandwidth; 'connecting' never escalates
* G17 (minor, M2): Platform, overlay and install matrix untested (Steam overlay, fullscreen, HDR, GPUs, AV, non-ASCII paths, Win10, Proton, Epic store)
* G18 (minor, M2): Edge cases: several Steam accounts on the host PC, the host's read racing the game's own save rename, the title-ready time rule
* G19 (minor, M2): No cross-feature desync digest or one-button resync
* G20 (minor, M2): Late join into special host states (section, boss, cutscene, vehicle, private room)
* G22 (minor, M2): Players cannot switch sync systems or co-op rules: the launcher regenerates session.ini on every launch
* G23 (minor, M2): Host save backups have no restore path
* G24 (polish, M14): The join code is the only credential, UDP mode is unencrypted, and the raw log shows the peer IP and SteamID

**Story & missions**

* G40 (major, M5): The host's accepted and in-progress orders are never relayed or shown to the guest
* G41 (major, M5): The guest can accept and complete orders alone in her sandbox (lock off by default, main orders only, unproven)
* G42 (major, M5): Story follow depends on the host's next save; a mission start never arms it and nothing prompts a save
* G45 (major, M5): Mission steps run separately in each world; a guest ahead of the host fires arrival scripts alone; a loaded mission runs twice
* G46 (major, M5): Order timers and outcomes are separate per world and invisible to the partner
* G48 (major, M5): Only 51 of 611 cutscene networks are followable; radio calls, telops, BB flashbacks and in-field dialogue never reach the guest
* G43 (minor, M5): After 120 s the story-follow cap loads into boss fights, the result screen, terminals, rides, radio calls, the private room or a fight
* G44 (minor, M5): Standard orders, connection stars, prepper joins and chiral network coverage do not arm story follow
* G47 (minor, M5): Followed cutscenes drive the guest's own copy of the mission graph (next orders, granted items, writes)
* G49 (minor, M5): Build orders: world_anim=645 fires the mission event in both worlds; material drops into construction areas are not shared
* G112 (minor, M13): Scripted story content beyond the follow: TarBelt and Annihilation (m590), Heartman's hourglass (m510), the DC factory (m800-820), the ending (m660, Order 70, Episode 14)

**UI & social**

* G59 (major, M7): The partner is not on the map or compass, there is no off-screen indicator, and route pins are not shared
* G60 (major, M7): No pings, quick-chat or text chat
* G36 (minor, M4): No partner status: health, blood, stamina, BB, cargo condition, battery, down
* G122 (minor, M14): Partner activity is not shown (menu, terminal, paused, map); tags stay over the weapon selector; photo mode untested
* G124 (minor, M14): No partner subtitles by default, Fragile is silent, and the mod UI is English-only with no CJK glyphs
* G126 (minor, M14): Difficulty and settings are not matched between the two games
* G127 (minor, M14): Rankings, DC racing, firing range and Bridge Link have no co-op meaning
* G25 (polish, M14): Steam invite, Join Game and rich presence code exists with no callers
* G74 (polish, M9): No co-op credit or result summary after deliveries
* G123 (polish, M14): No likes between players; the guest's likes are silently dropped
* G125 (polish, M14): No voice chat between players
* G129 (polish, M14): The partner's chosen character can be a second copy of a story NPC present in gameplay

**Vehicles**

* G71 (major, M9): Cargo in shared vehicles is per world (props only); loading and unloading are not shared
* G82 (major, M10): Garage lifecycle: storing, the stock, fabricate, repair, recycle and the lift are unproven or unsynced
* G99 (major, M11): MULE trucks: rams on the guest, MULE exits, player-stolen MULE trucks, chases
* G83 (minor, M10): A shared vehicle's battery is not copied between worlds
* G84 (minor, M10): Long-trip leftovers: driving out of streaming range, persistence across a real save and reload, native lamps and sounds
* G85 (minor, M10): Other players' online vehicles are dropped from both worlds while vehicle sync is on

**World**

* G57 (major, M7): Fast travel is not followed in either direction
* G58 (major, M7): No landing spot in open regions or next to the host's vehicle; no arrival point for Frange 700 or nightmares 1100/1200/1400
* G80 (major, M10): Auto-paver roads are not shared (a road built by the host is missing for the guest; her devotes are lost)
* G61 (minor, M7): Players far apart run unsynced worlds with no 'too far' indication
* G81 (minor, M10): Signs (the game's player-to-player messages) are not shared
* G115 (minor, M14): Time of day is not synced
* G116 (minor, M14): Scripted mission weather may not be in the WX rows (for example weather_after_whale_battle)
* G117 (minor, M14): Collectibles and pickups (memory chips, crystals, cryptobiotes, material caches, supplies) are consumed per world
* G121 (minor, M14): Facility lifts, gates and doors react only to the local Sam
* G118 (polish, M14): Music: scripted songs, BGM phases, combat music and the DC music player are per world
* G119 (polish, M14): Wildlife is simulated separately in each world
* G120 (polish, M14): The partner leaves no snow trench or footprints, always looks clean and dry, and Sam's particles float on invisible bones

## Dropped or corrected during verification

* PS-01/PS-03/PS-25 'drowning' as a death source: refuted. In DS deep water knocks Sam over and carries cargo away but does not kill him [from general game knowledge]. Kept the gap, dropped the claim.
* STORY-19 'area 1400 is Heartman's lab': wrong game fact. 1400 is nightmare 4 (the 20610 arena, scene_rules.hpp:113-117). The Heartman part is kept in G112 as open-world, per-world logic.
* COMBAT-18 'weapon 92 rounds not shown on the other screen': already fixed in round 21 (wide attack ids, shot_wire.hpp:43-49). The rest of the gap is kept in G98.
* SESS-03 'save transfers get larger late in the game': refuted. A real 100% save is about 1.7 MB (save_xfer.hpp:52). The bandwidth part is merged into G07.
* BOSS-11 'kGsCatcherNoDamage rename debt': already paid (kGsPlayerDied, boss_rules.hpp:461-466).
* World-sync.md:573 'no inventory-add path' (EQ-22, CARGO-14, UI-29 runtime questions): stale. CreateAndAddBaggageToPlayer (0x142CD1440 / 0x142CD6A60) is used by dev_give. Recorded as a doc fix, not a gap.
* PS-03 'the guest gets no banner when the host is down': refuted. SectionHold shows the Knot Space and Game Over banners (scene_rules.hpp:1398-1405). Only the reverse direction and the hold side-effect remain (G33, G36).
* UI-31 'the guest cannot tell a host quit-to-title, and a version mismatch is not shown in game': refuted for those two cases (coop_session.cpp:2138-2203). The rest is merged into G12.
* STORY-15 'the guest keeps playing during an uncatalogued host cutscene': refuted, she is held. Merged into G48 and G33.
* STORY-27 'riding blocks the follow': refuted, it only delays it with a banner. The arrival-point part is merged into G58.
* STORY-26 'Frange follow broken': downgraded. It lands at the host's fresh on-foot pose and lacks only a fallback point (G58).
* ENEMY-07 'stealth broken in normal play': narrowed. The levers act only on debug-forced single takes. Kept as a minor item in G95.
* PS-07 'broken': reclassified as a balance choice (G63, decision).
* SESS-32 'Ep 2 corpse delivery': mislabel. The corpse delivery is Episode 1, Order 3 (id 30; round 37 G26: Order 2, ep1-order02, is the morphine delivery before it).
* PS-23 and UI-15 'a real Bridge Link list entry and strand contract with the partner': out of scope, because they are server-backed. Only a session-only overlay row is kept in G127, and contributor names in G79.
* Out of scope by the user's earlier decision and not re-opened as gaps: Higgs phase 4 (his shots at the guest) and the puppet life line. Listed under decisions instead.
* MULE truck side seats (removed in round 31 at your request): not re-raised.
