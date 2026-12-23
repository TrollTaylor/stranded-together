// Enemy sync (docs/enemy-sync.md).
//
// P1a (round 16, section 8; session.ini enemy_sync, see config.hpp): the host owns every enemy. Its tick sends the enemies' places
// and states (SEN1: 10 Hz within enemy_mirror_radius of the guest's place, 2 Hz within 1000 m, 0.2 Hz the rest) and the poses of
// the nearest few it has in its world (SEP1, captured in the animate hook). The guest freezes its own copy of each realized enemy
// near her (MsgGameActorSequenceOccupied{1}; never one a real sequence holds, a hidden or sleeping one, a sequence-only one, nor in
// a cutscene), drives it to the host's place 100 ms behind (the actor's transform setter and the entity's, a teleport above 2 m),
// writes the host's joints onto it, and gives it back (Occupied{0} + Required{0}) when its frames stop, it leaves the radius, it
// leaves her world, or the link, the world or the switch goes. Copies out of her world are placed at the host's places
// (enemy_place_far, variant A of the game's own caller 0x142B5BAE0). A frozen mirror never hurts her (a Sam damage filter on its
// hits), never takes hits here (the Humanoid damage filter: the host decides) and never fires (the bullet Enqueue drops its
// records; the game cancels its trigger requests anyway). The host MULEs' shots are replayed on her screen from the mirrors' guns
// (shot_sync.cpp, enemy_shots), and an enemy round that hits her own Sam hurts her (enemy_shots_hurt: the victim decides).
// Mirroring runs only while both games say so in their SEH1 beacons with equal enemy fingerprints (the actor id is the key).
//
// P1-0 (round 15, section 7.2): the freeze probe, hidden runs only, kept as it was (the probe's pose slot is slot 7):
//   enemy_probe 0 [radius_m=120]   byte checks (group freeze), then pick the nearest realized, live MULE / Demens not held by a
//                                  sequence: "[enemy] probe pick id=..."
//   enemy_probe 3 <secs> <path>    the next tests' length (default 8 s) and path (0 hold its place, 1 a 1 m/s line along its heading)
//   enemy_probe 1 <lever> <mode>   freeze with the lever, drive it with the mode for <secs>, release, watch 15 s, one summary line
//                                    lever: 0 none (control), 1 Occupied{1}, 2 Occupied{1} + Required{1}, 3 Sleep (vt+0x50), 4 Occupied{1} + Sleep
//                                    mode: 0 no placement, 1 per tick the actor's vt+0x10 + Entity_ExportedSetWorldTransform,
//                                          2 per tick the actor teleport 0x1422F8D90, 3 a teleport every 500 ms with mode 1 between
//   enemy_probe 2 <secs>           during a running test: our Sam's live pose written onto its SkinnedModel (the animate hook,
//                                  pose_hook=1), the animate rate and the largest joint error logged
//   enemy_probe 4 [m]              our Sam m (default 10) from the picked MULE, facing it (the topmost ground there)
//   enemy_probe 5 <0|1>            the shield: every damage message on our Sam dropped while on (hidden runs)
//   enemy_probe 9                  release now (Occupied{0}, Required{0}, wake / show what we slept / hid)
#pragma once

#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "game_api.hpp"

