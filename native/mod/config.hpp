// Session configuration: <game>\stranded_together\session.ini, written by the
// launcher (or by hand for testing). Missing file = mod idle (game runs normally).
// With one_shot=1 (what the launcher writes) the mod renames the file to
// session.last.ini as soon as it has read it, so the next plain Steam launch of
// the game runs unmodded.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "self_voice_setting.hpp"
#include "split_rules.hpp"

namespace st {

// solo: debug tools only (in-game menu, logging), no partner and no network.
enum class Role { none, host, guest, echo, solo };
enum class Transport { steam, udp };
// What the partner looks like (docs/partner-hologram.md, docs/real-partner-body.md).
// Each body falls back to the next one when it cannot be found or spawned:
// real -> holo -> marker -> echo. `real` is a solid character body that plays the
// other player's real animation (experimental; not the default yet).
enum class PartnerBody { holo, marker, echo, real };

struct Config {
    bool present = false;          // session.ini existed and parsed
    Role role = Role::none;
    Transport transport = Transport::steam;

    // Steam transport
    std::uint64_t peer_steam_id = 0;   // guest: host's SteamID64 (0 = wait for invite)
    std::string secret;                // shared join secret (from the join code)

    // UDP transport (LAN / same-PC testing without Steam networking)
    std::string udp_peer = "127.0.0.1";
    std::uint16_t udp_port_local = 27555;
    std::uint16_t udp_port_peer = 27556;

    // Sync tuning
    std::uint32_t send_hz = 30;
    std::uint32_t interp_delay_ms = 100;
    float echo_delay_s = 2.0f;         // echo role: replay own movement this many seconds behind
    float echo_offset_m = 0.0f;        // echo role: extra sideways offset

