// Round 32 B: the cutscene presence (docs/real-partner-body.md section 44; the pure part in scene_rules.hpp).
//
// Each game reads its own cutscene state every tick: the kind from DSGameState (current | requested), and while its Sam is
// bound to a sequence the root sequence's GUID, its frame and stop frame. It tells the partner over SCN1 (channel 6, after the
// partner's SCN1 HELLO): CUT on a change and at 2 Hz while in a cutscene. The other game shows "<name> is in a cutscene"; in a
// host_save=1 session a guest whose host is in a cutscene is also held (its input blocked, input::SetWaitBlock through the
// co-op view) until that cutscene is over, the link drops or 10 min pass. The host is never held. Both games in the same
// cutscene (the same root GUID first seen within 5 s) are "linked": nobody is held.
//
// Also the round 32 probes P1 / P2 / P3 (debug action "scene"): the state log, the change probe, the cutscene pause opened,
// closed and skipped through the game's own calls, and logging-only detours on the pause menu's OnOpen / OnClose / OnSkip and
// the sequence seek-all (hidden runs or dev_tools only, installed at start-up). Every game address is byte-checked at Install;
// a mismatch turns off only its own part, with one log line. Every game read is SEH-safe, every game call SEH-wrapped.
#pragma once

#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "ff_rules.hpp"
#include "fun_rules.hpp"
#include "game_api.hpp"
#include "movie_follow_rules.hpp"
#include "scene_rules.hpp"