namespace st::esync {

// Start-up (dllmain, after shots::Install: the Sam damage filter goes in after the shots' own): the byte checks, the Sam and NPC
// damage filters. Nothing when enemy_sync=0.
void Install(const Config& config) noexcept;

struct TickIn {
    game::Entity* local = nullptr;  // our Sam
    bool local_ok = false;
    game::Entity* body = nullptr;   // the partner body (real or hologram), nullptr when none
    bool net = false;               // a host / guest link
    std::uint8_t role = 0;          // 1 host, 2 guest, 0 solo
};
void Tick(const TickIn& in, double now) noexcept;  // game thread (P1a and the probe)

// Debug actions (docs/debug-actions.md "Enemy sync"); game thread.
//   enemy_sync 0 status, 1 on, 2 off (every mirror released), 3 the mirror table, 4 the outcome table, 5 the ownership table
//   (P1b), 6 <0|1> the far placement's variant (A / B; hidden runs), 7 <0|3> the driver's teleport cadence (3: a teleport every
//   500 ms between the sets; hidden runs), 8 <0|1> ownership off (a reset: every enemy the host's) / on (P1b)
bool Command(int op, const double (&v)[3], char* msg, std::size_t cap) noexcept;
// enemy_look <id | 0 nearest | -1 the one the partner faces | -2 the newest replayed (the host: sent) shooter | -3 behind it, facing the partner |
// -4 beside its line, facing it | -5 the newest HIT's enemy (P2; the guest: sent, the host: applied; down and dead ones allowed) | -6 the probe's
// pick | -7 the nearest enemy the guest owns (P1b) | -8 in front of the last enemy_look's enemy, along its facing (round 20 M2; round 23 E: a
// negative dist_m places our Sam that far behind it, facing its back) | -9 the newest outcome set or carried here> <dist_m>
// [aim height m] (hidden runs): our Sam dist m from that enemy, facing it (-3: dist m behind it on the
// partner's line, facing him). A steered aim (shots 4 <deg> 1) in the next 60 s follows that enemy (the -4 one, 20 s: a point on its line).
bool Look(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// Round 27 run 3 (hidden runs; game thread): our Sam `dist` m from the realized enemy `id`, facing it, ground-snapped next frame:
// mode 0 `deg` off its line to the partner body, on the side nearer its current facing (enemy_look -11 <dist> [deg]; enemy_tgt 11
// for TF0 / TF1); mode 1 along its current facing (deg unused; enemy_tgt 11 for CS). False with the reason in `why` (the teleport's
// text when placed).
bool PlaceLocalOffLine(std::uint32_t id, double dist, double deg, int mode, char* why, std::size_t cap) noexcept;
// enemy_shot_test <id | 0 nearest> [1 nohurt] (hidden runs, guest): 3 enemy replays level at our Sam's chest from 2 m on that
// mirror's side (the line to its hand and 50 deg either side).
bool ShotTest(const double (&v)[3], char* msg, std::size_t cap) noexcept;

// For shot_sync. Any thread: whether an entity is a frozen mirror (+-0x20), and whether the guards drop (enemy_mirror_guard).
bool IsFrozenMirror(std::uintptr_t entity) noexcept;
bool AnyFrozen() noexcept;  // any frozen mirror now (the bullet detours' cheap exit)
bool GuardOn() noexcept;
// Game thread: a live frozen mirror's entity (0 when it is not one), and the time the mirrors show on the host's tick clock.
std::uintptr_t MirrorEntity(std::uint32_t actor_id) noexcept;
bool RenderClock(double* render_ms) noexcept;
// Round 23 B (game thread): a copy hidden here as "not holding" (enemy_mirror_hold_check): its shots are still replayed, from the
// owner's place. True with that place now (the SEN1 render time) and our copy's entity (0 unrealized).
bool NotHoldingShooter(std::uint32_t actor_id, double (&place)[3], std::uintptr_t* entity) noexcept;

// P2 (enemy_combat.cpp; docs/enemy-sync.md 9). Any thread: a frozen mirror's actor id (the entity +-0x20).
bool MirrorIdOf(std::uintptr_t entity, std::uint32_t* id) noexcept;
// Game thread: the gate as the tick left it (role 1 host / 2 guest / 0, mirroring on, our guids fingerprint, the world's load
// counter, the link session).
// Round 45 review (G87 fix): two prints. `guids` is ALWAYS this game's own world print (0 before it is computed): the "same world"
// key of every other module (bt_sync KILL, bt_void VOID2, odradek_sync scans), including the host-side gates on his real save.
// `key_guids` is enemy sync's key: the same on the host; on the guest the host's print once she adopted his per-GUID id table
// (erules::IdtabAdopt), else her own. ONLY enemy sync's own frames and enemy_combat / enemy_phit (HIT, RES, OUT, PLACE, PHIT) use it.
struct GateView {
    int role = 0;
    bool mirroring = false;
    std::uint32_t guids = 0, world = 0, gen = 0;
    std::uint32_t key_guids = 0;
};
GateView Gate() noexcept;
// Game thread. The host of more than two players: the link session the enemies' state belongs to is never one guest's (the others
// still use it): always 1. Everybody else: link::Generation().
std::uint32_t LinkKey(int role) noexcept;
// The host: does the guest of `slot` mirror this world now (her own gate)? What she asks for is refused while she does not.
bool GuestMirrors(unsigned slot) noexcept;
// Game thread, the host: its 10 Hz class (the enemies realized within enemy_mirror_radius of the guest), up to cap.
unsigned NearEnemies(std::uint32_t* ids, std::uintptr_t* actors, unsigned cap) noexcept;
// Game thread, the guest: a live frozen mirror's actor and entity.
bool MirrorOf(std::uint32_t actor_id, std::uintptr_t* actor, std::uintptr_t* entity) noexcept;
std::uint32_t PickedId() noexcept;  // the probe's pick (0 none)
std::uint32_t LookId() noexcept;    // the newest enemy_look's enemy (0 none)
bool PosedHere(std::uint32_t id) noexcept;  // round 45 (M11 G97): the guest's frozen mirror of id holds a pose slot (the host's frames)
// Round 27 M2 (enemy_target.cpp; game thread): the partner's player down here (its SEH1 beacon's erules::PlayerDown, or the
// enemy_sync 9 fake), ours down (latched, as the beacon tells it), a cutscene in this game.
bool PeerDownNow() noexcept;
bool OurDownNow() noexcept;
bool CutsceneNow() noexcept;

// Round 34 E / H (docs/enemy-sync.md "Sections (round 34)"; game thread). The local area (game::ReadArea's last valid read; the
// tick keeps it while an area change runs) and whether it is a story section (erules::InSection: WW1 500, WW2 510, VW 520, the
// Beach 600). Both games: the host's ApplyGate and the guest's refusal each use their own (erules::LethalAllowed).
bool InSectionNow() noexcept;
std::uint16_t AreaNow() noexcept;               // 0xFFFF before the first read
std::uint32_t AreaChanges() noexcept;           // counts every change of the area read (the watchdog's section edge)
const char* SectionTag() noexcept;              // " (section WW1)" in a section, else "" (appended to the HIT / HITRES / OUTCOME lines)
// The guest, the host's OUTCOME dead for `id` (enemy_combat's GuestOutcome): in a section its mirror is released 3 s later
// (erules::SectionDeadReleaseDue), hidden and asleep here ("[enemy] mirror dead: id %05X hidden (%s)").
void NoteDeadOutcome(std::uint32_t id) noexcept;
// enemy_stall_test <s> (round 34 H, hidden runs only; 0 ends it): the host sends no SEN1 for s seconds; the guest holds her
// mirrors' silence release for s seconds (a statue for the watchdog's B1 and its F1).
bool StallTest(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// The watchdog's inputs and hooks (boss_watch.cpp, game thread). MirrorAges: the frozen mirrors and their newest frame's age (ms;
// from the freeze when no frame came since), up to cap; never the ones held without frames on purpose (the round-23 down hold
// and keep, a V3 seat). ReleaseMirrorId: F1, that mirror given back now through the usual release path (true: it was a frozen
// mirror). SectionLocal: F2, that id released and never entered again until SectionRestore (IsSectionLocal: it is now).
// SectionSyncOff: F3, enemy sync off on this game until SectionRestore (the gate reads off, every mirror released, and the
// beacon carries no enemy parts, so the partner's gate reads off too). SectionRestore: the next section edge ends both.
unsigned MirrorAges(std::uint32_t* ids, double* age_ms, unsigned cap) noexcept;
bool ReleaseMirrorId(std::uint32_t id, const char* why) noexcept;
void SectionLocal(std::uint32_t id, const char* why) noexcept;
bool IsSectionLocal(std::uint32_t id) noexcept;
void SectionSyncOff(const char* why) noexcept;
bool SectionSyncIsOff() noexcept;
void SectionRestore(const char* why) noexcept;
// Our Sam's and the partner body's places as the newest enemy tick read them (false: none). Game thread.
bool SamPlace(double (&p)[3]) noexcept;
bool PartnerPlace(double (&p)[3]) noexcept;

// P1b (round 17, docs/enemy-sync.md 10; session.ini enemy_owner): ownership by proximity. The host decides at 2 Hz: an enemy
// within 40 m of the guest, the host 15 m farther and beyond 25 m, calm (its phase and its camp's Normal), undamaged, not held, no
// cutscene, is handed to her game (SCB1 OWN: the host freezes its copy first and follows her SEN1 / SEP1 frames; she teleports her
// mirror to the host's place, sets its phase and releases it: her AI runs it, it notices, targets and shoots at her Sam, and her
// hits on it are real). Back by proximity (calm, after a 10 s hold): she is beyond 60 m or the host within 20 m. Forced back
// (whatever its phase): her silence 3 s, it unrealized or held there, beyond enemy_mirror_radius + 20 m, no OWNACK in 3 s, a
// refusal, an outcome, enemy_own. Any reset (a world, the link, the gate, the switch, a fault, a host save) makes every enemy the
// host's at once (a new generation). The host's copy comes back with her phase raised into it (RisePhase, capped at Caution);
// health is not carried.
// Game thread: ecombat hands it the SCB1 types 3 OWN, 9 OWNACK and 10 OWNRESET it drains (handled on the next tick); round 45
// (M11 G87): and type 13 IDMP, the host's per-GUID id table.
void QueueOwnMessage(const std::uint8_t* bytes, std::size_t size) noexcept;
// Round 45 (M11 G87, docs/enemy-sync.md "Round 45: the per-GUID id table"): this game keys the open world's enemies by the per-GUID
// id table (enemy sync installed with enemy_idtab=1): its scene CAPS say kCap2EnemyIdtab. Any thread (read once at install).
bool TakesIdtab() noexcept;
// Round 45 (M11 G90, docs/enemy-sync.md "Round 45: corpses and lethal rounds"): this game takes / sends the host's corpses (enemy
// sync installed with enemy_corpses=1): its scene CAPS say kCap2EnemyCorpse. Any thread (read once at install).
bool TakesCorpses() noexcept;
// Round 45 (M11 G100, docs/enemy-sync.md 36): this game takes / sends the carried down MULEs (the CORPSE entries flagged kCorpseDown;
// enemy sync installed with enemy_corpses=1 and enemy_carry=1): its scene CAPS say kCap2EnemyCarry. Any thread (read once at install).
bool TakesCarry() noexcept;
// Round 45 (M11 G95, docs/enemy-sync.md 38.3): this game takes / sends her camp alerts (ALERT, SCB1 type 15; enemy sync installed with
// enemy_camp_alert=1): its scene CAPS say kCap2EnemyAlert. Any thread (read once at install).
bool TakesAlert() noexcept;
// round 45 (M11 G90): the guest: is this entity one of the enemies she owns (the id), and does she own any now (hook-safe reads of the
// published set)
bool OwnedIdOf(std::uintptr_t entity, std::uint32_t* id) noexcept;
bool AnyOwned() noexcept;
// P1c (round 21): the host relays its hits on a frozen copy of hers (enemy_owner_hits); the guest applies them to the one she owns
bool OwnRelay() noexcept;                    // ownership on and enemy_owner_hits (the host's capture of its followers' hits)
bool OwnedHere(std::uint32_t id) noexcept;   // the guest owns it now
// Round 24 (the M2 probe P2), any thread: the hits on our Sam by an enemy we own (the guest's "an owned enemy hit our Sam"
// attribution: the attacker, its weapon's holder or its weapon instance's holder), per attacker id since the start (id 0: all of
// them; at most 16 ids are told apart).
unsigned OwnedHitsOn(std::uint32_t id) noexcept;
// Round 24, game thread: an enemy's camp in OUR world: its phase (+0x110), its CP's id and phase (+0x210, read live when the CP
// actor is known, else the 2 Hz walk's), and the other members of that CP here: frozen copies (mirrors or the host's followers),
// owned here (the guest) or running here. False when the enemy is not ours to read; cp_id 0: in no camp list (or not walked yet).
struct CampView {
    std::uint8_t phase = 0xFF, cp_phase = 0xFF;
    bool cp_live = false;  // cp_phase read now (else the walk's)
    bool single = false;   // the host: handed over alone (enemy_own <id> 3)
    std::uint32_t cp_id = 0;
    unsigned members = 0, frozen = 0, owned = 0, running = 0;
};
bool CampViewOf(std::uint32_t id, CampView* out) noexcept;
// Round 25 (docs/enemy-sync.md 14.18), game thread: the camp of <id> in this game: its CP actor (0 when unknown or not a CP camp)
// and its other members as the camp walk lists them (state 0 running here, 1 a frozen copy, 2 owned here; phase as PhaseOf).
// False: <id> is no enemy here.
struct CampMember {
    std::uint32_t id = 0;
    std::uintptr_t actor = 0, entity = 0;
    std::uint8_t state = 0, phase = 0xFF;
};
inline constexpr unsigned kCampOfMax = 24;
struct CampOf {
    std::uint32_t cp_id = 0;
    std::uintptr_t cp = 0;
    unsigned n = 0;
    CampMember m[kCampOfMax];
};
bool CampOfId(std::uint32_t id, CampOf* out) noexcept;
// Round 27 run 2 (game thread; the L1 probe's re-calm): the camp walk now, also with ownership off (enemy_owner=0: nothing else walks
// the camps; its byte checks run at enemy init either way). False: the camp checks failed (no walk).
bool CampWalkNow() noexcept;
// Round 27 M4, take first (the host, game thread; enemy_target_pick bit 64, docs/enemy-sync.md 16.7): MULE `id` is a member of a
// calm host camp that erules::CampTakeFirst holds for her take (the last 2 Hz camp walk, within 1.5 s; ownership live): her
// partner stimulus is refused for it until the take. `info` its camp's CP id (the camp key's low half) and the distances.
struct TakeFirstInfo {
    std::uint32_t cp = 0;
    double d_h = -1, d_g = -1;
};
bool TakeFirstOf(std::uint32_t id, TakeFirstInfo* info = nullptr) noexcept;
// Round 27 M4: ownership live (both beacons carry kPartCamp; game thread)
bool OwnOn() noexcept;
// round 25 e F1 (guest, game thread, her take before the unfreeze): <id>'s copy turned in place to `yaw` (radians). 1 done, 0 not
// done (no realized copy), -1 the teleport faulted
int TurnInPlace(std::uint32_t id, std::uintptr_t actor, float yaw) noexcept;
bool Camp(const double (&v)[3], char* msg, std::size_t cap) noexcept;  // enemy_camp <op> <id> <k> (hidden runs)
// Round 23 (docs/enemy-sync.md 14), game thread: the tie-up relay's pose hold on our frozen copy of <id> (either game: the guest's
// mirror of a host enemy, the host's follower of one she owns). While held, the copy's transform writes and its SEP1 pose apply
// pause (its pose slot captures the copy's own animation instead); it ends after ms (the timeout: "re-posed") or at ReleaseHold,
// and the owner's frames are blended back in over 250 ms. HoldCopy: false when <id> is no frozen copy here.
bool HoldCopy(std::uint32_t id, double ms, const char* why) noexcept;
void ReleaseHold(std::uint32_t id, const char* why) noexcept;
bool Holding(std::uint32_t id) noexcept;
// The partner's newest SEN1 sample for <id> as an erules::Defeat (its defeat bits; dead from kDead; 0 none or no sample).
std::uint8_t PeerDefeat(std::uint32_t id) noexcept;
// Our frozen copies now (either game): ids, actors and entities, at most cap.
unsigned FrozenCopies(std::uint32_t* ids, std::uintptr_t* actors, std::uintptr_t* entities, unsigned cap) noexcept;
// Round 49 (r12-health, game thread): the guest's enemies she owns now (her copy runs it): ids and actors, at most cap (0 on the host).
unsigned OwnedCopies(std::uint32_t* ids, std::uintptr_t* actors, unsigned cap) noexcept;
// round 28 T1: <id>'s copy is kept seated in a V3 truck here (hidden and asleep; her rounds never reach it): the debug actions'
// nearest / first frozen-copy picks skip it (an explicit id still takes it). Game thread.
bool SeatedCopy(std::uint32_t id) noexcept;
// enemy_own <id | 0 the nearest the host owns to the partner | -5 the nearest the guest owns> <1 host | 2 guest | 3 guest alone |
// 4 host (a single back)> (the host; real games too since round 26, docs/enemy-sync.md 14.19): a forced hand-over (reason 7) of its camp (1 / 2; the rules apply again
// afterwards: the 15 s hold), or (round 24) of that one enemy alone (3), its camp held out of the camp decisions until it is
// given back (4, or 1 on a single take).
bool Own(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// Round 23 D (docs/enemy-sync.md 14.10), game thread: one of this game's enemies by its actor id, for the truck lines of the shared
// vehicles: its camp ("cp 04004", "loose 21A3F"; "-" when the camp walk has not listed it) and its seat (+0x3C0 with the ride-field
// byte checks, else -1). False when the sync is off or the id is not one of our enemies (camp "-", seat -1).
bool MuleRideInfo(std::uint32_t actor_id, char* camp, std::size_t cap, std::int32_t* seat) noexcept;
// Round 23 E (the M2 probe P6, docs/enemy-sync.md 14.11), game thread: a MULE actor's ride fields (+0xE20 the vehicle actor id, +0x3C0
// the seat) with their byte checks (run here once when enemy_mirror_vehicle=0 left them unchecked). False: not read.
bool RideFields(std::uintptr_t actor, std::uint32_t* e20, std::int32_t* seat) noexcept;

bool Probe(int op, const double (&v)[3], char* msg, std::size_t cap) noexcept;  // game thread (a debug action)
// The probe's picked MULE's entity while it is still the same realized actor (else 0): the shots' aimed test (hidden runs).
std::uintptr_t PickedEntity() noexcept;

// ---- Round 35 S1 (boss_share.cpp; docs/enemy-sync.md "Round 35 S1: shared Cliff"), game thread, every call SEH-guarded:
// BossShareCheck  once: the boss lever's 7 checks plus PostToActor, the Occupied ctor and vtable, the actor teleport and
//                 Entity_ExportedSetWorldTransform ("[boss] share byte checks: n/m ok")
// BossLeverRunning a boss lever or its pending restore (boss_share keeps off his actor meanwhile)
// BossIsRealized  his vtable, in use, the same id, realized with that entity, the entity not being removed
// BossSameNow     his vtable, in use, the same id (the actor's memory is still his; realized or not)
// BossRealizedNow BossSameNow, realized (state 2) with some entity that is not being removed
// BossOccupied    MsgGameActorSequenceOccupied{on} posted to his id (handled at once)
// BossFlags       his +0x1F8, +0x88, state +0x1F4, phase +0x1FC, life +0x160 (false: not a Cliff actor)
// BossPlace       his vt+0x10 then Entity_ExportedSetWorldTransform at (pos, yaw) (the lever's per-tick set)
// BossTeleport    the actor teleport (a jump beyond 10 m)
// BossShow        +0x88 bits 0 / 1 in `bits` undone (his vt+0x48 / vt+0x50)
// BossStopKind    eprobe::BossStop now (0 none, else unload / area / cutscene)
// BorrowBossSlot  one enemy pose slot (PoseAlloc::kBoss, a free one only, it yields to any MULE take) set to capture / apply on
//                 `sm`; -1 none. BossSlotHeld: still ours on `sm`. ReturnBossSlot: off and free (when still ours).
// Round 35 S2: `cls` (boss::Class: 1 Cliff, the default; 2 Higgs) picks the class's vtable and fields. Higgs: BossFlags' f1F8 is
// his +0x150 (Occupied: 0x20), state 0, phase his u8 +0x154, life +0x158; BossPlace needs his vt+0x10 to be the generic
// transform copy 0x1422F8AA0. BossHiggsCheck: his byte checks (the vtable slots, SetHidden / SetSleeping, the Occupied handler,
// and the shared sites), logged once. BossSetHidden: +0x88 bit 0 set or cleared through his own vt+0x48 (the hidden follow).
bool BossShareCheck() noexcept;
bool BossHiggsCheck() noexcept;
bool BossLeverRunning() noexcept;
bool BossIsRealized(std::uintptr_t actor, std::uint32_t id, std::uintptr_t entity, int cls = 1) noexcept;
bool BossSameNow(std::uintptr_t actor, std::uint32_t id, int cls = 1) noexcept;
bool BossRealizedNow(std::uintptr_t actor, std::uint32_t id, int cls = 1) noexcept;
bool BossOccupied(std::uint32_t id, bool on) noexcept;
bool BossFlags(std::uintptr_t actor, std::uint32_t* f1F8, std::uint32_t* a88, std::int32_t* state, std::int32_t* phase, float* life, int cls = 1) noexcept;
bool BossReadPlace(std::uintptr_t entity, double (&pos)[3], float* yaw) noexcept;
bool BossPlace(std::uintptr_t actor, std::uintptr_t entity, const double (&pos)[3], float yaw, int cls = 1) noexcept;
bool BossTeleport(std::uintptr_t actor, std::uintptr_t entity, const double (&pos)[3], float yaw, int cls = 1) noexcept;
bool BossShow(std::uintptr_t actor, std::uint32_t bits, int cls = 1) noexcept;
bool BossSetHidden(std::uintptr_t actor, bool hidden, int cls) noexcept;
int BossStopKind() noexcept;
int BorrowBossSlot(std::uintptr_t sm, bool capture) noexcept;
bool BossSlotHeld(int k, std::uintptr_t sm) noexcept;
void ReturnBossSlot(int k) noexcept;
// Round 35 puppet Build 1 (boss_puppet.cpp; docs/enemy-sync.md section 33): the puppet's apply slot on `sm` (PoseAlloc::kPuppet:
// a free slot below slot 7 only, never yields to a MULE); -1 none. PuppetSlotHeld: still ours on `sm`. ReturnPuppetSlot: the slot
// off (SetEnemySlot(k, 0, off): waits out a detour in it), then free. PlaceWithYaw: `cur` turned about the up axis to `yaw`, at
// `pos` (the boss lever's XfFromYaw; keeps the game's row convention and any tilt).
int BorrowPuppetSlot(std::uintptr_t sm) noexcept;
bool PuppetSlotHeld(int k, std::uintptr_t sm) noexcept;
void ReturnPuppetSlot(int k) noexcept;
game::WorldTransform PlaceWithYaw(const game::WorldTransform& cur, const double (&pos)[3], float yaw) noexcept;

}  // namespace st::esync