    // Partner
    bool partner_activate = true;      // wake the spawned clone (gated: never touches the real Sam); 0 = leave it asleep
    PartnerBody partner_body = PartnerBody::holo;  // partner_body=holo|marker|echo
    std::uint32_t partner_holo = 0;    // collectors item HashId to show (hex or decimal); 0 = automatic
    int partner_marker = -1;           // trace-point prop index for the marker body; -1 = first usable
    bool partner_voice = false;        // also spawn the (invisible) echo next to a holo/marker body as its voice source
    // partner_body=real, debug override: show this body_table key (sam, porter, fragile, ...) for the
    // partner instead of the one the peer sends (STJ1 body_id). "" = follow the peer (the normal case).
    std::string partner_character;
    // The character THIS player appears as on the other player's screen (body_table key), sent as
    // STJ1 body_id. "" / unknown = sam. The same for the host and the guest: the launcher offers
    // Sam and Fragile (porter suit) to both, and both may pick the same (docs/real-partner-body.md).
    std::string my_character;
    // Self view: on THIS player's own screen the local Sam is replaced by my_character too (any
    // player, host or guest, whose character is not sam). Written by the launcher
    // (self_character=1, Debug option, default on); off when absent. Needs the pose hook
    // (partner_body=real or pose_hook=1). docs/real-partner-body.md section 8.
    bool self_character = false;
    // Self view fit: while the self body is shown, Sam's hidden skeleton takes the character's bone
    // lengths, so the gear, cargo and boots the game hangs on it sit on the character
    // (docs/real-partner-body.md section 16). Default on; self_fit=0 keeps Sam's proportions.
    bool self_fit = true;
    // GitHub issue #1 (self_load_rules.hpp, docs/real-partner-body.md section 8.8): the self view's loads. self_keep_load=1
    // (default) keeps a load in flight when the local player entity changes during a save load (0: the v1.0.1 teardown, for
    // tests); body_load_tries (default 3, 1..10) load failures before the self body is refused until a new world loads;
    // body_stall_ms (default 4000, 0 off) cancels and respawns a load on a resident resource that has not finished by then.
    bool self_keep_load = true;
    int body_load_tries = 3;
    int body_stall_ms = 4000;
    // GitHub issue #33 ("Player model taking a while to load in"; self_load_rules.hpp, docs/real-partner-body.md section 8.9):
    // body_load_fast=1: the self view does not spawn while the game loads a world (it waits for the load's end), a load whose
    // resource became resident but did not finish within body_stall_ms is a stall, and a body the game removed is spawned
    // again after 0.5 s. 0: the v1.0.6 loads (25.7-26.7 s or 8.2-8.6 s from the load's end to the body in the user's tests).
    // Default 1 since hidden run 20261209-232611-two-games-body-load-time (pinned 1: the guest's Prepper 0.48 s and the host's
    // Higgs 0.47 s from the load's end to the body; the v1.0.6 baseline 20261209-232441: 7.89 s and 0.47 s).
    bool body_load_fast = true;
    // Round 13 (the Discord report "the guest appears as the hologram object and not a character"; docs/real-partner-body.md
    // "The partner's game is stopped: no hologram" and "The body chain climbs back"; body_chain_rules.hpp), the host's partner
    // body chain:
    //   body_wait_stopped=1: no hologram while the partner's game is stopped and her character is not known yet (no STJ1 this
    //     link session): the first-joint wait restarts while her stop poses are fresh (presence::WaitFirstJoints); the
    //     hologram stays for a partner that plays without joint frames. Alone it replaces the hologram with no body.
    //   body_pause_defer=1: no partner body load starts while this game is stopped or loading (the second partner already had
    //     this gate); a load in flight keeps its 20 s / 15 s timeout clock still while this game is stopped; the waits for
    //     the hologram's data, the marker and the first joint frame restart when our stop ends.
    //   body_recover=1: a partner-slot load failure refuses the body at once but transiently (body_chain_rules.hpp OnLoadFailed;
    //     the review fix: not after body_load_tries tries of 20 s each), forgotten on a new world
    //     and a new link session; a fallback below 'real' climbs back (60 s / 120 s / 300 s, at most 5 per world) while her
    //     joint frames flow, at once (2 s) after a new world, a new link session, the end of our stop or her new character.
    // All three default 1 since run 20261211-233542-two-games-body-recover (PASS, keys pinned 1: no hologram at her start-up stop
    // nor during her simulated 30 s pause with her character forgotten, the real body after it; the simulated cascade real ->
    // hologram -> marker climbed back to the real body after 58 s; no load started during a simulated stop of this game, the real
    // body 0.1 s after it). Its keys-0 twin 20261211-233237-two-games-body-recover-off (PASS) reproduces each user state: the
    // hologram at her start-up stop and 3 s into the simulated pause, the marker still there 75 s later, a load during the stop.
    // After the review fix (one failed load per body): 20261212-022935-two-games-body-recover (PASS, the defaults).
    bool body_wait_stopped = true;
    bool body_pause_defer = true;
    bool body_recover = true;
    // Round 17 (R1, the report "player that interacts with postbox turns the other player into a hologram", "seems to be
    // permanent until reconnecting"; docs/real-partner-body.md "A terminal is not a refusal"; presence_rules.hpp UiBlocksLoad /
    // UiHoldsBody). The root cause is fixed without a key: a partner body realized while this game's Sam sleeps (a load started
    // on one of a terminal UI's 15-860 ms wake-ups) failed Validate with "Sam's skeleton not available" and was refused for the
    // session, so the chain fell to the hologram until F7 or a restart; that is now a teardown and a retry once Sam is up
    // (body_chain_rules.hpp OnValidateFailed; the review bounds it: 8 in a row with our Sam asleep at the realize, 2 with him up
    // and no skeleton published, then the old session refusal), and with body_recover=1 a new link session forgets every refusal
    // and the climb back forgets them once per world.
    //   body_ui_hold=1: (a) no partner body load starts (the first and the second partner, the climb back) unless our Sam has
    //     been awake for 1 s without a break and our activity is not a terminal or the cargo menu (the activity half ignored
    //     after 10 s awake: a lingering game-state bit cannot keep the body away); (b) the receiver: while the partner's
    //     terminal / cargo-menu code is fresh (and 1.5 s after), its body stays where it stood: no "partner silent for 10 s"
    //     removal and no starvation fallback to the hologram. 0: the v1.0.12 loads and removals.
    // Default 1 since hidden run r17 two-games-body-terminal (the launcher's Local test ini, the defaults; see
    // docs/hidden-testing.md "r17: B1"), on the final DLL 20261219-125025-two-games-body-terminal ("r17: review fixes").
    bool body_ui_hold = true;
    // Round 17 (R3, one tester's game stutters when they host, smooth as guest; docs/features.md "Performance", docs/enemy-sync.md
    // "The actor index"; perf_rules.hpp). The cause was ours: whole-registry walks (about 12,100 actors in every world, 12,000+
    // ReadProcessMemory calls each) in one frame: the MULE table's registration once a second on the host with or without a guest
    // (8.5-9.5 ms on the test PC, about 23 ms on the tester's, whose mod reads are about 2.7x slower), the carriers' census every 2 s
    // in a world with no carriers, the boss census every 30 s, enemy sync's two walks twice a second linked, and our gear read 10
    // times a second (probe runs 20261219-093325-perf-host-alone, 20261219-094051-perf-two-games).
    //   perf_log=1: the mod's own cost in its log, never on screen: '[perf] machine: ...' once (the CPU, a mod-read and a timer
    //     bench) and '[perf] 60 s: ...' every minute in the world (the tick's mean / max, the ticks over 2 / 4 / 8 ms, the frames
    //     over 20 / 33 ms, the modules with a call over 2 ms), then the actor index's '[actidx]' line. Per-module timers off on a
    //     machine whose timer costs over 0.5 us per call. 0: none of it.
    //   perf_alone=1: with no partner (no HELLO on the link): no MULE table registration (its table retired after 5 s alone; an empty
    //     table is a pure pass-through in the target detours), our gear read once a second instead of 10 (unless the self view is
    //     on), and without a fresh actor index the carriers' empty-world walk every 10 s instead of 2. 0: the v1.0.12 rates.
    //   actor_index=1: the walks of enemy target, enemy sync (its enemies and its camps), the boss census, the carriers and the bots
    //     read one shared index of the registry, read a slice per frame (one pass per 500 ms with a partner, 2 s alone); each falls
    //     back to its own walk while the index is not fresh. The target table's fallback walk is the bulk form (one array read and
    //     one header read per actor instead of three reads per slot). 0: each module walks the registry itself.
    // Default 1 (all three) since hidden runs r17 20261219-110551-perf-host-alone (host alone: 0-1 ticks over 8 ms a minute, was
    // about 60) and 20261219-111434-perf-two-games (the launcher's Local test ini, no key lines: alone, then a late join), with the
    // consumers re-run on the index: 20261219-112628-two-games-carrier-guard, 20261219-112815-two-games-bot-follow,
    // 20261219-113742-two-games-enemy-target-defaults PASS, 20261219-113334-two-games-enemy-camp and
    // 20261219-114131-two-games-boss-share-ww1 every required behaviour step ok (docs/hidden-testing.md "r17: B2"); on the final
    // DLL (the index dedupes every pass, the MULE table keeps a MULE one missed pass) 20261219-125845-perf-host-alone,
    // 20261219-125235-perf-two-games, 20261219-130538-two-games-enemy-target-defaults PASS ("r17: review fixes").
    bool perf_log = true;
    bool perf_alone = true;
    bool actor_index = true;
    // Round 13 (the Discord report "the guest is flying in the air infinitely even after reloading save"; docs/real-partner-body.md
    // "The self body throws Sam"; self_throw_rules.hpp): the self view's body is a solid entity the mod spawned at Sam and
    // places on him every update.
    //   body_collision_off=1: the self body spawns 60 m below Sam, its collision is turned off at its realize (before the follow
    //     places it on him: Entity::SetCollisionEnabled(false), byte-checked, as every copy the mod spawns) and checked every
    //     second while shown (found on again more than 3 times: the body goes for the session; unreadable or not off again: a
    //     new one spawns, the second time in a world the body waits for a new world).
    //   self_throw_guard: 0 off, 1 log only, 2 Sam thrown while the self body is live (a fast shaking path, a drag of 11 m/s
    //     or more across the ground, or a lift of 2.5 m within a second, two seconds in a row, on foot outside loads, cutscenes and menus): the fit off, the body torn down,
    //     Sam shown, the body refused until a new world loads; its second trip refuses it for the session; one native info-log
    //     line.
    // body_collision_off: default 1 since hidden run 20261212-002421-self-body-fling-fix (PASS, pinned 1: cliff_fbk, cliff_tar and
    // security_v02 went from 17-18 physics instances to 0 at their realize; no follow-4 gate skip, no throw window, every body
    // walked at the controls' 4-6 m/s; the before run 20261212-001655 with it 0: cliff_fbk threw Sam with follow 4, follow 2
    // and the fit off, security_v02 lifted him 8-16 m).
    // self_throw_guard: default 2 since hidden run 20261212-003420-self-body-fling-guard (PASS, body_collision_off pinned 0 so the
    // bodies throw: cliff_fbk tripped it 2 s after its show (drag, 19.6 m/s), then with follow 2 and the fit off (its second
    // trip: for the session), security_v02 tripped it (shake, 25 m/s); cliff_tar and security_v01 never did; the fix run
    // 20261212-002421 logged no bad window with it 1). After the review fix (jerks judged on velocities, uneven frames skipped):
    // 20261212-022711-self-body-fling-guard (PASS: cliff_fbk and security_v02 still trip it, the controls do not) and
    // 20261212-025529-self-body-fling-fix (PASS).
    bool body_collision_off = true;
    int self_throw_guard = 2;
    // Self view headgear (docs/real-partner-body.md section 20): with the fit on, Sam's cap and glasses get an offset of
    // their own in his head helper's frame (the accessory's own mover), made for the character's head, instead of the
    // head lift. Default on; self_headgear=0 keeps the v0.11 head lift.
    bool self_headgear = true;
    // Self view feet (section 21): her own feet are scaled to nothing under Sam's equipped boots. Default on;
    // self_feet_hide=0 keeps her own boots under his.
    bool self_feet_hide = true;
    // v0.23: Fragile's porter suit (fragile_suit) in the suit colour of the player she stands for (that player's own Sam's
    // porter-suit colour: the palette, silver, gold), on both screens (docs/real-partner-body.md section 27). Round 6: the
    // fallback when that colour has no edited textures; default off (her own navy suit); 1 = the v0.23 tint.
    bool fragile_suit_colour = false;
    // GitHub issue #6 (docs/real-partner-body.md sections 9.4 and 27.2): Sam's story suit on both screens.
    // partner_sam_variant=1 (default): our Sam in the starting suit (variant 2, the prologue and Episode 1) is the sam_mule
    // body on the other screen (STJ1 body_id 15); 0: always the porter-suit body (v1.0.2). fragile_start_colour: the row a
    // fragile_suit player's Fragile wears while her Sam wears the starting suit (-1, the default: the measured light grey,
    // suit_colour_math.hpp kStartSuitRow; 0..16 forces a row).
    bool partner_sam_variant = true;
    int fragile_start_colour = -1;
    // Fragile's textures (docs/textures.md): the folder of the player's edited PNGs, as the launcher writes it (UTF-8).
    // The mod only reads it (its built textures are cached in its own cache\built-textures). Hidden runs: only a folder inside the run's own folder.
    std::string textures_dir;
    std::string automation_run_dir;  // hidden runs: the run's folder the supervisor names (textures_dir must lie inside it)
    // Round 6 T2 (docs/textures.md, docs/real-partner-body.md section 29): the guest's edited pictures on Fragile's suit, by
    // her Sam suit colour, on both screens. 0 = no loader, no detour, no texture messages. send: the guest sends its look to
    // the host; receive: the host takes it; hot_reload: a saved PNG shows again a few seconds later.
    bool fragile_textures = true;
    bool textures_send = true;
    bool textures_receive = true;
    bool textures_hot_reload = true;
    bool textures_free = true;  // a texture of ours unused for 5 s is released (0: kept for the session, at most 48)
    // Round 8 (docs/textures.md "Ready-made colours"): a colour folder 01..16 with nothing painted wears Stranded
    // Together's ready-made colour (made from her Original pictures); 0: her own suit there (the v0.24 rule).
    bool textures_defaults = true;
    // Partner boots (section 21): the sender's equipped boots as a gear item (STC1 kind 7) and, on the other screen, a
    // cutscene boots prop posed from the partner body's legs with the partner's own feet scaled away. Default on;
    // boots_sync=0: nothing read, sent or spawned (the partner shows its own model's boots).
    bool boots_sync = true;
    // Round 6 T3 (docs/real-partner-body.md section 30, docs/textures.md): how her boots look on both screens. boots_look_own
    // (session.ini boots_look=own, the default): her own model's porter boots, painted with the user's pictures of the guest's
    // boot type; no boots prop, her feet never scaled, Sam's boots entity hidden under the self view. boots_look=prop: Sam's
    // boots on her feet (v0.22). boots_own_porter (prop only, default on): sole grass and intact porter boots keep her own.
    bool boots_look_own = true;
    bool boots_own_porter = true;
    // Round 7 (docs/real-partner-body.md section 32): Sam's skeleton (exoskeleton) on a body that is not Sam (Fragile), on
    // both screens: an "exo carrier" (a demo_sam_clean body showing only the skeleton pieces) posed from her body. Default
    // on; exo_carrier=0: no carrier (her body shows no skeleton, as before).
    bool exo_carrier = true;
    // Issue #28 (docs/real-partner-body.md section 49): how her accessories track her body, a mask: 1 the gear placement history
    // kept over a republish of moved offsets, 2 the exo carrier's root joint in its own pose and the carrier placed on her world,
    // 4 the carrier's last pose written again by an update without a fresh one, 8 the self view's carrier placed in its own
    // update on her world for that frame. Default 15 since run 20261209-161955-two-games-exo-track (PASS: the self carrier's
    // drawn error, Fragile running in the speed skeleton, max 15-24 cm with 56-72 frames over 3 cm in about 830 moving frames
    // at 0 -> max 1.9-2.1 cm, none over 3 cm at 15; all four skeletons and the porter and Deadman self views likewise; saves
    // unchanged, 0 OTGC writes). 0: as v1.0.5.
    int exo_track = 15;
    // Round 20 (docs/real-partner-body.md section 41): the suit rig on that carrier, on both screens: the porter suit's hardware
    // that joins her gear to her body (the BB pod's chest mount and pipe, the backpack's straps and hip belt on the partner's
    // screen, the hip rig) while the sender, in the porter suit, wears the pod, the backpack or a piece on the hips. Default
    // on; exo_rig=0: as round 19 (the pod and the frame with nothing between them and her). exo_rig_extra (default 0): the
    // optional parts, a mask (1 legbelt, 2 cantmount, 4 subpouch, 8 bodyparts), for looks only.
    bool exo_rig = true;
    int exo_rig_extra = 0;
    // Round 11 (docs/real-partner-body.md section 34): what Fragile (fragile_suit) wears in the private room, on both screens.
    // room_outfit=black (default): her black suit (demo_fgl_new, body 3 "fragile"), changed while the game changes Sam's
    // clothes (or on the load into the room) and back to the porter suit on leaving; suit: the porter suit there too
    // (v0.25). The launcher's Tools > Fragile's textures "FRAGILE IN THE PRIVATE ROOM".
    bool room_outfit_black = true;
    // Round 11 (docs/real-partner-body.md section 37): her rain hood, on both screens, while Sam's hood is up (timefall): the
    // exo carrier draws Sam's hood of the same type on her. fragile_hood=2 (default): with the game's own unfold where the
    // carrier can play it (else as 1); 1: the timed swap (the raised hood appears when Sam's is up); 0: off (v0.25: no hood,
    // her hat stays on in the rain). hood_hair=1 (default): her hair hidden while her hood is drawn; 0: shown.
    int fragile_hood = 2;
    bool hood_hair = true;
    // Round 12 (sections 37.5, 37.6): hood_colour=1 (default): the carrier dressed in the colour her suit wears (her hood
    // matches her suit); 0: in the sender's Sam's colour (v0.26). Round 13 (section 37.8): hood_fold_hide=1 (default): her
    // folded hood (the roll on her collar, mesh D of her suit) hidden while the raised hood shows, per body, through the
    // view mask of its slot in that body's own mesh instance tree (her LOD0 pinned meanwhile); 0: not hidden (v0.27).
    bool hood_colour = true;
    bool hood_fold_hide = true;
    // Round 20 (docs/textures.md "The Fragile Express logo", real-partner-body.md section 42): fragile_logo=1 (default): the
    // BRIDGES print on her raised hood (the exo carrier's Sam hood) and on the Bridges cap she wears replaced by the FRAGILE
    // express wordmark, through copies each game makes from its own extracted pictures (Logo (reference)); the guest's
    // choice rides its LOOK (flags bit 2) so the host draws the same. 0: BRIDGES (v0.32). Sam's own hood and cap never change.
    bool fragile_logo = true;
    // Round 32 (docs/real-partner-body.md section 43): self_cutscene, what this screen shows of its own player in a cutscene
    // while the self view is on: 1 (default) Sam in every cutscene, in-game cutscene and movie (the game state; the playable
    // private room keeps her), 2 the same or while Sam is bound to a sequence (ControlledEntity_ExportedIsBoundToSequence)
    // for every body. 0 (v0.45: Fragile acting out the cutscene in his place) is refused with a log line since the character
    // choice (D5: cutscenes never show Fragile in place of Sam). partner_cutscene_hide=1 (default): the partner's body is
    // taken away while either player is in a cutscene (or the partner's Sam sleeps 1 s: a load, knot space) and comes back
    // 1 s after; 0: as v0.45 (the partner body acts out the other player's cutscene, and stands frozen up to 10 s while
    // that Sam sleeps), for Sam only: with a body that is not Sam on either side it stays on (player_sync logs it).
    int self_cutscene = 1;
    bool partner_cutscene_hide = true;
    // Round 42 (M8 G65, room_rules.hpp): partner_room_hide=1 (default): while this player is in the private room its game
    // sends hidden poses (kPoseRoom) so the partner's game takes the body away and posts one line "<name> is in the private
    // room" in its own info log; the body comes back 0.3 s after the first live pose. 0: as before (live poses from the room).
    bool partner_room_hide = true;
    // Round 48 (M14 G122, presence_rules.hpp; docs/coop-session.md "Partner activity, the tag's gates, lifts and doubles"):
    // partner_activity_notice=0 (default): the partner's activity (its pause menu, map, terminal, cargo menu, photo mode, weapon
    // selector, radio call; a 4-bit code on its poses) is only logged. 1 (opt-in; needs the user's choice): one line in the
    // game's own info log once one has lasted 30 s ("<name> is in the map"). Never a tag suffix or a banner (native-UI rule).
    bool partner_activity_notice = false;
    // Round 48 (M14 G129, npc_double.cpp): npc_double_guard=1 (default): while an entity of the partner's own story character
    // (an in-engine scene's Fragile, a Die-Hardman hologram, ...) stands within 30 m of the partner body, the porter body is
    // shown instead (back once none is within 40 m for 5 s). 0: never.
    bool npc_double_guard = true;
    // Round 32 B (docs/real-partner-body.md section 44): cutscene_sync=1 (default): each game tells the other when it plays a
    // cutscene (SCN1 on channel 6), the other shows "<name> is in a cutscene"; in a host_save=1 session the guest also waits
    // (its input held) until the host's cutscene is over, at most 10 min, unless cutscene_hold=0 (the banner only). The host
    // is never held. Both games playing the same cutscene (the same root GUID within 5 s) are "linked": nobody waits.
    bool cutscene_sync = true;
    bool cutscene_hold = true;
    // Round 38 (M4 G33, docs/coop-session.md "Holds"): cutscene_hold_max_s=60 (default; 0, or 10..600): a guest held behind a
    // host cutscene she cannot follow goes on ('Keep playing') after this many seconds of it, the banner staying; the F9
    // menu's Keep playing frees her earlier. 0: only the 10 min cap.
    int cutscene_hold_max_s = 60;
    // v1.5.3 (docs/coop-session.md "Two players at terminals"): cutscene_terminal_free=1 (default): the host at a terminal or
    // making a delivery (its cut-ins are cutscenes to the game) never holds the guest, and a guest at a terminal of her own is
    // never held. A story cutscene of his still holds her once she is out of it. 0: every cutscene of his holds her, as before.
    bool cutscene_terminal_free = true;
    // Round 32 C (docs/real-partner-body.md section 45), host_save=1 only: cutscene_pause_sync=1 (default): either player's
    // cutscene pause opens the other's too, either one's resume closes both; a guest held behind the host's cutscene pauses
    // and resumes it with START. The skip is the host's: a guest's Skip is refused while its cutscene is linked to the host's
    // (cutscene_guest_skip=solo, the default: its own solo cutscenes may be skipped; never: not even those), and the host's
    // skip skips the guest's copy of the same cutscene too. With host_save=0 nothing here acts.
    bool cutscene_pause_sync = true;
    int cutscene_guest_skip = 1;  // 0 never, 1 solo (scenerules::GuestSkip)
    // Round 32 D (docs/coop-session.md "Story follow"), host_save=1: story_follow=1 (default): the host's story is watched
    // (done missions, episode); after a change the game's own next save is offered to the guest (STX1 reason 6, STORY kind 9),
    // which loads it once its game is clean for 3 s (never in a cutscene; at the latest after story_follow_wait_s, default
    // 120, 10..900), checks the story and teleports to the host. No save is ever forced. story_guest_lock (round 39 M5 G41:
    // default 3, bits 1 main / 2 sub; the launcher writes it for a guest; 0 off, 1 main only as before): the guest's game
    // refuses the success (her delivery) of a main / sub order and the start of a main order itself (the host's story leads;
    // storyrules::LockRefusesSuccess / LockRefusesStart). story_warn=1 (default), host_save=0: the
    // two games compare their story (SCN1 STORYTAG) and a banner says when they differ (cosmetic only).
    bool story_follow = true;
    int story_follow_wait_s = 120;
    // Round 39 (M5 G42, docs/coop-session.md "Order changes and the host's follow save"), the host, with story_follow=1:
    // story_follow_quicksave=1 (default; the launcher writes it for every host_save host): right after one of his main or sub
    // orders starts, completes or fails, at his next safe point (no cutscene, menu, terminal, boss fight, radio call, ride,
    // load...) the mod asks his game for its OWN autosave (DSCreateSaveGame type 4; the game may refuse it: combat, enemy
    // territory, the cooldown), so the guest follows within seconds. 0: the guest follows at his next save of his own.
    bool story_follow_quicksave = true;
    // r25 (docs/coop-session.md "His quick save when no other save comes (r25)"), the host: when the story changed this many seconds
    // ago and the only save written with it is the game's own quick save (his private room: no autosave comes there), that quick save
    // is offered to the guest. 0: quick saves are not used for the story follow (as up to v1.5.2).
    int story_follow_quick_s = 60;
    // GitHub issue #37 (docs/coop-session.md "Order changes and the host's follow save"), the host: follow_skip_order_start=1:
    // an order START alone (nothing completed or failed) no longer arms the story follow (no follow save, nothing offered): the
    // guest keeps playing and her game gets the order with the next follow save another change arms (his next completion, fail
    // or section; a plain save of his does not bring it; another start alone is skipped too). The D2 mirror starts his main
    // order in her world meanwhile; a sub or standard order has no marker, order-list entry or compass destination in her game
    // until then (review fix, round 12: the wording; his cancel of a skipped order arms nothing). Before, his order accept asked his game for an autosave and her load of it was a black screen and a rollback
    // with her pack replaced by his (the #37 report). Completions and fails still arm it. The launcher writes none. 0: as before.
    // Default 1: hidden run 20261211-195859-two-games-order-once passed (his Order 3 start: no follow; she kept playing).
    bool follow_skip_order_start = true;
    // Round 39 (M5 G44, docs/coop-session.md "World progress"), the host, with story_follow=1: his world progress (each place's
    // connection level and points, the preppers' and the chiral network's Q-pid units) is part of the story the guest follows.
    // A change of it alone (a standard order, a level up, a prepper joining; done_crc and the orders unchanged) arms a
    // low-priority story follow: no save is asked for, his game's next save is offered at most once per story_progress_gap_s
    // (default 120, 30..3600; 0: the world progress is not followed, as before).
    int story_progress_gap_s = 120;
    // Round 44 (M10 G80, docs/coop-session.md "Roads and signs"), the host, with story_follow=1: a newly completed auto-paver
    // (type 36 at its last level: a road built) is part of the story the guest follows: it arms a normal story follow (with
    // story_follow_quicksave=1 and a partner linked, the follow save), so her world gets the road with his next save.
    // 0: roads are not followed (her world gets them with whatever save follows next, as before).
    bool road_follow = true;
    // Round 45 (M10 G80 phase B, the user's decision (b) 2026-12-05: roads work like structures under HOST PAYS), both games,
    // with resource_ledger=1 and host_save=1: road_contrib=1 (default): her auto-paver devote in her sandbox goes to the host
    // as a request (a road spend of the resource ledger, once per spend id); his game applies it to his paver through the
    // game's own path and pays it from his carried materials, or refuses it (one native info-log line on her side). 0: her
    // devotes stay in her sandbox (as before round 45).
    bool road_contrib = true;
    int story_guest_lock = 3;  // storyrules::kLockDefault
    // GitHub issue #2 extra D2 (docs/coop-session.md "The host's order start mirrored (D2)"), the guest of a host_save=1 session
    // with story_guest_lock on: story_guest_order_mirror: 0 off; 1 log only ("would start"); 2 her game's thread starts the main
    // order the host has in progress (his ORD1) in HER world through the game's own order start 0x1433B80A0(MS, id, 0, 0), the
    // lock's trampoline, once her world is clean (no cutscene, load, terminal, menu, private room), the order is not in progress or
    // completed here, its episode is not later than hers and it starts in her area (storyrules::OrderMirrorDecide); 3 also lets
    // her own game's non-terminal start of such an order through the lock (option A; opt-in). Her success (delivery), the host's
    // world and the game server stay untouched. The start makes the order's cargo in her world too (Order 3's body bag): with
    // strip_order_cargo=1 (the launcher's) her new copy goes through the game's own DeleteBaggage ("order cargo is the host's"),
    // for the proven orders only (storyrules::kMirrorDeleteOrders: Order 3; any other order's copy is kept and logged DUPLICATE, as
    // a cargo loss could fail her copy of it), and each delete pass only while her world is still clean and settled right then
    // (storyrules::MirrorDeleteDecide: no host save on its way or loading, the same world, no terminal, menu, cutscene or Game
    // Over; postponed, dropped after +13 s). The launcher writes none. Default 2 since the hidden runs 20261208-084511-two-games-order-mirror (point 11: his Order 3 start
    // mirrored 1.1 s after his ORD1 listed it, attempt 4 in her world 0.5 s later, her copy of the body bag deleted, no duplicate at +15 s, her
    // delivery refused, his follow save then verified with Order 3, 0 game-server writes, saves unchanged) and
    // 20261208-085336-two-games-follow-save (the key on: his Order 39 not mirrored, it needs episode 4; his follow save unchanged)
    // passed (and 20261208-085501-two-games-guest-lock with it on: unchanged); 0 until then. 3 stays opt-in (option A is
    // unit-tested only: no seed has her own graph start the host's order).
    int story_guest_order_mirror = 2;  // storyrules::kOrderMirrorDefault
    bool story_warn = true;
    // Round 32 E (docs/real-partner-body.md section 46; needs cutscene_sync=1): section_follow=1 (default): the host's linear
    // sections (the WW1 / WW2 / Vietnam flashbacks, the Beach, Frange, the nightmares) are followed by save: the host's area
    // tracker tells the guest (SCN1 AREA) and a section's start or end arms story follow at once (the game's next save there
    // is offered without the 20 s spacing; none is forced). section_hold=1 (default), host_save=1: the guest is held while the
    // host is in a section it is not in, until that save; its Game Over and Knot Space also hold the guest inside a linear
    // section (round 38: a banner only in the open world), its staff roll anywhere.
    // host_save=0: a banner only.
    // Round 33 S2 (docs/coop-session.md "Section follow"): section_follow_area=1 (default), host_save=1 guest: the guest takes
    // every area change of the host's itself, at the host's position (else the area's arrival point): into each linear
    // section, from one to the next, back out to the open world and across the open regions; it is held only while that
    // follow cannot run, and the host's next save there still brings the mission state. 0: the flashbacks only (round 32: in
    // from the open world and out again); the other sections are joined at the host's next save there, held until then.
    bool section_follow = true;
    bool section_hold = true;
    bool section_follow_area = true;
    // Round 33 S3 (docs/coop-session.md "Cutscenes together"; needs cutscene_sync=1 and host_save=1): cut_follow=1 (default):
    // the guest plays the host's cutscenes. The host's cutscene start (its sequence network's Start, or story_cut's play fact)
    // goes to the guest (SCN1 CUTPLAN); the guest starts the same network the same way (teleported next to the host first when
    // farther than 40 m), within 3 s, else it is held as before. Both then play it linked: the host alone skips, either one
    // pauses both, and a guest more than 30 frames behind is seeked forward. 0: the guest is held through the host's cutscenes.
    bool cut_follow = true;
    // GitHub issue #2 (docs/coop-session.md "Cutscenes together"; the guest of a cut_follow session): cut_relay=1 (default): a
    // demo cutscene her own mission starts by its play fact is held on her side (the mission's set of the fact is kept back) and
    // the host is told (SCN1 CUTASK); when the host walks into the same cutscene his CUTPLAN starts it for both, else after
    // cut_relay_wait_s (default 120, 0..600; 0: only a refusal, the link or the host going down release it) she plays it alone.
    // The host's copy is never started for her and nothing is written to his save. 0: she plays her own trigger alone as before.
    bool cut_relay = true;
    int cut_relay_wait_s = 120;
    // GitHub issue #2, the pull (docs/coop-session.md "Cutscenes together", "The pull"; host and guest of a cut_follow session):
    // cut_pull=1 (default): when the partner's story cutscene begins and this game plays none, this game's Sam is put where the
    // partner's Sam crossed into its trigger (cut_pull_lead_m, default 0.75 m, 0..3, on along its heading) and this game's own
    // trigger plays its own copy; the cut follow links the two. No cutscene of its own within cut_pull_fire_s (default 5, 1..20):
    // Sam goes back. cut_pull_max_m (0..20000; 0 = no limit): no pull from farther. 0: nobody is moved for a cutscene.
    // cut_follow_stream_s (default 15, 3..60): how long a plan of the host's stays open for this game's own copy (its lead-in
    // runs first) and for a teleported follow's scene to stream in.
    // GitHub issue #27 ("Teleporting to other player randomly"; docs/coop-session.md "Fewer teleports (issue #27)"):
    // cut_pull_max_m defaults to 120 (was 0, no limit: a cutscene of the partner's across the map pulled this game's Sam there;
    // 120, not 100: the prologue's pull of a guest still at the spawn is 105 m, runs 20261208-031847 / 20261208-113248).
    // Default 120 since the hidden run 20261209-115622-two-games-cutscene-pull-far passed (her
    // pull refused at 942 m, no teleport).
    bool cut_pull = true;
    int cut_pull_fire_s = 5;
    double cut_pull_lead_m = 0.75;
    double cut_pull_max_m = 120;
    int cut_follow_stream_s = 15;
    // GitHub issue #27 (docs/coop-session.md "Fewer teleports (issue #27)"; both roles of a cut_follow session): cut_short_s (0..120,
    // default 15; 0 = off): a cutscene shorter than this (its demo row's longest root sequence in tools/testenv/cut-roots.txt,
    // StopFrame at 60 frames a second; a row whose length is not known counts as long, and so does an in-game lead-in, kind 2,
    // which always runs into a story demo) never moves anybody: no pull, and the host's plan for it is followed only when the
    // guest's own copy is near enough to start without a teleport (else held, nothing moves). Default 15 since the hidden run
    // 20261209-115917-two-games-cutscene-short passed (cut_short_s=60 over the 30 s row 16: her follow held, nothing moved).
    int cut_short_s = 15;
    // Review fix (#27): cut_follow_max_m (0..20000; default 0 = no limit): the guest's follow of the host's story cutscene (his
    // CUTPLAN, a row of cut_short_s or longer) teleports her to his scene from ANY distance, on purpose: the user's decision is
    // that story cutscenes play 1:1 for both players (issue #2), so a long story cutscene of his across the map still takes her
    // there (under the game's own fade, move_fade=1). > 0: a follow farther than that is held instead (no teleport; she plays
    // it only when near). Opt-in, not run in a hidden run yet (unit-tested: CutFollowNext).
    double cut_follow_max_m = 0;
    // GitHub issue #27: move_room_guard=1 (default; both roles): no automatic move of this game's Sam (the cut pull, the host's
    // plan's teleport, the fast travel follow, the story follow's and the regroup's teleport to the partner, the section
    // arrival's placement) while this game or the partner is in a private room, within 10 s of leaving one (kMoveRoomAfterMs),
    // or while either game plays a private-room cutscene (a root of class 'room': the lift, the room's own cuts); a pending one
    // is dropped then, never made later. A pending fast travel follow of the guest's is also dropped when she enters or leaves
    // her private room. The flashback follow (cut_movie_follow) moves no Sam and is not touched. 0: as before (PlacementGate
    // alone held them while she was in the room, and they fired when she left it). Default 1 since the hidden run
    // 20261209-120318-two-games-flashback-follow passed with its lines (both games: refused in either room, under 10 s after
    // leaving, then allowed again; no dedicated run drops a real pending move: the unit tests cover that).
    bool move_room_guard = true;
    // v1.5.3 (docs/coop-session.md "The void and the private room (v1.5.3)"; the launcher writes none of them).
    // cut_room_own=1 (default; the guest): the private room's demos are each player's own: her set of one's play fact is never held
    // for the host, and she is not held (input blocked) behind a private-room cutscene of his or while she is in her own room.
    // cut_void_back=1 (default; the guest): a cutscene chain that left her Sam at the world's origin with nothing playing puts her
    // back where she last stood. cut_plan_late=1 (default; the host): a story demo whose play fact comes after the segment's one
    // re-opened decision still gets its CUTPLAN. 0: as in v1.5.2. Unit-tested; not run in game yet.
    bool cut_room_own = true;
    bool cut_void_back = true;
    bool cut_plan_late = true;
    // GitHub issue #27 (the guest of a story_follow session): story_follow_near_m (0..200, default 30): after a story follow's
    // load (the host's save), the teleport to the host is skipped when she is already this close to him (the load put her at his
    // save's place). 0: always the teleport, as before. Default 30 since the hidden run 20261209-120032-two-games-story-follow
    // passed (her load put her 0.0 m from him: no teleport).
    double story_follow_near_m = 30;
    // GitHub issue #27: move_fade=1: the automatic moves (the host's plan's teleport, the story follow's / Game Over's / retry's
    // teleport to the host, the fast travel follow, the faint regroup, the section arrival's placement; not the cut pull, whose
    // own trigger begins a cutscene 0.1 s after it) are covered by the game's OWN screen fade, the one its mission scripts call
    // (DSUINodeGraphBindings FadeOutScreen 0x1430549A0 / FadeInScreen 0x143054950, the fade state 0x142FFFCC0; byte-checked in
    // move_fade.cpp, a miss turns only the fade off; skipped while the game's own fade runs): the screen cut to black right before the
    // move, then faded in from there (Middle) 0.7 s later. No mod-drawn panel. Default 1 since the hidden run
    // 20261209-120532-two-games-move-fade passed (the story follow's teleport covered: black, placed, faded in; 23/23 byte checks;
    // the test cover of 20261209-115622-two-games-cutscene-pull-far: none -> black -> fading in -> none).
    bool move_fade = true;
    // GitHub issue #2 stage 2 (docs/coop-session.md "Cutscenes together"; both roles): cut_rows, which demo rows of the story
    // catalogue the cut follow binds (the host's plan, the guest's follow and held trigger, the CUTASK answer). 3 (default): every
    // followable row (story, a mission's, its Scene known, reviewed not a boss fight's nor the private room's:
    // storycat::DemoFollowable) whatever its play fact's setter (run 20261207-220921: a script-set row followed cleanly); 2: the
    // hand-kept story rows as v1.0.3 followed them and the scanned followable rows whose play fact only the mission graph
    // references (setter graph); both bind the boss-reviewed rows too (so the guest's refusal names them); 1: the 51 hand-kept
    // rows of v1.0.3; 0: none (no cutscene is planned or held; the pull alone links them). 4 (issue #2 r5 stage 0 i,
    // storycat::kRowsReviewed; not the default: r5 stage 8 proved only row 24's Scene GUID, run 20261208-061101, and showed
    // the X2 row 195 cannot start by an idle start, run 20261208-061304; docs/coop-session.md "Stage 8"): 3 plus the rows whose data stage 0 added (the
    // reviewed class I rows, the X2 self-starting networks, the Scene GUIDs found for the L rows). The launcher writes no cut_rows.
    int cut_rows = 3;
    // GitHub issue #2 stage 3 (docs/coop-session.md "The pull"; both roles): cut_pull_kind1=1 (default): the pull also answers the
    // partner's cutscene with no in-game lead-in (kind 1), named by its runtime root (storycat::kRoots): a shared story demo's
    // that a walk-in or area trigger starts, its mission in progress here, not played here in this world, and (the guest) not a
    // row the host's plan leads. cut_pull_root_ms (default 3000, 500..10000): how long after the partner's begin its root may
    // still come before the pull gives it up. 0: a kind 1 cutscene pulls nobody (v1.0.3).
    bool cut_pull_kind1 = true;
    int cut_pull_root_ms = 3000;
    // GitHub issue #2 r5 stage 2 (docs/coop-session.md "The activation gate and the put-back"; both roles, read only):
    // cut_active_gate=1: the follow and the pull test the row's Scene activation in this world (+0x29C) in place of the
    // mission-in-progress rule: a Scene that is not activated here is held (the guest) or not pulled, with no teleport; an
    // activated one is followed even while her copy of the mission is not in progress; unknown (a byte check off): the mission
    // rule; a row under the private room (room_parent) is never teleported or pulled. 0: the mission rule as before.
    // cut_follow_back=1 (the guest): a follow held after its own teleport puts Sam back where she stood before it (the pull's
    // placement and landing checks). 0: she stays at the scene as before. The launcher writes neither. cut_active_gate defaults
    // to 1 since runs 20261208-010301 (an inactive Scene held, no teleport) and 20261208-011424 (an activated Scene followed with
    // mission 75 not in progress: teleported, linked). cut_follow_back stays 0: no hidden run reached a held follow after its own
    // teleport (a fact clear right after it is refused while her game loads the stream; unit tests only).
    bool cut_active_gate = true;
    bool cut_follow_back = false;
    // GitHub issue #2 r5 stage 3 (docs/coop-session.md "Containment and resync"; a cut_follow session): cut_resync=1: after a
    // followed cutscene whose copy may have left her world off the host's (her Scene forced, her copy stuck and skipped, a
    // mirrored success fact, a teleport to a mission not in progress here, her game moved around it) the guest sends RESYNC and
    // the host (story_follow_quicksave=1, which the launcher writes) arms his story follow whatever the story at his cut's end
    // and asks his game for its own autosave: his save then replaces her world (one load screen for her). Her wide lock and a
    // Steam stats block stay on from the ask until that load (cut_resync_lock_s, 300..900, default 300: never less than the host's
    // follow save wait); her delivery / GBUILD / hand-over relays are held from the diverged copy's start to its end + 10 s.
    // cut_resync_stuck_s (default 15, 0..300; 0 log only): her followed copy still running that long past its end by her
    // timeline (his cut's length plus her start lag) after the host's cut ended, and not linked: skipped here (the host-skip
    // relay's local skip), then a resync. Test keys (hidden runs only): cut_resync_all=1 (the guest asks after every followed
    // cutscene), cut_skip_relay_test=1 (the host: his skip is not sent to her). The launcher writes none of these. Default on
    // since the hidden runs 20261208-015736-two-games-cutscene-resync and 20261208-015950-two-games-cutscene-stuck passed.
    bool cut_resync = true;
    int cut_resync_lock_s = 300;
    int cut_resync_stuck_s = 15;
    bool cut_resync_all = false;
    bool cut_skip_relay_test = false;
    // Round 18 (B1, the tester's "host skipped, my debug menu still shows the cutscene state"; docs/coop-session.md "The dead copy
    // (r18)"; scenerules::CutDead). In all three v1.0.13 guest sessions of the report the guest's followed copy of the Order 3
    // cremation (row 10 cs01_s00700, network d80ceca7) died 0.3 s after its play fact (never bound, no root GUID, its network
    // AutoDestroyed on another branch) and left her game's Cutscene request raised (gs 0x40) for good: every exit of the follow keys
    // off a root GUID or off that bit (the host's skip: "no root GUID here"; the stuck-copy escape: "unskippable"; the resync load:
    // StoryCapHardBlock), so she stood in a "cutscene" with no picture until the host quit to the title.
    //   cut_dead_escape=1: when her copy's watch ended with nothing bound and gs still raised 2 s later (or, for a copy still
    //     registered or one that played, the host's skip of that cut, the stuck-copy deadline, the 10 min cap), the guest drops
    //     the request her copy left (the ids new in the game's Cutscene / InGameCutscene request maps since her copy started, not
    //     0xDEADBEEF, owned by no other live network) through the game's own DSNotifyEndSequence / its InGameCutscene twin with a
    //     stand-in object, lifts a black fade, contains the copy and asks for the resync (reason 5); she stays held behind the
    //     host's running cut. Still raised 3 s after the drop (or nothing to drop): back to the title (QuitGame) and the host's
    //     late-join offer. Never while a sequence plays here, in a terminal, a private room, a movie, a load or an area change.
    //   cut_dead_escape=0: the same detection, logged only.
    //   B2a (the real dead copy, run 20261219-195730-two-games-cutscene-follow-cremation: story pack point 11, the host's lab
    //     Order 3): her copy of row 10 died 1.3 s after its play fact (AutoDestroy, no root) and left id 0x28018AA5 in the
    //     Cutscene map (+0x70; InGameCutscene 0): dropped, cleared 0.0 s after (outcome a). Its owner walk found no owner (the
    //     request id is not the network's / an entity's +0x20), so the "owned by another live network" rule never keeps a real
    //     id: the safety is the root / binding / frame checks and the trigger split (outcome c). The host's dev copy
    //     (story_cut) leaves the same id: the dead-copy drop covers a dev story_cut copy too (drop and fade lift only).
    //   Review fixes (r18): the dead-copy state is keyed on the run (g_rs.gen), not the cut number (a new run of the same cut
    //     number, a new link session's cut #1: clean), and a new copy of the same run clears the last copy's act and triggers (no
    //     stale act quits a healthy copy, no stale trigger drops its request); the quiet trigger waits 15 s instead of 2 s while a
    //     plan of the same host cut waits to start here or the host is in it with no root yet (kCutDeadChainHoldMs). Runs (the
    //     launcher's Local test ini): 20261219-212546 dead-copy, 212920 dead-skip, 213134 dead-quit, 215111 follow-cremation-bag,
    //     215427 stuck, 215707 follow-cremation (the 15 s hold seen: the lab host's copy has no root) (docs/hidden-testing.md
    //     "r18: the review fixes").
    // cut_dead_test (hidden runs only; the guest): 1 her copy's play fact is not set: a test request (id 0x5354DEAD) and a black
    // fade instead (the fade is the test's own: the real dead copy has none), the watch ends 0.3 s later; 2 the same, the drop not made (the fallback); 3 the test
    // request with the network left in its wait loop (only the host's skip ends it). The launcher writes neither. Default 1 since
    // the hidden runs 20261219-190829-two-games-cutscene-dead-copy, 20261219-191106-two-games-cutscene-dead-skip and
    // 20261219-191325-two-games-cutscene-dead-quit passed on the launcher's Local test ini (docs/hidden-testing.md "r18: B1").
    bool cut_dead_escape = true;
    int cut_dead_test = 0;
    // Round 18 (B2c, the tester's report 2: "I watched the first cutscene, then a black screen (no video, no sound) with subtitles
    // in another language, and only after my host finished all the cutscenes I loaded back to the world"; docs/coop-session.md "The
    // black screen of a sequence (r18)"; scenerules::BlackLift). Her game was NOT in a cutscene state during it (the subtitle relay
    // showed the host's lines, which it refuses while her own kind != 0), so the black is a screen fade left down with no
    // cutscene: her copy's fade-out whose chain's next network never ran here, or her held set waiting for the host's next CUTPLAN
    // (cut_relay_wait_s). Nothing in the mod lifted a fade it did not start. The session's log was rotated out of the bundle, so
    // the cause is a theory; the detection line is the evidence a next bundle carries.
    //   cut_black_lift=1: the guest, 4 Hz: the game's fade black (or fading out) for 5 s while her kind is 0, no terminal / private
    //     room / movie / load / area change, no move cover of ours, and the host in a cut, she held, her followed copy ended within
    //     30 s or a cut relay hold of hers active: "[scene] black screen seen|lifted: ..." once per black spell; lifted
    //     (FadeInScreen(Black, Middle), at most once per 30 s) only when her followed copy ended within 30 s or a cut relay hold
    //     of hers is active (critique C10: never a game fade nobody has seen yet while the host is merely in a cut).
    //   cut_black_lift=0: the same detection, logged only ("not lifted (cut_black_lift=0)").
    //   Review fixes (r18): a plan of the host's that came within 15 s and has not started here keeps the black (kBlackPlanWaitMs:
    //     its copy owns the fade); nothing without a local player, in an excluded state, or between the dead-copy fallback's
    //     QuitGame and her next world; the fade object is read (mem::Read) before the game's fade-state get. Runs:
    //     20261219-213323-two-games-cutscene-black-lift (lifted 5.2 s) and 213134 dead-quit (no line during its QuitGame).
    // cut_black_test (hidden runs only; the guest): 1 when her followed copy ends and her game is out of its cutscene with no fade,
    // movefade::TestBlack (a black fade with no fade in of ours: a chain's fade-out whose next network never runs). The launcher
    // writes neither. Default 1 since the hidden run 20261219-194502-two-games-cutscene-black-lift passed on the launcher's Local
    // test ini (docs/hidden-testing.md "r18: B2").
    bool cut_black_lift = true;
    bool cut_black_test = false;
    // Round 19 (B2, the tester's "I watched the 1st cutscene completely fine, then a black screen for about a minute, then
    // gameplay" after the return to Capital Knot City; docs/coop-session.md "The host's chained sequence (r19)"; scenerules::
    // CutStall*, CutDead's soft triggers). Her copy of row 11 played linked and her own game chained on (the s00900 movie,
    // sqCs01S00810); at the end of s00810 her mission graph asked for Order 3's success, the guest lock refused it (as it must:
    // it counts on the host's game) and her flow stopped: gs Cutscene, no root, Sam not bound, request 0x0015DF5D, the fade black.
    // The host's next plan (row 12 cs02_s00100) was held "not startable within 3 s: a cutscene is playing" and nothing retried
    // it; the r18 nets could not act on a played copy before the stuck-copy deadline (18 s after the END of his whole cut): 150 s
    // black (host cut #2 of the v1.0.14 bundle). Hidden run 20261220-103209-two-games-cutscene-chain-knot reproduced the refusal,
    // the same id and the black (175 s).
    //   cut_stall_rescue=1: (S3) a refused completion during her followed copy, then 8 s rootless in a cutscene state (no root, Sam
    //     not bound, no terminal / room / movie / load / results screen): the dead-copy act (drop only the ids new since the run's
    //     snapshot, at most 4, owned by no live network; the fade lifted); (S4) a host plan that meets such a stall of a copy that
    //     PLAYED (3 s old; 15 s at wait point c and for a chain plan: run 20261220-123045, row 59's rootless network is no stall;
    //     review fix: a helper network may bridge her own chain) at one
    //     of its three wait points ("this game plays a cutscene of its own", "a cutscene is playing", "the last followed cutscene
    //     is still being watched") while its network waits in her registry: the same act, then the plan starts here (its window
    //     cut_follow_stream_s for a chain plan or a stall); with no plan, the host's root of the same cut moved to one her copies
    //     never showed and she is stalled 15 s: the same act; (S5) a plan held at one of those wait points while her copy was
    //     stalled is re-opened once when she is freed within 30 s while his cut of it runs (never one started meanwhile by another
    //     path or a row she already watched in this world). A stall is a Cutscene state only, never her own InGameCutscene (review
    //     fix: those are rootless and unbound by design). These soft triggers never send her to the title: nothing droppable,
    //     or still stalled 3 s after the drop, and they are spent for the copy (the r18 strong triggers then run as before).
    //   cut_stall_rescue=0: as v1.0.14 (the triggers logged only, the 3 s window, no re-open).
    // Default 1 since the hidden run 20261220-131439-two-games-cutscene-chain-knot passed on the launcher's Local test ini (S3:
    // 0x0015DF5D dropped 8.0 s after her refusal, the fade lifted, out of the state 0.0 s after). S4 / S5 rest on unit tests and
    // a code read: run 20261220-123045 fired S4 on row 59's healthy rootless network (now a played copy is required and wait
    // point c waits 15 s), and no lab seed has a host network after a played copy's stall (runs -124550, -125059). Review fixes
    // rerun: 20261220-141629-two-games-cutscene-chain-knot PASS (dropped 8.0 s after her refusal).
    // The launcher writes none (docs/hidden-testing.md "r19: B2").
    bool cut_stall_rescue = true;
    // GitHub issue #2 r5 stage 4 (docs/coop-session.md "The fact mirror"; host_save=1, cutscene_sync=1): the host reads the
    // allow-listed facts (tools/testenv/mirror-facts.txt) in his world (read only) and sends them (FACTS) at cut_mirror_hz, on a
    // change, every 2 s, on her FACTREQ and right before each CUTPLAN; the guest sets those that differ in her world (a throwaway
    // copy of his save) with the game's own setters so her Scenes activate as his do. cut_mirror: 0 off, 1 log only (the guest
    // logs "would set"), 2 apply. cut_mirror_hz 1..10 (default 4). cut_mirror_flags=1: an earlier demo's flags (AlreadyPlaying,
    // *_end, finished; rising only, once that demo is over on both sides); cut_mirror_int=1: ldf_story_progression_int (rising
    // only); cut_mirror_success=0: an order's success facts (…_success, …_cleared, mission_success, porter_rescued) are never
    // set while their mission may be in progress here (critic C15; the resync brings them). The launcher writes none of these.
    // cut_mirror defaults to 2 since the hidden runs 20261208-025751-two-games-cutscene-mirror and
    // 20261208-030936-two-games-cutscene-mirror-missed passed (1 log only until then).
    int cut_mirror = 2;
    int cut_mirror_hz = 4;
    bool cut_mirror_flags = true;
    bool cut_mirror_int = true;
    bool cut_mirror_success = false;
    // GitHub issue #2 r5 stage 5 (docs/coop-session.md "The Scene override"; the guest of a cut_follow session): cut_force=1: a
    // planned row whose Scene's condition is false in her world, that the fact mirror will not move (a per-player fact, a success
    // fact, an unlisted one) and that is force_safe (demo-scenes.txt; never room_parent, never a boss row), is forced active there by
    // the Scene condition-cache override (route R2: teleport -> landed -> 1 into the caches whose condition pointer is non-null ->
    // SetForcedActivation; re-asserted at 4 Hz; its +0x330 back after her chain and his end), then her copy starts as any follow and
    // the resync (reason 2) replaces her world by his own autosave. Needs cut_resync=1 and a host that takes RESYNC. No network
    // within 30 s: everything put back and held. Her world only (a throwaway copy of the host's save); the launcher writes none.
    // Default on since the hidden run 20261208-035444-two-games-cutscene-force-follow passed (row 40 forced, linked, resync reason 2).
    bool cut_force = true;
    // GitHub issue #2 r5 stage 6 (docs/coop-session.md "Area-arrival cuts"; the guest of a cut_follow session): cut_follow_area_s
    // (0..180; 0 = as before): a host plan that comes while she waits for his area (her area change under way, or he is in another
    // area) stays open this long from its arrival while his CUT for it is still on (else 3 s as before); once she is in his area the
    // mirror, the activation gate and the override run as for any plan and her copy links late (no frame seek). With it her fact
    // mirror asks the host for his facts again whenever her scene array grows. The launcher writes none. Default 60 since the hidden
    // run 20261208-045656-two-games-cutscene-force-area passed (his row 40 plan kept open 16 s until she came back from Central, then
    // her copy linked 31 s late); 0 until then.
    int cut_follow_area_s = 60;
    // Review fix (r5 finding 7): cut_follow_area_early=1 (with cut_follow_area_s > 0): her section follow into WW1 / WW2 / Vietnam /
    // the Beach, and the way back to the area she followed from, starts at his area-change begin (not 2 s after his area settles).
    // Default 0: its only run with a host skip of an early-linked section intro (20261208-044046) left her in a guid-0 cutscene
    // state with her area jump timed out, and the run the stage 6 default rests on (045656) never used it. The launcher writes none.
    bool cut_follow_area_early = false;
    // GitHub issue #2 r5 stage 7 (docs/coop-session.md "Script-set rows, guest first"; the guest of a cut_follow session with
    // cut_relay=1): cut_arm_script=1: her own mission's set of a script-set row's play fact (storycat::kScriptArmRows: cs02_s01910,
    // cs06_s00200, cs06_s00500, cs10_s00360; a node trigger, no Scene condition) is held as a graph-set row's is, but only for
    // cut_relay_script_s (5..60, default 20): her CUTASK pulls the host to her and his own set of it sends his plan (both linked);
    // else her set is made after the hold and she plays it alone. 0: she plays those rows alone at once, as before. The host uses
    // cut_relay_script_s for how long his pull for such a CUTASK may wait. The launcher writes neither. With it, the run of a hold
    // she was released to play alone (and the chain its network sets) is not held again. Default on since the hidden runs
    // 20261208-054416-two-games-cutscene-relay-script (held, CUTASK, his pull, his plan, linked) and
    // 20261208-054620-two-games-cutscene-relay-script-alone (released after 20 s, played alone, its chain not held) passed.
    bool cut_arm_script = true;
    int cut_relay_script_s = 20;
    // GitHub issue #2 extra D4 (docs/coop-session.md "Mission beats both ways"; both roles of a cut_follow session): cut_pull_beats=1:
    // the cs5x-cs7x mission beats (storycat::DemoBeat) are pulled both ways like a main story cut by their kind 1 root: the
    // partner's kind 1 cut of a beat pulls this game's Sam to its place (round 48 refused it: the host's plan alone followed a
    // beat). 0: the kind 1 pull never takes a beat (round 48) and rows 189-194 are never armed. The key does NOT touch the host's
    // CUTASK fallback: the hand-kept armed beats 40-49 (armed by her relay since v1.0.3) still pull the host to her place by
    // CUTASK with 0, as in v1.0.3 (turn cut_relay off for no beat pulls at all). The launcher writes none. Default on since the
    // hidden run 20261208-080230-two-games-cutscene-pull-beat passed (row 40 cs50_s01010 guest first: her unheld set began her
    // copy, the host's pull by its root sqCs50S01010 put him 14 m on at her place, his own copy began 1.3 s later, linked on both,
    // his skip ended hers); 0 until then.
    bool cut_pull_beats = true;
    // GitHub issue #2 extra D4 review fix (the guest of a cut_follow session with cut_relay=1): cut_arm_beats=1, with
    // cut_pull_beats=1 and cut_arm_script=1: her own set of the cs50 NXT beats 189-194 (storycat::kBeatArmRows, missions
    // 1010-1030) is held for cut_relay_script_s as a script-set row's (her CUTASK pulls the host to her, else she plays it alone).
    // Default 0: the hold is unit-tested only (no story pack point reaches missions 1010-1030), and three of the rows are walk-ins
    // whose play fact the walk-in script sets too (setter mixed), a path no run has held. Unheld, those rows are still pulled both
    // ways by their kind 1 root (cut_pull_beats). The launcher writes none.
    bool cut_arm_beats = false;
    // GitHub issue #2 extra D1 (the private room together: the guest entered and left her own private room with the host's) was
    // REMOVED for GitHub issue #27 (the user's call 2026-12-09: no private-room teleports; the BB flashback follow below stays). Its
    // keys cut_room_together, cut_room_return and cut_room_exit are gone (an old ini's line is ignored as an unknown key); its
    // history (no route passed; the scripted exit crashed) is in docs/coop-session.md "Private room together (D1), removed".
    // GitHub issue #2 extra D3 (docs/coop-session.md "Flashback movies together (D3)"; movie_follow.hpp; both roles of a host_save=1
    // session): cut_movie_follow=1: the host's private-room flashback movies (the 25 movie entries of sqn_common_flashback: 18 of
    // the X3 "standalone" movies and the 7 DC movies) play in the guest's own private room too. The host's game is only read (his
    // GameMovie's MovieResource while his game state has PrivateRoom and Movie) and sends MOVIE (CAPS3 kCap3MovieFollow); when her
    // own private room is up and her flashback network is registered, her game sets the flashback's three Global facts in HER
    // world (the enum entry, the cliff bool, the play bool) and her own network plays the same movie through the game's own movie
    // event path; a host skip her copy still shows 1.5 s later is skipped through her cutscene pause. Never called: PlayMovie (the
    // story_movie hang of run 20261128-121454 was its UI movie menu page), GameMovie Play / Stop, the movie player. 0: each player's
    // own flashbacks. The launcher writes none. Her flashback waits while her room is not playable yet (no StayPrivateRoom), a
    // cutscene (the playable room's PrivateRoom|Cutscene|StayPrivateRoom 0x8000000048 is none), a menu or a terminal is up, and is
    // dropped once 20 s late; the fact sets re-read that gate.
    // A vanilla flashback plays as Sam LEAVES his room (the room graph's ExitRoom_Flashback_start / _end, called only by the exit
    // network sqn_common_change_clothes; scratchpad r8 flashback.md), and the room's own exit tail lifts him out after it (Sam
    // bound to a sequence and placed at the lift, ldf_common_term_exitprivateroom, the lift cut-in sqCs50S00911). So the guest
    // who follows his flashback rides the lift out with him by HER room's own exit, as his does: the game's behaviour, not the
    // mod's. The set gate (the crash at ds.exe+0x282D327 of run 20261208-111900, a flashback set over that exit tail): no
    // flashback is set while her Sam's SequenceComponent is bound (+0x50 set, +0x78 0: the faulting branch's own test) or her own
    // room exit runs (ldf_common_play_exit_privateroom / ldf_common_term_exitprivateroom), nor within 45 s of a room movie's end.
    // Runs: P1 PASS 20261208-102717-flashback-lab, P2 PASS 20261208-103230 / -104318 / -112746-two-games-flashback-follow; the
    // gate: PASS 20261208-190903-flashback-lab (the idle room's Sam has no SequenceComponent; the movie and the exit tail bind him
    // from 1.3 s after the movie; dev_flashback refused by the gate; the lift at +18 s). Default 1 since the hidden run
    // 20261208-191626-two-games-flashback-follow passed with no ini override (the launcher ini; the host's req_sq_cs03_s00400
    // played in her room 0.0 s in, the same movie, his skip relayed; both lifted out by their own room's exit 17.9 s after the
    // movie; his second dev_flashback refused by the set gate (Sam bound); no crash; saves unchanged; 0 OTGC writes).
    // The guest must already be in her own private room (she went in herself, or the story follow's load of a host save in his
    // room put her there), else the host's flashback is dropped once 20 s late. Nothing moves her Sam into a room.
    bool cut_movie_follow = true;
    // GitHub issue #3 (docs/coop-session.md "New Game together"; a host_save=1 session): newgame_together=1 (default): when the host
    // starts a New Game, a guest that takes it (CAPS kCap2NewGameTogether) is invited and starts her own New Game in her sandbox:
    // both games play the in-world first-run prompts, and whoever decides the birthday page first is held on the game's own decided
    // panel until the partner has too (newgame_together_wait_s, default 180, 30..600, at most). She loads the host's first save at
    // the story-follow gate as before; newgame_together_adopt=1 (default 0) adopts it without a load when both worlds are the same
    // New Game (ngt::Adopt). 0: the guest waits at her title for the host's first save as before.
    // GitHub issue #5: newgame_together_auto=1 (default; the launcher writes no newgame_together key, so its ini gets this): the guest
    // walks none of the title's New Game pages (dialog, difficulty, confirm, text size). Her NEW GAME label shows the host's progress
    // through his pages, and the INVITE starts her new world with the host's difficulty (her own text size kept). 0: the v1.0.2 way,
    // the game's own dialog opens on her title and she walks the pages herself.
    bool newgame_together = true;
    int newgame_together_wait_s = 180;
    bool newgame_together_adopt = false;
    bool newgame_together_auto = true;
    // Round 39 (M5 G47, docs/coop-session.md "After a followed cutscene"; the guest of a cut_follow session): cut_diff=1
    // (default): her story, Sam's baggage and chiral crystals are read before each followed cutscene, at its end and 30 s
    // after, and the diff is logged. cut_diff_lock_s (default 30, 0..300; 0 off): for that long after a followed cutscene
    // ends, the guest lock (story_guest_lock's detours) refuses every order's start and success, whatever its bits; once more
    // when the 30 s diff shows anything moved.
    bool cut_diff = true;
    int cut_diff_lock_s = 30;
    // Round 34 (docs/coop-session.md "Cutscenes together"; a host_save=1 guest with section_follow=1): section_intro_link=1
    // (default): a linear section's mission intro, which each game plays at the end of its own load into the section (the
    // mission starts it: no CUTPLAN, no root GUID), counts as the same cutscene on both games when each began at its own
    // game's arrival there: the host alone skips it, and the host's skip (kept up to 60 s while the guest still loads) ends
    // the guest's copy 3 s into it. 0: each game's intro is its own (the guest may skip hers; the host's skip is not kept).
    bool section_intro_link = true;
    // Round 35 S0 (docs/coop-session.md "The guest down in a section"; a host_save=1 guest with section_follow=1):
    // section_rescue=1 (default): in a linear section a fall of hers out of the world is caught (placed at the host's position,
    // else the game's safe position), a lethal health write is dropped (the ride health guard's hook), and after 20 s down
    // (KnotSpace / PlayerDied) the host's story-follow save loads in the Seam or her section follow is forced. 0: none of it.
    bool section_rescue = true;
    // Round 38 (G31, docs/coop-session.md "The guest down in the open world"; a host_save=1 session with cutscene_sync=1, set
    // on both games): down_rejoin=1 (default): the guest down in the open world (KnotSpace / PlayerDied) loads the host's save
    // already waiting for her after 3 s, else asks the host for his newest save (an SCN1 DOWN; the host offers it as a story
    // follow even when she has it already) and is teleported to him after the load; the host shows "<guest> is down". 0: none.
    bool down_rejoin = true;
    // Round 24 (r24, docs/coop-session.md "Her boss state after the host's boss (r24)"; the guest of a host_save=1 session):
    // boss_end_follow=1 (default since run 20261224-101248 on the launcher's Local test ini): once her boss is beaten, the guest lock has
    // refused the fight's order and the host has completed it, her BossBattle / AfterBeatBoss state no longer holds a save of his that he
    // made after that (its load ends that state). 0: as v1.5.0 (held until he reloads or she goes down).
    bool boss_end_follow = true;
    // Round 24 (r24, docs/coop-session.md "A scripted Seam (r24)"; the guest, with down_rejoin=1): down_story_seam=1 (default since
    // run 20261224-102201 on the launcher's Local test ini): a down that begins right after a story
    // cutscene she shared with the host, with him in the Seam too (the Prologue's end), is the story's: no ask for his newest save
    // for 100 s (that save starts the scene again). 0: as v1.5.0 (asked after 6 s).
    bool down_story_seam = true;
    // Round 38 (G35, docs/coop-session.md "A faint"; a host or guest with cutscene_sync=1, set on both games): faint_regroup=1
    // (default): a faint (knocked out by MULEs, DSGameState bit 14) is a banner on the other screen (the host's in his AREA,
    // the guest's in her DOWN) and a notice in the SEH1 beacon; after a faint that moved the guest more than 200 m she is taken
    // back to the host; after one that moved the host she gets a one-time offer (hold F or the pad's X) to join him. 0: none.
    bool faint_regroup = true;
    // Round 41 (M7 G57, docs/coop-session.md "Fast travel"; a host or guest with cutscene_sync=1, set on both games): ft_follow=1
    // (default): a fast travel (DSGameState bit 12) that moved a player more than 500 m is an SCN1 FAST to the partner; the
    // host's takes the guest (host_save=1, the same open region) to him once his pose is fresh and he is on foot (a hold-F /
    // pad X offer after 90 s); hers is never refused, only announced on the host's info log. 0: none.
    bool ft_follow = true;
    // GitHub issue #27 follow-up (the guest of a host_save=1 session; scene_sync.cpp, R::FastFollow): ft_room_offer=1: when the
    // host, after his fast travel, SITS in the destination's private room (still in it 30 s after his FAST end; a quick walk out
    // keeps the automatic follow), her follow is never made as an automatic teleport later: she waits (no 90 s offer while he is
    // in there, at most 5 min) and gets the hold-F / pad X regroup offer once the move guard clears. 0 (default; no hidden run
    // gets a fast travel to its end, so this never ran in game; unit-tested only): as before (she is placed once he has been out
    // for 10 s within the 90 s window, then the offer).
    bool ft_room_offer = false;
    // Round 41 (M7 G58, docs/coop-session.md "Arrival points"; the guest of a host_save=1 session with section follow on):
    // frange_follow=0 (default, the safe one): the host in Frange (area 700, the firing range) is not followed: the guest stays
    // where she is, with one native info-log line ("... is in Frange: you stay here"), no hold. 1: followed as a section, landing
    // at the game's firing_entrance_start (not proven stuck-free).
    bool frange_follow = false;
    // Round 41 (M7 G59, docs/coop-session.md "The host on her map"; the guest of a host_save=1 session): partner_map_marker=1
    // (default): one of the game's own user markers (a map route pin: her map, her compass, the game's in-world marker) follows the
    // host's position about once a second while he is in her open region and more than 80 m away (removed under 50 m, when his
    // pose goes stale, on another map, the session's end). Never on the host (his real save would keep it) nor on a host_save=0
    // guest (her own real save). 0: none.
    bool partner_map_marker = true;
    // Round 41 (M7 G60, docs/coop-session.md "Pings"; a host or guest with cutscene_sync=1, set on both games): ping_relay=1
    // (default): a user marker this player places on the map goes to the partner as a ping (PNG1); the partner's game shows it for
    // 15 s as one of its own user markers (only a host_save=1 guest: her sandbox world) or as one line in its own info log with
    // the distance and direction (the host and a host_save=0 guest: a real save keeps every user marker). 0: none sent, none shown.
    bool ping_relay = true;
    // Round 42 (M7 G60 follow-up, docs/coop-session.md "The Hey relay"; a host or guest with cutscene_sync=1, set on both games):
    // hey_relay=1 (default): this player's 'Hey' call (the pad's shout) goes to the partner (HEY1, only to a game whose scene CAPS
    // says kCap2Hey; at most one per 2 s) and the partner's game plays the same shout from this player's body (partner_voice's
    // talking entity at the head: positional, the game's own subtitle when the line has one); the partner's call is played here
    // the same way. Sam's voice only (a partner who is not Sam: not played, logged); with voice_sync=1 on both games the STS1 talk
    // plays it and this does not. No icon or banner. The launcher writes none. 0: none sent, none played.
    bool hey_relay = true;
    // Round 48 (M14 G123, like_relay.hpp; docs/coop-session.md "Likes from the guest"; a host or guest): like_relay=1 (default): the
    // guest's likes (her likes manager's items the online gate drops on her) go to the host (LIKE, SCN1 type 12, only to a host whose
    // scene CAPS say kCap2Like) and the host shows them as a presentation-only like: the game's like-counter pop, Sam's ReceivedLike
    // line, one info-log line a session; his likes manager, save and the game server are never touched. 0: none sent, none shown.
    // The launcher writes none.
    bool like_relay = true;
    // Round 48 (M14 G120 / G128, partner_look.hpp; docs/coop-session.md "The partner's look"; a host or guest): look_sync=1 (default):
    // our Sam's skeleton light (the game's emission values on its skeleton parts), suit battery and paint amounts go to the partner
    // (LOOK, SCN1 type 13, only to a partner whose scene CAPS say kCap2Look); the partner's skeleton light is put on her skeleton
    // pieces here (presentation only). 0: none sent, none shown. The launcher writes none.
    bool look_sync = true;
    // Round 48 (M14 G126, settings_match.hpp; docs/coop-session.md "Difficulty between the two games"; a host or guest):
    // settings_match=1 (default): our game difficulty goes to the partner (SETS, SCN1 type 14, only to a partner whose scene CAPS say
    // kCap2Settings) and the two are compared: when they differ, one line in the game's own info log on each game (no banner).
    // 0: none sent, none compared. difficulty_follow=1 (default 0: the user's choice is open; a host_save=1 guest only): her sandbox
    // profile's difficulty is set to the host's (and back to his when she changes it); her own value back when the link goes. The
    // launcher writes neither.
    bool settings_match = true;
    bool difficulty_follow = false;
    // Round 48 (M14 G24 / G25, docs/coop-session.md "Link security and Steam invites"):
    // pin_guest=1 (default; a Steam host): the first guest SteamID that connects is the only one this hosting session takes
    // (a second account with the same code gets REJECT pinned). 0: any guest with the code may take a free slot (old way).
    // log_redact=1 (default): stranded_together.log never shows a SteamID64, a public IPv4 address or a DST1 code
    // (redact_rules.hpp). 0: shown (a developer's own two-PC debugging).
    // steam_invite=1 (default; Steam transport): rich presence: 'status' (hosting / in co-op) and, on a host until its first
    // guest has joined (pinned), 'connect' = "+stranded_join <code>" so a Steam friend's Join Game starts their launcher's Join
    // with the code; a guest's running game hands a Join request for another host to the launcher. 0: no rich presence at all.
    // The launcher writes none of the three.
    bool pin_guest = true;
    // More than two players, stage 0 (docs/coop-session.md "More than two players"; link.cpp): max_players=2 (default) is the
    // two-player session, byte for byte as before. 3: a host takes up to 2 guests (the star: one link session per guest, each
    // with its own handshake, keys, reliable channels and stats; with pin_guest a Steam host pins its first 2 accounts and
    // refuses a third). The host forwards each guest's presence frames (pose, joints, name, gear, look, sound, ride) to the
    // other guest in RELAYED messages with the origin player; a guest counts them and keeps each origin's name. Everything else
    // (the save, the story, enemies, BTs, vehicles, deliveries) is still between the host and his FIRST guest only; the second
    // guest's other messages are acknowledged and dropped. A guest's value does not matter (it keeps one session to the host).
    // Kept at 2 by default: stage 0 is the link only (the second guest's game gets no save and no body yet). Its hidden run
    // three-games-link passed (20261210-004913-three-games-link: three games, both guests linked, presence relayed both
    // ways, saves unchanged); that proves the link, not a playable third player, so the default is not flipped.
    // Stage 1 (presence, 2026-12-10): with 3 the second guest also gets the host's save (an STX1 sender of her own,
    // coop_session.cpp Guest2), the host's story / section / cutscene follow (his SCN1 follow messages to every guest,
    // players_rules.hpp ToEveryGuest) and every screen draws the second partner (real_body slot real<number>, player_sync ExtraTick,
    // a second name tag). Its hidden run passed: 20261210-012331-three-games-presence (both guests load the host's save and
    // his story follow, every screen draws the other two players named and moving, saves unchanged, 0 uploads); the two-player
    // runs story-follow / cutscene-mirror / body-load-time passed at 2 after it. So the launcher offers 3 (Play > Host,
    // "Players"); the ini default stays 2 and the launcher's choice defaults to 2.
    // v1.5.0: 2..stcoop::link::kOfferedPlayers (8). How many the launcher offers is the launcher's own choice.
    int max_players = 2;
    // relay_thin (a host of five or more players, players_rules.hpp RelayThin): guests far from each other get fewer of each other's
    // joint and gear frames, which saves the host's upload. 0: every frame goes to everybody.
    bool relay_thin = true;
    // extra_gear (every player's own choice; nothing in a two-player game): the backpack and cargo on the nearest two players past the
    // first partner (extra_gear.cpp). 0: their bodies carry nothing. Also off with partner_gear=0.
    bool extra_gear = true;
    // Friendly visits (docs/coop-session.md "Friendly visits"; visit.cpp, visit_rules.hpp, steam_lobby.cpp). Opt-in keys the
    // launcher writes (they stay 0 by default by design: a player ticks them):
    //   visits=1 (a host): "Allow friendly visitors": while in the open world, safe (the follow save's safety test) and with no
    //     friend linked, the host takes one random Stranded Together visitor at a time with NO prompt (auto-accept), for
    //     visit_len_s (default 1200 = 20 min, 30..7200), then visit_cooldown_s (default 600, 0..86400) before it is open again.
    //     Never with max_players 3.
    //   visit=1 (a guest, the "Visit someone" launch on the coop-guest sandbox): the link is held back at boot (no code); the
    //     game searches, joins, takes the per-visit code and plays ONE visit (then Quit Game to the title, "Visit over").
    //   visit_ep_max (a visitor): its own furthest episode (1..15; the spoiler filter: only hosts at that episode or earlier).
    //     0 (default) = not given: no host ever matches.
    //   visit_blocked: SteamID64s (commas / blanks) the host never takes and the visitor never joins.
    //   visit_lobby=1: matchmaking through Steam lobbies (SteamMatchMaking009, steam_lobby.cpp). Default 0: the lobby path is
    //     built and its one-PC selftest passed (run cited in docs/coop-session.md), but a real lobby search and join between two
    //     accounts cannot be proven on one PC and has not been run, so no real visit is made yet.
    //   visit_test_broker=1 (hidden runs only): the lobby's stand-in on one PC: the host writes its open line and the per-visit
    //     code into <mod>\automation\visit-broker\, the visitor reads them; the link is the UDP loopback one.
    // The second half (visit_rules.hpp Rule; no key of its own: it follows visits / visit): the visit ruleset. A visitor game
    // forces friendly_fire / ff_melee / shots_friendly_fire / partner_vehicle_damage / enemy_hits_lethal / resource_ledger /
    // cut_pull / cut_relay / story_guest_order_mirror / newgame_together off and store_guard on (config.cpp), and the HOST
    // enforces the same from the accept to the link's next session after the visit's finish (visit::RulesOn; review, round 11:
    // what she sent before the cut is refused too): her LDG1 spends not debited, her lethal HITs
    // refused, every VOWN CLAIM denied (passenger only), CUTASK answered refused and no pulls of his, no vehicle hits on him,
    // REMREQ only for what she built during this visit; Steam-blocked / ignored players refused like the block list; the
    // other player's name, wherever it shows (the name tag and every info-log line; review, round 11: link::SetShownName),
    // through ISteamUtils::FilterText (else "A porter"), SetPlayedWith on both sides; the host's thank-you LIKE at the end
    // (kCap3VisitLike) shown on her HUD. Proven in 20261210-031102-two-games-visit-rules (forged spend, lethal HIT, CLAIM,
    // CUTASK and a REMREQ of his postbox all refused on the host, her own generator removed) and
    // 20261210-031752-two-games-visit-like (the thank-you shown, the launcher's tally lines).
    // With visits=0 and visit=0 nothing of it runs (the two-player path is unchanged). visits / visit stay 0 by default on
    // purpose (the player's own opt-in: the launcher's Play > Host "Allow friendly visitors" and Play > Join "Visit someone"
    // write them, with visit_lobby=1). Proven in the hidden runs
    // 20261210-022316-two-games-visit-lifecycle (the whole visit through the test broker: open, join, the per-visit code and
    // pin, the fresh autosave, the late join, the automatic move next to the host, the 60 s timer, VIS1 END, the visitor's
    // QuitGame to "Visit over", the host unpinned with the friends' code back and the partner torn down, open again; saves
    // unchanged, 0 game-server writes) and 20261210-020900-visit-lobby-selftest (the lobby calls on one account).
    bool visits = false;
    bool visit = false;
    int visit_len_s = 1200;
    int visit_cooldown_s = 600;
    int visit_ep_max = 0;
    bool visit_lobby = false;
    bool visit_test_broker = false;
    std::string visit_blocked;
    bool log_redact = true;
    bool steam_invite = true;
    // Round 49 (M15 G131, M2 G07, docs/coop-session.md "Steam networking"): the Steam send clamps and buffer, set once (Global
    // scope) when the Steam transport is ready: steam_send_rate_min_kbs (default 256), steam_send_rate_max_kbs (default 1024),
    // steam_send_buffer_kb (default 1024); 0 = Steam's own default. The UDP link ignores them. The launcher writes none.
    unsigned steam_send_rate_min_kbs = 256, steam_send_rate_max_kbs = 1024, steam_send_buffer_kb = 1024;
    // Round 46 (M12 G101, docs/coop-session.md "Throws"; a host or guest, set on both games): throw_sync=1 (default): every throwable
    // this player's Sam throws (grenades: lethal, hematic, electric, smoke, EX; launcher shells) and, in the world that runs them, its
    // enemies' thrown spears and grenades stream to the partner (THR1, only to a game whose scene CAPS says kCap2Throw: a detour on
    // DSThrowable's MsgEntityInit, byte-checked), and the partner's are drawn here as collision-off cutscene props along the arc. The
    // throwable itself, its blast and its smoke stay in the thrower's world (her blast on a host MULE's mirror goes through the HIT
    // relay). No icon or banner. The launcher writes none. 0: none sent, none drawn.
    bool throw_sync = true;
    // Round 47 (M13 G111, docs/coop-session.md "War-section gimmicks"; a host or guest, set on both games): war_gimmicks=1 (default):
    // in the war sections (WW1 500, WW2 510, Vietnam 520) a census of the shell launchers, airplanes and fixed guns ("[war] census"
    // lines, read only); on a host_save=1 guest in the same section as the host her world's shell launchers are frozen (a byte-checked
    // detour on the launcher's fire 0x142DF9460 makes no shell: they fire 0 times at her), and the host's war shells (DSShell: his
    // launchers', airplanes' and mortars' shells, seen by throw_sync's detour on DSShell's init) are drawn on her screen as
    // collision-off props along their arc (THR1 Kind::war_shell, needs throw_sync=1; only to a game whose scene CAPS say
    // kCap2WarShells). Their blasts stay in his world. No icon or banner. The launcher writes none. 0: as before (each world's own).
    bool war_gimmicks = true;
    // Round 47 (M13 G112 + G113, docs/coop-session.md "Story content and rematches"; a host or guest): section_content=1 (default):
    // the catalogued story content beyond the follow (Heartman's lab m510, the tar belt m590, the last order m660, the Ruined
    // Factory m800-820) and the DC rematches (20xxx / 25xxx) in the host's orders in progress are "[content]" log lines on both
    // games, with a rematch's co-op path here (the shared Cliff, the puppet Higgs, the catcher or Titan link, or his world only); a
    // host_save=1 guest gets one line in her game's own info log when he starts one. Read only. 0: none of it.
    bool section_content = true;
    // postgame_follow=1 (default; the host of a host_save=1 session): after his staff roll (the ending) ends, at the first 5 s out of
    // the private room, cutscenes and loads, his story follow is armed whatever the story and (story_follow_quicksave=1) his game
    // asked for its own autosave, so the guest follows him into the post-game. 0: his next own save carries it, as before.
    bool postgame_follow = true;
    // Round 43 (M9 G68, docs/coop-session.md "World cargo"; a host or guest with host_save=1, set on both games): world_cargo=1
    // (default): the cargo lying on the ground near this player's Sam (dropped, placed, thrown, spilled or lost: the baggage
    // manager's pieces on no holder with an entity of their own) goes to the partner (BAG1 census, only to a game whose scene CAPS
    // says kCap2WorldCargo) and the partner's pieces are drawn here as collision-off props (never a real piece). The host keeps the
    // cargo table (session ids, who carries each piece, the guest's pick-up requests: refused until G69's hand-over). No icon or
    // banner. The launcher writes none. 0: none sent, none drawn.
    bool world_cargo = true;
    // GitHub issue #31 (docs/coop-session.md "Her copy follows his piece"; the guest of a host_save=1 session with world_cargo=1):
    // cargo_follow=1: a piece lying on the ground in both worlds (her sandbox is a copy of the host's save: the same NameCode at the
    // same place) follows the host's: while he carries his, her own copy is hidden where it lies (out of her census); when he puts
    // it down (drops or throws it) elsewhere, her copy is moved to his piece's place (the game's own baggage transform setter
    // 0x142CB2E00, byte-checked, inside ScopeMirroring: no online call) and shown: a real piece of her world she can pick up, and
    // his piece gets no prop there. Picked up again by him: hidden and followed again; picked up by her: hers (his world never
    // changes: his piece stays his, the host's side keeps props). Only her sandbox world moves; never the host's world or a save.
    // Default 1 since run 20261209-174850-two-games-cargo-follow (PASS: a MaterialSmall lying in the save; his pick-up hid her copy
    // where it lay, his drop 75 m away moved it there, read back 0.000 m from his piece, her dev pick-up of it within 10 m, 0 pieces
    // left at the first place in her world; host saves unchanged, 0 game-server writes). The launcher writes none. 0: his piece is
    // a prop as before. Review fix (2026-12-09): never a piece he carried in and dropped (kFromSam: no origin), never a piece she
    // had on her Sam this session (wcargorules::PickHerCopy); run 20261209-191322-two-games-cargo-follow PASS with it.
    bool cargo_follow = true;
    // v1.5.3 (docs/coop-session.md "More than four pick-ups on the host's back"; the host): cargo_pick_newest=1 (default): his
    // census lists at most four picked-up pieces, the ones she was not told of yet first, then the newest, so her copy of every
    // piece he picks up is hidden. 0: the first four by slot, as before (a fifth pick-up left her copy on her ground).
    bool cargo_pick_newest = true;
    // The user's Local test report after v1.0.6 (docs/coop-session.md "Her copy follows his piece", "A piece with no copy of hers"; the
    // guest of a host_save=1 session with cargo_follow=1): cargo_spawn=1: a piece the host put down that has NO copy in her world
    // (carried in from his back or inventory and dropped, or her copy went: his pick-up revoked her grant) is made as a REAL piece
    // of that NameCode at his piece's place in her sandbox (the game's own CreateBaggage export 0x142CD1450 -> 0x142CD6B20,
    // byte-checked; inside ScopeMirroring), instead of a collision-off prop she cannot pick up. It follows like a copy from the
    // save: his pick-up deletes it (the game's DeleteBaggage), his next drop makes a new one, her pick-up makes it hers (the host's
    // table sees her copy picked up: his order cargo is granted, she carries it as the proxy; exactly one owner). Never the host's
    // world, never a save. The launcher writes none. 0: such a piece is a prop as before (every other step unchanged).
    // Default 1 since run 20261209-220552-two-games-cargo-spawn (PASS, story point 11: his morphine dropped from his back, made in
    // her world 0.000 m from his piece in ~260 ms, the game's own Carry on Back prompt on it, her pad Y pick-up twice, granted as the
    // proxy with his order's cargo slot; his pick-up revoked it / deleted her made copy; 3 asked, 3 made, 0 late; host saves
    // unchanged, 0 game-server writes); on the final build (default 1, a made copy deleted when the hand-over gives her his piece
    // as a proxy) 20261209-221243-two-games-cargo-spawn PASS and 20261209-221411-two-games-handover PASS (cargo_spawn=0 pinned there:
    // her request path for a prop).
    bool cargo_spawn = true;
    // GitHub issue #36 ("Host cant pick up guest dropped cargo"; docs/coop-session.md "Her drop, a real piece for the host"; a
    // host_save=1 session with world_cargo=1, set on both games): cargo_give=1: a piece the guest puts down (drops or throws) near
    // the host's Sam becomes a REAL piece in his world that he can pick up with the game's own pick-up, not a collision-off prop:
    // one of his pieces (her proxy of it, or her copy of it that followed his piece) is his own piece moved to her piece's place
    // (the game's baggage transform setter 0x142CB2E00, byte-checked); gear from her kit (dev give's allow list: a ladder, an
    // anchor) that names none of his pieces is made there (the game's CreateBaggage 0x142CD1450, byte-checked; inside
    // ScopeMirroring), once per piece of hers (round 12 review fixes: never for a piece naming one of his, never for her other
    // cargo, never twice; a link drop keeps the gives, her reload leaves a made piece in his world). Re-proven after the review
    // fixes: 20261211-215159-two-games-cargo-give. When he picks it up her
    // piece goes (BAG1 TAKE type 10: her game's DeleteBaggage; her proxy is left to the hand-over's revoke). She takes hers back
    // first: a made piece goes from his world, a moved one stays his. Order cargo with no piece of his named is never made (it
    // exists once). The game state his game later saves (a piece moved or made in his world) is accepted, as for her builds;
    // never a save of the mod's own. Only toward a guest that sends the GIVE hello (type 12; an older build never gets TAKE).
    // The launcher writes none. 0: her drops are props as before. Default 1: hidden run 20261211-200053-two-games-cargo-give
    // passed (her ladder made in his world and his morphine moved to her proxy's place; his pad pick-ups; her copies gone).
    bool cargo_give = true;
    // Round 50 (r14, Discord "Guest picking up Lost Cargo is not synced on world pickup"; docs/coop-session.md "Lost cargo";
    // both games, CAPS3 kCap3LostTake, BAG1 type 14 PICKED; 13 / 15 reserved): lost_take=1: her pick-up of a piece lying in both
    // worlds (lost cargo, a case, a material; not his order cargo by HIS piece's order key, not a body bag / bomb / living cargo;
    // r22: a key that is the package's own cargo id, bit 61, is his game's lost-package order and NOT order cargo: held like one
    // without a key, lostrules::OrderBlocksHold; docs/coop-session.md "A lost package beside his cargo menu (r22)")
    // holds the host's piece for her: his game finds it at the place she took hers (even outside his census: a scan of his whole
    // baggage array), hides it (visibility only: it stays in his world and in his save, exactly once), leaves it out of his census
    // and refuses his own pick-up of it (his detour on the baggage can-move check 0x142CD2390, mule_theft's checked site: the game
    // asks it every frame while he is near the piece, so no pick-up prompt goes through); her drop moves his piece there and shows
    // it (then #36's moved piece: his pick-up of it deletes hers); a link drop or her world loaded again shows it where it lay;
    // his world loaded again forgets it. Nothing is deleted. 0: her pick-up stays in her sandbox (his piece lies there,
    // pickable). The launcher writes none.
    // Default 1: the user decided (2026-12-14, "Turn it on"); r14 runs 20261213-221453 / 20261214-005242-two-games-lost-take
    // set lost_take=1 in the scenario. r15 (B1) proves the default with the launcher's Local test files and no ini lines:
    // 20261214-115201-two-games-lost-take PASS (far and near holds, the drop move and his TAKE, the can-move refusal; her epoch
    // raised without a reload: the hold kept; her real reload: his piece shown again and picked up by him; 5 more holds open at
    // once, ToxicGas case 18 among them, kept while she walked 250 m away) and 20261214-115631-two-games-cargo-follow PASS (her
    // pick-up of a MaterialSmall, case 9, held for her; her drop moves his piece). r15 also: only story cargo is refused (the case
    // fix), her CARRY (BAG1 type 17, CAPS3 kCap3CargoCarry) decides each hold, a change of her world epoch or serial re-checks the
    // holds on her next CARRY instead of releasing them. Her sandbox delivery of a held copy deletes his held piece (B3,
    // delivery_lost=2). Known gaps: his game still draws the held piece's
    // floating "Lost Cargo" label, and her copy gains an order key in her sandbox at the pick-up (her game's dynamic lost-cargo
    // order). It widens the user's cargo model ("only ORDER cargo is host-owned") to every world piece (docs/open-work.md "Lost cargo").
    bool lost_take = true;
    // r16 (B1, the Discord report "Fragile's screen sometimes goes black, she gets teleported back behind Sam ... the lost cargo
    // on her back disappears"; docs/coop-session.md "Lost cargo: her pick-up holds his piece"; the guest only; no wire change, no
    // CAPS bit): cargo_hold_keep=1: after ANY load of the host's save in her game (a story follow, his reload or Retry, her Retry,
    // the Game Over redirect, a rejoin), the pieces the host held for her (lost_take) are taken back onto her Sam. The black
    // screen is her story-follow load; the load replaces her world, and before this her held copy was left out of her pack on
    // purpose (so the load never gave her a second copy), so it was gone from her back and the host showed his piece again
    // where it lay (km behind). Now her new world's copy of the SAME piece (the twin from his save: the same lost-cargo id
    // +0x18, else the same NameCode lying within 1.5 m of where she picked hers up) is re-taken with the game's own
    // AddBaggageToPlayerByGameActorId (dev_cargo's byte-checked pick-up export, any distance) and its condition (contents,
    // coating, amount) written back; with no twin, a fresh copy is given (CreateAndAddBaggageToPlayer) and a twin that could not
    // be taken is hidden and refused. Her CARRY waits for the restore (at most 45 s), so the host's hold (kept hidden, his
    // pick-up refused, until her first CARRY after the load) follows the new slot: nothing is shown in his world. A piece she
    // dropped or delivered before the load (her DROP / GONE sent) is never restored; a piece that could not be restored goes
    // back where she found it (the host shows his piece again there) with one native line. 0: as v1.0.11 (her held cargo goes
    // back where she found it at every load). The launcher writes none.
    // Default 1 since run 20261217-105734-two-games-lost-take PASS (the launcher's Local test files, no ini lines; E: her Retry,
    // the twin re-taken by its lost-cargo id; E3: a story follow with six held, 5 re-taken at 63-79 m and 1 given; the host kept
    // every hold), docs/hidden-testing.md "r16". The r16 review fixes (a 'released' named by the host's sid, the keep only for a
    // host whose CAPS3 say kCap3CargoCarry, late takes / gives watched 60 s past the cap, the scan's useful candidates only, a
    // refused twin tied to its cargo id, no baggage call during her cutscene) on the final build: run
    // 20261217-143835-two-games-lost-take PASS (E: 1 of 1 re-taken; E3: 6 of 6 re-taken in 8.7 s, the host kept all 6).
    bool cargo_hold_keep = true;
    // r16 (B1, the same report's "teleported back behind Sam"; the guest only): follow_tp_beside=1: the teleport to the host
    // after a story follow's load, a Game Over, his Retry, New Game together or a late join goes to the host's NEWEST pose (his
    // newest received pose, under 1 s old) at his side (scenerules::SideOfHost: 1.5 m to his right on foot, 3 m beside his
    // vehicle), not to his partner body, which is drawn interp_delay_ms late (behind him while he walks). A refused place (a
    // wall, water) falls back to the partner body once. 0: the partner body as before. The launcher writes none.
    // r16 fixer (the review: the area follow and the arrival snap still landed her 1 m behind him): with 1 the section / area
    // follow's on-foot landing at his pose or his last position (scenerules::FollowSideTransform) and the arrival snap after a
    // far landing (ArrivalPlace) also go to his side.
    // Default 1 since run 20261217-105734-two-games-lost-take PASS (Game Over teleport 1.5 m / 90 degrees, story follow 1.4 m /
    // 93 degrees from his facing), docs/hidden-testing.md "r16"; final build: 20261217-143835-two-games-lost-take PASS (1.5 m /
    // 90 degrees, 1.4 m / 92 degrees) and 20261217-144557-two-games-region-follow PASS (both area follows landed 1.5 m to his right).
    bool follow_tp_beside = true;
    // r16 (B2, the user's report "if the guest drops cargo from the menu it doesnt let the host pick it up ... if it does fix it
    // both!"; docs/coop-session.md "Cargo she drops, picks up or loses"; both games; no wire change, no CAPS bit;
    // cargorules::MenuGround): cargo_menu_ground=1: a piece in the cargo menu's GROUND carrier counts as lying on the ground in
    // every world_cargo read. The menu's put-down (a single drop, drop all, from a case or an equipment slot) attaches the piece
    // to the menu carrier set's ground carrier ([[0x147BF5148] +0x90]: +0x80 0xC, +0x90 its Default slot, +0x21 2) while the
    // menu is open, and opening the menu adopts every loose piece near Sam into it; closing it releases them where they lie.
    // Every "on the ground" read wanted no holder, so her menu drop was "left her holders without a drop: GONE unknown" (v1.0.11:
    // the host drew a prop he could not pick up, and a held lost piece was shown again where it first lay), and an open menu in
    // either game unmade her copies, sent a TAKE that deleted her dropped piece, answered her PICK his_first or ended a hold
    // while she still carried the piece (two pieces). Now her menu drop is a DROP like a hand drop (the host makes or moves a
    // real piece), and opening a menu changes nothing. The mod's MOVES of such a piece (the baggage setter) wait until the game
    // releases it; r16 fixer: never moved while still in the carrier (the open menu's close releases it; with the menu closed
    // 60 s the mod calls the game's own release 0x142C4FFE0, at most 3 times); the game's own deletes and pick-ups by id take a
    // piece out of that carrier cleanly (static check, docs/world-sync.md) and do not wait. Her DROP for a piece of his still in
    // his menu's column waits unanswered with the hold pinned; r16 fixer: his game keeps it and runs it again every second
    // (her outbox gives up after 180 s). A piece is in the column only when its holder slot's carrier (+0x28) is the menu's
    // ground carrier itself (cargorules::MenuGroundCarrier). 0: as v1.0.11 (every read wants no holder). Both players need the
    // new version for her menu drops. The launcher writes none.
    // Default 1 since run 20261217-120004-two-games-cargo-menudrop PASS (the launcher's Local test files, no ini lines; 197 steps:
    // her menu drops of metals / a ladder / two ladders sent as DROPs and made in his world, his pad pick-up's TAKE deleting her
    // ladder while it was still in her menu's column, her held lost NormalSmall put down through her menu moving his held piece
    // there (his piece's order key 0x200000000098EDAC after his pick-up: his own lost-cargo order), his menu drop copied for her,
    // his open menu adopting the piece made for her drop (no TAKE) and his held piece (the hold kept, the menu's take refused:
    // reason 3), the game's own close path releasing them), docs/hidden-testing.md "r16". Run 20261217-115250 found the
    // release's moment with no entity (now MenuLyingAt). Final build (the r16 review fixes): run
    // 20261217-143218-two-games-cargo-menudrop PASS (every leg again, the slot's carrier the menu's ground carrier; new H6: her
    // DROP while his held piece sat in his closed menu's column waited, the mod's release after 61 s, his piece moved there).
    bool cargo_menu_ground = true;
    // r20 (B1, a tester's host log; docs/coop-session.md "Cargo menus and held pieces (r20)"; both games; no wire change;
    // cargorules "r20 (B1"): "the game is now crashing when I'm trying to grab story cargo in mule's postbox (I'm hosting)": two
    // crashes at ds.exe+0x3124365. A piece of his held (hidden) for her within 4 m of him went into his cargo menu's ground
    // column; the menu's own snapshot restore re-adds its pieces one by one through the can-move check, the mod refused the held
    // one, and it and every piece after it kept a menu row with no slot, which the panel reads through a null pointer.
    // cargo_hold_menu=1: (A) the mod's refusals step aside under the game's own force flag and for a piece an open cargo menu
    // took out of its slot; (B) held pieces are kept out of the menu's ground column; (C) "a cargo menu is up" is +0x11B8 bit
    // 0x80 or a cargo game state (bit 0x02, used until now, is set only as the menu ends); (D) a loose piece with no entity (an
    // open menu takes them all) is `away`: never "he has it"; (E) while his menu is up no held piece is shown or moved: her DROP
    // and GONE wait (only his game's own delivery of it, delivery_lost=3, can end a hold then); (F) a menu row whose piece has no
    // slot is hidden from the two panel functions that would crash on it. 0: as v1.0.15.
    // Default 1 since run 20261221-210404-two-games-hold-menu PASS (the launcher's Local test files, no ini lines; his real
    // cargo menu driven by the pad). The same steps with 0: run 20261221-201743-two-games-hold-menu-before crashed at
    // ds.exe+0x3124365 at the first press of A. Also passed: 20261221-211400-two-games-cargo-menudrop,
    // 20261221-211920-two-games-lost-take, 20261221-213150-two-games-cargo-story-lock. docs/hidden-testing.md "r20".
    bool cargo_hold_menu = true;
    // r15 (B2, the tester's report "player 2 drops things but player one cant pick it up"; docs/coop-session.md "Cargo she drops,
    // picks up or loses"; a host_save=1 session with world_cargo=1, set on both games; CAPS3 kCap3CargoDrop; cargo_drop_rules.hpp):
    // cargo_drop=1: her game says each pick-up of a ground piece (PICK, BAG1 13), each put-down / landed throw / unload (DROP, 18:
    // the place, rotation, case, contents, condition, material amount, order key) and each carried piece that left her holders
    // otherwise (GONE, 20), from her 4 Hz read of her holders and of the ground pieces near her Sam (frozen while her world is not
    // steady), kept in an outbox until answered. The host's game decides: her PICK holds his piece (PICKED held), or answers
    // his_first (verdict 5: his piece was on his Sam / held already, or his 192-entry ledger is full: her game deletes her copy
    // and posts "<host> picked that up first" / "<host>'s world is tracking too many shared pieces"), or deletes her own made
    // piece he never touched; her DROP of EVERY non-story piece, at any distance, moves his held piece there (the amount only
    // lowered, the condition copied), moves the piece her proxy / copy names, or MAKES one there (CreateBaggage 0x142CD1450, then
    // condition and the material amount: the f32 at +0x100 written with WriteProcessMemory, guarded by res_ledger's read-site
    // check 0x142D10D74 "C5 FA 58 86 00 01 00 00": no game setter of the amount was found, it is ordinary game state his game
    // saves). Her own order's cargo (a small order id, not bound to his piece) stays a prop, story cargo too. While her CAPS3 say
    // kCap3CargoDrop the census-inferred paths step aside (her_copy_taken, cargo_give's census make, the hold's census drop).
    // Neither save is written by the mod; a piece made or moved in his world is game state his game later saves (as for her
    // builds). RE (step 0, docs/world-sync.md "Cargo she drops (r15 B2)"): a made piece lying, moved, picked
    // up, saved or quit never reaches otgc_put_wasted_baggages (only the game's destroy handler 0x142C692C0 appends, and only for
    // a piece with +0x204 0x100 / 0x200 or +0x20C 0x4000); DeleteBaggage never sends otgc_delete_wasted_baggages.
    // The launcher writes none. Default 1: run 20261214-142835-two-games-cargo-drop PASS (far drop made and taken, a material's
    // amount, thrown, her pick-up held and dropped elsewhere, his_first, GONE destroyed), reruns cargo-give / handover / guest-kit
    // / lost-take PASS (docs/hidden-testing.md "r15: cargo ledger").
    bool cargo_drop = true;
    // r15 (B2, guest; cargo_drop_rules.hpp StoryLockRefuses): cargo_story_lock=1: her pick-up of story cargo (a body bag, a bomb,
    // living cargo) lying in her sandbox is refused by her can-move check 0x142CD2390 (mule_theft's detour there;
    // since r21 it serves the story lock only, the MULE guard has its own site), with one native line "Only <host> can carry
    // this cargo" (one line per piece, again only after 120 s: the game asks the check every frame its prompt could show). Only a
    // piece lying within 8 m of her Sam with an entity counts (a fresh piece the game adds to her Sam has none: run
    // 20261214-143147 refused a dev give before that check). Story cargo stays the host's: one piece without touching story
    // beats. Default 1: run 20261214-143346-two-games-cargo-story-lock PASS (her DROP refused, her pad pick-up refused).
    bool cargo_story_lock = true;
    // r15 (B2, guest; cargo_drop_rules.hpp PackChoice / PackGateOf): guest_pack_clean=1: at her first in-world load of the session
    // with no stored pack (guest_state), and only after the host's CAPS3 say kCap3CargoDrop (never on a second guest), the pieces
    // on her Sam that are not her kit (give_rules' list), not order / story cargo and not held / proxied for her are deleted
    // with the game's DeleteBaggage (her copy of HIS pack: the #37 duplicate source); a stored pack is restored instead.
    // Default 1: run 20261214-142835-two-games-cargo-drop leg G (4 materials deleted, 18 kit pieces kept), guest-kit rerun PASS.
    bool guest_pack_clean = true;
    // r15 (B2, host; cargo_drop_rules.hpp GoneDecide): cargo_gone_delete=1: her GONE of a piece he holds for her deletes his held
    // piece (DeleteBaggage, the host pays) when she used it up (1) or it was destroyed (2), unless it was made from server data
    // (+0x204 bit 0x800000: shown again instead). Every other reason shows his piece again where it lay (no silent loss).
    // 'destroyed' needs the slot gone too (a worn piece she stored in her sandbox is not destroyed). Default 0 (r15 review: it
    // deletes real pieces from the host's world and only a dev stand-in proved it: run 20261214-142835-two-games-cargo-drop leg F,
    // dev wear to 1 % and a dev delete; no run with a real use-up or destruction). 0: his piece is shown again where it lay.
    bool cargo_gone_delete = false;
    // Round 43 (M9 G69, docs/coop-session.md "Hand-over"; a host or guest with host_save=1 and world_cargo=1, set on both games):
    // handover=1 (default): a piece of the host's order cargo lying on the ground can be granted to the guest (her pick-up request,
    // world_cargo's table): his piece stays where it lies in his world (never deleted, moved or made by the mod), her sandbox gets a
    // proxy of it on her Sam (the game's own CreateAndAddBaggageToPlayer, the same NameCode and condition), and the grant ends on
    // a link loss, her world loaded again, his pick-up or the session's end (her proxy deleted, the piece his again, exactly once).
    // Only to a partner whose scene CAPS says kCap2Handover. No icon or banner: one line in each game's own info log. The launcher
    // writes none. 0: every grant refused as before.
    bool handover = true;
    // Round 43 (M9 G67 + G74, docs/coop-session.md "Deliveries"; a host or guest with host_save=1 and the hand-over on, set on both
    // games): delivery=1 (default): her terminal never consumes a proxy of the host's piece (the guest's detour on the game's
    // delivery evaluation takes it out of her delivery: her sandbox completes nothing of his); her game asks the host's, which
    // delivers HIS piece through the game's own terminal path in his world (exactly once per delivery id; his order completes there,
    // his next save and her next follow load carry it), then one line in each game's own info log ("<guest> delivered the cargo
    // for <host>'s order"). Only with a partner whose scene CAPS says kCap2Delivery. No banner. The launcher writes none. 0: her
    // proxy is delivered in her sandbox as before (gone from her: the piece is the host's again, his order unchanged).
    bool delivery = true;
    // Round 50 (r14, Discord "Host does not appear to get receipt for Likes received from a Guest delivery submission";
    // docs/coop-session.md "Deliveries", the Likes; both games): delivery_likes_show=1: after his game completes her relayed
    // delivery, the host sees the Likes his game counted (the completion adds them silently: no result screen opens) with the
    // game's own like-counter pop and the count in the G74 info-log line ("...'s order: N Likes"); the guest, whose CAPS3 then say
    // kCap3DeliveryLikes, gets the count as her receipt (the like-counter pop and one info-log line). Presentation only: nothing
    // is added. 0: the G74 line alone (the count is still logged). The launcher writes none.
    // Default 1 since run 20261213-214513-two-games-delivery-likes PASS (both games on the launcher's Local test ini): his game's
    // completion of Order 5 counted 592 Likes (the result record 528 + bonus 64, the counter 1087 -> 1679 agreeing), the pop
    // queued, the G74 line "...'s order: 592 Likes", her receipt of 592 shown with her pop and line; saves unchanged, 0 writes.
    // (The probe before it, run 20261213-213528-two-games-delivery, logged the same 592 with the key at 0.)
    bool delivery_likes_show = true;
    // Round 50 (r14, the same report, case B; both games; the host's CAPS3 say kCap3DeliveryLikes): delivery_likes_credit=1: a
    // standard order the guest accepted and completed in her own sandbox (the user's decision 2: her deliveries complete the host's
    // orders) credits the host: her game reports the Likes it awarded (CRD1, BAG1 type 16, exactly once per credit id and once per
    // order a session) and his game adds them to the same client through its own like add (0x142E131E0, with the game's own
    // info-log line and pop), in memory like any delivery. Never an order the relay (DLV1) touched, never a main or sub order.
    // 0: her sandbox keeps them (the host gets nothing). The launcher writes none.
    // NOT BUILT in round 50 (time-boxed): the key is parsed and logged, the code behind it is a stub (delivery.cpp CreditTakes()
    // returns false, so neither game says kCap3DeliveryLikes for it); no hidden run (docs/open-work.md "Likes for her own orders").
    bool delivery_likes_credit = false;
    // r15 B3 (the tester's "player 2 cant deliver the cargo"; docs/coop-session.md "Deliveries (r15 B3)"; both games; CAPS3
    // kCap3DeliveryGroup; delivery_rules.hpp DecideEntry / DecideJoin): delivery_group=1: her terminal's selected entry that
    // holds any proxy of his order is taken out WHOLE (her proxies and her own kept copies of that order's cargo, F10) and asked
    // of his game as ONE request (DLV2, BAG1 21); his game runs ONE terminal request with every piece of that order he holds for
    // her, joined by the order's pieces on his Sam when his Sam is within 30 m of its delivery point (both players at the
    // terminal), and refuses only when a piece of the order is elsewhere in his world (on his ground and not hers, in a vehicle
    // or storage) or on his Sam away from the point. Her refusals say why in one native line ("<host> carries the rest of this
    // order: deliver it together at the terminal", "<host>'s order needs all its cargo delivered together", "This order is
    // delivered in a story scene: <host> delivers it", "Deliver this at the order's destination", "<host> isn't in the world
    // right now"); her first proxy of an order says "<host>'s order: deliver it at <destination>"; an entry of hers the guest
    // lock would refuse after consuming its cargo is taken out ("<host> leads the story: <host> delivers this order"). The
    // hand-over carries up to 32 pieces (was 4), 8 deliveries wait at once (was 4). 0: one DLV1 per proxy as before (a
    // multi-piece order is refused "wants more"). The launcher writes none.
    // Default 1: runs listed in docs/hidden-testing.md "r15: guest delivery" (two-games-delivery-group).
    bool delivery_group = true;
    // r15 B3 (critique 22; both games; delivery_rules.hpp DecideEntry, cargo_drop_rules.hpp GoneDecide): delivery_lost=2: lost
    // cargo she carries that the host holds for her (lost_take: her copy has her game's dynamic lost-cargo order) is delivered
    // in her sandbox as her game does (her terminal), and his held piece is DELETED from his world (her GONE "delivered in her
    // sandbox", the evaluation detour marks each piece her terminal took, so the reason is never lost to the post's delete):
    // exactly one delivery, no duplicate. A piece made from server data (+0x204 0x800000: another player's online lost cargo)
    // is never delivered in her sandbox: her terminal's entry is taken out with "<host> delivers this lost cargo" (his piece
    // shows again when she drops it). Not built: mode 1 (his game delivering his held piece through his own dynamic lost-cargo
    // order: the order is made by his own pick-up, not reached safely from outside) and the Likes credit (CRD1: a lost-cargo
    // completion credits the order's client through 0x142E12C80, or an online player's account through 0x142E12DE0; a host-side
    // add has no client and the like counter's add 0x142E07580 also writes the likes stat 0x1A): the Likes stay in her sandbox.
    // 0: as before (her sandbox delivers, his held piece is shown again: a duplicate). The launcher writes none.
    // Default 2: runs listed in docs/hidden-testing.md "r15: guest delivery" (two-games-delivery-lost).
    // r16 (B3, the Discord report "Fragile can deliver the lost cargo herself, Sam doesn't receive the delivery notification or
    // any likes"; docs/coop-session.md "Deliveries (r16 B3)"; delivery_rules.hpp "delivery_lost=3"; no wire change, no CAPS bit):
    // delivery_lost=3: her side as 2 (her sandbox delivers her held copy; online lost cargo is refused at her terminal), but on
    // her GONE "delivered in her sandbox" his game DELIVERS his held piece instead of deleting it: his own dynamic lost-cargo
    // order is made by the game's own piece-taken handler 0x1433AF510 (MS, piece, counted 0; byte-checked; it makes the order
    // only when +0xB0 is 0, so a second call never makes a second one: static read, C17), then the terminal path at that
    // order's point (the builder in mode 1, the evaluation, the post, Settle, the leave), with the hold's can-move refusal lifted
    // for that piece around it. He gets the Likes his game's completion counts (the pop with delivery_likes_show), one native
    // line "<guest> delivered lost cargo for <host>: N Likes", and she gets the receipt. One job at a time (8 wait, once per
    // GONE, 120 s each, the job slot shared with DLV1 / DLV2); the hold is pinned (hidden, his pick-up refused) while its job
    // waits. A refusal or failure before his game took the piece shows it again where it lay (never deleted; one native line);
    // a taken piece is never shown. Mode 2 deleted his piece: nothing completed in his world. The launcher writes none.
    // Default 3 since run 20261217-135619-two-games-delivery-lost (the launcher's Local test files, no ini lines), docs/hidden-testing.md "r16";
    // final build (the r16 review fixes): 20261217-144314-two-games-delivery-lost PASS (60 Likes, her receipt).
    int delivery_lost = 3;
    // Round 43 (M9 G70 + G72 phase 1, docs/coop-session.md "Lockers, posts and recycling"; the guest of a host_save=1 session):
    // store_guard=1 (default): her private locker, the shared locker, a postbox, a MULE post (camp loot) and the terminal's
    // recycling are refused in her sandbox (a detour on the cargo menu's move: nothing moves; one line in her game's own info log)
    // - they belong to the host's world (a take would duplicate his stored cargo, a store is lost at her reload, a recycle adds
    // materials to her terminal only). The host is never touched. No banner. The launcher writes none. 0: as before.
    bool store_guard = true;
    // Round 43 (M9 G71, docs/coop-session.md "Vehicle cargo"; a host or guest with host_save=1 and the world cargo on, set on both
    // games): vehicle_cargo=1 (default): the host's census of his shared vehicles' carriers is the truth: his pieces there get
    // session ids and go to the guest as VCAR (only to a partner whose scene CAPS says kCap2VehicleCargo); her sandbox copy of
    // each such carrier is cleared of his pieces (the game's DeleteBaggage) and she sees them as collision-off props; her unload is
    // a request through the hand-over (a grant gives her a proxy, G69); her load of a proxy into his vehicle is refused with one line
    // in her game's own info log. No banner. The launcher writes none. 0: none (her copy keeps his pieces as before).
    bool vehicle_cargo = true;
    // Round 50 (r14, Discord "the passenger backpack still shows cargo"; docs/coop-session.md "Vehicle cargo", the seat):
    // vehicle_cargo_seat=1: a piece in a vehicle carrier's slot type 69 (PassengerSeat) is the DRIVER's own backpack (the game
    // moves Sam's pack there while he drives a truck or a roadster), not vehicle cargo: the host's census leaves it out (no session
    // id, no VCAR entry, world_cargo's live read counts it as on his Sam: no hand-over grant from it), and the guest never takes her
    // own pack for his on her first sight of a shared vehicle she drives. 0: as before (slot 69 listed as vehicle cargo).
    // Default 1 since run 20261213-191549-two-games-ride-truck-pack PASS (the host census left 5 seat pieces out; her pack kept).
    bool vehicle_cargo_seat = true;
    // Round 43 (M9 G73, docs/coop-session.md "MULE cargo theft"; a host or guest with host_save=1, set on BOTH games):
    // mule_theft=1 (OPT-IN; review fix round 43: default 0, it changes the host's real save outside the sanctioned G67 / G69 /
    // G63 effects and needs the user's confirmation): a host MULE's grab at the guest's partner body (or the dev op) steals one
    // of her hand-over proxies: his piece is moved into his nearest MULE post (the game's own baggage move, checked) and her proxy
    // is deleted (only to a guest whose scene CAPS says kCap2MuleTheft, which she says only with mule_theft=1); her own pack is
    // never stolen into his world (log only). One line in each game's own info log. No banner. The launcher writes none.
    // 0 (default): no grab detour for it on the host; a grab is logged only and his world is never changed by it.
    bool mule_theft = false;
    // Round 43 (M9 G73 review fix; the guest of a host_save=1 session): mule_guard=1 (default): a MULE of hers that is a
    // host-owned mirror is told no when it asks whether it may take a piece (r21: a detour on the MULE's own question 0x142AA48E0,
    // byte-checked, fail-safe; off by a hook-order bug from v1.0.11 to v1.0.16). Her own MULEs, spawns, posts and menus are left to
    // the game. Independent of mule_theft; never touches the host's world. The launcher writes none. 0: none.
    bool mule_guard = true;
    // Round 44 (M10 G75, docs/coop-session.md "Bots"; host_save=1 sessions): bot_sync=1 (default): the guest holds her sandbox's
    // copies of the host's bots (out of their hangars: hidden and asleep, so none follows her Sam or runs a route) while linked,
    // refuses her own bot dispatch (held, one line in her game's own info log), and mirrors the host's bots that are out (BOT1 from
    // him, 5 a second: her matching copy shown, asleep, posed at his place). 0: each world runs its own bots (as before round 44).
    bool bot_sync = true;
    // Round 44 (M10 G76, docs/coop-session.md "Floating carriers"; host_save=1 sessions, both games): carrier_sync=1 (default): the
    // floating carriers are shared like the vehicles: the world whose Sam pulls / rides one (or whose vehicle tows it) owns it (the
    // guest's CLAIM, the host's GRANT), the owner's CAR1 frames pose the other world's copy (actor id + home within 2 m), held
    // asleep. 0: each world's carriers are its own (as before round 44). The launcher writes none.
    bool carrier_sync = true;
    // Carrier ride (docs/coop-session.md "Floating carriers": one rides while the other pulls; only with carrier_sync=1 and
    // host_save=1, both games; CAPS3 kCap3CarrierRide): carrier_ride=1: the holds rank tow > pull > ride (the puller owns; the host
    // takes back a carrier she only rides when his Sam pulls it, and one he rides when she lets go); the rider's game sends SEAT (her
    // Sam in the carrier's frame) and the puller's game places the partner body on its own carrier times that seat; after getting
    // off, the rider's game calls the game's own detach when her Sam is still the copy's puller; the guest draws a carrier the host
    // deployed this session with a spare carrier of her sandbox world. 0: round 44's carriers (the host wins every tie, no seat).
    // Default 0: neither ride direction has passed a hidden run. Run 20261209-104802-two-games-carrier-ride passed the parts dev ops
    // drive (the ranks, the claim after his let-go, no same-rank take-over, the spare drawing his fresh carrier), but the game's own
    // ride prompt never targets a dev-placed carrier (carrier-ride-probe, runs 20261209-101215 .. 103339) and the 100% save's
    // carriers are all stored, so no run has had Sam ride: SEAT, the partner body on the seat and the detach are untested in game.
    // Round 50 (r14): still 0. The game's own ride now runs in hidden runs (the realize, carriers 11, puts a stored carrier into the
    // world; the prompt while Sam pulls is pad A "Ride Carrier"): run 20261213-174731 had the host sled 40 m down the slope with his
    // body seated on the guest's copy. But the guest's sled after the host's body was seated on her copy never moves (runs
    // 20261213-175456 .. 181534), while it slides without that seat (runs 20261213-180759, -182000 no seat, -182258 mirror only):
    // carrier ride's seat breaks the sledding of the world it is placed in. Flip it only after a fix and a passing
    // two-games-carrier-sled. The launcher writes none.
    bool carrier_ride = false;
    // Round 50 (r14, docs/coop-session.md "Floating carriers", the guard; both games, CAPS3 kCap3CarrierGuard): carrier_guard=1: using
    // the partner's carrier never moves the owner's carrier into storage or leaves it owned by a partner who put hers away. The owner
    // sends CAR1 frames only while its copy is realized and deployed (the cart actor's place mode +0x108 is 1; 2 = stored as cargo:
    // on a back, in a garage or a vehicle, RE'd this round from the mode setter 0x14265A0B0); its copy leaving the world (stored, gone
    // from the registry for 1 s, not realized, or a jump) sends GONE (kind 8) and the guest releases at once; the receiver refuses a
    // frame that jumps (over 20 m and 60 m/s) and ends the mirror at the last good place, awake; a copy stored here is never posed
    // nor put to sleep; the host denies her claim of a carrier stored on his side; the host takes his carrier back when her frames
    // say nobody holds it, it rests, for 2 s (or her frames stopped), even with carrier_ride=0. 0: round 44/45's behaviour.
    // The partner body is also never seated on a copy stored or not realized here (carrier_ride's SEAT). Default 1 since run
    // 20261213-182720-two-games-carrier-guard (both games on the launcher's Local test ini): her copy stays stored, her claim of a
    // carrier stored on his side DENIED, his put-away and his 900 m jump GONE (her mirror ends at his last good place), a forged
    // 900 m frame refused, her put-away of a carrier she owned gives it back at once (BACK) and his own pull of it works afterwards.
    // The take-back after her frames stop and the apart deny are unit-tested only. The launcher writes none. r14 fixer: the apart
    // drop only for a frame that would start a mirror (her frames resuming an ownership she holds are posed again after a stall;
    // unit-tested only); regression 20261214-005042-two-games-carrier-guard PASS.
    bool carrier_guard = true;
    // Round 50 (r14): carrier_copy=1 (the host's game): a carrier the guest deploys that his world has no deployed copy of is drawn on
    // his screen as a collision-off display copy posed by her CAR1 frames. Default 0: not built (see docs/open-work.md).
    bool carrier_copy = false;
    // Round 50 (r14): carrier_spares=1 (the guest's game): the host's carriers new this session are drawn with a spare carrier of her
    // sandbox even with carrier_ride=0 (the spare adoption of carrier ride, un-gated). Default 0 until a run passes with it alone.
    bool carrier_spares = false;
    // Round 44 (M10 G83, docs/coop-session.md "Vehicle battery"; host_save=1 sessions, both games): vehicle_battery_sync=1 (default):
    // a shared vehicle's battery follows its VOWN owner (VBT1 once a second and at each handoff; the game's battery notify). 0: each
    // world keeps its own battery. The launcher writes none.
    bool vehicle_battery_sync = true;
    // Round 44 (M10 G83; the host): vehicle_battery_guest_charge=1 (default since round 45, the user's decision 2026-12-05: the
    // battery belongs to the vehicle and charging is free, so it is not a HOST PAYS item): a rise of a vehicle's battery in the
    // guest's world while she owns it (VOWN) is applied in his world too, once per change, never above his maximum. 0 (opt-out):
    // her rise is log only in his world; her drain is applied. The launcher writes none.
    bool vehicle_battery_guest_charge = true;
    // Round 44 (M10 G82, docs/coop-session.md "Garages and online vehicles"; host_save=1 sessions, both games): garage_sync=1
    // (default): the host sends his parking census (PARK: the parking manager's facility and nine slots, the live vehicles per kind
    // and those in a garage) and the guest compares it with hers (log only). garage_guard=1 (default; the guest): a shared vehicle
    // on her garage lift is not stored in her sandbox (the game's StoreVehicleToParking, refused with one line in her game's own info
    // log): the host has no game path to store it into a garage he is not at. 0: her store runs (her garage and his world then
    // differ until the next follow). The launcher writes neither.
    bool garage_sync = true;
    bool garage_guard = true;
    // Round 44 (M10 G85; the shared vehicles on): vehicle_online_share=1 (default): the host admits other players' online vehicles
    // (request flag 0x800) as his game does without the mod and announces them (ADD); the guest mirrors them by id and keeps
    // dropping her own. The host admits them only while no partner is known yet or the partner says it mirrors them
    // (kCap2OnlineVehicles). 0: dropped on both games (as before round 44). The launcher writes none.
    bool vehicle_online_share = true;
    // Round 41 (M7 G61, docs/coop-session.md "Far apart"; the guest of a host_save=1 session): far_notice=1 (default): one line in
    // her game's own info log when the host is far (beyond enemy_mirror_radius + 100 m for 5 s: his enemies and vehicles are not
    // shared) or in another open region (20 s), one when he is back within enemy_mirror_radius (then the shared vehicles ask for
    // his table at once); the same line not again within 2 min. No banner. The launcher writes none. 0: none (log only).
    bool far_notice = true;
    // Round 39 (G40, docs/coop-session.md "The host's orders relayed to the guest"; a host or guest with cutscene_sync=1, set on
    // both games): order_relay=1 (default): the host sends his orders in progress (as 'story 0' reads them) and the NameCodes of
    // the order pieces his Sam carries (ORD1, 1 Hz and on a change); the guest logs them, and his follow-wait flag, world
    // progress and order list feed her story follow and holds. Nothing is drawn (the "Host's orders" panel was removed at the
    // user's request: native UI only). Read only: nothing in either game changes. 0: none.
    bool order_relay = true;
    // Round 50 (r14, Discord "Entering a Prepper's region should highlight available deliverables on both players";
    // docs/coop-session.md "Deliverable notices"; both games): deliverable_notice=1: when this player's Sam is near the delivery
    // point of an order the OTHER player carries cargo for, one native info-log line names it ("<partner> carries cargo for this
    // facility: <order>"; the shared native_ui rate limit; once per arrival and order). The game's own highlight stays the
    // carrier's (the cargo exists once). 0: none. The launcher writes none, so the default is what real play gets.
    // Default 1: hidden run 20261213-223857-two-games-deliverable passed (her line at his order's facility, his line for her proxy).
    bool deliverable_notice = true;
    // Round 40 (native UI, docs/coop-session.md "The host's orders in her native order list"; the guest, with order_relay=1):
    // order_track_mirror=1 (default): her copy of each order the host relays that is in progress in her game follows his show /
    // hide (the cuff order list's bit, DSMissionInfo +0x30 bit 19) through the game's own setter 0x143344CE0, so her map,
    // compass and order HUD show the orders his do. 0: her bits are left alone (his are still logged). Only on a host_save=1
    // guest (orderrules::MirrorGate): with host_save=0 she plays her own real save, so neither the mirror nor his order lines
    // in her info log ('Order undertaken / completed', orderrules::NoticeGate) act, whatever this key says (logged once).
    bool order_track_mirror = true;
    // Round 40 (M6 G50, docs/coop-session.md "Order cargo is the host's"; a host_save=1 guest only, written by the launcher):
    // strip_order_cargo=1 (default): after every load of the host's save (story follow, late join, rejoin, repatriation) her
    // game's copy of the order cargo her Sam carries (a list item of attribute 0 with an order link, not equipment) is deleted
    // through the game's own DeleteBaggage (cargo_strip.cpp): the host carries the order cargo; her equipment, materials and
    // non-order cargo stay. A strip that takes her copy of the order out of progress turns that order to 2 for the session.
    // 2: lock: her copy stays on her Sam (the guest lock refuses its delivery), logged. 0: nothing changes (the duplicate is
    // only logged: the control run). The host and a host_save=0 guest never strip (logged once).
    int strip_order_cargo = 1;
    // Round 19 (B1, docs/coop-session.md "The baggage-edit gate (r19)"; both roles): bag_edit_gate=1: no mod DeleteBaggage
    // while a screen that lists cargo slots is up in this game (DSGameState TerminalOperation 0/1, PauseMenu 2, BaggageSelect 4,
    // HandcuffDevice 5, RelocateBaggage 21) nor for 1.5 s after it closed. Why: the tester's guest crashed at ds.exe+0x319A0C0
    // (v1.0.14, read 0x3E on the game thread): a story-follow load of the host's terminal-entry autosave put her back inside his
    // terminal with her copy of his Order 4 cargo on her Sam, the delivery / hand-over screen opened, and the after-load strip
    // deleted that piece 0.9 s later; the hand-over menu (DeviceHandOverMenu, row binder 0x1431B7B00) keeps raw slot pointers and
    // read the cleared slot's list item (0) +0x3E. Now the after-load pass, its retry, order_cargo_once and the kit pass wait
    // while such a screen (or a cutscene, a load, Game Over) is up and run once it closed; ProxyDelete / KitDelete /
    // CarrierDelete (deliveries, hand-over ends, world cargo, vehicle cargo, the host's spends) check the piece, queue it and
    // delete it once the screen closed and no load / area change / Game Over is up (dropped only on a new world: review fix, never
    // aged out while the screen stays up; an unreadable game state refuses instead of queueing); every other mod delete is refused there
    // (CallDelete's last line). 0: as v1.0.14. The launcher writes none. Default 1: hidden run
    // 20261220-113451-two-games-cargo-strip-terminal passed on the launcher's Local test ini (her story-follow load's pass and
    // kit pass waited 33 s under her open map, HandcuffDevice; the pass ran 5.5 s after it closed and stripped 6/6; no crash, no
    // refusal, no fault). The deferred deletes (G3) are unit-tested and code-read only (docs/hidden-testing.md "r19"). Review fixes rerun: 20261220-142859 PASS.
    bool bag_edit_gate = true;
    // seq_null_guard=1 (any role): a sequence animation whose clip is not loaded shows the reference pose instead of ending the
    // game (seq_null_clip.hpp; ds.exe+0x1D8A0B1, a guest's private room scene). 0: as the game. The launcher writes none.
    bool seq_null_guard = true;
    // Round 42 (M8 G62, docs/coop-session.md "Her own kit across loads"; a host_save=1 guest only, written by the launcher):
    // guest_kit=1 (default): her kit (dev give's allow list: weapons, grenades, tools, equipment, boots, blood bags, magazines;
    // never order cargo) is snapshotted while she plays and right before each in-world load of the host's save, and after each
    // load (once G50's strip settled) the missing pieces are given back through the game's own CreateAndAddBaggageToPlayer and
    // surplus consumables removed through its DeleteBaggage (guest_kit.cpp). 2: the difference is logged only (the control).
    // 0: off. Never on the host or a real save (logged once).
    int guest_kit = 1;
    // GitHub issue #37 ("Story mission cargo duplicated to both players"; docs/coop-session.md "Order cargo exists once"), the
    // guest of a host_save=1 session: order_cargo_once=1: the order cargo exists once, on whoever picked it up. (1) her game's
    // start of ANY order the host has in progress (his ORD1; main, sub or standard) is refused in the guest lock's start detour
    // (before, only main orders' starts were, so she could accept his sub / standard order again and get its cargo twice);
    // (2) between loads, a piece of an order the host has in progress that shows up on her Sam and is not her proxy (G69) is
    // deleted after 5 s with the game's own DeleteBaggage (cargo_strip.cpp; a delete that breaks her copy of the order locks it,
    // as G50's strip). Needs the guest lock's detours (story_guest_lock on). The launcher writes none. 0: as before. Default 1:
    // hidden run 20261211-195859-two-games-order-once passed (her copy of his morphine deleted, her start of his Order 3 refused).
    bool order_cargo_once = true;
    // GitHub issue #37 (docs/coop-session.md "Her own pack across loads"), the guest of a host_save=1 session with guest_kit=1:
    // follow_keep_pack=1: her pack (her own non-order cargo and materials: kitrules::InPack) is snapshotted with her kit and,
    // after each load of the host's save (a story follow, a down-rejoin), put back: the missing pieces added (the game's
    // CreateAndAddBaggageToPlayer), the host's pack pieces she never carried removed (DeleteBaggage). Before, such a load left
    // her with a copy of his pack (the #37 report: "after the reload Fragile's cargo was exactly Sam's"). A material piece's
    // amount is not kept. The launcher writes none. 0: as before (only her kit comes back). Default 1: hidden run
    // 20261211-195859-two-games-order-once passed (her case and metals back after his follow save, his case and ceramics removed).
    bool follow_keep_pack = true;
    // GitHub issue #29 (docs/coop-session.md "Her own cosmetics across loads"; a host_save=1 guest only): guest_cosmetics=1:
    // her look (glasses and cap colours, the suit colour unless Fragile's suit colour pick keeps it, the glasses / Bridges cap /
    // Santa hat / headcrab / hair ornament / cyphead worn) is snapshotted while her world is steady, at the wardrobe's close and
    // right before each in-world load, kept in her folder (guest_cosmetics.txt), and written back into her Sam's inventory 3 s
    // into every new world or respawn (guest_cosmetics.cpp). 2: the difference is logged only (the control). 0: off. Never on
    // the host or a real save. Default 1 since runs 20261209-154121-two-games-guest-cosmetics (a Fragile porter-suit guest:
    // glasses A lens 5, cap colour 9, glasses A on, back after a story follow and a teleport; the host's copy of her STJ1 outfit
    // too) and 20261209-154246-two-games-guest-cosmetics-body (a Fragile id 3 guest: the suit colour 7 back as well); saves unchanged.
    int guest_cosmetics = 1;
    // Round 50 (r14, docs/coop-session.md "The guest's saved state"; host_save=1, set on both games; CAPS3 kCap3GuestState, GST1 on
    // the save channel): guest_state=1: the guest's state (her look, her kit and pack without pieces the host holds for her, her
    // suit battery, health, stamina, BB stress, boots' wear, a safe spot) is kept on the HOST's machine, one file per host account
    // and guest (guest-state\<host>\<guest>.txt in the mod's folder, never the save tree; temp file + rename), and put back after
    // her first load into his world in a new game process (a rejoin): her look and kit through guestcos / guestkit, then the
    // vitals and boots. Her world part (kit, pack, vitals, boots, spot) only when the save she loaded is not earlier than the
    // one it was taken in (play time and story key); otherwise only her look and the kit pieces that world has unlocked
    // (guest_state_rules.hpp FilterKit) and the file keeps the rest for a later save. Default 1 since runs
    // 20261213-234412-two-games-guest-state-rejoin (a cold relaunch of her game: her sticky gun and grenades, battery 0.30, boots
    // 0.50, BB 40 % and her spot 118 m away put back from the host's file) and 20261213-235044-two-games-guest-state-earlier (the
    // host on an earlier save: 16 unlocked pieces put back, 5 kept in the file, no vitals or spot; back on the later save her
    // world part applied); saves unchanged, 0 server writes. r14 fixer (review fixes: the PUT pace on the game clock, RETRY for a
    // host that cannot answer yet, held pieces left out only when in her pack, a mid-session rollback's play time): reruns
    // 20261214-004041-two-games-guest-state-rejoin (a periodic PUT after the forced one) and 20261214-004350-two-games-guest-state-earlier
    // (a rollback during her session logged); the RETRY path and the held-pack rule are unit-tested only.
    bool guest_state = true;
    // guest_state_pos=1 (with guest_state=1, the guest): her stored safe spot is put back too (a fade and a move), only with the
    // same story key and area, within guest_state_pos_max_m of the host, no room, cutscene, pull, terminal or load; the "Teleport
    // to host" offer stays. Default 1 since run 20261213-234412-two-games-guest-state-rejoin (her spot at the road rebuilder put
    // back 118 m from the host after her cold rejoin, with a fade).
    bool guest_state_pos = true;
    double guest_state_pos_max_m = 2000.0;
    // r15 (B4; the Discord "Backpack Customization Persistence"; docs/coop-session.md "The guest's saved state"; set on both games,
    // with guest_state=1, host_save=1; CAPS3 kCap3GuestPack): guest_state_backpack=1: the guest's pack customization (the paint
    // colour, the patches, the pack's pouches / chargers / balancers, the hanging figure and the rain cover: the block [equipment
    // +0x4CB8] +0x3E0) is kept with the rest of her state on the HOST's machine (GST1 "bpack" / "bopt" lines; one layout per guest,
    // not per character) and put back on her pack after EVERY load of the host's save (a story follow, her death reload, a rejoin):
    // a copy of the live block with her cells and globals, fresh option ids from the game's counter, the game's own commit
    // 0x142937010 and bit 4 (as the game's load does), before guest_kit's after-load pass (it waits 10 s at most). Each world
    // takes only what it has unlocked (the menu's own test: an option or figure not unlocked there is left off, a locked cover
    // level or colour stays the world's; logged "not unlocked in this world") while her stored layout keeps it for a later save.
    // Her change in the private room's menu is taken when the menu closes and every 2 s while settled. Never the menu's editor,
    // never a save, never the server. Open question for the user (critique 28, next to the "grey starting suits" decision): a
    // guest with NO stored layout keeps the host's save's pack (his patches, figure, pouches) unchanged until she changes it
    // herself; nothing is reset to a plain pack. 0: off (nothing kept; the old read-only probe guest_state 2 stays).
    // Default 1 (r15): 20261214-124504-solo-pack-probe (the block, colour, figure, a patch moved with a fresh id, a pouch removed,
    // a reload), 20261214-125720-two-games-guest-pack (the launcher's files with no ini line: stored, put back on a cold rejoin and
    // a story follow, her kit unchanged), 20261214-130543-two-games-guest-pack-earlier (an earlier save: every locked piece left
    // off and logged, the file keeps it; back on the later save the full layout); saves unchanged, 0 game-server writes.
    int guest_state_backpack = 1;
    // Round 42 (M8 G63, docs/coop-session.md "The host pays for what she spends"; host_save=1, set on both games):
    // resource_ledger=1 (default; the launcher writes it for every host_save host and guest): each payment the guest makes in
    // her sandbox (chiral crystals and material pieces at a structure's terminal: a contribution or a repair; a PCC she builds
    // with when guest_kit=0) goes to the host (LDG1), whose game debits it ONCE from his stock through the game's own paths
    // (AddChiralCrystalCount, DeleteBaggage), never below zero, logged on both games (res_ledger.cpp). 0: off (her spends stay
    // free and refill at her next load, as before G63). An old host (no kCapLedger) pays nothing, logged once.
    int resource_ledger = 1;
    // Round 42 (M8 G64, docs/coop-session.md "The partner's BB"; host or guest): bb_state=1 (default): this game reads its own BB
    // (read only, byte-checked: the stress, the game's danger flag, the pod and its blacked-out bit) and sends it as BBS1 to a
    // partner whose HELLO says kCapBb; the partner's BB is shown ONLY as the partner body's pod look (its light colour and
    // intensity; no UI). 0: off (nothing read or sent, no kCapBb).
    int bb_state = 1;
    // Round 39 (M5 G48, docs/coop-session.md "The host's subtitles on the guest"; a host or guest with cutscene_sync=1, set on
    // both games): sub_relay=1 (default): each subtitle line the host's game shows (its subtitle request 0x14361A6C0, the hook
    // partner_voice already owns) goes to the guest as SUB1 with the text's GUID, its bytes (his language), the speaker and the
    // HUD's line key, and each line's removal (0x143618BA0) after it; the guest's game shows the line through its OWN subtitle
    // request with a text resource of the mod's (sub_relay.cpp), when the host is in a cutscene, a movie or a radio call, or she
    // is held behind him, and never while her own game is in a cutscene or just showed the same text. Shown whatever her
    // subtitles option says (she cannot hear his audio). No custom box. 0: none (her log still says nothing arrived).
    bool sub_relay = true;
    // Round 18 (B3b, the r18 tester: their host played in Russian, they in English; message 2: "a black screen with subs on a
    // different language"; docs/coop-session.md "The host's subtitles on the guest"): the relayed lines are the host's own text
    // bytes (SUB1), so they reach her in HIS language; her game cannot look its own string up (a host cutscene's text resources
    // are not loaded in her game). Nothing in the cutscene follow compares text: language never broke the sync.
    //   sub_lang=1: each game's written language (native_ui's read of the text-language manager +0xB0) rides SETS (kSetsLanguage)
    //     to a partner whose CAPS3 say kCap3SetsLang (0x800000; an older DecodeSets refuses it: never sent to a v1.0.13 game, and a
    //     second guest gets none: the bit is first-guest-only); the guest logs "[sub] host's language X (n), ours Y (m): his
    //     relayed subtitles show in his language" and posts ONE native line per session (PostFrom "sub-lang"; the host logs the
    //     mirror line only). English / English (UK), Spanish / Latin America and Portuguese / Brazil count as the same.
    //   sub_lang=0: no language in SETS, no kCap3SetsLang, no note.
    //   The design's font check / skip (a host line whose script her language has no font for: logged at 1, skipped at 2) was
    //   REMOVED (critique C11): the run's synthetic Kana + Han line (sub_relay 9) drew as glyphs in an English guest game's own
    //   subtitles (screenshot 02-guest-kana-subtitle of 20261219-204028-two-games-sub-relay-language), so nothing would be gained
    //   and a working line would have been hidden. Hangul and Arabic were not tried.
    // sub_lang_test (hidden runs only): 0 or an ELanguage: this game reports that written language in SETS. The launcher writes
    // neither. Default 1 since the hidden runs 20261219-204028-two-games-sub-relay-language (with the font check, since removed)
    // and 20261219-205013-two-games-sub-relay-language (the final code) passed on the launcher's Local test ini (docs/hidden-testing.md
    // "r18: B3").
    bool sub_lang = true;
    int sub_lang_test = 0;
    // Round 19 (B3, the r19 tester: "sometimes there were subtitles from the current cutscene ... sometimes I see them, sometimes
    // I don't"; docs/coop-session.md "The host's subtitles on the guest"; the guest): subrules::Decide refused every relayed line
    // while her cutscene kind was non-zero, and a stalled rootless Cutscene state (no root, Sam not bound, nothing drawn) is kind
    // 1: during the tester's 150 s black (host cut #2 of the v1.0.14 bundle) all 14 of the host's lines were refused "her own game
    // is in a cutscene" while her game showed none of its own; held with kind 0 (cuts #3, #4, #6) 30 were shown.
    //   sub_stall_show=1: her cutscene state refuses a line only while something of hers plays (subrules::HerLive): a movie or an
    //     in-game cutscene, a root sequence GUID, Sam bound, her own subtitle request under 4 s ago, her followed copy started
    //     under 6 s ago, the rootless state under 3 s old, or under 8 s while the presence is linked (the gap between two of her own
    //     chained networks; review fix: the presence stays linked through a real stall with cut_follow=1, so linked alone is not
    //     live). Else the line goes on to the other tests (a host cutscene / movie line is shown; a field line still needs
    //     her held); the line's log says ", nothing of hers plays".
    //   sub_stall_show=0: as v1.0.14 (any cutscene state of hers refuses).
    // Default 1 since the hidden run 20261220-134153-two-games-sub-relay-stall passed on the launcher's Local test ini (her game held
    // behind the host's row 16 with cut_req 2 1's rootless stand-in and black: lines 1-2 shown on the black with ", nothing of
    // hers plays", lines 3-4 after the drop; docs/hidden-testing.md "r19: B3"). The launcher writes none. Review fixes rerun: 20261220-142335 PASS.
    bool sub_stall_show = true;
    // Round 39 (M5 G45, docs/coop-session.md "Mission steps and the guest's hold"; a host or guest of a host_save=1 session with
    // cutscene_sync=1, set on both games): mission_watch=1 (default): each mission graph step (the game's handler run
    // 0x1433A5B50: one mission reacting to one message, e.g. an arrival or a cutscene's end) is logged with the mission, the
    // message and the story crc ("[mission] node: ..."), and the host relays his steps (SCN1 NODE); the guest counts the ones she
    // takes ahead of him. mission_hold=1 (opt-in; the guest): a step of an order the host leads (his ORD1) that his game has not
    // taken yet is refused in her game, with the banner "<host> leads this order"; never a call that waits for a return value,
    // never in the first 30 s of her world. 0: logged and counted only.
    // Round 39 runs: no handler run at point 13 (an arrival, cargo events, an order start), so the hold has not fired yet.
    // Off by default since the round 39 review: her run can land a frame before his NODE arrives (a step both take together is
    // then refused, and the callers never retry it), so the hold stays opt-in until a grace or replay is built and proven.
    bool mission_watch = true;
    bool mission_hold = false;
    // Round 39 (M5 G46, docs/coop-session.md "Order timers"; a host or guest with cutscene_sync=1 and order_relay=1):
    // timer_hold=1 (default; the guest): her own copy of a timed order's mission timer (the game's mission event timers,
    // order_timers.cpp) does not run out while the host runs that order and his copy has not ended: the update that would post
    // its end (and fail or move the order on in her game) is skipped and her timer waits at its limit; the hold is logged and
    // is at most one line in her game's own info log ("<host> runs Order N's timer: yours waits for theirs"; no banner, round
    // 40); his end (or his order's end) is the one that counts, the story follow brings it. 0: her timer ends on its own. The
    // host's timers ride ORD1 either way (the guest's log shows his time left).
    bool timer_hold = true;
    // timer_sync=1 (default; the guest, round 39 G46): her own copy of a mission timer the host's ORD1 lists (the same order,
    // timer id and limit, an order he leads) follows his: once a second the two are compared, and when they are in the same
    // state and hers is more than 0.5 s off, her timer's elapsed is set to his with the game's own SetCurTime (her game's
    // native countdown then reads his; never within 2 s of his end, at most once per 5 s per timer; logged "[timers] guest:
    // her timer ... set to the host's"). No custom timer is drawn. 0: compared and logged only.
    bool timer_sync = true;
    // Round 40 (native UI, docs/coop-session.md "Native UI"; any role): native_notices=1 (default): the mod's notices go to the
    // game's own info log (the small lines at the side of the screen, kept in the cuff's history) through its own call
    // 0x1430929F0 (native_ui.cpp: byte-checked, game thread, the same line not within 10 s, at most 3 lines in 2 s).
    // 0: nothing is posted there.
    bool native_notices = true;
    // Round 48 (M14 G124, loc_rules.hpp): notice_language=auto (default): the mod's info-log lines in the game's written language
    // where loc_rules.hpp has them (English and Japanese now), else English. en / ja force one (tests). -1 = auto.
    int notice_language = -1;
    // Round 40 (native UI): overlay_banners=1 draws the old co-op banner box at the top centre (a developer view; the F9 menu's
    // header shows the same text as "Notice: ..."). 0 (default): never drawn; each notice is one info-log line (native_notices).
    bool overlay_banners = false;
    // GitHub issue #4: overlay_layers=1 draws the overlay even while OptiScaler / a frame-generation layer wraps the game's
    // swapchain (0, the default: the overlay stays off then; drawing over one removed the GPU device on an Intel Arc B580).
    bool overlay_layers = false;
    // Round 40 (native UI): startup_hint=1 shows the "F9: debug menu" toast once Sam is in the world (0, the default: none; the
    // launcher's Local test, two windows on one PC, keeps it whatever this says).
    bool startup_hint = false;
    // Round 6 (docs/real-partner-body.md section 31): what is in a player's hand on the other screen. held_items (0 off: only
    // the cutscene-prop weapons of v0.9; 1 the ladder, PCC and climbing anchor; 2, the default, every weapon / tool without a
    // cutscene prop) is drawn as a plain entity made from the item's own resource ("held clone").
    int held_items = 2;
    // Round 46 (M12 G102, docs/coop-session.md "Held items the receiver does not own"): an item in the partner's hand that this
    // game does not own. 0 off (not drawn, before round 46); 1, the default, its own resource loaded by path + GUID through the
    // game's streaming manager and drawn as the held clone, else its class's cutscene prop (a gun for a gun; a tool none);
    // 2 the class fallback prop only.
    int held_stream = 1;
    // Round 14 (docs/real-partner-body.md section 39): the hip crates (the weapon case and the folding ladder Sam carries on his
    // waist slots) sent and drawn on the partner as the game's own baggage model. On by default since round 15 (39.6: the model's
    // representation is given its message handlers, so the crates are drawn); 0: v0.28 (not sent or drawn).
    bool waist_cargo = true;
    // Round 20 (F2, section 39.8): the weapon cases and the folding ladder stacked on the back sent as well, still under
    // waist_cargo (the arms and hands not: never seen drawn). 0: the hips only (v0.32).
    bool cargo_cases_any_slot = true;
    // Round 40 (M6 G54, docs/real-partner-body.md section 39.10): every carried piece of the partner drawn with the baggage
    // config's own model (deliveries too, on the back, arms, hips and hands), the arms and hands sent. Our frames announce it
    // (STC1 kGearCargoExactCap) and the partner sends those values only then; with waist_cargo on. 0: round 20's (deliveries as
    // cutscene cases, the arms and hands unsent).
    bool cargo_exact = true;
    // Round 40 (M6 G55): each carried piece's contents life and coating sent in STC1's condition trailer (our frames announce it
    // with kGearCargoCondCap; the partner sends its own only then) and the partner's logged when they move. 0: not sent or taken.
    bool cargo_cond = true;
    // Vehicles (docs/real-partner-body.md section 22): the vehicle the player rides is sent (STM1) and shown under the
    // partner's body on the other screen as a visual copy. Section 22.11 (after v0.13): 1 = on, SOLID trike and truck
    // copies (default; each copy's collision turned off on its own entity), the roadster as its construction hologram (no
    // solid roadster copy exists); 2 = the same (v0.13's value for the solid copies); 3 = all three as the garage's
    // construction holograms (opt-in; v0.13's default look); 4 = the roadster's copy only (the v0.12 default); 0 =
    // nothing read, sent or spawned. Every value but 0 sends what we ride. 5 ("real", design M2; docs/real-partner-body.md
    // section 23): one real game vehicle per vehicle in both worlds (vehicle_share.cpp), no copies; the DEFAULT when the key
    // is absent and host_save=1 and its byte checks pass. Without host_save, or when a check fails, the copies of 1 stand
    // in, and the defaults (1, 2) show no roadster hologram (decision D2-1: "no hologram vehicles"); a solid
    // copy that cannot be made safe shows nothing. 3 and 4 stay the opt-in hologram modes.
    int vehicle_sync = 1;
    bool vehicle_sync_set = false;     // the key was in session.ini (else the default above decides)
    // vehicle_sync=5 only (docs/real-partner-body.md section 23.16): 1 = the real follower vehicle's lamps and engine / road
    // sounds are the game's own only (the NPC driver controller's engine); default 0 keeps the v0.14 lamp writes and the
    // STA1 vehicle-sound mirror on the real vehicle until a hidden run proves the native ones.
    bool vehicle_real_native = false;
    // Shared structures (world sync, docs/world-sync.md), with host_save=1: structures either player builds with the PCC
    // appear in both worlds and stay in the host's save. W3: on by default when host_save=1 (key absent); world_sync=0 turns it off.
    // Both games must have it on (HELLO). world_anim=645 (default: the game's own new-build path) | loaded | off.
    // world_test_fail=<byte site name part>: hidden runs only, treat that site as failed (the off path's test).
    bool world_sync = false;
    bool world_sync_set = false;
    int world_anim = 0;                // 0 "645", 1 bits (not in W1: as 645), 2 loaded, 3 off
    // world_mirror_loaded=0/1 (default 1; G49, docs/world-sync.md "Build orders"): the guest creates every mirror 'loaded'
    // (+0x644: no 'structure created' message for her copy of a build order, no build stats, no build-up on her screen);
    // 0 = her mirrors follow world_anim as in W1. The host's own creations always follow world_anim.
    bool world_mirror_loaded = true;
    // world_contrib=0/1 (default 1 when world_sync is on): contributions, upgrades, repair and durability (W2). Both games
    // must have it on (HELLO parts bit1); off on either side = each world keeps its own numbers.
    bool world_contrib = true;
    // world_ladders=0/1 (default 1 when world_sync is on): ladders and climbing anchors / ropes either player places or picks
    // up (W3). Both games must have it on (HELLO parts bit2); off on either side = each world keeps its own.
    bool world_ladders = true;
    // world_ziplines=0/1 (default 1 when world_sync is on): ziplines either player builds, upgrades or dismantles (W4). Both
    // games must have it on (HELLO parts bit3); off on either side = each world keeps its own.
    bool world_ziplines = true;
    // world_pods=0/1 (default 1 when world_sync is on; round 44 M10 G77): the host's landed cargo pods (catapult shells,
    // type 37) are mirrored to the guest as structures, empty (their contents stay his). Her own pods stay in her world only
    // (never sent). Both games must have it on (HELLO parts bit4); off on either side = each world keeps its own.
    bool world_pods = true;
    // world_partner_printer=0/1 (default 1; round 44 M10 G79): 1 = the host creates the guest's structures through the
    // printer queue (SetLastBuilt: his "another structure is being built" slot while it prints), as before round 44. 0 (opt-in,
    // a test): no queue; run m10-g78 showed her structure then starts its build-up but stays at level 0 in his world.
    bool world_partner_printer = true;
    // world_refund=0/1 (default 1; round 44 M10 G79): a build of hers the host refuses gives her consumed PCC / ladder /
    // anchor back in HER sandbox (once per request). The host's world is never touched.
    bool world_refund = true;
    // world_pickup_one=0/1 (default 1; round 44 M10 G79): both players picked up the same ladder / rope at once = she gives
    // back the piece her game gave (her sandbox), so the pick-up yields one item in total (the host's).
    bool world_pickup_one = true;
    std::string world_test_fail;
    // gate_test_late=1: hidden runs only (M1, round 36): the road manager's create-road request is not dropped up front, so
    // its urn:otgc_create_road reaches the late drop at the request task send (the gate's real-game test). Ignored outside
    // a hidden run.
    bool gate_test_late = false;
    // GitHub #32 ("Connecting message stuck on host"; docs/world-sync.md "The connecting icon (#32)"):
    // gate_host_vanilla=0/1: on the host (world sync on), RegisterNew and the removal drain of a known structure of his own
    // world that is neither the mod's nor offline always pass, even inside the mod's own call (wrules::HostVanillaPasses).
    // Default 0 (review fix, 2026-12-09): run 20261209-182507-two-games-net-probe passed with the key on, but it made no
    // structure call inside a mod scope (no "[gate] would send" line), so the rule itself is proven by ctest only, and it
    // lets more of the host's calls reach the game server. It stays opt-in until a hidden run drives a mod-scoped structure
    // call on the host. It is not the fix for #32 either (docs/world-sync.md: no structure drop can hold the icon on).
    bool gate_host_vanilla = false;
    // net_probe=0/1: the read-only probe of the game's own 'connecting' HUD icon and its inputs (login state and attempt,
    // online-inventory counter, facility slot): "[gate] net: ..." lines on change, "[gate] net probe ..." in world_sync 13.
    // Default 1 since run 20261209-182507-two-games-net-probe (PASS: byte checks on both games, the login 1/2/5 -> 7 with the
    // icon ON 0.4 s during the attempt and OFF after, no still-on warning).
    bool net_probe = true;
    // login_ticket_guard=0/1 (round 12, GitHub #32: the cause of the stuck 'connecting' icon; docs/world-sync.md "The
    // connecting icon (#32)"): the game's Steam login manager takes a Steam ticket answer only for its own ticket while it
    // waits for it (wrules::TicketCheck, a detour on its callback 0x1434714A0). Two games on one Steam account (the Local
    // test, hidden runs) see each other's answers; the other game's answer turned this game's login state 7 into 3, and the
    // next login attempt (Sam entering another region: a teleport, leaving a shelter, driving) then never ended. Every role.
    // Default 1 since run 20261211-184405-two-games-login-ticket (PASS: the guest's answer ignored on the host, his login
    // state stays 7, no attempt after his region change, the icon off on both; the same steps with the guard off,
    // 20261211-184017-two-games-login-stuck, reproduce the stuck icon: login state 3 / task 3, still ON after 60 s).
    bool login_ticket_guard = true;
    // Riding together (design M3; docs/real-partner-body.md section 24), with vehicle_sync=5: hold X (pad) / F (keyboard) 0.6 s
    // beside the partner's vehicle to ride as its passenger (the trike: a pillion). Default on; 0 = off on this game (its
    // driver's game denies requests, nothing is offered).
    bool ride_together = true;
    // The carried passenger's pose (section 24.14): 1 (default) the seated idle (a held seated base of the vehicle kind, the
    // hands resting on the thighs); 0 = v0.20's copy of the driver's live pose (steering, leaning with the driver).
    int ride_pose = 1;
    // v0.23: the trike's driver with the partner on the pillion behind him: his backpack and its stacked cargo are hidden
    // (the game's own HideBackpack, both screens) and shown again when the ride ends. Default on; 0 = shown as in v0.22.
    bool ride_hide_pack = true;
    // Round 50 (r14, Discord "the passenger backpack still shows cargo"): ride_pass_pack=1: while our Sam is carried as the
    // passenger (any vehicle: truck, roadster, trike), his own backpack, its cargo stack and the spare boots are hidden with the
    // same game HideBackpack / HideSpareShoes bits as above (only the bits we set are cleared, at every ride end / new Sam / stop);
    // partner_gear then sends no pack, so the driver's screen hides it too. 0: shown as before. Default 1 since run
    // 20261213-191549-two-games-ride-truck-pack PASS (truck and roadster, both roles).
    bool ride_pass_pack = true;
    // Round 50 (r14, Discord "can throw the stack out of the ride"): ride_cargo_guard=1: while our Sam is carried as the passenger,
    // the cargo menu's move (0x142D1A590, store_guard.cpp's byte-checked detour, installed on both games for this) refuses with the
    // game's own result 3 any move that is not inside his own carrier: to the ground, from his pack onto the vehicle, from the
    // vehicle onto him (store_guard_rules.hpp RideMoveOf); one line in the game's info log per 10 s (native_ui PostFrom). 0: as
    // before. Default 1 since run 20261213-191549-two-games-ride-truck-pack PASS (3 refused, 1 allowed; both roles).
    bool ride_cargo_guard = true;
    // The carried passenger's camera (section 24.15): 1 (default) the game's own ride camera of the vehicle he rides (the
    // driver's camera); 0 = v0.20's on-foot camera on the carried Sam.
    bool ride_camera = true;
    // Vehicle hits (design M4; docs/real-partner-body.md section 25), with vehicle_sync=5: the partner's vehicle hits our Sam
    // like an NPC-driven truck (the game's own vehicle attack: damage and the Blow knock-down, never an instant kill), and a
    // passenger thrown off in a crash takes the same hit. Default on; 0 = the partner's vehicles never hurt THIS player's Sam
    // (each game decides for its own Sam; the launcher's Debug page "Partner's vehicles can knock me down").
    bool partner_vehicle_damage = true;
    // Round 45 (M11 G99; partner_tackle.cpp, tackle_rules.hpp NpcTruckDrives): on the guest, a truck the host's MULE drives (her
    // V3 follower, vehicle_mule_v3) hits her Sam like the partner's vehicle does (the MULE truck attack 0x157 through the direct
    // path, amount 100, never an instant kill) and the hit is reported to the host (STH1, only to a host whose scene CAPS say
    // kCap2TruckRam). Default 1; 0 = the host's MULE trucks never hurt her Sam. Not the partner's vehicle: partner_vehicle_damage
    // does not apply. The launcher writes none.
    bool enemy_truck_rams = true;
    // Shots (docs/enemy-sync.md P3a, "ship A", 7.5; shot_sync.hpp): a player's gunfire shown on the other screen through the
    // game's own CreateBullet (muzzle flash, trail, impacts). shots_sync: capture, send and replay. Default ON since round 16:
    // a replay is visual only, its hits are dropped at the bullet (shots_hit_drop) before any vehicle, cargo, structure or NPC
    // of the watcher's world takes them; the launcher writes only shots_sync=0 (its Debug page "Show my partner's gunfire"
    // unticked), so the mod's defaults hold otherwise.
    // shots_muzzle: pass the weapon id (the muzzle flash; 0 = trails and impacts only). shots_sound: pass the magazine id
    // (the magazine's effect at the muzzle: a gunshot-like event sharing the weapon sound's RTPC, run 20261124-092442).
    // Default 1: sound_sync plays the partner's own gunshot only once this game posted that event itself (partner_sound's
    // learned allow-list), so without it the partner's gunfire would often be silent; "auto" (only while sound_sync=0) is
    // the opt-in for the two-game sound check; docs/enemy-sync.md 7.5. shots_friendly_fire: 1 = the
    // partner's replayed bullets can hurt our Sam (default 0: dropped). shots_npc_drop: the backstop on the Humanoid damage
    // handler (MULEs; default on; while it is on but not installed, nothing is replayed). shots_hit_drop: the drop at the
    // bullet (BulletDamageA / B; default on; while it is on but not installed, nothing is replayed; 0 = round 15's behaviour:
    // only our Sam and Humanoids filtered; it also carries enemy sync's guard on frozen mirrors).
    bool shots_sync = true;
    bool shots_muzzle = true;
    int shots_sound = 1;  // -1 auto (on while sound_sync=0), 0 off, 1 on
    bool shots_friendly_fire = false;
    // Friendly fire (docs/coop-session.md "Friendly fire"; friendly_fire.hpp, ff_rules.hpp): the HOST's session rule, written by
    // the launcher (Play > Host and the Local test card, "Friendly fire", default off) as friendly_fire=1 into the host's ini only.
    // The host's game advertises it in CAPS3 (kCap3FriendlyFireRule | kCap3FriendlyFireOn) and the guest's game follows it; a
    // guest's own key is ignored (logged). With the rule on, the partner's replayed bullets hurt each player's own Sam (shot_sync's
    // policy; shots_friendly_fire is then only a dev override: dev_tools=1 or a hidden run), and with ff_melee the partner's
    // melee, tackles, swung / thrown cargo and grenade blasts too (FHIT). Full damage: deaths are possible (the guest reloads and
    // teleports back as after any death; the host dies by the game's own rules). Vehicles keep partner_vehicle_damage.
    // Review fix (2026-12-09): one rule for both players: while it is on, shots run even on a game with shots_sync=0
    // (shots::ForFriendlyFire; run 20261209-191053-two-games-ff-shots-hidden PASS: the guest with shots_sync=0 kept 6 of his
    // rounds), and a new link session clears the FHIT repeat window (ffrules::RecentSerials). Only gunfire and punches are proven
    // in runs; tackles, cargo and blasts use the same relay, unproven (the launcher's note says so).
    bool friendly_fire = false;
    bool friendly_fire_set = false;
    // ff_melee (default 1 since run 20261208-201606-two-games-ff-melee PASS: each player's real pad X punch on the partner body
    // was caught by the query lane, sent as FHIT and applied to the other game's own Sam, stamina 1000 -> 984, both ways; a strike
    // 6 m off refused as dodged; saves unchanged, 0 game-server writes): with the friendly-fire rule on, the FHIT relay for our
    // Sam's melee, tackles, swung / thrown cases and grenade blasts on the partner (friendly_fire.hpp). 0: only the bullets follow
    // the rule. Only the punch (0x117) was proven by a real press; the other kinds use the same relay, unproven in a run.
    bool ff_melee = true;
    bool shots_npc_drop = true;
    bool shots_hit_drop = true;
    // shots_bt_drop: the BT reaction's drop (a detour on the hit processor and the BT reaction; default 0 until a run against a BT
    // proves it: without it a replay that hits a BT may make it react; review 16).
    bool shots_bt_drop = false;
    // Round 45 (M11 G98): shots_replay_noise (default 0): a replayed round's impact noise (the AI noise event the bullet's post-hit
    // update 0x1429440B0 posts from +0x460 / +0x468) is dropped, so a partner's replayed rounds never alert this world's MULEs;
    // 1: the game's own noise as before.
    bool shots_replay_noise = false;
    // r13 ff: shots_partner_aim (default 1; 0: the game's own aim). Runs: 20261212-013428 two-games-ff-shots passed with it
    // pinned to 1, on the first version (re-aimed with friendly fire on only); the shipped version (friendly fire on or off) was
    // first run in 20261212-013949 two-games-ff-off (friendly fire off: re-aimed, dropped) and 20261212-014647 two-games-ff-shots
    // (the default, no ini line), and those two prove the default; the final run 20261212-023818 two-games-ff-shots (the default,
    // C' needing a round on her Sam) passed too. With friendly fire on or off, our Sam's rounds whose camera ray
    // (the reticle) passes through the partner body are re-aimed in the bullet Enqueue from the muzzle onto her, as the game
    // itself aims at a body its ray can hit. A partner drawn as anyone but Sam (Fragile, the porter, the other characters) has
    // no physics shape for that ray, so the game aimed past her and her rounds missed (runs 20261212-011012 / -011455;
    // shot_wire.hpp PartnerAimRule, docs/coop-session.md "Friendly fire").
    bool shots_partner_aim = true;
    // Enemy sync P1a (docs/enemy-sync.md 8; enemy_sync.hpp): the host owns every enemy; the guest freezes its own copies near her
    // (MsgGameActorSequenceOccupied), drives them to the host's places (SEN1) and poses the nearest from the host's joints (SEP1),
    // and the host MULEs' gunfire is replayed on her screen from the mirrors' guns (enemy_shots). Both games need it, with equal
    // enemy fingerprints. enemy_sync: default on with host_save=1 (round 16b; enemy_sync_set: the key was given). enemy_freeze: occupied (the
    // only lever built). enemy_mirror_radius: the 10 Hz class and the mirrors (m). enemy_pose_count: 0..8 posed mirrors (0 no
    // SEP1). enemy_place_far: the guest's copies out of the world placed at the host's places (variant A). enemy_shots: the enemy
    // shots (installs the shots' hooks even with shots_sync=0). enemy_shots_hurt: an enemy round replayed on the guest may hurt
    // her own Sam (the victim decides). enemy_shots_sound: pass the magazine id on an enemy muzzle shot. enemy_mirror_guard: the
    // frozen mirrors' hits on our Sam, hits on them and their own fire dropped (0 = counted only, diagnosis). The launcher writes
    // none of these keys.
    bool enemy_sync = false;
    bool enemy_sync_set = false;
    int enemy_freeze = 1;  // 1 occupied
    double enemy_mirror_radius = 250.0;
    int enemy_pose_count = 6;
    bool enemy_place_far = true;
    bool enemy_shots = true;
    bool enemy_shots_hurt = true;
    bool enemy_shots_sound = true;
    bool enemy_mirror_guard = true;
    // M0 "no statues" (round 20, docs/enemy-sync.md 8.10): enemy_host_guard: a copy the host has unloaded or hidden is never
    // mirrored (entry refused, a mirror released alive). enemy_host_hide: a mirror released because the host hid its copy is hidden
    // and put to sleep here too while hidden there (default 0: never run yet; review r20 enemy 3). enemy_entry_err_max: no mirror
    // when the host's place is more than this far from ours at entry (m; 0 off, the default: M0's own releases let her MULEs
    // drift from the host's, and the refusal would then never let them follow his again; review r20 enemy 2). The launcher writes
    // none of them.
    bool enemy_host_guard = true;
    bool enemy_host_hide = false;
    double enemy_entry_err_max = 0.0;
    // enemy_host_far (M0's quick path): with the guard on, a mirror is given back (and none made) while the host's own Sam is more
    // than this far from it (m; 0 off): after his teleport his frames for it stop while his world loads, the silence window
    // would take 3 s.
    double enemy_host_far = 1500.0;
    // Round 45 (M11 G87, docs/enemy-sync.md "Round 45: the per-GUID id table"): enemy_idtab: the open world's mirrors keyed by the
    // per-GUID id table (the host sends its {actor id, GUID} pairs; the guest binds a host id only when her actor of the same id has
    // the same GUID, and adopts the host's print, so a host-only mission enemy no longer turns ALL enemy sync off); both games must
    // take it (scene CAPS kCap2EnemyIdtab), else the equal-print gate as before. enemy_reinforce_guard: the guest's MULE / Demens
    // reinforcement calls (the script exports RequestMuleReinforce / RequestReinforceForEachRoute) are refused in her sandbox while
    // her enemy sync is on (the host's world decides its enemies; her called-in MULEs would exist in her world only). The launcher
    // writes neither.
    bool enemy_idtab = true;
    bool enemy_reinforce_guard = true;
    // Round 45 (M11 G90 + G89, P5: the host decides every death; docs/enemy-sync.md "Round 45: corpses and lethal rounds"):
    // enemy_corpses: the host sends its corpses (SCB1 CORPSE: lying, carried, hidden, unloaded, gone) to a partner that takes them
    // (scene CAPS kCap2EnemyCorpse); her mirror of one stays a corpse lying where his lies (posed with his lying frame, kept),
    // hidden while he carries it or once his is hidden, unloaded or gone, frozen again lying when she comes back. Both games need
    // it (default 1; 0 or an older partner: the old rule, the dead mirror hidden at its release). The two opt-outs below act only
    // when lethal rounds are refused (enemy_hits_lethal=0; the default is 1 since 2026-12-06, the user's decision: then neither
    // changes anything). enemy_hits_lethal_stagger (default 0): her lethal round goes as a non-lethal stagger (attack 0x47, no
    // damage amount) instead of nothing. enemy_owned_lethal_guard (default 1): her lethal rounds on the enemies she owns are dropped
    // too (her world never makes a corpse of its own; run 20261206-101527-two-games-enemy-own-lethal-off). With lethal rounds
    // allowed her kill of one she owns is carried to the host as dead at its return (run 20261206-101234-two-games-enemy-own-lethal).
    // The launcher writes none of them.
    bool enemy_corpses = true;
    bool enemy_hits_lethal_stagger = false;
    bool enemy_owned_lethal_guard = true;
    // Round 45 (M11 G91 + G100; docs/enemy-sync.md 36): enemy_tie_keep (seconds 0..600, default 60): the owner of a MULE the partner
    // tied up (HIT kind 5, the outcome setter k 2) fills its restraint gauge to the maximum once (the game's own strand fill) and, for
    // a MULE type whose full gauge decays (the about-22 s untie), keeps it full that long; 0: the one fill only (the game's own decay
    // from then). enemy_carry (default 1): the host sends a knocked-out, asleep or tied MULE his Sam carries (CORPSE entries flagged
    // kCorpseDown, to a guest whose scene CAPS say kCap2EnemyCarry); her mirror of it is hidden while carried and shown at the drop;
    // her own pick-up of a host-owned mirror is refused (hidden, one native info-log line). Both need enemy_corpses. The launcher
    // writes neither.
    int enemy_tie_keep = 60;
    bool enemy_carry = true;
    // Round 45 (M11 G94 + G95; docs/enemy-sync.md 38): enemy_pause_keep_s (seconds 0..600, default 120): while the guest's game is
    // stopped (her pause menu, the cuff map, the system pause: the stop state on her poses, pose_wire.hpp kPoseStopped) the host
    // keeps her camps hers and holds her last place, for at most this long of one stop; 0: the old rules (a pause over 3 s could
    // hand a fight back). enemy_camp_alert (default 1): her world's camp alert on a camp the host owns (her CP's phase rising to
    // Caution or above while every member is a frozen mirror: her sensor poles or another sensing of her) is relayed to the host
    // (SCB1 type 15 ALERT, to a host whose scene CAPS say kCap2EnemyAlert); the host raises its members to at most Caution
    // (RisePhase). The launcher writes neither.
    int enemy_pause_keep_s = 120;
    bool enemy_camp_alert = true;
    // Round 17 (R2, the report "using a mule postbox or interacting with any inventory thing like the vehicle cargos makes all
    // knocked down mules revive for the guest until I close the cargo menu, then they fall again"; docs/enemy-sync.md 43
    // "The enemy menu keep"; enemy_rules.hpp MenuKeepNow / MenuHoldsGuestPlace / GuestMenuKeep / MenuSilenceFrom /
    // MenuBackstopKeeps). On the guest a knocked-down MULE is a frozen mirror posed lying from the host's frames, alive in her
    // world. A terminal, postbox, MULE post, locker, the cargo menu, the pause menu or the map puts that player's Sam to sleep:
    // in HIS menu his game removed her body after 1 s, his enemy sync stopped sending, and her mirrors were given back alive for
    // silence (they stood up until he closed it); in HER menu her enemy sync gave every mirror back at once ("no local Sam").
    //   enemy_menu_keep=1: (a) the host goes on sending SEN1 (SEP1 only while his world runs) from her live pose place (else
    //     her last body place) while either game is in a menu and 6 s after (erules::kMenuTailMs: her body comes back only after
    //     his Sam is up and her load; 20 s while her live poses arrive, erules::kMenuTailLiveMs), and her camps stay hers during
    //     her menu (the pause keep's rules; not its native notice); (b) the guest holds
    //     every frozen mirror as it is while her Sam sleeps in a menu, and a down mirror's silence counts from 6 s after her menu;
    //     (c) the guest's backstop: a down mirror's silence or host-hidden release waits while the host's menu is fresh or in its
    //     6 s tail (a v1.0.12 host). "A menu" is our Sam asleep in a terminal, the cargo menu, the pause menu or the map, or
    //     (the review) asleep in the world with no menu state named and no cutscene, load, private room or death
    //     (erules::ScreenSleep: which state a vehicle's cargo screen or a MULE postbox sets is unproven). The cap of one menu
    //     run (erules::MenuRunCapMs): a terminal / cargo menu / unnamed screen the larger of enemy_pause_keep_s and 600 s, the
    //     pause menu / map enemy_pause_keep_s; enemy_pause_keep_s=0 turns it off too. A load, a cutscene or a world change ends
    //     every keep. 0: the v1.0.12 releases.
    // Default 1 since hidden run r17 two-games-enemy-menu (the launcher's Local test ini, the defaults; see
    // docs/hidden-testing.md "r17: B3"), on the final DLL 20261219-124742-two-games-enemy-menu ("r17: review fixes"). The
    // launcher writes none of it.
    bool enemy_menu_keep = true;
    // Round 49 (r12-health, docs/enemy-sync.md "Round 49: shared MULE vitals"): enemy_vitals=0|1 (default 1 since hidden run
    // 20261211-205606-two-games-enemy-vitals passed: her owned MULE's stamina on the host's follower, kept through the forced
    // handover, the host's health 600 on her mirror, his KO on her mirror; on the defaults again in 20261211-210503): the game that runs an enemy (the host for his, the guest for the ones she owns) sends that MULE's health, stamina and
    // sleep gauge (SCB1 type 16 VITALS, on a change of 5 or more, at most 5 a second per enemy, every 2 s while below full) to a
    // partner whose CAPS3 say kCap3EnemyVitals; the other game writes them into its frozen copy's own DSMuleDamageComponent (the
    // fields the game's revive writes, byte-checked; never on a warrior's component; never to 0: a down stays the OUTCOME's), so a
    // camp handed over in either direction keeps its damage. The launcher writes none.
    bool enemy_vitals = true;
    // Enemy sync P2 (round 17, docs/enemy-sync.md 9; enemy_combat.hpp): her hits on the enemies the host owns, applied there with the
    // game's own damage path, and the outcomes (faint, sleep, restrained, dead) back on her mirrors. enemy_hits: default on with
    // enemy_sync (enemy_hits_set: the key was given; both games need it: SEH1 parts bit1). enemy_hit_owner: whose attack the host
    // applies (0 credit: the partner body, the player's attacker id stamped so the takedown counts as the host's; 1 body; 2 none;
    // 3 sam: the falloff from the host's place). enemy_hit_path: 0 direct (M1, the bullet's path), 1 query (M2, the attack sphere
    // query). enemy_hits_lethal: 1 (the default since 2026-12-06, the user's decision: she can kill every enemy) lets her lethal
    // rounds (the attack resource's damage > 0) through; the kill counts as the host's, in the host's save. 0: refused at the guest
    // by hers and at the host by the host's (HITRES `lethal`). enemy_hit_rate: the host's HITs a second per enemy (60 in all). The launcher writes none of these keys.
    bool enemy_hits = false;
    bool enemy_hits_set = false;
    int enemy_hit_owner = 0;
    int enemy_hit_path = 0;
    bool enemy_hits_lethal = true;
    // enemy_hits_lethal_section=1 (round 34 E; default 1 since two-games-section-enemy-ww1 passed with it on, run 20261128-224229): her lethal
    // rounds in a story section (WW1/WW2/WW3/Beach: erules::InSection), where the kill is mission content, not a takedown in the
    // host's open-world save: erules::LethalAllowed picks this key over enemy_hits_lethal when the local area is a section (the host
    // decides with its area, the guest refuses with hers: both in one)
    bool enemy_hits_lethal_section = true;
    int enemy_hit_rate = 30;
    // Enemy sync P1b (round 17, docs/enemy-sync.md 10; enemy_sync.hpp): ownership by proximity. An enemy near the guest and far
    // from the host is handed to her game (her copy unfrozen: it notices, targets and shoots at her Sam, takes her hits natively;
    // the host's copy becomes the frozen mirror) and goes back when she leaves, the host comes near, the link, the gate or a
    // world goes. enemy_owner (enemy_owner_set: the key was given): default off this round; both games need it (SEH1 parts
    // bit3). The launcher writes none.
    bool enemy_owner = false;
    bool enemy_owner_set = false;
    // P1c (round 21, docs/enemy-sync.md 13): enemy_owner hands over whole camps. enemy_owner_outcomes: her downs carried onto the
    // host's copy at a return (the outcome setter; 0: a camp with a member down on her side stays hers). enemy_follow_guard: the
    // host hides a frozen copy of hers that is unloaded or held there (no statues). enemy_attack_registry: MULE rounds with attack ids
    // above 0x18C (weapon 92's 0x191) replayed when this game's attack registry lists them (0: the old 0x18C cap).
    bool enemy_owner_outcomes = true;
    bool enemy_follow_guard = true;
    bool enemy_attack_registry = true;
    bool enemy_owner_hits = true;  // P1c: the host's hits on a frozen copy of one she owns relayed to her game (applied to hers)
    // Round 23 (docs/enemy-sync.md 14; cfgval::SetRestrainKey). enemy_restrain_relay: a tie-up (strand, bola) or knockout of a copy
    // of an enemy the other game owns is sent as HIT kind 5 and applied there with the outcome setter (k 2 restrained / k 0 faint)
    // instead of the old stun; both directions; both games need it (SEH1 parts bit 7). enemy_replay_flush: a shooter's queued shot
    // replays are dropped when its down outcome reaches this game. Both default on; the launcher writes neither.
    bool enemy_restrain_relay = true;
    bool enemy_replay_flush = true;
    // Round 23 B (docs/enemy-sync.md 14.8; cfgval::SetMirrorKey). enemy_mirror_hold_check: a mirror whose placement error is still
    // above 10 m after 3 teleports within 2 s is "not holding": given back, hidden and asleep here (never a statue), retried every
    // 5 s; its shots are still replayed from the owner's place. enemy_mirror_vehicle: the in-vehicle test (parent chain, else the
    // actor's ride fields +0xE20 / +0x3C0) every 1 s for every mirror and owned enemy, SEN1's kInVehicle bit, and a mirror whose
    // copy sits in a vehicle on either side given back to its own game. Both default on; the launcher writes neither.
    bool enemy_mirror_hold_check = true;
    bool enemy_mirror_vehicle = true;
    // Round 23 D (docs/enemy-sync.md 14.10; cfgval::SetTruckKey; vehicle_truck_rules.hpp), shared real vehicles only.
    // vehicle_mule_log: each truck in the vehicle pools is classified (a player truck; a MULE truck, empty or driven by a MULE
    // or a player) from its unit's rider (+0x158), its +0x19D bits and its entity's driver seat (+0x63C / +0x8B0); the driver,
    // seat and camp go to the snapshot / census logs and a change to "[vdrive] MULE truck ..." lines. vehicle_mule_hold: a
    // truck a non-player drives in either game, or any MULE truck no player drives, is left to each game: no PARK frames, no
    // parked teleport, no removal and no re-mirror by the shared vehicles. Both default on; the launcher writes neither.
    bool vehicle_mule_log = true;
    bool vehicle_mule_hold = true;
    // Round 28 P2 (docs/enemy-sync.md 14.20; truck_v3.hpp): vehicle_truck_probe=1 installs the truck controller probe (byte checks,
    // the read-only get-off counting detour at start-up) and allows the debug action truck_v3. Default 0; the launcher writes none.
    bool vehicle_truck_probe = false;
    // Round 28 T1 (docs/enemy-sync.md 14.21; vehicle_drive.cpp V3, enemy_sync seated mirrors): vehicle_mule_v3=1 sends/follows the host's MULE-driven trucks (both games must run it: the STV3 hello). Default 1 since round 29 (runs 20261127-120510 and the regressions); 0: each game's MULE trucks its own, as round 23 D. The launcher writes none.
    bool vehicle_mule_v3 = true;
    // Round 29 T2 (docs/enemy-sync.md 14.22; truck_v3.cpp STO1, enemy_sync seated mirrors): with vehicle_mule_v3=1 and V3 live, the host
    // sends the MULEs riding in its V3 trucks (SVM1 type 52) and the guest shows their mirrors sitting in her follower (posed, collision
    // off). Default 1; it does nothing while vehicle_mule_v3 is 0. 0: T1's hidden seated mirrors exactly. The launcher writes none.
    bool vehicle_mule_seat = true;
    // Round 23 E (docs/enemy-sync.md 14.11; cfgval::SetProbeKey). enemy_m2_probes: the debug action enemy_m2 (the M2 probes P1-P6:
    // the knowledge dump, the push levers, the perception reads, the raycast, the notice timing, the seated MULE's chain) is
    // allowed (the action itself stays hidden runs only), and her single takes get the read-only P2 window (D1-D8; armed by
    // itself at the take, round 26). On by default since round 26 (at the user's request); the launcher never writes it.
    bool enemy_m2_probes = true;
    // Round 28 P1 (docs/enemy-sync.md 17; cfgval::SetPhitKey): the enemy attack probe (enemy_phit.hpp; enemy_tgt 14): counting
    // detours on the attack sphere / capsule queries and the grab start, logs only ("[phit] ..."). Default off.
    bool enemy_phit_probe = false;
    // Round 28 E2 (docs/enemy-sync.md 20; cfgval::SetPartnerMeleeKey): the PHIT relay (enemy_phit.hpp): a host MULE's melee
    // strike that reaches her partner body is relayed and strikes her real Sam. 0 off, 1 the MULE's mirror as the attacker with
    // the game's amount (the one that works: run 20261127-033043, her health 1000 -> 988 from a baton swing), 2 no attacker with
    // the attack entry's amount (applies with no damage in our runs; use 1). Both games must run it (the guest's hello: an older or
    // key-off partner gets nothing). Default 1 since round 28; the launcher writes none. Only with enemy_sync in a two-game
    // session (else "[phit] relay off": no detours, no damage observer).
    int enemy_partner_melee = 1;
    // Round 28 E2: redirect bit 64 (enemy_target.cpp): the MULE melee state aimed at her body when its pick is her. Default off.
    bool enemy_melee_face = false;
    // Round 45 (M11 G93; docs/enemy-sync.md 37): with enemy_partner_melee on, the relay's more strikes: a MULE's push 0x15E, its
    // ElectricZone 0x17B and a paired grab at her partner body (relayed as a 'held' escape: the MULE's push 0x170 on her Sam; the
    // host's grab detour goes in for it). Sent only to a guest whose scene CAPS say kCap2EnemyMelee. Default 1; the launcher writes none.
    bool enemy_melee_more = true;
    // Round 45 (M11 G97): hit feedback on her mirrors: the host poses a MULE she hit in the last 5 s first (its own native hit
    // reaction reaches her mirror on his frames) and her game logs "[enemy] hit feedback played" per applied HITRES. Default 1.
    bool enemy_hit_feedback = true;
    // Issue #30 (docs/enemy-sync.md "Issue #30: her punches on a mirror"): the guest's drive keeps each frozen mirror's place 0.6 m
    // out of her Sam's body (erules::Separate), as a vanilla MULE yields to Sam's push (her push 0x15E on a mirror is dropped: the host
    // decides; a MULE has no physics capsule). Default 1 since its hidden run passed: two-games-enemy-melee-diag
    // 20261209-170716 (B, separation on: her Sam never inside a mirror's body, 69 pushes, largest 0.57 m; 4 HITs sent, 4 applied).
    // Review fix (2026-12-09): only a standing, conscious mirror (erules::SeparateApplies: never down, asleep, tied, dead or
    // sequence-held on the host); run 20261209-191511 PASS (245 pushes on standing MULEs). A knocked-out one: unit-tested only.
    bool enemy_mirror_separate = true;
    // Round 25 (docs/enemy-sync.md 14.18; cfgval::SetTakeKey). The single-take levers, never written by the launcher, ON by default
    // since round 26 (docs/enemy-sync.md 14.19, at the user's request: none fixed the problems; K1 / F1 / C1 break stealth), each
    // off with =0: enemy_take_know (K1: her game forces a player visual of her Sam into a MULE she takes alone; 1 once, 2 then 2 Hz
    // for enemy_take_know_secs), enemy_take_camp (C1: her camp forced to 5 before the take; 1 when it was >= 4, 2 always),
    // enemy_ticket_return (T1: attack tickets held by her frozen copies returned), enemy_single_hold_vehicle (V1: the camp's
    // in-vehicle mirror release waits while a member of it is hers as a single take), enemy_single_rule (R1: the host's single takes follow RULE-W /
    // RULE-B). K1 / C1 / T1 write game state, in real games too since round 26, at a take of one MULE alone only.
    int enemy_take_know = 2;
    double enemy_take_know_secs = 3.0;
    int enemy_take_camp = 1;
    bool enemy_ticket_return = true;
    bool enemy_single_hold_vehicle = true;
    bool enemy_single_rule = true;
    // Round 25 e: enemy_take_role (R2: her taken MULE's camp role 1 reads 0 while it is hers), enemy_take_face (F1: her taken MULE
    // turned in place to face her Sam at the take). Both write game state; on by default since round 26 (real games too).
    bool enemy_take_role = true;
    bool enemy_take_face = true;
    // Round 27 M2 / M3 / M4 (docs/enemy-sync.md 16; cfgval::SetTargetKey, TargetDefaults), never written by the launcher. Round
    // 27 M4: on by default with enemy_hits (the destroy guard closed the body-destroy gap); a key given always wins (the *_set
    // flags). enemy_partner_stim (default 1 with enemy_hits): the partner body carries a visual stimulus made with our Sam's own
    // resource (enemy_target.cpp; the host only, only while the destroy guard is in), its visibility from the partner's SPV1
    // (enemy_partner_vis), only while a realized human enemy is within enemy_partner_stim_radius m.
    // enemy_target_pick (default 71 = 1 + 2 + 4 + 64 with enemy_hits; bits: 1 reorder, 2 MULE-only perceivers, 4 classifier flag
    // fix, 8 her hits force a visual, 16 line-of-sight keep, 32 her record from ours (needs 1 and 16), 64 take first),
    // enemy_target_redirect (default 35 = 1 + 2 + 32 with enemy_hits; bits: 1 CanShoot's point, 2 turn / range check, 4 approach,
    // 16 vehicle chase, 32 shoot actor; 8 deferred),
    // enemy_target_fresh_ms (500..3000).
    // The int values below are the "not given" placeholders: config.cpp applies TargetDefaults after the parse.
    int enemy_partner_stim = 0;
    bool enemy_partner_vis = true;
    double enemy_partner_stim_radius = 300.0;
    int enemy_target_pick = 0;
    int enemy_target_redirect = 0;
    int enemy_target_fresh_ms = 1500;
    bool enemy_partner_stim_set = false, enemy_target_pick_set = false, enemy_target_redirect_set = false;
    // Round 23 C (docs/enemy-sync.md 14.9; cfgval::SetDownKey, DownRadius). enemy_down_hold: while the other player is down (death or
    // KnotSpace, from its SEH1 beacon; never a faint), the copies of that game's fights here are held frozen in their last pose (or
    // hidden if never posed; a down one far away hidden), never given back alive, no new mirror, no ownership change, until that
    // player is back or the world / link resets. enemy_down_hold_radius: m from our player for "near". Default on, 120 m; the
    // launcher writes neither.
    bool enemy_down_hold = true;
    double enemy_down_hold_radius = 120.0;
    // The partner's vehicle copy hidden while the watcher's own vehicle of the same kind stands in the same place (two of
    // the same vehicle in one spot; docs/real-partner-body.md section 22). Default on; 0: the copy is always shown.
    bool vehicle_overlap_hide = true;
    // vehicle_look: the partner's vehicle copy wears the partner vehicle's paint and variations (gold / silver / broken /
    // ride type), its wear (rust), lamps and battery gauge (the solid trike and truck copies only; docs/real-partner-body.md
    // sections 22.7, 22.12) and carries its cargo as case props (every copy, the holograms too). Default on; 0: none of it
    // is read, sent or applied (the copies' own look, no cargo). vehicle_packs: its battery / defense packs (solid copies
    // only; default on; 0: not read, sent or shown).
    bool vehicle_look = true;
    bool vehicle_packs = true;
    bool pose_hook = false;           // install the pose hook even without partner_body=real (debug spawns)

