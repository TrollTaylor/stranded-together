// Debug-menu plumbing shared by the overlay (render thread) and the mod's tick
// (game main thread, st::sync::Tick):
//
//   render thread  --Queue(Request)-->  [locked queue]  --Drain on tick-->  handler (game thread)
//   tick thread    --Publish(Snapshot)--> [locked copy] --GetSnapshot-->    menu (render thread)
//
// The menu never touches game memory: everything it shows is a copy the tick
// published, and everything it does is a request the tick executes.
//
// Adding an action: one enum value below + one row in kRows (debug_actions.cpp)
// with its handler there. Game-side work lives in game_actions.cpp (st::game). The menu lists rows by tab, so most actions need no
// menu code at all.
#pragma once
#include <cstddef>
#include <cstdint>

#include "game_actions.hpp"

namespace st::debug {

enum class Action : std::uint8_t {
    respawn_partner,      // what F7 does: remove the partner, spawn again next frame
    remove_partner,       // remove and hold spawning until "respawn"
    show_partner,
    hide_partner,
    set_echo_tuning,      // f[0] = echo delay (s), f[1] = sideways offset (m)
    set_verbose,          // flag
    log_positions,        // what F6 does
    log_partner,          // partner entity details (type, flags, components)
    log_status,           // the whole snapshot to the log
    teleport,             // v = x, y, z; i = game::TeleportMode (0 = place, 2 = snap to ground from x, y)
    teleport_to_partner,
    unstuck,              // teleport to the game's recorded safe ground position
    heal,                 // f[0] = amount (0 = to max health)
    set_time_of_day,      // f[0] = hours [0, 24)
    set_day_night_cycle,  // flag = cycle enabled (false = time frozen)
    voice_ping,           // partner echo voice line; i = line number from 1 (0 = next in turn)
    copy_diagnostics,     // status + game diagnostics to the clipboard and the log
    holo_catalog,         // v[0] = first index, v[1] = count, v[2] = distance in front of Sam (m, 0 = default)
    clip_survey,          // loaded animation clips with root motion / on Sam's skeleton, to the log
    anim_census,          // v[0] = radius m (0 = all), v[1] = tag, v[2] = scan bits (1 anim/humanoid, 2 places)
    pose_dump,            // v[0] = tag, v[1] = frames (1..8), v[2] = delay ms
    pose_scan,            // v[0] = tag: world-space float triples near Sam + Skeleton refs (worker thread)
    look_at_body,         // v[0] = index in the last census, v[1] = distance m (0 = 4 m)
    snap_teleport,        // v = x, y, z (z 0 = 500): PlaceOn mode 2 (snap to the topmost surface)
    real_probe,           // real body (docs/real-partner-body.md): player ref path/GUID order, manager, Sam's model
    real_spawn,           // v[0] = body id (body_table), v[1] = distance m, v[2] = 1 mirror Sam's live pose
    real_remove,          // remove the debug real body
    real_names,           // Sam's and the body's 77 joint names
    real_stats,           // pose hook counters + partner-vs-published check
    real_mirror,          // v[0] = 1 on / 0 off: the debug body copies Sam's live pose
    real_control,         // v[0] = n: the n-th streamed-out collectors item through the same path+GUID route (control)
    self_view,            // v[0] = 1 on / 0 off, v[1] = body id (0 = my_character), v[2] = follow (1 Sam's update, 2 the body's, 3 tick, 0 unchanged)
    real_outfit,          // v[0] = 0 log, 1 dress the slot's Sam body like our Sam, 2 exos v[1] + suit colour v[2], 3 override off,
                          //   4 (hidden tests on scratch saves only) set our own Sam's suit colour byte to v[1]
    name_tags,            // v[0] = 0 normal, 1 self test (a tag above your own Sam), 2 log the camera, 3 tags off (v[1] 0) / on (1)
    collision,            // v[0] = 0 log, 1 off (v[1] 0) / on (1), 2 per-tick distance trace for v[1] ms, 3 pin the partner v[1] m
                          //   ahead (0 = follow again), 4 reconfigure: layer v[1] (9/10), type v[2] (0 rigid body, 1 proxy)
    gear,                 // v[0] = 0 log, 1 partner props off (v[1] 0) / on (1), 2 self-view props off / on, 3 test: only the first v[1]
                          //   cargo pieces (-1 all; hidden tests only), 4 our own gear on the debug body off / on
    smooth,               // v[0] = 0 log, 1 smooth feature mask v[1] (0..7, realbody::kSmooth*), 2 frame cap v[1] fps (0 off),
                          //   3 record a per-frame sequence of v[1] ticks to the log (docs/real-partner-body.md section 3.5)
    audio_probe,          // v[0] = 0 summary, 1 dump, 2 test situation v[1], 3 player components, 4 reset (audio_probe=1; docs/audio-research.md)
    self_voice,           // v[0] = 0 log, 1 mute off / on v[1] (when armed), 2 the cargo menu figure says line list v[1] (session.ini self_voice)
    voice_sync,           // v[0] = 0 log, 1 play sentence v[1] on the partner's talking entity, 2 test: send as Sam v[1] 0/1, 3 rebuild the map
                          //   (session.ini voice_sync=1; docs/audio-research.md section 15)
    sound_sync,           // v[0] = 0 log, 1 verbose v[1] 0/1, 2 stop the partner's sounds (session.ini sound_sync=1; docs/audio-research.md section 16)
    vehicle_sync,         // v[0] = 0 log, 1 mode v[1], 2 copy override v[1], 3 trace v[1] ms, 4 offset right v[1] / forward v[2] cm, 5 describe,
                          //   6 offset up v[1] cm, 7 list, 8 / 12 / 9 / 16 / 17 placements (hidden tests), 10 hold sends v[1] ms,
                          //   11 overlap hiding v[1], 13 meters, 21 the copy's collision, 22 / 23 pin the copy (hidden tests)
                          //   (session.ini vehicle_sync; docs/real-partner-body.md section 22)
    coop_session,         // v[0] = 0 log, 1 test link blackout v[1] ms, 2 offer the newest save (host), 3 accept the teleport offer
                          //   (guest), 4 log the slots (host), 5 test in-world load type v[1] index v[2] (host), 6 test QuitGame,
                          //   7 test checkpoint retry (host), 8 test: waiting panel hidden v[1] (guest); 1 and 5-8 hidden runs only
                          //   (session.ini host_save=1; docs/coop-session.md)
    vehicle_share,        // v[0] = 0 status, 1 dump [tag], 2 summon kind [m], 3 snapshot now, 4 binding report, 5 mirror path v[1] (tests),
                          //   6 remove the nearest vehicle of kind v[1] within v[2] m (tests), 7 counters, 8 persisted entries (host; vehicle_sync=5;
                          //   docs/real-partner-body.md section 23)
    vehicle_dump,         // v[0] = tag: every in-use vehicle unit of the three pools, with its binding (vehicle_share)
    vehicle_summon,       // v[0] = kind (1 roadster, 2 truck, 3 trike), v[1] = metres ahead (0 = 8): through the game's own request path
    vehicle_drive,        // v[0] = 0 status, 1 vehicles, 2 native correction v[1], 3 ignore bands v[1] / v[2] m, 4 corrections v[1] (tests),
                          //   5 native fx v[1], 6 kind v[1] [m v[2]] test push (tests), 7 life v[1] test (tests), 8 battery probe,
                          //   9 [m] our Sam beside the vehicle the partner drives (tests)
                          //   (vehicle_drive.cpp; docs/real-partner-body.md section 23.11)
    ride_state,           // riding together (ride_together.cpp; docs/real-partner-body.md section 24): the state and counters
    ride_board,           // board the partner-driven vehicle now (a completed hold; the boarding checks apply)
    ride_exit,            // get off now; v[0] = 1 also above 2 m/s (tests)
    seat_measure,         // the vehicle our Sam drives (or last drove): his root / pelvis and the game's seat helpers in its frame
    ride_test,            // v[0] = 1 solo seat carry, 2 end, 4 crash dv v[1], 5 flip / 6 stop our vehicle, 7 taken, 30-33 seat tuning (tests)
    vehicle_hit,          // vehicle hits (partner_tackle.cpp; docs/real-partner-body.md section 25): v[0] = 0 state, 1 kind v[1] path v[2],
                          //   2 one hit on our Sam now (tests), 8 [m ahead] [m right] our Sam in front of the partner's vehicle (tests), 9 the capsule's boxes
    save_guard,           // the save guard (save_guard.cpp; docs/real-partner-body.md section 24.12): v[0] = 0 state, 1 [type] a save now (tests),
                          //   2 our Sam's place vs the last held save, 3 load the newest save of the run (host, tests), 4 0/1 the hold off / on (tests),
                          //   5 why a save is refused now (tests), 6 / 7 [s] the next forced save stays pending until a boarding / without one (tests)
    // Dev tools (dev_tools.hpp; dev_tools=1 or a hidden run; docs/debug-actions.md "Dev tools"). Tools that change what a save
    // keeps are refused unless this game's saves are sandboxed (dev_rules.hpp).
    dev_status,           // v[0] = 0 log the gates, 1 v[1] = 1 test: act as on a real save (hidden runs), 0 back
    dev_vehicle,          // v[0] = kind (1 roadster, 2 truck, 3 trike), v[1] = variant, v[2] = metres ahead (0 = 8)
    dev_vehicle_remove,   // v[0] = max metres (0 = 15): the nearest vehicle nobody is on; v[1] = 1 the newest dev vehicle instead
    dev_vehicle_fix,      // v[0] = max metres (0 = 10): repair and recharge the nearest vehicle
    dev_refill,           // health, stamina, battery, blood (RecoverFull)
    dev_god,              // v[0] = 0 off, 1 on, 2 invulnerable
    dev_ammo,             // v[0] = 0 / 1 infinite ammo
    dev_weather,          // v[0] = 0 clear, 1 timefall, 2 heavy timefall, 3 the game's mix
    dev_enemies,          // v[0] = 1 resurrect every MULE / terrorist, 2 remove them, 3 reset the BTs
    dev_places,           // the current area's places (delivery points) to the log
    dev_place,            // v[0] = index (nearest first) among places of kind v[1] (0 any, -1 delivery base, 5 post box, 20 MULE post); v[2] = 1 raw,
                          // 2 test the retry (hidden runs on a sandboxed save)
    dev_items,            // v[0] = 1 boots, 2 chiral crystals +v[1] (0 = 100)
    // Story tools (story_state.hpp; docs/dev-tools.md "Story tools"): read only, except the load (sandboxed saves only)
    story,                // v[0] = 0 the story state to the log, 1 every main / sub mission's state, 2 the manual slots (story points),
                          //   3 whether story_load is allowed here (and why not)
    story_load,           // v[0] = manual slot: the game's Load Game of manualsave<v0> (the story library's are 10..19)
    // Story jump tools (story_jump.hpp; docs/dev-tools.md "Story jump tools"): sandboxed saves only; lab = hidden runs or story_lab=1
    story_save,           // v[0] = 1 manual (0 = 1) / 4 autosave: a save of this world as a new story point, once Sam stands 3 s
    story_area,           // v[0] = area (0 100 200 400 500 510 520 600 700 1100 1200 1400): jump there; -1 back to the origin; -2 log
    story_order,          // v[0] = op, v[1] = Order No.: 0 log, 5 go to its order point, 1 start; lab: 2 [N] complete, 4 N fail
    story_episode,        // v[0] = episode 0..15: SetEpisode (the story facts only)
    story_cut,            // v[0] = op, v[1] = demo-scene row: 0 census (read only), 1 play, 2 stop, 3 restore Sam, 4 row log (read only),
                          // 5 row go, 6 row probe (read only), 7 row force [v[2] 1: even if AlreadyPlaying]
    story_movie,          // v[0] = movie row (tools/testenv/movies.txt, 0-based): play it
    // Hidden-test world tools (docs/dev-tools.md "Go anywhere", "Boots"; dev_tools.cpp)
    dev_goto,             // v[0] x, v[1] y, v[2] z (0 = the ground under x, y): Sam there, then the ground streams in (sandboxed saves only)
    dev_drop,             // v[0] = 5..300 m: Sam straight up from where he stands, no ground snap: he falls (the fall rescue's test; sandboxed saves only)
    dev_boots,            // v[0] = 0 log the boots' life, 1 v[1] = percent: set it (sandboxed saves only), 2 v[1] = 0/1 a 1 s meter, 3 v[1] = boot type (SetShoesForcibly)
    // Shared structures (world_share.cpp; docs/world-sync.md, docs/debug-actions.md "World sync")
    world_dump,           // v[0] = category (-1 all), v[1] = n nearest (0 = 16): the census to the log (read only)
    world_sync,           // v[0] = op (0 status, 1 snapshot, 2 binding, 3 counters, 4 one CP, 5 hold sends, 10 count check, 11 round trip, 13 gate, 14 watch)
    dev_build,            // v[0] = type, v[1] = anim 0/1, v[2] = m ahead (sandboxed saves only; the guest asks the host)
    dev_build_remove,     // v[0] = id (0 = nearest synced), v[1] = 1 dismantle / 0 removal bits
    dev_build_decay,      // v[0] = id (0 = nearest), v[1] = durability seconds (host)
    dev_build_mats,       // v[0] = id (0 = nearest), v[1] = 0 contribute / 1 repair, v[2] = share of the next level's need (0..1] / repair units
    dev_ladder,           // v[0] = length m (0 = 9.65), v[1] = mode 0/1, v[2] = m ahead (W3; sandboxed saves only; the guest asks the host)
    dev_rope,             // v[0] = length 1..30 m, v[1] = level 0..2, v[2] = m ahead (W3)
    // Fragile's edited textures (fragile_textures.hpp; docs/debug-actions.md "Fragile's textures")
    tex,                  // v[0] = mode (0 status, 1 rescan, 2 probe, 3 colour, 4 off/on, 5 filter, 6 slot offset, 7 resend, 9 pattern), v[1], v[2]
    // Enemy sync P0 (enemy_census.hpp; docs/enemy-sync.md): read only
    enemy_census,         // v[0] = tag, v[1] = radius m (0 = all), v[2] = flags (1 every other actor type, 2 the MULE manager's killed records)
    // Round 37 G28 (actor_census.hpp; docs/debug-actions.md "Actor census"): read only
    actor_census,         // v[0] = tag, v[1] = kinds (1 bots, 2 carts, 4 cargo; 0 all), v[2] = radius m for the item lines (0 = all)
    // Enemy sync P1-0 (enemy_sync.hpp): the freeze probe, hidden runs only
    enemy_probe,          // v[0] = op (0 check + pick [v[1] radius], 1 lever v[1] mode v[2], 2 pose v[1] s, 3 secs v[1] path v[2], 9 release)
    // Shots (shot_sync.hpp; docs/enemy-sync.md P3a)
    shots,                // v[0] = 0 status, 1 on, 2 off; hidden runs: 3 / 4 / 9 placement and aim, 5 aimed test, 6 cargo target, 8 ids
    shots_test,           // v[0] = metres ahead, v[1] = flags (1 the filter keeps it, 2 no weapon, 4 no magazine, 16 leak test), v[2] = count
    shots_echo,           // v[0] = 0/1, v[1] = metres to the right (default 2.5)
    // Enemy sync P1a (enemy_sync.hpp; docs/enemy-sync.md 8)
    enemy_sync,           // v[0] = op (0 status, 1 on, 2 off, 3 mirror table; hidden runs: 6 variant v[1], 7 cadence v[1])
    enemy_look,           // v[0] = id (0 nearest, -1 the one the partner faces), v[1] = m (hidden runs)
    enemy_shot_test,      // v[0] = id (0 nearest mirror), v[1] = 1 nohurt (hidden runs, the guest)
    // Enemy sync P2 (enemy_combat.hpp; docs/enemy-sync.md 9): hidden runs only
    enemy_dump,           // v[0] = id (0 the probe's pick / the newest HIT's / the nearest), v[1] = tag
    enemy_attack,         // v[0] = attack id: its registry entry
    enemy_ctx,            // v[0] = attack, v[1] = owner (1 body, 2 none, 3 sam): an attack context made and inspected
    enemy_hit_mode,       // v[0] = part (-1 none, -2 head, -3 chest, >= 0 an index), v[1] = owner (0..3, -1 the session's), v[2] = path (0 direct, 1 query, -1)
    enemy_hit,            // v[0] = attack, v[1] = count, v[2] = id (0: as enemy_dump): hits applied on this game (the host's apply)
    enemy_hit_send,       // v[0] = attack, v[1] = count, v[2] = id (0: the newest look's mirror): the guest's test HIT (kind 4)
    enemy_hit_watch,      // v[0] = id (0: as enemy_dump), v[1] = 0 off / 1 on: every DamageInfo on it logged (its hits pass)
    enemy_target,         // v[0] = op (0 read, 1 / 2 L1 alert, 3 L3 phase, 4 body watch, 7 follow), v[1] = id, v[2] = arg (round 20 M1 probe)
    // Enemy sync P1b (enemy_sync.hpp; docs/enemy-sync.md 10): the host; real games too since round 26 (docs/enemy-sync.md 14.19)
    enemy_own,            // v[0] = id (0 the nearest the host owns to the partner, -5 the nearest the guest owns), v[1] = 1 host / 2 guest (P1c: its camp), 3 alone / 4 a single back
    enemy_camp,           // P1c (docs/enemy-sync.md 13), hidden runs: v[0] = 0 the camp table, 3 an outcome (v[1] = id | 0 the look's, v[2] = k 0..2) here
    enemy_restrain,       // round 23 (docs/enemy-sync.md 14), hidden runs: v[0] = id (0 the look's, else the nearest frozen copy), v[1] = 0 native | 1 fallback | 2 knockout | 3 bola (round 45)
    enemy_m2,             // round 23 E (docs/enemy-sync.md 14.11), hidden runs + enemy_m2_probes=1: v[0] = probe 0..6, v[1] / v[2] its arguments (read-only but P2)
    enemy_l1,             // round 27 M1 (docs/enemy-sync.md 15), hidden runs only: v[0] = op 0..9, v[1] / v[2] its arguments (the L1 probe)
    enemy_tgt,            // round 27 M2-M4 (docs/enemy-sync.md 16): v[0] = op 0..14, v[1] / v[2] its arguments (the partner stimulus, the pick, the redirects, the destroy guard)
    enemy_stall_test,     // round 34 H (docs/enemy-sync.md "Sections (round 34)"), hidden runs: v[0] = s (0 ends it): the host sends no SEN1, the guest's silence release held
    // Map markers (dev_tools.cpp; docs/debug-actions.md "Teleport to map marker")
    teleport_to_marker,   // v[0] = the marker's id + 1 (0 = the newest on this map): Sam on the ground there (Player tab; any session, no dev tools needed)
    dev_marker,           // v[0] = 0 log the map's user markers, 1 add one v[1] m east / v[2] m north of Sam (hidden runs only)
    dev_give,             // v[0] = group 1..7 (give_rules.hpp) or 0: v[1] = baggage code, v[2] = count: gear to Sam (sandboxed saves only)
    dev_cargo,            // v[0] = op 1..7 (dev_cargo_rules.hpp): delivery cargo on Sam, drop it, pick it up again (sandboxed saves only)
    // BT sync B0 (round 28 P3; bt_sync.hpp; docs/enemy-sync.md section 18): read only, hidden runs or session.ini bt_probe
    bt_probe,             // v[0] = 0 stop (totals line), 1 the census once a second (v[1] = seconds, 0 = 1 s), 2 one full dump now;
                          // round 30 (hidden runs only; docs/enemy-sync.md 22): 9 gazer update threads, 10 hi16 lo16 kill, 11 [m] crater, 12 weather, 14 [m] hunter area
    odra,                 // v[0] op: 0 dump, 1 <0|1> watch, 2 scan, 3 <m> [mode] replay ahead, 4 <mode>, 5 <m> [mask] test scan, 6 <mask>, 7 status, 8 <m> send test (odradek_probe / odradek_scan_sync)
    odra_replay,          // v = x y z (z 0: Sam's height): the survey shown from that point (odradek_sync.hpp; odradek_probe=1)
    truck_v3,             // round 28 P2 (docs/enemy-sync.md 14.20; vehicle_truck_probe=1): v[0] = op 0 off / 1 [s] watch / 3 V3 status (T1) / 4 seat status (T2) / 8 seats / 9 identity
    bt_sync,              // round 28 lane B1 (bt_sync=1|2): v[0] = 0 status, 1 FIELD now, 3 test VOID, 4 test NOTICED; round 30: 5 test
                          // TROUBLE, 6 test GZST, 7 <hi16> <lo16> a kill here sent as KILL (3..7 hidden runs)
    scene,                // round 32 B (scene_sync.hpp; docs/real-partner-body.md section 44): v[0] = 0 status, 1 <1|0> the probe,
                          // 2 [mode] open the cutscene pause, 3 close it, 4 skip (2..4 hidden runs or dev_tools)
    story_follow,         // round 32 D (coop_session.cpp; docs/coop-session.md "Story follow"): v[0] = 0 status; 9 hidden runs, host:
                          // a fake story change (the trigger arms; the next save is offered)
    // Round 35 S1 (boss_share.hpp; docs/enemy-sync.md "Round 35 S1: shared Cliff"): hidden runs or dev_tools
    boss_hit,             // v[0] = attack (0: the profile's, 0x47), v[1] = count, v[2] = class (0 any, 1 cliff, 2 higgs): credited hits on this
                          // game's boss with the host's apply (the host or solo)
    boss_hit_send,        // v[0] = attack (0: 0x47), v[1] = count, v[2] = amount (round 47; 0: the attack's own): the guest's test hits at her frozen Cliff copy's chest, relayed as BHT1
    boss_share,           // the shared Cliff's status line ("[boss] share: role ...")
    // Round 35 S2 (story_jump.hpp): sandboxed saves only, never on the guest
    story_order_id,       // v[0] = op, v[1] = mission id: 0 log, 5 go to its order point, 1 start (never complete / fail)
    // Round 35 rematch (story_jump.hpp): never on the guest; 1 / 2 sandboxed saves only
    story_scene,          // v[0] = op, v[1] = mission id: 0 log its large scene, 1 on (ActivateMissionLargeScene), 2 off
    // Round 35 puppet Higgs, probe 1, Build 1 and phase 3 (boss_puppet.hpp): op 0 the host or solo, read only; ops 1 / 3 solo
    // only; op 2 the guest only
    boss_puppet,          // v[0] = op: 0 his model vs Sam's skeleton and the ground under him ("[bpup] his model: ..."); 1 <dx> the loopback
                          // puppet on, v[1] metres sideways; 2 <attack> [n] test hits on the host's Higgs at the live puppet's chest
                          // (BHT1, "[bpup] hits test <i>/<n>: ..."); 3 the loopback off, the puppet removed; 4 the status line
                          // ("[bpup] status: ...")
    // Round 38 (G31, dev_tools.cpp; docs/dev-tools.md "Dev kill"): sandboxed saves only, never a real save
    dev_kill,             // Sam's health to 0 through the game's health setter: he dies (the guest's open-world down test)
    // Round 38 (G32, dev_tools.cpp; docs/dev-tools.md "Dev gameover"): sandboxed saves only, never a real save
    dev_gameover,         // v[0] = reason (default 13, a voidout's): the game's own GameOver request: the Game Over screen follows
    // Round 38 (G35, dev_tools.cpp; docs/dev-tools.md "Dev faint"): sandboxed saves only, never a real save
    dev_faint,            // v[0..2] = the wake point (x y [z]; 0 0: the game's own): the game's own Faint request: he faints, is moved
    // Round 41 (G57, dev_tools.cpp; docs/dev-tools.md "Dev fasttravel"): sandboxed saves only, never a real save
    dev_fasttravel,       // v[0] = the construction point id (0: the nearest listed place over 1 km away): the game's own fast travel
    // Round 39 (G45, mission_watch.cpp; docs/coop-session.md "Mission steps and the guest's hold")
    mission,              // v[0] = 0 status, 1 <1|0> the guest's hold (hidden runs or dev_tools), 2 the node tables to the log
    // Round 40 (native_ui.cpp; docs/debug-actions.md "Dev infolog"): 0 status; dev tools on a sandboxed save: 1 [n] a test line in the
    // game's info log, 2 <item> a localized line, 3 the same test line twice (the second dropped as a duplicate)
    dev_infolog,
    // Round 40 (order_relay.cpp; docs/debug-actions.md "Order track"): 0 status; dev tools on a sandboxed save: 1 <mission id>
    // <1|0> hide / show this game's order with the game's setter (the guest's copy follows the host's)
    order_track,
    // Round 39 (G46, order_timers.cpp; docs/debug-actions.md "Timers"): 0 the order timers (this game's; the guest: the host's and
    // her copies compared); hidden runs: 1 <s left> [mission id] set, 3 <mission id> [timer] start; hidden runs or dev_tools, the
    // guest: 2 <1|0> her hold, 4 <1|0> her timer sync
    timers,
    // Round 39 (M5 G48, sub_relay.cpp; docs/debug-actions.md "Sub relay"): 0 status; dev tools (or a hidden run): 1 [s] a test line
    // in this game's own subtitles through the relay's native path, removed after s seconds (default 4)
    sub_relay,
    // Round 40 (M6 G50, cargo_strip.cpp; docs/debug-actions.md "Order cargo"): 0 status and a census of what this game's Sam
    // carries (each piece's verdict); 1 the guest's after-load pass now (dev tools or a hidden run, a host_save=1 guest)
    order_cargo,
    // Round 41 (M7 G59, partner_map.cpp; docs/debug-actions.md "Partner map"): 0 the guest's partner marker and the map's user
    // markers in the log; 1 <0|1> the marker off / on for now (the guest)
    partner_map,
    // Round 41 (M7 G60, ping_relay.cpp; docs/debug-actions.md "Ping"): 0 the ping state and the map's user markers in the log;
    // 1 <m east> <m north> a test ping to the partner (no marker here)
    ping,
    // Round 41 (M7 G61, far_apart.cpp; docs/debug-actions.md "Far apart"): 0 the guest's far state in the log
    far_apart,
    // Round 42 (M8 G62, guest_kit.cpp; docs/debug-actions.md "Guest kit"): 0 status and a census of her kit on Sam; 1 snapshot now,
    // 2 the after-load pass now (dev tools or a hidden run, a host_save=1 guest)
    guest_kit,
    // GitHub issue #29 (guest_cosmetics.cpp; docs/debug-actions.md "Guest cosmetics"): 0 status (her look now, read from memory, and
    // her snapshot); 1 snapshot now, 2 the restore now (dev tools or a hidden run, a host_save=1 guest)
    guest_cosmetics,
    // Round 50 (r14, guest_state.cpp; docs/debug-actions.md "Guest state"): 0 status (the stored state, the verdict, what was put
    // back); 1 the guest: compose and send her state now; 2 the pack customization block logged (read only; guest_state_backpack);
    // r15 (B4) 3 <op> <a> <b> (x[0] = b): her pack's customization (0 dump, 1 colour, 2 figure, 3 move a patch, 4 remove a
    // grenade pouch, 5 / 6 test layouts, 7 the unlock table; dev tools or a hidden run)
    guest_state,
    // Round 42 (M8 G63, res_ledger.cpp; docs/debug-actions.md "Resource ledger"): 0 status (his / her crystals, the spends sent,
    // paid, short); 1 resend the newest answered spend (guest: the host answers "seen before"); 2 <n> a test spend of n crystals
    resource_ledger,
    // Round 42 (M8 G64, bb_state.cpp; docs/debug-actions.md "BB state"): 0 status; 1 probe (read only); 2 <s> <leg> watch; 3 <pct>
    // a sandboxed guest's stress set (dev); 4 <0|1> send the real pod light; 5 <mirror on> the kAgitOnHost gate verdict
    bb_state,
    // Round 42 (the Hey relay, hey_relay.cpp; docs/debug-actions.md "Hey"): 0 status; 1 [n] a dev shout (the game's own voice
    // enqueue with the on-foot call n, sent to the partner as a shout); 2 <0|1> test: send as Sam; 1 and 2 dev tools and redirected
    // saves only
    hey,
    // Round 48 (M14 G123, like_relay.cpp; docs/debug-actions.md "Like relay"): 0 status; 1 [n] the guest: n test likes sent as hers;
    // 2 [n] the host: n test likes shown here (hidden runs, or dev tools with redirected saves)
    like_relay,
    // Round 48 (M14 G120 / G128, partner_look.cpp; docs/debug-actions.md "Look sync"): 0 status; 1 the look probe (read only); 2
    // <fraction> our suit battery set (hidden runs, or dev tools with redirected saves); 3 <0|1> the partner's skeleton light off / on
    look_sync,
    // Round 48 (M14 G126, settings_match.cpp; docs/debug-actions.md "Settings match"): 0 status; 1 <d|-1|-2|-3> our difficulty set
    // (test: hidden runs, or dev tools with redirected saves); 2 <0|1> difficulty_follow off / on for this process (the same gate)
    settings_match,
    throw_sync,
    // Round 46 (M12 G103 / G104, bt_sense.cpp; docs/debug-actions.md "Bt sense"): 0 status (the sensing records, HGZ, the host-only
    // marker); 1 [m north] hidden runs, the host: a test HGZ with one host-only entry m north of her body for 10 s
    bt_sense,
    // Round 46 (M12 G105, bt_catlink.cpp; docs/debug-actions.md "Catcher link"): 0 status and this world's catcher records; 1
    // <amount> [n] the host / solo test apply (hidden runs or dev_tools); 2 <amount> [n] the guest's measured test hits relayed to
    // the host's catcher; 3 <0|1> the catcher command without a hook (hidden runs); 4 the guest's paired catchers retreat (hidden)
    catcher_link,
    // Round 47 (M13 G111, war_gimmicks.cpp; docs/debug-actions.md "War gimmicks"): 0 status and the war section's census (launchers,
    // airplanes, fixed guns); 1 [shots] [radius m] a test burst on the nearest launcher that can aim (hidden runs or sandboxed dev tools)
    war_gimmicks,
    // Round 47 (M13 G112 + G113, section_content.cpp; docs/debug-actions.md "Section content"): 0 status; 1 <id> a catalogue row and
    // its co-op path; 2 <0|1> the host's stand-in staff roll (hidden runs or sandboxed dev tools)
    section_content,
    // Round 43 (M9 G68, world_cargo.cpp; docs/debug-actions.md "World cargo"): 0 status; 1 this game's census of cargo on the
    // ground in the log; 2 [sid] the guest asks the host for a host piece (the nearest prop, or session id sid); 3 <0|1> the host's
    // table-only test grant (dev tools and redirected saves only)
    world_cargo,
    // Round 43 (M9 G69, handover.cpp; docs/debug-actions.md "Handover"): 0 status (the host's holds, the guest's proxies); 1
    // <NameCode> the pieces of that NameCode in this world (on Sam / on the ground / elsewhere): read only
    handover,
    // Round 43 (M9 G67 + G74, delivery.cpp; docs/debug-actions.md "Delivery"): 0 status (the host's ledger, the guest's pending
    // deliveries); 1 [sid] the guest: deliver her proxy of the host's piece through the host's game without a terminal (a request
    // as her terminal's detour sends it); 2 [sid] the guest: her own game's terminal path for that proxy (the request builder and
    // the delivery evaluation through the detour, sandbox only); 3 <order id> this game's order's delivery point and state (read
    // only)
    delivery,
    // Round 43 (M9 G70 + G72 phase 1, store_guard.cpp; docs/debug-actions.md "Store guard"): 0 status; 1 the census of this
    // game's cargo by box (Sam, private locker, shared locker, postbox, MULE post, recycle shelf) and its fingerprint (read only);
    // 2 <kind> the guest: a refused move through the game's own cargo menu move (through the detour; sandbox only; nothing moves)
    store_guard,
    // Round 43 (M9 G71, vehicle_cargo.cpp; docs/debug-actions.md "Vehicle cargo"): 0 status; 1 census (read only); 2 [k] [vehicle]
    // the guest: her unload request for the host's k-th piece in his shared vehicles (a hand-over request); 3 [NameCode] the host:
    // a probe of the game's own cargo menu move into the nearest shared vehicle (sandboxed saves only; nothing moves); 4 the
    // guest: her proxy's load into the nearest shared vehicle through the store guard's detour (refused; nothing moves)
    vehicle_cargo,
    // Round 43 (M9 G73, mule_theft.cpp; docs/debug-actions.md "MULE theft"): 0 status; 1 the host: his live MULE posts (read only);
    // 2 the host: a simulated MULE grab at her body (dev tools and redirected saves only); 3 [0 | 1] the guest: the MULE guard's
    // check (a real frozen mirror, or with 1 a MULE she owns, asked for a real piece; nothing moves); 4 where this world's pieces lie
    mule_theft,
    // Round 44 (M10 G75, bot_share.cpp; docs/debug-actions.md "Bots"): 0 status and one line per bot of this world; 1 the bot
    // census (read only); 2 [radius m] the host: call his nearest bot out of its hangar to follow him (the game's own AI-mode
    // setter, Follow; a bot in his hangar is launched beside him first; dev tools and redirected saves only); 3 the place-error
    // summary (v[1] = 1 also resets it); 4 [radius m] the guest: her own dispatch, simulated (refused by the next scan; sandbox)
    bots,
    // Round 44 (M10 G76, carrier_share.cpp; docs/debug-actions.md "Carriers"): 0 status; 1 [m] the carrier census (read only); 2 [m]
    // (dev) deploy: our nearest carrier placed 3 m beside our Sam; 3 <1|0> (dev) pull: the game's cart attach with our Sam plus the
    // dev tow / detach and the summary; 4 the place-error summary (v[1] = 1 resets it); 5 [id] a carrier's distance from its home
    carriers,
    // Round 44 (M10 G83, vehicle_battery.cpp; docs/debug-actions.md "Vehicle battery"): 0 status; 1 [m] read the nearest shared
    // vehicle's battery; 2 <fraction> [m] (dev) set the nearest shared vehicle's battery to that fraction of its maximum
    vehicle_battery,
    // Round 44 (M10 G82, garage_share.cpp; docs/debug-actions.md "Garage"): 0 status; 1 our parking census; 2 (guest) the compare with
    // the host's PARK; 3 [m] the store decision for the nearest shared vehicle as if on the lift (a refusal posts the guard's line)
    garage,
    // Round 48 (M14 G129, npc_double.cpp; docs/debug-actions.md "Npc double"): 0 status; 1 <m> test double m from the partner
    // body (-1 off; hidden runs or dev tools on redirected saves); 2 one scan's near entities to the log
    npc_double,
    // Round 49 (M15 G132 + M2 G13, crash_dump.hpp; docs/debug-actions.md "Crash test"): 0 status (minidumps, the folder, the
    // dumps); 1 the next per-frame tick faults (the emergency stop runs, the game goes on); 2 a test minidump. 1 and 2: hidden
    // runs, or dev tools on a sandboxed save
    crash_test,
    // Round 49 (M15 G131, steam_selftest.cpp; docs/debug-actions.md "Steam selftest"): 0 status; 1 the one-PC proofs of the
    // Steam path on their own thread (an in-process socket pair with two of our transports; Messages to our own SteamID).
    // Hidden runs, or dev tools on a sandboxed save
    steam_selftest,
    // GitHub issue #2 r5 stage 1 (story_jump.hpp; docs/dev-tools.md "Scene conditions"): v[0] = op: 0 the mirror allow-list with this
    // game's values (read only), 1 <index> <value> set one (sandbox tier; the guest: lab tier in a hidden run), 2 <index> one fact
    story_fact,
    // GitHub issue #2 extra D3 (movie_follow.cpp; docs/dev-tools.md "Dev flashback"): v[0] 1..25 a flashback table row played in this
    // game's own private room through the room's flashback network (its three facts set; dev tools, sandboxed saves only), v[1] the
    // cliff bool; -1 / 0: the status to the log
    dev_flashback,
    // Friendly fire (friendly_fire.hpp; docs/debug-actions.md "Friendly fire"): v[0] = op: 0 the status line; hidden runs or dev tools:
    // 1 <attack> [owner] the apply test on our own Sam, 2 <0|1> the capture probe (60 s), 3 <attack> a test FHIT to the partner
    friendly_fire,
    // GitHub issue #27 (move_fade.hpp; docs/debug-actions.md "Move fade"): v[0] = op: 0 the status line (move_fade, the byte checks,
    // the game's fade state); 1 a test cover now (hidden runs or dev tools): the game's own fade to black, faded in 0.7 s later
    move_fade,
    // Friendly visits (visit.cpp, steam_lobby.cpp; docs/debug-actions.md "Visit selftest"): v[0] = op: 0 the visit status and the
    // selftest's last verdict; 1 the one-PC Steam lobby proof on its own thread (hidden runs, or dev tools on a sandboxed save)
    visit_selftest,
    // Round 49 (r12-health; enemy_combat.hpp; docs/debug-actions.md "Enemy vitals test"), hidden runs, the owner game: v[0] = id (0:
    // the look's / the nearest), v[1] = health, v[2] = stamina (negative: unchanged) written into its own MULE's component
    enemy_vitals_test,
    // Round 13 (the hologram report; player_sync.cpp BodyChainCommand; docs/debug-actions.md "Body chain"): v[0] = op: 0 the
    // status line; hidden runs or dev tools: 1 <real n> [holo n] the next partner loads end as a load timeout, 2 <ms> our poses say
    // stopped without joint frames, 3 the partner's character forgotten (as a new link session), 5 <ms> a simulated stop here
    body_chain,
    // Round 17 (R3, perf_cost.hpp; docs/debug-actions.md "Perf"): v[0] = op: 0 the current cost window now ('[perf] now (<s> s):
    // ...' and the actor index's '[actidx] now:' line); 1 the machine benches again ('[perf] machine (the perf action): ...')
    perf,
    // Round 18 (B1, cut_follow.hpp CutReqCommand; docs/debug-actions.md "Cut requests"): v[0] = op: 0 the game's Cutscene /
    // InGameCutscene request maps to the log (read only); 1 (hidden runs or dev tools) the dead-copy escape's act now
    cut_req,
    // Fun modes (fun.hpp; docs/debug-actions.md "Fun"): v[0] = op: 0 the status; hidden runs or dev tools: 1 <bit> <0|1> a mode off or
    // on now (the host, or a solo game), 2 <kind> <target> a test event
    fun,
    // REALLY STRANDED TOGETHER (tether.hpp; docs/debug-actions.md "Tether"): v[0] = op: 0 the status; the others: hidden runs or dev tools
    tether,
    // The drawn rope (rope_view.hpp; docs/debug-actions.md "Rope"): v[0] = op: 0 the status; the others: hidden runs or dev tools
    rope,
    // Split screen (split_pads.hpp Command; docs/debug-actions.md "Split"): v[0] = op: 0 the status, 1 <kind> <index> this game's
    // controller, 2 <percent> <mute> its volume, as if the launcher had asked
    split,
    // Round 24 (r24, boss_probe.hpp StateCommand; docs/debug-actions.md "Boss state"): hidden runs on sandboxed saves only: v[0] = 0 the
    // game's BossBattle and AfterBeatBoss state off, 1 BossBattle on (a fight runs), 2 AfterBeatBoss on as well (the boss is beaten)
    boss_state,
    count

};

struct Request {
    Action action = Action::count;
    double v[3] = {};
    double x[2] = {};  // round 31: the 4th and 5th numbers (only bt_probe takes them; automation.hpp)
    float f[2] = {};
    std::int32_t i = 0;
    bool flag = false;
    std::uint32_t serial = 0;  // filled by Queue
};

// Where an action shows up in the menu (and whether it needs a partner).
enum class Tab : std::uint8_t { status, partner, player, tools, dev };
struct ActionInfo {
    Action id;
    Tab tab;
    const char* label;    // button text
    const char* help;     // tooltip
    bool button;          // false: driven by a dedicated widget (sliders, teleport form)
};
// Registry, in display order.
const ActionInfo* Actions(std::size_t* count) noexcept;
const ActionInfo* Find(Action a) noexcept;
const char* ActionName(Action a) noexcept;

// Any thread. Returns the request serial (never 0), or 0 when the queue is full.
std::uint32_t Queue(const Request& r) noexcept;
std::uint32_t Queue(Action a) noexcept;
// Pending requests (menu display / tests).
std::size_t Pending() noexcept;

// Game thread (st::sync::Tick): runs queued actions, then publishes a fresh
// snapshot when one is due (every tick while the menu is open, else 2 Hz).
void OnTick(double now_ms) noexcept;
// Runs queued actions only. OnTick calls it; exposed for tests and harnesses.
std::size_t Drain() noexcept;

// Outcome of an executed action, newest last.
struct Result {
    std::uint32_t serial = 0;
    Action action = Action::count;
    bool ok = false;
    double time_ms = 0;  // tick clock when it ran
    char text[160] = {};
};
// Copies up to `max` newest results (oldest first); returns how many.
std::size_t RecentResults(Result* out, std::size_t max) noexcept;
// The result for one serial, if it ran already.
bool ResultFor(std::uint32_t serial, Result* out) noexcept;

// ------------------------------------------------------------------ snapshot
struct Snapshot {
    std::uint64_t serial = 0;  // bumps on every Publish
    double time_ms = 0;        // tick clock (link::NowMsPrecise)
    char role[16] = "none";
    char mod_state[96] = "starting";