namespace st::scene {

// Bootstrap thread, after seh_guard and MH_Initialize (dllmain): the byte checks, and the probe detours in hidden runs or
// with dev_tools. Any role but none.
void Install(const Config& cfg) noexcept;
// Game thread, every tick (player_sync.cpp Tick, right after coop::Tick), in every mode (host_save 0 or 1, solo hidden runs):
// the local detection, the probe, SCN1 in and out, the presence and the hold.
void Tick(double now_ms, game::Entity* local) noexcept;
// What the co-op view shows for the partner's cutscene (coop_session.cpp BuildView / NoticeTick, game thread): the banner
// ("" none) and whether this game (a guest) is held.
struct View {
    char banner[240] = {};
    bool hold = false;
    // Round 32 D (story_warn=1, host_save=0): "Your story differs from <name>'s ..." while the two games' stories (SCN1
    // STORYTAG) differ, "" otherwise. Cosmetic only: coop's NoticeTick shows it.
    char story[160] = {};
    // Round 32 E (section 46): the banner is the host's linear section / moment ("<host> is in a flashback (WW1)"), not a
    // cutscene: coop's story-follow banner goes over it.
    bool section = false;
    // Round 38 (M4 G33): the guest is held behind the host's cutscene: the F9 menu offers 'Keep playing' (KeepPlaying).
    bool keep_offer = false;
    // Round 40 (native UI): the banner's situation for the game's info log (coop's NoticeEvents, notice_rules.hpp): its stable
    // text, without the live seconds / countdowns ("" none), and what to post when it ends ("" nothing).
    char event[200] = {};
    char event_end[200] = {};
};
View GetView() noexcept;
// Round 38 (M4 G33): the guest's 'Keep playing' while held behind the host's cutscene (any thread; taken by the next tick):
// the hold ends for this cutscene, the banner stays ("<host> is in a cutscene: you keep playing"). `src` a static string.
void KeepPlaying(const char* src) noexcept;
// Round 32 E (design section 7, docs/real-partner-body.md section 46): the host's section edges from its area tracker (game
// thread; coop_session.cpp HostStoryTick arms story follow on each new one whose `story` is set). edges counts every start,
// end and move; story is false for the first reading and for an area reached by a save load (not announced by AreaChanging).
struct SectionEvents {
    std::uint32_t edges = 0;
    int edge = 0;                 // the last one: 1 start, 2 end, 3 moved (scenerules::SectionEdge)
    bool story = false;
    bool cancelled = false;       // an end: the announced entry did not come within 3 s (its start arm is dropped)
    std::uint16_t from = 0xFFFF, to = 0xFFFF, section = 0;
};
SectionEvents GetSectionEvents() noexcept;
// A linear area's short name ("WW1", "the Beach", "nightmare 1"; "?" for another area).
const char* SectionLabel(std::uint16_t area) noexcept;
// Round 38 (G35, game thread): the partner takes the faint codes (its scene HELLO has kCapFaint and faint_regroup=1 here):
// enemy_sync puts the faint (erules::PlayerDown::faint) in its SEH1 beacon only then.
bool PeerTakesFaint() noexcept;
// Round 41 (M7 G57, docs/coop-session.md "Fast travel"; ft_follow=1, any thread): this game's own fast travel is under way (its
// DSGameState bit 12, as the scene tick last read it): vehicle_sync keeps its parked vehicle's report meanwhile.
bool LocalFastTravel() noexcept;
// ... the partner's fast travel is under way (its FAST start without its end, at most 60 s; the link up): enemy_sync does not
// release its mirrors as "host far / hidden / unrealized" meanwhile; player_sync's log says "fast travelling". no: its number.
bool PartnerTravelling(std::uint32_t* no = nullptr) noexcept;
// Round 41 (M7 G59, docs/coop-session.md "The host on her map"; game thread, the guest): the host's newest AREA when it is fresh
// (kAreaStaleMs): the message and when it first named its settled area (local clock; 0 when its area is still changing):
// scenerules::HostPoseInArea says whether a pose received at rx_ms is that area's. False: none fresh (a host, no link, an old
// build, section_follow=0 on the host).
bool HostArea(double now_ms, scenerules::AreaMsg* msg, double* area_since_ms) noexcept;
// Round 39 (G40, game thread): the partner takes ORD1, the host's orders (its scene HELLO has kCapOrders and order_relay=1 and
// cutscene_sync=1 here): order_relay sends one only then.
bool PeerTakesOrders() noexcept;
// Round 40 (M6 G51-G53, game thread): the partner takes ORD1's kFlagCargo trailer too (its HELLO has kCapCargo).
bool PeerTakesCargo() noexcept;
// Round 39 (G45, game thread): the partner takes NODE, the host's mission graph steps (its scene HELLO has kCapNode; mission_watch=1,
// host_save=1 and cutscene_sync=1 here). SendNode sends one (false: the partner does not take it, the link, the encoder).
bool PeerTakesNodes() noexcept;
// Round 39 (G48, game thread): the partner takes SUB1, the host's subtitle lines (its scene HELLO has kCapSub; sub_relay=1 and
// cutscene_sync=1 here). sub_relay sends one only then.
bool PeerTakesSub() noexcept;
// Round 41 (M7 G60, game thread): the partner takes PNG1, a ping (its scene HELLO has kCapPing; ping_relay=1 there). ping_relay
// sends one only then.
bool PeerTakesPing() noexcept;
// Round 42 (M8 G63, game thread): the partner takes LDG1, the resource ledger (its scene HELLO has kCapLedger; resource_ledger=1
// and host_save=1 there). PeerHelloKnown: the partner's HELLO arrived on this link (so a missing kCapLedger means an old build or
// resource_ledger=0 there, not "not yet").
bool PeerTakesLedger() noexcept;
// Round 42 (M8 G64, game thread): the partner takes BBS1, the BB state (its scene HELLO has kCapBb; bb_state=1 there). bb_state
// sends only then.
bool PeerTakesBb() noexcept;
// Round 42 (the Hey relay, game thread): the partner takes HEY1, the 'Hey' call (its scene CAPS, sent after its HELLO, has
// kCap2Hey; hey_relay=1 there). hey_relay sends only then (an older build sends no CAPS: nothing is sent to it, logged).
bool PeerTakesHey() noexcept;
// Round 43 (M9 G68, game thread): the partner takes BAG1, world cargo (its scene CAPS has kCap2WorldCargo; world_cargo=1 and
// host_save=1 there). world_cargo sends only then (an older build: nothing is sent to it, logged).
bool PeerTakesWorldCargo() noexcept;
// Round 43 (M9 G69, game thread): the partner takes the hand-over (its scene CAPS has kCap2Handover; handover=1 there) and BAG1.
// The host grants a piece to the guest only then (an older build: every grant refused, logged).
bool PeerTakesHandover() noexcept;
// Round 43 (M9 G67, game thread): the partner takes the delivery (its scene CAPS has kCap2Delivery; delivery=1 there) and the
// hand-over.
bool PeerTakesDelivery() noexcept;
// Round 43 (M9 G71, game thread): the partner takes VCAR, the host's census of his shared vehicles' carriers (its scene CAPS has
// kCap2VehicleCargo; vehicle_cargo=1 there) and the world cargo.
bool PeerTakesVehicleCargo() noexcept;
// Round 43 (M9 G73, game thread): the partner takes THEFT, a MULE's theft of her proxy (its scene CAPS has kCap2MuleTheft;
// mule_theft=1 there) and the hand-over. The host steals her proxy only then (an older build: no theft, logged).
bool PeerTakesMuleTheft() noexcept;
// Round 44 (M10 G75, game thread): the partner takes BOT1, the host's bots (its scene CAPS has kCap2Bots; bot_sync=1 and
// host_save=1 there). The host sends BOT1 only then (an older build: nothing sent, logged).
bool PeerTakesBots() noexcept;
// Round 44 (M10 G76 / G83, game thread): the partner takes CAR1, the floating carriers (its scene CAPS has kCap2Carriers;
// carrier_sync=1 and host_save=1 there), and VBT1, the VOWN owner's battery (kCap2VehicleBattery). Nothing is sent otherwise
// (an older build: logged).
bool PeerTakesCarriers() noexcept;
// Carrier ride (game thread; carrier_share.cpp): the partner takes CAR1 and its CAPS3 say kCap3CarrierRide (carrier_ride=1 there):
// SEAT goes to it and the ranked holds apply. Nothing is sent otherwise.
bool PeerTakesCarrierRide() noexcept;
// Round 50 (r14, game thread; carrier_share.cpp): the partner takes CAR1 and its CAPS3 say kCap3CarrierGuard (carrier_guard=1 there):
// GONE (kind 8) goes to it. Nothing else changes for a partner without it.
bool PeerTakesCarrierGuard() noexcept;
bool PeerTakesVehicleBattery() noexcept;
// Round 44 (M10 G82 / G85, game thread for the first, any thread for the second): the partner takes PARK, the host's parking census
// (its scene CAPS has kCap2Garage; garage_sync=1 and host_save=1 there), and mirrors the host's online vehicles
// (kCap2OnlineVehicles; vehicle_online_share=1 there). Nothing is sent / admitted otherwise (an older build: logged).
bool PeerTakesGarage() noexcept;
bool PeerTakesOnlineVehicles() noexcept;
// Round 44 (M10 G77, game thread): the partner mirrors the host's landed cargo pods (its scene CAPS has kCap2WorldPods;
// world_pods=1 with world sync on there). The host shares his pods only then (an older build: kept in his world, logged).
bool PeerTakesWorldPods() noexcept;
// Round 45 (M10 G80 phase B, game thread): the partner takes road devotes (its scene CAPS has kCap2Roads; road_contrib=1 and the
// resource ledger on there). The guest sends her auto-paver devotes to the host only then (an older build: not sent, logged).
bool PeerTakesRoads() noexcept;
// Round 45 (M11 G87, game thread): the partner keys the open world's enemies by the per-GUID id table (its scene CAPS has
// kCap2EnemyIdtab; enemy sync on with enemy_idtab=1 there). Both games must say it; else the equal-print gate as before.
bool PeerTakesEnemyIdtab() noexcept;
// Round 45 (M11 G90, game thread): the partner takes the host's corpses (its scene CAPS has kCap2EnemyCorpse; enemy sync on with
// enemy_corpses=1 there). The host sends CORPSE only then; else the old rule (her dead mirror hidden at its release).
bool PeerTakesEnemyCorpses() noexcept;
// Round 45 (M11 G100, game thread): the partner takes the carried down MULEs (its scene CAPS has kCap2EnemyCarry; enemy sync on
// with enemy_corpses=1 and enemy_carry=1 there). The host sends the kCorpseDown entries only then.
bool PeerTakesEnemyCarry() noexcept;
// Round 45 (M11 G93, game thread): the partner takes the PHIT relay's more strikes (its scene CAPS has kCap2EnemyMelee: a MULE's
// push 0x15E, ElectricZone 0x17B, a grab as a 'held' escape). The host sends them only then.
bool PeerTakesEnemyMelee() noexcept;
// Round 45 (M11 G95, game thread): the partner takes her camp alerts (its scene CAPS has kCap2EnemyAlert; enemy sync on with
// enemy_camp_alert=1 there). The guest sends ALERT only then.
bool PeerTakesEnemyAlert() noexcept;
// Round 45 (M11 G99): the partner takes STH1 truck rams (its scene CAPS say kCap2TruckRam; tackle_rules.hpp kHitRam).
bool PeerTakesTruckRams() noexcept;
// Round 46 (M12 G101): the partner takes THR1 throws (its scene CAPS say kCap2Throw; throw_rules.hpp).
bool PeerTakesThrows() noexcept;
// Round 46 (M12 G103 / G104): the partner takes HGZ (its scene CAPS say kCap2BtSense; bt_sense_rules.hpp). The host sends HGZ only then.
bool PeerTakesBtSense() noexcept;
// Round 46 (M12 G105): the partner takes the catcher link (its scene CAPS say kCap2CatcherLink; bt_catlink_rules.hpp). The guest
// pairs, follows and relays her measured catcher hits only then.
bool PeerTakesCatcherLink() noexcept;
// Round 47 (M13 G106, design35b S3-0): the partner takes the catcher records' entries in BST1 (its scene CAPS say kCap2LinkCensus);
// boss_sync sends them only then.
bool PeerTakesLinkCensus() noexcept;
// Round 47 (M13 G108): the partner takes the Titan link (its scene CAPS say kCap2TitanLink; bt_catlink_rules.hpp TitanHostApply).
// The guest sends a Titan hit only then.
bool PeerTakesTitanLink() noexcept;
// Round 47 (M13 G111): the partner takes the war shells (its scene CAPS say kCap2WarShells; throw_rules.hpp Kind::war_shell). The
// host sends his war-section shells (THR1) only then.
bool PeerTakesWarShells() noexcept;
// Round 47 (M13 D3): the partner takes HGZ's flag kHfHunt (its scene CAPS say kCap2BtHunt; bt_sense_rules.hpp). The host sets it only then.
bool PeerTakesBtHunt() noexcept;
// Round 48 (M14 G115): the partner takes WXCLK (its scene CAPS say kCap2Time; bt_clock_rules.hpp). The host sends his clock only then.
bool PeerTakesTime() noexcept;
// Round 48 (M14 G123, like_relay.hpp; game thread): the guest: the host takes LIKE (its scene CAPS say kCap2Like); the host: the guest
// is linked (its HELLO and CAPS arrived). SendLike sends one of her likes (the guest only; false: not taken, the link, the encoder).
bool PeerTakesLike() noexcept;
bool SendLike(const scenerules::LikeMsg& m) noexcept;
// Round 49 (r12-health; game thread): the partner takes VITALS (SCB1 type 16; its CAPS3 say kCap3EnemyVitals) / BTHP (BTS1 type 19;
// its CAPS3 say kCap3BtHealth). Neither is sent otherwise.
bool PeerTakesEnemyVitals() noexcept;
bool PeerTakesBtHealth() noexcept;
// Friendly visits (the host): the visitor takes the host's thank-you LIKE (her CAPS3 say kCap3VisitLike); the send (type 12, host -> guest).
bool PeerTakesVisitLike() noexcept;
bool SendVisitLike(const scenerules::LikeMsg& m) noexcept;
// Round 50 (r14; game thread): the partner's CAPS3 carry `bit` on this link session (kCap3LostTake, kCap3DeliveryLikes ...).
bool PeerCaps3(std::uint32_t bit) noexcept;
// Round 50 (r14, the host): the guest takes the delivery receipt (her CAPS3 say kCap3DeliveryLikes); the send (LIKE, host -> guest).
bool PeerTakesDeliveryLike() noexcept;
// r15 (B3; game thread): the partner's CAPS3 say kCap3DeliveryGroup (DLV2 / its answer, BAG1 21 / 22) and it takes the delivery.
bool PeerTakesDeliveryGroup() noexcept;
bool SendDeliveryLike(const scenerules::LikeMsg& m) noexcept;
// Round 48 (M14 G120 / G128, partner_look.hpp; game thread): the partner takes LOOK (its scene CAPS say kCap2Look). SendLook sends
// our look (false: not taken, the link, the encoder).
bool PeerTakesLook() noexcept;
bool SendLook(const scenerules::LookMsg& m) noexcept;
// Round 48 (M14 G126, settings_match.hpp; game thread): the partner takes SETS (its scene CAPS say kCap2Settings). SendSettings sends
// our difficulty (false: not taken, the link, the encoder).
bool PeerTakesSettings() noexcept;
bool SendSettings(const scenerules::SetsMsg& m) noexcept;
// GitHub issue #3 (newgame_together.hpp; any thread): the partner takes STX1 NGT (its scene CAPS say kCap2NewGameTogether, and
// this game takes it too).
bool PeerTakesNewGameTogether() noexcept;
// Round 45 (M11 G87): the partner's HELLO and CAPS have arrived on this link (its caps2 are known: an old peer says none).
bool PeerCapsKnown() noexcept;
bool PeerHelloKnown() noexcept;
// More than two players (docs/coop-session.md; game thread). On the host the PeerTakes of what he tells everybody (orders, story steps,
// subtitles, pings, Hey, bots, clock, difficulty, facts, flashbacks, the Fun modes' rule) is true while any guest takes it; the others, and
// PeerCapsKnown and PeerHelloKnown, are about the first guest. LaterListens: a further guest is linked and said hello.
// StateEpoch moves when somebody needs the host's whole state again (a guest begins to listen, or missed something): who sends
// only changes sends everything once more. With two players it stays 0.
bool LaterListens() noexcept;
bool AnyGuestTakesEnemyIdtab() noexcept;    // the host: PeerTakesEnemyIdtab / PeerTakesEnemyCorpses of any guest
bool AnyGuestTakesEnemyCorpses() noexcept;
bool GuestTakesWorldPods(unsigned slot) noexcept;  // a further guest (slot 1 and up): PeerTakesWorldPods, for her
std::uint32_t StateEpoch() noexcept;
bool SendNode(const scenerules::NodeMsg& m) noexcept;
// Round 38 (G31, the host, any thread): the guest's newest ask for the host's newest save (her SCN1 DOWN, down_rejoin=1) that
// coop_session has not taken yet: its number (her asks count up), else 0 (none, she is up again, or her DOWN went stale).
// GuestDownAskTaken(n) marks ask n taken (the offer is queued, or a story-follow save already on its way answers it).
std::uint32_t GuestDownAsk() noexcept;
void GuestDownAskTaken(std::uint32_t ask) noexcept;
// The local cutscene as the tick last read it (game thread; story_jump.cpp's story_cut play log): kind 0 none, its root
// SequenceResource GUID, the frame and the stop frame.
struct LocalCutView {
    int kind = 0;
    std::uint32_t cut_no = 0, frame = 0, stop = 0;
    std::uint8_t guid[16] = {};
};
LocalCutView GetLocalCut() noexcept;
// Round 33 S3 (cut_follow.cpp, game thread, right after this tick's reads): what the cut follow needs. root is this tick's
// root sequence (Sam bound), valid for this tick only.
struct CutSync {
    int kind = 0;
    std::uint32_t cut_no = 0;
    double begin_ms = 0;              // this cutscene's start (local clock; 0 none)
    std::uint8_t guid[16] = {};       // its root SequenceResource GUID (zero: not bound / not read)
    bool bound = false, root_frame_ok = false;
    std::uintptr_t root = 0;
    std::uint32_t frame = 0, stop = 0, root_frame = 0;  // Sam's sequence frame / stop frame, the root's frame
    std::uint16_t area = 0xFFFF;      // this game's area (0xFFFF unknown)
    bool pause_open = false;          // this game's cutscene pause is open
    bool link_up = false, peer_plan = false;  // the link; the partner's HELLO has kCapCutPlan
    bool partner_cut = false;         // the partner's CUT is fresh, kind != 0
    std::uint8_t partner_kind = 0, partner_flags = 0;
    std::uint32_t partner_cut_no = 0, partner_frame = 0;
    double partner_rx_ms = 0;
    std::uint8_t partner_guid[16] = {};
    bool linked = false;              // the presence's episode is linked (both play the same root sequence)
    double linked_ms = 0;             // since (local clock)
    // GitHub issue #2: the demo segments so far (a kind change into kind 1 inside a running cut; every cut) and the newest one's
    // begin (local clock); the partner's CAPS say kCap2CutRelay; the guest: the host is down, his fresh AREA's area (0xFFFF none)
    std::uint32_t seg_no = 0;
    double seg_ms = 0;
    bool peer_relay = false;
    bool host_down = false;
    std::uint16_t host_area = 0xFFFF;
    // issue #2, the pull: the partner's cut began here (local clock, its CUT's kind_ms taken off; 0 none); the guest: the host's
    // fresh AREA's state bits (kAreaGsMask: Knot Space, Game Over, a faint, a boss battle ...; 0 none)
    double partner_since_ms = 0;
    std::uint64_t host_gs = 0;
    bool guest_down = false;  // the host: the guest's fresh DOWN says down (died, the Seam, Game Over, a faint)
    // the host: the guest's area from her fresh DOWN (an up DOWN names it since the review fix; 0xFFFF unknown: an older guest
    // while up, no DOWN for 6 s, or down_rejoin=0)
    std::uint16_t guest_area = 0xFFFF;
};
CutSync GetCutSync() noexcept;
// GitHub issue #27 (any thread; move_room_guard=1, docs/coop-session.md "Fewer teleports (issue #27)"): why no automatic move of
// this game's Sam may be made now (either game in a private room, or out of one under 10 s ago, or a lift / room cutscene on
// either), as of the last scene tick; nullptr: none (or the key off). Every automatic move refuses and drops itself on it.
const char* MoveGuard() noexcept;
// Sends the host's CUTPLAN (game thread). false and why: not sent (no partner taking CUTPLAN, the link, the encoder).
bool SendCutPlan(const scenerules::CutPlanMsg& m, const char** why) noexcept;
// GitHub issue #2 (cut_follow.cpp, game thread): the guest's CUTASK, the host's CUTANS (false and why: not sent: no partner
// taking them, the link, the encoder).
bool SendCutAsk(const scenerules::CutAskMsg& m, const char** why) noexcept;
bool SendCutAns(const scenerules::CutAnsMsg& m, const char** why) noexcept;
// GitHub issue #2 r5 stage 3 (cut_follow.cpp, game thread; docs/coop-session.md "Containment and resync"): the host's CAPS3 say
// kCap3Resync (he takes RESYNC); the guest's RESYNC (false and why: not sent); the stuck-copy escape's local skip of this game's
// cutscene (the host-skip relay's own: the pause opened, OnSkip; nullptr: started, else why not), logged "stuck-copy escape: ...".
bool PeerTakesResync() noexcept;
bool SendResync(const scenerules::ResyncMsg& m, const char** why) noexcept;
const char* LocalSkip(double now_ms) noexcept;
// GitHub issue #2 r5 stage 4 (game thread; cut_mirror.cpp): the partner's CAPS3 say kCap3FactMirror on this link session, and
// FACTS (the host's) / FACTREQ (the guest's) to it. false: not sent (`why`).
bool PeerTakesFacts() noexcept;
bool SendFacts(const scenerules::FactsMsg& m, const char** why) noexcept;
bool SendFactReq(std::uint32_t crc, const char** why) noexcept;
// GitHub issue #2 extra D3 (game thread; movie_follow.cpp): the guest's CAPS3 say kCap3MovieFollow on this link session, and the
// host's MOVIE to her. false: not sent (`why`).
bool PeerTakesMovie() noexcept;
bool SendMovie(const moviefollow::MovieMsg& m, const char** why) noexcept;
// Friendly fire (game thread; friendly_fire.cpp): the partner's CAPS3 say kCap3FriendlyFireRule on this link session, and FHIT
// (SCN1 type 22: our Sam's strike on the partner body) to it. false: not sent (`why`).
bool PeerTakesFhit() noexcept;
bool SendFhit(const ffrules::FhitMsg& m, const char** why) noexcept;
// Fun modes (game thread; fun.cpp): the first guest is on this link session (her HELLO came, ours went), and FUN (SCN1 type 23: the
// host's rule) to every guest. false: not sent (`why`).
bool PeerTakesFun() noexcept;
bool SendFunRule(const fun::Rule& r, const char** why) noexcept;
// Debug action "scene" (debug_actions.cpp; game thread): 0 the state once; 1 <1|0> the probe; hidden runs or dev_tools:
// 2 [mode] open the cutscene pause (DemoPause, mode default 3), 3 close it (OnContinue), 4 skip (OnSkip, while it is open);
// 5 / 6 pause / resume (Stage C); 7 the linear section state once (Stage E, any mode).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// Split screen (any thread; split_player set, else 0): what this player is in now, as stcoop/split_control.hpp kScene* bits, for the
// other game on this PC. Worked out once a game tick; when the game thread has not run for a while (a load that stops it), the last
// cutscene stands and control does not.
std::uint32_t SplitWord() noexcept;

}  // namespace st::scene