    // Debug
    bool verbose = false;
    bool debug_menu = true;            // in-game ImGui debug menu (D3D12 overlay)
    std::uint32_t debug_menu_vk = 0x78;  // virtual-key that toggles it (default VK_F9)
    // dev_tools=1: the debug menu's Dev tools page and the dev_* debug actions (dev_tools.hpp; the launcher's Debug page
    // "Dev tools"). Tools that change what a save keeps run only on a sandboxed save (dev_rules.hpp). Hidden runs have them on.
    bool dev_tools = false;
    // story_lab=1 (round 32; default 0): the story jump tools' lab tier outside hidden runs (story_order 2 complete, 4 fail;
    // story_rules.hpp DecideJump). Still a sandboxed save only.
    bool story_lab = false;
    // story_movie=1 (round 32; default 0): the story_movie tool. Off: its play request hung the game's main thread, and the
    // game crashed at exit (run 20261128-121454-story-movie); refused with that reason until it is fixed.
    bool story_movie = false;
    // odradek_probe=1 (round 28 P4; default 0): the Odradek probe (odradek_sync.hpp): the FUN_14282B530 detour, the "[odra]" lines,
    // the debug actions odra / odra_replay (scan and replay in hidden runs or with dev_tools only)
    bool odradek_probe = false;
    // boss_probe=1 (round 34 P0a; default 0; an effect only with dev_tools=1 or in a hidden run): the boss probe (boss_probe.hpp):
    // read-only, pass-through detours on the damage amount 0x14298C710 and stun 0x14298C3D0 (each call site logged once, a 10 s
    // summary per site), the boss vitals at 1 Hz within 300 m and the DSGameState boss bits on change ("[boss]" lines)
    bool boss_probe = false;
    // boss_probe_zero_amount=1 (round 35 puppet probe 1; default 0; the launcher writes none): hidden runs only, role solo or host,
    // with boss_probe=1 only (bpup::ZeroGateRefusal; else one "[boss] boss_probe_zero_amount=1 ignored" line). The boss probe's
    // amount detour returns 0 for a Higgs round's damage on our Sam (his attacker id or entity, else his attack 0x58 while the census has a
    // Higgs, at Sam's receiver site 0x14271C0A1), so a test fight runs past the ~16 s he needs to kill an idle Sam
    bool boss_probe_zero_amount = false;
    // boss_watch=1 (round 34 H; default 1): the boss / section enemy watchdog (boss_watch.hpp): 1 Hz on the game thread, both games,
    // the verdicts B1..B5 ("[enemy] boss watch: ..." lines; suppressed in a cutscene and its 2 s tail). boss_fallback=1 (default 1):
    // let it act: F1 release a statue mirror, F2 that boss / id local, F3 enemy sync off for the section with a banner (until the
    // next section edge). boss_fallback=0 keeps the verdicts and F1 only
    bool boss_watch = true;
    bool boss_fallback = true;
    // odradek_gear=1 (round 28 O1; default 1 since round 29, runs 20261127-080823 / -081130 two-games-odradek-pose PASS and seen on both
    // screens; the launcher writes none): the partner's Odradek on the partner body (partner_gear.cpp, gear_odra.hpp): ours sent as
    // two STC1 odradek items while the partner's frames carry kGearOdraCap, the partner's drawn as cinematic props (never a DSOdradek copy)
    bool odradek_gear = true;
    // head_cover=0|1 (2026-12-08, docs/real-partner-body.md section 48; default 1 since its hidden run passed: real-body-tour-new
    // run 20261209-092405, C1-C3: hidden, shown again with gear 41 0, hidden again, on the host and the guest): on a character
    // whose own mesh covers its head (body_fit.hpp `cover`: the porter's visor helmet, helmets, masks, hoods), Sam's cap and glasses
    // are hidden on both screens: the sender never sends a covered head item, the self view hides Sam's real accessory entities
    // with the boots' byte-checked entity hide (partner_gear.cpp HeadCoverTick). `gear 41 <0/1/2>`.
    bool head_cover = true;
    // hood_suit_only=0|1 (GitHub #34, docs/real-partner-body.md section 50; default 1 since its hidden run passed: two-games-hood-suit
    // runs 20261209-225204 (by ini) and 20261209-230442 (on the default), the launcher's Local test files, host Fragile in her
    // porter suit, guest Mama): 1: Sam's raised rain hood (the exo carrier's hood, section 37) is drawn only on a body that wears
    // a porter suit (body_fit.hpp kPorterSuitIds: Sam's suits, the porters in the suit, Fragile's porter suit, Higgs' porter
    // disguise), on both screens; every other body keeps the rest of Sam's gear (glasses, hats, backpack, cargo) and wears his
    // hat in the rain (body_fit.hpp HatInRain). 0: the hood on every body (v1.0.6). `gear 42 <0/1/2>`.
    bool hood_suit_only = true;
    // odradek_pose=1 (round 29 O2; default 1; an effect only while odradek_gear=1): the Odradek animates on the other screen
    // (partner_gear.cpp, odra_pose_rules.hpp): our arm and body poses sent as STK1 kGearPoseOdra frames while the partner's
    // frames carry kGearOdraPoseCap, the partner's played on its props (docs/real-partner-body.md section 12.10)
    bool odradek_pose = true;
    // odradek_scan_sync=0|1 (round 28 O3; default 1 since run 20261127-025035, two-games-odradek-scan PASS; the launcher writes
    // none): the partner's Odradek scan shown here and ours sent (odradek_sync.hpp; SOD1 on channel 6, HELLO caps 0x01; nothing is
    // sent or shown unless the partner's HELLO has the bit, so an older or key-off partner gets nothing). Two-game sessions only
    // (solo / echo: off, no detour unless odradek_probe). The HELLO waits for the partner's SEH1 beacon, which goes also with
    // shots_sync=0 (shot_sync.cpp g_beacon_want).
    bool odradek_scan_sync = true;
    // Round 50 (r14, Discord "Guest's Odradek scan is not functional"): odradek_scan_watch=1: log lines about this game's OWN scan
    // (odradek_sync.cpp, read only; needs the detour, i.e. odradek_scan_sync or odradek_probe): "[odra] own scan started (native)",
    // its pulse, a stall, the marks (state 5) shown / ended, a partner scan started over our own marks, and the R1 probe: an RB press
    // on an XInput pad (read before any masking) with no scan within 700 ms logs the native trigger's gates once per 10 s
    // ("[odra] R1 pressed, no scan: ..."); skipped while carried as a passenger. Log only. Default 1 since runs
    // 20261213-192611-two-games-odradek-guest-r1 (Fragile, self view) and 20261213-192755-two-games-odradek-guest-r1-sam PASS: the
    // guest's real pad RB scanned 3 of 3 times in each, sent and shown on the host (no cause of the report found in a hidden run).
    bool odradek_scan_watch = true;
    // dev_give=0|1 (default 1; round 22): the Dev tools page's Give buttons and dev_give (dev_tools.cpp, give_rules.hpp): the game's
    // own CreateAndAddBaggageToPlayer gives Sam weapons, tools and equipment (sandboxed saves only, like dev_items).
    // dev_give_max_kg (1..200, default 30): the weight one press may add; dev_give_per_frame (1..16, default 4): requests a tick.
    bool dev_give = true;
    double dev_give_max_kg = 30.0;
    int dev_give_per_frame = 4;
    // dev_give_slot (0..31, default 1: Sam's own inventory): the u8 passed to CreateAndAddBaggageToPlayer (give_rules.hpp Slot:
    // the destination kind; 0 leaves the baggages unheld at the world origin).
    int dev_give_slot = 1;
    bool one_shot = false;           // consumed on load (renamed to session.last.ini)
    // Round 49 (M15 G132): every key=value line of session.ini in file order, for the session header at the top of the log
    // (dllmain; logged through logrules::PackIniLines, secrets and the name masked). Never logged raw.
    std::vector<std::pair<std::string, std::string>> ini_keys;
    // name=<text>: the name shown above this player's head on the partner's screen (name tags);
    // "" = the Steam persona name. Sent over the link (STN1), never logged in full.
    std::string player_name;
    // name_tags=0|1 (default 1): show the partner's name above their head (overlay) and send our
    // own (STN1). 0: neither (the partner then shows "Host" / "Guest" for us).
    bool name_tags = true;
    // partner_collision=0|1 (default 1): the local player cannot walk through the partner's real body
    // (the game's own character capsule on that body; docs/real-partner-body.md section 11).
    // partner_collision_layer=10|9|25 (default 10 "Humanoid blocker"; 9 = the game's "AI or Remote
    // Player" layer, which bullets and cargo hit too; 25 "vs Humanoids" did not block reliably). Test setting.
    // partner_collision_height=<m> (default 4.0; 0 = Sam's own 1.65 m): the capsule's standing height. Taller
    // than Sam can climb or reach with a jump-grab (2.6 m was still grabbed), so the partner cannot be climbed
    // (section 11.5).
    bool partner_collision = true;
    int partner_collision_layer = 10;
    float partner_collision_height = 4.0f;
    // name_tag_font=game|default (default game): name tags use the game's own menu font ("EX PS Medium
    // Neon", the "Map/Information" header), read at run time from the installed game's archives into
    // memory only (never written or shipped); default = the overlay's Segoe UI.
    bool name_tag_game_font = true;
    // partner_gear=0|1 (default 1): the partner's real body (and the self view's body) carries the
    // player's backpack, Odradek, BB pod and cargo (docs/real-partner-body.md section 12), and our
    // own gear layout is sent (STC1). 0: nothing is read, sent or spawned.
    bool partner_gear = true;
    // smooth_pose=0|1 (default 1; docs/real-partner-body.md section 3.5): the partner's and the self
    // view's bodies (and their gear props) get a fresh pose every presented frame above 60 fps: 240 Hz
    // model updates, interpolation inside the body's own update, capture-time stamps on STJ1. 0 = the
    // v0.7 behaviour (bodies updated at the game's 59.94 Hz for cutscene actors).
    bool smooth_pose = true;
    // audio_probe=0|1 (default 0; docs/audio-research.md section 9, Phase 0): logging-only probes on Sam's voice path
    // (voice queue, talk handler, animation sound events) and on the exported Wwise API (PostEvent, RegisterGameObj,
    // SetSwitch, SetRTPCValue, SetPosition, StopPlayingID per game object). Changes nothing the game does.
    bool audio_probe = false;
    // bt_probe=0|1|2 (default 0; round 28 P3, bt_sync.hpp; docs/enemy-sync.md section 18): the BT field census, read only and
    // logging only. 1 = a "[bt]" census line once a second from the first tick in a world; 2 = also one full dump when gazers first
    // appear. 0: nothing runs unless the debug action "Bt probe" asks (allowed in hidden runs, or with this key != 0).
    int bt_probe = 0;
    // bt_sync=0|1|2 (default 2 since run 20261127-032816, two-games-bt-field PASS; the launcher writes none; round 28 lane B1,
    // bt_sync.hpp; docs/enemy-sync.md section 21): the BT field sync over BTS1
    // (channel 6). 1 = FIELD compare, NOTICED (this game's gazers sensing this player, told to the partner) and VOID notices
    // (a pass-through detour on the voidout, installed at start-up); 2 = also the host's ResetAllGazers applied on the guest,
    // only on a sandboxed save (a host-save guest, a test save, a hidden run: never her own real save with host_save=0) and
    // refused in a menu / cutscene / scripted scene, while Sam is asleep or in a BT encounter (the hunter area).
    // Only in a two-game session and only once the partner's build says hello (its bt_sync != 0: an older or key-off partner gets
    // nothing).
    int bt_sync = 2;
    // bt_trouble=0|1 (default 1; round 30 BT S1, bt_sync.hpp; docs/enemy-sync.md section 24): with bt_sync, this game's BT
    // trouble (the hunter area, a gazer catching Sam, a catcher and its health) and its sensing gazers are told to the partner
    // (TROUBLE / GZST); nothing in the partner's world changes.
    bool bt_trouble = true;
    // bt_markers=0|1 (default 0 since round 40; round 30 BT S1): 1 draws the partner's BT trouble in this game's world through the
    // overlay: a small diamond over the gazer that senses them, a tar ring around them while they are hunted, a catcher's
    // health bar (custom world-space UI: off by the user's rule, native UI only). 0: those events are one line each in the
    // game's own info log instead (bt_sync's Toast: at most one per 8 s; a catcher fight once, without its health).
    bool bt_markers = false;
    // bt_kill=0|1|2 (default 2; round 30 BT S2, bt_world.hpp; docs/enemy-sync.md section 24): gazers a player kills end in both
    // worlds. 1 = this game's kills are told to the partner (KILL); 2 = also the partner's kills applied here (the gazer update's
    // own rain-gone kill, no stats), only under the apply rules (a guest on a sandboxed save; the host only from a host-save guest
    // with the same records) and never in a load, menu, cutscene, with Sam carried, or within 15 m of this game's player.
    int bt_kill = 2;
    // bt_hp=0|1 (default 1 since hidden run 20261211-205812-two-games-bt-hp passed: a hurt gazer lowered on the other game in both
    // directions and kept there; on the defaults again in 20261211-210653; round 49, r12-health, docs/enemy-sync.md "Round 49: gazer health"): a gazer that loses at least 2 %
    // of its health here without dying (+0x180, a 5 Hz scan of the census's locators) is told to the partner (BTS1 type 19 BTHP, to
    // a partner whose CAPS3 say kCap3BtHealth); the partner lowers its own copy of that gazer to the same health under bt_kill's apply
    // rules (a sandboxed guest; the host only from a sandboxed guest with the same BT records), never raises it, never to 0 (a death
    // stays KILL's). Needs bt_sync and bt_kill 2.
    int bt_hp = 1;
    // Round 20 ("BTs health isnt synced between players"; docs/enemy-sync.md "Round 20: both players' damage"):
    // bt_damage=0|1 (default 1 since run 20261221-231631-two-games-bt-damage): the damage each player does to a gazer is
    //   counted in both games (BTS1 type 20 BTDM: a total per player, to a partner whose CAPS3 say kCap3BtDamage; no BTHP then). bt_hp's
    //   "the lower health wins" counted two hits at the same moment once, and a copy that was fresh after a load never came down. When
    //   the two players' damage together ends it, it dies in both games. Needs bt_hp and bt_kill 2. 0, or an older partner: BTHP.
    // bt_kill_near=0|1 (default 1 since run 20261221-231631-two-games-bt-damage): the partner's kill of a gazer counts here at once
    //   also within 15 m of this game's player (needs bt_kill_look=1: the death is then seen as one). 0: held until it is 15 m away, for at
    //   most 60 s, then dropped (the BT the partner killed went on beside you).
    int bt_damage = 1;
    int bt_kill_near = 1;
    // Round 31 BT (bt_rules.hpp; each 0 = off; a malformed / negative value 0, a larger one the key's most):
    // bt_weather=0|1|2 (default 2): 1 = the host's forecast schedule sent and compared only (WXROW / WXBEAT); 2 = also applied on a
    //   sandboxed guest (never on a real-save guest, never in a load or EmergencyStop; restored when a rule stops holding).
    // bt_rain=0|1 (default 1): the partner's BT areas raise local timefall spots here (a real-save guest sees them, never feels them).
    // bt_tar=0|1|2 (default 1): the partner's hunt (HUNT) felt here as tar near this game's player; 2 also the deeper pull.
    // bt_gazer_mirror=0|1 (default 1): a gazer the partner senses, mirrored here when this game's player is far enough from it.
    // bt_void=0|1|2 (default 1): the partner's voidout blast seen here (VOID2); 2 also the crater record on a sandboxed guest.
    // bt_void_flash_m (default 150, 0..5000): the distance a voidout's flash stays full; it fades out over the next 450 m.
    // bt_catcher=0|1 (default 1): catcher spawn / defeat / annihilate edges sent (CATCH). bt_crystals=0|1 (default 0): a catcher's
    //   crystals given to the partner (REWARD; never on a real-save guest). bt_respawn=0|1 (default 1): the host's respawn told to a
    //   sandboxed guest (RESPAWN). bt_sky=0|1 (default 0): the tarred sky with the partner's catcher. bt_kill_look=0|1 (default 1).
    int bt_weather = 2;
    int bt_rain = 1;
    // Round 40 (M6 G55): bt_rain_cargo=0|1 (default 1): a partner's rain spot here may wear this game's carried cargo (it is real
    // timefall where it falls). 0: a spot is held while this game's Sam is within its radius + 110 m (or his distance is unknown),
    // with the short 3 s life, so no mirrored timefall reaches him or what he carries; it rains round the partner only.
    int bt_rain_cargo = 1;
    int bt_tar = 1;
    int bt_gazer_mirror = 1;
    int bt_void = 1;
    int bt_void_flash_m = 150;
    int bt_catcher = 1;
    int bt_crystals = 0;
    int bt_respawn = 1;
    int bt_sky = 0;
    int bt_kill_look = 1;
    // Round 46 (M12 G103 / G104, bt_sense.hpp; docs/coop-session.md "BTs that sense the partner"; needs bt_sync):
    // bt_sense=0|1 (default 1): this game's gazers sense the partner's body (the game's near rule on her place; its realized copy
    //   reacts through bt_mirror, FOUND / catch dropped), the host sends HGZ (his gazers near her) to the guest, who shows the ones her
    //   world lacks; one info-log line each.
    // bt_sense_marker=0|1 (default 1): a host_save=1 guest also gets ONE of her game's own user markers on the nearest host-only gazer
    //   (never the host, never a real-save guest: user markers are saved with the world).
    int bt_sense = 1;
    int bt_sense_marker = 1;
    // Round 47 (M13 D3, the user's decision (b) of 2026-12-06; bt_sense.hpp; docs/coop-session.md "A real hunt from her body"):
    // bt_sense_hunt=0|1 (default 1; 0 is the opt-out): on the host, a gazer of his world that senses the guest's body (bt_sense's
    //   rule) 5 s in a row, or whose own FOUND the mirror dropped, starts a REAL hunt in his world through the game's own hunt start
    //   FUN_1429B8D60 at her body's place: once per sensing episode, at most one per 60 s, never with a hunt up there, in a load, a
    //   section / nightmare / boss fight, while she is down, loading or in another area, nor for a real-save guest. Her world feels
    //   it through HUNT / bt_tar. The launcher writes none.
    int bt_sense_hunt = 1;
    // Round 48 (the M13 D3 carry-over; docs/coop-session.md "A real hunt from her body"): bt_sense_hunt_hold=0|1 (default 1; 0 is the
    //   opt-out): the host keeps a hunt he started from her body going while her body is within its crowd's reach, by writing the
    //   crowd's own "no actor" id (0x1FFFFF) over the player id the game gave it as its target (bt_sense_rules.hpp HoldStep); the
    //   player id goes back when she leaves, is down, stale, in another area, after 2 min, on a link drop. 0: round 47's start only
    //   (the game ends it at once when his Sam is outside its radius). The launcher writes none.
    int bt_sense_hunt_hold = 1;
    // Round 48 (M14 G115, bt_clock.hpp; docs/coop-session.md "The host's clock of day"; needs bt_sync): time_sync=0|1 (default 1; 0 is
    //   the opt-out): the host sends his clock of day (WXCLK, with the WX beat: every 5 s and at once when it jumps) to a guest whose
    //   CAPS say kCap2Time; a sandboxed guest (host_save=1) follows it when more than 2 game minutes off, outside cutscenes, menus and
    //   loads, in the same area (a guest on her own real save: compared and logged only). On the guest the F9 time rows are off while
    //   it is on (player_tab_rules.hpp). The launcher writes none.
    int time_sync = 1;
    // Round 46 (M12 G105, bt_catlink.hpp; docs/coop-session.md "Catcher fights after a capture"; needs bt_sync and bt_catcher):
    // catcher_link=0|1 (default 1 since 2026-12-06, the user's decision; 0 is the opt-out): an open-world catcher fight shared by
    //   LIFE. The host applies the guest's relayed (measured) hits on his catcher (never below 1 with boss_hits_lethal=0; with
    //   boss_hits_lethal=1, the default, a hit that ends it leaves it at 0.01 and the game's own hematic hit finishes it: round 47
    //   M13 D2); a host_save=1 guest pairs her catchers with his by class and place, her paired catcher's life follows his, her hits
    //   on it are measured and relayed, and it retreats when his is gone. Both games need it (the scene CAPS bit kCap2CatcherLink).
    //   The types it takes by default are catcher_link_types' (the Quad and the Octopus, which two-game runs prove); the Titan stays opt-in.
    int catcher_link = 1;
    // Round 47 (M13 G106 / G107, bt_catlink.hpp / bt_catpuppet.hpp; docs/coop-session.md "Catcher fights after a capture"):
    // catcher_link_types=octopus,quad (default since round 20 of the releases; before, the Quad only): the catcher types the link pairs
    //   and the one-sided puppet draws (octopus, quad, whale, ghost, titan; "all"; "none"). The Titan is never paired (its life is its
    //   own); round 47 (M13 G108): "titan" turns on the Titan link: the host takes her relayed hits on his Titan's own life (never across
    //   its current phase; scene CAPS kCap2TitanLink) and her screen draws his Titan's puppet (not in the default: no two-game Titan run
    //   has passed). The Whale and the ghost catcher have no cutscene body (no puppet). A bit mask by the record type + 1
    //   (btrules::catlink::TypeBit; 0x2 = octopus, 0x4 = quad). The Octopus: its pair, her real hits on his (9.5 of 100 each) and his
    //   end passed in 20261221-192213-two-games-octopus-link; paired only with a host that says kCap3OctopusLink (an older one refuses
    //   her hits on it by type). Its end in her world and the default: 20261221-232822-two-games-octopus-link. The Whale and the ghost catcher: no run (no seed
    //   reaches one).
    // catcher_puppet=0|1|2 (default 1; 2: an Octopus body too, never seen in a run; only with catcher_link=1 on a host_save=1 guest): his catcher that her world lacks is drawn on her
    //   screen as the catcher's own cutscene body (collision off, no AI, placed at his catcher from CATCH, facing her Sam).
    std::uint32_t catcher_link_types = 0x6;
    // catcher_end=0|1 (default 1; round 20 of the releases; only with catcher_link=1, the guest on a host_save=1 sandbox): her paired
    //   catcher ends when his does. Before, her copy stood on at 1 % after his was beaten and killed her once its time was up. When his CATCH reads exactly 0 % for 0.5 s, or his DEFEAT came, her copy leaves the link, goes to 0.01 life and takes one
    //   real hematic hit through the game's own damage path (no owner, no credit), so the game runs its death; after three hits
    //   without an end it retreats, as before. Never on a real save, never in the host's game. 20261221-232822-two-games-octopus-link
    //   and 20261221-233034-two-games-catcher-finish, both on the launcher ini.
    int catcher_end = 1;
    int catcher_puppet = 1;
    // bt_test_real_save=0|1 (default 0; round 31; a guest in a hidden run only, else ignored): this guest counts as on her own
    // real save (host_save=0) for the BT sync and its feature modules (no RESET, kill, forecast, crater, respawn or tar applied;
    // the hello without kCapResetApply). The gates' host_save=0 legs use it: a hidden run always redirects the saves.
    bool bt_test_real_save = false;
    // self_voice=auto|sam|mute (docs/audio-research.md section 9, Phase 1; self_voice.cpp): Sam's own voice (spoken
    // lines, grunts, efforts, breathing) on THIS player's game. auto = muted when this player's character
    // (my_character, host or guest) is not Sam, and the cargo menu's figure while it shows that character;
    // sam = as the game plays it; mute = always muted. Absent (or not understood) = sam: nothing is hooked. The
    // launcher writes auto (Debug option, default on) or sam.
    selfvoice::Mode self_voice = selfvoice::Mode::sam;
    // voice_sync=0|1 (default 0; docs/audio-research.md section 15, Phase 2; partner_voice.cpp): each player hears
    // the other's voice. The local player's talks (Sam's lines, grunts, efforts, breathing) go out as STS1 on the
    // link's reliable channel (a player who is not Sam sends only "muted" frames: never Sam's lines), and the
    // partner's are played with the game's DSTalkComponent::PlaySentence on an invisible talking entity (the echo
    // resource, as partner_voice=1 spawns it) kept at the partner body's head. 0: nothing is hooked, sent or played
    // for it (self_voice still mutes).
    bool voice_sync = false;
    // voice_subtitles=0|1 (default 0; the launcher writes 1 by default since round 48): with voice_sync, the game may show the
    // partner's lines as subtitles; 0 drops the subtitle of a line the partner voice just played (the subtitle hook,
    // byte-checked), 1 shows it in the game's own subtitles with the partner's name before it ("<name>: ...", round 48 M14 G124;
    // the game's own subtitle option still decides whether subtitles show at all).
    bool voice_subtitles = false;
    // sound_sync=0|1 (default 0; docs/audio-research.md section 16, Phase 3; partner_sound.cpp): each player hears the
    // other's footsteps, foley, cargo and weapon sounds. The Wwise events posted on the local player's own game objects
    // (the SoundComponents of the player and his child entities: animation foley, weapons, gear, cargo) go out as STA1 in
    // the pose datagram, with their RTPC values; the partner's are posted on game objects of our own kept at the partner
    // body's joints, at the pose play time. 0: nothing is hooked, sent or posted for it.
    bool sound_sync = false;
    // sound_steps=0|1 (default 1; with sound_sync): footsteps and the movement layer, which the game plays from material
    // effect emitters with no owner, are taken as the local player's by position (within 1 m of his root or 0.5 m of a
    // foot; experimental: another walker that close is mistaken for him). 0: only the sounds tied to the player exactly.
    bool sound_steps = true;
    // partner_volume=0..100 (default 100; with sound_sync; Phase 4): the partner's footsteps, foley and weapon sounds at this
    // percent of their normal volume (SetGameObjectOutputBusVolume on the receiver's own Wwise objects); 0 posts nothing.
    // The partner's voice is not affected. Out of range: clamped.
    int partner_volume = 100;
    // vehicle_sound=0|1 (default 1; with sound_sync and vehicle_sync; docs/real-partner-body.md section 22.9): the engine,
    // road noise and other sounds of the vehicle the partner rides (its own SoundComponent's Wwise events, with their
    // RTPCs: rpm, speed, throttle, boost...) are posted at the partner's vehicle copy, at partner_volume. 0: only the
    // player's own sounds are sent and posted (the v0.12 behaviour).
    bool vehicle_sound = true;