    // Link (host/guest only)
    bool net = false;
    char link_state[24] = "off";
    char transport[12] = {};
    char route[12] = {};
    char peer[48] = {};
    char reason[96] = {};
    std::uint32_t rtt_ms = 0;
    std::uint64_t rx = 0, tx = 0;

    // Local Sam
    bool local_present = false;   // GetLocalDSPlayerEntity returned an entity
    bool local_valid = false;     // its transform was read this tick
    bool local_awake = false;
    std::uintptr_t local_entity = 0;
    std::uint64_t local_flags = 0;
    double local_pos[3] = {};
    float local_rot[3][3] = {};
    float speed = 0;

    // Partner (our spawned entity) and the newest remote pose
    std::uintptr_t partner_entity = 0;
    std::uintptr_t partner_voice_entity = 0;  // entity carrying the DSEchoComponent (echo body or partner_voice=1 echo)
    char partner_state[16] = "none";
    char partner_source[24] = {};
    std::uint64_t partner_flags = 0;
    bool partner_pos_valid = false;
    double partner_pos[3] = {};
    bool spawn_disabled = false;
    bool spawn_held = false;      // "remove partner" from the menu holds spawning
    bool remote_fresh = false;
    double remote_age_ms = 0;

    // Tuning
    float echo_delay_s = 0;
    float echo_offset_m = 0;
    std::uint32_t interp_delay_ms = 0;
    std::uint32_t send_hz = 0;
    bool verbose = false;

    // Rates
    float tick_hz = 0;
    std::uint64_t ticks = 0;

    // Game state, load mask, area, time of day, health, teleport readiness
    // (game_actions.cpp; read-only, filled on the game thread).
    game::Diagnostics diag;

    // Round 42 (M8 G66, PlayerRowOff): why the Player tab's Heal / time rows are off in this session (static text), nullptr: on.
    const char* heal_off = nullptr;
    const char* time_off = nullptr;
};

// Plain-text report of a snapshot (what "Copy diagnostics" puts on the
// clipboard). Returns the length written.
std::size_t FormatDiagnostics(const Snapshot& s, char* out, std::size_t cap) noexcept;

// Tick thread. Copies under a lock.
void Publish(const Snapshot& s) noexcept;
// Any thread: a copy of the newest snapshot (serial 0 before the first tick).
Snapshot GetSnapshot() noexcept;

// Bootstrap thread: free text shown in the Status tab ("ready (echo)", "game
// functions not found", ...).
void SetModState(const char* text) noexcept;
const char* RoleLabel() noexcept;
void SetRoleLabel(const char* role) noexcept;

// The overlay sets this while the menu is open; the tick publishes every frame
// then, and the mod's own hotkeys (F6/F7, read with GetAsyncKeyState) stand down.
void SetMenuOpen(bool open) noexcept;

// Round 42 (M8 G66, player_tab_rules.hpp; docs/debug-actions.md "The Player tab in a co-op session"): the Player tab's Heal and
// time rows in a co-op session. Bootstrap thread, once after the config: the role (0 solo / echo, 1 host, 2 guest), host_save
// and session.ini bt_weather / bt_sync (the weather sync level); round 48 (M14 G115) time_sync (the time sync level, with bt_sync).
// Before it: a solo session.
void SetPlayerTabSession(int role, bool host_save, int bt_weather, int bt_sync, int time_sync = 0) noexcept;
// Any thread: why the row of `a` (heal, set_time_of_day, set_day_night_cycle, teleport_to_partner) is off now (static text);
// nullptr: available (also for every other action). The handlers refuse with it; the snapshot carries it to the menu.
const char* PlayerRowOff(Action a) noexcept;
bool MenuOpen() noexcept;

// Tests: replace a handler's game call. `fn` returns ok and writes a message.
using Handler = bool (*)(const Request&, char* msg, std::size_t cap);
void SetHandlerForTest(Action a, Handler fn) noexcept;
void ResetForTest() noexcept;

}  // namespace st::debug