    // Local two-instance test (docs/sandbox-and-local-test.md): local_input=host|host_pad|guest.
    // Read here for the overlay's input split; the sandbox keys (sandbox_saves, sandbox_foreign_saves,
    // appdir_settings, second_instance) are read by automation.cpp in DllMain.
    std::string local_input;           // "" = a normal game
    std::string sandbox_saves;         // the test-save sandbox this game runs on ("" = the real saves)
    // host_save=1 (docs/coop-session.md, M1): the host-held save session. Host: plays on its own saves and offers them to
    // the guest (read only). Guest: never has a save of its own; it loads the host's save the link brings. 0: each player on
    // their own save (the old mode; a guest still only on a redirect: the local test's old mode, hidden runs).
    // Absent: off for the host (and every other role), ON for role=guest (round 33: the guest never has a save;
    // sandbox::EffectiveHostSave). DllMain refuses any role=guest without a confirmed save redirect, whatever host_save says
    // (sandbox.hpp Mode::refuse_host_save).
    bool host_save = false;
    bool host_save_set = false;        // the key was in session.ini
    // guest_save_refuse=0|1 (default 1; round 33, docs/coop-session.md "The guest never has a save"): on a host-held save
    // guest (role=guest, host_save=1) the game's own save requests (manual, auto, quick) are refused by the game's own
    // no-save rule (save_guard.cpp, the reasons query's bit 0x40, as in the flashbacks): the guest's saves would only land
    // in its dummy folder. The co-op session's own loads and checkpoint file writes are not game saves and still run. 0:
    // the game saves into the dummy folder as before (hidden tests that make a guest save on purpose).
    bool guest_save_refuse = true;
    // guest_stats=0|1 (M1 G03, steam_stats.cpp; default 1 until decided): on a host-held save guest (role=guest, host_save=1)
    // the game's ISteamUserStats012 SetAchievement / SetStat / IndicateAchievementProgress / StoreStats are logged; 1 passes
    // them to Steam (her account), 0 blocks them (returns true without calling Steam). Hidden runs (automation=1) always block.
    bool guest_stats = true;
    // coop_test_build=<text> (hidden tests only, the version scenario): this game reports that game build instead of its
    // own in the co-op save session's version check. Ignored outside a hidden run (automation=1).
    std::string coop_test_build;
    // coop_test_title_off=1 (hidden tests only): the guest's title in the game's own menu is not installed, as if its byte
    // checks failed: the full-screen waiting panel fallback with its one-line reason. Ignored outside a hidden run.
    bool coop_test_title_off = false;
    // guest_skip_logos (default 1): the guest of a host-held save session skips the game's four boot logos by the splash
    // page's own skip-all path (title_wait.cpp), so its waiting title is up ~12 s sooner. 0: the logos play as always.
    bool guest_skip_logos = true;
    // guest_title_early (GitHub issue #35; default 1 since run 20261209-223100-two-games-guest-title-early PASS): the guest's
    // title shows the waiting state (NEW GAME's label "Connecting to the host...", every item but EXIT GAME hidden, CONTINUE / NEW GAME / LOAD GAME presses
    // ignored) from coop::Install on, so the title page's very first update is already the guest's menu. 0: only from the coop
    // tick's first BuildView, which comes when the mod's other installs are done (~6 s after the guest's title page is up on the
    // launcher's Local test files): the game's own New Game / Continue / Load / Options items showed meanwhile.
    bool guest_title_early = true;
    unsigned frame_cap = 0;            // frame_cap=<15..240>: at most this many frames per second (0 = off)
    std::string local_window;          // local_window=left|right: the game window takes that half of the monitor
    // mouse_lock=1 (the launcher's Local test, Debug page "Lock the mouse to the focused game window"): the cursor stays
    // inside the client area of the game window that is in front; F10 (F11 when the menu key is F10) switches to the
    // other game's window, Alt+Tab leaves (overlay/mouse_lock.hpp). Absent / 0: the game's own cursor handling only.
    bool mouse_lock = false;
    // test_net_latency_ms / test_net_jitter_ms / test_net_loss_permille / test_net_burst (hidden tests only, the UDP link):
    // this game's datagrams leave late (latency + uniform jitter) and some are lost (per mille; burst > 0: Gilbert-Elliott
    // bursts of that mean length), through the transport's lab impairment (udp_transport.hpp). Both games set: the round
    // trip is twice the latency plus the jitter. Ignored outside a hidden run (automation=1) and on the Steam transport.
    unsigned test_net_latency_ms = 0, test_net_jitter_ms = 0, test_net_loss_permille = 0, test_net_burst = 0;

    // ---- Round 34 F / G: boss sync and the boss buff (boss_sync.hpp, boss_buff.hpp; docs/enemy-sync.md "Bosses (round 34)")
    // boss_sync=1 (default 1; read only): the 1 Hz Cliff / Higgs census on both games, the BST1 status both ways (channel 6), the
    // mode per boss (shared / host_only / local / none) and the guest's banner of the host's boss health. 0: none of it (and the
    // buff, which needs the modes, scales nothing).
    bool boss_sync = true;
    // boss_shared_classes=<classes> (default cliff; round 35): the classes whose boss, present in both worlds, is one shared boss
    // (the host's). Cliff is proven shared in WW1, WW2 and Vietnam (runs 20261129-105739 / 110200 / 110523, 133349) and the guest is
    // safe in his sections (run 20261129-134939); higgs is built but unproven (opt in: boss_shared_classes=cliff,higgs); "none": off.
    std::uint32_t boss_shared_classes = 1u << 1;  // boss::Bit(boss::Class::cliff)
    // boss_puppet_classes=<classes> (default higgs since v0.50.0; round 35 puppet phase 2, docs/enemy-sync.md section 33; both games; the launcher
    // writes none): the classes shown in the guest's world as a puppet (body 12 driven by the host's SBS1) when only the host has
    // that boss. Only higgs can be a puppet (cfgval::SetBossPuppetClassesKey drops any other class with one line). Needs
    // boss_sync and boss_share. Set, the BST1 carries byte 18 (the puppet mask): a peer without this build drops such a BST1 and
    // both sides stay host_only. Her hits on him go to the host (boss_puppet_hits); his rounds stay his (the AI is unchanged: he
    // aims at the host's Sam only). Proven in hidden two-game runs (20261203-182753 and the teardown runs); "none": off.
    std::uint32_t boss_puppet_classes = 1u << 2;  // boss::Bit(boss::Class::higgs)
    // boss_puppet_hits=1 (default 1; round 35 puppet phase 3, docs/enemy-sync.md section 33; the launcher writes none): with higgs
    // in boss_puppet_classes, the guest's own melee queries (enemy_phit's sphere / capsule detours, put in at start-up) that reach
    // the shown puppet go to the host as hits on his Higgs (BHT1; his Higgs path applies them). 0: no detours for it, show only.
    // The host reads it too: 0 there refuses her puppet hits.
    bool boss_puppet_hits = true;
    // boss_puppet_life_line=0 (default 0; round 35 puppet; the launcher writes none): 1 shows the guest his health on the co-op banner
    // ("<host>'s Higgs: N%", " - hit" after her hit landed) in place of "<host> is in a boss battle". 0: logs only (the user: the
    // guest needs no UI for it).
    bool boss_puppet_life_line = false;
    // Round 47 (M13 G109, docs/enemy-sync.md section 33 "Round 47: the story fight"; the guest; the launcher writes none):
    // boss_puppet_tar=1 (default 1): while the host's Higgs is in his tar phase (phase 2), a tar disc of boss_puppet_tar_m metres
    // (default 30, 5..100) at his place in her world (bt_tar's one record and its gate: bt_tar >= 1, never on her own real save,
    // host_save=0). 0: no tar. boss_puppet_fight_hits=0 (default 0): in his fistfight (his HiggsFight, gs bit 34) her hits on the
    // puppet are not armed (show only: the pair); 1 arms them as in the rest of the fight (the user's choice).
    bool boss_puppet_tar = true;
    float boss_puppet_tar_m = 30.0f;
    bool boss_puppet_fight_hits = false;
    // boss_status_banner=1 (default 1): the guest sees the host's boss health ("<host>'s Cliff: 80%") through the co-op banner while
    // that boss is local or host_only, at most every 20 s and on big changes. 0: logs only.
    bool boss_status_banner = true;
    // boss_link_census=1 (default 1; round 47 M13 G106, design35b S3-0; read only): the boss census also lists this world's catcher
    // records (the Octopus, Quad, Whale, Titan, ghost: class quad / titan / catcher, the life from the base or Titan damage component),
    // sent in BST1 only to a partner whose scene CAPS say kCap2LinkCensus; boss_sync's modes, banner and watchdog leave them to the
    // catcher link (one "[boss] link mode" line per change). 0: Cliff and Higgs only, as before.
    bool boss_link_census = true;
    // boss_hits_lethal=1 (default 1 since 2026-12-06, the user's decision: she can kill every enemy; round 35 S1, boss_share.hpp):
    // her relayed hits on the shared boss are applied as they are (she can finish him). 0: the host's apply never takes his life
    // below 1 (a hit at life <= 1 is refused, and the Cliff applier hook caps the life damage of a relayed hit so his life stays >= 1).
    bool boss_hits_lethal = true;
    // boss_share=1 (default 1; round 35 S1, boss_share.hpp; needs boss_sync and the Cliff hook of boss_buff): a Cliff in both worlds,
    // his class in boss_shared_classes and both games capable, is ONE boss, the host's: the guest's copy is frozen and follows the
    // host's (place, pose, life; SBS1 at 10 Hz) and her hits on it are applied on the host's (BHT1). Any check failing: local.
    // boss_shared_classes stays the per-class switch (default cliff).
    bool boss_share = true;
    // boss_buff=1 (default 1): the Cliff / Higgs damage appliers detoured (byte-checked; host or guest, or a hidden run) and the
    // damage scaled by 1 / boss_health_mult on the authoritative copy while a partner is present (boss_buff_when).
    bool boss_buff = true;
    double boss_health_mult = 1.25;  // boss_health_mult=<1.0..2.0> (clamped): 1.25 = 0.8 x the damage
    std::uint32_t boss_buff_classes = 0x6;  // boss_buff_classes=<classes> (default cliff,higgs; boss::ParseClasses)
    // boss_buff_when=1 (default): only where both players' damage reaches one boss (mode shared); 2: whenever a partner is present.
    int boss_buff_when = 1;
    // boss_buff_test_partner=1 (dev only: dev_tools=1 or a hidden run, and boss_buff_when=2): a partner counts as present, so a solo
    // hidden run can prove the scale. Default 0.
    bool boss_buff_test_partner = false;
    // The Fun modes (fun_table.hpp; docs/coop-session.md "Fun modes"): fun_<id>=1 and fun_<id>_<option>=<integer>, only the host's
    // count; each value clamped to the table's range. Empty (the default): nothing of it runs.
    std::map<std::string, int> fun;
    // fun_expected=<mode bits> (a guest; the launcher writes the host's modes for a guest on his PC, and every mode for an online
    // guest, who cannot know them): what may have to be hooked at start-up. Never turns a mode on.
    int fun_expected = 0;
    // fun_dev_tune=<name>:<value>[,...] (hidden runs or dev_tools=1 only): the rope's numbers (tether.hpp).
    std::string fun_dev_tune;
    // Split screen (split_rules.hpp; the launcher's Split screen writes them): split_player=1..4, split_rect, split_input, split_pad,
    // split_volume, split_control, split_settings, checked together. split.player 0 (the default): every split branch is off.
    split::SplitConfig split;
};

// Loads <dir>\session.ini. Never throws; unknown keys are logged and ignored.
Config LoadConfig(const std::wstring& dir);
// dllmain.cpp: the frame cap at run time (session.ini frame_cap sets it at start; the `smooth` test
// action changes it). 0 = off, else clamped to 15..240.
void SetRuntimeFrameCap(unsigned fps) noexcept;
unsigned RuntimeFrameCap() noexcept;
const char* RoleName(Role r);
const char* PartnerBodyName(PartnerBody b);

}  // namespace st
