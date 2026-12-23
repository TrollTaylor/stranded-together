# Enemy sync (P0 done: the census; round 15: R1 foundations, the P1-0 freeze probe, ship A: the players' shots; round 16: the drop at the bullet, P1a mirrors and the enemy shots; round 17: P2, her hits and the outcomes; P1b, ownership by proximity, off by default)

Co-op in Death Stranding means both players see the same MULEs, Demens, warriors and BTs, and what one player does to them
the other sees. Today each game runs its own enemies: the guest's world is a copy of the host's save (the host-held save
session, [coop-session.md](coop-session.md)), so the same camps exist in both, but their AI, their alert, their hits and their
deaths are separate. This document is the plan for changing that, phase by phase, and the record of what each phase proved.

Status: **P0** (the census) is implemented and run (section 3): both worlds have the same 150 MULEs with the same GUIDs and
actor ids, placed identically, but their patrols run out of step and their AIs drift apart. **Round 15** (section 7) built the
foundations of the plan's R1 (the shared Sam damage detour, the bullet Enqueue detour, link channel 6 "combat" with the pack
order, the SEH1 beacon and the combat frame queues), ran the two probes (P3-0 shots, P1-0 freeze) and built **A: the players'
own shots** on the other screen (`shots_sync`; off after the round 15 review, **on by default since round 16**: a replay's
hits are dropped at the bullet before anything of the watcher's world takes them, section 7.5). **Round 16** built **P1a**
(section 8, `enemy_sync`, on by default with `host_save=1` since round 16b, 8.9): the host owns every enemy, the guest's copies near her are frozen, driven and posed
from the host's frames (within 0.07-0.56 m at p95 in the census), never hurt her or fire themselves, and the host MULEs'
rounds are replayed on her screen from the mirrors (and may hurt her own Sam). **Round 17** built **P2** (section 9,
`enemy_hits`, on with enemy sync): her hits on a mirror are dropped in her world and sent to the host, which applies them to its
own MULE with the game's own damage path; the outcome (faint, sleep, restrained, dead) comes back and her mirror lies with the
host's. **P1b** (section 10, ownership by proximity) is built and off by default (`enemy_owner`): its gate has not passed.

Sources: the round-10 research (Ghidra on ds.exe Director's Cut, PE timestamp 1706443442), the MGSV mod's enemy-sync history
(`ref-ddt/docs/world-sync-design.md` 4.x and 7.8-7.33), and this mod's own vehicles (section 23 of
[real-partner-body.md](real-partner-body.md)).

## 1. What decides the design

1. **The game's AI only perceives the local player.** A MULE's targeting, the odradek marking and a gazer's noticing all read
   the local Sam. The MGSV mod spent five rounds (7-11) trying to make guards see the partner body (per-soldier perception,
   told sight) and never got it reliable. So an enemy fights the player of the world that simulates it.
2. **Two AIs on one enemy drift apart.** In MGSV the two copies of a guard were 8.7 m apart at the median and up to 95 m,
   and corrections fought the local AI. So exactly one world simulates each enemy; the other world's copy must not think.
3. **This mod already solved the same problem for vehicles**: one real entity per world, bound by identity (game-actor id plus
   placement GUID), an owner that simulates, a follower driven by the owner's stream, the host winning ties. Mean follower
   error 0.05 m. Enemy sync copies that model.

## 2. What the game provides

### 2.1 Identity and lookup

- **Game actor registry** `[0x147BBB8C0]`: +0x440 group count, +0x448 groups, +0x4B0 the type limit. A group: vt+0x38 its actor
  type, +0x30 first slot, +0x40 count, +0x48 the actor array. An actor id is `type << 13 | slot` (`0x1FFFFF`,
  `[0x144AF1150]`, = none). `0x1422FA980(reg, id)` returns the actor (null unless +0x20 "in use");
  `0x1422FB870(reg, id, msg, immediate)` posts a message to it (RemoveAllMules does this for every member).
- **An actor** (the same head as the vehicle units of section 23): +0x08 id, +0x20 in use, +0x24 state (2 = its entity is in
  the world), +0x28 its own world transform (vfunc +0x18 is `lea rax, [rcx + 0x28]`, `0x141A87230`), +0x68 entity ref
  (entity = ref - 0x20), +0x8D the low-LOD byte (ForceLowLodNpc).
- **MULEs, Demens and warriors** are actor type 1 (`id & 0x1FE000 == 0x2000`, SetSequenceOnlyMule `0x142B2FA63`). Their class
  is `DSMuleGameActor` (size 0x10C0): +0x110 / +0x114 the alert kept while not in the world (MsgDSSetKnowledge `0x142AE72E0`
  writes 3 or 5 and 100.0, and skips an actor in the world), +0x124 bit 12 sequence-only, +0xEA4 bits 13 / 14 a sequence
  requires / occupies it, +0xEA8 bit 12.
- **NPC manager** `[0x147BF29B8]`: maps a 16-byte GUID from the level data to an NPC record (`0x142B7F880`). The main map at
  +0x78 (0x18-byte slots: u32 hash = crc32c | 0x80000000, GUID at +4, kind at +0x14; capacity at +0x84) gives the kind; kinds
  0..5 live in per-kind managers `[mgr + 8 + kind * 8]` whose map is at +0x18, kind 6 in the map at +0x48 (0x20-byte slots:
  hash, GUID at +8, the record at +0x18). A record: +0x00 kind, +0x08 an entity ref (records without an actor), +0x20 the
  actor id. A second map (+0x68, 32-bit keys) serves the scripts' short ids (`0x142B7F9D0`).
- **MULE manager** `[0x147BF09D8]`: +0x30 / +0x38 its members (member +0x20 = actor id; 150 in the 100 % save), +0x1A0 /
  +0x1A8 / +0x1AC the killed records (0x28 each), cleared by the resurrect body `0x142B168F0`.
- **From an entity**: DSMuleComponent (+0x48 entity, +0x58 its DSMuleGameActor, set by MsgSetGameActorId `0x142B08040`).
- **Dead**: entity +0x88 bit 7 (Entity_ExportedIsDead `0x142362C80`).

### 2.2 Script exports

| Export | Address | Effect |
|---|---|---|
| SetSequenceOnlyMule(guid) | `0x142B2FA40` | actor +0x124 \|= 0x1000, +0xEA8 \|= 0x1000, vt+0x48(1), vt+0x50(1); one-way |
| SetNpcIndividualPhase(guid, b) | `0x142B9FCB0` | posts MsgDsAiAction to the actor (or to the record's entity) |
| ForceLowLodNpc(guid, b) | `0x142BF7850` | actor +0x8D = b |
| RemoveNpcFromWorld | `0x142BF78A0` | |
| IsGazerNoticingPlayer / EnableRespawnGazers / ResetAllGazers | `0x1429A7210` / `0x1429A71D0` / `0x1429A7220` | |
| GetActiveCatcherHealth | `0x142A910A0` | |
| CreateBullet | `0x14294AD40` -> `0x14294D340` | origin, target point, target actor id, u16 attack id, speed, flags |

### 2.3 Freezing a copy, damage, bullets, BTs

- **Freeze lever (unproven)**: MsgGameActorSequenceOccupied (vtable `0x143CFC0B8`, +0x10 occupied) is the engine's own "a
  sequence owns this actor". The MULE actor's handler `0x142AC3090` with occupied = 1 sets +0xEA4 bits 13 / 14 and turns
  the AI off through vt+0x50(0) / vt+0x48(0); occupied = 0 restores. DSMuleComponent `0x142B07F40` and DSNpcWeaponComponent
  handle the same message.
- **Damage**: MsgDamage (vtable `0x143D07E38`, 0x110 bytes, msg+0x20 the DamageInfo: +0x28 attack ref, +0x78 amount, +0x80 hit
  point). DSMuleDamageComponent's handler `0x142B020F0` resolves the attack (`0x14294DD50`: +0x0C u16 attack id, +0x18 the
  attack resource) and queues 0x90-byte entries at component+0x50. Health and stun are not located yet. An attack context:
  `0x14298AC90(owner entity or 0, u16 attack id)`; delivery to exactly one receiver: the query `0x1429934E0` that
  `partner_tackle.cpp` already uses. Attack ids: EDSAttackId 0..0x6F (BolaGun 0x1E, EnemyAssaultRifle 0x56,
  DemensAssaultRifleBullet 0x6A) and the extended list 0x71..0x18C (PlayerComboA_0..2 0x117..0x119, MuleKick 0x16F,
  MuleTackle 0x171, GazerDrag 0x12D, VehicleTackle 0x157).
- **Outcomes**: EDSNpcDefeatType {0 Dead, 1 Faint, 2 Sleep, 3 Restrained, 4 Dying}, EDSMulePhase {0 Normal, 1 Return, 2 PreCaution,
  3 Caution, 4 Evasion, 5 Alert} (round 17, 9.0), EDSMuleStance {Sneak, Caution, Alert}, EDSMuleType {Normal, Friendly, Demens, Warriors_Particle}.
- **Bullets**: one enqueue for every bullet, `0x142916860(DSBulletSystem [0x147BEB108], rec 0xF0)` (at most 16 a frame, 5
  callers including CreateBullet). Sticky bullets, the bola rope and thrown items are entities of their own
  (DSStickyBulletEntity, DSBolagunRopeEntity, DSThrowable).
- **BTs**: the gazer manager `[0x147BEBEC0]`, DSGazerGameActor, DSHunterMember / CrowdComponent, the DSCatcher* components,
  DSTarMeshOnTerrainComponent. Their skeletons are not Sam's 77 joints (a gazer has 81).

## 3. P0: the census (done)

### 3.1 What it does

`action enemy_census <tag> [radius_m] [flags]` (`native/mod/enemy_census.{hpp,cpp}`, [debug-actions.md](debug-actions.md)
"Enemy census") walks the registry and the NPC manager's GUID maps and logs, for every type-1 actor: id, class, state,
GUID, NPC kind, place (its own transform, else its entity's), heading, distance to our Sam, entity, dead flag, low-LOD byte,
and the DSMuleGameActor fields. A summary carries two fingerprints that are the same on both games for the same set: `ids`
(FNV-1a over the sorted actor ids) and `guids` (over the sorted GUIDs). It reads the registry, the NPC maps and the actors
with ReadProcessMemory only and writes nothing; the only game functions it calls are the mod's usual guarded getters for
our own Sam (GetLocalPlayerEntity, EntityGetWorldTransform) for the distances. The pure part (ids, the hash-map slots, the GUID text, the fingerprint, and `Compare`: two censuses matched by
GUID with a position guard, the identity rule P1 will use) is tested in `st_enemy_census_tests`.

### 3.2 Byte checks

18 code sites and 4 RIP globals, all read in Ghidra, checked on first use: the registry lookup `0x1422FA980` (two parts), a
caller's registry global and actor +0x68 `0x1422D6268`, ForceLowLodNpc `0x142BF7850` (the NPC manager global, record +0x20,
actor +0x8D), the NPC GUID lookup `0x142B7F8B4` / `0x142B7F8FE`, the two map finds `0x141B03880` / `0x141B03904` /
`0x141B039A0`, SetSequenceOnlyMule `0x142B2FA58`, MsgDSSetKnowledge `0x142AE72E0`, IsDead `0x142362C80`, the actor transform
getter `0x141A87230`, the MULE manager's members `0x142B140DE` / `0x142B140FA` / `0x142B14140`, its killed records
`0x142B16932` and global `0x142B64420`. A core mismatch (registry, NPC maps) turns the census off with one line
(`[enemy] census off: ...`); any other mismatch drops only its fields.

### 3.3 The T0 run

`tools/testenv/scenarios/two-games-enemy-census.txt`: two games on the launcher's own Local test files (host_save), both Sams
at the MULE Camp Southwest of Lake Knot City (the guest 4 m beside the host), the census on both games at the same moment:
tag 1 at +0 s, tag 2 at +30 s; then both games resurrect every MULE in their own world (`dev_enemies 1`) and census again: tag
3 at +0 s, tag 4 at +30 s.

### 3.4 Results

Run `build-testenv\runs\20261123-110115-two-games-enemy-census` (pass; saves unchanged, restored, no violation, 0 cloud
uploads, 0 game-server writes, online gate ok on both games). Both games: byte checks 22/22, each census 15-64 ms. The
comparison was made from the two logs with a script (the `[enemy] tag=N eNNN` lines, matched by GUID).

**Identity: the same in both worlds.**

| | host | guest |
|---|---|---|
| actor registry | 18 groups, 2918 actors in use | 18 groups, 2941 |
| type-1 actors (all `DSMuleGameActor`) | 150 | 150 |
| with a GUID in the NPC map | 150 | 150 |
| NPC map | 173 GUIDs (kind 0: 150, kind 4: 22, kind 5: 1), every record with an actor | the same |
| MULE manager | 150 members, all of them in the registry, 0 killed records | the same |
| fingerprints (tags 1 to 4) | ids `40624894`, guids `55AD7620` | ids `40624894`, guids `55AD7620` |

- All 150 GUIDs match, and every matched pair has **the same actor id** (150 / 150), the same state, the same dead flag, at
  every tag. The ids are a usable key on their own; the GUID is the proof.
- The other actor types are not all equal: cargo (`DSBaggageGameActor` 1571 vs 1576), delivery points (1124 vs 1143), carts
  (18 vs 17); and after `dev_enemies 1` the guest had 20 trucks (`DSVehicleTruckGameActor`) to the host's 16: the resurrect
  gave the guest's MULEs 4 trucks the host's world did not make (MULE trucks are P5 and meet `vehicle_share`).

**Places: the same where they were placed, not where they move.**

| tag | matched | place difference p50 / p95 / max | > 5 m | the 21 / 17 in the world (near the camp) |
|---|---|---|---|---|
| 1 (+0 s) | 150 | 0.00 / 13.2 / 18.9 m | 17 | p50 0.13 m |
| 2 (+30 s) | 150 | 0.00 / 16.3 / 25.0 m | 22 | p50 4.3 m, max 25.0 m |
| 3 (resurrected, +0 s) | 150 | 0.00 / 13.3 / 18.7 m | 18 | p50 0.00 m |
| 4 (+30 s) | 150 | 0.00 / 13.3 / 18.5 m | 18 | p50 0.14 m, max 8.6 m |

- About 120 MULEs stand where the level puts them, to the centimetre, in both worlds.
- 29 move in 30 s (up to 98 m). The patrols that are **not** in the world (state 0) still move in both worlds, along the same
  path at 1.11 m/s, but the guest's are **12 s (and 16-17 s) behind** the host's, the same lag for every patrol of a group:
  their clock starts at the world's load, and the guest's world loaded later. Nothing corrects it.
- The MULEs in the world at the camp (66-160 m from the Sams) start at the same spot and **diverge by up to 18 m within
  30 s** once their AIs run separately (tag 2; over every MULE in the world, some up to 650 m away: p50 4.3 m, max 25 m). After the resurrect, with both Sams still and invulnerable, they stayed within 1.7 m in 30 s.
- The anim census on the host: a MULE (`ds/entities/npc/mule/pe_mule`, `Mule_Light_Mule`, AIEntityType Humanoid) uses
  **Sam's own Skeleton object** (77 joints, layout `BE39C83F`): the STJ1 pose codec carries a MULE's pose unchanged.

**What this means for P1.**

- The guest needs no identity table: after a load both sides send the `guids` fingerprint (and the count) once; equal means
  "actor id = the same enemy". A mismatch falls back to IDTAB (4.5).
- Freezing only the enemies in the world is not enough: the unrealized patrols are already out of step by the guest's load
  delay, so an enemy that comes into the guest's world appears at the wrong place. P1a must also place the guest's
  unrealized copies from the host's state (2 Hz is plenty at 1.1 m/s), through the game's own actor transform setter (actor
  vfunc +0x40, the call `0x142B5BAE0` uses), not by writing +0x28.
- Within a camp two AIs drift 4 m at the median and 18-25 m at worst in 30 s: mirroring (or the puppet fallback) is
  required, as the MGSV numbers said.

## 4. The design (P1 onward)

### 4.1 Owner and mirror

Each enemy has one **owner world** that runs its AI. The host is the default owner, and outcomes are final on the host (its
save keeps them). In the other world the enemy is a **mirror**:

- its AI frozen with MsgGameActorSequenceOccupied{1}, posted through `0x1422FB870(reg, id, &msg, 1)`;
- its transform set every tick with `EntitySetWorldTransform` (`0x142361EA0`), with MsgEntityTeleported and the vehicle
  correction bands if the mover fights it;
- its pose written by the existing animate hook (`0x1423AA540`) from STJ1-coded joint frames (the MULE rig is expected to be
  default_male, 77 joints, Sam's layout: the T0 anim census checks it);
- a lease: no frame for 1.5 s releases it (Occupied{0}). Never freeze an actor a real sequence holds (+0xEA4 bit 14 set without
  us), never release one the mod did not freeze.

**Fallback, the first one to try if the freeze does not hold**: do not freeze the guest's copies at all. Take them out of the
guest's world (RemoveNpcFromWorld) or keep them low-LOD and hidden (ForceLowLodNpc plus hiding the entity), and draw each
host-owned enemy as a **puppet** through the partner-body pipeline (a cutscene-actor body of the same character, posed from the
owner's joint frames). This removes the "AI fights the transform" risk entirely, at the cost of the guest's world having no
real enemy there (hits on a puppet go to the owner, P2).

### 4.2 Identity

The key is the NPC GUID (level data, the same in both worlds because the guest loaded the host's save), with the actor id as a
cross-check. A GUID match is mirrored only when both places agree within 5 m (`Compare`'s guard); a mismatch is never mirrored
and is logged. Tables reset on every load and every private-room visit (the world epoch, as SWS1).

### 4.3 Ownership (P1b; computed by the host, pure and unit-tested)

- The guest takes an enemy when her Sam is within 40 m of it, at least 15 m nearer than the host's Sam, and it is not in
  caution on the host.
- It goes back when she is more than 60 m away, or the host is within 20 m and not engaged.
- Each decision holds 10 s; the host wins ties; epochs as VOWN (section 23).
- Handover carries transform, phase, stance, health / stun and defeat; the new owner teleports its copy, applies
  `SetNpcIndividualPhase` and the health, then unfreezes.

Consequence (documented for players): an enemy chases and hits only its owner's player. On the other screen it is seen going
after the partner. The non-owner can still damage it (P2).

### 4.4 Phases

| Phase | What | Gate run |
|---|---|---|
| P0 | the census, GUID identity, byte checks (done; section 3) | `two-games-enemy-census` |
| P1a | the host owns everything; the guest freezes and drives mirrors of the realized enemies within 250 m of her (state 10 Hz; the rest 2 Hz round-robin; poses for the nearest 6 at 10 / 5 Hz; 4.7) | `two-games-enemy-mirror`: placement error p50 < 0.3 m, p95 < 1 m; frozen copies send no attack messages; the lease releases when the guest leaves |
| P1b | proximity ownership and handover (4.3) | the same run: ownership flips when the guest walks to the far side of the camp |
| P2 | damage and outcomes: on the non-owner a detour on DSMuleDamageComponent MsgDamage (`0x142B020F0`) or Humanoid MsgDamage (`0x143744380`) drops the mirror's damage and sends HIT {key, attack id, amount, hit point, direction}; the owner applies it with `0x14298AC90(0, id)` and the single-receiver query; OUTCOME is host-final, ordered Normal < Restrained < Sleep = Faint < Dead (the first terminal state wins); phase synced escalation-only (`SetNpcIndividualPhase`) | a debug `enemy_hit <attack id>` on the nearest mirror: HIT, HITRES, OUTCOME on both. **Built in round 17 (section 9), changed**: OnHit `0x142349A10`, not the Humanoid handler; the bullet's own path (M1), not the query; down is not terminal, a mirror is never released for a death animation (9.0) |
| P3 | projectiles: a hook on the bullet enqueue `0x142916860` turns bullets of our Sam and our owned enemies into FIRE events; the other world replays them through `0x14294D340` (same attack id, origin, target point, target actor), so trails and impacts are the game's own; replayed bullets damage only the receiver's own Sam (the victim decides, as vehicle hits) and enemies only in their owner world. P3b: grenades, blood grenades, bola and strand after a census of their spawn paths | a fire-replay run: the impact seen, no damage to the partner from the shooter's replays |
| P4 | BTs: each world keeps its own BT field; sync the field cleared / respawned, capture events (notice, cosmetic tar), the catcher owned by the caught player's world, a voidout as a shared game over; mirroring a catcher needs a pose codec for other joint counts | |
| P5 | lethal play: Demens deaths, corpses and necrosis (voidout risk), MULE trucks (they meet `vehicle_share`), reinforcements (`RequestMuleReinforce`), cargo stolen into MULE postboxes | |

### 4.5 Wire formats (P1+; none exists yet)

| Frame | Channel | Contents | Bandwidth |
|---|---|---|---|
| SEN1 | unreliable, owner -> other | `'SEN1' \| u32 seq \| u32 sender_ms \| u16 world epoch \| u8 n`; per enemy 24 B: `u16 key \| u8 flags (phase 2b, stance 2b, defeat 3b, moving) \| u8 owner epoch \| i32 xyz mm \| u16 yaw \| i16 vx, vz cm/s \| u16 anim hint` | 16 enemies x 10 Hz = 3.9 KB/s |
| SEP1 | unreliable | the STJ1 joint body (497 B) with a u16 key | adaptive, capped at 24 KB/s (6 posed enemies) |
| SFX1 | unreliable | about 32 B a shot: shooter key, attack id, flags, origin mm, direction, speed, target key and offset | a rifle burst about 0.3 KB/s |
| SCB1 | reliable, a new channel 6 "combat" (`kReliableChannels` 6 -> 7 in `native/include/stcoop/link_protocol.hpp`) | HELLO {parts: mirror, damage, fire, bt}, IDTAB {key <-> GUID16, kind, actor type; chunks of 40}, OWN {key, owner, epoch, handover state}, HIT, HITRES, OUTCOME {key, defeat, ver, cause, pos}, PHASE {key, phase, ver}, RESYNC | under 1 KB/s steady |

The key is the actor id when both sides' `guids` fingerprints and counts are equal (3.4, 4.7: no table is needed); only
on a mismatch is it a u16 index into the IDTAB the host then sends after every load. `session.ini enemy_sync` (default 0) switches it on;
HELLO part bits let a newer build talk to an older one with the parts both have.

### 4.6 Files (implementation rounds)

- New: `native/mod/enemy_wire.{hpp,cpp}` (pure codecs), `native/mod/enemy_rules.hpp` (ownership, outcome order, leases),
  `tests/enemy_wire_tests.cpp`; `native/mod/enemy_sync.{hpp,cpp}` (freeze, transform, ownership), `enemy_combat.{hpp,cpp}`
  (the MsgDamage detours, HIT apply), `enemy_fire.{hpp,cpp}` (the bullet hook and replay).
- Factored out: the pose capture / apply registration from `real_body.cpp`'s animate hook (for enemy models); the
  single-receiver damage query from `partner_tackle.cpp`.
- Changed: `link.{hpp,cpp}`, `link_protocol.hpp` (channel 6, the frames), `config.hpp` (`enemy_*` keys),
  `docs/debug-actions.md` (`enemy_sync`, `enemy_hit`).

### 4.7 The recommended P1 (from the T0 result)

1. **P1-0, one probe run before any wire code**: on the guest, freeze one realized MULE with MsgGameActorSequenceOccupied{1}
   (a hidden-run debug action, posted through `0x1422FB870`), set its transform for 10 s, then release. Gates: it stays where
   it is put (< 0.3 m), it does not attack, it plays its pose, and Occupied{0} gives its AI back. If any gate fails, P1 uses
   the puppet path (4.1).
2. **P1a, host-owned everything, no ownership yet**:
   - HELLO carries `enemy_sync` parts, the count and the `guids` fingerprint; equal fingerprints = key by actor id.
   - SEN1 from the host: the enemies within 250 m of the guest at 10 Hz (realized) and the rest of the 150 at 2 Hz in a
     round-robin (about 4 KB/s in all).
   - The guest freezes every realized copy it mirrors (lease 1.5 s), drives its transform and its pose (SEP1, the nearest 6,
     STJ1 body: the MULE skeleton is Sam's), and places its unrealized copies with the actor's own setter.
   - The guest's own MULE trucks and cargo stay as they are until P5 (logged).
   - Gate run `two-games-enemy-mirror`: placement error p50 < 0.3 m, p95 < 1 m at the camp; the guest's copies send no
     attack; tags 1 / 2 of the census agree within 1 m on both games.
3. **P1b** (ownership by proximity) only after P1a passes.

## 5. Risks

- **The freeze lever is unproven** (vt+0x48 / vt+0x50 are named by their effect only). Fallback: the puppet path (4.1).
- **The mover fights the transform.** MsgEntityTeleported plus the vehicle correction bands; else the puppet path.
- **Ids or places differ between worlds.** Match by GUID with a 5 m guard; never mirror a mismatch (the T0 run measures how
  often it happens).
- **Real sequences and cutscenes** use the same occupied flag: respect bit 14.
- **Loads and the private room**: everything resets per world epoch.
- **Saves**: guest-caused outcomes land in the host's save (intended); hidden runs are sandboxed.
- **Online gate**: no new uploads are expected (kill stats and telemetry are already dropped on the guest); every run must show
  0 game-server writes.
- **Cost**: cap the posed enemies and the bandwidth (4.5).
- **Lethal play**: necrosis can lead to a voidout (P5).
- **Asymmetric perception** is by design (4.3) and must be explained to players.
- **Unknowns**: health / stun offsets, the meaning of vt+0x48 / vt+0x50, the spawn radius.

## 6. Test plan

One hidden run per phase (docs/hidden-testing.md "Test economy"), each ending pass, saves_unchanged, restored, no violation,
0 cloud uploads, 0 game-server writes, online_gate_ok:

- **P0**: `st_enemy_census_tests` (ctest) and `two-games-enemy-census` (section 3).
- **P1**: `two-games-enemy-mirror` (gates in 4.4).
- **P2**: a run with a debug-synthesised `enemy_hit`.
- **P3**: a fire-replay run.

The area is `enemies` in `tools/testenv/test-areas.txt` (`native/mod/enemy_census.*` and the other `enemy_*` files the later
phases do not name; since the round 17 review P1a, P2 and P1b are the areas `enemy-mirror`, `enemy-hits` / `enemy-compat` and
`enemy-own`).

## 7. Round 15: R1, the probes, ship A

The plan is round 14's `enemy-design/plan.md` (R1, R1a, R1b, R2). Everything below was built in round 15 and run hidden.

### 7.1 R1: foundations (no gameplay change of their own)

- **`sam_damage.{hpp,cpp}`**: the one MinHook on our Sam's MsgDamage handler `0x14271BC00` (byte-checked: its 23-byte
  prologue; `[samdmg] off: ...` on a mismatch), created at start-up by the first client that asks (`Ensure`). The handler is
  `void(entity, msg)`: when its damage component refuses a DamageInfo it sets msg + 8 = 1 and returns; a dropped message does
  the same and the original is not called. Clients: observers (run first, may change the message) and filters (the first drop
  wins). The vehicle hits (`partner_tackle.cpp`) are its first observer, with their code and log lines unchanged (they hooked
  the same handler themselves before); the shots register the filter "shots". `View` carries the DamageInfo's attack
  reference (+0x28), context (+0x40), attacker (`Q(ctx + 0x68) - 0x20`), amount and hit point.
- **The bullet Enqueue detour** (`shot_sync.cpp`, `0x142916860`): byte checks 18/18 (the prologue, the slot layout and serial,
  CreateBullet's thunk and body, the two RIP globals `[0x147BEB0F8]` / `[0x147BEB108]`, the weapon / magazine lookups, the
  current-weapon getter, the Humanoid damage handler, and the five call sites still calling Enqueue).
- **Link**: `kReliableChannels` 6 -> 7, `kCombatChannel = 6`, `kPackOrder = {1, 2, 3, 4, 6, 5}` (PackBody and ReliableDue offer
  the channels in that order: the assets stay last; `TestCombatChannel` in `st_net_tests`); `SendCombat` / `PopCombat` (a
  queue of 64, cleared by a new session); the combat frames `SendCombatFrame` / `PopCombatFrame` for SEH1 (2), SEN1 (8), SEP1
  (16), SFX1 (32), raw bytes decoded on the game thread. Nothing is queued on channel 6 yet.
- **SEH1** (`shot_wire.hpp`, 24 B): parts bit2 "fire" is set by this build; 1 Hz for 10 s after a new link session, then every
  5 s and on every change. `[link] combat parts: ours 0x04 theirs 0x04: fire on`. Since the review the bit means "send me
  your shots": a game sets it only while it can replay them (the Sam filter registered, the NPC drop installed unless
  `shots_npc_drop=0`); otherwise `fire off (no replays here)`. The beacon's and SFX1's `world` fields stay 0: no identifier
  is shared between the two games (each game's load counter is its own), so a replay is bounded by the partner body instead
  (section 7.3, the review's item 4).

### 7.2 The probes

**P3-0, shots** (`shots-probe`, run `20261123-204732-shots-probe`, pass; two earlier runs found the corrections below):

- Sam's bullets do go through Enqueue (called from the fire path `ds.exe+0x2918FC9`, on job threads) and their record +0x20 is
  our Sam (`DSPlayerEntity`), as the plan said.
- **Correction**: Sam's records carry **attack 0** and a category at +0x5A (the non-lethal rifle: category 71); Enqueue itself
  replaces the attack from the category table (registry +0x30 / +0x38, key +0x20, attack u16 +0x38, or +0x3A with +0xD1 bit 0).
  CreateBullet refuses attack 0, so the sender resolves it the same way (the rifle: attack 0x47, 150 m/s).
- The replay (CreateBullet with weapon 45 and magazine 71, both found in the registry: 67 weapons, 133 magazines) is enqueued
  every time and its record is the original's field for field (+05, +5A, +D0, +D1 patched in; checked from the slot after
  the call). The echo stills show the replays' tracers and impacts 2.5 m to the right of our own (contact sheet: the round
  15 scratch folder `shots\sheet.png`, panels 8-9);
  the replays' own muzzle was off screen (2.5 m right of a camera at Sam's shoulder).
- **The damage identity holds**: the bullet system's slot +0x48 handle read after the enqueue equals the hit's DamageInfo +0x28
  exactly (`ref match=1 (how 0, word 0)`), and the attacker is the system's dummy owner. With the filter left out the hit
  reached our Sam (`kept (nofilter)`); with it, `dropped by the filter (ref match)`. So the replay set is the filter; the
  plan's fallback (building records ourselves) is not needed. The dummy owner was a second, weaker rule (a dummy-owned hit
  within 3 s of a replay), unused in the runs; the review removed it (every CreateBullet bullet, the game's own scripted ones
  too, belongs to the dummy): it is now only noted for the test line (`dummy owner seen=1`), never a reason to drop.
- Review note: the two test steps of the probe as run (`waitlog ... ref match=[01]`) accepted either outcome and the second
  matched the first test's line; the scenario now waits for `ref match=1 ... kept (nofilter)` and then `ref match=1 ...
  dropped by the filter (ref match)` with `waitnew`. The run's log has both lines (38.8 s and 41.2 s), so the result above
  stands; the scenario is a probe (`# select: probe`).
- Leak check: 200 replays (one attack context each): working set 4878.2 MB -> 4870.3 MB. No leak.
- The magazine effect (+0x140 at the muzzle) was passed in the runs (`shots_sound=1`); whether it is the shot's sound, and
  whether it doubles `sound_sync`'s own weapon sound, was not measured: `shots_sound` defaults to 0 since the review.

**P1-0, freeze** (`enemy-freeze-probe`, run `20261123-204901-enemy-freeze-probe`; picked MULE `02029` 64 m away, then our Sam
12 m from it; byte checks 23/23):

| lever / mode | err p50 / p95 / max | animate | release | note |
|---|---|---|---|---|
| 0 none (control) | self-moved 7.9 m | 30.0/s | moved 14.6 m, turned 43 deg | its AI walks; it fired no shot and hit nothing (a silent control) |
| 1 Occupied{1}, 1 per-tick set | 0.00 / 0.00 / 0.00 m | 15.1/s | ea4 0x2046000 -> 0x2040000, moved 22.4 m, turned 177 deg | **hold PASS, release PASS**; weapon +0x268 = 1 while frozen |
| 1 Occupied{1}, 2 per-tick teleport | 0.00 m | 12.2/s | "moved 52 m", a88 0x2 | the MULE left the world during or right after it |
| 2 Occupied + Required, 3 | (invalid) | 0/s | 0 m | no longer realized: the probe kept reading a stale entity (fixed: a test now ends `ABANDONED`) |
| 4 Occupied + Sleep, 3 | (invalid) | 0/s | 0 m | as above |

Round 35 P review: the err column was sampled right after the probe's own placement, when entity +0xC8 holds the value just
written, so its 0.00 m cannot show the mover pushing the MULE between two ticks. The probe now samples before the placement
(the motion since the last commanded place). The release column (moved 22.4 m, turned 177 deg) is unaffected.

The run ended early: our Sam had fainted (the camp's non-lethal fire; god mode 2 does not stop a faint), so the pose step was
not reached. The probe was a FAIL as a run (line 47: `teleport refused: game state: Faint`). Since the review the scenario
(`# select: probe`) refills Sam before every lever, walks him 3 s into the camp before the control, waits for each test's own
`done:` line (`waitnew`), requires `hold=PASS ... release=PASS` for lever 1 / mode 1 and fails on any lever-1 `ABANDONED`; a
MULE that unloads now also ends its test `done: ABANDONED` with the pose slot cleared (it was left armed).

**The decision for P1a** (the plan's rule, 4.3): **lever 1, Occupied{1}, with mode 1** (actor vt+0x10 and
Entity_ExportedSetWorldTransform every tick; no teleports) is the first row that held (0.00 m) and gave the AI back (Occupied{0}
plus Required{0}: bits 13 and 14 cleared, it walked and turned). Its weapon flag +0x268 was set while frozen (the NPC weapon
update returns at once: it cannot shoot). Open, for the next round's first run: **G2** (the control was silent, so "silent" is
INCONCLUSIVE: rerun with our Sam walked into the camp and kept from fainting), **G3** (the animate rate fell from 30/s to 15/s
under Occupied, below the plan's 20/s, and the written pose was not measured), and levers 2 / 4 (invalid here). The fixed probe
(the realized-state check, the topmost-ground teleport) is in the tree; `enemy_freeze` defaults to `occupied` when P1a lands.
The puppet path is not needed on this evidence.

### 7.3 Ship A: the players' own shots (`session.ini shots_sync`, default on since round 16: 7.5)

- **Sender** (the Enqueue detour, any thread): a record whose owner is our Sam is copied into a ring of 64; the game-thread
  tick turns it into a shot: origin, direction and speed from +0x60 / +0x70, the attack (resolved from the category), the
  record bytes +04 +05 +06 +58 +5A +D0 +D1 +84 +94, the weapon and magazine ids of the inventory's current weapon (instance
  +0x12, the magazine parameter's +0x20), the origin relative to our right hand (joint 26) in our yaw frame, the muzzle flag on
  the first record of a pull (16 ms, the same weapon). The target actor is never sent in ship A (an absolute point 150 m along
  the shot). SFX1 frames (20 B + 68 B a shot, up to 14), every shot in two consecutive frames; a cap of 32 shots per 100 ms.
  Sent only while both beacons carry "fire".
- **Receiver** (game thread): dedupe by shot id (256-id window), hold until the partner body's pose play time reaches the
  shot (late after 500 ms), the origin re-anchored on the partner body's right hand (within 1.5 m of the sent origin),
  refused when it starts more than 30 m from the body or when no partner body is drawn here (another region, not spawned:
  `refused ... origin`), then CreateBullet with the weapon id (the game's own muzzle flash, `shots_muzzle`) and magazine id
  (`shots_sound`) only on the pull's first shot, both checked against the registry first (a missing id becomes 0), 8 replays
  a tick at most. In the Enqueue detour the replay's record gets the original's bytes and its attack handles go into the
  replay set for as long as the bullet can fly (150 m / speed + 1 s, 4..10 s; 2048 entries).
- **Checked before the game sees it** (round 15 review): the Enqueue reads the category (+0x5A) from the registry while it
  holds the bullet system's lock and reads `list[-1]` for a missing one; a fault there would leave the lock held and hang the
  game (SEH cannot recover it, so SEH is only a last resort). So a replay is refused (counted: `refused ... category`) when its
  category is not listed; +0xD1 is masked to bit 0 (Sam's records carry 0x00; bit 1 adds a context path, 0x14298AEC0, that
  looks the category up again); attack ids 0x5F / 0x60 (CreateBullet's projectile-entity path, 0x14294C870) are never encoded,
  decoded or replayed; a speed under 20 m/s is refused; a replay that would push a live entry out of the replay set is refused
  (`set full`). Replays need the Sam filter AND, unless `shots_npc_drop=0`, the NPC drop installed (`[shots] OFF for replays:
  the NPC drop is not installed`); the test actions (`shots_test`, `shots_echo`) are hidden-run only. The filters keep
  matching after a fault-stop, so replays in flight stay dropped.
- **Damage**: a hit whose DamageInfo reference is in the replay set is dropped on our Sam (`shots_friendly_fire=0`) and on
  every Humanoid (MULEs, Demens: a detour on `0x1437393D0`, `shots_npc_drop=1`). The Humanoid drop is **not run**: every
  status line of the round's runs says `NPCs 0` / `enemies 0` (no replay hit a MULE). Vehicles, cargo, structures and BTs (not
  Humanoids; hematic rounds) the replays hit are not filtered, and the replays' impacts and noise can still alert this world's
  MULEs (known gaps, below).
- **The gate** (`two-games-shots`, run `20261123-205837-two-games-shots`, the launcher's own files, no switch), **FAIL**: its
  `summary.json` says `"result":"fail"` (1 failure): the optional step C (`?waitlog ... replay hits dropped: our Sam [1-9]`)
  failed, and an optional step that fails fails the run. The rest: fire on on both;
  the host sent 15 and the guest replayed 15 (muzzle 15, magazine effect 15, late 0, refused 0); the guest sent 13 and the
  host replayed 13 (muzzle 13). No fault, saves unchanged, 0 game-server writes. Stills (contact sheet panels 1-6): on the
  host's screen the guest's body with its rifle, a muzzle flash at its muzzle 120 ms into her burst and the tracers going on
  (crops 5 and 6); her own screen (panel 7) shows her shots' impacts on the slope. Direction A (the guest watching the host)
  is in the logs only: her own body and backpack hid the host in her stills. Step C (her burst at the host with his god mode
  off) put 8 more replays on the host but none hit him: her camera stopped at "camera aimed #2 ... (-7.4 deg off)", about
  0.8 m beside him at 6 m, so the two-game drop is unproven; the solo probe proved the identity and the drop. (Contact sheet:
  the round 15 scratch folder `shots\sheet.png`, panels 1-6.)
- **Since the review** (`two-games-shots` changed, not run): `ini shots_sync=1` (the default is off); A from 8 m at 135 deg
  (behind his right shoulder); an on/off pair from the host's camera in B (`02-pair-off`: the host's replays off, `shots 2`,
  her burst; `02-pair-on`: on again); C required: the guest 4 m in front of the host, aimed within 2 deg, and the host's
  status must count dropped hits on his Sam with `kept 0`.
- **Default off** (review): the gate failed, the two-game drop on the watcher is unproven, the Humanoid drop is not run and the
  replays still hit vehicles, cargo, structures and BTs. `shots_sync=1` turns it on (the scenarios' test switch); the launcher
  writes no `shots_*` key. **Round 16 (7.5)**: the drop at the bullet closes the vehicles / structures / NPCs gap, step C
  passed twice, and `shots_sync` defaults to 1.
- Logs: `[shots] sent n=.. (pulls .., pellets .., frames ..; attack 0x.. speed ..) weapon ids {..} mag ids {..}`, `[shots]
  replayed n=.. (muzzle .., mag effect ..), late .., ... refused: weapon .. mag .. attack .. origin .. target .. filter ..
  category .. speed .. set full ..`, `[shots] replay hits dropped: our Sam .. (replay set ..), enemies ..`,
  `[shots] FAULT in <step>: shots stopped for this session`.

**Known gaps of ship A**: thrown grenades, launchers, the sticky gun and the bola are entities of their own, not replayed
(P3b); a replay can still damage the receiver's vehicles, cargo and structures it hits (only our Sam and Humanoids are
filtered; BTs too), and its impacts can alert this world's MULEs; the target actor (a lock-on) is not carried; the magazine
effect's audibility and a double sound with `sound_sync` were not checked (`shots_sound` off by default); shotgun pellets were
not run (the 100% save's rifle only); the Humanoid drop was not run.

### 7.4 The next round

1. One `enemy-freeze-probe` rerun (the fixed probe; our Sam walked into the camp so the control attacks; the pose step) for
   G2 / G3 under lever 1, mode 1.
2. One vehicle-hit run (`two-games-vehicle-hit`): the vehicle hits now observe through the shared detour (built and installed
   in the gate run, `[samdmg] ... asked first by vhit`, but no vehicle hit was run this round). `sam_damage.*` now touches the
   area `sam-damage`, which only that scenario covers, so the selector picks it.
2a. Built in round 16 (7.5): `two-games-shots` ran twice with C passing, replays into a MULE dropped at the bullet, and
   `shots_sync` defaults to 1. **The gate passed on the final code** (run `20261124-120631-two-games-shots`, A to E): A on
   the flat road (`mknot-road`), B to D on the outcrop at -1153.4, 338.0 (at `mknot-road` her rifle did not fire: section
   7.5). Cargo is out of the gate and out of the probe (7.5).
3. Then R3 (P1a mirrors with lever 1 / mode 1, SEN1 / SEP1, enemy shots through the same SFX1 path) and its gate
   `two-games-enemy-mirror`. Done in round 16: section 8.

### 7.5 Round 16: the drop at the bullet, shots on by default

A replay is visual only: the shooter's own game decides the real damage. Round 15 filtered our Sam and Humanoids only; round
16 drops a replay's hits where every bullet hands them over, before any receiver of this world sees them.

- **Where** (read-only research, the round 16 `r-dmg` notes): the hit processor `0x14291CBC0(bullet, system, f32)` calls
  BulletDamageA `0x142912120` (sites `0x14291D117`, `0x14291D699`); the second bullet kind's `0x1429415A0` calls BulletDamageB
  `0x142912380` (site `0x142941737`). Both are `void(bullet, receiver, hit, f32 amount, [rsp+0x28] u64)`, build the DamageInfo
  from `Q(bullet + 0x38)` (the replay set's key: the slot's +0x48 holder of round 15) and call
  `receiver->vt[+0x10](receiver, DI)`, the only place a bullet gives damage to a vehicle, cargo, structure, BT, NPC or prop. An
  entity's receiver is entity + 0x38 (the cast `0x1423816E0`). The impacts (decal, particles, sound), the tracer and the
  near-miss list are made by the hit processor whatever the damage call does, so skipping it keeps every visual.
- **The rule** (`shotw::BulletRule`, unit-tested): a bullet whose owner (bullet +0x20) is the bullet system's dummy (every
  CreateBullet bullet's; read first, the cheap exit: no bullet of the game's own pays the set's scan) and whose reference is
  in the replay set is not handed to its receiver, except our own Sam (receiver == Sam + 0x38): his hits go on to the Sam
  filter. A part of our Sam (an entity whose parent chain, +0x70, reaches him: his armor plates; run `093441` dropped one,
  `DSArmorPlateComponent`) takes its own damage, so it is passed only where the Sam filter's policy keeps the hit
  (`erules::ReplayPolicy`: friendly fire, `enemy_shots_hurt`, a nohurt test).
- **The dummy** (review fixes): while it reads 0 (the first seconds after a load) nothing is replayed (`refused (dummy
  unknown)`) and no bullet counts as a replay's; when it changes (a load) the replay set is cleared, so the old world's
  references cannot match the new world's bullets.
- **Our Sam** (review fix): the Sam filter, and the Humanoid backstop, take a hit as a replay's only when its reference is in
  the set AND its attacker is the dummy (`shotw::ReplayHit`, unit-tested; every replay's attacker is, runs `093441` /
  `104304`). A game round whose reference reuses a replay's is kept and counted (`reused references kept on our Sam n`):
  before the fix a MULE's real round on the host could be dropped while the partner was firing.
- **Enemy sync's guard** (review fix, section 8.1): any bullet's hit on a frozen mirror (or a part of one, the +0x70 chain) is
  dropped here first while `enemy_mirror_guard=1`, whatever fired it.
- **The BT reaction**: a non-hematic bullet on a BT surface (material 0x17) makes `0x142992D80(hit, owner, u8, u32, attack
  0x182 InvalidPhysicalAttackOnBT)` at `0x14291D64E`, a context of its own (not ref-matched). A detour on the hit processor
  marks a replay's bullet in a thread-local; the detour on `0x142992D80` returns at once while it is set and its caller is
  that site (return address `0x14291D653`). The skipped call returns 0: its only caller jumps on to `0x14291D5CA` and writes
  rax before any read, and BulletDamageA / B's three callers ignore rax too (checked in ds.exe). Not exercised in a run (no
  BT), so it is **off by default** (`shots_bt_drop=0`, `BT reaction off`): a replay that hits a BT may make it react.
- **Byte checks** (35/35 in every run): both prologues, both `+0x48` reference reads, the three call sites, the cast, the hit
  processor (its `+0x16C` / `+0x164` checks), the BT function and its call site, the cargo exports of the aimed test; a
  mismatch in the drop's group leaves it uninstalled and, with `shots_hit_drop=1` (the default), nothing is replayed here
  (`[shots] OFF for replays: the drop at the bullet is not installed`); the BT group is optional (`BT reaction off`). Every
  detour is SEH-guarded (a fault passes the hit on and counts `faults`).
- **Counters**: `[shots] replay hits dropped at the bullet: vehicle n cargo n structure n bt n npc n player n other n (seen
  n, our Sam passed n, test let through n, BT reactions dropped n, faults n; reused references kept on our Sam n)`, and the
  same in `shots 0` (`at the bullet (on, BT off): dropped ...; ... hits on frozen mirrors dropped n; reused references kept on
  our Sam n; refused (dummy unknown) n`). Round 40 (M6 G55): a replay never wears cargo: a replay's hit on a cargo-class
  receiver (`shotw::ReplayCargoDrop`) is dropped even when the aimed test's control would let it through. A hit kept on our
  own Sam (friendly fire, `enemy_shots_hurt`) may still wear what he carries by the game's own rules. The detours only format their lines (`LogLater`); the game thread writes them. The class is the receiving entity's (the game's type name, `shotw::ClassifyHit`);
  a part with no class of its own ("Entity") takes its first parent's that says more, else its components' (a postbox:
  a component names it a structure).
- **The aimed test** (hidden runs, `shots 5 <target> <n>`): n replays (kind 4: a partner replay for every filter) of the
  partner's last received shot (else ours) from 6 m in front of a target, straight at it; a negative n is the control (let
  through at the bullet). Targets: 1 the nearest vehicle (its life, entity +0x6E8), 2 a structure (`100 + type`: of that
  type; its durability, cp +0xD8), 3 the cargo piece `shots 6` picked (DSBaggage2 +0x34), 4 the enemy probe's MULE (counters
  only). 2.5 s later one line: `aimed test #k: <target> (...) x n: enqueued n; at the bullet dropped +n (classes), let through
  +n (classes), our Sam passed +n, BT +n; Sam filter +n, NPC backstop +n; value before x after y: unchanged | CHANGED`.

**Runs** (each: saves unchanged, 0 game-server writes, 0 cloud uploads, online gate on; contact sheet: the round 16
scratch folder `shots\sheet.png`):

| Run (`build-testenv\runs\`) | What it showed |
|---|---|
| `20261124-092442-shots-hit-drop` (solo probe, FAIL at the MULE line) | truck: 6 aimed replays, **dropped 6 (vehicle: DSVehicleTruck), life 15000 -> 15000**; control, 8 let through: life still 15000 (the non-lethal rifle's rounds do not wear a truck: the control is not sensitive); the nearest structure was the road rebuilder (type 36: fixed, `106`); the carried-piece drop (`shots 6`'s first form) left the piece on Sam without an entity (unproven); the MULE: 12 dropped, classed "other" (fixed: the parent's class); the sound windows below |
| `20261124-093019-shots-hit-drop` (solo probe, FAIL at the postbox line) | truck as above; the postbox (type 6): 6 dropped, durability 359996.9 -> 359994.8 (decay, within 5), classed "other" (fixed: components) |
| `20261124-093441-two-games-shots` (FAIL only on an optional `dev_vehicle_remove` with no vehicle: removed) | A (the guest's view of the host from 135 deg: a rock hid him), B and the on / off pair as round 15; **C passed: the host's Sam filter dropped 6 of her replays (attacker = the dummy, ref match), kept 0, health 1000**; D on the host: the truck **dropped 6 (vehicle), life unchanged**; the postbox dropped 6 (classed "player" by a `DSJointAimToPlayerComponent`: fixed), durability unchanged within decay; one of her C replays hit his armor plate and was dropped at the bullet |
| `20261124-093844-two-games-shots` (FAIL at E's cargo line only) | A from his right side: still behind a rock in her still (the host stands on an outcrop at -1153.4, 338.0); B: her replayed burst on the host's screen (muzzle flash at her rifle and a tracer, sheet panels 1-3), the pair off / on (4-5); **C: 4 dropped on his Sam, kept 0**; D: truck **dropped 6 (vehicle), life 15000 -> 15000**, postbox **dropped 6 (structure)**, durability within decay; E at the MULE camp: the probe's MULE, 6 replays **dropped 12 (npc 6 DSControlledEntity, 6 receivers with no class)**, NPC backstop +0; the control let 12 through and the Humanoid backstop saw none of them either (so the round 15 Humanoid drop is not where these rounds reach a MULE: the drop at the bullet is the real guard); the cargo piece `shots 6` found (47 m off, entity index 260, +0x34 900) took none of the 4 replays (no receiver hit: its +0x38 may not be the realized piece's place) |

| `20261124-112720` / `-114027-two-games-shots` (FAIL at B both times) | A at `mknot-road`: the guest sees the host's flash and tracer (112720 A-a / A-d); B: she stood 7 m from him on the road beside the road rebuilder and her LT + RT fired nothing (HUD 30/222 in every still, no `sent` line; releasing her LT first changed nothing). Why the game would not fire there is not known |
| `20261124-120631-two-games-shots` (**PASS**, 132 steps; A at `mknot-road`, then both to the outcrop for B to D) | A: her still shows a flash cloud ahead of his rifle (01-guest-sees-host-c; the host sent 13, she replayed 13); B: **her muzzle flash on the host's screen** (02-host-sees-guest-b), the pair off (no flash) / on (flash and tracer), her own screen shows the burst (she sent 15, then 30 with C; 4 not sent while his replays were off); **C: our Sam 4 dropped, kept 0, health 1000** (at the bullet: 2 parts of him); D: truck **dropped +6 (vehicle 6)**, life 15000 -> 15000, postbox **dropped +6 (structure 6)**; E: the MULE **dropped +12 (npc 6, other 6)**, NPC backstop +0, the control let 12 through. Sheet: the round 16 scratch folder `prove16b\shots.png` |
| `20261124-121151-shots-hit-drop` (**PASS**, the probe without its cargo step) | truck dropped +6 (vehicle 6), control let through 8; postbox dropped +6 (structure 6), control 8; MULE dropped +12 (npc 6, other 6), control 12 |

**Cargo is not proven**: no replay reached a cargo piece in any run. The probe's optional cargo step is gone (round 16): near
the MULE camp `shots 6` picks the nearest DSBaggage2 with an entity, 46-47 m off (runs 093844 and 115147), and the 4 aimed
replays hit no receiver either time; its stored place (+0x38) is likely not where the realized piece is (the camp's MULEs
carry their own cargo). At `mknot-road` there is no such piece, and the carried piece `shots 6` puts down keeps no entity
(092442). A failed optional step fails the run, so the probe could not pass with it. A spawned piece at a known place is
the missing target. Every hit on any receiver goes through BulletDamageA / B,
so a piece's hit would be dropped like the truck's, but no still or counter shows it. The vehicle's and the structure's
controls did not change their values (the rifle's rounds wear neither), so "unchanged" there shows that nothing was applied,
not that the read would have moved.

**The sound** (`shots_sound`, run `092442`, the audio probe's dumps per window): our own 4-shot burst posts the gunshot event
`0xE3937F6C` on our DSWeaponEntity's SoundComponent (RTPC `69F5CC2B`), once a shot. Every replay posts `0x27735FF7` once
(a GraphSoundInstance the bullet code makes, `ds+0x298BA23`), with or without the weapon and magazine ids (6 / 5 / 4 for 6 /
5 / 4 replays). The magazine id adds `0xB9464D7E` once a replay, made at the same place and carrying the gunshot's own RTPC
`69F5CC2B`: a gunshot-like sound of the replay. Round 16 first made `shots_sound=auto` the default (on only while
`sound_sync=0`), assuming sound_sync already plays the partner's gunshot. The review found it does not reliably: the receiver
posts a partner event only when it is seeded (`kSeedEvents`: three rifle ids from Phase 3) or this game posted it on its own
player this session (`partner_sound.cpp` Learn), and `0xE3937F6C` is not seeded, so a watcher who has not fired that weapon
would hear nothing. **`shots_sound` defaults to 1** (the magazine effect on every muzzle replay); `auto` stays as the opt-in for
a two-game sound check with an audio probe on a watcher who has not fired (if both play, the gunshot may double). Whether
`0x27735FF7` is audible (a flyby or tail) was not measured.

**Defaults**: `shots_sync=1`, `shots_hit_drop=1` (new), `shots_bt_drop=0` (new), `shots_sound=1`, `shots_muzzle=1`,
`shots_friendly_fire=0`, `shots_npc_drop=1` (the backstop). The launcher's Debug page **Show my partner's gunfire** (default
on) writes `shots_sync=0` when unticked, and no other `shots_*` key. No hooks go in when no partner can be in the session
(role none or solo outside hidden runs).

**Still open**: cargo (above); BTs (no run; the BT drop is off by default); why the guest could not fire beside the road
rebuilder at `mknot-road` (B now runs on the outcrop); the five direct MsgDamage senders (area damage and others) are not bullets and are untouched.

**Known gap for players**: the AI noise of a replay's first impact (bullet +0x460..+0x468 -> a type-3 noise event in
`0x1429440B0`) still alerts this world's MULEs. When the host shoots up a camp, the guest's own copy of that camp hears the
impacts, is alerted and turns on her while taking no damage from his rounds (without enemy sync: with it, her copies near
her are frozen mirrors and cannot act). A design call for now; the README says so.

## 8. P1a: mirrors (the host owns every enemy) and the enemy shots (round 16)

`session.ini enemy_sync` (default: on with `host_save=1` since round 16b, 0 without; see 8.6), `enemy_sync.{hpp,cpp}`, `enemy_wire.*`, `enemy_rules.hpp`,
`npc_damage.*`, the eight enemy pose slots in `real_body`, and the enemy part of `shot_sync`. Both games need it on, with equal
enemy fingerprints.

### 8.1 What it does

- **Identity.** Each game takes the census's two fingerprints and the enemy count once per world (`enemy::Fingerprint`, 5 s
  after `coop::WorldReady`; one walk, 15-60 ms) and sends them in SEH1 with the mirror bit (bit0) and the enemy fire bit (bit4:
  `enemy_shots` and this game can replay). Mirroring is on while both beacons carry bit0, the peer's is fresh (< 20 s) and the
  count and both prints are equal and non-zero (`erules::FingerprintGate`); the key is the actor id. A mismatch logs
  `[enemy] fingerprints differ (...)` once and keeps it off while they differ; each game recomputes its own every 30 s while
  they do (spawn timing can make the first prints differ) and logs `fingerprint recomputed` only when it changed. A new world
  (the load counter), the private room or a new link session releases everything and starts over. Enemy sync needs
  `host_save=1` (`[enemy] sync off: it needs host_save=1`): the guest writes the host's places into her world's actors, only
  ever into the host-held session's world, which her game never saves.
- **The host** (owner) sends, while the partner body is in its world (its place is the guest's):
  - SEN1 (`ewire`, 20 + 28 n B, n <= 32): every enemy's place (the entity's when realized, else actor +0x28), yaw, velocity and
    state bits (realized, dead, posed, hidden, held by a sequence). `erules::Schedule`: 10 Hz within `enemy_mirror_radius`
    (250 m) of the guest, 2 Hz within 1000 m, 0.2 Hz the rest, oldest first, at most 64 entries a tick. The registry walk
    runs at 2 Hz; a picked entry is read fresh.
  - SEP1 (16 B + STJ1): the nearest `enemy_pose_count` (6) enemies realized on the host within 120 m of the guest
    (`erules::PoseSlots`, 10 m hysteresis), each in a stable pose slot in capture mode; 10 Hz for the nearest 3, 5 Hz for the
    rest. A MULE uses Sam's own skeleton (77 joints, BE39C83F), so the STJ1 codec carries it unchanged.
  - The shooters: the 10 Hz class's realized entities -> actor ids, published lock-free (`erules::KeySet`) to the bullet
    Enqueue detour.
  - Measured (gate runs): SEN1 13-17 frames/s (about 240 entries/s), SEP1 42/s, **about 28 KB/s** at the camp.
- **The guest** (mirror), every tick:
  1. Drains SEN1 into a per-id track (`erules::Track`: 8 samples on the host's tick clock, `erules::SenderClock`) and SEP1
     into a per-id frame pair.
  2. Entry (`erules::Eligible`), at most 4 tries a tick: a fresh frame (<= 300 ms), within the radius, realized here, not dead,
     not hidden or asleep (`a88 & 3`), not sequence-only, `+0xEA4` bit 14 clear here and not held on the host, no cutscene,
     not seated in a vehicle (its entity's +0x70 chain names a vehicle class: untested, refused). The guards must be in (the
     shots' Enqueue and the drop at the bullet, `shots::MirrorGuardReady`) and, with `enemy_shots=1`, the enemy rounds
     replayable here (`shots::EnemyReplayReady`): else `mirror refused`, so a frozen copy is never harmless to her for
     nothing. Then `MsgGameActorSequenceOccupied{1}` (PostToActor; `+0xEA4` read first: bit 13 already set is remembered),
     bit 14 read back (else refused), one actor teleport to the interpolated place: `[enemy] mirror on id=XXXXX (dist .. m,
     err at entry .. m, ea4 0x..)`.
  3. Lease (`erules::Lease`): silence (1.5 s), range (radius + 20 m), unrealized, off (link, world, switch) release with
     Occupied{0}, and Required{0} only when bit 13 was clear before our freeze (a bit the game set stays). Every release first
     reads `+0xEA4`: a mirror whose bit 14 a game sequence cleared is forgotten without a post (`taken`, or `bit 14 already
     clear` on the other release paths). The id leaves the mirror set first (the guards stop matching it at once), then its
     pose slot.
  4. Drive: the track 100 ms behind the newest path (extrapolated by velocity for at most 300 ms; a 5 m jump between samples a
     snap), `erules::Band`: < 5 cm and < 3 deg nothing, <= 2 m the actor's vt+0x10 and `Entity_ExportedSetWorldTransform`, above
     2 m an actor teleport (<= 2 a second; `enemy_sync 7 3`: every 500 ms). The rotation is the current one turned about the
     up axis to the host's yaw.
  5. Pose: a mirror whose host entry says "posed" gets a local slot (<= `enemy_pose_count`) in apply mode; the SEP1 pair is
     blended at the render time and pushed every tick; the animate hook writes local rotations 1..76 and the pelvis
     translation, its own root kept.
  6. Cutscene (`DSGameState` Cutscene): nothing driven, posed or posted; 2 s after it ends everything is released once
     (`erules::CutsceneHold`, stepped every tick whatever the gate). Any release asked for during the hold (a link drop, a
     stale beacon, the gate, `enemy_sync 2`, a fault) is held too (`lease release id=.. held`): the mirror stays frozen and
     in the guards' set until the hold ends, because Occupied{0} calls vt+0x138 (`0x142DCA0F0`), which hides and sleeps the
     actor during a cutscene.
  7. Far placement (`enemy_place_far`, 2 Hz, <= 16 a round): the guest's copies out of her world (state 0) within 1000 m whose
     host place is more than 1 m off are placed with actor vt+0x40 as the game's caller `0x142B5BAE0` does (variant A: save
     +0xD0..+0x10B, place, restore; variant B, `enemy_sync 6 1`, also sets +0x1089 and calls the re-path `0x142AE5000`). The
     back-drift 1 s later is logged. Each moved copy's own place is kept (once, by id) and put back on off, the switch, a
     fault and a link change while it is still unrealized (`far placement undone (...)`); a copy realized since is the
     game's again (forgotten), and a world change forgets them all (that world's actors are gone).
- **The guards** (`enemy_mirror_guard=1`; 0 = counted only):
  - a Sam damage filter after the shots' (`[samdmg] filter 1: enemy: hits from frozen mirrors`): a hit whose attacker is a
    frozen mirror entity (+-0x20), an object whose +0x300 is one, or a weapon entity whose instance (+0x338) is held (+0x300)
    by one (the host's MULE hits name a `DSWeaponEntity`) is dropped; the first 12 log the DamageInfo words. An observer logs
    the first 16 hits on our Sam while a mirror is frozen (and on the host the first 8, for the amounts).
  - the drop at the bullet (review fix; in `shot_sync`'s BulletDamageA / B detours, ahead of the replay rule): any bullet's hit
    on a frozen mirror or a part of one (the +0x70 chain, 4 levels) is dropped (P1a: the host decides): hers, this world's,
    a replay's. Counted as `bullet hits on mirrors dropped at the bullet n`. Run `093844` showed bullet hits on a MULE never
    reach the Humanoid handler, so this is where the guard works for bullets. Not yet proven in a run (the gate's new step:
    her own rifle at a mirror).
  - the shared Humanoid detour (`npc_damage`, moved out of shot_sync's `H_Humanoid`; filters "shots" then "enemy"): every
    hit on a frozen mirror that reaches it is dropped, counted by attacker and by how `rcx` matched. **Unproven**: `rcx
    matched` was 0 in every run, and bullets never reach it; it stays as the backstop for whatever other hits (melee, bola,
    tackle) do. Melee, bola and tackle hits on a mirror were not tested.
  - the bullet Enqueue: a record owned by a frozen mirror returns 0xFFFF without the original (what a full queue does; the
    fire call site ignores the result). Expected 0: the game cancels a frozen MULE's trigger requests itself.
  - `[enemy] mirror attacks: shots n (dropped n), hits on our Sam dropped n (seen n), kept 0; hits on mirrors dropped n (ours ..
    replays .. others ..), rcx matched n (+-0x20 n, -0x38 n); bullet hits on mirrors dropped at the bullet n` every 10 s while
    mirrors are frozen. The guards' lines are formatted on the worker threads and written by the game thread (`LogLater`).
- **The enemy shots** (`enemy_shots`; the shots' hooks go in with `shots_sync=1` or `enemy_sync=1`):
  - Host: the Enqueue detour takes a record whose owner is a published shooter (`Cap.shooter` = its actor id). The weapon and
    magazine ids come from the record itself (`rec+0x58`, `+0x59`), the attack from its category as for Sam, the pull per
    shooter (`shotw::PullGroups`), the hand-relative origin from the MULE's joint 26. SFX1 frames with `kEnemyShooters` (an
    enemy frame carries only enemy ids, a players' frame only Sam: `shotw::ShooterOk`), every shot twice, their own cap (24 per
    100 ms), only while both beacons carry bit4 and mirroring is on. `[shots] enemy record: weapon .. mag .. category ..
    attack 0x.. (registry: ...)` once per pair.
  - Guest: a shot whose shooter is a live frozen mirror is held until the mirror's render time (`erules::EnemyShotGate`;
    over 500 ms late it is dropped, `late dropped`, never fired from where the mirror stands now), then replayed through
    CreateBullet (kind 2) from the host's own muzzle place (the mirror stands there
    within centimetres at that moment; an origin moved onto a mirror's drawn hand started inside MULE bodies in run
    `102419`), refused beyond 30 m from the mirror. The muzzle on a pull's first round; the magazine id passes with
    `enemy_shots_sound=1` (sound_sync does not mirror enemies). The partner's own replays go first within the 8 a tick.
    `[shots] enemy replay #n: shooter XXXXX, weapon .. mag .. attack 0x.., .. m/s, .. m from the mirror, muzzle` (the first
    20, in hidden runs 200, then every 20th) and `[shots] enemy replayed n=.. (muzzle .., mag ..), late dropped .. ...; replay hits on our Sam:
    enemy kept .., dropped ..` every 5 s. The host stops resending an old pull when sending stops.
  - Damage: the drop at the bullet (7.5) keeps every replay off this world's vehicles, cargo, structures, BTs and NPCs; on our
    own Sam the "shots" filter decides by kind (`erules::ReplayPolicy`): an enemy round is **kept** with `enemy_shots_hurt=1`
    (the victim decides: in P1a nothing else can bring the host's rounds to her, she is a cutscene-actor body on the host) and
    dropped with 0. A part of her (an armor plate) follows the same rule (the same `erules::ReplayPolicy`, nohurt included).
- **Faults**: any SEH in the tick logs `[enemy] FAULT in <step>: enemy sync stopped`, releases everything and clears bit0 for
  the session; a fault in the pose functions turns every enemy pose slot off.

### 8.2 Byte checks

26/26 in every run: the probe's 23 (15 sites, the Occupied and Required vtables, 6 DSMuleGameActor vtable entries), the
realized placement `0x142AD21E0` (checked, never called), the re-path `0x142AE5000` (`40 53 48 83 EC 20 80 B9 88 10 00 00 00 48
8B D9 74 33`, read in Ghidra; only variant B calls it) and DSMuleGameActor vt+0x138 = `0x142DCA0F0`. Plus the census's 22 for
the fingerprint, the shots' own and the Humanoid handler's (`[npcdmg]`, 1/1).

### 8.3 The gate: `two-games-enemy-mirror`

Launcher Local test files (round 16: `ini enemy_sync=1` only; since round 16b no `ini` line: the files exactly as the
launcher writes them, enemy sync on by its `host_save=1` default). Both at the MULE Camp Southwest of Lake Knot City, every
MULE resurrected on both, both Sams invulnerable and shielded (`enemy_probe 5 1`); census tags 1-4; both screens frame the same
MULE (`enemy_look 0 12` on the guest, `enemy_look -1 12` on the host: the one she faces); the guest walks into the camp; the
host fires into the air (his camp comes at him about 20 s later); stills of the newest shooter; the damage policy
(`enemy_shot_test 0 1` nohurt, then `enemy_shot_test 0`, guest unshielded, dev_god 0); the lease (the guest to the
Craftsman, 450 m). Eight runs (`build-testenv\runs\`), every one with saves unchanged, restored, 0 game-server writes, 0 cloud
uploads, the online gate on, no FAULT, no byte check failure, no OTGC write:

| Run | Result | What it showed |
|---|---|---|
| `20261124-101807` | FAIL (step 7) | sync on both (count 150, ids `40624894`, guids `55AD7620`, equal), 10 mirrors on; stills 01 / 02 matched; `enemy_look -1` found no enemy in her view after the host aimed up (a fallback added) |
| `20261124-102043` | FAIL (step 8) | the first enemy shots: host sent 3, guest replayed 3 (muzzle 3, mag 3); the shot test's 70 m/s round never reached her (the test now uses a fast round) |
| `20261124-102419` | FAIL (step 8) | the test's 3 rounds from the mirror's hand hit a truck between them (the test now fires from 3 m in front of her on that line); 8 of 11 replay hits on NPCs (origins on the drawn hand: now the host's muzzle place) |
| `20261124-102741` | **PASS** | census p95 0.40 / 0.07 / 0.21 / 0.33 m; shot test kept 40, health 1000 -> 952.4, nohurt dropped; 20 mirror on / 20 released; stills 03: the alerted mirror posed with its rifle up, then turning to run (no flash caught) |
| `20261124-103118` | **PASS** | census p95 0.05 / 0.19 / 0.16 / 0.15 m; 03 stills looked back at her (the camera kept its yaw after the teleport) |
| `20261124-103427` | FAIL (step 8) | the nohurt test right after the kept one: no damage message (she was staggered: the order is now nohurt first); 03: a mirror crouched in cover, as on the host |
| `20261124-103810` | FAIL (step 9's goto: "a scripted scene is running" after her hits) | every other step passed; all 20 mirrors released by range before the goto settled (the goto is optional now) |
| `20261124-104304` | **PASS** (final code) | below |

Final run `20261124-104304-two-games-enemy-mirror` (166 s of steps):
- `sync on (host|guest): count 150, fp ids 40624894 guids 55AD7620 (equal: key = actor id)`; 10 mirrors on within 3 s.
- The guest's driver error (its own place against the rendered host place, sampled at 2 Hz per mirror) in 5 s windows: p50
  0.00-0.13 m, p95 0.06-0.67 m (the high end in the alert windows, max 1.12 m there), a single 10.97 m sample right after the
  resurrect re-entry; set calls 150-310 a second for 10
  mirrors, teleports 0 after entry. Poses n=6 at 15-22 applies a second each.
- Census (`tools\testenv\enemy-compare.py`, the enemies realized on the guest within 250 m of her, by GUID, against the host
  at the same moment): **tag 1 p50 0.16 p95 0.44 m, tag 2 0.33 / 0.56, tag 3 0.04 / 0.07, tag 4 0.05 / 0.36** (10 each);
  out of her world within 1000 m (both state 0, far placement): p50 0.00 p95 0.00 (43-47 each; one patrol at its turn up to
  54 m). Without far placement P0 saw 12-17 s of patrol lag (section 3.4).
- `mirror attacks: shots 0 (dropped 0), hits on our Sam dropped 0 (seen 0), kept 0; hits on mirrors dropped 0` in every run:
  a frozen mirror never fired, never hit her. `rcx matched` was not exercised (no hit reached a mirror: the drop at the bullet
  takes replays first; she never shot one). The review moved the mirror guard for bullets to the drop at the bullet and added a
  gate step (her rifle at the nearest mirror, `bullet hits on mirrors dropped at the bullet [1-9]` required); the enemy shots'
  sent / replayed lines, a posed mirror and a driver error window under 1 m are required too.
- Enemy shots: the host captured MULE rounds (`weapon 63 mag 105 category 87 attack 0x57`, 70 m/s, and `weapon 92 mag 144
  category 121 attack 0x191`), sent 41 (pulls 41); the guest received 41 and replayed 40 with the muzzle and the magazine
  id (1 refused: its shooter was no longer a mirror), 0 late, origins 1.6-2.4 m from the mirror's root. **At the bullet, 31 of
  the 37 replay hits in her world were on NPCs** (dropped): the rounds aimed at the host (a body without bullet collision on her
  side) end on a MULE; whether on the shooter itself (its gun at the muzzle place) or on another mirror is not logged. That
  would cut a tracer short and may be why no still shows one (8.6). **Round 16b logged each replay's first hit: it is the
  partner body (the host, whom the MULE aimed at; a `DSControlledEntity`), not the shooter (8.9).**
- Damage policy: `shot test: ref match=1 dropped (nohurt) amount 40.0 health 1000.0 -> 1000.0`, then `ref match=1 kept
  (enemy_shots_hurt) amount 40.0 health 1000.0 -> 952.4`.
- Lease: 20 `mirror on`, 20 `lease released` (10 `taken` when the resurrect reset bit 14, re-entered at once; 10 `range` when
  she went to the Craftsman), no id released twice; `sync: ... mirrors n=0 frozen=0`, `sync off`.
- Stills (contact sheet: the round 16 scratch folder `mirrors\sheet.png`): 01 and 02 on both screens show the same MULE at the
  same place in the same stance (01: walking away toward the "Ceramics" tent; 02, 12 s later: at the corner between the two
  buildings, rifle in hand, walking right) in runs `101807` and `104304`. In the alert the mirrors show the host's combat
  poses (rifle up and turning to run, run `102741`; crouched behind a barrier, `103427`). **No still caught a MULE's muzzle
  flash or tracer on the guest's screen**: the framed MULE had stopped firing (`103118`, `103810`) or the shooter stood
  behind a rise (`104304`). The logs show every round replayed with its muzzle; the visual proof is open.

### 8.4 Also measured

- The resurrect (`dev_enemies 1`) clears bit 14 on every MULE: the guest forgot all 10 mirrors (`taken`, nothing posted) and
  froze them again on the next tick.
- The host's own MULE hits on his Sam name a `DSWeaponEntity` with amount 0.0 (the observer, before his shield): the guard
  matches a weapon entity through its instance's holder.
- The kept enemy round (attack 0x56 from the test) did 40 to her Sam (health -47.6 for three rounds: the game's own spacing).
- The census's own byte checks (22/22) ran in every gate run; the separate `two-games-enemy-census` run was not made (the run
  budget went to the gate).

### 8.5 Debug actions and keys

`enemy_sync 0|1|2|3|6|7`, `enemy_look <id | 0 | -1 | -2 | -3 | -4> <m> [aim height m]`, `enemy_shot_test <id | 0> [1]`; round
16b: `shots 4 <deg> 2` (aim, then 2 s of fire while the aim follows), `shots 10 <m>` (the enemy replays' start along the shot)
(docs/debug-actions.md "Enemy sync", "Shots"). Keys (all in the scenario ini allow-list and the launcher overrides; the launcher writes none):

| Key | Default | Meaning |
|---|---|---|
| `enemy_sync` | on with `host_save=1` (round 16b), else 0 | the mirrors (both games) |
| `enemy_freeze` | occupied | the only lever built |
| `enemy_mirror_radius` | 250 | the 10 Hz class and the mirrors (m) |
| `enemy_pose_count` | 6 | posed mirrors (0..8) |
| `enemy_place_far` | 1 | the far placement (variant A) |
| `enemy_shots` | 1 | the enemy shots |
| `enemy_shots_hurt` | 1 | an enemy round replayed on her may hurt her own Sam |
| `enemy_shots_sound` | 1 | the magazine id on an enemy muzzle shot |
| `enemy_mirror_guard` | 1 | the guards drop (0: counted only) |
| `enemy_host_guard` | 1 | round 20 M0 (8.10): no mirror of a copy the host has unloaded or hidden, or far from his Sam |
| `enemy_entry_err_max` | 0 | M0: no mirror when the host's place is this far from ours at entry (m; 0 off; 5..1000) |
| `enemy_host_hide` | 0 | M0: a mirror released because the host hid its copy is hidden and asleep here too (untested: off) |
| `enemy_host_far` | 1500 | M0: a mirror given back while the host's Sam is this far from it (m; 0 or 300..10000) |

### 8.6 The default

Round 16 left `enemy_sync` at **0** (no still of a MULE's shot on the guest's screen, no Local test with it on). **Round 16b
turned it on with `host_save=1`** (`config.cpp`: `enemy_sync = host_save` unless the key is given, like `world_sync`; its
install refuses without `host_save` anyway; `enemy_sync=0` turns it off): the stills of a MULE firing on both screens at the
same moment, the first-hit diagnosis, the guard on her own rounds and the launcher Local test with it on by default are in 8.9.
There is no launcher option yet (`share_enemies` is still to come); the launcher's files write no `enemy_sync` line. What the
players see is asymmetric until P2 (8.7): the host decides every enemy's fate.

### 8.7 Risks and gaps

**What the guest will see (P1a)**: no MULE ever sees, chases or shoots HER: the host's MULEs perceive only the host, and her
own copies near her are frozen mirrors that do nothing of their own. She can walk through a camp untouched, yet the host's
MULE rounds aimed at him are replayed in her world and can hurt her when they cross her (`enemy_shots_hurt=1`). Her rifle,
melee, tackle and bola hits on a mirror are dropped (the host decides until P2); strand tie-ups on a mirror are untested.
Her own MULEs beyond 250 m run their own AI (placed at the host's places while unrealized) and are snapped (teleported) to
the host's place when they come within the radius. The host's melee, thrown spears, tackles, cargo theft and truck rams never
reach her (only bullets are replayed), while whatever her frozen copy would do is dropped. Round 16 meant to keep it off
until P2; round 16b turned it on with `host_save=1` (8.6, 8.9) and the README says what each player sees.

- Bandwidth: about 28 KB/s at a camp (SEP1 is 75% of it).
- The host's partner body must be in his world for anything to be sent (another region: nothing mirrored, the guest's copies
  run their own AI).
- A mirror whose host copy is unrealized keeps its own idle while it slides along the patrol.
- Hits on mirrors are dropped (P1a): her shots do nothing to the host's enemies yet (P2). Round 17: P2 sends hers to the host
  (section 9).
- Unrealized copies: far placement holds p95 0 m, but one patrol at a turn showed up to 54 m in a census.
- The host's MULE rounds also land in her world: their first hits are the partner body (8.9; dropped at the bullet), about 1
  in 10 a frozen mirror standing in the line of fire (on the host such a round may pass its own side's MULEs), and their noise
  may alert MULEs there (frozen mirrors cannot act on it; others can).
- Demens rounds are lethal: with `enemy_shots_hurt=1` she can die in her own world (her save is not the session's).
- A release held by a cutscene keeps the mirror's entity in the guards' set until the hold ends; after a world change that
  entity may already be freed (a reused address would have its hits dropped for those seconds).
- A MULE seated in a vehicle is refused by its parent chain's class name; whether a seated MULE's chain names the vehicle is
  untested.

### 8.9 Round 16b: the enemy shots on the guest's screen, the guard on her own rounds, the default

**Diagnosis.** The drop at the bullet now names each enemy replay's first hit (`[shots] enemy replay #n's first hit (shooter
XXXXX): the shooting mirror itself | another frozen mirror | the partner body | our Sam | something else (<class>; receiver ..,
entity byte ..), .. m from its start (.. m along the shot), .. ms after it (.. m of flight at .. m/s)`; the first 80 in hidden
runs, 8 for players; totals in `enemy replayed` and the `enemy_sync 0` status: `first hits: shooter n, other mirrors n,
partner body n, our Sam n, other n`). The game thread notes every enemy replay's references, shooter, start and direction in a
ring of 64 (`NoteEnemyReplay`); the hit is matched to it by reference. Three gate runs logged it:

| Run | shooter | other mirrors | partner body | our Sam | other |
|---|---|---|---|---|---|
| `20261124-122942` | 0 | 0 | 58 | 0 | 0 |
| `20261124-123457` | 1 | 2 | 35 | 0 | 0 |
| `20261124-124658` | 0 | 6 | 56 | 0 | 1 |

The "31 of 37 on NPCs" of round 16 were the partner body: the host's MULEs fire at the host, and on her screen their rounds
fly to the host's body and stop on it (5.3-18 m along the shot, the flight time matching the distance at 70 m/s; 83-101 m for
a far shooter). The shooter itself was the first hit once in about 160 (run `123457`, 1.0 m from the start: its body over the
muzzle place). So no start past the shooter's collision is needed: `shots 10 <m>` (hidden runs, 0..3 m along the shot) is
there for a test and the default stays 0. A round that meets another frozen mirror first (about 1 in 10) stops there on her
screen.

**The stills.** Run `122942` showed tracers on her screen, but the shooter stood behind her own head; run `123457` (her camera
steered at the mirror) caught MULE 0202F with the tracer leaving its rifle, while the host's camera kept the place the MULE
had left; run `124017` framed both, but the steered aim put the shooter at her screen's centre, behind her backpack (she holds
no gun there). The final scenario: at a MULE's 10th replayed round the host takes his newest **sent** shooter at 12 m
(`enemy_look -2` on the host), she stands 3 m to his right and then 10 m from the mirror he faces (`enemy_look -1`), both
cameras are steered at it and follow it (`enemy_look` now follows the entity for 60 s: `shots::SetAimEntity`; hers 12 deg to
its left, `shots 9 12 0`), then 16 pairs of stills, host and guest in turn (each pair within about 0.1 s). Run `124658`, pair
a: on the host's screen the orange-shield MULE fires at him, a white tracer leaving its rifle; on hers, at the same moment, the
same MULE aims at the host and its replayed round is in flight to him (she replayed only 0202F's rounds then, each first hit
on the partner body at 7 m). Her `enemy_look -1` fell back to the mirror nearest the host (02031: none within 25 deg of his
heading), so her camera was steered 12 deg left of a neighbour; 0202F was in her view all the same. Contact sheet: the round
16 scratch folder `prove16b\enemies.png` (10 panels).

**The guard on her own rounds.** A drop at the bullet on a frozen mirror now says whose bullet it was (`our Sam's own round` /
`a replay's round` / `another's round`, each logged up to 8 times) and the status counts them apart: `bullet hits on mirrors
dropped at the bullet n (our Sam's own rounds n, replays n)`. The scenario requires her own rounds' drops (she fires nowhere
else in it) and their log line: run `114315` had passed the old step on replays alone. Her aim: `enemy_look 0 5 1.0` (5 m, the
aim 1 m up: a MULE in cover crouches) and `shots 4 2 2` (steered, then RT held 2 s while the aim keeps following), twice. Run
`124017`'s single burst at a crouched shooter (aimed 1.2 m up) missed; run `124658`: 9 of her rounds dropped (8 logged), still
`04-guest-fires-at-mirror` (her crosshair on the crouched mirror).

**The shot test.** Its 3 rounds now fly level at her chest from 2 m, on the mirror's side and 50 deg to either side of it:
run `122942`'s three rounds from 3 m along a sloped line toward the mirror's hand never reached her (none hit anything; likely
the sandbag wall), as in run `113308`.

**Runs** (five, one at a time, every one with saves unchanged, restored, no violation, 0 cloud uploads, 0 game-server writes,
the online gate on, no FAULT, byte check failure or OTGC write):

| Run | Result | What it showed |
|---|---|---|
| `20261124-122942-two-games-enemy-mirror` | FAIL (the nohurt shot test: no damage message) | the first-hit diagnosis (58 of 58 on the partner body); the same MULE 0202C taken by both looks; host: its flash and tracer; guest: its tracers, the MULE behind her head |
| `20261124-123457-two-games-enemy-mirror` | FAIL (two optional steps: a second wait for a replay, the 450 m goto's settle) | every required step; guest: MULE 0202F's tracer leaving its rifle; the shot tests (level, 2 m) passed; the guard: 13 of her own rounds dropped |
| `20261124-124017-two-games-enemy-mirror` | FAIL (the guard: her one burst at a crouched mirror missed) | both cameras steered: host: the shield MULE's flash and tracer; guest: its tracers from behind her backpack |
| `20261124-124658-two-games-enemy-mirror` | **PASS** (189 steps) | the launcher's files, no `ini` line: `enemy_sync=1 (default: on with host_save=1)` in both; pair a above; the guard 9 own rounds; shot tests 1000 -> 1000 (nohurt) and 1000 -> 952.4 (kept); the lease `mirrors n=0 frozen=0` |
| `20261124-125108-two-games-launcher-local-test` | **PASS** (100 steps) | the Local test as the launcher writes it, enemy sync on by default in both (`sync on (host|guest) ... (equal`), byte checks 26/26 |

The 450 m goto's settle wait (optional and flaky: run `123457`, "NOT settled after 25 s" with her already there; `103810`)
is now the teleport alone and 8 s: an optional step's failure fails the run; the lease check after it is unchanged.

**Still open**: no still shows a MULE's muzzle flash itself on her screen (her stills show its tracers in flight; the host's
show the flash); a round on her screen can stop on a frozen mirror where the host's passes its own side; BTs, P2 (hits on
enemies) and P1b; a launcher option for `enemy_sync`; the other two-game scenarios now run with enemy sync on wherever
`host_save=1` and were not rerun this round (only the Local test).

### 8.8 What P2 and P1b need next

- **P2 (hits and outcomes)**: the Humanoid filter already sees every hit on a frozen mirror and tells our Sam's apart; turn
  "attacker is our Sam" into a HIT message (SCB1 on channel 6) with the attack id and the hit point; the host applies it to
  its own copy (7.x of the plan) and sends the outcome (alert, faint, death) back; the guest shows the outcome on the mirror
  (released to the game for a death animation, or kept frozen and posed). The `rcx` match is still to be confirmed by a run.
- **P1b (ownership)**: the MULEs near the guest owned by the guest's game (their AI perceiving her), the host's copies
  frozen as mirrors: the same SEN1 / SEP1 / lease code with the roles per enemy (the `owner_epoch` and `kOwnerGuest` bits are
  in SEN1 already), a hand-over rule with hysteresis (`erules` gains it), and the enemy shots in both directions.

### 8.10 M0 "no statues" (round 20; `session.ini enemy_host_guard`, `enemy_entry_err_max`, `enemy_host_far`, `enemy_host_hide`)

**The user's report.** The host fainted and the game moved him about 2 km away. His MULEs at the camp were unloaded on his PC,
and her copies of them stayed frozen in mid-air with no pose (`poses n=0`), refusing her shots (`unrealized`).

**Why.** A mirror was released only by silence (`kSilenceFarMs`, 3 s with no SEN1 frame for it) or by range. The host's SEN1
sender stops sending a MULE's frames about 0.6 s after his teleport, while his world loads, so the guest released them about
3.7 s later (run `221023`), and a copy the host still sent while unrealized or hidden there kept its lease.

**The rules** (`erules`, pure, unit-tested in `st_enemy_rules_tests`):
- `Eligible` (entry) refuses `host_unrealized` and `host_hidden` (the newest SEN1 sample's bits), `entry_far` (the host's place
  more than `enemy_entry_err_max` m from ours at entry; default 0, off) and `host_far` (the host's own Sam more than
  `enemy_host_far` m from it, default 1500 m; 0 off).
- `entry_far` is off by default since the round 20 review: M0's own releases give her MULEs back alive, they chase her and drift
  from the host's copies, and a 30 m wall then refused every re-entry after the host came back (the two worlds disagreed for
  the rest of the fight; a downed MULE that stood up after a range release was never laid down with the host's again). The
  198 m / 114 m entries that motivated it were the host's unrealized copies, which `host_unrealized` already refuses. The gate
  now also brings the host back and requires the mirrors again.
- `Lease` releases `release_host_unrealized`, `release_host_hidden` and `release_host_far` (in that order, after the
  existing checks), all only with `enemy_host_guard` on (default 1). The log: `[enemy] lease released id=XXXXX: host
  unrealized | host hidden | host far (...)`. A released mirror is given back to her own game (it is alive there). With
  `enemy_host_hide=1` (default 0), after `host hidden` her copy is also hidden and put to sleep here until the host's frames
  say shown again or stop (`KeepHostHidden`, 3 s), and only when the release really posted (`HideOnRelease(v, on, posted)`):
  a release a cutscene holds stays frozen in `g_pending`, and hidden while still frozen its weapon flag (+0x268) could never be
  restored, so it would walk but never fire again (the run `20261124-151942` bug). Off by default because no run has hidden a
  mirrored MULE on the host yet (the gate releases by `host far`; `enemy-mirror` released none). To prove it: a host-side
  hide of a mirrored MULE, then `released hidden`, `shown and woken again` and a round fired by it.
- What we hide is shown again on every way out: the host's frames, the switch off (`enemy_sync 2`), a fault-stop (`Stop`), a
  link change and a reset; on a new world (the world counter changed) the old world's hidden copies are forgotten without a
  touch (an address and id can repeat after a reload). The same holds for the P2 dead copies (`g_dead_hidden`), which before
  the round 20 review stayed hidden while the switch was off or after a fault.
- P1b asymmetry (to settle before `enemy_owner` ships): M0 guards only the guest's mirrors of host-owned MULEs. With
  `enemy_owner=1` the host's frozen copies of guest-owned MULEs get no host-far / unrealized / hidden guard (the guest's own
  faint or teleport would leave them standing on the host's screen). Round 21 (13.5): the host's follower guard
  (`enemy_follow_guard`) hides such a copy while her frames say unrealized or held there for 1 s, or none came for 3 s.
- The host's Sam is the partner body on her screen (`in.body`), known at once after his teleport, so `host far` is the quick
  path; the SEN1 bits are the slower one for a copy he unloads or hides near himself.

**Status:** `enemy_sync 0` adds `[enemy] host guard (M0): on|off, entries refused n (host unrealized / hidden / far), mirrors
released n (host unrealized / hidden / far), hidden here for the host now n; entry err max 0 m, host far 1500 m`. `[config]
enemy_host_guard=1 enemy_entry_err_max=0 enemy_host_far=1500 enemy_host_hide=0` at start. The launcher writes none of the keys.

**The gate `two-games-enemy-statues`** (both at the MULE camp south-west of Lake Knot City, every MULE resurrected, mirrors up;
the host teleports to Mama's Lab, 2.03 km): every lease released by the guard (`host far`, `host unrealized` or `host hidden`,
not silence) within 3 s of the command; 2 s after the first release no frozen mirror; 15 s later still none; no HITRES refused
as unrealized. Since the round 20 review the host then comes back to the camp: `mirror on id=` again within 20 s, mirrors
`n>=1`, no `entry_far` refusal (still 04). Not run yet with that step.

| Run | Result |
|---|---|
| `20261124-220850` | fail: the status-line regex did not match (scenario fixed) |
| `20261124-221023` | pass, but by silence: released 3.66 s after the teleport (388 re-entries refused; `n=0` then and 15 s later) |
| **`20261124-221751`** | pass with `enemy_host_far`: the goto at 66.344 s, all 10 leases `host far` at 66.687 s (0.34 s); `n=0` at +2 s and +17 s; 572 (later 5052) entries refused, 10 released |

Stills 02 / 03 of `221751`: her own game's MULEs live and attacking her (one grappling her with the electric effect, another
running at her with red eyes). No statue. `two-games-enemy-mirror` (`20261124-221952`, pass, 189 steps) with the guard on:
0 refused, 0 released; `enemy-compare.py` tags 1-4 p95 0.16 / 0.29 / 0.13 / 0.08 m: PASS.

## 9. P2: her hits on the host's enemies and their outcomes (round 17)

`session.ini enemy_hits` (default on with `enemy_sync`), `enemy_combat.{hpp,cpp}`, the SCB1 codecs in `enemy_wire.*`, the
pure rules in `enemy_rules.hpp` (`HitVerdict`, `HitDedupe`, `ToLocal` / `ToWorld`, `HostSerial`, `RateLimit`, `ApplyGate`,
`OutcomeOf`, `MergeOutcome`, `DeadRelease`) and `shotw::MirrorBulletRule` in `shot_wire.hpp`. Both games need it (SEH1 parts
bit1 "hits": `[link] combat parts: ... hits on`).

### 9.0 Corrections to the plan and to this document (r-p2, verified in Ghidra and in runs)

- **The Humanoid handler is the wrong hook for MULEs.** A MULE is a `DSControlledEntity`: its MsgDamage goes to its components
  (DSMuleDamageComponent's handler `0x142B020F0`, reached through the thunk `0x142B2D250`), never to the Humanoid handler
  `0x1437393D0`. That is why `rcx matched` was 0 in every P1a run. `npc_damage` stays as it was; P2 does not use it.
- **One place sees every hit given to an entity**: Entity OnHit `0x142349A10` (the receiver's vt+0x10 for every entity
  receiver, receiver = entity + 0x38; it jumps to `[0x147BC4E70]` vt+0x40, QueueDamage). Bullets (BulletDamageA / B) call it
  directly; the attack sphere query (melee, tackles, vehicle rams) and the BT reaction's single delivery `0x14298BAB0` queue a
  job that calls it. Area damage `0x1429361D0` and four other direct MsgDamage senders bypass it (the MULE handler sees those).
- **EDSMulePhase** has six values: 0 Normal, 1 Return, 2 PreCaution, 3 Caution, 4 Evasion, 5 Alert (section 2.3 lists four);
  **EDSNpcDefeatType** also has 4 Dying. P2 does not sync the phase (its field on a realized MULE is P1b-0's).
- The plan's 4.4 row for P2 ("first terminal state wins", "released for a death animation") is replaced by 9.4: down is not
  terminal (a fainted MULE gets up), dead is sticky, and a mirror is never released for a death animation.
- The local player's actor id is **0** (the registry's vt+0x40 and P+0x20 of a context owned by Sam, run `141609`); a context
  with no owner, or the partner body's, carries 0x1FFFFF.

### 9.1 The guest: her hit on a mirror becomes a HIT

- **G1** (the drop at the bullet, `shot_sync` JudgeBullet): her own round (not a replay) on a frozen mirror or a part of one
  passes to the game while the hits are captured and the receiver is an entity receiver whose vt+0x10 is OnHit
  (`MirrorBulletRule` pass_capture; `[shots] our Sam's own round on a frozen mirror passed to Entity OnHit`): the DamageInfo is
  built, her impacts and the bullet-hit message to her Sam stay. Every other bullet on a mirror is dropped as in P1a.
- **G2** (a detour on OnHit, any thread): the receiver's entity and its +0x70 parents (4 levels) against the frozen mirrors.
  A mirror's hit is **always dropped** (no QueueDamage, ApplyDamage, stats or telemetry in her world). It is hers when the
  attacker is our Sam, his weapon or a part of him (her rounds name her `DSWeaponEntity`), the vehicle she drives (untested),
  or P+0x20 is our player id. Hers, with an attack a HIT can carry (1..0x18D, not 0x180: her aim sends AimTarget 0x180 to the
  MULE she aims at, about 30 a second), goes into a lock-free ring of 64.
- **G3** (a detour on the MULE damage handler `0x142B020F0`): the direct senders' hits on a mirror, the same way (kind direct).
  No direct sender reached a mirror in any run.
- **The game thread**: the 300 ms dedupe (the same key, serial and attack; the job path delivers one hit several times: 21
  dropped in run `142244`), the lethal policy (`enemy_hits_lethal`, default 0 then, 1 since 2026-12-06 (section 35.4): with 0 a round whose attack does damage is refused;
  9.9), the values' ranges (`HitValuesOk`, 9.9), the point turned into the mirror's yaw frame (refused beyond 8 m), then SCB1
  HIT messages (up to 12 a message) on channel 6: `[enemy] HIT sent #n id=XXXXX attack 0x.. kind
  bullet|sphere/job|direct|test part P ...`.
- **Her own feedback**: her impacts, tracer and the bullet-hit message stay; the flinch and the fall come from the host's pose
  frames (SEP1). Missing (documented): her copy's own hit reaction, the MULE's pain voice, the damage-dealt message to her Sam,
  her HUD's markers over a downed mirror. No hit marker was seen in her stills (02 of runs `142244`, `142649`).

### 9.2 The wire: SCB1 on the reliable channel 6

Header 16 B: `'SCB1' | u8 type | u8 version 1 | u8 n | u8 0 | u32 guids_fp | u32 seq`. Types: 4 HIT (n 1..12, 80 B each: key,
hit_seq, attack, kind, flags, serial, the context's b12E / b180 / v130 / power / v188, part, amount, mult, a20, the point in
the mirror's frame (f32, |each| <= 8 m), the normal (q15), the impulse (x100), t_ms, her distance in dm), 5 HITRES (n 1..64,
12 B: key, hit_seq, result 0 applied .. 10 hidden, 11 lethal, 12 values, owner mode, defeat now), 6 OUTCOME (n 1..32, 24 B:
key, defeat 0 none / 1 faint / 2 sleep / 3 restrained / 4 dead / 5 other down, cause 0 host / 1 guest / 2 resync / 3 revive,
ver, state +0xEA0, downbits (+0xEA4 >> 19) & 0x3F, phase 0xFF, the host's outcome epoch (9.9), health, stamina, the last applied
hit_seq), 7 PHASE (reserved, refused), 8 RESYNC
(n 0), 11 PLACE (round 27 run 4, host to guest, hidden runs only, n 1, 24 B: `u32 id | u32 place_seq | i32 x mm | i32 y mm |
u16 yaw | u8 arm code 1..9 | u8 0 | u32 sender_ms`: op 11's point for her, 16.6). Strict decoders (`st_enemy_wire_tests`). Nothing is sent before both beacons carry the hits part and mirroring is on; a
fingerprint mismatch is refused `world`. SEN1 state bits 2-4 carry the host's defeat as well. Her rifle at 10 rounds a second is
about 1 KB/s.

### 9.3 The host: applying a HIT (method M1, `enemy_hit_path=direct`)

`erules::ApplyGate` (host, mirroring, hits on, the same fingerprint, a valid attack, no test HIT outside a hidden run, the
values within `HitValuesOk`'s ranges, not lethal while the host's `enemy_hits_lethal` is 0, the actor realized, not dead, not
hidden / asleep / held, at most `enemy_hit_rate` (30) a second per enemy and 60 in all, the point within 3 m of the root), then on the
game thread under SEH, as BulletDamageA does for a bullet:

1. `recv = entity + 0x38` with its entity byte set and vt+0x10 OnHit (else `receiver`).
2. `ctx = 0x14298AC90(owner, attack)`, `P = 0x14294DDF0(ctx)` (= ctx + 0x120), P+0x0C and P+0x18 (the resource) checked.
3. P stamped from the HIT: the serial (`HostSerial`: `0x5C000000 | guest serial`, or `0x5D000000 | hit_seq`; a further guest's has her slot in bits 21 to 23), b12E, v130,
   b180, the power, v188; in the credit mode P+0x20 = the player's attacker id (0).
4. A 0xB0-byte DamageInfo from `0x142314190(DI, Q(ctx+0xE8), &[0x147BC3B80], amount, &impulse, a20, -1, part)`, the point
   turned into the host copy's frame at DI+0x80, DI+0x98 = 1, the normal, the multiplier.
5. `recv->vt[0x10](recv, DI)` (OnHit -> QueueDamage -> ApplyDamage: a bullet's path), then `0x142463390(DI + 0x28)`.

`[enemy] HIT applied #n id=.. attack .. part .. owner credit (ctx .., serial 0x5C......, attacker id 0x1FFFFF -> 0x0) ...
delivered`, HITRES, and two ticks later `[enemy] HIT effect id=..: health a -> b, stamina a -> b, sleep .., restraint ..,
state s -> s`. M2 (`enemy_hit_path=query`, partner_tackle's attack sphere query on the point, 0.25 m, only that MULE) is the
fallback.

**enemy_hit_owner** (P2-0 B): `credit` (default: the partner body owns the context, so the falloff and the AI's attacker are
her place and her body, and P+0x20 = the player's id credits the host's Sam), `body`, `none` (owner 0: no attacker), `sam`
(the falloff from the host's place; never the default).

### 9.4 Outcomes

At 10 Hz the host reads +0xEA0 / +0xEA4 (and the component's health / stamina) of its 10 Hz class and of every enemy hit in
the last 30 s, and every tick those hit in the last 3 s (the damage component cached per entity, checked by its vtable and its
entity): `OutcomeOf` (3 / 5 dead; 4 faint, sleep or restrained by bits 19 / 20 / 21, else other down; anything else
none). A change bumps its version and sends an OUTCOME (cause guest when one of her HITs was applied in the last 3 s; revive
when dead turns back to alive, the only way out of dead): `[enemy] OUTCOME id=XXXXX none -> faint (state 4, bits 0x404C0000;
cause guest HIT #7) ver 1`. The guest merges it (`MergeOutcome`: newer versions only, dead sticky unless revived):
`[enemy] OUTCOME id=XXXXX none -> faint ver 1 (cause guest; ...): the mirror lies with the host's frames`. A RESYNC on hits
on, a new link session and a new world brings every non-none outcome back. Each OUTCOME carries the host's outcome epoch (a
new one each host world or link session, its versions starting again at 1): a new epoch drops her table first.

- **Down**: the mirror stays frozen and posed from the host's frames: it lies where the host's lies and gets up with it. If the
  lease gives it back (range, silence), it is given back alive and stands up in her world (`released while faint on the
  host`); when she returns it is frozen lying again.
- **Dead**: still posed while the host sends (the host poses a dead enemy too, in the 5 Hz half). When the lease ends it is not
  given back alive: Occupied{0} / Required{0}, then hidden and put to sleep (`released dead: hidden and asleep here`); Eligible
  refuses it afterwards. Restored (`shown and woken again`) when the host's is alive again (a revive, a new host epoch), on
  link loss, the gate off, a reset, a world change (the actor gone: forgotten) or a fault. Untested in a run (no lethal round
  was fired; lethal rounds are refused by default).
- **Attribution and the online gate**: in the credit mode the takedown is the host player's (+0xEA8 bit 4, the neutralize
  message and counter, the victim's stats and telemetry): the host's normal game. Her world never applies a hit on a mirror,
  so nothing is credited, counted or uploaded there. Every run: 0 game-server writes, 0 cloud uploads on both games.

### 9.5 Byte checks

`[enemy] hits: byte checks 41/41 ok (onhit, muledmg, stamps, apply, outcome, entry)` in every run: OnHit (24 bytes and its
global), the MULE handler, its thunk and three of its instructions, BulletDamageA's stamps and its two globals, the context,
its parameters, the DamageInfo init (+0x68, +0x78), the handle set / release, the MULE state setter and store, the down setter,
the component's fields (+0x1EC, +0x1F0, +0x1E4, +0x1F8, +0x1E0, +0x314, +0x1DC), DsIsMuleDeadOrFainted, the damage entry's
part / attacker id / serial / attack, DSMuleDamageComponent's vtable entries and the context type. A failure of the MULE
handler's group leaves G3 out; any other turns the hits off (`[enemy] hits OFF: byte check FAILED`).

### 9.6 P2-0: `enemy-hit-probe` (solo)

Three runs; `20261124-141609` gave everything (it failed only on the optional restraint):

- **Her rifle's hits** (C, the watch at OnHit): attack 0x47 (Non-Lethal Assault Rifle), kind bullet, attacker her
  `DSWeaponEntity` (a weapon of our Sam's), P+0x20 = 0 (our id), power 12.5, v130 1.0f, b12E 45 (the weapon id), parts 5 / 2,
  the point valid, the receiver `DSControlledEntity` with OnHit at depth 0. Each round took 153.8 stamina (1000 -> 846.2 ->
  692.3). Her aim sends 0x180 (AimTarget, amount 0) about every 30 ms. The MULE handler saw the same hits after ApplyDamage.
- **The attacks** (A): 0x47 damage 0, stun 200 (non-lethal); 0x01 damage 250 (lethal); 0x117 stun 300; 0x10B stun 200; 0x102
  (bola) nothing; 0x18 (tranquilizer) stun 100; 0x15C stun 100000; 0x0D damage 2000 with the falloff (4.5 / 3.5 m).
- **The owner** (B): a Sam-owned context's P+0x20 = 0 = the registry's player id; the body's and owner 0's carry 0x1FFFFF; all
  three of class `AttackEventContextGame` with the type check passing, power 0.0 in a fresh context (the HIT carries the
  bullet's). The default is `credit`.
- **M1 works** (E then D, credit, direct): a chest hit -153.8 stamina (as her own round), a hit at the component's head part
  (+0x528 = 1) -461.5 (the headshot, x3), the faint at the sixth hit (`none -> faint (state 4, bits 0x404C0000)`, +0x314 = 1).
  M2 (the query) at the chest kept the MULE (DI part 2) and took the same stamina; at the head point (1.62 m) it found nothing.
- **Sleep** (G): 0x18 fills the sleep gauge by 76.9 a hit; at 1000 `none -> sleep` (state 4, bit 20). **Restraint**: 0x102
  through the apply never restrains (state 2 only): the bola's restraint is not its damage message (not P2's).
- The dumps tag 1 (calm), 2 (fainted) and 5 (alerted) are in the run's log for P1b-0.

### 9.7 The gate: `two-games-enemy-hit`

Three runs (hidden-testing.md "Enemy hits"); the last two passed; `20261124-142649` (the final scenario, 108 steps, launcher
Local test files, no ini line):
- The wire: test HIT #1 (0x47 at the mirror's chest) sent, applied (`stamina 1000.0 -> 846.2`), HITRES applied.
- Her rifle: 14 HITs of kind bullet, all applied (`hits: rx 15 applied 15 refused {...0}`), the host's `none -> faint (state 4,
  bits 0x404C0000; cause guest ...)` and hers `none -> faint ver 1 (cause guest ...)` for the same id 02029;
  `enemy-hits.py`: PASS (every hit_seq once on the host, none twice, no refusal, her mirror frozen until her outcome table).
- Run `142244` the same with 11 HITs, two of them attack 0x15E (sphere/job, her Sam's own, at 0.8 m from the MULE: no effect
  on its stamina), and 21 deduped.
- The stills (contact sheet: round 17 scratch `p2\sheet.png`): 01 the same MULE crouched by her on both screens; 02 her burst
  on hers, her replayed tracer on his; 03 a/b the MULE lying in the grass under both crosshairs at (1564.06, 1012.08) on the
  host and (1564.08, 1012.10) on hers; 04 still down 8 s later. No hit marker in her 02.
- Every run: saves unchanged, restored, no violation, 0 cloud uploads, 0 game-server writes, the online gate on both.
- `two-games-launcher-local-test` (`20261124-142959`): PASS with `enemy_hits=1 (default: on with enemy_sync)` and `hits on` on
  both.

What the host's MULE did: after the test HIT (credit: the partner body is the attacker) it went for the partner body and the
host (run `142244`: it fainted where the host had stood); on her screen the mirror did the same.

### 9.8 Risks and open points

- Lethal rounds (refused by default then: `enemy_hits_lethal=0` on either game; allowed by default since 2026-12-06, section 35.4), a dead mirror's release (hide and sleep) and its
  restore, grenades, the bola, melee, strand tie-ups and vehicle rams on a mirror are untested (G2 / G3 capture what reaches
  them).
- Only the nearest `enemy_pose_count` (6) mirrors are posed: a MULE she downs farther away is placed (SEN1) but stands frozen
  on her screen. Down and dead ones are posed at 5 Hz and never take a live one's fast rank.
- The host's MULE perceives the partner body as its attacker (credit / body): it may go for her body on the host's screen while
  her own copy stays frozen.
- A downed mirror released by range stands up in her world until she returns.
- Her HUD shows no marker for a downed mirror; no pain voice; possibly no hit marker.
- Demens use DSMuleDamageComponent [not run]; warriors (DSWarriorDamageComponent) are outside P2.
- The first P2 OUTCOME of an enemy already dead in the host's save carries cause host; a resurrect is a revive.

### 9.9 Review fixes (round 17 review, no run yet)

- **Lethal**: `enemy_hits_lethal` defaulted to 0 until a lethal run passed; since 2026-12-06 it is 1 (the user's decision: she can
  kill every enemy; section 35.4). A kill counts as the host's, in the host's save; an undisposed corpse leads to necrosis there. Both games apply their own setting: the guest does not send a lethal round, and
  the host refuses one (`HITRES lethal`) when ITS setting is 0, by the HIT's flag or by its own registry entry for the attack
  (damage +0x24 > 0). Her rifle's 0x47 (the Non-Lethal Assault Rifle) and the tranquilizer 0x18 do no damage: unaffected.
- **Values** (`erules::HitValuesOk`, both games): the DamageInfo amount 0..500, the multiplier 0..4, a20 0..2, the context's
  power (P+0x64 as f32) 0..100, the part below 32 or none. The probe and the gate saw amount 0, multiplier 0.11..1, a20 0.4..1,
  power 12.5..13 (her rifle) and 1 (the test HITs), parts 1..10. Outside: not sent, and refused on the host (`HITRES values`).
  A direct HIT (kind 3, the MULE handler's layout) is accepted within these ranges: the handler's msg+0x20 DamageInfo was read
  in the probe's watch (`at the MULE handler`) with the same attack and parts as OnHit's.
- **Test HITs** (kind 4) are refused on the host outside a hidden run (`HITRES attack`).
- **Late HITs**: a HIT that waited more than 1 s for the link (a full window, a stall) is dropped before sending, and at most 64
  wait (the oldest goes): no late burst of hits.
- **The query path** reports `the query kept nothing` (not applied) when no part of the MULE was in the sphere.
- **The outcome epoch** (OUTCOME byte 11): see 9.4.
- **Pose slots**: a down MULE (not only a dead one) is posed at 5 Hz and never counts in the live ones' fast ranks.
- **The dead release** is restored (9.4).
- **Her copy's vitals** are in her outcome table (`enemy_sync 4`: `; her copy: health .. stamina ..`); the gate requires her
  fainted mirror's stamina still 1000.0 (her world never applied her rounds).
- **The host's outcome read** runs at 10 Hz (every tick only for the enemies she hit in the last 3 s), the damage component
  cached.

## 10. P1b: ownership by proximity (round 17, `session.ini enemy_owner`; per camp and on by default since round 21: section 13)

An enemy near the guest and far from the host is run by HER game: it notices her, targets and shoots at her Sam, and her hits
on it are real (her world's own damage). The host's copy becomes the frozen mirror, driven and posed from her frames, and her
owned MULEs' rounds are replayed on his screen from it. It goes back to the host when she leaves (calm) or by a forced rule
(whatever its phase). `enemy_owner=1` on both games (SEH1 parts bit3 `kPartOwn`); the launcher writes no key (and players cannot
set it: the launcher's session.ini is one-shot). None of the 8 gate runs passed and its steps D and E never ran in a game
(10.6), so the default stayed 0 and `two-games-enemy-own` is `select: probe` (run by name only).

Round 21 corrections (section 13): the unit of ownership is the camp, not the enemy: the host decides per camp
(`erules::CampDecide`) and the per-enemy `HostDecide` of 10.1 no longer runs; a MULE in no camp list is a camp of its own (a
"loose" camp, r 10 m), for which 13.2's distances are P1b's (40 / 15 / 60 m) but the hold is 15 s (not 10), her cap 32 (not 16),
the host-nearer back is new and the damaged rule is gone (`HostDecide` stays in enemy_rules.hpp for `TestOwnProperty` only).
The beacon part is `kPartCamp` (32), not `kPartOwn` (8): this build never sends 8, so it never runs 10.1's per-enemy rules
with a v0.33 partner (13.1). The hand-over (10.2), the wire (10.3) and the byte checks (10.5) are unchanged, except that an
unloaded camp's OWN carries no place and no phase (13.2). 10.1's "her outcomes do not reach the host yet" is fixed (13.4: carried at the return). `enemy_owner` defaults to
on with `enemy_hits` (`cfgval::kOwnerDefaultOn`) since the P1c gate passed (13.7).

### 10.0 Corrections to the plan (plan.md section 8) and to 4.3 (r-p1b, Ghidra and runs)

- The phase is the DSMuleGameActor's `+0x110` (EDSMulePhase 0..5; GetPhase 0x142ECFF7D reads it), set by SetPhase 0x142ACF630
  (exact) and RisePhase 0x142ACE9D0 (max(old, new): the escalation-only lever). SetNpcIndividualPhase is an AI action, not a
  phase setter. No dump probe was needed for P1b-0.
- Camps: the MULE manager `[0x147BF09D8]` +0xD8 / +0xE0 the CP actor ids; a CP (DSMuleCPGameActor) holds its phase at +0x210
  and its members at +0x4C0 / +0x4C8; its push 0x142B37EB0 escalates members with 3 / 5. Run `20261124-151238`: the camp SW of
  Lake Knot City sat at PreCaution (2) with its MULEs at Normal, so "alerted" is Caution (3) and up for a camp and for a MULE
  (`erules::Calm`: phases 0..2; `CampAlerted`: 3..5). The first walk logs `[enemy] camps: n=9 of 9 ids (class
  DSMuleCPGameActor), members n=116`.
- "Realized on both" is dropped: the host follows a guest-owned enemy as a frozen mirror when its copy is realized there, else
  as a far follower (vt+0x40 variant A at 2 Hz); it freezes it as soon as it is realized.
- Silence is 3 s; the host's lease never releases a guest-owned copy (only the ownership rules do).
- Take also needs the host beyond 25 m (the take and back rules overlapped).
- No world id is shared: SCB1's header keeps P2's guids fingerprint; the host's combat generation travels in each OWN entry
  and in SEN1's gen_tag.
- The 8 pose slots are shared by capture and apply on both games (`erules::PoseAlloc`, apply first).
- Her camp alerted is NOT a refusal (spec 3.2 step 3 dropped): run `20261124-151942` showed a camp that saw her once stays
  alerted for a minute, which would keep every MULE of it the host's. The guest takes it; her camp's push makes it join.
- Our Occupied{1} also reaches the MULE weapon's handler (0x142B07FB0 -> weapon +0x268 = 1, the weapon update idles while set).
  Every release puts +0x268 back when it was 0 before our freeze and the release left it set (`[enemy] weapon flag
  restored`). In the runs it was always 0 after the release (`weapon268 0` in `taken here`), so no write happened.
- The save: the game refuses a forced save inside the MULE camp (run `151458`: reasons 0x2), so the solo save probe of the spec
  was not run (and solo has no in-world load: `save_guard 3` needs a host session). Instead the host never lets a save capture a
  copy it froze: while any copy is frozen and `saveguard::Busy()` (a save pending, queued, captured or written) it resets
  ownership at once (`[enemy] own reset (the host's game saves)`), and it takes nothing while a save is busy. P1b needs the save
  reads (the `save_guard` byte checks) on the host. [I] a capture in the same frame as the post is not excluded; not run.
  Review fixes: every host-frozen copy counts for this reset (the table's, the followers' and the returns a cutscene holds:
  those are posted at once while a save is busy, and a return is never held by a cutscene while a save is busy).

### 10.1 The rules (`erules::HostDecide`, pure, the host at 2 Hz)

Take (host -> guest) when all: the guest within 40 m; the host at least 15 m farther than she is and beyond 25 m; the host's
copy calm (phase 0..2) and its camp not alerted (or unknown); not damaged (its damage component's health or stamina fell since
the last change, `ecombat::Vitals`), not dead or down; no cutscene on her side, fewer than 3 refusals a minute; the host's copy
not sequence-only, not held, not hidden or asleep, not in a vehicle, no host cutscene, no save busy, the guards in; the 10 s
hold over; she owns fewer than 16; fewer than 4 changes this second; both beacons carry `kPartOwn`. The nearest candidate's
reason is logged: `[enemy] own: no take id=.. (guest .. m, host .. m, phase .., camp .., damaged .., hold .. s): <why>`.
Back by proximity (calm, after the hold): she is beyond 60 m, or the host within 20 m. Forced back (ignores phase, damage and the
hold): refused, forced (`enemy_own`), no OWNACK within 3 s, silence 3 s, beyond
`enemy_mirror_radius` + 20 m (no partner body on the host: beyond any range), unrealized or held by a sequence on her side.
Dead or down on her side (her SEN1 entry's kDead or its defeat bits 2-4, `OutcomeOf` of her copy): it stays hers, never handed
back by proximity (review: the host's copy would get up alive at her place while hers lies); only the forced rules end it. Her
outcomes do not reach the host yet: a forced return of one she killed brings the host's copy back alive (her copy is then
left lying as her world's corpse, never frozen and posed from the host's standing frames; Eligible refuses a dead one). Faint and sleep on her side keep it hers until
it gets up.
Resets (everything the host's at once, a new generation, OWNRESET when the link stays): a world or the link changed, the gate,
`enemy_sync 2`, `enemy_sync 8 0`, a fault, a host save. A reset for a world change also releases the host's followers that
still read as the same in-use MULE frozen by us (a private room, a short not-ready dropout: the same actors). `[enemy] own: kept
by the guest id=.. (...)` every 10 s.

### 10.2 The hand-over

Take: the host freezes its copy first (Occupied{1}, bit 14 read back; else no OWN, hold 10 s), drops it from its SEN1
schedule, shooters and captures, sends OWN (place, yaw, velocity, phase). She checks her copy (a live frozen mirror, realized,
alive, bit 14 ours, no cutscene, under 16), teleports it to the host's place, sets its phase (SetPhase) when it differs,
releases it (Occupied{0}, Required{0} when bit 13 was clear) and answers OWNACK(taken); from then she sends its SEN1 (flag
kOwnerGuest, the epoch byte, its phase, kDamaged) at 10 Hz, its pose (SEP1) and its rounds (SFX1). Back: OWN(host); she freezes
her copy again at once (a P1a mirror from then: its lease's silence clock starts at the freeze) and answers OWNACK(released)
with its final place and phase; the host teleports its copy there (only within 10 m of where its follower stands and at most
3 m below it, `erules::BackPlaceOk`; else `her place refused ...: released where it stands`), raises its phase with
RisePhase(min(hers, Caution)), then releases it (`back here (...; phase raised a->b | kept a; health not carried; ...)`). Two
thinking copies only inside a bounded window (the property test, `TestOwnProperty`: messages delayed up to 6 s, her refusals,
the decisions through `HostDecide`): a reset until she has the OWNRESET, or a back whose OWNACK timed out (3 s) while her
OWN(host) is still in flight, until she has it; each at most the link's delay. Zero thinking only while a hand-over is in
flight (at most two ack timeouts and a 2 Hz decision, 6.5 s). The host counts `no-owner>1s` (an OWNACK later than 1 s, a back that
timed out) and `two-thinking` (her re-freeze did not take).

### 10.3 Wire (enemy_wire.hpp)

SCB1 (channel 6, P2's header): type 3 OWN and 9 OWNACK, n 1..16, 40 B each (`u32 gen | u32 id | u16 epoch | u8 owner | u8 reason
| u8 phase | u8 flags | u16 result << 8 | refusal | i32 pos[3] mm | u16 yaw | i16 vel[3] cm/s | f32 health (NaN)`), type 10
OWNRESET (`u32 gen`); type 11 PLACE is 9.2's (ecombat's, 16.6). ecombat drains channel 6 and hands these three types to `esync::QueueOwnMessage`; while ecombat does not
drain (not installed, stopped), enemy_sync drains it. SEN1: header flags bit1 from the guest, bit2 a cutscene there; gen_tag the
host's generation; entry flag bit2 kDamaged, phase `+0x110`. The host takes her entries only for ids she owns with the epoch
byte; she never takes the host's for one she owns. Shots: `shots::SetEnemyShots` is a mask (bit0 capture the owned shooters'
records, bit1 replay; P1b 3 on both).

### 10.4 Debug actions, logs

`enemy_sync 5` the ownership table; `enemy_sync 8 0|1` ownership off (a reset) / on; `enemy_sync 0` adds `[enemy] own: on|off
(..), owned here n=.., guest-owned n=.., pending n=.., changes take .. back .. forced .. refused .., no-owner>1s .., two-thinking
.., resets .., gen ..`; `enemy_own <id | 0 | -5> <1 | 2>` (hidden runs, the host) a forced hand-over; `enemy_look -7 <m>` the
nearest enemy the guest owns (`-5` stays P2's newest HIT). Logs: `OWN id=.. -> guest (proximity: guest .. m, host .. m; ...)`,
`taken here`, `refused here`, `-> host (far .. m | host near .. m | silence .. s | range .. m | ...)`, `given back here`, `mirror
on id=.. (given back ...)`, `back here`, `own reset (..)`, `owned here: n=.. (ids ..); guest-owned n=..; ...` every 5 s,
`owned id=.. phase a -> b (..; its camp ..; weapon268 ..)` (guest), `an owned enemy hit our Sam: attacker .. id ..` (guest, the
first 8), `[shots] owned rounds' hits: our Sam n, the partner body n, other n`.

### 10.5 Byte checks (group own; a mismatch turns P1b off, P1a stays)

SetPhase 0x142ACF630, RisePhase 0x142ACE9D0, GetPhase's read 0x142ECFF7D (needed); the camp lookup 0x142AF93F0, the camp
phase 0x142B649DD, the camp members 0x142B37FD2 (optional: the camp phase unknown without them). `[enemy] own byte checks:
6/6 ok` in every run.

### 10.6 The gate `two-games-enemy-own`

Eight runs, all with saves unchanged and restored, no violation, 0 game-server writes, the online gate on, no `[enemy] FAULT`,
byte check failure, `[shots] FAULT` or OTGC write.

- `150947`, `151238`: no take: the camp's phase 2 (fixed: 10.0). `151458`: takes work (02029 at 12.3 m, the host 64.8 m;
  0202E); the host's follower err p95 0.06-0.46 m; the forced save refused by the game (step removed). `151701`, `151942`: no
  calm back: her owned MULEs went to Alert 13.6 s after the take with her 12 m off (diagnostics added; A / B reordered).
- `152417`: A and B pass (take, `back here` by far, `given back here`, a mirror again); C: three taken again, Alert 3 s after her
  burst, no round in 60 s (they carried no gun; weapon +0x268 0).
- **`152731`** (the contact sheet): A, B and C pass up to the first-hit line: her owned rifleman 0202F fired 44 rounds
  (`enemy sent n=44`), its real rounds hit her Sam in her world (`owned rounds' hits: our Sam 70`), the host replayed them
  (`enemy replayed n=38 (muzzle 38`); stills 03 (16 pairs); census tag 3: her owned ones `alert 5`, the host's copies `alert 0`
  with bit 14 set; `enemy-compare.py`: tag 1 p95 0.19 m (the owned 02029 0.25 m), tag 3 p95 0.24 m: PASS. It failed on
  `enemy replay #..'s first hit ...: the partner body`: of the replays only 7 hit anything on the host (4 other frozen copies
  crowding her, 3 other), none her body. Not explained [I]: her body may take no bullet hit on the host, or the melee MULEs
  around her stand in the line.
- `153216` (the last run): A, B and C's take pass; `an owned enemy hit our Sam` (0202E / 02032 melee, the shield dropped them);
  the rifleman never fired in 45 s: the run failed at `enemy sent`.
- Steps D (forced back by range while alerted, the phase raised) and E (the status counters, `enemy_sync 8 0`) were never
  reached in a run: unverified in game (unit-tested only).

## 11. M1 probe: can a MULE on the host be made to go for her body? (round 20; `enemy_target`, hidden runs)

The question for "MULEs attack Fragile": on the host, her partner body (a `DSControlledEntity`) is never noticed by a calm MULE;
only a hit from her (P2) turns one on her. The probe tries three levers on MULE 02029 at the camp south-west of Lake Knot City.
Code: `enemy_combat.cpp` TargetProbe / TargetTick (12 byte-checked sites; a mismatch turns the probe off), the debug action
`enemy_target <op> [id] [arg]` (docs/debug-actions.md "Enemy hits").

**Addresses [V: Ghidra, byte-checked]:** `AlertForEntityWithPerfectThreatInfo` `0x1434EF1D0` (export thunk, jmp `0x1434D5A80`;
the owner's +0x88 bit 7 refuses, a null target +0x170 is a no-op), `AlertForEntity` `0x1434EF1E0` (jmp `0x1434D59D0`),
`IsHostileTowards` `0x142562F10` and `Entity::GetFaction` `0x142362980` (+0x178; both script exports with no direct callers),
RisePhase `0x142ACE9D0` (the phase object is `DSMuleComponent`+0x58, +0x110 = max(+0x110, phase)).

### 11.1 Runs

- `20261124-215710-two-games-enemy-target-probe`: reported FAIL with 0 failed required steps: 3 optional steps failed (`gear 37`
  on both, no cap worn; the camera-aim step never logged), so the host's stills show a postbox wall. Logs used.
- `20261124-220555-two-games-enemy-target-probe`: PASS, 74 steps, 132 s (the scenario as in the repo).

### 11.2 Results

- **Reads (op 0).** Her body: `DSControlledEntity`, +0x170 AI agent non-null, +0x178 an AIFaction, index 1. Our Sam
  (`DSPlayerEntity`) and the MULE: the same faction pointer, index 1. `IsHostileTowards` answers "not hostile" for every pair,
  MULE -> Sam included: the +0x178 faction is not what makes a MULE hostile. The MULE has a `DSAIIndividualComponent` (owner
  +0x48 the MULE, individual +0x50 a `DSAIIndividual`); her body and our Sam have none. Its phase object starts at 0.
- **L1 (ops 1 / 2), the alerts at her body** (29-41 m, run 1; 8-14 m, four perfect calls 2 s apart, run 2): MULE state 1 and
  phase 0 unchanged; the bits 0x2040000 gained a transient 0x200 about 3 s after the plain call. No turn toward her. The
  control at our Sam 80 m away: no change.
- **L2, hits owned by her body** (`enemy_hit_mode -3 1 0`, `enemy_hit 0x180 3`, then `enemy_hit 0x47 1`): applied (stamina
  1000 -> 846 on 0x47); it moved a little, no alert, no turn toward her.
- **L3, RisePhase (op 3)**: phase 0 -> 2, then 2 -> 3 (+0x114 = 100, decaying 83.8, 67.2); state and bits unchanged.
- **Natural notice (run 2, A)**: her body 8.3 -> 18.5 m from it, but behind it (+144..+167 deg off its facing): nothing. Still
  01: the MULE has its back to her and walks away.
- **Control (run 2, C)**: our Sam 12 m in front of it: it turned to face him within 2 s (-34 -> -1 deg), at 3 s the bits went
  to 0x42440000 and phase 5 (Alert), then it ran (12 -> 46 m) and the bits went back to 0x2040000. Still 03-host: our Sam
  crouched in the grass, the MULE running in the hangar, red alert edge markers. Still 03-guest: the mirror by the truck.
- **Her body's hit watch (op 4)**: on, 0 hits in the run (nothing struck her body).

**Conclusion [V: the runs above].** The game's perception takes our `DSPlayerEntity` Sam naturally; her `DSControlledEntity`
body is not perceived, and none of L1, L2 or L3 makes the MULE target it.

### 11.3 Next

- Either reverse how Sam's AI agent (+0x170) is registered as a perceivable target and compare it with her body's agent, or
- rely on P1b (section 10, `enemy_owner`, off by default): the MULEs near her owned by her own game, where her real Sam is
  perceived by the game itself. The practical path.

## 12. M2 probe: a visual stimulus for her body (round 20 stage 2; `enemy_target 8 / 9`, hidden runs; nothing on by default)

The design (round 19, option A, milestone M2 "she is seen"): the host's game runs the fight and her partner body is a real
target there. Section 11 showed that no alert, owned hit or phase raise does it. This probe tried the AI's own perception: the
stimulus a sensor sees. **It did not make a MULE see her. Nothing ships; no `session.ini` key was added; the README is unchanged.**

**How Decima's AI perceives [V: Ghidra, byte-checked; the runs below].** The AI manager (global `[0x147BE0D38]`) keeps stimulus
pools: visual at +0x80 (live list head +0x88, next +0xC8, at most 0x200; create `0x1425249A0` (pool, resource, pos f64[3],
vel f32[4], agent), persistent remove `0x14254CE00`), aural at +0x1A050 (list +0x1A0D8, next +0xA0). A stimulus: +8 resource
(`AIVisualStimulusResource`; +0x2C lifetime, -1 = persistent; +0x40 the visibility), +0x10 the source AI agent, +0x18 the
place (f64[3]), +0x80 life, +0x84 the off byte, +0xA4 a visibility multiplier. An `AIVisualStimulusComponent` makes one at its
activation (`0x14242CDF0`: component +0x30 -> resource +0x20, the entity's agent +0x170, the agent's place `0x14252D970` vt+0xF8),
kept at component +0x50. 10 byte-checked sites (`[enemy] stimulus: byte checks (10 sites): ok`; a mismatch turns ops 9 off).

### 12.1 Runs

- `20261124-224340-two-games-enemy-stim-probe`: FAIL (a step waited for a component read). It showed that our Sam
  (`DSPlayerEntity`) has no `AIVisualStimulusComponent`, nor has her body.
- `20261124-224836-...`: FAIL at a `waitnew` that came in the same tick as the previous line (now `waitlog`); logs used.
- `20261124-225003-two-games-enemy-stim-probe`: PASS, 75 steps, 114 s (the scenario as in the repo).
- `20261124-225504-two-games-enemy-hit`: PASS, 108 steps (the P2 gate, unchanged; a regression run for this code).

### 12.2 Results

- **Our Sam's stimuli (op 8, the walk).** 42 live visual stimuli at the camp; one by our Sam's agent: a persistent
  `AIVisualStimulus` (resource `AIVisualStimulusResource`, lifetime -1, +0x40 1.0, +0xA4 1.0) at his place (0.1 m off; the game
  moves it with him). 3 aural ones, one his (`AIAuralStimulusResource`, +0x40 60). Her body's agent has none. So her body is
  not seen because nothing stands for it in the pools; it is made somewhere other than a component (a player-only path).
- **A, the control** (her body 14 m straight ahead of MULE 02029, no stimulus): it walked on toward her (13.6 -> 4.9 m, its
  heading within 26 deg), state 1, phase 0: no notice.
- **B, her stimulus** (op 9 1: her agent, Sam's resource, the same multiplier): made (`hers made (mode 1: her agent)`), the game
  kept it on her place (0.00 m apart for 18 s, persistent, never off). The MULE walked to 5 m of her, turned away (+0 -> -122
  deg), state 1, phase 0, bits unchanged: **no notice.** Guest still 02 (9 s): Fragile by the hangar wall, no MULE in view.
- **C, the decoy** (op 9 3: a second stimulus with our Sam's agent, its place written to her body each tick): within 1 s the
  MULE turned from her (+1 deg) to face **our real Sam 67 m away** (+160 -> +19 deg off), held it 7 s, its bits gained 0x200
  (as with section 11's alerts), then turned back and away; state 1, phase 0. The sensor took the stimulus, but what it knows
  is the agent, and the agent's place is Sam's. Host still 03: our Sam in the grass outside the camp ("Guest 84 m" marker);
  guest still 03: Fragile on a rooftop, a calm MULE in the distance.

**Conclusion [V: the runs above].** A visual stimulus alone does not make a MULE notice an agent that is not the player's: with
her agent it is ignored; with Sam's agent the MULE turns to Sam. The filter is past the stimulus (the sensor or the knowledge
taking only the player, as the `GetPlayer(0)` calls in the MULE code suggest). The perception lever was not found, so the
perception test, the 4 s target hold and the M3 reverse HIT relay (it needs the MULEs to go for her body first) are not built.
The round-19 design's fallback is P1b (section 10).

### 12.3 Next

- Reverse the visual sensor's pass over the list (`DSAIVisualSensor`, RTTI `0x144c85f80`; `AIVisualSensor` vtable
  `0x143d4a9f0`, several of its entries have no Ghidra function yet) to find the check on the source agent, or
- P1b: the MULEs near her thinking in her game, where her real Sam is seen and hit by the game itself.
- A safety note for any later use: a stimulus made for her agent must be removed before her body is freed (the probe drops it
  when the body or its agent changes, a frame late at worst; hidden runs only).
- The probe's own safety (round 20 review): a stimulus the game has reused for another source (its agent or resource changed),
  or one from the old world after a world change, is forgotten without the remove (`hers forgotten`): putting it back into the
  pool would free what the game now owns, with no fault to catch it. The probe walks the lists and creates / removes entries
  from the mod's game-thread tick without the AI manager's lock: if the sensors ran on worker jobs at that moment it could race.
  A probe-only hazard (hidden runs); any later use must take the pool's lock (not found yet) or run where the sensors do.
  Op 9 also needs the target probe's agent-offset check (`entity+0x170`, `kTAgent`).

## 13. P1c: ownership per camp (round 21; `session.ini enemy_owner`, on by default with `enemy_hits`)

Fights near Fragile run in her own game. A MULE camp near the guest and farther from the host is handed to HER game as a whole:
its MULEs see her real Sam, chase her, shoot her, take her cargo, and her hits on them are her world's own damage. The host's
copies become followers (frozen, driven and posed from her frames; her owned MULEs' rounds replayed on his screen, P1b's
machinery). When the fight is over and she leaves, or the host comes nearer, the camp goes back to the host, with the downs
she caused carried onto his copies. The host's hits on his copies of hers are relayed to her game. Section 10 (P1b) is the
protocol underneath; this section is what round 21 changed.

### 13.1 Design (and what the spec planned that was not built)

- The host alone decides, per camp, at 2 Hz (`erules::CampDecide`, pure, unit-tested), and hands every member over with P1b's
  OWN / OWNACK / OWNRESET (SCB1 types 3 / 9 / 10; the protocol `TestOwnProperty` proves). The guest needs no camp knowledge: she
  takes and gives back per member as in P1b. There is no new wire type (the spec's CAMP / COWN / CSTAT, types 11-16, were not
  built): fewer messages, no camp id shared between the games, so the critique's B5 (camp ids not proven equal, namespaces
  colliding) does not arise.
- A camp is a DSMuleCPGameActor's member list on the HOST (the MULE manager `[0x147BF09D8]` +0xD8 / +0xE0 the CP ids; a CP's
  +0x4C0 count and +0x4C8 member pointers, 10.0); a MULE in no CP list is a "loose" camp of one. Membership is read from the
  host's lists at each walk (no first-read cache, no union with her lists: the critique's B4 fix is not needed when only one
  side's lists count). The camp key is logged as `cp XXXXX` (the CP's id) or `loose XXXXX` (the MULE's id). A member keeps
  its last CP key for 5 s when a walk misses it (`kCampKeyKeepMs`), and a failed walk keeps every key it had (review fix R2 /
  G12: a camp no longer falls apart into loose camps of one for a tick).
- Both beacons must carry `kPartCamp` (32). This build never sends `kPartOwn` (8) (review fix R1: a v0.33 host reads 8 as
  "run P1b's per-enemy rules", so a new guest would have been handed single MULEs by the old rules). A v0.33 partner (8 alone)
  gets no ownership: `own on` never logs (the link's `combat parts: ours 0x.. theirs 0x..` line shows its parts), and a partner
  that drops 32 while ownership is on turns it off with a reset: `[enemy] own off: parts: the partner's build has no camp
  ownership`.
- The camp walk, the takes and backs, the outcome carry and the follower guard run on the host's game thread (the mod's tick),
  inside the existing SEH-guarded enemy tick.

### 13.2 Geometry and rules (`erules`, enemy_rules.hpp)

- r: the members' spread (the farthest member from their centre), clamped 10..120 m. E (engage) = clamp(r + 30, 40, 150) m.
  H (margin) = clamp(0.3 r + 10, 15, 40) m. Left = E + 20 m. A loose camp (r 10) gets 40 / 15 / 60 m, P1b's distances.
- Distances are to the nearest STANDING member (all members when none stands): d_g to her body, d_h to the host's Sam.
- Take (host -> guest), every condition: not pending; both parts; at most 30 members; something takeable (standing, readable,
  not held, not hidden or in a vehicle on the host); d_g <= E; when the camp is loaded on the host (a member realized there):
  d_h >= d_g + H (the host wins ties), d_h > 25 m, every member calm (phase 0..2) and the CP not alerted (3..5); no cutscene on
  either side, her refusals under 3 a minute, no host save busy, the guards in; the camp's 15 s hold over (since its last change
  or refusal); her owned members + this camp's at most 32; 1 s since the last camp take and no other camp pending.
- A camp NOT loaded on the host (no member realized there): her distance alone decides (reason 13 `not loaded on the host`),
  and the host's member and CP phases are not checked: they are stale there (the AI does not run on the host), run
  `20261125-082959` held caution 3 for 40 s at 2 km after a range back while her game already ran the camp (M0 had released her
  mirrors). Her copies were never mirrors then, so she takes them as they stand (`no mirror here: it ran here already`).
- Back (guest -> host), forced first (ignore phase, hold and downs): a hard refusal; forced (`enemy_own`, a game sequence on a
  host follower); no OWNACK within 3 s; silence 3 s (her frames); beyond `enemy_mirror_radius` + 20 m (from the nearest
  standing member, so one far member never sends a camp back: review fix R3); EVERY settled member of hers unrealized or held
  by a sequence on her side for 2 s (only when the camp is loaded on the host; one member alone never does, the follower guard
  hides that one's host copy: review fix G3). The 1 s gap and the one-pending rule hold takes only: forced backs go at once for
  every camp.
- A member down on her side when its outcome cannot be carried (`enemy_owner_outcomes=0` or its checks failed): the camp stays
  hers (P1b's rule).
- Back by proximity: only calm (phase 0..2 on her side) and after the hold: she left (d_g > Left, `far`), the host within 20 m
  (`host near`), or the host nearer by H while within E (`the host nearer`, reason 14). A camp fighting her stays hers when the
  host walks in (`kept by the guest ..: alerted on her side`, logged every 10 s).
- Back by proximity counts the host's distances only when the camp is loaded on the host (review fix R9: an unloaded take with
  the host 30 m off came straight back); unloaded, only `far` and the forced rules give it back.
- Her refusal for one member that is not her mirror, not realized, dead, held or hidden there splits it out (that member stays
  the host's, the camp hers) and keeps it out of the camp's takes: 15 s, or for the rest of the host's world when it is dead
  there (`erules::CampNoTakeMs`; review fixes B2 / G1: one kill made the camp go back and forth every 15 s). Every other
  refusal sends the whole camp back and holds it 15 s (per camp). Only those hard refusals count toward her "3 a minute", once
  per camp (review fix B3: the split refusals of a big camp at her load edge blocked every take for a minute). A member she
  killed is put on the same world-long list when its outcome is carried.
- A straggler (a member that was down, held or in a vehicle on the host at the take and stands free now) joins her camp on its
  own when the camp is settled and calm, one a tick, under her cap and the 1 s gap (`erules::CampStragglerOk`, review fix G5:
  `[enemy] camp cp XXXXX: straggler id=XXXXX -> guest`).
- Her place: when the host loses her body (a vehicle, a respawn) her last place is held for 3 s before her distance is unknown
  (review fix G14; unknown with a camp of hers is a range back).
- A member she owns that is in no camp of the host's view (unloaded or unread there) is decided as a loose camp of one from her
  frames (silence, range, far): `[enemy] OWN id=XXXXX not in the host's view: -> host (...)` (review fix G11; it stayed hers
  forever before).
- The take of an unloaded camp sends no place and no phase (her copy is the truth there), and her side, taking a copy it was
  never frozen as, neither moves it nor sets its phase (review fix B1: the gate's unloaded take moved alerted MULEs up to 29 m).
- Hysteresis: no position takes and gives back at once (unit-tested sweep).

### 13.3 Byte checks

No new hook. The outcome setter 0x142AA8000 (k 0 faint, 1 sleep, 2 restrained) is byte-checked with P2's hits group
(`[enemy] hits: outcome carry checks ok (P1c)`); a mismatch turns only the carry off (`enemy_owner_outcomes` then acts as 0: a
down member keeps its camp hers). The carry group also checks the damage component's entry 0x142AF8FC0 (`48 89 5C 24 08 48 89
74 24 10 57 48 83 EC 20 49 8B D8 8B F2 48 8B F9 E8`) and the store of its pointer at 0x142AC09B9 (`48 89 87 90 0E 00 00 48 85
C0`, +0xE90), the spec's two sites (review fix R10). The wide attack ids need the game's attack registry (`[shots] attack
registry n=247, max id=0x194, 0x191 listed yes`); an implausible registry (0x57 missing, e.g. before it is filled) keeps the
0x18C cap. The registry is read again after every load (the tries reset with the bullet dummy), and it filters only the ids
above 0x18C: every id v0.33 replayed still travels without it (review fix R8). A HIT with the placeholder 0x18D is refused
(`kAttackMax` 0x18C, review fix N5).

### 13.4 Outcomes, hits and the follower guard

- Outcome carry (`enemy_owner_outcomes`, default 1): at every completed back (and at a reset) the host reads the state byte of
  her newest frame for that member and, when it is down, calls the outcome setter on his copy after the release: faint ->
  faint, sleep -> sleep, restrained -> restrained, dead or an unknown down -> faint (a kill on the host is not carried this
  round). A hit still queued on the copy defers it (up to 3 s). Her frame table for the member is cleared at the back, so an
  old frame never carries twice. `[enemy] OWN id=.. outcome carried: her faint -> faint here (k 0)`.
  Review fixes (R4 / R5 / R10 / G9): the setter never runs while the host's game saves or while a cutscene still holds the
  copy's return (`carry deferred (the host's game saves | a cutscene holds its return | a hit queued on the copy)`, given up
  after 15 s: `NOT carried: its return was held past 15 s`); it checks the actor is still that MULE and that its outcome is
  still none (`not carried: down here already (faint)`: never twice, never over a down the host caused); and a second after a
  carry the host reads the copy's outcome back: `[enemy] OWN id=.. outcome readback: k 0 -> now faint` (`: NOT TAKEN (a
  fallback)` or `: a mismatch (a fallback)` count as carry failures). A member she killed (dead there) is carried as a faint
  and stays out of every take for the rest of the host's world: on the host it gets up later, in her world it is a corpse
  (review G10: a known difference, said in the README).
- Host hit relay (`enemy_owner_hits`, default 1): while ownership is on, the host captures his own hits on his followers of
  her members (P2's capture path, the same kinds and lethal policy: lethal refused with `enemy_hits_lethal=0`) and sends them
  as type 4 HITs; she applies them with P2's apply (`HostHit(relay)`), no HITRES or OUTCOME back: `[enemy] relayed HIT #..
  id=.. attack 0x47 from the host (kind test): applied to hers` (or `refused: <why>`; the kind is bullet, sphere/job, direct
  or test). Relayed hits have their own counters (`relayed`, `applied`) and no longer count in her P2 hit counters (review
  fix N3). The credit stays the hitter's player in her world (owner 0). His real rifle at a follower is a gate step (13.7,
  review G6), proven in run `20261125-101853` (`HIT sent #2 id=02029 attack 0x47 kind bullet`, 13.9 m from her; hers `relayed
  HIT #2 .. (kind bullet): applied to hers`); his melee goes through the same capture (`direct`) but no run has hit a MULE with it.
- The follower guard (`enemy_follow_guard`, default 1; M0 the other way, the 8.10 asymmetry): a host follower of hers is hidden
  while her newest frame says not realized or held by a sequence there for 1 s, or no frame came for 3 s; shown again when her
  frames say realized and free, and at every return. It reads her `kRealized` / `kSeqHeld` bits and, since the review (N6),
  `kHidden` too unless the member is down or dead there (a down MULE is never hidden here). Since the camp back needs EVERY
  member bad for 2 s (13.2), the guard is what handles one member (review G3 / G4); `enemy_camp 4` on the guest hides her owned
  copy to prove it in the gate. Far followers that realize on the host are checked every tick (not at 2 Hz) and frozen at once
  (review fix R6), except while the host's game saves.
- The wide attack ids (`enemy_attack_registry`, default 1; beacon part `kPartAttackWide` 64, advertised by this build whatever
  its ownership): shots with attack ids above 0x18C up to 0x194 travel when the game's registry lists them and the partner's
  beacon carries 64; for an older partner only that shot is dropped, never the frame. Ids up to 0x18C never need the registry. The MULE fixed gun's 0x191 was replayed
  in the gate (`enemy replay #4: shooter 0202F, weapon 92 mag 144 attack 0x191`).

### 13.5 Debug actions and logs

`enemy_camp 0` the camp table (`[enemy] camp row cp|loose XXXXX: owner .., n=.. hers .., guest .. m, host .. m, r .. m, engage
.. m, margin .. m, loaded .., phase .., camp ..`, then `camp rows n=.. (of .. known; owned here n=..; carried .., carry failed
.., down already .., followers hidden .. now .., stragglers .., no-take ..; ...; own changes .., most in a minute ..)`; round 49:
the camp rules' own changes, erules::CampChangeWindow, each take / back line ending `; change #n, k in the last minute`, ` (FLIP-FLOP)`
above 2: the M2 G08 gate of the -net runs); `enemy_camp 3 <id | 0> <k>` the outcome setter
on our copy (hidden runs; `down here already` when it is down); `enemy_camp 4 <id | 0> <1 hide | 0 show>` (the guest: her
owned copy hidden or shown in her game, the nearest or by id; a show with 0 shows the one hidden last: `[enemy] camp test: her
owned copy XXXXX hidden | shown here`, for the follower guard's gate step); `enemy_own` hands
over a whole camp; `enemy_look -9` the newest outcome set or carried here; `enemy_hit_send` on the host while it relays
(docs/debug-actions.md). Logs: `[enemy] own installed (per camp, P1c): ...`, `[enemy] camp cp XXXXX -> guest (proximity |
not loaded on the host | forced: n=.. of .., guest .. m, host .. m, r .. m, engage .. m, margin .. m, loaded .., phase ..,
camp ..; ids ..)`, `[enemy] camp cp XXXXX -> host (far | host near | the host nearer | forced | range, forced | silence,
forced | ...: n=.., guest .. m, host .. m, r .. m, her phase .., a member down there .., silence .. s)`, `[enemy] camp ..
kept by the guest (...): the hold | alerted on her side | she is nearer | a member down on her side (no outcome carry)`,
`[enemy] hits relay (P1c): the host relays | in; relayed in n=.. applied .., not owned ..; carry ready | off`, `[enemy] camp
.. : straggler id=.. -> guest (...)`, `[enemy] OWN id=.. not in the host's view: -> host (...)`, `[enemy] OWN id=.. outcome
readback: k .. -> now ..`, `[enemy] OWN id=..: the host's follower hidden (her copy is not realized there | is held by a
sequence there | is hidden there | sent no frame for 3 s)` / `shown again (her frames say realized and free again)`.

### 13.6 Keys

`enemy_owner` (default: on when `enemy_hits` is on, `cfgval::kOwnerDefaultOn`; a given value wins; players cannot set it, the
launcher writes no key), `enemy_owner_outcomes`, `enemy_owner_hits`, `enemy_follow_guard`, `enemy_attack_registry` (each
default 1). `[config] enemy_owner=1 (default: on with enemy_hits) outcomes=1 hits=1 follow_guard=1 attack_registry=1`.

### 13.7 The gate `two-games-enemy-camp` and the runs

The MULE Camp Southwest of Lake Knot City is cp 04004: 10 MULEs (02029..02032), one of them (0202A) about 200 m out, so r 120
m, E 150 m, H 40 m. Steps (docs/hidden-testing.md): A the proximity take, B the calm back, C an outcome carried, D a fight
(her burst, her MULEs alerted, kept with the host near, the host's relayed HIT, rounds replayed, a forced back by range), E the
counters, U the unloaded take.

| run | result | why |
|---|---|---|
| `20261125-081930` | FAIL A | the geometry: with r 120 the margin is 40 m and the host at the camp spot was only ~34 m farther than her (fixed: the guest 15 m from her nearest mirror; B from 1350 1050) |
| `20261125-082221` | FAIL A | the take worked (n=10 of 10); the regex `camp \S+` cannot match `cp 04004` |
| `20261125-082412` | FAIL C | her `taken here` came before the `waitnew` window (now `waitlog` with the epoch) |
| `20261125-082644` | FAIL D | the phase rise came before the `waitnew` (now `waitlog`) |
| `20261125-082959` | FAIL U | `a member's phase`: the unloaded camp's stale caution (the rule fixed, 13.2, unit-tested) |
| **`20261125-083424`** | **PASS** | 204 steps, 0 failed, 173 s |

The passing run: A `camp cp 04004 -> guest (proximity: n=10 of 10, guest 15.3 m, host 64.8 m, r 120 m, engage 150 m, margin
40 m, loaded 1, phase 0, camp 2)`; B `-> host (the host nearer: n=10, guest 125.3 m, host 56.6 m ...)`, back errors <= 0.17 m;
C a forced take of 10, `camp test: outcome k 0 on 0202A here: set`, the forced back with `a member down there 1`, and on the
host `outcome carried: her faint -> faint here (k 0)`; D 9 taken (the fainted one stays out), her owned MULEs phase 0 -> 5
(27 phase lines), `kept by the guest (n=9 of 10, guest 2.7 m, host 5.8 m, ... her phase 5 (alert)): alerted on her side`,
`relayed HIT #1 id=02029 attack 0x47 from the host: applied to hers`, `enemy sent n=48` / `enemy replayed n=48 (muzzle 48`,
`owned rounds' hits: our Sam 8`, then `-> host (range, forced: n=9, guest 431.6 m ... her phase 3`; E `no-owner>1s 0`,
`two-thinking 0`, `camp rows .. carried 1, carry failed 0, followers hidden 0`; U the host at Mama's Lab (2 km), the guest at
the camp: `OWN id=.. -> guest (not loaded on the host: guest 40.5 m, host 2065.2 m; ...)` and `taken here (epoch 7; ...; no
mirror here: it ran here already)`. `enemy-compare.py`: tag 1 (calm, owned) p95 0.28 m: pass; tag 3 (mid-chase) p95 1.34 m,
max 1.87 m (0202F): recorded, not a check (the tool's overall line says FAIL because of tag 3).

Stills (looked at): 01 the host in the grass with the hangars behind and her body far right; on hers a calm yellow MULE at the
camp's edge. 02 (the back) the host facing the camp, a small calm MULE by a hangar; her Sam on rocks to the west. 03 on hers red
MULE tracers streaking at her Sam from the left as she aims; on the host's (03-h) a MULE by a pylon and a replayed tracer
toward her body. 04 both screens show the same fainted yellow MULE lying in the grass (Ceramics (80) marker) beside the other
player's body. 05 (U) her Sam aiming with red tracers from the left and "Cargo stolen: Ceramics (80)": her game runs the camp
with the host 2 km away.

Regressions on the final code (each pins `ini enemy_owner=0` where the guest stands near a camp, so it keeps testing the
host-owned mirrors it was written for): `two-games-enemy-hit` `20261125-084302` PASS (`enemy-hits.py`: 13 HITs once each,
the fainted 02029 her target); `two-games-enemy-statues` `20261125-084534` PASS; `two-games-enemy-hits-off`
`20261125-084753` PASS with the defaults (the host `enemy_owner=0 (default: on with enemy_hits)` because its hits are off, the
guest 1: ownership off, the parts say why).

After the review (13.9) the gate changed (it passed end to end in run `20261125-101853`, 219 steps; `enemy-compare.py` tag 1
p95 0.35 m): no `ini enemy_owner=1` (the launcher's Local test files alone, so
the default-on path is the one proven, review R7; the `[config]` lines must show `(default: on with enemy_hits)`), C reads
the carried faint back, D's alert is unforced (she walks to 8 m of her owned MULEs with the rifle drawn and fires nothing,
review G8), D adds the host's real rifle at his follower (`HIT sent .. kind bullet`, her `relayed HIT .. (kind bullet):
applied to hers`, review G6), an optional check of her owned MULEs' hits on her Sam, and the follower guard (`enemy_camp 4`:
hidden there, his follower hidden, shown again, review G4). `nolog outcome readback.*NOT TAKEN`. The hit, mirror and statues
regressions keep `ini enemy_owner=0`: they test the host-owned mirrors (P1a, M0, P2) where the guest stands near a camp, which
ownership would otherwise take; the default-on path is the gate's and `two-games-launcher-local-test`'s.

### 13.8 Gaps and declines

- No CAMP / CSTAT wire and no union of both sides' lists (13.1): membership is the host's. A MULE that registers late joins at
  the next walk.
- The save: the host still resets ownership before a save (10.0; `own reset (the host's game saves)`), but since the review only
  when a copy of hers is really frozen on the host (a pending return or a realized frozen follower; a far, unloaded follower no
  longer counts: review G2), and the carry waits for the save to end (R4). The player sees it: her fight there freezes into
  the host's copies, which go back to their posts on alert, and her game takes the camp again after the 15 s hold if she is
  still nearer (the README says so, spec 7.3). The spec's "kept across a save" mode was not built. No gate step saves: the game
  refuses the forced auto save near a MULE camp (run `20261124-151458`: `Save guard: forced auto save: refused` on every try),
  so the save path with ownership has not run in a game.
- The old-build compat step (spec 14.3) was not run: an old-build partner cannot be simulated in the hidden runs. A partner
  without part 32 from the start simply never turns ownership on (no line says why beyond the link's parts line). `two-games-enemy-hits-off` ran the default-follow path instead.
- The 3 s silence is unit-tested only. Her pause or map menu for more than 3 s would hand a fight back (critique R7, not
  built). The follower guard has a gate step (13.7), passed in run `20261125-101853`.
- The relayed hit's credit is owner 0 (his kill on her MULE is not credited to his Sam). Melee goes through the same capture
  but no run has hit with it; his real rifle's hits (kind bullet) were relayed in run `20261125-101853`. The gate draws his rifle
  after the look's teleport and waits for `our gear .. on joint 26`: run `20261125-095552` switched to it 0.1 s before the
  teleport and he never drew it (RT fired nothing).
- A host hit on a member whose return is in flight (one OWN / OWNACK round trip, well under a second) is lost: dropped on his
  frozen copy, refused on her side (`not owned here (now)`). Not fixed (review G7 / N7): it needs a host apply path queued
  across the return that no run could prove; the window is one round trip.
- Kills: her kills carry as faint (a lasting difference: a corpse in her world, a fainted MULE on the host). Cargo her MULEs
  steal is her world's only.
- One camp, one run: two camps at once, a link loss mid-fight, the private room and vehicles were not run (critique R18).
- A widely spread camp (r 120) needs her within E of a member and the host 40 m farther: at cp 04004 the take needs her close.
- Tag 3 (mid-chase) follower error p95 1.34 m.
- The "two-thinking 0" counter counts fault refusals only (review N10, kept): the "never two thinking copies" invariant holds
  by the message order (she thinks only after her OWNACK, the host only after hers to his OWNRESET or the back) and is checked
  on the model by `TestCampOwnProperty`; a cross-log count of overlapping unfrozen copies was not built.

### 13.9 Review fixes (round 21 reviews rv-correctness and rv-gameplay; built and unit-tested, no game run yet)

| finding | fix |
|---|---|
| B1 the unloaded take moved her live MULEs and set a stale phase | no place and an unknown phase in an unloaded take's OWN; her side never moves or re-phases a copy it was not frozen as |
| B2 / G1 a member she killed or hid made the camp flap | dead, held and hidden refusals split; the member is kept out of takes 15 s, a dead one for the world |
| B3 split refusals filled the refusal window | only hard refusals count, once per camp |
| R1 the build sent `kPartOwn` | it sends and needs `kPartCamp` alone |
| R2 / G12 a failed walk made every member loose | a failed walk keeps the keys; a missed member keeps its key 5 s |
| R3 / G3 one member's sequence sent the camp back | every settled member bad for 2 s; one member is the follower guard's |
| R4 / G2 the save reset and the carry under a save | the reset only with a really frozen copy; the carry waits for the save; README text |
| R5 the carry on a copy a cutscene still held | it waits for the return (15 s at most) |
| R6 far followers frozen at 2 Hz | every tick |
| R7 the default not proven | the gate runs the launcher files alone and checks `(default: on with enemy_hits)` |
| R8 the registry read once and filtering old ids | re-read after each load; ids up to 0x18C never filtered |
| R9 proximity backs on an unloaded camp | the host's distances count only loaded; the hysteresis sweep covers both |
| R10 / G9 the setter's checks and no readback | same-MULE and outcome-none checks, the two byte sites, the readback line (a gate step) |
| R11 / G15 no camp property test | `CampAggregate` (the member-to-camp glue, pure) and `TestCampAggregate`, `TestCampOwnProperty` (3000 random walks: never two thinking, no lasting none, no back sooner than the hold, no split back, no offer of a dead member) |
| G4 the follower guard never ran | `enemy_camp 4` and a gate step |
| G5 a split camp stayed split | stragglers taken one a tick |
| G6 his real hits unproven | a gate step with his rifle; README softened |
| G8 the alert was forced | the gate's D: an unforced alert by her approach |
| G10 a kill becomes a faint | README; the dead member is kept out of takes |
| G11 orphans never decided | decided as loose camps from her frames |
| G13 / N2 the rate limit and `force_back` | the dead `force_back` removed; the 1 s gap is the spec's rate limit |
| G14 losing her body forced a range back | her place held 3 s |
| N1 the world reset left the carry lists | cleared at a world change |
| N3 relayed hits in her P2 counters | own counters |
| N4 P1b's `HostDecide` dead in production | marked test-only (it still proves the protocol) |
| N5 0x18D passed `AttackOk` | `kAttackMax` 0x18C |
| N6 the guard never read `kHidden` | it does, unless down there |
| N8 the README claimed more than proven | reworded |
| N9 no tests for the four keys | `cfgval::OwnerKeys` / `SetOwnerKey`, unit-tested |

Declined, with the reason: the gate save step (the game refuses the forced save there, 13.8); a per-world cache of the member
lists (R2: the lists change legitimately, a CP adds a MULE; the 5 s key keep covers a partial walk); the back-window host hit
(G7 / N7, 13.8); the cross-log two-thinking count (N10, above); the spec's keep-across-a-save mode (not built: the reset now
fires only with a really frozen copy).

## 14. Round 23: M1 "steady ground" and the M2 probes

### 14.0 In short

Round 23 built milestone M1 of the round-22 design: fixes for what the user saw in the round-22 session. It also ran the M2
probes, which measure what the next milestone (one owner per enemy instead of per camp) needs. Nothing in this round changes
who owns an enemy: camp ownership (section 13) works as before.

**What M1 built.** Every part is on by default and sits behind its own session.ini key.

| What the user saw (round 22) | What changed | Keys | Section | Tested in a game |
|---|---|---|---|---|
| Her strand on a host MULE made it faint, not tied up | A tie-up is sent as a tie-up (HIT kind 5); the owner's game ties its own MULE up. Both directions | `enemy_restrain_relay` | 14.1-14.4 | Yes, both directions, with the test action `enemy_restrain .. 1`; a real strand not yet |
| A MULE kept shooting on the other screen after it went down | Its queued shot replays are dropped when it goes down | `enemy_replay_flush` | 14.5 | Yes: no replay later than 0.5 s after the down (`enemy-tie.py`) |
| Mirrors jumping around (p95 error up to 218 m) | Lines that name the worst copy; a copy that cannot hold its place is hidden for 5 s and tried again; a copy in a vehicle is given back to its own game | `enemy_mirror_hold_check`, `enemy_mirror_vehicle` | 14.8 | The lines and the vehicle give-back: yes. The 5 s hide never fired (p95 0.09-0.12 m in every gate) |
| Every MULE stood up and walked off when the host's Sam died | Copies near the other player are held frozen (or hidden) until the player is back; ownership does not change meanwhile | `enemy_down_hold`, `enemy_down_hold_radius` | 14.9, 14.13 | Yes, both directions, with the test trigger `enemy_sync 9`; a real death of each (dev_kill) since round 38: run `20261204-035230` (his death: her hold of 6 mirrors; hers: his hold of 6 followers; her camp ownership does not survive her reload) |
| An empty MULE truck was dragged across the other screen | MULE trucks are left to each game: no PARK frames, no re-placing, no mirroring | `vehicle_mule_log`, `vehicle_mule_hold` | 14.10 | Yes: MULEs drove a truck off in both games, 0 teleports |
| The install line's "15..40 m farther" | Prints each camp's margin | none | 14.8 (7.4) | Log text only |

Round 22's `dev_give` (give weapons and gear, Dev tools page) is part of M1 too; its gate passed again in the final batch.

**How it was tested.** 46 unit test programs pass. The final batch ran 7 hidden scenarios on the final code, and all 7 passed
(14.15): the three round 23 gates with their log checkers, and four older regressions. Every behaviour that only a real strand,
a real death or a real long play session can show is still open (14.16).

**What the M2 probes answered (14.14).** Seeing the other player has to be our own test (tier 2), built from the game's pieces:
we cannot read a MULE's own knowledge of the players, because the probes never found where it is kept. The game's raycast can be
called safely from the mod. No push lever was found: a copy handed to the guest faced her and never fired within 15 s, with
any lever. The notice-timing constants could not be fitted from these runs.

**The tie-up relay (14.1-14.7; `session.ini enemy_restrain_relay`, `enemy_replay_flush`, both on by default).** Run in both
directions by the gates with the test action (14.12, 14.15); a real strand has not run yet. The problem it answers ([O],
round 22 logs): her strand on a mirror reached the host as a plain HIT (attack 0x15C, the stun, kind sphere/job, part none,
amount 0, her distance 0.0 m), and the host applied it as damage: the MULE fainted instead of being tied up. A bola (0x102)
did nothing through the damage path. And shots a MULE fired just before it went down were still replayed afterwards.

### 14.1 The wire: HIT kind 5 (not the pad byte)

"Restrained by me" is a new HIT kind, `ewire::kKindRestrain = 5`; the 80-byte entry is unchanged and byte 19 stays the zero
pad. For kind 5: b180 = the outcome setter's k (0 faint, 2 restrained; anything else refused), depth = the signal (1 native:
the acting game's copy showed it, 2 fallback: weapon 41 + attack 0x15C at contact, 3 a hidden-run test; anything else
refused), amount 0 (a restrain carries no damage), attack the contact's (0x15C strand, 0x102 bola; the usual attack rules),
b12E the weapon id. Why the kind and not the pad: the kind is what every reader already switches on (the owner must not run the
damage path for it at all), the validator can check its own fields in one place (`HitOk`), and byte 19 stays reserved and
zero-checked. An older decoder refuses kind 5 and the pad alike (the whole message), so either way the sender must know the
partner can take it: the beacon's last free part bit, `shotw::kPartRestrain` (128), set only with the hits part and only when
this game's outcome setter passed its byte checks. Kind 5 goes only to a partner whose beacon carries it, and the owner's gate
refuses kind 5 from a partner without it (`attack`). The HITRES gains result 13 `down` ("down already"); it is only ever an
answer to kind 5, so only a partner with the part ever sees it.

### 14.2 The acting side (whoever strands the copy)

Both directions run the same code (`enemy_combat.cpp`): the guest on her mirror of a host enemy (P1a), the host on its
follower of one she owns (P1c, while it relays its hits: `enemy_owner_hits`).

* A captured HIT of ours on a copy with attack 0x15C or weapon 41 (strand) or attack 0x102 (bola) is held back, not sent
  (`erules::RestrainTrigger`), and a watch opens on the copy (`[enemy] restrain watch id=XXXXX opened: strand HIT #n (attack
  0x15C weapon .., our Sam .. m) held up to 1.5 s; the copy's +0xEA4 read each tick (now none)`). The copy's pose is held from
  that moment (14.3).
* Each tick the watch reads our copy (`erules::OutcomeOf` of +0xEA0 / +0xEA4, the reads the outcome table already makes;
  no new address) and decides (`erules::RestrainWatch`): restrained (bit 21) newly set: send kind 5 k 2 (native); faint (bit
  19) newly set: kind 5 k 0 (a knockout); after 1.5 s with nothing: the fallback when the held HIT was the strand's attack
  0x15C AND weapon 41 with our Sam within 2.5 m (kind 5 k 2, depth 2, logged as the fallback), else the held HIT goes out as
  before (`no tie-up: the held HIT sent`). The watch closes without sending when the copy is no longer frozen here, or the
  owner has it down already (the guest: its OUTCOME table; the host: her SEN1 defeat bits).
* The scan (10 Hz): any frozen copy within 30 m of our Sam that goes from none to restrained or faint here with no HIT of ours
  seen opens a watch too (a tie-up or knockout by a path that never reaches OnHit) and is sent the same way.
* Sent: `[enemy] restrain HIT sent #n id=XXXXX k 2 (strand; native: the copy's +0xEA4): to the host; the held stun HIT not sent`
  (fallback: `(strand (fallback); fallback: weapon 41 + attack 0x15C at contact)`). The old stun HIT of that contact is never
  sent; further strand / bola HITs on it while a restrain waits are swallowed (`not sent: a restrain of ours on it waits for
  the owner`).
* The owner's answer: `[enemy] restrain HIT #n id=.. applied by the host (its outcome now restrained): the copy held until the
  owner's outcome`, or `refused by the host: <reason>: the copy re-posed with the owner's frames` (the hold ends at once).

### 14.3 The pose hold

While a watch or a sent restrain is open the copy shows its own animation: `esync::HoldCopy` pauses its transform writes
(DriveMirror) and its SEP1 pose apply (GivePose) in both loops (the guest's mirrors, the host's followers), and its pose slot
switches from apply to capture so the copy's own pose is recorded (`[enemy] restrain hold id=XXXXX: the copy's own animation
kept (...; up to 3.0 s)`). It ends on the owner's down OUTCOME (the guest), her SEN1 down bits (the host), a refusal, or after
3 s (`[enemy] restrain hold id=.. ended: timeout (3.0 s, no owner outcome): the copy re-posed with the owner's frames`); then the
owner's frames are blended back in from the last captured own pose over 250 ms (`released: the host's OUTCOME (held .. s): the
owner's frames blended back in over 250 ms`). A slot freed or given to another mirror meanwhile is never touched.

### 14.4 The owner side

`OwnerRestrain` (the host for her kind 5; the guest for the host's, in the relay branch): `erules::RestrainGate` (the relay on
here and the outcome setter ready, the sender's part, k 0 / 2, the world fingerprint, this game owns it, the same in-use MULE
realized, not dead, not hidden or asleep, outcome none) and then the outcome setter (0x142AA8000, byte-checked since round 21;
`ecombat::SetOutcome`, SEH-guarded) with k 2 (or k 0) instead of the stun: `[enemy] restrain HIT #n id=XXXXX from the guest
(strand; native: the copy's +0xEA4): outcome setter k 2 called (same MULE, outcome none before)`. A deferred call (a hit of
this frame still queued) is tried again for up to 1 s. One second after the setter the copy is read back: `[enemy] OUTCOME
id=XXXXX none -> restrained (cause guest HIT #n, strand): read back 1 s after the setter k 2` (or `restrain readback id=..: k 2
-> now .. (not restrained)`). On the host the outcome table logs it too, its cause naming the restrain (`cause guest HIT #n,
strand`) and the OUTCOME goes to her as before. Every kind 5 is answered with a HITRES (the guest's answers to the host are
new: the host takes a HITRES only for its own open restrains). k 2 through the setter had never run in a game before this
round ([U]).

### 14.5 The replay flush

When a down outcome (faint, sleep, restrained, dead, other) for an enemy reaches a game, that shooter's queued enemy shot
replays are dropped at once (`shots::FlushEnemyReplays`): on the guest by the host's OUTCOME (`[shots] flushed n replays of
id=XXXXX (down: the host's OUTCOME; .. in all)`, logged also when n is 0), on either game by the partner's SEN1 defeat bits
(logged only when something was dropped), and on the host after its own restrain by her SEN1 (logged always). Only the edge
into a down outcome flushes (`erules::FlushOnDefeat`).

### 14.6 Keys, logs, tests

* `enemy_restrain_relay=1` (default; 0: kind 5 is neither sent nor taken, the beacon has no restrain part, strand contacts go as
  the old stun HIT) and `enemy_replay_flush=1` (default). `[config] enemy_restrain_relay=1 enemy_replay_flush=1`. Both are
  scenario keys (testenv).
* `[enemy] restrain relay on: ...` / `off (<why>)`; the status (`enemy_sync 0`) adds `[enemy] restrain relay (round 23): ...`
  with the counts.
* `enemy_restrain <id | 0> <0 native | 1 fallback | 2 knockout>` (hidden runs; [debug-actions.md](debug-actions.md)): the same
  send path as a real tie-up, from our copy.
* Unit tests: `TestRestrain` (enemy_rules_tests: the trigger, the fallback's evidence, when to send, the owner's gate and its
  refusals, the setter's answer, the hold, the flush edge, the keys) and `TestScbRestrain` (enemy_wire_tests: kind 5's round
  trip beside a bullet HIT, its field rules on both sides, the pad, HITRES 13, the part bit).

### 14.7 Open ([U] until a run)

* Whether a frozen copy is ever natively restrained at all: her strand's damage message on a mirror is dropped at OnHit (the
  host decides), so if the tie-up runs through that message the copy never shows bit 21 and only the fallback fires. The
  fallback needs the HIT's b12E to be 41 for the strand ([U]: the round-22 logs show the attack, not the weapon byte).
* Whether a held (Occupied) copy plays a native restrained animation while its slot captures, and whether the outcome setter
  takes on the owner's copy mid-fight (k 2 never ran in a game).
* A refusal leaves the copy re-posed but sends no stun in its place (the owner said no: down already, dead, not that MULE).
* Since the gates (14.12, 14.15): the setter's k 2 does take on the owner's MULE ([O], both directions, read back restrained
  1 s later), and the hold ends on the owner's outcome 1.6 s after the watch opened. The first two points above are still
  open, because the gates use the test action (mode 1), not a real strand.

### 14.8 Round 23 B: the mirrors (diagnostics, not holding, in a vehicle; `enemy_mirror_hold_check`, `enemy_mirror_vehicle`)

Design 7.2 and 7.4. The round-22 logs showed the mirror error p95 climbing to 218 m with about 50 teleports per 5 s: some
copies never hold the owner's place, and the only line was the 5 s `[enemy] mirrors: n=..` count. This stage adds the lines
that name the copy that fails, gives up on a copy that does not hold, and gives back a copy that sits in a vehicle.

**Diagnostics (log only, both sides; the owner label is "guest" on the host's followers):**

* Every 5 s, while the window's error p95 is above 5 m: `[enemy] mirror worst id=.. err .. m (teleports .. in 5 s, held .. s):
  host state 0x.. (realized hidden dead defeat), phase .. (..), bits 0x.., host in vehicle .., host seq .. (frame age .. ms);
  here realized .., held .., in vehicle .. (<test>), parent .., anim ..; ea4 .. a88 ..` for the frozen copy with the largest
  error in those 5 s.
* Once per id, the first time its error is above 20 m: the same full line as `[enemy] mirror first over 20 m id=..`.
* Every 30 s: `[enemy] mirror error p50 .. p95 .. max .. m (n .. samples in 30 s, .. mirrors now; worst lines .., first over
  20 m ..; not holding: .. hidden now, .. in all, .. retries; vehicle releases ..)`.

**Not holding (`enemy_mirror_hold_check=1`, default).** The driver keeps each mirror's 3 newest teleports
(`erules::TeleportRing`). A mirror whose error, measured before the drive writes, is still above 10 m after 3 teleports within
2 s does not hold its owner's place (`erules::NotHolding`). It logs `[enemy] mirror not holding id=..` (the full line), is
released (`ReleaseMirror(.., "not holding (the host's place, after 3 teleports in 2 s)")`), and, when that release really
posted, is hidden and put to sleep with M0's hide (only the bits we set are restored; never a statue):
`[enemy] mirror id=.. not holding (#n): hidden and asleep here for 5 s, then tried again (..); its shots are still replayed
from the owner's place` (the first 3 per id, then every 10th). After 5 s (`erules::NotHoldRetry`) it is shown and woken
(`shown and woken again (not holding: the 5 s retry ..)`), and the entry may mirror it again. Off, a reset or the key off
shows every hidden copy at once. While it is hidden, the entry loop skips it, and its enemy shots are still taken and replayed
from the owner's place: `esync::NotHoldingShooter` gives the SEN1 track's place at the render time in place of the mirror's
transform (the 30 m origin check runs against it). The `[shots] enemy replayed` line counts them as `from a not-holding copy's
owner place ..`. The host's own followers (P1b, guest-owned) get the diagnostic line once and keep being driven: the guest's
game owns them.

**In a vehicle (`enemy_mirror_vehicle=1`, default).** Every 1 s, on both sides and for every lease (not only at the entry), the
copy is tested: first the entity's parent chain (`+0x70`, the old `InVehicle`), then, when the byte checks passed, the MULE
actor's ride fields:

* `+0xE20`: the vehicle's actor id (low 21 bits; `0x1FFFFF` none). The ride action FUN_142B51E70 writes it at `0x142B52075`.
* `+0x3C0`: the seat (0..15; -1 none). The same ride action sets it at `0x142B51F69`, behind `cmp [rax+0xEA0],1`. The actor's
  constructor (`0x142A9824C`) sets both to none (`[0x144AF1150]` is `0x1FFFFF`). [O static]
* `[enemy] vehicle test byte checks: n/4 ok`. With fewer than 4 the ride fields are off for the run. A read fault turns them off
  too (logged). [U] whether getting out clears them (probe P6): a copy that stays "in a vehicle" after getting out would be
  given back for good. The `[enemy] vehicle id=..: <side> copy is in a vehicle (test: <which>; +0xE20 0x.. seat ..)` /
  `.. out of its vehicle` lines (24 at most) show it.

What happens on each side:

* SEN1 carries the owner's answer as the entry flag `kInVehicle` (8; the entry and frame sizes are unchanged). The decoders now
  refuse bits 4-7 (no sender ever set them).
* On the guest, a copy seated here or on the host is not taken (`Refusal::host_in_vehicle`, "in a vehicle on the host ..").
  A lease is given back alive to her own game (M0 release, not hidden; `LeaseVerdict::release_vehicle`): `[enemy] mirror
  id=.. in a vehicle (<side>; our test: .., +0xE20 0x.. seat ..): released to its own game until vehicles are synced`.
* On the host, a guest-owned follower seated on either side is given back to the host's game (a forced back) and its camp
  takes nothing for 15 s: `[enemy] follower id=.. in a vehicle (..): given back to the host's game until vehicles are synced
  (out of its camp's takes 15 s)`. A host enemy in a vehicle is not takeable.

**7.4 (the install text).** The own-installed line now prints the camp's margin as `H = clamp(0.3 r + 10, 15, 40)`, per camp,
instead of "the host 15..40 m farther". When a camp's take is refused for the margin, the `camp: no take` line adds `(the
host .. m farther than her; this camp's margin H = clamp(0.3 x r + 10, 15, 40) = .. m)`.

**Keys, logs, tests.**

* `enemy_mirror_hold_check=1` and `enemy_mirror_vehicle=1` (defaults). The config line is `[config] enemy_mirror_hold_check=1
  enemy_mirror_vehicle=1`. Both are scenario keys (testenv).
* At install: `[enemy] mirror checks (round 23 B): hold check .. (..), vehicle test .. (every 1 s: ..); diagnostics: ..`.
* `TestMirrorsB` (enemy_rules_tests) covers the gates, the teleport ring and its 2 s window, the not-holding boundaries
  (10 m, 3 teleports, off), the 5 s retry, the ride fields (none, 0, seat -1/16, the parent first), the lease's vehicle
  release (both sides, the check off keeps, silence and off first), the entry refusal, and the keys. enemy_wire_tests covers
  kInVehicle's round trip and the refusal of bits 4-7 both ways.

Open ([U] until a run):

* P6, whether getting out clears `+0xE20` / `+0x3C0`. Partly answered (14.14, P6): the fields read none again within about
  1 s of boarding, while the parent chain then says "in a vehicle"; no MULE got out in any run.
* Whether a MULE driving a truck has a parent chain at all. The ride fields are the fallback.
* Whether 10 m after 3 teleports flags copies that only lag on a steep slope or a ladder. Every hide is logged with its line,
  and the retry is 5 s.

### 14.9 Round 23 C: no mass release when a player is down (`enemy_down_hold`, `enemy_down_hold_radius`)

Before this change, when the host's Sam died or went to KnotSpace, his game hid or unloaded his MULEs. The guest then saw "host
hidden" for every mirror, and M0 gave them all back to her game, alive. An enemy that had just fainted or been tied up near her
stood up and walked off. The hand-over was also thrown away by the reload that follows a death.

**What "down" means.** Death (the game state's GameOver bit) or KnotSpace (its KnotSpace bit: death, repatriation or limbo),
and since round 38 (M4 G37) PlayerDied (bit 42, sent as the KnotSpace code): a real death sets it 4 s before KnotSpace, and
the host's game hides his MULEs on the KnotSpace tick (run `20261204-025829`: the hold came too late and held 0). A faint or a stagger is never down. Each game reads its own player's state every tick. Down counts at once. Back counts only
after 1 s of not down, because the flags can flicker during the game's own cutscene and load steps.

**How the partner learns it.** Through the SEH1 beacon, byte 22 (until now a 0 pad byte; the 24-byte size is unchanged). It
holds 0 (up), 1 (death), 2 (KnotSpace), 3 or 4 (the test fake below), or, round 38 (roadmap G35), 5 (fainted: gs bit 14,
knocked out). Code 5 is never a hold (`erules::DownHolds`): the partner logs it (`[enemy] host Sam fainted (its beacon, code
5): no hold ...` / `... faint over (its beacon)`) and its mirrors keep the usual rules; it is sent only to a partner whose
HELLO has `kCapFaint` (0x80; `erules::BeaconDown`; an older one gets 0, which it reads as up); a hold code (death, Knot Space)
wins over it. Byte 23 must still be 0. A change is sent at once and then
1 Hz for 5 s. The code is sent only to a partner that advertises the tie-up part (`kPartRestrain`), because an older build
refuses a beacon whose pad byte is not 0. If the partner's build is older, or the partner has `enemy_restrain_relay=0` or
`enemy_hits=0`, nothing is sent and the old rules apply. The log says so: `(not sent: the partner's build or settings cannot
take it)`.

**What happens while the host's Sam is down (on the guest).** Each mirror is decided on its own (`erules::DownHold`):

* Within `enemy_down_hold_radius` (120 m by default) of her Fragile, and it had the host's pose here before: **held**. It stays
  frozen in its last pose. Nothing is written to it: no place, no pose, no posts. A copy whose last outcome was faint, sleep or
  tied up therefore stays lying down.
* Within the radius but never posed: **hidden** here, still frozen. Hiding uses only the hidden bit, and only while it is the
  same in-use MULE.
* Within the radius and her own game already hides or sleeps it: held and never touched.
* Farther than the radius and down (faint, sleep, tied up, dead): **hidden**, never given back alive.
* Farther than the radius and standing: the usual rules, so M0 gives it back as before. Far from her, that does no harm.

The hold replaces the lease verdicts that the host's side or the distance cause: keep, silence, host unrealized, host hidden,
host far and out of range. It does not replace a game sequence taking our copy, our own copy unloading, a vehicle, our own
cutscene hold, the switch, the link or the world.

No new mirror is made while he is down (`Refusal::owner_down`). These refusals are counted in the status line, not logged per
enemy. There is no hand-over to her game for this case (critique R7c).

**When it ends.** When his Sam is back: every copy we hid is shown again, and the held ones are driven and posed again from the
next tick. It also ends on a world reload (that world's actors are forgotten, never touched), a link change (shown again), the
switch off, or a fault. A copy is always shown again before any release posts, because a copy given back while hidden here could
never fire again.

**The other way (on the host).** While the guest's Fragile is down, the host's followers (his frozen copies of the enemies she
owns) follow the same decision. Held ones skip the follower guard, the vehicle test, the drive and the pose. Hidden ones go
through the follower guard's own table, so every existing return shows them again. On the host, ownership freezes while
**either** player is down: no take, no back, no forced back, no straggler and no "loose" back. The host logs this every 10 s
while it holds a change back.

**Keys.**

* `enemy_down_hold=1` (default). 0 restores the old rules (the mass release).
* `enemy_down_hold_radius=120` (metres, 20..1000).
* Both are scenario keys and launcher overrides in testenv.
* Config line: `[config] enemy_down_hold=1 enemy_down_hold_radius=120`.

**Logs a scenario can wait for.**

* `[enemy] our Sam|Fragile down (<why>): told the partner in our beacon` and `[enemy] our Sam|Fragile back (...)`.
* `[enemy] host Sam down (<why>; its beacon|enemy_sync 9 fake): holding n mirrors, hiding m (k far and standing under the usual
  rules; radius 120 m; no new mirror, no ownership change until back)`. On the host the line reads `guest Fragile down (...):
  holding n followers, hiding m (...)`. With the key off, the line ends `enemy_down_hold=0, the old rules (...)`.
* `[enemy] host Sam back: resuming n (held x, shown again y; down z s; ...)`, or `guest Fragile back: ...`.
* `[enemy] host Sam still down, now <why>` when the reason changes.
* Per copy: `[enemy] down hold id=XXXXX: hidden here, kept frozen (...)` and `... shown again (...)`. On the host:
  `[enemy] down hold id=XXXXX: the host's follower hidden here, kept frozen (...)`.
* Ownership on the host: `[enemy] down hold: n ownership change(s) not made (her Fragile|our Sam|both players down: ...)`.
* `[enemy] down hold ended: the world changed|the link changed|no co-op role (...)`.
* `enemy_sync 0` adds `[enemy] down hold: on radius 120 m, ours up (game state), partner up (beacon), held n, hidden n,
  ownership free|frozen; downs n, resumed n, holds n, hides n, entries refused n, ownership changes not made n`.

**The test trigger (hidden runs only).** `enemy_sync 9 <1 host|2 guest> <0 clear|1 down|2 limbo>` fakes a player down. Faking
the partner's player feeds the same state the beacon would, on this game only. Faking our own player also sends the code in our
beacon, so the partner holds as it would for a real one. A link change clears the fakes. The log line is `[enemy] enemy_sync 9:
host Sam test: down (...)`.

**Tests.** `TestSamDown` (enemy_rules_tests) covers:

* the game-state bits (faint and Subspace are never down);
* the latch (flicker, a new reason at once, back after 1 s) and the receiver's changes;
* the ownership freeze (either player);
* every hold, hide and usual case, including the radius edge, an unknown distance and every defeat, both near and far;
* which lease verdicts the hold overrides and which it does not;
* the `owner_down` refusal and its order after the cutscene check;
* the keys.

shot_wire_tests' `TestBeacon` covers byte 22's round trip for each code, the refusal of codes above `kBeaconDownMax` (5 since
round 38; 4 before) both ways, and byte 23
still having to be 0.

Open ([U] until a run):

* Whether the host's KnotSpace drops his `coop::WorldReady`. If it does, his fingerprint resets and his beacon's print goes to
  0, and the guest's gate goes to "waiting" and turns sync off. Since the review fixes (14.13) the hold covers that path: her
  mirrors are kept frozen, not released. The first run with a real death will show it (`[enemy] down hold: sync off (...)`
  right after `host Sam down`).
* Whether the host's SEN1 "hidden" can reach the guest before his beacon's down code. Both travel on the same link, and the
  beacon goes out on the tick the latch sees KnotSpace. If the MULEs are hidden on that same frame, one lease pass could release
  first. **Answered in round 38 (M4 G37, run `20261204-025829`, a real host death by `dev_kill` at the MULE camp): yes.** His
  game set PlayerDied (gs bit 42) at once and Knot Space 4 s later; on that tick his MULEs were hidden / asleep, and her four
  mirrors went (`mirror refused id=..: hidden or asleep on the host`) 0.02 s before `[enemy] host Sam down (KnotSpace: ...;
  its beacon): holding 0 mirrors`. Fix: `DownOfState` counts bit 42 as down (sent as code 2, Knot Space, which old peers
  know), so the beacon says down at the death itself, 4 s before the hide. Not run since. His WorldReady question did not
  come up (no `down hold: sync off` line; he came back after 53.8 s at his last save's place 3 km away with no load,
  coop-session.md "The host's death and Retry").
* Whether a held copy's pose slot keeps showing the last frame with no new one pushed [I]. If it does not, a held copy falls back
  to its own idle pose, still frozen in place.
* Whether bit 42, seen with KnotSpace in the user's death log, or Subspace (bit 8) should also count as down.

### 14.10 Round 23 D: the MULE trucks (`vehicle_mule_log`, `vehicle_mule_hold`, both on by default)

Design section 8, V1 and V2 (V3, a MULE truck shared with its driver, is not built). Before this stage the shared vehicles
(vehicle_sync=5) treated a MULE's truck like any other truck: the guest removed its own copy and mirrored the host's, and
vehicle_drive sent PARK frames for it and teleported the parked copy to the host's spot. When a MULE got in and drove off in
one game, the other game's copy was dragged after it with nobody inside, or a MULE driving in the guest's game was pulled
back to the host's parked spot. Now a MULE truck is left to each game: each game's own MULEs drive their own copy.

**What a truck is (V1, `vehicle_mule_log=1`).** Each poll (about 4 times a second), every unit of the truck pool is put
into one class (`trucks::Classify`, `native/mod/vehicle_truck_rules.hpp`):

* the model, from the spawned entity's resource: key `truck_npc` is a MULE truck (celd), `truck` is the players' truck
  (ca02). A truck that is not spawned near either Sam has no entity, so its model is "unknown" [O];
* the driver: unit +0x158, the rider id the game writes in FUN_142f7f810 (0x1FFFFF = none) [O]; its type is
  `(id & 0x1FE000) >> 13`: 0 a player, 1 a MULE or another NPC [O]. The game also sets +0x19D bit0 (a player drove it) or
  bit1 (a non-player drove it); those bits stay after the driver gets out [O]. The entity's seat (SetDriver 0x142F7C4C0:
  +0x63C = 1 and +0x8B0 = the driver's id) is read too; when the rider is none, the seat's id stands in;
* the mod's own follower (vehicle_drive's NPC controller) seats with driver none, so a truck the partner drives is never
  taken for a MULE truck.

The classes: player vehicle, player vehicle NPC-driven, MULE truck empty, MULE truck MULE-driven, MULE truck player-driven,
truck model unknown. For a MULE driver the enemy sync adds its camp and seat (`esync::MuleRideInfo`). Every 10 s, and at
most once a second when something changes, each game sends the other its trucks' facts: message type 50 ("STK1", 12 bytes
per truck, keyed by the host's id; strict validation, duplicates refused). Facts older than 25 s are forgotten.

**Left to each game (V2, `vehicle_mule_hold=1`).** `trucks::Hold` decides per truck, in this order:

1. off, or the partner drives it through vehicle_drive: shared;
2. a player drives it in either game: shared (released at once);
3. a non-player drives it here, or in the other game: left to each game;
4. it is a MULE truck here, or in the other game, and no player drives it: left to each game.

A hold starts at once and ends 5 s after its last reason (`trucks::HoldLatch`), or at once when a player gets in. While a
truck is held:

* vehicle_share does not remove the guest's copy, does not re-place it onto the host's spot, does not mirror it, does not
  tell the host when the guest's copy goes, and the host ignores the guest's removal of it;
* vehicle_drive sends no PARK frames for it and does no parked correction, push claim, final placement or far placement;
* a MULE seated in a truck's driver seat counts as "in a vehicle" for the enemy mirrors (14.8: `VehicleTest` reason
  "a truck's driver seat (unit +0x158)"), so its mirror is given back and each game's MULE drives its own truck.

A player who gets into a MULE truck makes it shared again (the rules above), the same as any truck.

**Byte checks.** Three sites (optional group `kTrucks` in vehicle_share's `kSites`): FUN_142f7f810 (the +0x158 / +0x19D
writes), SetDriver at 0x142F7C537 (the seat writes) and 0x142F7C578 (its player-id branch). If one does not match, the truck
rules are off and trucks are shared as before (`[vshare] MULE trucks (round 23 D): ... OFF: a truck byte check failed`).
Every read sits behind an SEH guard; a fault turns the truck rules off for the run (`[vshare] FAULT in the MULE truck rules:
off for the run`).

**Logs.**

* `[config] vehicle_mule_log=1 vehicle_mule_hold=1`; `[vshare] MULE trucks (round 23 D): ...` at start.
* `[vshare] MULE truck 0x...... left to each game (<why>; <class>, driver 0x......, <the other game's facts>)`, and
  `... shared again (...)` (at most 24 lines per world).
* `[vshare] MULE truck 0x...... left to each game (<why>): guest: not mirrored` (or not removed, not re-placed, its going is
  not told, the guest's removal ignored): once per truck per 30 s.
* `[vdrive] MULE truck 0x...... left to each game (<why>): no PARK frames` (or no parked correction, ...): once per 30 s.
* `[vdrive] MULE truck 0x......: driver 0x...... owner host|guest (<kind>, seat .., camp ..; <why>)` when a non-player gets in,
  and `driver none owner .. (0x...... got out; ..)` when it gets out (at most 200 lines).
* `[vshare] the partner's game sends its truck facts: N trucks (.. MULE trucks, .. driven by a non-player)` once.
* After each snapshot: `[vshare] host: snapshot: truck ...` / `guest: the host's snapshot: truck ...` and a `trucks:` summary.
* `action vehicle_share 9 [tag] [m]`: the truck census (docs/debug-actions.md); it also runs at the end of every
  `enemy_census` while `vehicle_mule_log=1`. `action vehicle_drive 0` adds
  `[vdrive] MULE trucks left to each game (round 23 D): PARK frames skipped .., parked corrections .., ...`.

**Where to find one.** The MULE Camp Southwest of Lake Knot City (`goto mule-camp-sw-lkc`, area 200, 1517.9 992.0 172.1)
has two MULE trucks: 0x020010 at (1584.7, 1059.0, 175.2), about 95 m north-east of the goto spot, and 0x02000F at
(1666.8, 990.4, 174.9), about 150 m east (its +0x19D bit1 is set: a MULE drove it before) [O, complete-100 save]. Trucks
0x020012 and 0x020013 near the MULE Camp Southwest of Central Knot City (around 29 -1275 and 97 -1250) and 0x020014 (1218
-27) also carry bit1 only, so they are likely MULE trucks too [I]; their model shows only when Sam is near.

**Runs.** `trucks-census-solo` (solo: the census before and at the camp) and `two-games-mule-trucks` (two games at the
camp: both load the rules, both send their facts, both hold 0x020010 and 0x02000F, the host skipped about 2000 PARK frames
for them in 17 s, no FAULT) both passed. **Tests:** `tests/vehicle_truck_rules_tests.cpp` (actor types, the classifier, the
hold order, the latch, the STK1 codec round trip and its refusals, the ini keys) and `VehicleTest`'s truck-driver reason in
`tests/enemy_rules_tests.cpp`.

Open ([U] until a run):

* No MULE was seen driving a truck in these runs (the camp stayed calm). Since then, in the gate `two-games-truck-hold`
  (`20261125-171219`), five of the host's MULEs boarded truck 0x02000F, the guest gave her five mirrors of them back to her
  game, and her own MULEs drove her copy. The `[vdrive] MULE truck 0x02000F: driver 0x00202E owner host` lines (both games), the
  "MULE-driven" class and the in-vehicle releases all showed [O] (14.15).
* An unspawned truck's model is unknown. Spawned MULE trucks showed unit +0x198 = 00011907 and rec2 = 0003, the one
  unspawned truck listed A0800900 / 005E; whether these tell a MULE truck before it spawns is [U].
* A MULE truck spawned new in the host's world (an ADD) can reach the guest before the host's facts for it; until they
  come the guest uses its own facts only.

### 14.11 Round 23 E: the M2 probes (`enemy_m2_probes`, off by default; hidden runs only)

Design section 10 ("M2 Probes", critique R2 / R3). The next step for the fights near Fragile (ownership per enemy instead of
per camp) depends on what the game's own AI does with a copy we hand over: does a frozen copy still keep its knowledge of our
Sam up to date (R2), and how fast does a copy handed to the guest turn to her Sam and fire (R3). These probes measure that.
They are debug actions only (`enemy_m2 <probe> [id] [arg]`, docs/debug-actions.md), in hidden runs with
`session.ini enemy_m2_probes=1` (default 0; `[config] enemy_m2_probes=0|1` at start). They only read the game, except P2's
forced hand-over and its levers. Every read is fault-free (ReadProcessMemory) or behind an SEH guard; a fault logs
`[probe] FAULT in <where>: probes off for the run`. Each probe logs `[probe] P<n> ...` lines and exactly one
`[probe] P<n> result ...` line, also when it is skipped.

**Byte checks (P0).** 27 sites and data checks in four groups: knowledge (the DSAINoticeAndKnowledge vtable 0x143E13028, its
ctor 0x142E936F0 and RTTI factory), raycast (the visual sense's call 0x141C20CE0, its world 0x14578C140, the filter vtable
0x143BA8938, the array free 0x1419D5870, the result init 0x14240B7E0), perception (the visual sense's read of entity +0x314
at 0x142E4F314) and the stimulus multiplier (+0xA4) [O]. A mismatch logs `[probe] byte check FAILED: <site>` and turns that
probe off. Both games: `[probe] P0 result: knowledge ok, raycast ok, perception ok, stimulus +0xA4 ok; ... role n` [O].

**The probes.**

* **P1** (a frozen copy, every 0.5 s): find the copy's DSAINoticeAndKnowledge (a search from the entity, its AI agent +0x170,
  its AIIndividualComponent and that component's +0x50, depth 2, pointers to it or held inside a block, at most 60000 reads),
  list its entries (type, actor, place) and say whether a PlayerVisual (type 1) entry for our Sam is being written (fresh: its
  bytes changed within 1.5 s), was written once and left (stale) or is missing (none). Pure part: `eprobe::FreshTrack`.
* **P2** (the guest): armed before a forced hand-over (`enemy_own <id> 2` on the host); from the moment the copy is hers, one
  lever is applied (a nothing, b a test hit owned by her Sam, c AlertForEntityWithPerfectThreatInfo -> her Sam, d' her Sam's
  own visual stimulus +0xA4 three times for 1 s, restored after) and the copy sampled every 0.1 s for 15 s: the time to
  within 30 deg of her Sam and to its first shot (`eprobe::Push`).
* **P3**: entity +0x314 of our Sam and the partner body, and +0x88 of our agents' visual stimuli in the AI manager's
  thread-safe visual list (0x147BE0D38 + 0x3C398) [O].
* **P4**: the game's own raycast (0x141C20CE0 with the visual sense's filter) from a copy's eye (+1.6 m) to our Sam's chest
  (+1.0 m) and head (+1.5 m), one call per tick, alternating, 0.6 m cut off each end (`eprobe::Shorten`). Clear when it
  reports no hit [O: the visual sense tests the same count with `cmovg`].
* **P5** (the host's own MULE, every 0.25 s): phase (and +0x114 / +0x118), state, bits, its angle to our Sam, and the
  knowledge as in P1 (`eprobe::PhaseTrack`).
* **P6**: for every MULE near Sam, is it seated in a vehicle: its parent chain (entity +0x70, up to 6 levels, a vehicle
  among them) and its ride fields (actor +0xE20 the vehicle's id, +0x3C0 the seat; `esync::RideFields`, the 14.8 checks).

`enemy_look -8 <m>` now also takes a negative m: our Sam that far behind the enemy, facing its back (P1's "behind" step, P2).

**Results** (runs 20261125-154710 `two-games-enemy-probe` and 20261125-155517 `trucks-m2-probe-solo`, both PASS, no FAULT;
the lines are in the round's `probe-lines.txt`):

* P0: every group ok on both games and solo [O].
* P1 / P5: **the knowledge object was not found** from any root, on a frozen copy (the guest) or a live MULE (the host and
  solo), not even one belonging to another agent (0 seen in 4700-7200 reads). So R2 is still open: P1 reported `none`
  because there was nothing to read, not because the entry is missing. The object exists (ctor 0x142E936F0 builds 0x498+
  bytes and writes the vtable [O]); it is most likely owned by something other than the MULE itself, such as its camp
  (DSMuleCPGameActor) or the AI manager [U].
* P5 (no knowledge needed): the host's own 02029 with Sam standing 11 m in front of it went from phase 0 to 5 in 0.73 s, turned
  from 135 to 10 deg off Sam in 2.8 s and walked in to 3 m (solo) [O]. In the two-game run it stayed at phase 0 at 25-35 m,
  crouched or standing, and was at phase 5 already at 12 m (it noticed during the 1.5 s before the probe started) [O].
* P4: from the guest's frozen copy to her Sam 8-13 m in front: 300 calls in 5 s, chest and head clear on every call [O]. The
  raycast is safe to call from the game thread once a tick.
* P3: our Sam's entity +0x314 reads 0 and the partner body's 0x1FFFFF (none); our Sam's visual stimulus +0x88 is 0 on the
  guest (her Sam's actor id is 0 there) [O].
* P2 (run 20261125-154710, her Sam placed 10 m in front of the copy, so it already faced her): with every lever the copy was
  hers 0.2-0.3 s after the forced take, faced her (0-3 deg) and **never fired in 15 s**, even after c (the perfect-threat
  alert, called) or d' [O]. The scenario now places her Sam 10 m behind the copy so the turn is measured too; that version
  has not run yet [U].
* P6: 10 MULEs within 400 m; after the camp was alerted, MULE 0202E sat in truck 0x02000F: the parent chain reached a
  DSVehicleTruck and the ride fields read +0xE20 0x2000F, seat 0. Both tests agree, and the truck census showed the same
  (`driver 0x00202E (MULE)`) [O].

**Tests.** `tests/enemy_probe_rules_tests.cpp` (`st_enemy_probe_rules_tests`): the type names, fresh / stale / none and the
verdict, angles and the cone, the push timing and its text, the phase tracker, the ray cut, the entry signature, plausible
pointers, actor ids, the ini key.

Open:

* Where the DSAINoticeAndKnowledge of a MULE is kept (its camp, the AI manager or a group object) [U]; P1 / P5 log
  `knowledge not found` until a search root reaches it.
* Why a copy handed to the guest faces her Sam but does not shoot within 15 s, even with the perfect-threat alert [U].
* The meaning of a knowledge entry's floats from +0x38, and whether the raycast's first hit is at result +0 [I].

### 14.12 Round 23 F: the M1 gates (three hidden scenarios, two log checkers)

Round 23 is checked by three two-game scenarios at the MULE Camp Southwest of Lake Knot City (cp 04004). A gate passes only
when Run-Batch says PASS **and** its checker script says PASS. Run-Batch does not run the checker; run it on the run folder
afterwards. No new session.ini key; the scenarios rely on the round 23 keys being on by default.

* **`two-games-enemy-tie`** (`ini enemy_owner=0`: every MULE belongs to the host). The host walks up to MULE 02029 and raises it
  to combat, so the camp shoots at him and the guest's game replays the shots. The guest then stands 1.5 m from the MULE whose
  shots she replayed last and ties it up with the test action (`enemy_restrain 0 1`: the same send path a real strand uses).
  The scenario waits for her hold, the HIT sent, the host's outcome setter and read back, her `OUTCOME ... none -> restrained`,
  the hold released and the replay flush, with stills on both screens about 1, 4 and 8 s after her OUTCOME. Then the host's
  Sam goes down with the test trigger (`enemy_sync 9 1 1`): her mirrors are held, the tied MULE stays `restrained` and is not
  "given back alive"; the clear brings `host Sam back: resuming`. Last, round 23 B's 30 s mirror summary must show p95 under
  5 m, or a `mirror worst` line must name the worst one.
  Checker: `python -I tools\testenv\enemy-tie.py build-testenv\runs\<run>`. It reads the tied MULE's id from her watch line and
  fails when a replay of it is logged later than 0.5 s after her OUTCOME, when there is no flush, or when her mirror of it lost
  its lease between her OUTCOME and the host's Sam back.
* **`two-games-enemy-tie-host`** (the launcher's default, camp ownership on). The reverse: she takes the camp by proximity, so
  02029 is hers and a frozen follower on the host; the host ties his follower up (`enemy_restrain 0x2029 1`), her game applies
  it, his game sees her copy restrained (`her copy is restrained now (SEN1)`), releases the hold and flushes. Then her Fragile
  goes down with the test trigger (`enemy_sync 9 2 1`): he holds her followers and no camp change happens until she is back.
  Checker: `enemy-tie.py <run> --reverse`.
* **`two-games-truck-hold`** (the launcher's own Local test files). The truck census on both games lists the camp's MULE trucks,
  the guest's vehicle table must be fully bound (`table n, bound n`), then 60 s pass with both Sams at the camp, the census runs
  again and the round 23 D counters must show 0 parked corrections, push claims, final and far placements on both games (no
  parked teleport). Checker: `python -I tools\testenv\truck-hold.py build-testenv\runs\<run>`: every MULE truck within 0.5 m
  between the two censuses, and the host's vehicles in use equal to her bound count. A truck that a camp MULE got into and drove
  off between the two censuses is skipped: that is the game's own drive, not a teleport.

**One product change.** Clearing the `enemy_sync 9` fake used to log `our Sam back (1 s not down)`, so a scenario could not tell
a fake clear from a real recovery. A cleared fake now logs `[enemy] our Sam|Fragile back (enemy_sync 9 fake cleared): told the
partner`; a real one still says `1 s not down`.

**Results (2026-11-25).**

* `two-games-enemy-tie`: final run `20261125-162358`. Every required step passed and `enemy-tie.py` passed: she tied up 0202F
  (sent at 59.906 s; the host's OUTCOME, her hold release and the flush all at 59.922 s), 12 replays of it before, none after;
  8 mirrors held for 10.8 s while the host's Sam was down; mirror p95 0.12 m [O]. Run-Batch counted the run as FAIL only
  because of an optional step (`enemy_look -5`: a restrain HIT is not an "applied HIT", so it had nothing to pick), which has
  since been removed. The edited scenario then passed in the final batch (`20261125-170739`, 14.15).
* `two-games-enemy-tie-host`: **`20261125-162918` PASS**, `enemy-tie.py --reverse` PASS: HIT sent at 62.046 s, her copy
  restrained at 62.171 s; 6 followers held for 24.7 s while she was down [O]. 02029 never fired before the tie-up, so the 0.5 s
  rule held with no replays to stop [O].
* `two-games-truck-hold`: **`20261125-163849` PASS**, `truck-hold.py` PASS: 22 bound of 22 on the guest, 22 in use on the host,
  9832 PARK frames skipped on the host and 0 corrections on both [O]. Truck 0x02000F was driven 94 m by a camp MULE in the host's
  game, while in hers a MULE sat in it without moving: each game runs its own MULE trucks, as round 23 D intends [O].

**Open.**

* The first two truck runs used `dev_enemies 1` and failed: right after it, her vehicle share removed 7 far trucks ("another
  vehicle under the host's id") and could not mirror 3 of them again (table 22, bound 19). The same happens in earlier enemy
  scenarios since round 22, so it is not new. The truck gate no longer resurrects the MULEs; the cause in the vehicle share's
  binding is not fixed [I].
* In the host's game the tied 0202F went `restrained -> none` about 22 s later (the game's own untie, by a comrade or a
  timeout) [U].
* The reverse gate never had a down hold that wanted a camp change, so "no camp change while she is down" passed with nothing
  to stop [U].

### 14.13 Review fixes (round 23 review; the final gates ran on this code)

Six findings from the round 23 code review, all fixed in the working tree. No new session.ini key: each fix sits under the key
that already controls its feature.

**1. The down code no longer flips to "back" when the partner's tie-up part drops.** The host sent byte 22 only while the
guest's current beacon carried the tie-up part (`kPartRestrain`). That part drops when her enemy hits fault partway through a
run, so the host then sent 0, and her game read that 0 as "the host's Sam is back" while he was still dead. Byte 22 is a
property of her build, not of her settings, so the host now remembers that her build takes it: once any of her beacons has
carried the part on this link, the down code keeps going to her until the link changes (`shotw::PeerTakesDown`). The log says
so once per link: `[enemy] the partner's build takes our player's down code (beacon byte 22; kept for this link even if its
restrain part drops)`. A partner with `enemy_restrain_relay=0` or `enemy_hits=0` from the start, or an older build, still gets
no down code, as before.

**2. A missing beacon is no longer "back", and sync turning off no longer releases the held mirrors.** Two paths gave the
guest's held or hidden mirrors back to her game alive while the host's Sam was still down:

* No beacon from the host for 20 s made the down code read 0. Now no beacon keeps the code in force: it counts as
  "unknown", not "back" (`erules::PeerDownNow`). The hold still ends on a world change, a link change, a lost co-op role, the
  switch or a fault. Log: `[enemy] host Sam down, and no beacon from the partner now: the hold kept (no beacon is no "back")`.
* The host's reload after a death resets his fingerprint, so her gate goes to "waiting" and sync turns off. The off path
  released every mirror. Now, while the host's Sam is down (and `enemy_down_hold=1`), the guest keeps every frozen copy as it
  is: the hidden ones stay hidden and the rest are held, with nothing written to them (`erules::DownKeepsOff`). The same applies
  when her own Sam is briefly missing. When he is back, the copies are shown and resumed, and the usual off release follows.
  A world change on her side forgets them untouched. Log, once per spell: `[enemy] down hold: sync off (<why>) while the
  host's Sam is down: n mirrors kept frozen (held x, hidden y), none given back alive; released when he is back or the world
  changes`.

This covers the guest only. The host's followers while her Fragile is down still go through the usual off path (ownership
reset) when his gate turns off [U, open].

**3. A MULE truck that a player drove last stays shared.** When a player got out of a MULE truck, the truck was held on the very
next poll, so its last PARK frames and its final placement never went out. The two games could then disagree for good about
where the player left it. Now a truck stays shared after a player drove it, until a non-player gets into it in either game
(`trucks::PlayerLast`, then `trucks::Hold`). Both games see the player, one through its own poll and the other through the
truck facts, so they agree. The flag is forgotten when the truck leaves both games or on a world or link change; the truck is
then a MULE truck again. Logs: `[vshare] MULE truck 0x......: the player got out: kept shared (a player drove it last) until a
non-player drives it` and `[vshare] MULE truck 0x......: a non-player drives it: a player's last drive no longer keeps it
shared`. The +0x19D bits are not used for this: they stay set from earlier drives and the other game may not have them.

**4. The "not holding" retry waits while the host's Sam is down.** A copy given back hidden and asleep as "not holding" (14.8)
used to be shown and woken after 5 s even while the host's Sam was down. The entry then refused it (`owner_down`), so a live,
unmirrored MULE stood beside her until he was back. Now the retry, and the off path's unhide, wait until he is back
(`erules::NotHoldUnhideNow`). Log, once per spell: `[enemy] down hold: n not-holding copies stay hidden and asleep here until
the host's Sam is back (no 5 s retry meanwhile)`.

**5. The "not holding" copies are shown again on a fault, a link change and a lost role, and forgotten on a world change.** A
fault (`[enemy] FAULT in ...`), a link change or the loss of the guest role left them hidden and asleep for the rest of the
session. They are now shown and woken there, as the other hidden sets are (`shown and woken again (a fault | the link changed |
no guest role ...)`). A world change forgets them without touching them, so an actor of the new world at the same address is
never touched. The line now counts them: `[enemy] the world changed: a + b + c hidden mirror(s) of the old world forgotten`.

**6. M2 probe P2 lever d' always restores our Sam's stimulus.** A probe fault inside the 1 s window left our Sam's visual
stimulus at 3 times its value. The fault path now restores it first (behind its own SEH guard): `[probe] P2 lever d': our
Sam's stimulus +0xA4 back to ... (a probe fault)`. Hidden runs only.

**Tests.** `TestSamDown` (enemy_rules_tests) covers `PeerDownNow`, `DownKeepsOff` and `NotHoldUnhideNow`. `TestBeacon`
(shot_wire_tests) covers `PeerTakesDown`. `TestPlayerLast` (vehicle_truck_rules_tests) covers a player getting out here and in
the other game, a MULE getting in afterwards in either game, a truck never driven by a player, and the release latch.

Open: the final gates (14.15) ran on this code and passed. Fix 1's line was logged by both games in both tie gates [O]. The
other paths did not come up in any gate (no real death, no lost beacon, no player in a MULE truck, no not-holding copy, no probe
fault), so they are still [U]. The guest's `GuestReset` is still never called (it was dead code before these fixes).

### 14.14 The M2 answers: what the probes decide

Design section 10 asked M2 for three outputs: the perception tier (1 or 2), the push lever, and the notice-timing constants of
design 5.3. Runs `20261125-154710` (`two-games-enemy-probe`, P0-P5) and `20261125-155517` (`trucks-m2-probe-solo`, P0, P1, P5,
P6), plus what the final truck gate showed for P6. The probe lines are in 14.11.

**P1: does a frozen copy keep its knowledge of our Sam?**

* Measured: the guest's frozen copy of 02029 with her Sam 10 m in front, then crouched behind it. Every 0.5 s the probe looked
  for the copy's DSAINoticeAndKnowledge and listed its entries. The same search ran on live MULEs (the host, solo).
* Result: the knowledge object was **not found** from any search root (the entity, its agent +0x170, its
  AIIndividualComponent and that component's +0x50, two levels deep), on a frozen copy or a live MULE. Not one object with
  that vtable was seen in 4700-7200 reads [O]. The object exists (its ctor writes the vtable [O]); it is most likely held by
  the camp or the AI manager [U].
* Decides: **perception tier 2.** We cannot read the copy's own perception, so "does this enemy see her" must be our own test
  built from the game's pieces (design 5.3), as critique R2 advised. Tier 1 comes back only if RE finds where the knowledge
  lives and shows that a frozen copy still updates it. R2 expects it does not, because the freeze switches the AI update off.
  The honest promise for the user stays "close to the game's stealth, not identical".

**P2: what makes a copy handed to the guest go for her Sam (the push)?**

* Measured: the host's 02029 raised to combat, then handed to her game by force (`enemy_own 0x2029 2`) with her Sam 10 m in
  front of it. One lever per try: a nothing, b a test hit owned by her Sam, c AlertForEntityWithPerfectThreatInfo -> her Sam,
  d' her Sam's own visual stimulus x3 for 1 s. The copy was sampled every 0.1 s for 15 s.
* Result: with every lever the copy was hers 0.2-0.3 s after the take and faced her (0-3 deg off, because it already faced
  her), and it **never fired in 15 s** [O]. Lever b's hit applied and lever c's call returned, with no effect.
* Decides: **no push lever.** None of a, b, c or d' makes a handed-over copy fight. Critique R3's other option (start the
  switch early and let the new owner's own perception finish the notice) is not supported either: the native brain did not
  finish it within 15 s. Before M3 can hand single enemies to her game, the next round must find out why this copy does not
  attack. In round 21 a whole camp handed over by proximity did chase and shoot her [O, 13.7], so a forced single take may
  differ from a camp take in a way we do not know yet [U]. The scenario now puts her Sam 10 m behind the copy, so the turn
  time can be measured too; that version has not run [U].

**P3: the ids the visual sense reads.**

* Measured: entity +0x314 of our Sam and of the partner body, and +0x88 of our Sam's visual stimuli in the AI manager's
  thread-safe visual list.
* Result: our Sam +0x314 = 0; the partner body +0x314 = 0x1FFFFF (none); our Sam's stimulus +0x88 = 0 (his actor id) on both
  games; the list held 42 (host) / 46 (guest) live entries, 1 of our agents [O].
* Decides: closes the round-20 correction. The partner body carries no actor id for the visual sense, so the game's AI cannot
  perceive her body directly; tier 2 runs in her own game against her own Sam (design 5.1). Tier 2 can find the local Sam's
  stimulus in that list. Since his id is 0, matching on +0x88 alone is weak: match on the agent too [I].

**P4: can the mod call the game's raycast?**

* Measured: from the guest's frozen copy's eye (+1.6 m) to her Sam's chest and head, 8-13 m away in the open, one call a tick
  for 5 s.
* Result: 300 calls, all clear, no fault [O].
* Decides: tier 2 can use the game's own line of sight, called once a tick on the game thread. A blocked case (a wall in
  between) was not measured, so whether it reports "blocked" correctly is [U].

**P5: how fast does a calm MULE notice the host's Sam (the 5.3 constants)?**

* Measured: the host's own 02029, the probe started with Sam placed at 35, 25, 12 and 5 m, standing and crouched (`pad B`),
  phase every 0.25 s for 6 s; and solo at about 11 m.
* Result [O]:
  * The 35 m steps: the MULE walked towards Sam, so he was 33 to 21 m away and 6-44 deg off its facing. No phase rise in 6 s,
    crouched or standing, although in the standing step he was inside the cone at 22-26 m for several seconds.
  * The 25 m steps: 26-35 m, 114-145 deg off (beside or behind it). No rise in 6 s.
  * 12 m: the MULE was at phase 5 (alert) when the probe began. It had noticed him in the 1.5 s between the placement and the
    probe, so there is no time to read.
  * 5 m: no rise in 6 s. The MULE walked away, so Sam was 5-16 m away and 111-168 deg off its facing (behind it).
  * Solo, about 11 m: phase 0 to 5 in 0.73 s; it turned from 135 to 10 deg off him in 2.8 s and walked in to 3 m. At the
    start Sam was 135 deg off its facing, outside a 60 deg cone, so this rise was probably not sight (perhaps the noise of the
    teleport) [I].
* Decides: **the constants are not fitted.** The starting values of design 5.3 stay as they are [I]. These runs agree with
  the cone: nothing was noticed from behind, even at 5 m. They hint that the meter is too fast at 20-26 m (it would fill in
  about 4 s in the cone; the game did not notice in 6 s) and too slow at about 12 m (the game noticed in under 1.5 s; the meter
  needs about 2.4 s; the round-22 control run turned within 2 s). Each point is one sample. Fitting needs a
  run that keeps Sam in front of a standing MULE (the placement did not hold because the MULE kept walking), a crouch that is
  checked (`pad B` was not verified), and grass. Not run.

**P6: where a seated MULE says it is in a vehicle.**

* Measured: every MULE within 400 m of Sam: its parent chain (entity +0x70) and its ride fields (actor +0xE20 the vehicle id,
  +0x3C0 the seat).
* Result: solo, after the camp alert, MULE 0202E sat in truck 0x02000F. Its parent chain reached a DSVehicleTruck, and the ride
  fields read 0x2000F seat 0: both tests agree [O]. In the truck gate (`20261125-171219`) five of the host's MULEs boarded
  0x02000F. Four showed the ride fields first (seats 0, 1, 2 and 4), and about 1 s later the parent chain, while their ride
  fields read none again. The fifth showed only the parent chain [O]. No MULE got out in any run.
* Decides: the in-vehicle test needs both checks, the ride fields while boarding and the parent chain once seated. 14.8 does
  both. The worry that stale ride fields keep a copy "in a vehicle" after it gets out is smaller than feared, because the
  fields clear while the MULE is still seated [I]. Getting out is [U]. For V3, a truck's MULE driver is read from the truck's
  unit +0x158 (0x00202E seen) [O].

**What this means for M3 / M4.** M4 (stealth) is planned on tier 2 with the game's raycast (P4) and the 5.3 meter, with
constants still to fit. M3 (one owner per enemy) is blocked on P2: a copy handed to her must fight her. The next probe should
compare a forced single take with round 21's camp take, and run P2 with her Sam behind the copy.

### 14.15 The final gate batch (2026-11-25, final code)

Run one at a time with Run-Batch (`-SeedSaves complete-100`; two-game runs with `-GuestSeed profile-only` and the launcher's
Local test files). Every run: result pass, no violation, saves restored, 0 `FAULT` / byte-check failure lines in any game's log.

| Scenario | Run | Result | What it showed |
|---|---|---|---|
| `two-games-enemy-tie` | `20261125-170739` | PASS, `enemy-tie.py` PASS | She tied up 0202F (test action, mode 1). The host's setter k 2 ran, read back restrained 1 s later; her OUTCOME 0.06 s after the HIT; her hold released after 1.6 s. Replays of 0202F: 7 before, 2 within 0.5 s, 0 later. The host's Sam test-down: 8 mirrors held and 1 hidden for 10.9 s, then all resumed, no lease release of 0202F meanwhile. Mirror p95 0.12 m. |
| `two-games-enemy-tie-host` | `20261125-170948` | PASS, `enemy-tie.py --reverse` PASS | The host tied up his follower of 02029. Her setter took it, read back restrained; his hold released on her SEN1 after 1.6 s. Her Fragile test-down: 7 followers held and 2 hidden for 24.6 s, ownership frozen, 0 changes held back. |
| `two-games-truck-hold` | `20261125-171219` | PASS, `truck-hold.py` PASS | 22 of 22 bound on the guest, 22 in use on the host. 0x020010 did not move (0.00 m). On the host five MULEs boarded 0x02000F and drove it 97 m. The guest gave her 5 mirrors of them back to her own game, and her own MULEs drove her copy 44 m: each game's MULEs drove their own copy, as V2 intends. 0 parked corrections on both. Mirror p95 0.09 m. |
| `two-games-enemy-camp` | `20261125-172205` | PASS | The round 21 camp gate. It needed a test-action fix (below). |
| `two-games-enemy-hit` | `20261125-172553` | PASS | Her bullet hits still reach the host (round 17). |
| `dev-give-solo` | `20261125-172815` | PASS | Round 22's `dev_give`. |
| `two-games-launcher-local-test` | `20261125-172923` | PASS | The launcher's Local test files. |

**The test-action fix for `two-games-enemy-camp`.** Its first attempt (`20261125-171500`) failed: no "the host's follower
hidden" line. In that run Sam's rifle knocked her copy of 02029 down, and `enemy_camp 4 0 1` (hide "the nearest owned copy")
then picked the downed copy. The follower guard rightly never hides a follower whose copy is down (13.4). The product was
right and the test was wrong: `enemy_camp 4` with id 0 now picks the nearest **standing** owned copy (`no standing owned copy
here` when there is none). A given id is taken as it is. The scenario's checks are unchanged.

**Seen in these runs, not yet explained [O].**

* The tied MULE got up in the host's game about 22 s after the tie-up (`restrained -> none (cause host)`), and her copy stood up
  with it. This happened in both tie runs (`162358`, `170739`). It may be the game's own untie (a comrade, or a timer) [U].
* After a long down hold, the held copies jump. In `170948` her MULEs kept fighting in her game during the 24.6 s, so on
  resume the host's followers were up to 97 m from her MULEs (7 `first over 20 m` lines, one worst line) and were then
  teleported back. After a real death both games reload anyway, so this matters mostly for the test trigger and for a long
  KnotSpace [I].

### 14.16 What stays unknown after round 23

* **A real strand or bola** on a copy. Only the test action ran. Does a frozen copy ever show bit 21 by itself? Is the strand
  HIT's weapon byte 41 (which the fallback needs)? Does a bola reach the relay at all? (14.7)
* **A real death or KnotSpace** of either player. Only the `enemy_sync 9` fake ran. Open: whether the host's reload turns her
  sync off (covered since 14.13, not run), whether his SEN1 "hidden" can arrive before his beacon's down code, and the host's
  followers when his gate turns off while her Fragile is down (still the usual off path). (14.9, 14.13) Round 38 (M4 G37): a
  real host death ran (`20261204-025829`): the "hidden" did arrive first (the hold held 0; fixed with bit 42, not run since);
  a death without a checkpoint reloads nothing (he is moved to his last save's place), so the reload question stays open
  for a Retry; her real death while she owns a camp (G37 B) has not run.
* **The user's mirror jumps.** No gate reproduced them: p95 was 0.09-0.12 m and the 5 s "not holding" hide never fired. Its
  rule (10 m after 3 teleports in 2 s) has not run against a real case, and the cause of the 218 m error is still unknown. The
  new `mirror worst` / `first over 20 m` lines are there to name it in the user's next session. (14.8)
* **MULE trucks.** Each game now drives its own copy, so a truck a MULE drives can be in different places on the two screens
  until V3 (shared with its driver) is built. Not built: a MULE getting out, a player in a MULE truck (14.13 fix 3), and the
  vehicle share's failed rebind after `dev_enemies 1` (table 22, bound 19; seen since round 22, not fixed). (14.10, 14.12)
* **The M2 questions.** Where a MULE's knowledge lives (P1). Why a handed-over copy does not fire (P2). The turn time with her
  behind it (P2, not run). A blocked raycast (P4). The notice constants (P5). Getting out of a vehicle (P6). (14.14)
* **The untie after about 22 s** in the host's game, seen twice (14.15).
* The probe scenario's own `pad B` crouch was never checked on a screenshot.

### 14.17 Round 24: one MULE handed over alone (hidden runs only; six runs, 2026-11-25)

The question: when ONE alerted MULE is handed to her game while the rest of its camp stays with the host's game (frozen copies
in her world), does it fight her natively, and how fast? Round 23's P2 said "shot never". Run `154710` showed why that is not
the whole answer: 02029 hit her Sam with no shot of its own, a melee strike that P2 did not count.

* `enemy_own <id> 3` (the host; debug-actions.md) hands only that enemy over, with the usual OWN sequence (HostTakeOne, her
  GuestTake). The other members keep their owner. While it is hers its camp is held out of the camp rules: no CampDecide, no
  take, back or straggler, and a whole-camp `enemy_own .. 2` is refused. The loose-member loop leaves it alone. `enemy_own <id> 4`
  gives it back (HostBackStart, then HostBackDone), and the camp gets the usual 15 s hold. An ownership reset clears the
  singles. The single's own forced backs still apply while its camp is held (CampDecide on it as a camp of one with the hold
  never over: a lost OWNACK, her silence, the range, unrealized there, a game sequence on the host's copy), so a failed take
  never leaves the camp held until a reset.
* P2 now runs the whole 20 s window and counts the hits on our Sam per attacker, using the hit observer's "an owned enemy hit our
  Sam" attribution. A hit is a shot's when its shot count rose within 2 s before it, else melee. Hits under 300 ms apart are one
  attack. The result line carries `first attack after N ms (shot|melee), hits on our Sam n`. `[probe] P2 state` lines at the
  hand-over and every 1 s show the MULE's ea0 / ea4, its phase here, its camp actor's phase here, and whether the other members
  are frozen copies here. These rules are unit-tested in tests/enemy_probe_rules_tests.cpp.
* Scenario `two-games-enemy-single`: cp 04004, owned and alerted by the host. A: gun 0202B with her Sam 10 m in front. B: gun
  0202F (weapon 63) with her Sam 10 m behind. C: melee 02029 with her Sam 4 m in front. D (the control): the whole camp forced
  over, 0202B measured.

Results (runs `180910`, `181809`, `182106`, `182601`, `182930` and `183229`; guest `[probe] P2 result` lines; checked
independently in the round-24 review):

* A MULE handed to her game ALONE fights her with its own AI. The frozen camp-mates do not stop it. Gun 0202B, 10 m in
  front: first shot 1074 / 754 ms, 19 / 15 attacks. The whole-camp control on the same MULE: 967 / 533 ms. So round 23's
  "shot never" was a probe artefact: 02029 is a melee-only MULE (it never fires in any run), and that P2 took the whole camp.
* Melee 02029 alone, 4 m in front: it fought in 4 of 6 takes, with the first melee hit at 1055-1166 ms when it already
  faced her, or 3565-3661 ms when it turned away for about 1 s first. In 2 takes it walked away to about 60 m and never hit.
* Gun 0202F alone, her Sam 10 m behind it: it turned at 4.4 s and shot at 7.1 s in one run, and never noticed her in the repeat.
* The take carries the phase, but not the copy's knowledge (DSAINoticeAndKnowledge, entity +0x228 -> +0x720). A fresh copy has
  PlayerLastKnown at (0, 0, 0). Lever c (AlertForEntityWithPerfectThreatInfo) showed no measurable effect against its proper
  comparison (F vs L: same course, 3565 vs 3661 ms).
* The two walk-aways share three conditions the fights do not: her camp actor already at phase 4-5 before the take, a camp-mate
  running natively in her world (0202E, released from a vehicle), and two earlier single takes in the same camp. A camp-level
  order (regroup, or go to the vehicle) is at least as likely a cause as the missing knowledge. Not proven: 2 runs against 3.
* Hit counts are hit messages, not damage. A melee swing sends a burst of about 8, so compare "attacks".

What this decides for M3: the per-enemy design is workable. A switch from behind or after a camp alert is not yet reliable.
M3 still needs (a) the walk-away retested under its own conditions, lever a and lever c paired, 3 or more runs each, with P1 on
her copy, (b) B (behind) with lever c, and (c) the push found by then, or a switch only when the enemy faces the new player (S2's
"seen" already implies it).

### 14.18 Round 25: the WALK-AWAY and BEHIND conditions (hidden runs only; 11 runs and 2 regressions, 2026-11-25)

**The short answer.** Neither problem is fixed. Seven levers and probes were built, all off by default, and the ones that
write game state are refused outside hidden runs. None of them changed either behaviour measurably. The round narrowed both
causes but did not find them. Nothing is adopted: every round-25 key stays 0.

* WALK-AWAY: melee 02029 hits her once, walks 40-60 m to one fixed spot, about (1650.2, 1092.2), and shoots from there.
  Knowledge, tickets, its camp role and its camp's post spots are not the cause. What the spot is, and why only some starts go
  there, is open.
* BEHIND: a gun MULE with her Sam 10 m behind it starts to turn to her, turns back to its old heading, stands for about 2-3 s,
  and only then steps toward her and fires (turn 3.9-4.6 s, shot 4.3-7.2 s). Sometimes it never notices her at all.
  Knowledge is not the gate.

**What was built** (guest unless marked; all session.ini keys default 0; every site byte-checked at install and SEH-guarded,
and a fault turns that lever off for the session: `[enemy] take byte checks (17): K1 know ok, C1 camp ok, T1 tickets ok, R2
role ok, F1 face ok`):

* Diagnostics (with `enemy_m2_probes=1`): D1 position / facing / speed, D2 the copy's knowledge entries, D3 its CP actor (phase,
  alert position, entries, round-robin), D4 the camp-mates running in her world, D5 its group's ticket table, the P2 path summary
  (max distance, walked, stopped, first facing her), D7 the host following its copy 30 s, and D8 the camp's post spots (`[probe]
  P2 posts id=..`, read only: CP +0xF8[0..CP +0xF0], each locator at +0x40/+0x48/+0x50 as doubles [O]), written with D3's
  "before the take" line. Lines: debug-actions.md `enemy_m2`.
* K1 `enemy_take_know=1|2` (`enemy_take_know_secs` 1..10, default 3): at her take, the game's own forced player visual on the
  copy's knowledge object (DSAINoticeAndKnowledge, vtable 0x143E13028 [O]; force flag K+0x736, position K+0x6A0/+0x6A8/+0x6B0
  [O], consumed by ProcessSensorResults 0x142E8DAF0 -> upsert 0x142EA0370 [O]), 2 Hz while it does not face her or attack.
  `[enemy] take know id=..`.
* C1 `enemy_take_camp=1|2`: before the take's SetPhase, MuleCP_ForceSetCPPhase 0x142B649A0(guid [cp+0x18]+8, 5) [O] when its
  camp's CP is below 5. `[enemy] take camp cp ..`. A CPOrder appears 0.5 s after a real force [O].
* T1 `enemy_ticket_return=1`: at the take (and at a give-back), the tickets the frozen copies hold are returned through
  FUN_142e60b70(group, key, indiv) [O]; group from DSAIIndividual (AIIndividualComponent+0x50) via the FUN_14252b1a0 walk
  ([indiv+0x140] array, [indiv+0x138] count) [O]; table group+0x428 count, +0x430 entries of 0x20 [O].
* R2 `enemy_take_role=1`: the taken MULE's camp role (DSMuleGameActor +0x368; its only reader is FUN_142AFABC0, behind the HTN
  term DsMuleGetMuleRole0 [O]) reads 0 instead of 1 while it is hers, compare-then-write, restored at the end of the take.
  Byte checks: the getter 0x142AFABC0 and its call site 0x142ECB40D. `[enemy] take role id=..: role 1 -> 0 while hers (cp ..)`,
  `... given back: role restored to 1`.
* F1 `enemy_take_face=1`: at the take, while the copy is still frozen, it is turned in place to face her Sam when she is more
  than 60 deg off its facing and 0.5-30 m away, through kActorTeleport 0x1422F8D90. `[enemy] take face id=..: turned from N to
  M deg off (Sam .. m)` | `not turned (..)`.
* V1 `enemy_single_hold_vehicle=1`: a mirror's in-vehicle release waits while a member of its camp is hers (no game writes).
* R1 `enemy_single_rule=1` (host): RULE-W (a camp with a member hers earlier: the whole camp is taken, or the single is held)
  and RULE-B (only while it faces her, within 60 deg and 25 m, and alerted; held up to 20 s). `[enemy] single OWN id=.. held`.
* Scenarios: `two-games-enemy-single-walk` (BASE) and `-know`, `-camp`, `-tickets`, `-hold`, `-role`, `-face`, `-roleface`, the
  same cases in the same order: A (0202B gun, her Sam 10 m in front, the control), B (0202F gun, 10 m behind), C (02029 melee,
  4 m in front, 30 s: WALK), B2 (02030 gun, 10 m behind), C2 (02031, 4 m in front, 30 s).
* Review fixes (no behaviour change with the keys off): R2's restore record is a map per id with a world stamp, and the role is
  restored by a new hook `ecombat::TakeEnded(id, given_back)` on every end of a take (a failed refreeze and her reset with the
  link lost included; before, a second take or a failed refreeze could leave a live MULE at role 0). F1's turn returns 1 / 0 /
  -1 (fault), and a fault now turns F1 off. A give-back request (`enemy_own <id> 4`) drops a RULE-B held take of that id (`its
  RULE-B hold dropped`), so a held take can no longer go through after its give-back.

**Runs** (`build-testenv\runs\20261125-*`): build stage `195150` (BASE), `195801` (T1), `200441` (K1; failed at C2 only),
`200818` (C1); experiment `202127` and `204651` (BASE), `203831` and `205104` (R2), `204233` and `205856` (F1), `203330` (R2 + F1).
`203330`, `204233` and `200441` failed at C2 because the host refused 02031 (`single OWN id=02031 not handed over: not takeable`;
not a lever: R2 / F1 are guest-only); everything before that step is used. All 11 runs' guest and host logs were re-read in
the round-25 review, and every number below matches them.

**WALK: what the logs show** (02029; pass = first attack by 5 s and never more than 15 m from her Sam in the first 10 s)

* [O] Every walk ends at the same spot: (1650.1-1650.2, 1092.1-1092.7), stopped at 16.7-21 s, after the first melee hit at
  0.64-1.30 s. From there it shoots her at 42-61 m. After the give-back the host's copy is left at the spot (D7, `205856`:
  `target follow id=02029 t=21 s (L3 phase): at (1650.00, 1091.68, 177.10)`). The regression run `211807` did it again: 48.6 m,
  end (1650.2,1092.3), first melee 1316 ms, shot 18884 ms.
* [O] The split is clean: all 8 starts 40.5-58.6 m from the spot walked; all 3 starts 63.1 / 74.4 / 76.0 m away (`204233`,
  `203831`, `203330`) stayed within 3.5-4.3 m and fought.
* [I] But the start position is not controlled: it is wherever the host's copy happened to stand when her Sam was put 4 m in
  front of it. The same split is just as clean against the camp's post #0 (1620.3,1065.8): walks started 4.7-35.5 m from it,
  fights 45.5-55 m. And the fights are the runs where the host's copy had already moved west, toward the alert spot
  (1577.8,1118.6). "A leash on a fixed spot", "a leash on its post" and "the host's copy already pulled away" cannot be told
  apart with these samples. "Per MULE" is not shown either: 02031 also ended near the spot in `202127` ((1649.3,1088.6), still
  fighting).
* Not the cause:
  * knowledge: her PlayerVisual entry is there from 0.3 s [O] (K1 on 02029 was not a real test: one write, not consumed, it had
    already attacked);
  * tickets: every group holds 0 (the leaf DSAIGroup has +0x428 0 and a null table, its parent is an AIGroup) [O], so T1 had
    nothing to return;
  * the camp role: R2 wrote role 1 -> 0 (logged) and 02029 still walked 42.7 m (`205104`) [O];
  * the post spots: D8 lists 3 (#0 (1620.3,1065.8), #1 (1676.6,961.1), #2 (1517.9,992.0)); the spot is about 40 m from #0 and is
    none of them [O]. DsGetMuleNearestPostPosition0 0x142ECCFC0 -> FUN_142B3D600 takes the plain nearest of that list, and
    DsGetMuleMainPostPosition0 0x142ECA2D0 takes #0 [O], so both post terms point at #0.
* Round 24's three suspects, settled as far as these runs go:
  * the camp phase: 4-5 before every take, the 3 fights included, so phase 4-5 is not enough. C1 never changed it (every force
    reads `forced 5 (was 5/5/5; now 5/5/5)`, a no-op), and no take happened at phase 3 or lower, so "phase 4-5 is needed" is
    untested. The camp phase is not ruled out;
  * a camp-mate running in her world: "running 1" in every run, fights and walks alike (0202E, 94-103 m away in truck 2000F,
    seat 4). It does not separate them;
  * two earlier single takes in the camp: A and B always came before C. Also constant, so it does not separate them either.
* [U] What (1650.2,1092.2) is: a cover or tactical point, a route point, a combat-area anchor, or a move target the host's plan
  had set before the take.

**BEHIND: what the logs show** (0202F and 02030; pass = turned to within 30 deg by 3 s and attacked by 5 s)

* [O] From the 0.25 s D1 lines (`202127`, `205856`, `204233`): at 0.3-0.65 s it starts to turn toward her (83 deg off at
  0.65 s); then it turns BACK to its pre-take heading (0202F to 154-156 deg, it was 150; 02030 to 126 deg, it was about 132) and
  stands at 0.04-0.12 m/s for about 2-3 s; at about 4 s it steps 2.7 m while turning to her, and fires. BASE-like turn times
  3.86-4.58 s, shots 4.27-7.24 s, 10 of 10 late or never. This corrects the experiment's first reading ("it carries on a move it
  already had going"): the 2.7 m end point is "fixed" only because each MULE starts at the same place each run (F1 `204233`
  started elsewhere and ended elsewhere).
* [I] The likely cause is a stored desired heading or standing order in the copy (from the host's take yaw or from her own
  pre-freeze state) that a transform write does not touch.
* [O] A second mode: 0202F never notices her. ea4 stays 0x2040000 (no 0x40000000), no PlayerVisual, it moves 0.6 m or less:
  `195150`, `205104`, and the regression `211807` (3 of 7 BASE-like 0202F samples). In those runs the camp was back at phase 4 at
  the take.
* [O] Knowledge is not the gate: K1 wrote 6 forced visuals, each consumed in 15-186 ms (`200441`), and the turn times stayed
  3.91-4.08 s.
* [O] F1 turns it at once, and then it does the same thing: back to the old heading at 1.3-2.3 s (5 of 6), the same step, shots
  4.0-7.0 s, inside BASE's range.

**A third mode** (02031, the C2 control): in `203831` it was already running at 5.9 m/s when handed over and had NO knowledge
object (`P2 know id=02031 t=0.00: no knowledge object`; bits 0x42440000). It ran 62.7 m to (1669.2,991.4) and never attacked.
In `205104` it stayed within 6.5 m but lost PlayerVisual at 1.61 s and never attacked in 30 s. It fought in the other samples.

**Per-arm results** (arms are run-level, not paired within a run)

| Arm (key) | WALK 02029 | BEHIND 0202F / 02030 | Verdict |
|---|---|---|---|
| BASE / BASE-like | walked 7 of 8; the fight is the 63 m start | 10 of 10 late or never (2 never); turn 3.86-4.58 s, shot 4.27-7.24 s | the reference |
| K1 `enemy_take_know` | walked (58.6 m start; not a real test) | turn 4.08 / 3.91 s, shot 4.30 / 4.33 s | no effect; breaks stealth |
| C1 `enemy_take_camp` | walked; the force was a no-op (5/5/5) | turn 3.86 / 4.15 s | no effect; not a test of the phase; breaks stealth |
| T1 `enemy_ticket_return` | walked; "holds none" | no change | nothing to return |
| R2 `enemy_take_role` | walked 1 of 3; the 2 fights were 74-76 m starts, the 42.5 m start walked with role 0 written | 02030 turn 3.88 / 4.06 s; 0202F is role 0 (untouched) | no effect shown; confounded by the start |
| F1 `enemy_take_face` | 02029 never turned (it already faced her) | forced to 0 deg, turned back in 5 of 6; shots 4.0-7.0 s | no effect ("4 of 6 passes" are the forced 0 ms); breaks stealth |
| V1 `enemy_single_hold_vehicle` | not run | not run | no game writes |
| R1 `enemy_single_rule` | not run (no scenario arm) | not run | the only stealth-neutral candidate; untested |

* Control A (0202B, 10 m in front, no lever) shot at 0.76-1.09 s in every run (regression `211807`: 776 ms, and 536 ms in the
  whole-camp control D).
* 0 FAULT lines in both games of all runs; the byte checks were all ok in every run.
* Stealth: K1 injects her true position whether or not the MULE could perceive her; F1 turns an unaware MULE to face her; C1
  raises her whole camp to combat phase. Any of them would make a MULE attack a player it should not know about. R2 changes camp
  tactics. None may become a default.

**Regressions of the round's code** (keys at 0): `20261125-211807-two-games-enemy-single` PASS (121 steps; the round-24 picture
unchanged: A shot 776 ms, B 0202F never noticed, C 02029 walked to the spot, D 536 ms) and
`20261125-212126-two-games-launcher-local-test` PASS (100 steps; the launcher-written ini; 0 FAULT lines). Build OK, ctest 46/46.

**What stays open**

* WALK: what the spot is [U], and which of the three readings is right. Next: vary the start on purpose (the same MULE taken near
  post #0 vs 50 m or more away, with the host's copy idle vs already pursuing); a take with her camp at phase 3 or lower.
* BEHIND: the copy's desired heading / standing order at the take [I]; read it (locomotion or orientation target) at the take.
  The never-noticed mode's cause [U].
* 02031: the "running and unaware" mode, and the host's `not takeable` refusals (3 runs).
* R1 has 0 runs. Its RULE-W trigger ("a member was hers earlier") was true in all 11 runs, fights included, so it would not have
  told them apart. RULE-B's "alerted" is the host copy's own phase, which may come from an alert about the host's Sam, not hers.
* V1 is not limited to hidden runs (it writes nothing and is off by default, but the key changes the in-vehicle release in a
  normal session). Each take resets the take record, so K1's 2 Hz writes for an earlier single stop at the next take (fine while
  singles are one at a time). That R2's +0x368 (read at the actor) and the getter's [comp+0x58]+0x368 are the same object is
  supported by the values (0202B 2, 0202F 0, 02029 / 02030 1) but not shown directly [I]. D6 (the HTN task name) and a
  split-camp variant were not built.

**The design-rule consequence for M3** (the per-enemy switch)

* Hand a single enemy to the other game only while it already faces that player and is engaging them. That is the case that
  works every time (control A: 0.5-1.1 s in every run). A MULE facing away re-asserts its old heading and holds 2-3 s, or never
  notices her: keep it with its current owner until it has turned to her in the owner's game.
* The rule must not create awareness. No write of knowledge, facing or camp phase into her copy: they break stealth and did not
  help. The choice of WHEN to switch is the only safe lever, and it must use the owner's own view of who the enemy is engaging
  (RULE-B's "alerted" must mean alerted to HER, not just the host copy's phase).
* A switch of a lone MULE near its camp can send it to the WALK spot. Until the cause is found, prefer the whole-camp hand-over
  when the camp is alerted (round 24's whole-camp controls fought 4 of 4), with a better trigger than RULE-W's.
* Before any of this becomes a default: an R1 scenario arm, run 3 or more times, and the WALK start varied on purpose.

### 14.19 Round 26: every round-25 change ON by default, in real games too (at the user's request; 2026-11-25)

**Why.** None of the round-25 levers fixed WALK-AWAY or BEHIND (14.18), and K1, F1 and C1 break stealth. The user asked for all
of them to be enabled anyway so they can investigate in their own (real, non-hidden) games and give direction afterwards. This
reverses 14.18's "nothing is adopted"; it is not a verdict that any lever works.

**On by default now** (session.ini; the launcher writes none of these keys, so its Local test and Host / Join files get these
defaults; `[config]` logs them at start in both games):

| Key | Default | What it does | Off |
|---|---|---|---|
| `enemy_m2_probes` | 1 | her single takes get the read-only P2 window by itself (lever a, 20 s: D1-D5, D8, the P2 state / path / result lines) | `enemy_m2_probes=0` |
| `enemy_take_know` | 2 (`_secs` 3) | K1: the game's forced player visual of her Sam into the taken MULE, 2 Hz for 3 s | `enemy_take_know=0` |
| `enemy_take_camp` | 1 | C1: her camp forced to phase 5 before the take when it was already 4 or 5 | `enemy_take_camp=0` |
| `enemy_ticket_return` | 1 | T1: tickets her frozen copies hold returned at the take (and at that MULE's give-back) | `enemy_ticket_return=0` |
| `enemy_single_hold_vehicle` | 1 | V1: an in-vehicle mirror's release waits while a member of its camp is hers as a single take (no game writes) | `enemy_single_hold_vehicle=0` |
| `enemy_single_rule` | 1 | R1 (host): RULE-W / RULE-B on single takes (a hold, or the whole camp instead) | `enemy_single_rule=0` |
| `enemy_take_role` | 1 | R2: the taken MULE's camp role 1 reads 0 while it is hers, restored after | `enemy_take_role=0` |
| `enemy_take_face` | 1 | F1: the taken MULE turned in place to face her Sam (> 60 deg off, 0.5-30 m) | `enemy_take_face=0` |

**Stealth warning.** K1 tells the MULE where her Sam is whether or not it could see her; F1 turns an unaware MULE to face her;
C1 raises her copy of the camp to combat phase. With these on, a MULE she takes alone will attack her even when it should not
know about her. R2 changes camp tactics. To play stealthily, put `enemy_take_know=0`, `enemy_take_face=0`, `enemy_take_camp=0`
(and `enemy_take_role=0`) in both games' session.ini.

**How to start a single take in a real game.** Only the host can, from the debug menu (`debug_menu=1`, the launcher's default):
`enemy_own 0 3` hands the MULE nearest her body (that the host owns) to her game alone; `enemy_own <id> 3` a given one. Give it back
with `enemy_own -5 4` (the nearest one she owns) or `enemy_own <id> 4`. Ownership must be on (`enemy_owner`, on by default with
`enemy_hits`). With R1 on, the host's log answers `single OWN id=.. R1: a single take (...)` and `-> guest`, or `held: RULE-B
(...)` (waits up to 20 s for the MULE to face her within 60 deg and 25 m, alerted; else `not handed over: RULE-B held it 20 s`),
or `held: camp (...): the whole camp is taken instead` (another member of that camp was hers earlier in this world). Her log
then has `[probe] P2 armed id=.. lever a: by itself at her single take`, one line per lever (`[enemy] take know|camp|tickets|role|face
id=..`: what it did, or `skipped (<why>)` / `not forced (..)` / `kept`), and the P2 lines until `[probe] P2 result id=..`.

**What changed in the code (round 26):**

* The defaults (config.hpp, config_values.hpp TakeKeys; unit test: TakeKeys and Config agree, each key turns off with 0).
* Gates lifted: `LeverWhy` no longer refuses outside hidden runs (K1 / C1 / T1 / R2 / F1); the host's `enemy_own` (1 / 2 whole
  camp, 3 / 4 single) works in a real game. Still hidden runs only: the `enemy_m2` action itself, `enemy_probe`, `enemy_camp`,
  `enemy_restrain`, `enemy_target` (so D7, the host following its copy with `enemy_target 3`, does not run in a real game),
  `enemy_look`, `enemy_sync 6 / 7 / 9`, the shot tests and the fake downs. Byte checks, SEH guards and fault-turns-lever-off
  are unchanged.
* "Alone" (her game's test that a take is a single) now also needs a forced take (OWN reason 7, the host's `enemy_own`): before,
  the first member of every ordinary camp take (proximity) counted as alone, which with the levers on would have pushed K1 / C1 /
  F1 / R2 / T1 into every camp she walked up to. Review fix: it also needs to be the only forced take in its batch of OWN
  messages (`eprobe::TakeAlone`; `OwnDrain` counts them first), so a forced whole-camp take (`enemy_own .. 2`, or R1's "the
  whole camp is taken instead"), which the host sends as one OWN per member in one tick, has no member alone. Left: if the
  link splits such a take over two of her ticks, the first member alone in its batch still counts (not seen; the next ones
  never do, as the first is hers by then).
* A take that is not alone and has no P2 window does nothing in the take hooks (no lever, no line; before it reset the take
  record, which stopped an earlier single's K1).
* T1's give-back return (key on) is for a MULE she took alone only, not every give-back of a camp take.
* The P2 window (lever a: reads only) arms by itself at a take alone when `enemy_m2_probes=1` and no window is armed; an armed
  `enemy_m2 2` window (hidden runs) is kept.
* R1 logs a straight pass: `[enemy] single OWN id=.. R1: a single take (RULE-W: no member of <camp> hers earlier; RULE-B passed: ..)`.
* V1 is limited to singles (review fix; before, any take of a camp, also an ordinary one, held that camp's in-vehicle mirrors
  frozen at the host's frames, which with V1 on by default would have changed every camp fight with a MULE truck): her record
  of a take carries `alone`, and only an owned member taken alone holds its camp's in-vehicle release.
* R2's restore after a reset for a gone world (a load, a world change) is skipped unless this game's live world
  (`coop::WorldReady`) is still the take's (review fix: enemy_sync's reset runs before the combat tick in the same frame, so the
  combat side's world stamp was one tick old there); a reset for the link or the gate in the same world still restores it.
* The take byte checks at start-up run only with `enemy_sync=1` (or in a hidden run): with the keys on by default, a game with
  enemy sync off runs none of this (review fix; a take still checks them first).
* Scenarios: the round-24 / 25 baselines and the other two-game enemy scenarios pin every round-25 key they do not test to 0
  (`ini enemy_take_know=0` ...; the arms keep their own key on the guest), so they still test what they tested.
  `two-games-launcher-local-test` is not pinned (no `ini` line may change the launcher's file; it has no single take) and now
  runs the new defaults. New: `two-games-enemy-single-defaults` (the launcher's files, no lever key given: the `[config]` lines
  show the defaults in both games, one single take of 0202B in front of her with every lever's line, then 0202F behind her,
  where R1's RULE-W turns the request into a whole-camp take).

### 14.20 Round 28 P2: the truck controller probe (`truck_v3`; `vehicle_truck_probe`, default 0)

`native/mod/truck_v3.cpp` (pure part `truck_v3_rules.hpp`, tests `tests/truck_v3_rules_tests.cpp`; scenario `trucks-v3-solo`;
the action in [debug-actions.md](debug-actions.md) "Truck v3"). Read only, every read through partner::mem; no wire message.
Questions: Q2, is a MULE-driven vehicle's input object [vehicle+0x528] the driver MULE's own NPC drive controller input
(ctl+0x30), and does the truck carry an AI drive component (ctl+0x100)? Q7, the MULE seat offsets in the truck's frame, and
is Humanoid +0x5A0 the capsule ref on a MULE? And which callers reach the get-off 0x142AFB010, on which thread?

Static facts (verified against ds.exe):
* The MULE actor (DSMuleGameActor, vt 0x143DB7078) holds its ride at actor+0x3C0; the NPC drive controller is ride+0x10 =
  actor+0x3D0 (the MULE ctor's `lea rcx,[rbx+0x3D0]` at 0x142A981C4, the call at 0x142A98247 to the ctl ctor 0x142F51C60).
  The ctl ctor stores the input vtable 0x143E229B8 at ctl+0x30 (lea 0x142F51C7D, store 0x142F51CEE).
* Attach 0x142F5A590(ctl, vehicle, u32* id): ctl+0 = vehicle+0x20 (the handle); SetController(vehicle, ctl+0x30) at
  0x142F5A65A, so [vehicle+0x528] = ctl+0x30 = actor+0x400 is expected; ctl+0x100 = the AI drive component (0x142F5A68B);
  ctl+0x18 = 2, ctl+0x20 = the driver id (0x142F5A785). The driver seat path (0x142B19479) attaches with ride+0x10 and
  [ride+0xA68]-0x20, then ride+0xA84 |= 1 (0x142B194FD).
* Get-off 0x142AFB010(ride, rdx): seat 0 and riding: SetEngine 0 in state 3, Detach above state 1; a passenger posts through
  0x1422FB870; both then clear +0xA80 and the riding bit. Its six callers (all E8): 0x142AF563B, 0x142AF7E37, 0x142B00A71,
  0x142B3AA73, 0x142B3AB63 (abort / get-out), 0x142B4506E.

The probe: 43 byte checks in six groups (0x01 pools, 0x02 vehicle, 0x04 actors required; 0x08 ride, 0x10 controller, 0x20
get-off optional, the last gating a pass-through counting detour on the get-off, put in at start-up). Ops `truck_v3 9` (the
identity per MULE-driven vehicle), `8` (the seats in the truck's frame and the capsule), `1 [s]` (the watch), `0` (off, status).
Round 30 adds `10` (the seated MULEs' joints, feet, hand helpers and skeleton; real-partner-body.md 24.19): not read only (its
hand helpers call the game's helper lookup, SEH-guarded), so it also needs a hidden run or dev_tools.

Results (run 20261127-002653-trucks-v3-solo, passed; MULE Camp Southwest of Lake Knot City, the camp left calm):
* `[truckv3] byte checks 43/43 ok (groups ok 0x3F), get-off detour on`.
* Boarding is the calm patrol's: Sam settled at the camp at 28 s; the first MULE boarded truck 0x2000F at 76.5 s (about 48 s
  later), the driver MULE 0x0202E at 78.5 s, then three more passengers (seats 2, 0, 1, 4, 3). Truck 0x20010 stayed empty.
* Q2: SAME. `id truck 0x2000F driver MULE 0x0202E: input .. vt npc-ctl, ctl+0x30 .. -> SAME`: [vehicle+0x528] is the driver
  MULE's ctl+0x30 (the input vtable 0x143E229B8), the AI drive component (ctl+0x100) is non-null, the ride's seat 0 / handle /
  riding bit agree ("all agree"); run tally checked 6, same 6, differs 0, no-drive-comp 0. The ctl state is 2 when the driver
  is seated and 3 once it drives (ride state 0 -> 2 at 84.7 s, about 23 km/h). The live input floats fail the DRIVE wire's
  range check (`the wire check REJECTS`, pad 0x1E), so T1 does not send the MULE's input as it is (14.21).
* Q7, seats (local, the truck's frame): seat 0 (the driver) (-0.437, 0.810, 0.157); seats 1 / 2 (+-1.299, 0.127, 0.778); seats
  3 / 4 (+-1.299, -0.692, 0.778); a MULE still boarding shows "parent none" with its own yaw. Humanoid +0x5A0 is not the capsule
  on a MULE (back-ref OTHER or unreadable on every rider).
* Get-off: no call in the run (`get-off calls 0`): the riders were still aboard at the end, so the callers stay the static six.

### 14.21 Round 28 T1: host-owned MULE trucks (`vehicle_mule_v3`, default 1 since round 29; 0 before)

`native/mod/vehicle_drive.cpp` (the V3 part; API `st::truckv3` in `truck_v3.hpp`), `vehicle_truck_rules.hpp` (the STV3 hello,
`V3Gate`, `NpcDrive`, `NpcSendDue`), `vehicle_wire.*` (`kDrvNpc`), `enemy_rules.hpp` / `enemy_sync.cpp` (the seated mirrors).
Scenario `two-games-truck-v3-host` with the gate `python -I tools\testenv\truck-v3.py <run>`; `truck_v3 3` is the status line
([debug-actions.md](debug-actions.md) "Truck v3"). Not run in a game yet.

Goal: the host's MULE trucks are the same truck on both screens. The host sends the pose, velocity and wheels of a truck one of
its MULEs drives, reusing the player-vehicle DRIVE frames; the guest's copy becomes vehicle_drive's follower, so her own MULE
driver cannot board it. A "seated" verdict replaces the guest's "in a vehicle on the host" release; the occupants stay frozen and
hidden (T2 seats them).

Capability (the STV3 hello):
* SVM1 external type 51, 8 bytes: `"STV3" | u8 version 1 | u8 features (bit 0 host trucks) | u8 role 1/2 | u8 0`, sent every
  2 s by both games while the key is on, the world is ready, remote driving is on and the link is up. An old build drops it.
* `trucks::V3Gate` is live only with the key on, remote driving on with a valid role, and the partner's hello in this link
  session (no older than 7 s) with feature bit 0 and the other role. With the key off the handler is never registered.
* `kDrvNpc` (flag 128) is valid on DRIVE frames only; older builds mask flags with 127 and reject it, and the host never sends it
  unless V3 is live (the partner's hello).

Host (V3Tick, TakeSend):
* Each truck (kind 2) is tested with `trucks::NpcDrive` every tick while V3 is live: +0x63C is 1 and +0x8B0 a MULE id;
  [+0x528] non-null with the game's input vtable (not our follower's); not our follower, our Sam not on it; ours; the partner
  body within 300 m. Such a truck is `npc_on`: `FillFrame(drive) | kDrvNpc`, at most 4 a tick (every tick within 100 m, else
  10 Hz).
* A truck whose MULE stopped driving gets PARK frames again at once. For a truck MULE-driven in this world the round-23 D MuleHeld
  PARK skip is lifted while no MULE sits in its driver seat. A guest claim on an `npc_on` truck is denied.

Guest (OnFrame, FollowTick, V3Tick):
* A kDrvNpc frame is refused unless this game is the guest and V3 is live (counted, a line at most every 5 s).
* `npc_follow` follows the newest DRIVE frame's flag; FollowTick attaches the follower as for the host's Sam. The partner's-Sam
  queries (SeatTarget, PartnerVehicleEntity, PartnerDriving, PartnerDrivenEntity) skip these trucks.
* Meters: the placement error at owner speed >= 5 m/s, a 5 s line and a summary at detach; "refused: her copy's driver seat holds
  0x.." when her own driver blocks the attach. ParkedTick lifts the MuleHeld skip on a V3 truck.

Guest enemy sync (`erules::SeatedV3`, `LeaseVerdict::seated`):
* A frozen mirror whose host copy is in a vehicle while V3 is live is "seated" when `truckv3::V3SeatNear(newest host pos, 5 m)`
  finds a bound truck of hers, or the host copy has been in a vehicle for under 3 s (it boarded before the follower attached).
  Not when our own copy is in a vehicle here; a copy the host has unloaded is given back as "host unrealized".
* The check comes after silence / off / taken / hold and before release_vehicle. A seated mirror is hidden and asleep (M0's
  pattern, only the a88 bits we set), its pose slot freed, nothing written. It is shown again when the verdict changes, on a
  release, forget_taken, reset, a fault or off; a world change forgets the table without touching the actors.
* Entry: `Eligible` accepts a host-in-vehicle copy with `v3_seat`; it is taken hidden and never placed.
* Hidden runs: the seated verdict beats range, so after her long goto a seated mirror stays (run 20261128-225014 of
  two-games-enemy-mirror: `mirrors n=1 frozen=1 posed=0/6`), and a seated one is never a target. The guest's `enemy_sync 0` line
  says ` (all N seated in a V3 truck)` after `posed=../..` when every remaining mirror is seated, and the scenarios that wait for
  `mirrors n=0 frozen=0` after her goto accept that marker too (two-games-enemy-mirror, -hit, -camp, -own). `enemy_look 0`, -1
  (and its fallback) and `-12`'s nearest live mirror skip the seated ones (run 20261128-233419: `enemy_look 0 5 1.0` took 0202E
  in truck 0x02000F, so her rounds never hit a mirror). The lease rule is unchanged.

Open risks: seated mirrors stay (asleep) at the boarding spot; her own unmirrored MULEs could board her copy before the follower
attaches (refused line, "owner guest (MULE"); silence gives a seated mirror back alive; stream-out past 300 m ends the follow;
a follower lag over 5 m for 3 s releases the mirror "in a vehicle"; MULE input semantics at speed are unproven. Key-off
regression: `two-games-truck-hold` (unchanged paths with the key at 0).

### 14.22 Round 29 T2: the MULEs seated in the host's V3 truck (`vehicle_mule_seat`, default 1)

`native/mod/truck_v3.cpp` (STO1, the guest's records and meters, the capsule toggle; API `st::truckv3` in `truck_v3.hpp`),
`truck_v3_rules.hpp` (the STO1 codec, the seat table, `OccEntryOf`, `SeatPlaceOf`, `SeatDecide`, `ShoveSpike`; tests in
`tests/truck_v3_rules_tests.cpp`), `vehicle_drive.cpp` (the host's send call, `V3FollowedXf`, the shove meter),
`enemy_sync.cpp` (`SeatShowTick`, `SeatReHide`, the capsule restore). Scenario `two-games-truck-v3-seated` with the gate
`python -I tools\testenv\truck-v3.py <run>` (its T2 checks run when the guest's log has the seats line); `truck_v3 4` is the
seat status line ([debug-actions.md](debug-actions.md) "Truck v3"). Not run in a game yet.

Goal: the MULEs riding in a V3 truck sit in that truck on the guest's screen (T1 hides them). The key only acts while
`vehicle_mule_v3` is on and V3 is live; with it at 0 (or V3 not live, or the partner's hello without the seats bit) every path is
T1's. `two-games-truck-v3-host` sets `vehicle_mule_seat=0` so it stays the T1 gate.

Capability:
* The STV3 hello's feature bit 1 (`trucks::kV3FeatSeats`) is set while the seat key is on and its install worked (the actor walk's
  and the capsule toggle's byte checks, SVM1 type 52 registered): the hello says `features 0x3`. Each side sends or shows seats
  only when the partner's hello has the bit.
* Byte checks group 0x40 (`kGCap`, 4 checks: Capsule::Disable 0x14243A740 and Enable 0x14243A9E0 signatures, the capsule vtable
  0x143D1BD08's RTTI and the CapsuleComponent RTTI 0x144B39F70). The probe's start-up line becomes `n/58 ok (groups ok 0xFF)` with group 0x80 below.
  Without the group T2 is off in that game (`v3 seats: vehicle_mule_seat=1: OFF (the capsule toggle's byte checks failed ...)`):
  a mirror is never shown in her truck with its collision in the world.
* Byte checks group 0x80 (`kGBody`, 11 checks: PartBody_DisableCollision 0x141C3DB90 and PartBody_RestoreCollision 0x141C3DC20,
  the ragdoll interface's Release 0x14232ABD0, the ragdoll component vtable 0x143D00D78's RTTI and its interface vtable
  0x143D00DE0's slot +0x10 = Release; the mover SetActive overrides of HumanoidMover 0x143609570, AIMover 0x1436A03B0 and
  LocomotionMover 0x1423B6AA0, each with its call to Mover::SetActive 0x1423B6AD0); groups ok `0xFF`. Without it a MULE (no
  capsule) is never shown in her truck.

STO1 (SVM1 external type 52, after the 8-byte SVM1 header):
* Header 12 bytes: `"STO1" | u8 version 1 | u8 n (0..8) | u16 seq | u32 truck id` (a 24-bit truck id). Entry 28 bytes:
  `u32 MULE id | u8 seat (0..7, 0xFF unknown) | u8 src (1 parent chain, 2 seat table) | u16 0 | f32 x y z (the local position, each
  within 5 m) | 4 x i16 quaternion / 32767` (its norm within 10 percent). The decoder is strict: exact size, version, n, source,
  reserved bytes, ids, finite values; a truck is listed once and a MULE once. Unit tests and a 40000-frame fuzz.
* Host (`SeatHostTick`, from V3Tick while this game is the host): every 250 ms, for each truck it sends as MULE-driven, the
  realized MULEs whose parent chain (4 levels) reaches the truck's entity, else whose ride names it. The local transform is the
  MULE's world transform in the truck's frame (`src 1`) when it is sane (within 4 m, a rotation), else the seat table's place for
  its ride seat with no rotation (`src 2`). A frame goes on a change (another set, a seat, 2 cm, 2 degrees; at most every
  100 ms) and every 1 s as a keepalive; a truck no longer sent gets one empty frame. Nothing is sent unless V3 is live. The
  sequence number is one host-wide counter for every STO1 (the empty ones too), so a truck forgotten and sent again keeps
  counting up and the guest's fresh record never takes its frames for old ones.
* Guest (`OnOcc`): dropped unless the seat install worked, this game is the guest and V3 is live; one record per truck, the newest
  (a sequence number older than the record's is dropped while it is fresh); a record is used for 3 s; a new link generation
  forgets them; an empty frame ends the truck's record at once.

Guest (`SeatShowTick`, called for a mirror with the seated verdict after T1's `SeatHideMirror`):
* `SeatDecide`: shown only with the seat sync on, an occupant record that names this MULE, the truck in that record followed by
  her follower (`V3FollowedXf`: `npc_follow`, the follower block, its controller entity), the host's pose of it, its capsule
  out of the world, a pose slot (taken here, apply first) and a live actor. Otherwise hidden as T1 keeps it, and counted by
  reason: no occupant record, truck not followed, no host pose, no capsule out of the world, no pose slot, seat sync off.
* Its CapsuleComponent (found by name, validated by its vtable, its entity back-pointer and the entity's component list, up to
  512) is taken out of the world (Capsule::Disable, +0x58 counts up) before the slot, once a seat episode; when that fails the
  mirror stays hidden (`its capsule could not be taken out of the world ...: kept hidden and asleep`, tried again every 1 s).
  A MULE has no CapsuleComponent at all (run 20261127-103721: 39 components, none a capsule; its collision is its art-part
  bodies and its ragdoll): then `its entity ... has no CapsuleComponent (a MULE has none): its body parts and ragdoll are
  switched off instead`, and it is rechecked every 1 s (a capsule that turns up is taken out, or the mirror hidden again while
  that fails). The failure line names the check that refused and lists the entity's component types.
* Its body parts and ragdoll (`truckv3::SeatBodiesOff`, every tick while shown, after the first tick's SetHidden(0), which turns
  them all back on). Run 20261127-104042: shown riders shoved her truck sideways as it pulled away (hidden ones never do), and
  SetHidden(1)'s physics half is exactly this switch. (A) the art parts: model = entity +0xB8 (its +0x48 the entity), parts
  +0x58 count / +0x60 array, stride 0x100, body = part +0xD0; a body on its own filter (+0xE0 clear, +0x58 not 0, vtable slot
  +0x68 = 0x141C46690) goes through PartBody_DisableCollision (it saves +0x58 at +0xE0 and moves the body to layer 0x7F, which
  collides with nothing); each is recorded with its part's +0xF0 bit 4 (collision on at creation). (B) the ragdoll component
  (entity components: vtable 0x143D00D78, +0x48 the entity, +0x50 its interface): its layer +0x88 set to 0x7F (the old one
  saved) and a live instance (+0x78) released once through the interface (vt +0x10, the game's own Release when a ragdoll is
  far from every focus): the next one is acquired on 0x7F. Undone before any SetHidden(1) (`SeatReHide`) and at the give-back
  after `SeatMoveOut` (`SeatShowMirror`), only while shown: PartBody_RestoreCollision on the recorded bodies born on, still the
  same body and still off (the others stay off as the game made them); the ragdoll's layer back and a live instance released
  (re-acquired on its real layer). A changed entity drops the records with no calls. Probe line, 1 s apart, 12 a seat episode:
  `its physics: parts N, bodies N (on layer 0x7F N, filter saved N, born on N), recorded N (overflow N); ragdoll P instance P
  layer 0xL (its own 0xL) timer T +0xE8 N, released N; faults N; passes 0xM`. Hidden runs: `truck_v3 6 <mode>` (bit 0 the art
  parts, bit 1 the ragdoll; -1 both) and `truck_v3 5 <mask>` (only the seats in the mask shown; -1 all) for comparisons.
* The place every tick is her truck's transform times the seat's local transform, led one tick ahead along the truck's
  velocity (SeatTarget's lead: measured within 100 ms, 0.5 to 80 m/s, at most 50 ms): `kVtSet` plus the entity transform, a
  teleport on the first shown tick and on a jump over 3 m. Its pose comes through the mirror pose slots (`GivePose`).
* Drawn and still. On the first shown tick the T1 hidden and sleep bits we set are cleared (read from the actor then: run
  20261127-115518's first rider was hidden by T1 in that same tick and stayed hidden) and its mover is switched off
  (`truckv3::SeatMoverSet`: entity +0xB0, whose +0x48 is the entity, through its own SetActive, vt +0x60, the slot the game's
  Entity Wake 0x1423614F0 and Sleep call; one of the three checked overrides or any object whose RTTI derives from Mover; a MULE's
  is a DSGroundMovementComponent). A sleeping entity is never drawn where it is moved (the scheduler skips its model and
  animation update: run 20261127-114906 placed sleeping riders every tick and her truck looked empty), and awake with its mover
  on a rider walks off its seat between placements (run 20261127-113528: seat error 0.9 m). Woken with the mover off, run
  20261127-120510: riders drawn in her truck, seat error mean 0.007 m, max 0.27 m. The shown line ends `its mover <class> off` (or
  `NOT off: <reason>`: byte checks, no mover, the mover's entity is another, not a Mover, a fault). At the give-back
  (`SeatShowMirror`) the mover is switched on again; a shown mirror whose reason changes is hidden and asleep again
  (`SeatReHide`; the game's Sleep switches the mover off, its Wake on), its slot freed; it stays at its last seat place. A
  mirror the game itself had asleep is left so (its mover never switched). The down hold never places a mirror, so a shown one
  is hidden and asleep again there too (`SeatHoldReHide`: in DownKeep, and in the lease's hold / hide once its verdict has left
  `seated`); the usual rules give it back afterwards.
  (Run 20261127-104042's shove as woken riders pulled away came from their bodies, now on layer 0x7F above.)
* The verdict end (T1's `SeatShowMirror`: release, forget_taken, reset, a fault, off, the lease's keep) also ends the seat
  episode. A mirror placed at a seat is first moved out of her truck (`SeatMoveOut`): teleported beside it, 3 m to the side of
  its seat (y within 2 m, the truck's origin height), upright, heading as the truck; the truck is hers now when the mirror is
  within its box, else where it was at the last placement. Then the capsule comes back once the mirror stands clear of the
  truck's box (`SeatClearOf`: |x| over 2.2 m, |y| over 4.5 m or |z| over 4 m in the truck's frame; the truck now, else where it
  was), at most 10 s later, while GuestTick runs (Capsule::Enable, only if the same component still has a count above 0); at
  once on off, reset or a fault; a world change forgets them untouched.
* An OWN take (`GuestTake`) of a mirror that is seated here is refused as `hidden` (its camp's takes skip it 15 s): its seat
  state, hidden bits and capsule end with its verdict first. `TakeMirrorOut` ends a seat episode as a safety net.

Meters (guest, every line starts `[truckv3] v3 guest:` unless noted):
* Per mirror on each change (6 a seat episode, 300 a run): `mirror id=X seated in truck 0xT seat S (shown)` or
  `(hidden: <reason>)`, then `; its seat from the host's parent chain` or `... seat table`.
* Every 5 s: `seated N shown, N hidden (no pose slot), N hidden (no occupant record); seat error mean M max X m over K ticks;
  also hidden: N truck not followed, N no host pose, N no capsule out of the world, N seat sync off; N occupant records; shove
  alarms N`. The seat error is the mirror's place after the frame's physics against the seat's place on her truck now. A sample
  counts only after a placement at the previous GuestTick (not an earlier one), not the first shown tick, with no follower
  correction of that truck (a RequestTeleport: parked, stuck, angle, stopped) since 150 ms before that placement, and with the
  seat's move between the two within the truck's speed times the time plus 0.3 m (`SeatErrCounts`).
* `seat sanity: ... mean M max X m over K ticks ...`: the host's place of the shown MULE (its track at the render time) against
  her truck times its seat; includes the follower's error and the render delay, so it is a sanity check, not the gate.
* `truck 0xT shoved? placement error E m (P m the tick before) while N seated mirror(s) are shown in it`: the follower's error
  jumped (over 0.75 m and 0.4 m above the tick before) while seated mirrors are shown in it (a capsule left in the world).
* `[enemy] mirror id=X seated in V3 truck 0xT: shown at its seat in her truck (posed, pose slot k; collision off ...)`, the
  capsule's disable count, `hidden and asleep again (...)`, `mirror id=X: moved out of her truck 0xT (...), 3.0 m to its
  left|right side (x y z)`, `its capsule ... back in the world (clear of her truck|<off reason>|still within her truck's box after
  10 s: back all the same)`.
* Host: `[truckv3] v3 host: truck 0xT occupants (STO1 #n): MULE 0x.. seat S (parent chain|seat table) local (x, y, z) yaw ..`
  on a set change (80 a run).

Gate (`two-games-truck-v3-seated`, T1's place and steps): the hellos with `features 0x3`, the STO1 lines on both games, a
mirror `seated in truck .. (shown)`, a 5 s line with >= 1 shown and a seat error max <= 0.3 m, the seats status lines, the
screenshots of the truck on both screens; no `shoved?` line, no capsule `NOT restored`, `could not be taken out` or `after 10 s`
line, T1's no-lines.

Open risks: whether Capsule::Disable alone takes the seated MULE's collision out of the world (the shove meter watches it);
whether `kVtSet` with the full 3D rotation holds the MULE in place in the moving truck; the seat error at speed; seat 3's place
in the seat table is inferred (mirrored from seats 1 and 4); a mirror's first line can be `hidden: no occupant record` before
the host's first STO1 arrives; the sanity line mixes the follower's error with the render delay; whether the way out (3 m
beside the truck at its origin height) lands on walkable ground everywhere, and whether a MULE given back with its capsule out of
the world for a tick or two stays on the ground.

* Host pose slots (first run 20261127-102332: all five seated mirrors stayed hidden as "no host pose": the 6 capture slots
  went to idle MULEs nearer to her): a MULE in the newest occupant list of a truck whose STO1 goes to the guest
  (`truckv3::SeatHostOccupant`) is ranked ahead of every other candidate (`erules::PoseCand::seated`, a 1000 m lead in the
  score). The capture period still follows the real distance. A full truck can take five of the six slots while it is
  near her; the idle MULEs it pushes out keep their own idle. The second run (20261127-102836) was still "no host pose":
  the truck is sent from 145 m, past the 120 m pose radius, so a seated occupant uses `erules::kPoseSeatedRadiusM`
  (270 m, the mirrors' own 250 m + 20) instead.

## 15. Round 27: rebuild - M1 probe (`enemy_l1`, hidden runs only)

**Why.** Round 27 rebuilds enemy sync from the ground up. Its plan rests on one question: can the host's own MULEs be made to
see her partner body as a player, so that they notice her, turn to her, walk to her, aim at her and shoot at her with the game's
own AI? If they can, the rest of the design only routes things (who owns which enemy, whose hits count); if not, it needs the
fallbacks. M1 is a probe that answers this, with no gameplay change and no new `session.ini` key.

**The lever (L1).** Our Sam is seen by the AI through a visual stimulus: a small record in the AI manager's visual pool that
points at his AI agent and carries his place, his visibility multiplier (+0xA4) and his player id (+0x88). Her partner body has
an agent but no such record, so the sensors never look at her. L1 makes one for her body's agent with our Sam's own resource
(read from the game's own getter, `0x141DDE990(Sam + 0x58) + 0x3B0`, checked to be an `AIVisualStimulusResource`), writes the
local player's id into it and, every tick, her place (her body plus the offset our Sam's own record has from him), her velocity,
the multiplier (1.0, or op 2's) and our Sam's +0xA0 / +0xB0.

**Safety.** The record points at her body's agent, which goes away with her body. It is made only for the live real body the
partner owns (never the hologram, a debug or self-view body) whose agent has a class name. Every path of the mod's that removes
her body calls the probe first (player sync's remove and its forget of a dead entity, enemy sync's stop, the mod's emergency
stop): the record's multiplier is set to 0, its player id to "no actor" (0x1FFFFF: the classifier rejects it before the cone ever
reads the agent) and its off byte to 1, and then its agent is cleared by a compare-exchange. Its thread-safe copies (rebuilt every
frame) get only the multiplier and the "no actor" id: their agent is never written, since a sensor reads it twice (0x14251D40D,
0x14251D45A) and a null or foreign agent crashes it (0x142380C70). Two ticks later the record is removed under the visual pool's
lock (pool + 0x1A020), only while it is still in the same manager's live list parked as ours (no agent, Sam's resource, "no
actor"); else it is left to the game, and a remove that does nothing leaves it parked. Every tick re-checks it in the live list as
ours, under that lock, before writing. The tick releases by itself when her body changes or stops being the partner's live real
body, our Sam sleeps, a load or setup starts or the manager changes; the frames after an emergency stop remove the parked record.
A create or remove that faults stops every later create and remove. Residual: a destroy by the game itself is seen (the real
body's poll) only after the entity is gone, so that release comes after the free.

**The probe ops** (`action enemy_l1 <op>`, docs/debug-actions.md): 0 byte checks and reads; 1 her record off / on; 2 force her
multiplier; 3 a 4 Hz watch of one MULE; 4 an arm starts; 5 her own record standing / crouched (the guest); 6 re-calm a camp; 7 a
melee sphere query at her chest; 8 the arm's result line; 9 stop and the decision. Three read-only detours count, per arm, what
the AI did with her record against our Sam's: the classifier's verdict, the sensor results it appended and whether the watched
MULE's type-1 (player visual) results start with hers. They only count (atomics; no allocation, no log, no game call), each is
byte-checked and stays off on a mismatch.

**The run** (`two-games-enemy-l1-probe`, cp 04004 near Lake Knot; the host owns every enemy; every arm starts calm, our Sam 150 m
behind the MULE unless the arm needs him): F her crouch (does crouching lower her own multiplier?), A control (no record; her 25 m
in front of gun MULE 0202B), B L1 on 0202B (her 25 m in front; the guest watches her frozen copy too: U21), C L1 on melee MULE
02029 (her 6 m in front; two attack sphere queries made from its entity with attack 0x157, not its own melee), D the switch on
0202B (her alone 6 s, so she is its target first; our Sam 15 m in front 40 deg off its facing, `enemy_look -10`; she hides; he
goes back 150 m and she shows again; a switch whose phase did not start on the other target is n/a, -2), G her hit on calm MULE 0202C with no record (does it turn to her, where does its last-known entry and its CP's
alert place go).

**Reading the results.** `py -3 tools\testenv\enemy-target.py <run folder>` prints one row per arm and the decision:

| Decision | Meaning | Next |
|---|---|---|
| P-full | C noticed her within 4 s, turned to her within 4 s more and walked to her; B aimed at her (>= 70 %), fired and >= 60 % of its rounds passed within 1.5 m of her chest; D switched to our Sam and back within 3 s each; nothing pulled toward our Sam | M2 with no redirects |
| P-aim | noticed and aimed at her, but something still pulled toward our Sam (turned or walked to him, the PlayerInfo daemon at him) or the rounds missed | M3 redirects |
| P-nofire | as P-aim, but B never fired | M3 with the shoot redirect |
| P-notice | noticed (a PlayerVisual entry at her place) but did not aim at her | the full M3 set |
| FAIL | no PlayerVisual entry at her place in B and in C | run 2 (L2 / FV) |
| undecided | B or C invalid, B without the goal reads, or only C noticed her | re-run M1 |

Also: melee (C's queries reached her body: hit path A, else B), crouch (F: lower multiplier crouched), G (whom the MULE turned to),
U21 (her frozen copy holds a PlayerVisual entry at her). A round is attributed on its own line (the shot record's origin and
velocity, the newest 16 per shooter: `rays=`), else by the line from the MULE's chest toward the aim goal's point (or along its
facing). An arm is invalid (`valid=0`) when its re-calm timed out, it saw her at its first sample or her record went away during
it (run 2: "saw her" means a PlayerVisual entry at her older than her stimulus; one the arm's own fresh stimulus made is a notice,
and the notice is the first entry at her younger than 0.5 s, so a stale entry never counts); an invalid B or C, B without the goal reads or B never noticing her make the decision "undecided". Not run in M1: H2 (the
host unseeable), H7 (our Sam 400 m away) and real cover. L2 and FV (run 2 after a FAIL) are not built
yet; L1b is dropped.

**M1 results (round 27, run `20261126-120152-two-games-enemy-l1-probe`; decision P-aim).** All 36 byte checks passed in both
games. Perception works with L1: B (gun MULE 0202B, her 24 m in front, our Sam 150 m behind) noticed her after 9.1 s, held a
PlayerVisual entry at her in 23 of 23 samples and its aim goal pointed at her in 23 of 23; but it fired only 3 rounds (closest
11.0, 15.5 and 3.1 m from her chest), then stopped, and walked toward our Sam 150 m away. So firing, turning and approach still
resolve "actor id 0" (the local player) to our Sam's real body: M3 needs the redirects (CanShoot's point, the turn / range /
weapon-point tasks, the approach) and the target pick. D (invalid: its re-calm timed out) showed that with both seen the MULE
turns to our Sam (at 3.1 s) and keeps shooting him: the older stimulus wins, as section 16's pick expects. F: her own +0xA4 reads
1.000 standing and 0.600 crouched, so SPV1 carries +0xA4. U21: the guest's frozen copies never perceive anyone (as expected).

Two corrections came out of the run. The agent gate: her agent's vtable differs from our Sam's and neither has a class name, so
"the agent has a class name" was wrong; the gate is now "the agent's vt+0x10 (called under SEH) returns her body", which is what
the sensor (0x142E4F657) walks without a null check. The re-calm: LastKnown entries outlive the alert, so "ready" means phase 0
and no PlayerVisual entry (LK stays 1); the camp's CP was not found for cp 04004.

The melee non-notice (C: 02029 never noticed her at 3 m; the classifier saw her record 943 times, no cone pass): `enemy_look -8 6`
had put her on top of a 3.4 m structure, so her point was about 40 deg above its eye; the cone's pitch test (DirectPitchAngle)
rejects that, and the structure was in the ray anyway. Nothing points at the melee MULE or at L1; the M3 gate's CH / CS / CL arms
check it on level ground (section 16.6).

## 16. Round 27: rebuild - partner stimulus, target pick and redirects (M2/M3/M4)

**What it is.** M2 and M3 of the round-27 design, built as production code in `enemy_target.cpp` (plus the shared stimulus
primitives in `enemy_stim_core.hpp`, the shared sense detours in `enemy_sense_hooks.cpp` and the pure rules in
`enemy_target_rules.hpp`, tested by `st_enemy_target_rules_tests`). "Her" is the partner body, "Sam" our own Sam. The partner
stimulus is made by the host only (the host owns the enemies; review S1); SPV1 is sent by both games. **M4 (round 27, the user:
"keep it on by default though if its functional"):** the keys default on with `enemy_hits` (16.1), the hidden-runs-only refusal
is replaced by the destroy guard (16.2), take first (pick bit 64) keeps a calm host camp calm until her take (16.7), the
line-of-sight ray uses the visual sense's own layer (16.8), and the defaults gate (16.9) runs the launcher's files with no key.
The default flip ships only once the probe run (16.6) and the defaults run (16.9) pass (16.9's "what the next runs must show").

### 16.1 Keys

| Key | Default | Meaning |
|---|---|---|
| `enemy_partner_stim` | 1 with `enemy_hits` (M4; else 0) | 1: the partner body carries a visual stimulus (lever L1, 16.2; the host only, with the destroy guard in) |
| `enemy_partner_vis` | 1 | its +0xA4 from the partner's SPV1 (0: always 1.0) |
| `enemy_partner_stim_radius` | 300 | only while a realized human enemy is within this many m of the partner body |
| `enemy_target_pick` | 71 with `enemy_hits` (M4: 1 + 2 + 4 + 64; else 0) | bits (0..127): 1 the sensor-result reorder (16.3), 2 MULE-only perceivers (H5), 4 the classifier flag fix (H2), 8 her hits force a visual (H3), 16 the line-of-sight keep (M3f, 16.3; needs 1), 32 her record from ours (M3f, 16.3; needs 1 and 16), 64 take first (M4, 16.7; needs `enemy_owner` and the classifier hook) |
| `enemy_target_redirect` | 35 with `enemy_hits` (M4: 1 + 2 + 32; else 0) | bits: 1 CanShoot's point, 2 turn / range check, 4 approach, 16 the vehicle chase, 32 the shoot actor (16.4); 8 (the PlayerInfo shadow) is deferred; 64 (the melee face, section 20) is ignored here and set only by `enemy_melee_face=1` |
| `enemy_target_fresh_ms` | 1500 | how long a sighting counts (500..3000) |

**The derive rule (M4; `cfgval::TargetDefaults`, after `EnemyDefaults`).** A key the ini does not set (`enemy_partner_stim_set`,
`enemy_target_pick_set`, `enemy_target_redirect_set` false) takes its default from `enemy_hits` (itself on with `enemy_sync`):
on, 1 / 71 / 35; off, 0 / 0 / 0. A key the ini sets always wins, 0 included (`enemy_target_pick` 0..127; 128 and over is refused
and keeps the default). The launcher writes no `enemy_*` key (core_model.cpp), so Local test and Host / Join get the defaults. The
`[config]` line says which: `[config] enemy_partner_stim=1 (default: on with enemy_hits) enemy_partner_vis=1
enemy_partner_stim_radius=300 enemy_target_pick=71 (default: on with enemy_hits) enemy_target_redirect=35 (default: on with
enemy_hits) enemy_target_fresh_ms=1500` (per key: nothing when the ini set it, ` (default: off)` when `enemy_hits` is off). Bits 8,
16 and 32 stay out of the default: 8 has never run, and 16 / 32 are unproven until the fixed ray (16.8) passes in the probe run.
If TO (16.9) fails, the default pick is 7 and take first stays opt-in (the release decision goes to the user).

### 16.2 The partner stimulus (M2)

The M1 probe's proven code, shared through `enemy_stim_core.hpp`: the create (0x1425249A0) with our Sam's own
`AIVisualStimulusResource` and the local player's id (the registry's vt+0x40), the C1 two-step release, the pool lock, the
ownership signatures and the emergency stop. It is made only while: the key is on (and not forced off by `enemy_tgt 1 0`); this
game is the host; the destroy guard is in (below; M4, in place of "a hidden run is on"); a link is up; the partner body is the live real body the partner owns (never
the hologram); its agent's vt+0x10 returns that body; our Sam is awake and his resource reads; no load or setup; the partner is not
down (enemy sync's peer-down, or her SPV1 down flag); a fresh SPV1 frame from her (under 1 s); no cutscene in either game; and a
realized human enemy is within the radius (checked every 0.5 s). Every tick, under the pool lock and only while it is still in
the live list as ours, it writes the place (the body plus the offset our Sam's own record has from him), the velocity (a finite
difference, zeroed after a jump over 2 m, at most 12 m/s), +0xA4 (her SPV1 visibility, 1.0 when stale, or `enemy_tgt 2`'s),
+0xA0 / +0xB0 (hers from SPV1, else our Sam's) and the player id at +0x88.

**The destroy guard (M4; in place of M2's "hidden runs only", review S1).** The real body can be destroyed by the game before
`etarget::ReleaseBeforeFree` runs (real_body calls it after the game freed the body on one path): a stimulus whose agent is freed
would be walked by the sensor. Three layers close that gap:
- **G1, the RemoveEntityNow hook** (`entity_remove_hook.{hpp,cpp}`, `st::rmhook`). World::RemoveEntityNow (0x14237B390; rcx the
  world, rdx the entity) is the game's own removal: it marks the entity (+0x88 bit 31, the `lock or` at 0x14237B3C4) and appends
  it to the destroy list (0x14237B7AB), which frees it later. The detour runs before either, so a watched entity is seen before it
  can be freed. Six byte checks, all needed (`Ready`): its prologue, the bit-31 mark, its two callers' rel32 calls (0x14237AF33,
  0x142379FBA), the destroy list's append, and the child loop's world global (0x14237B634 -> [0x147BC4E70], op 13's world; the
  world vtable's +0x20 being 0x143587110 is op 13's own check, not counted). Installed once, on the host with
  `enemy_partner_stim` on, after the target byte checks: `[enemy] tgt destroy guard: RemoveEntityNow hook <on | off (byte checks:
  <name>) | off (MinHook <status>)> (byte checks n/6)`; a failed check also logs `[enemy] tgt destroy guard byte check FAILED:
  <name>`. Two watch slots: `kWatchBody` (real_body's partner entity: its PollSlot drops the slot without touching the entity,
  `[real] the real body entity 0x.. is being removed by the game (seen before the free): its slot dropped, the entity not touched`,
  releases the stimulus and tears the body down; `LiveEntity` returns null once it is marked) and `kWatchStim` (the stimulus'
  body: `etarget::GameRemoving`). The detour runs on any thread, possibly under the world's lock: atomics, a TEB read and
  `GameRemoving` only (no lock, no allocation, no logging, no ReadProcessMemory).
- `GameRemoving(e)` (lock-free, SEH reads and writes): when `e` is the stimulus' body it clears the agent the detours compare
  (`g_p_agent`), marks the body gone (thread id, simulated or not), sets the dead agent (G2), and writes the stimulus and each of
  its thread-safe copies invisible (`enemy_stim_core::Step1Any`: +0xA4 the visibility 0, +0x88 no actor, +0x84 1, the agent CAS'd to 0
  on the stimulus, the copies matched by agent and resource). The game thread's next tick parks the stimulus (`[enemy] pstim the game is
  removing the partner body 0x.. (seen before the free; thread n (the game thread | another thread)[, simulated (op 12)]):
  parked (agent cleared, copies n, faults n); removed on a later tick`) and removes it as a release does (`[enemy] pstim removed
  (..)`); Release, RemoveNow and StimTick park first when the mark is set, so a removal while a release runs never forgets (leaks)
  the stimulus. (Review) A park writes step 1 itself on the game thread, under the pool lock (`ParkStep1`, idempotent with
  Step1Any: +0x10 by a compare-exchange), since a GameRemoving in flight may load the stimulus after the Unpublish and skip its
  Step1Any; so does RemoveNow's "the destroy guard is writing it" park. A check that finds the stimulus "not ours" any more
  (Release, RemoveNow, StimWrite) parks it instead of forgetting it when the mark names its body (a GameRemoving cleared +0x10
  between the gone test and the check), and Step2, finding the record still live and ours, writes step 1 and parks it again
  (`pstim release: still live at the remove; step 1 again, removed on a later tick`). While the mark stays (and while the body is
  `Removed`, its +0x88 flags say a removal, or the agent is the dead one), Make refuses: `pstim not made (the partner body is
  being removed by the game)`. The mark on another body clears once our stimulus no longer names it; on her CURRENT body (a G3
  trip or a late catch the game did not follow with a removal: her agent changed, bit 29 clear for a moment) it clears after 1 s
  once `erules::GoneMarkStale` holds: not a simulate, the stimulus removed, the hook did not see the body, its +0x88 flags read
  live, and the trip (when one set it) saw the vtable unchanged (`[enemy] pstim the gone mark on the partner body 0x.. cleared:
  still live, no removal seen (flags 0x..); made again when ready`). Make's own checks still refuse a real removal.
- **The Dekker pair.** The tick's removes must not run while a `GameRemoving` on another thread is writing the stimulus:
  Unpublish's seq_cst store of the stimulus to 0 against GameRemoving's `g_gr_busy` increment followed by its seq_cst load of the
  stimulus. Step2 and RemoveNow wait for `g_gr_busy` 0 (`GrQuiet`, at most 4000 spins with YieldProcessor); still busy, the
  remove waits for a later tick (`pstim remove (<why>): the destroy guard is writing it; parked, removed on a later tick`).
  StimWrite checks the mark before its writes and again after a fence (Step1Any when it was set meanwhile). (Review) Make's
  watch-then-removed check against the detour's removed-then-watch match is a store-load pair too: `rmhook::Watch` stores the slot
  seq_cst (an xchg), `Removed` and Match load seq_cst, and Make fences between `Watch` and `Removed`, so a removal that begins
  during Make is seen by one side or the other.
- **G2, the dead agent.** The classifier detour (SenseClsRefuse) refuses every stimulus whose +0x10 is the dead agent, first,
  before any other test (`dead-refused` on the summary): a copy the game made before the clear never counts. Its lifetime: it stays
  while the stimulus body is published and clears 2 s after ClearBody (Step2 / Forget / the RemoveNow success path) once no
  stimulus has that agent.
- **G3, the worker guard** (`WorkerBodyOk`, every classifier call on the partner stimulus; SEH reads only): the body's +0x88 flags
  live (`erules::BodyFlagsLive`: bit 29 set, bits 30 / 31 clear), its vtable and agent as made, the agent's vtable as made. It
  catches a free that bypasses RemoveEntityNow (a world teardown) and a queued removal (bit 30) before the hook. On a failed check
  the first worker calls `GameRemoving` and every call refuses it; the tick logs `[enemy] pstim worker guard: the partner body
  failed its check (flags 0x.., vt ok|changed, agent ok|changed): refused and parked`.
`HardReason` refuses `pstim not made (the destroy guard is not in)` when the hook is not Ready, and `(the classifier guard is not
in)` when the classifier detour (G2 / G3) is not. The summary appends `; guard calls n (n/s) matched n dead-refused n trips n;
take-first n; cls n/s psr n/s` (the detour's calls and matches, G2's refusals, G3's trips, take first's refusals, the classifier's
and PSR's calls per second: the cpu number). Ops 12 and 13 (hidden runs) exercise it (16.9). The guest refuses with `pstim not made
(the guest (host only))`.

It is released at once when the body changes or goes, its agent or the AI manager changes, a load starts, the partner is down,
the key goes off, the link goes or our Sam sleeps; after 2 s when no enemy is within the radius, no fresh SPV1 arrives or a
cutscene runs. A failed create is retried after 5 s. Every body removal path calls `etarget::ReleaseBeforeFree` (as it does the
probe's); a fault in a create or remove stops every later one. Logs: `[enemy] pstim made #n (id 0x.., stim .., agent ..,
resource ..; nearest enemy .. m, radius ..)`, `[enemy] pstim release #n (<why>): ...`, `[enemy] pstim removed (..)`,
`[enemy] pstim forgotten (<why>; not removed)`, `[enemy] pstim not made (<why>)` (once per reason, again after 30 s), and every
10 s `[enemy] pstim: on, vis .. (SPV1 age .. ms), made n removed n forgotten n faults n` with `[enemy] spv1 sent n recv n stale n
bad n; aim ours .. m, hers .. m (SPV1|default); our down 0|1`.

**SPV1** (32 bytes, link combat frame kind 4, `enemy_wire.hpp`): 10 Hz in both roles while `enemy_partner_stim` is on. It
carries the sender's own Sam record's +0xA4 / +0xA0 / +0xB0, the weapon byte (+0x3F9 of the entity; informational), health 0xFF
(unknown), its **player object's** +0x2B0 flags word and aim height, a u16 ride id (0), and flags (down, cutscene; crouch is not
read and is sent 0: +0xA4 already drops to 0.6 crouched). The down flag is the sender's own latch of the game's stop gates
(`erules::DownLatch` over `DownOfState`, as enemy sync latches it) or enemy sync's own code (review S3), so it is right whether
enemy sync runs or not. A frame is fresh for 1 s; older than that the partner stimulus uses 1.0. Out-of-order frames count as
stale, undecodable ones as bad; after 1 s without a fresh one any frame is taken (a restarted partner's seq starts again).

**The player object (review).** The classifier's flags word and CanShoot's point for actor id 0 are not the entity's: they belong
to the player object, found through [0x147BC7568] (+0x40 the players, +0x38 their count; `0x1423C60B0` picks one by +0x88; a
player's +0x70 is its entity, as `GetLocalDSPlayerEntity` 0x142757A30 reads it). Its +0x2B0 is the info block (0x14283EC70 adds
0x2B0), whose first word is the flags the classifier tests (bits 11 / 31) and whose +0x198 is the point CanShoot returns for id 0
(0x142EC6C77). The M2 build read the entity's +0x2B0 (a constant 0xF0 in M1's logs). `PlayerOf(entity)` walks the players for the
one whose +0x70 is our Sam (byte-checked: the global's rip, the list and count offsets, +0x70, the 0x2B0 add, the +0x198 read).
SPV1's `aim_cm` is that point's height above our root (0.20..2.50 m, within 1 m across; 0 unknown).

### 16.3 The target pick (M3)

**The table.** 512 slots keyed by the MULE's knowledge object K (individual + 0x3AD8), with a second index keyed by the
individual and a third keyed by the entity (bit 32's carrier lookup). The game thread registers the MULE manager's members
(0x147BF09D8, byte-checked by a reader's rip at 0x1428B35F0) once a second (realized human enemies whose K belongs to their
agent). No goal is cached (run 2): the goal-backed redirects look theirs up in each call (16.4). Workers only read it, and a slot not listed by a pass within 1.5 s is refused by the redirects (review S2). A load or
setup, another AI manager or another MULE manager clears the whole table with every live bit off first (`[enemy] tgt table
cleared (<why>)`); the bits come back only after a registration pass outside a load. No allocation in the tick: the actor walk and
the member list use fixed arrays (review S11).

**The reorder** (pick bit 1): ProcessSensorResults (K vt+0x38, 0x142E8DAF0) is detoured. Before the original runs, the type-1
(player visual) bucket's records are attributed: a record whose stimulus agent is the partner stimulus' agent is hers; any other
is ours (only the local player and his vehicle classify as type 1; review L8). `erules::TargetPick` then decides per MULE, in
this order: a hit by one of them (fresh) -> that one; the current one still seen -> kept (sticky); only one seen -> that one;
both seen and no current one -> the hit, else the nearer, else our Sam (the default); neither seen -> the current one is kept
until it goes stale (`fresh_ms`). `PlanBucket` then swaps her (or our Sam's) record to the front, or sets the bucket's count to 0
when neither may be picked. The pick is kept per slot. Changes are logged at 4 Hz (`[enemy] tgt id=XXXXX -> her|Sam (only
visible | sticky | hit by | nearer | kept | forced | place)`): a change back within one 250 ms sample and a change to none are not
logged, so the workers also count every her -> Sam change per slot (`flips`, logged by `enemy_tgt 7` and at an arm's end, review
L4) and the longest gap between two of her records in the bucket (`gap max`, review L5). `enemy_tgt 4` resets both and the pick.
Run 3: the logged rule is the rule that made the change (`chg_rule`, stored by the worker with the change itself, the pick then
published with release order), not the slot's rule at the 250 ms sample: run 2's TB `-> Sam (sticky)` was the rule of the tick
after the change (`sticky` keeps a pick, it cannot make one). `erules` test: a change by `only visible` then a sticky tick logs
`only visible`.

**H5** (pick bit 2): the classifier (0x142E5FA40) refuses her stimulus for every perceiver that is not a MULE member (the BT
gazers, the dogs, the terrorists and Demens too, by design: critique H5): the original is not called and the result is 0. Applied
only after a MULE walk in which at least one member id resolved to a MULE actor (a member is not an actor: its id sits at +0x20).
**H2** (pick bit 4): her SPV1 flags word rejected by the classifier's own test refuses her stimulus; and when the classifier
rejected it only because of our Sam's flags (the player object's +0x2B0 bits 11 / 31) and hers pass, the result is fixed to
"player visual" (type 1), but only when the classifier's result set (its third argument: +0 the bucket count, +8 the buckets)
has a type-1 bucket (review A2; else counted as `no type-1 bucket`). **H3** (pick bit 8): hits (ours from the OnHit detour, hers
from the HIT relay) are queued to the game thread (a 64-entry atomic ring); they feed the "hit by" rule, and with bit 8 her hit
writes her chest to K+0x6A0 and then 1 to K+0x736 (after checking K is still that MULE's: its vtable, its agent, its individual's
+0x3AD8), so the next ProcessSensorResults builds a player visual there (the game's own forced-visual path, byte-checked at
0x142E8E005 / 0x142E8E06B).

**By place.** Every 0.25 s the newest PlayerVisual entry (else the freshest LastKnown, within 3 m) of each registered MULE is
attributed to the nearer player body. With the reorder hook in this only counts disagreements (`mismatch`); with the reorder off
but a redirect on, it is the pick itself (rule `place`). Run 3: the first disagreement per MULE per arm is logged once:
`[enemy] tgt mismatch id=XXXXX: pick her|Sam|none, place says her|Sam|none (entry type 1|85 age a s)` (1 PlayerVisual, 85
PlayerLastKnown; the entry the place went by).

**The line of sight (pick bit 16, M3f, after run 20261126-175849).** Run 175849's TB MULE fired 30 of 30 rounds at her in TA, but
in TB her record had left its PlayerVisual bucket about 9.7 s before our Sam stepped out: phase 0 was never "both visible", and
`only visible` switched it to Sam the moment he was in view (17 rounds at Sam in phase 0). So the game thread estimates the line
of sight itself. `SightTick` (the tick, after the MULE poses are read) runs at 10 Hz, at most 4 rays a tick (round robin), only
for slots whose current pick is her: a ray (`ecombat::WorldRay`, the probes' raycast under SEH; -1 a fault, -2 no world, -3 the
raycast's byte checks or the probes off) from the MULE's eye (its root + 1.6 m) to her chest (`ReadPartner`, her SPV1 aim height),
trimmed 0.6 m at the MULE's end and 0.5 m at hers (so her own body does not block it, while close cover still does).
`erules::SightVerdict` grades it, in this order: `no_data` (no read, or NaN), `out_range` (over 60 m), `out_cone` (bearing over 60
deg off its facing), `out_pitch` (over 40 deg), `low_vis` (her visibility under 0.05), then the ray: `clear` (no hit), `blocked`
(a hit) or `ray_error`. A `clear` verdict at most 500 ms old counts as "her seen" in `TargetPick` (`est_p`), for at most 30 s after
her last bucket record (`est_max_ms`): it only **keeps** her (rule `sticky (line of sight)`, `rSeenEst`), it never picks her, and
a hit by our Sam still switches. Bit 16 is live only with bit 1 live and the raycast's **self-test** passed: a down ray from our
Sam's chest must hit within 0.75 m of his root (else a second one 1 m to his side within 1.5 m); failed, bit 16 stays off for the
run. (M3f review) The self-test never runs during a load or setup or before the first registration pass (`TickBody`'s `loading`,
`g_table_ok`); a miss, no physics world (-2), an odd return (-4) or a hit out of tolerance is tried again 500 ms later, up to 10
attempts, before it fails; it fails at once only on -3 (the raycast's byte checks failed or the probes are off). A ray fault
turns bits 16 and 32 off for the run: any `WorldRay` fault (SightTick's, the self-test's or PLACE's ground and line-of-sight
probes) latches the probes off (`ProbeFault("M3f world ray")`: every later `WorldRay` returns -3, the faulting raycast is never
entered again), and the M3 callers also go through `SightFault` (`g_los_state` 3; PLACE then probes nothing).

**Her record from ours (pick bit 32, M3f; needs 1 and 16).** With her kept by the line of sight, her record not in the bucket and
ours in it, `PlanBucket` (`aSynthPartner`) rewrites record 0 (our Sam's) into hers before the original runs, so the MULE's sensed
target stays her and the shoot job takes its actor branch with id 0, which redirect bit 32 turns into her chest. `SynthOne`
first checks the partner stimulus (`PartnerStim`, and not our Sam's), reads our Sam and her chest, the distance (finite, 0..200
m) and re-reads record +0 (still ours), then writes +0x20 (the distance, a float) and +0 (her stimulus); any check failing counts
`skip`, a write fault stops the layer as any worker fault does. When `SynthOne` refuses (or `PlanBucket` cannot synth), the
bucket is suppressed (count 0) as bit 16 alone would (`Plan::fallback0`, M3f review), so a refused synth never hands the
original our Sam's record.

The record is not read only at +0 and +0x20 (M3f review, ds.exe). ProcessSensorResults' type-1 case (0x142E8DD50) calls
0x142E96720 with the record, which calls the entry builder 0x142E9FF30: the actor id from `[rec]+0x88` (entry +0x68), the
position from `[rec]+0x48` (or rec+8 with no stimulus; entry +0x20..0x37), rec+0x20 (entry +0x38), rec+0x24 (+0x3C), the 16
bytes at rec+0x30 (+0x50; +0x50 / +0x54 against the matched earlier entry's, through 0x141946B20, divided by the time step, give
the rate at +0x60) and rec+0x28 (+0x64). The visual sense's writer (the perception loop in 0x142E4F220, the record built on its
stack at 0x142E4F7A2..0x142E4F7E0, then 0x142E59860) fills them: +0 the stimulus, +8..0x1F zero, +0x20 the eye-to-stimulus
distance, +0x24 `c / (f x q)`, +0x28 `f` (f: 0x142E699C0's per-stimulus factor, a locked table lookup, the threshold test's
term; q: the perception query's 0x14251D2E0 output; c a constant, xmm9), +0x30..0x3F **the stimulus's +0x90 (its velocity, f32[4])**. So
`SynthOne` now also writes +0x30..0x3F from her stimulus's +0x90 (read, finite, at most 50 m/s, before any write), so the
entry's rate term follows her motion; +0x24 and +0x28 stay our Sam's (`f` needs a game call under a lock, not allowed on the
worker). The SIGHT line logs the last synth's values (`rec +0x24 a +0x28 b vel Sam (x, y) her (x, y)`) so a run shows whether
they mattered.

Lines (M3f; the host):
- `[enemy] tgt pick 16 (line of sight): on|off (<why>)` and `[enemy] tgt pick 32 (her record from ours): on|off (<why>)` on each
  change (16: `the self-test passed, bit 1 live`, `not in the key`, `bit 1 not live`, `waiting for the raycast's self-test`, `the
  raycast's self-test failed`, `a ray fault`; 32, logged only with 32 in the key: `bit 16 live`, `bit 16 not live`)
- `[enemy] tgt los self-test: ok (hit d m below the chest; attempt n)`, each retry `[enemy] tgt los self-test: attempt n of 10
  missed (r/r2, hit z z vs root z); trying again`, or `[enemy] tgt los self-test: failed (r/r2, hit z z vs root z; n attempts)
  -- the raycast misses the ground|the raycast is unchecked or the probes are off; pick 16 off`; `[enemy] tgt FAULT los ray
  (SEH) -- pick 16/32 off`; `[probe] FAULT in M3f world ray: probes off for the run`
- `[enemy] tgt los id=XXXXX her <verdict> (h m, bearing b, pitch p, vis v; hit at a of l m)` on each change of the verdict, at
  most 60 per slot per arm (`hit at -1.0`: no hit; a hit near `l` is her own body)
- op 7 and op 8, after the shoot line: `[enemy] tgt id=XXXXX sight: los clear n blocked n out n low_vis n; keeps n synth n skip
  n; her bucket last s s (gap lead a tail b ms)[; rec +0x24 a +0x28 b vel Sam (x, y) her (x, y)]`: the arm's verdict counts,
  the worker's keeps (rule `rSeenEst`), synths and skips, her last bucket record's time into the arm (`-` none), the arm's
  start to her first record (lead) and her last record to now (tail); with a synth, the last one's record +0x24 / +0x28 (kept:
  our Sam's) and its +0x30 velocity before (Sam's) and after (hers)
- the summary's tail `; sight keeps n synth n skip n rays n; onhit_odd n` (totals)
- the probe's watch line (the host): `; sight bucket a s los v b s` (her bucket record's age, the verdict and its age; `-` none)

### 16.4 The redirects (M3)

Each is a MinHook detour, byte-checked (prologue, vtable slot, the RTTI or symbol it reads); a mismatch turns that bit off and
logs `[enemy] tgt redirect <bit> (<name>): off (byte checks)`. They act only when our partner stimulus is live, the individual is
registered (within 1.5 s) and still holds the same K, its pick is her, and her record (a seqlock, written once per tick after the
stimulus tick, valid only while the stimulus is live; review S6) is under 500 ms old. "Her feet" is her body's root; "her chest"
is the root plus her own aim height from SPV1 (her player object's info +0x198 above her root, used when fresh and 0.30..2.20 m;
review A3), else 1.30 m.

* **1, CanShoot's point** (0x142EC6C30; daemon, actor id, out point): for actor id 0 (the local player) it writes her chest to
  the out point and returns 1 without calling the original, so the line-of-fire test and the burst aim at her.
* **2a, the turn task** (vtable 0x143E1B228: Start 0x142F088A0, Update 0x142F0E540): after the original, for mode 2 (an actor)
  and actor id 0, her chest goes to the task's resolved place (+0x20) and to the aim goal's target (+0x28; its +0x5C
  cleared). A Start that returned 1 (already facing our Sam) returns 0 so the Update keeps turning. The Update adds the task's
  +0x50 offset (rotated) to the place when it is not zero; those calls are counted (`2a (offset n)`, review L10), not changed.
* **2b, the range check** (vtable 0x143E1B168, Start 0x142F06270): for actor id 0 and the symbols at [0x147BFB918] /
  [0x147BFB920] it returns the game's own compare with her feet and the MULE's own place (its entity root, refreshed at 10 Hz;
  the game uses its component's vt+0x28), without calling the original. The verified disassembly differs from the research
  text: [0x147BFB918] returns 2 (fail) when range^2 >= d^2 and [0x147BFB920] returns 2 when d^2 >= range^2 (`erules::RangeCheck`).
  The Exists symbol and every other id go to the original.
* **4, the approach** (the move task's Update 0x142F0F290; its goal type byte-checked by the rip at 0x142F0F577): a post-fixup is
  unsafe (steering and arrival already used our Sam in that call), so it uses the game's own place override: before the call,
  for actor id 0 with the actor flag and the override bit (request block + 0x4B8, bit 0x40) not set by the game, it saves the
  override place (+0x2F8, 24 bytes), writes her feet there and sets the bit with a locked OR; if the bit turned out set already
  (the game set it in between) it is not ours (`not ours`) and is left alone. After the call it clears only that bit (a locked
  AND) and restores the place only while it still holds hers (review S7).
* **16, the vehicle chase** (vtable 0x143E1B4C0: Start 0x142F09340, Update 0x142F0E770). The M3 build called this "2c, the
  weapon-point task"; the vtable's RTTI is `DSAIHTNPrimitiveTaskVehicleMove` and its goal (0x144C916E0) `AIBodyGoalDSVehicleMove`
  (review A1): a drive destination. It is its own bit now: after the original, when the vehicle-move goal has the actor
  flag (+0x68 bit 2) and actor id 0, her FEET go to its target (+0x38). No on-foot weapon-point task is known. Not in the gate.
* **32, the shoot actor** (round 27 run 2: the rounds at Sam came from here, not from CanShoot). The body shoot job (0x142EFF4B0)
  hands the shoot goal's actor id to its weapon carrier (vtable 0x143DC7B78; [carrier-8] is the entity) through SetTargetActor
  (vt+0xC0, 0x142BC0880, called at 0x142EFFA2B), then reads the muzzle's aim back with GetTargetPosition (vt+0xD0, 0x142BAECA0,
  at 0x142EFFA9F); for id 0 that is our Sam's live body. An entry detour on SetTargetActor acts only for the job's call (its
  return address 0x142EFFA41), the carrier's vtable, id 0 and a carrier whose entity is a registered MULE (`erules::ShootPlan`):
  it counts the call, and when bit 32 is live, the pick is her and her record is fresh it calls the carrier's own SetTargetPos
  (vt+0xB8, 0x142BC0760) with her chest instead of the original. A post-hook on GetTargetPosition (the job's call only, return
  0x142EFFAB0) records that point and the carrier's mode (+0xA0: 0 actor, 1 place, 2 none) per MULE in a seqlock; the game
  thread attributes each new point at 4 Hz to the nearer player body (1.5 m, else none). The hooks go in with bit 32 on, or in
  a hidden run (automation) while the pick or a redirect is wanted, so there the record and counts exist with bit 32 off too
  (TF0; `etarget::ShootStats`); never for players with bit 32 off (run 3 review). The install line names the reason: `tgt
  redirect 32 (shoot actor): on (bit 32 on)` or `on (bit 32 off: record only, a hidden run)`. Every site (both
  prologues, SetTargetPos's, the job's two call sites, the vtable slots) is byte-checked as group 32. Not built: a post-fix of
  the registry branch at 0x142F0DE70 (it only feeds the turn goal, which 2a already overwrites, and telling it apart needs a
  knowledge read).
* **32 on the MULE (run 3).** Run 2 counted 0 calls for every MULE: the MULE's carrier is not the plain NPC carrier. Static RE
  (dsre, [O]):
  * **DSMuleWeaponComponent.** Its constructor 0x142AEE400 calls the base constructor 0x142BA4EA0 and then stores the carrier
    vtable 0x143DBA800 at +0x50 (`lea rax` at 0x142AEE446, byte-checked by its rip): the carrier the job sees is the component
    + 0x50, and its slots are wrappers. Slot 0, 0x142AFB3F0, is an adjustor thunk (`sub rcx,0x50; jmp`). +0xB8 (SetTargetPos)
    0x142B1FE60 calls the base 0x142BC0760 unless the component's type (0x142BAE000, called with rcx - 0x50) is 0x36, when it
    does nothing (a place cannot be given to that kind). +0xC0 (SetTargetActor) 0x142B1FEA0: `add rcx,-0x50; call 0x142BAE000;
    cmp al,0x36; je` (the 0x36 branch, another weapon kind, not followed), then rcx back to the carrier and a tail `jmp` at
    0x142B1FED5 to the base 0x142BC0880: the return address is the job's (0x142EFFA41), so the entry detour on the base sees
    the call; only its carrier-vtable filter dropped it. +0xD0 (GetTargetPosition) 0x142AFB790 CALLS the base 0x142BAECA0 (at
    0x142AFB7B3, returning to 0x142AFB7B8), so the base's post-hook saw the wrapper's return address, not the job's. MULE
    slots +0x140 / +0x158 are 0x142AFE650 / 0x142AFCFE0.
  * **The plain NPC carrier** (0x143DC7B78): its +0x140 and +0x158 are both 0x141920DC0, `xor al,al; ret`. Those are the job's
    gates before the hooked calls, so on a plain NPC the hooked sites are dead code: the MULE is the only carrier that reaches
    them.
  * **GetTargetPosition, mode 0** (an actor): a fresh entry gives the actor's live place; an older one gives the place stored
    with it. The job's choice of an actor or a place goes through 0x142EA1CF0 [U]: not a plain line-of-sight test; it looks a
    component up through 0x1422B2A60 and filters a list by `[entry+0x20] == id`. The per-mode point counts settle what it means
    in practice from one run.
  * **The fix.** SetTargetActor's filter takes either carrier vtable (`erules::CarrierVtOk`); the MULE's GetTargetPosition
    wrapper gets its own detour (0x142AFB790, its return address the job's 0x142EFFAB0) recording the point as the base's
    post-hook does. The three hooks (base SetTargetActor, base GetTargetPosition, the MULE wrapper) go in all or none. Group 32's
    byte checks add: the MULE vtable's +0xB8 / +0xC0 / +0xD0 slots, its slot-0 thunk, the wrapper's type test and tail jump
    (0x142B1FEB4, 0x142B1FED5 -> 0x142BC0880), the GetTargetPosition wrapper's prologue, type test and base call (0x142AFB7A9,
    0x142AFB7B3 -> 0x142BAECA0, return 0x142AFB7B8) and the constructor's store.
  * **New counts.** A job call on a carrier with neither vtable is counted as `vt_other`, one on a MULE carrier whose entity has
    no slot as `noslot` (totals on the 5 s line: `; shoot32 vt_other n noslot n`); the first of each is logged once per run from
    the tick: `[enemy] tgt shoot 32: the job's carrier has vtable 0x.. (not the MULE's / the NPC's); not counted` and `[enemy] tgt
    shoot 32: carrier 0x.. entity 0x.. is not a registered MULE`. The recorded points are counted by the carrier's mode after
    them (`pt_actor`, `pt_place`, `pt_other`), reset with the arm.
  * **The type-0x36 branch (run 3 review).** On a component of type 0x36 the +0xC0 wrapper never reaches the base SetTargetActor
    (it writes +0x564 / +0x5C0 / +0x560 and returns) and the +0xD0 wrapper returns [carrier+0x5A0..] without the base call, so
    `calls`, `vt_other` and `noslot` all stay 0 while the wrapper's detour still records points (their mode, +0xA0, is stale
    there). The base GetTargetPosition detour sets a thread-local flag when its return address is the wrapper's (0x142AFB7B8);
    the wrapper's detour clears it before the call and, for the job's call, counts `t36` when it is still clear afterwards (per
    MULE, reset with the arm, and a run total).
* **The goals (2a, 4, 16)** are looked up fresh in each detour call with the game's own lookup (0x1425BD930, which the hooked
  task makes itself; SEH-guarded) and written only when the goal's vtable (read fault-free) is its type's byte-checked constant:
  AIBodyGoalDSTurn 0x143E19B00, AIBodyGoalDSVehicleMove 0x143E19728, AIBodyGoalDSWalk 0x143E196B0 (each vtable's slot 0 is its
  type getter, which returns the RTTI; `erules::CheckGoal`). A goal with another vtable is left alone and counted as
  `turn_goal_bad`.
* **8, the PlayerInfo shadow: deferred (not built).** The design's last resort for code that reads the local player's info
  directly; M1 showed no such reader that 1, 2 and 4 leave out, and a shadow is the riskiest of them. `enemy_target_redirect`
  bit 8 is ignored with one log line.

Every 5 s: `[enemy] tgt: engaging her n, Sam n; reorders n; suppress n; redirects 1:n 2a:n (offset n) 2b:n 4:n (not ours n)
veh:n; h5 n h2 n/n (no type-1 bucket n) forced n; registered n; faults n; mismatch n; table clears n; shoot 32: calls n
redirected n points n (at her n Sam n none n); soft onhit_bad n psr_rec_bad n turn_goal_bad n` (deltas since the last such
line; registered, faults, mismatch, table clears and the three soft counters are totals). Per MULE (`enemy_tgt 7` and an arm's
end): `[enemy] tgt id=XXXXX shoot: calls n redirected n points n (at her n Sam n none n); last her|Sam|none|- mode m age a s,
her d m, Sam d m; modes actor n place n other n; t36 n` (counts since its registration or its arm's start; `-`, mode -1 and age -1.0
when no point was recorded; run 3: `modes`, the points by the carrier's mode). The 5 s line ends `; shoot32 vt_other n noslot n;
t36 n` (run 3; totals).

**The arm tools (run 3).**

* **The geometry line** (`enemy_tgt 4 / 7 / 11`) ends `; sep s`: the angle at the MULE between her and our Sam (degrees,
  horizontal; -1 when either place is unread or within 1 mm of the MULE; `l1rules::SepDeg`). A TF arm with sep near 0 has her
  and our Sam on one line, which cannot tell a redirect from a miss.
* **`enemy_look -11 <m> [deg]`** (default 15 m, 25 deg, below 90): our Sam m from the last looked-at enemy, deg off its line to
  the partner body, on the side its facing is on, facing it, ground-snapped (`esync::PlaceLocalOffLine` mode 0; mode 1 is
  along its facing): `[enemy] look id=XXXXX dist d m (g deg off its line to her, on its facing's side; it stands at x, y, z):
  <teleport text>`.
* **`enemy_tgt 11 <id> <arm>`, the arm at geometry.** Run 2's arms started on a fixed wait, often before her body had walked to
  its place (geometry invalid). Op 11 returns at once (`tgt arm-at-geometry armed`); the tick polls every 50 ms: her geometry
  valid by the arm's rule and her horizontal distance within nominal -4 .. +2 m (TA 25, TF0 / TF1 22, TE / TX 16, CH 5, CL 6;
  TB the geometry alone; `l1rules::ArmHerOk`), else 2.5 s (`ArmStep`). Then TF0 / TF1 place our Sam 170 m away, 40 deg off the
  MULE's line to her (out of its view, apart from her), CS places it 5 m along the MULE's facing (CS judges our Sam, so her
  geometry is not waited for), the other arms leave it; op 4's start (`StartArm`: the geometry line, the resets, the start
  lines, the probe's watch) follows 150 ms after a placement (the ground snap), else at once. One line before it:
  `[enemy] tgt arm-at-geometry X id=XXXXX: her valid after n ms (horiz h m, bearing b); Sam <s>`, `... her not valid in 2500 ms
  (horiz h m, bearing b); started anyway; Sam <s>` or (CS) `... her not judged (a Sam arm; horiz h m, bearing b); Sam <s>`, s
  one of `placed 170 m 40 deg off her line`, `placed 5 m along its facing`, `not moved`, `not placed (<why>)`. One pending at a
  time: a new op 11, op 4 or op 8 cancels it (`[enemy] tgt arm-at-geometry X id=XXXXX: cancelled (<why>)`). Run 4: for CL, TF0,
  TF1 and TB op 11 places her itself (SCB1 PLACE, the margin rule, 6 s, then keep-in-view; 16.6).
* **The re-calm's CP rule** (`enemy_l1 6`). Run 2's calms all timed out on the CP: it rests at PreCaution (2) with nothing
  alerted and was back at 2 half a second into each calm. `l1rules::kCpBaseMax` = 2: the CP at 0..2 is quiet; the calm forces
  it only when it reads 3..5 (`CalmCpForce`), reads it back after a force and counts the forces. Start line: `the CP <at c
  (resting, not forced) | forced 0 (was c, now c) | at c (not 3..5, not forced) | unread (not forced) | not found | skipped (byte
  checks) | FAULT>`; the 500 ms line adds `members at 1-2 n (first XXXXX)` after `members at 3-5 n/m`; the end line reads `...;
  members at 3-5 n/m, cp c; CP forces n, PV age a` and on a timeout `; blocked by <phase p | members above 2 or unread n (at 3-5
  h, unread u) | cp c | knowledge unread | PV fresh (age a, d m) | quiet only q s>` (the first rule that was not quiet at the end;
  the members count is `members_up`, which also holds unread members and any above 5).
* **The probe's byte checks** (`[probe] L1 byte checks (n): ...`): a site whose bytes are a jump (E9, then MinHook's relay
  `FF 25`, at most three) into the mod's own image is the shared sense detour (enemy_target installs it first), not a changed
  game: its group prints `ok (shared)` and stays on. Any other mismatch still logs `[probe] L1 byte check FAILED: ...`.
* **`onhit_bad`'s first case** is logged once per run: `[enemy] tgt onhit_bad first: receiver XXXXX aref 0x.. att 0x.. vt 0x..
  node 0x..` (the attacker chain's ref, its object, its vtable (0 for our Sam's own), the DamageInfo's +0x40 node).

### 16.5 Threads and faults

The detours run on AI worker threads: no allocation, no logging, no game call but the original; SEH-guarded reads and writes
(the override byte by locked OR / AND), atomics and two seqlocks (her record; each MULE's own place). A worker fault is counted;
the next tick sees the count and stops the whole layer: `[enemy] tgt FAULT (<why>): the partner stimulus released, the table
cleared, the pick and every redirect off for this run`. The tick itself runs under SEH (the pool lock it held is left in the
handler, as many times as it was entered; review S8), and an exception there takes the same path. Enemy sync's own fault stop and
the mod's emergency stop also reach it (`etarget::Stop`, `EmergencyStop`, `AfterStop`). After a stop `enemy_tgt` ops 1..13 refuse
(review S10). The hooks stay in once installed; the effective bits drop to 0, so each detour only calls the original (bit 32's
aim-point record too: the stop paths and the table gate clear it with the pick and the redirect bits, and its two detours also
pass straight through once the module is off). The sense hooks are tried once per run (review S5).

M3f: the line-of-sight rays and the self-test run on the game thread (the tick, SEH-guarded), never in a detour; the worker only
reads the slot's verdict atomics (`los_v`, `los_ms`) and, with bit 32, writes the two record fields through the same guarded
writes after `SynthOne`'s checks (its counters are atomics). A ray fault logs `[enemy] tgt FAULT los ray (SEH) -- pick 16/32 off`
and turns the two bits off for the run, nothing else (the FAULT line still FAILs the gate's `faults` item).

**Soft counters** (run 2; counted, nothing stops): `onhit_bad`, an OnHit attacker chain with an object whose vtable is not in the
image (the hit is ignored; OnHit now returns at once unless the receiver, read fault-free with its vtable checked at each of up to
four parent levels, is a human enemy and, once the MULE walk ran, a MULE: `erules::AttackerVerdict`); `psr_rec_bad`, a sensor
record whose stimulus agent did not read (treated as ours); `turn_goal_bad`, a goal-backed redirect that found a goal of another
vtable. The mod links with `/MAP` (`winhttp.map` beside the dll) so a fault address can be placed.
M3f: `onhit_odd` (information only, not a soft counter): an attacker that is one of the game's objects whose +0x338 instance has a
vtable outside the image (a class whose +0x338 is not an instance pointer; run 175849's one `onhit_bad` was such a chain). The
hit is ignored as before; the first is logged once: `[enemy] tgt onhit odd first: att 0x.. vt 0x.. (<name> RTTI name) inst 0x..
inst_vt 0x..`.

### 16.6 The gate (`two-games-enemy-target`)

Host-owned enemies (`enemy_owner=0`), `enemy_partner_stim=1`, `enemy_target_pick=55` (M3f: 1, 2, 4, 16 and 32; run 175849
had 7), `enemy_target_redirect=39` (1, 2, 4 and
32; not 16), at cp 04004. Run 3's layout (round 27, after run 20261126-154530): the notice arms first, each on a MULE that has seen
no one since `dev_enemies 1` (TA on gun MULE 0202B, CL on melee MULE 02029, TE on gun MULE 0202C); then the engaged block on
0202B (TF0 after a calm, then TF1 and TB straight after it with her stimulus live throughout, so the MULE is already engaged and
firing); then CH and CS on 02029 and the control TX on 0202C. Calm numbering: TA #1, CL #2, TE #3, TF0 #4, CH #5, CS #6, TX #7
(TF1 and TB have none).

A calmed arm, in this order: the partner stimulus forced off (`enemy_tgt 1 0`), our Sam and her sent 150 m away (a PlayerVisual
entry where she stood would otherwise stay within 3 m of her, and the calm's ready rule could never hold), the camp re-calmed
(`enemy_l1 6 <id> 8`, an 8 s window, `waitlog 12`), our Sam 150 m behind it (`enemy_look -8 -150`), her placed along its facing
(run 3: `@guest enemy_look <id> <pre>`, 700 ms, `-8 <d>`; run 4: CL and TF0 only the pre-placement near it, op 11 places
her), the status (`enemy_tgt 0`: the next summary covers the arm only), then **op
11** (`enemy_tgt 11 <id> <code>`, below), which starts the arm from the tick, and only after the probe's `L1 arm X ... start` the
stimulus (`enemy_tgt 1 1`), so a PlayerVisual entry at her in the watch's first sample is contamination and never the arm's own
notice; then the watch (`wait`), `enemy_tgt 8` (the result line) and the status again. Arm codes: 1 TA, 2 TB, 3 TF0, 4 TF1, 5 TE,
6 TX, 7 CH, 8 CS, 9 CL.

**Op 11, the arm at geometry (run 3; hidden runs only, default-off like every `enemy_tgt` op).** Run 2 placed the players, waited
1.2 s and logged a pre-arm op 7; the MULE turned in between (TE: her bearing 41 at op 7, 46 at the start; TF0: Sam 61 then 68),
so the arm's own geometry line said `valid 0`. Op 11 returns at once (`tgt arm-at-geometry armed`); the tick polls every 50 ms
and starts the arm (op 4's body, `StartArm`: the labelled geometry line, the resets, `tgt arm X id=...: start (...)`, the probe's
watch) when her geometry is valid for the arm's rule and her distance is in its window (`l1rules::ArmNominal`: TA 25, TF 22, TE /
TX 16, CH 5, CL 6 m, window -4..+2 m; TB and CS have none), or after 2.5 s anyway. For TF0 / TF1 it first places our Sam 170 m
away 40 deg off the MULE's line to her, on its facing's side (`esync::PlaceLocalOffLine` mode 0); for CS 5 m along its facing
(mode 1, her not judged); the start follows 150 ms later (the ground snap). One line comes before the start lines: `[enemy] tgt
arm-at-geometry X id=...: her valid after N ms (horiz h m, bearing b); Sam <placed 170 m 40 deg off her line | placed 5 m along
its facing | not moved>`, or `her not valid in 2500 ms (...); started anyway; Sam ...`, or for CS `her not judged (a Sam arm;
...)`. A new op 11 or op 8 cancels a pending one (`... cancelled (why)`). TB's Sam step uses the same helper by hand:
`enemy_look -11 15 25` (our Sam 15 m from the MULE, 25 deg off its line to her, facing it).

**Op 11 places her (run 4, after run 20261126-170101; `l1rules::ArmPlaces`: CL, TF0, TF1, TB).** Run 170101's MULEs walked and
turned after the forced-CP calm, and the guest's `-8 <d>` placed her along its mirror's facing, which lags the host's: CL
started at bearing 127, TF0 at 104, TB at 113 (each after the 2.5 s), and TF1 was judged valid at 16 ms and read pitch 15.0
`valid 0` on the geometry line 150 ms later; TB never had a placement of its own. Now the host places her, from the MULE's own
pose: the tick (every 50 ms) keeps the MULE's yaw rate and velocity (`l1rules::MotionStep`, EMA 0.4 over 30-400 ms polls) and,
while her geometry fails the **margin rule** (`l1rules::GeomValidMargin`: melee |dz| <= 0.8, 2.5-7.5 m, bearing <= 40; gun
10.5-29.5 m, bearing <= 25, pitch <= 14; with the distance window of `ArmHerOk`), sends an SCB1 **PLACE** (type 11, 9.2;
`ecombat::SendPlace`, the reliable channel 6) with her point `PlacePoint`: the MULE's position and facing 0.35 s ahead (the yaw
lead clamped to 25 deg, the move to 1 m), the candidate's distance along it (`PlaceCandidate`, cycled on a ground miss: gun
n, n+1.5, n at +12 deg, n at -12 deg, n-2 with n = TF 22 / TB 20; melee 6, 4.5, 6 at +20 deg, 6 at -20 deg, 5; M3f adds five,
`kPlaceCandidates` 10: gun n-3, n at +20 deg, n at -20 deg, n+6 (TB; else n+2), n-4; melee n-2.5, n at +35 deg, n at -35 deg, n-2
at +35 deg, n-2 at -35 deg), facing the MULE. **M3f: the ground probe** (run 175849's CL: every PLACE put her on a ledge, dz 3.06
m, pitch 30, `valid 0`): before a PLACE the host probes all 10 candidates, a down ray from 30 m above the MULE to 10 m below at the
point (its dz to the MULE) and the line of sight from its eye to her chest there; `l1rules::PlaceChoose` takes, cycling from the
current candidate, the first good one (its margin rule holds at that dz: `ArmHerOk(GeomValidMargin)`) with the line of sight
clear, else the first good one, else the probed one with the smallest |dz|, else (no probe hit) the cycling one; a raised one
(melee |dz| > 0.8, gun pitch > 14) is skipped and counted. The PLACE still carries x / y only (the guest snaps her to its own
ground), so the probe only chooses the candidate.
The guest (`GuestPlace`) teleports her (`TeleportLocalPlayerFacing`, ground snap) only when it is the guest, a hidden run, the
same world (guids), a live mirror of that MULE within 40 m of the point and 700 ms after her last PLACE. The host judges her
again once her synced body is within 2 m of the point and settled 150 ms, else sends the PLACE again after 1.2 s; PLACEs are
at least 900 ms apart (the game allows one teleport per 500 ms per player; the guest's 700 ms, timed at its own drain, keeps 200 ms
for a frame hitch). A PLACE that has arrived waits for its settle and is never sent again. TF0 / TF1: our Sam is placed (170 m, 40 deg) once
her geometry holds and she is judged again after his 150 ms snap (failing, she is placed again; Sam again only when `sep` left
30..50, 900 ms after his last; at the limit inside that gap the arm starts with him where he is, his `Sam` text ending `; not
placed again at the limit (sep s deg, n ms after his last)`). At 6 s (TB 9 s since M3f; `ArmLimitMs`; the other arms keep 2.5 s and the strict
rule) the arm starts anyway; a re-judge after his snap that fails at the limit starts the arm as not valid.
After the start, CL, TF0 and TF1 keep her in view (`KeepViewOff`: gun bearing > 20 or over 30 m, melee bearing > 35 or over 8 m:
a PLACE at candidate 0, checked every 100 ms, 900 ms apart) until the slot picks her, the probe's watch notices her, 6 s, or op
4 / 8 / 11. The scenario's guest no longer places her with `-8 <d>` (only the pre-placement near the MULE, 700 ms before op
11), and its optional `?waitnew` steps are plain waits (a failed optional step fails the run): TF0 `wait 14000` after the
stimulus, TF1 `wait 12000` after its start, TB `wait 5000` before the Sam step; `waitlog 8` for the arm starts. Lines (the
host; the non-placed arms' lines are unchanged):
- `[enemy] tgt arm-at-geometry X id=XXXXX: first poll: her horiz h m bearing b dz z pitch p (valid | not valid: placing her | no
  MULE read)`
- `[enemy] tgt place #n id=XXXXX (X, op 11 | kept in view): sent d m +a deg (candidate c), lead +l deg (rate +r deg/s) m m, to
  (x, y); her before horiz h m bearing b dz z pitch p; ground dz <g>, chosen k of 10, skipped s raised` (M3f; `her before`: where
  she stood when it was decided; g `- (probe off)`, `- (probe no hit)` or `z (probe hit, los clear|blocked)`, the chosen point's;
  chosen -1: none probed, the cycling candidate), or `[enemy] tgt place id=XXXXX (X, tag): not sent (<why>)`; a fault in the probe:
  `[enemy] tgt place id=XXXXX: FAULT in the ground probe (SEH); placed without it` (or `in the line-of-sight probe`)
- `[enemy] tgt arm-at-geometry X id=XXXXX: her not valid after our Sam's placement (horiz h m, bearing b, dz z, pitch p); (placing
  her again | at the limit: started anyway)`
- the end line with the count: `her valid after N ms (horiz h m, bearing b; k places); Sam <s>` or `her not valid in 6000 ms
  (horiz h m, bearing b; k places); started anyway; Sam <s>`
- `[enemy] tgt arm X id=XXXXX: kept in view: n re-places (it picked her after N ms | its watch noticed her at N ms | 6000 ms,
  not picked | the arm ended (op 8) | op 4 | a new op 11)`
- the guest: `[enemy] place #n id=XXXXX (arm X): <teleport text>`, `... : refused: <teleport text>` or `... refused (<why>)`;
  the status line `[enemy] hits: PLACE (op 11, round 27 run 4) sent n; rx n placed n refused n`.
The gate parses `not valid in N ms` and prints per arm `op 11 PLACEs (run 4): sent n at the start, n kept in view[, n not sent
(why)]; kept in view ...; the guest placed n refused n` (printed, not gated).

* **TA** (notice, calm #1): her 25 m in front of 0202B, our Sam 150 m behind: noticed and turned to her, no round at Sam; when
  it fired, >= 60 % of the rounds within 1.5 m of her chest (`TA notice+turn (fire if any)`). A MULE out of a calm usually moves
  first (phase 5): TA fired 3, 0 and 0 rounds in runs 135429, 140736 and 154530, so the firing goal is gated in TF1 and TB.
* **CL** (notice, calm #2): her on level ground 6 m in front of 02029, along its facing: PASS when noticed <= 2 s after her
  stimulus was made (the watch's notice time less the time from the arm's start to the first `pstim made` line after it) with
  |dz| <= 1.0; INCONCLUSIVE when the stimulus came over 1 s late, the notice came before it, or (not noticed) her bearing is over
  45 deg (outside the melee cone); a missed or late notice in the cone FAILs.
* **TE** (notice, calm #3): her crouched (`@guest pad B 150`, 700 ms, the screenshot) 16 m in front of 0202C before op 11: her
  SPV1 visibility at the arm's start <= 0.7 and lower than TA's, and the classifier saw her; the notice timing is printed only.
  M4: TE no longer needs a calm (out of `CALM_NEEDED`): it counts when its geometry is valid and her stimulus was not lost; the
  calm and its timeout are printed (run 192344 would have passed: vis 0.60 against 1.00, `cls_her` 1261).
* **TF0** (0202B alerted since TA, calm #4, bit 32 off: `enemy_tgt 6 7`): her 22 m in front along its facing, op 11 places our
  Sam 170 m away 40 deg off its line to her (beyond its sight; a round at him passes about 14 m beside her, so the rays tell them
  apart). Since run 3 bit 32 counts the job's actor-branch points even with the bit off (the shoot line's `modes actor n place
  m other k`), so TF0 is a conditional check: no actor-branch point (`actor 0`) prints `TF0: place branch only (actor 0 place
  N): nothing to prove` and is no gate item; the actor branch taken and nothing redirected PASSes when the points or the rounds
  reached Sam (`Sam n` > 0 or `at_sam` > 0), else FAILs ("actor branch did not resolve to Sam"); anything redirected FAILs (bit
  32 was not off). **M4: TF0 is information only** (`TF0 without bit 32`, INFO: `without bit 32: at her n / Sam n / elsewhere n`
  and its shoot line): the "actor branch at Sam" premise was wrong (+0x198 is CanShoot's point, not his chest).
* **TF1** (no calm, her stimulus still live, so op 4's body keeps the pick): her placed again 22 m along its facing, the key
  (`enemy_tgt 6 -1`, bit 32 on), op 11 places Sam again. A round at Sam or the shoot point at Sam (`Sam n` > 0 or `last Sam`)
  FAILs; fewer than 3 rounds is INCONCLUSIVE; no actor-branch call (`calls` 0) is INCONCLUSIVE ("bit 32 not exercised", or "the
  type-0x36 branch" with `t36` > 0): TF0 with bit 32 off fired at her too, so rounds at her alone prove nothing (run 3 review);
  calls with nothing redirected FAIL; PASS needs `calls` > 0, `redirected` > 0, the point at her and >= 2/3 of the rounds at her.
* **TB** (no calm; M3f: straight after TA, so 0202B is engaged on her since TA, before CL, while it still has her in its bucket;
  before M3f it ran after TF1; the user's "one hides, the other visible"): op 11 with
  code 2 (Sam not moved, her placed 20 m in front by run 4's PLACE, gun margin 10.5-29.5 m). **M3f: op 11 waits until the MULE
  sees her** (`l1rules::ArmSeen`: her bucket record 0..1.5 s old, or the line of sight `clear` 0..0.5 s old), up to 3 s per
  candidate (M3f review: the wait restarts with every PLACE and whenever she is not valid by the margin rule), then places her at the next candidate (`[enemy] tgt arm TB: her not seen after N ms, next candidate`); at the 9 s
  limit it starts anyway (`... her not seen after N ms, at the limit: started anyway`); seen: `[enemy] tgt arm TB: her seen
  (bucket b s, los v) after N ms` and the start (the scenario's `waitlog 12`). A `tgt id=0202B -> her` must come
  before the Sam step (run 4: `wait 5000` after the start, the gate reads the line); our Sam steps out (`enemy_look -11 15 25`) for 7 s, op 7 marks the end
  of phase 0 (its geometry line, the pick and flips, and the arm MULE's shoot line: phase 0's bit-32 numbers, since the start
  reset them); she hides (`enemy_tgt 2 0`, phase 1) 6 s; she is back with our Sam still in view (`enemy_tgt 2 100`, phase 2) 6 s.
  Items:
  - *phase 0: both visible* (M3f, the precondition): the last `L1 watch` line before the Sam step has her bucket record <= 1.5 s
    old or the line of sight `clear` <= 0.5 s old (its `; sight bucket a s los v b s` suffix). Not so: INVALID ("her not seen by it
    when our Sam stepped out"), and with it *sticky her*, *phase 0: no round at Sam* and *phase 0: bit 32* (the switch items keep
    TB's own validity); no suffix (an older build): INCONCLUSIVE, the others graded as before. Op 11's seen line is quoted.
  - *sticky her*: `-> her` before the Sam step, no logged `-> Sam` between the start and op 7, 0 flips on op 7's line. With her
    current, `TargetPick` switches to Sam only by `hit by` (our Sam never fires here) or `only visible` (her record out of its
    PlayerVisual bucket for `fresh_ms`), so every real switch reads `only visible`, and the MULE turning off her while both are in
    view is exactly the failure TB is for (run 3 review; run 154530's MULE turned 46, 56, 59, 82, 100, 111 deg off her with its
    pick still her and 2a live). Any logged `-> Sam` there FAILs, whatever its rule; the last `L1 watch` line before it explains
    it: faces her > 60 deg is "it turned off her: the turn redirect did not hold" (with her PV age at the first watch past 60
    deg), else "her dropped from its view while it faces her N deg" (her record left its bucket; M3f adds that watch's sight
    fields and the SIGHT line's phase-0 numbers: "the line of sight never kept her" with keeps 0, else "kept ..., then lost").
    TB is INVALID only for causes
    the scenario made: the Sam step's `[auto]` line without `placed`, her not 10-30 m from it at the last watch before the switch
    (she moved), and, with no switch and no flip, Sam not in its cone on op 7's geometry line (horiz 10-20 m, bearing <= 30, `sep`
    15-35) or her not 10-30 m there (sticky would prove nothing).
  - *phase 0: no round at Sam* (`at_sam_p` [0] = 0; INCONCLUSIVE with no round).
  - *phase 0: bit 32* (the decisive bit-32 item, Sam 15 m away and visible): the shoot line right after op 7. No actor-branch
    call: INCONCLUSIVE (named "the type-0x36 branch" when its `t36` > 0); else PASS when `redirected` > 0, its points never at Sam and no round at Sam in phase 0.
    M3f: no actor-branch call while the SIGHT line after op 7 counts `synth` > 0 is graded on where the shots went (the job
    aims at her stimulus through its place branch then, as TF1 did in run 175849: 30/30 at her, `actor 0`): a round at Sam in
    phase 0 (`at_sam_p` [0] > 0), a point at Sam or the last point at Sam FAILs ("synth wrote her record but the shot went to
    Sam"); no round in phase 0, no point at her or no place-branch point is INCONCLUSIVE; else PASS ("synth kept her (place
    branch only, no actor call to redirect)").
  - *sight* (M3f, INFO: never changes the exit code): the pick key (the `[config]` line, else `session-host-deployed.ini`), the
    self-test, the `tgt pick 16 / 32` transitions with their times, TB's phase-0 `tgt los` changes and the SIGHT numbers. It FAILs
    only when the key has bit 16, TB counts (not INVALID) and the self-test is missing or failed. **M4 (the fixed ray, 16.8):**
    with bit 16 in the key and TB counting, PASS needs the self-test's last decided line `ok` or `ok (static only ...)`, a clear
    sight ray in TB phase 0 (its SIGHT line's `los clear` > 0, or a `tgt los id=<id> clear` line in the phase) and no `tgt FAULT
    los ray`; FAIL: the self-test failed (L47 missing too), is missing or still `trying again` at the run's end, or a los fault;
    no clear ray: INCONCLUSIVE. The blocked counts are printed (TB's "she hides" is a visibility change, not geometry: no blocked
    ray is expected). Bit 16 not in the key or TB INVALID: INFO.
  - *switch to Sam <= 3 s* after she hides (`switch_sam` 0..3000); `switch_sam -2` (phase 0 already ended on Sam) is
    INCONCLUSIVE ("no switch to measure"); anything else FAILs.
  - *phase 2: stays Sam*: no logged `-> her` after `tgt vis forced 1.00` and `at_her_p` [2] = 0. INCONCLUSIVE when phase 1
    never switched (`switch_sam -1`), or when phase 0 ended on Sam (-2) and phase 1 did not fire at Sam only.
* **CH** (02029 alerted, calm #5): her level 5 m in front. **CS** (calm #6, the control): no stimulus, her 150 m away, op 11
  places our Sam 5 m along 02029's facing (melee rule on Sam: 2-8 m, <= 45 deg). **TX** (calm #7, the control): the redirects
  off (`enemy_tgt 6 0`), her 16 m in front of 0202C. These three are printed, not gated.

Validity (INVALID, not FAIL: the run says nothing about the item): the arm's own geometry line says `valid 0`
(`l1rules::GeomValid` by its code); for TB, TF0 and TF1 (they start on an alerted MULE, so the calm and `pv_start` do not count)
no `tgt id=<id> -> her` after the arm's start (TB: before the Sam step) or her stimulus lost during it, and for TF0 / TF1 our Sam
not 140-210 m away or not 30-50 deg off its line to her (the geometry line's `sep`, the angle at the MULE between her and Sam;
older lines: his bearing off its facing); for TA and CL (`CALM_NEEDED`: a notice needs a calm MULE; M4: not TE) a re-calm that timed
out or a watch that was not valid; for CH and TX only her stimulus lost (their calm need not be ready); CS has no stimulus. Both
games also: the byte checks, SPV1, no FAULT line, the crash-reporter guard test (`[seh] test: ... faulted and was caught`: op 10
faults twice, through a noexcept guard and one that is not) and at most 2 absorbed faults over the run (the last `[seh] absorbed
N`; more FAILs and prints the first line over 2: its time, the fault's rva and its two callers, which `winhttp.map` places). The
host: the stimulus made, 50 create / remove cycles then made again (U15); the guest the refusal (`the guest (host only)`); `bit
32 filter` (the summaries' `shoot32 vt_other n noslot m` totals and the calls: `vt_other` > 0 FAILs, a carrier class the hook did
not anticipate; `noslot` > 0 with no call counted, or over max(3, calls / 10), FAILs: a MULE whose calls are never redirected;
no call at all is INCONCLUSIVE, since the counters exist only inside the job's id-0 call branch; a few `noslot` calls are
INCONCLUSIVE, the once-line printed); `bit 32 live` (run 3 review: the TF1 and TB summaries' `calls` > 0 and `redirected` > 0;
calls 0 with the run's `t36` > 0 is INCONCLUSIVE, the type-0x36 branch; calls 0 otherwise FAILs). Hygiene items (INCONCLUSIVE, not FAIL, when they do not hold):
the soft counters (`onhit_bad`, `psr_rec_bad`, `turn_goal_bad`) 0 per game, with the host's `tgt onhit_bad first` once-line
printed when any occurred, and for TA, TB, TF0 and TF1 (their verdicts count rounds) every round attributed by its ray (`rays ==
fired`). Printed: op 11's line per arm, the calm apply and end lines (`the CP at 2 (resting, not forced)` / `forced 0 (was N, now
M)`; `ready` / `timeout ...; blocked by X`) with the count ready, the probe's byte-check line (`classifier ok (shared)`), the
once-lines (shoot 32 vtable / noslot, onhit_bad first, the first mismatch), the rounds per switch phase (`fired_p`, `at_her_p`,
`at_sam_p`), `rays` against `fired`, the r1 / r2a / r2b / r4 / veh and bit-32 sums of the summaries inside the arm (every MULE),
the arm MULE's own shoot line with its per-mode counts, Sam's place and `sep` on its geometry line. Checker: `python -I
tools\testenv\enemy-target-gate.py <run folder>` (PASS / FAIL / INVALID / INCONCLUSIVE per gate item; exit 0 PASS, 1 FAIL or an arm
missing, 3 incomplete; logs of older builds parse, their new items INVALID or INCONCLUSIVE). Its verdict rules have a ctest,
`st_enemy_target_gate_tests` (`tests/enemy_target_gate_test.py`: a synthetic run-3 fixture in `tests/fixtures/enemy-target-gate`,
every item PASS, and mutations of it: the TB switch FAIL and its INVALID causes, TF1 calls 0, the filter's no-call / noslot /
vt_other cases, the type-0x36 branch, CS's `her not judged` line, older lines without `t36`, run 4's `not valid in 6000 ms` and `; k places` lines with the PLACE counts;
M3f: TB phase 0 not seen (INVALID with its phase-0 items), seen by the line of sight only (PASS), a stale `clear` (INVALID), synth
with no actor-branch call (FAIL), the switch note's sight fields, an older build without any M3f line (INCONCLUSIVE, the rest
PASS), the self-test failed or missing with bit 16 in the key (FAIL), `onhit_odd` with its once-line (INFO), CL's ground probe).
M3f items: `TB phase 0: both visible`, `TB sight` (INFO), `onhit_odd host|guest` (INFO, printed when the summaries carry the
sight tail); CL's verdict text ends with the last PLACE's probe (`last PLACE chose k of 10, skipped s raised, ground dz g`), and
per arm the op 11 seen lines and each PLACE's probe are printed.

Time budget: the scenario's lifetime stays 360 s (the supervisor refuses more). Run 4: run 170101 took about 249 s; the waits
drop 20 s (TF0 -11, TF1 -3, TB -6), so about 229 s typical; op 11's 6 s limit on all four placed arms adds at most about 16.5 s
(TB's 6 s, and the arm-start `waitlog 8`), about 246 s, under 330 s. Run 154530 took 314 s with 8 calms at 10-12 s,
all timing out. Run 3 has 7 calms at 8 s and no pre-arm waits: estimated from that run's measured step times, about 220 s when
the calms go ready in about 3.5 s, and about 300 s with every calm timing out, op 11 taking its full 2.5 s and TB's optional
waits running out (the fixed setup 38 s and the supervisor's overhead 17 s included). Keep it under about 330 s: any new arm
drops or shortens a print-only arm (CH, CS, TX) first.

What run 4 must show for TB, TF0, TF1 and CL to PASS (besides run 3's list below): each with `tgt place #n ... sent` lines and
`arm-at-geometry X ...: her valid after N ms (...; k places)` (not `not valid in 6000 ms`), the guest's `[enemy] place #n ...
(arm X): snap: placed at ...` for them (no `refused`), and the labelled geometry line `valid 1`; TF0 / TF1 `sep` 30-50 and Sam
140-210 m; `tgt id=0202B -> her` after TF0's and TF1's starts and before TB's Sam step; TF1 >= 3 rounds, >= 2/3 at her, calls
and redirected > 0; CL noticed <= 2 s after the stimulus with |dz| <= 1; TB, TF0 and TF1 firing so `bit 32 live` PASSes; and
`failures: 0` in summary.json (no optional step left to fail).

What run 3 must show to PASS: every step passes under 330 s; `seh absorbed` <= 2 in both games; no FAULT / `tgt byte check
FAILED`; `32 (shoot actor) ok` with the MULE carrier's rips and signatures counted; the probe's byte-check line shows `classifier
ok (shared)` and `sensor results ok (shared)`; at least 5 of 7 calms `ready` in 2-5 s, TA / CL / TE not INVALID for a calm
timeout; every arm but TB with an `arm-at-geometry ... her valid after N ms` line (CS: `her not judged`, Sam placed), the
labelled geometry lines `valid 1` (TE: bearing <= 30, crouched, arm-start vis <= 0.7; CS: Sam 2-8 m, <= 45 deg), TF0 / TF1 `sep`
30-50 and Sam 140-210 m; bit 32 live (`shoot 32: calls` > 0 and `points` > 0 in TB and TF, `shoot32 vt_other 0`, `noslot` 0 or
its once-line, 0202B's shoot lines with `modes actor / place`); TB: `-> her` before the Sam step, no `-> Sam` and 0 flips
before op 7, phase 0 fired > 0 with 0 at Sam, `TB phase 0: bit 32` PASS, `-> Sam (only visible)` within 3 s of `vis forced
0.00` with phase 1's rounds at Sam, no `-> her` and 0 rounds at her after `vis forced 1.00`; TF1 >= 3 fired, >= 2/3 at her, 0 at
Sam, no point at Sam, calls > 0 and redirected > 0; TF0 `place branch only` or the actor branch at Sam; TA notice + turn and 0 at
Sam; CL notice <= 2 s after the stimulus; TE lower vis and seen. The MULE wrapper's type-0x36 branch is its own count (`t36`;
`bit 32 live` INCONCLUSIVE on it), no longer inferred from points with `calls` 0 (the mode there is stale). Read from the run,
not gated: `members at 1-2` naming the member that holds the CP at
2, the first mismatch line.

M3f time budget: run 175849 took 233 s; TB moved after TA (no step added); op 11's TB seen wait adds at most 3 s over the old 6 s
limit (9 s cap; the start `waitlog 12`), so about 240 s typical and under 260 s worst, under the 360 s cap.

What the M3f run must show (besides run 4's list): `tgt pick 16 (line of sight): on` and `tgt pick 32 (her record from ours): on`
after `tgt los self-test: ok`; no FAULT line; TB's `her seen (...)` before its start; `TB phase 0: both visible` PASS; no `-> Sam`
before op 7 and 0 flips there; the SIGHT line after op 7 with `keeps` > 0 and / or `synth` > 0 when her bucket record lapsed (lead
and tail small otherwise); TB's shoot line after op 7 with `calls` > 0, `redirected` > 0, `Sam 0`, and 0 phase-0 rounds at Sam; the
switch to Sam <= 3 s after she hides and phase 2 staying Sam; CL's PLACE `chosen` >= 0 with `ground dz` <= 0.8 and its geometry
line `valid 1`; `onhit_odd` (INFO) where run 175849 had `onhit_bad` 1, so `soft host` PASSes. Read, not gated: a `tgt los ... her
blocked (...; hit at a of l m)` with a near l is her own body (the 0.5 m trim too short); `synth` with `skip` > 0 names a failed
check.

Not in this gate yet: the guest-owned arm (legacy forced take), the partner-down and 900 m radius removals (M2's own list), the
vehicle chase (bit 16), the CP alert place (U14) and run 2's P5 discriminator (an arm with pick 6, no reorder, while OnHit stays
live).

**Run 2 changes to the probe side (round 27).**
- *The re-calm* (`enemy_l1 6`). Run 2's calms all timed out after a MULE's first alert: with `enemy_owner=0` nothing walked the
  camps, so the CP was never found or forced, and the old ready rule needed no PlayerVisual entry, which never expires. Now the camp
  byte checks run at enemy init with ownership off too (`[enemy] camp byte checks (enemy_owner=0: the camp walk on demand only):
  6/6 ok`; ownership stays off) and the calm walks the camps on demand (`esync::CampWalkNow`) when its MULE's camp is unknown. It
  re-applies every 500 ms while the MULE, a member or the CP reads alerted (about 20 per 12 s at most) and logs one line per 500 ms
  (phase, members at 3-5, CP phase, PV n / age / at whom against the real her and Sam, LK). Ready (`l1rules::CalmQuiet`,
  `CalmStep`): the MULE and every member at phase <= 2, the CP at 0 (or no CP known), every PlayerVisual entry >= 3 s old and > 3 m
  from both players, held 1.5 s.
- *Contamination and notice* (`l1rules::Add`). `pv_start` only when the first sample's PV at her is older than her stimulus (the
  stimulus made 0.24-0.27 s before the first sample made TA and CH invalid); the notice is the first PV at her younger than 0.5 s.
  The result line adds the rounds per switch phase (`fired_p`, `at_her_p`, `at_sam_p`) and the ages at the first sample
  (`pv_age0`, `stim_age0`).
- *The geometry* (`l1rules::GeomValid`, per arm code): melee arms (CH, CS, CL) |dz| <= 1, 2-8 m, bearing <= 45 deg; gun arms
  10-30 m, bearing <= 30 deg, the pitch from the eye (1.6 m) to her aim point (SPV1's height, else 1.3 m) <= 15 deg; CS judges our
  Sam. The line adds Sam's pitch and `rule gun|melee (her|Sam)`; `enemy_tgt 7 <id> [code]` takes the rule from the code, else the
  running arm's.
- *The shoot path in the watch.* Each watch line adds the shoot goal's +0x68 / +0x6C, its +0x48 place (at her / Sam / none) and the
  body shoot job's last aim point (bit 32's record, `etarget::ShootStats`: at whom, the carrier's mode, its age, the calls and
  redirects); each new round's line adds its angle off the line to her chest, to Sam's chest and off the MULE's facing.

### 16.7 Default on (M4)

With the defaults of 16.1 a player's game runs the partner stimulus, the pick bits 1, 2, 4 and 64 and the redirects 1, 2 and 32,
as the host only (review: the guest's game derives the same keys, but the M3 path, its sense hooks, redirect sites, shoot-actor
hooks and table walks, runs only with role 1: on the guest her stimulus is refused, so the pick could never be her). What that
means in a real session:
- **Take first (pick bit 64; `erules::CampTakeFirst`, `esync::TakeFirstOf`, `etarget::UpdateOwn`).** With the stimulus on, the
  host's MULEs would notice her on her approach and alert their camp on the host, which then refuses her take for "the camp's
  phase" (the fight stays on the host's game, P1c). So while a calm, loaded host camp would go to her (the host its margin
  farther and beyond 25 m, her and the host both read, no cutscene, no pending change, not over the members cap) and she has been
  within its engage distance under `kTakeFirstCloseMaxMs` (20 s; `CampRec::close_since`, the camp decision's clock), the host
  flags its members (UpdateOwn at 10 Hz, from the 2 Hz camp decision's map; stale after 1.5 s) and the classifier refuses her
  stimulus for them (after G2 / G3, before H5; `take-first n` on the summary). The camp stays calm until the take; after 20 s
  a blocked take never hides her for good. Live only with `enemy_owner` on, ownership live (`esync::OwnOn`), the classifier
  group checked and its hook in. A change to flagged logs `[enemy] tgt id=XXXXX take first (cp XXXXX calm, Sam d m, her d m):
  her stimulus refused`.
- **Guest-owned camps never target the host's Sam from her stimulus**: the stimulus exists on the host only (S1); her own game
  runs her camps' AI against her own Sam and the partner copy is never a stimulus there.
- **An older partner without SPV1** never gets a stimulus (`SoftReason`: no fresh SPV1 frame).
- **Logging outside hidden runs** (no automation and `verbose` off): the `pstim` / `tgt` summaries every 60 s (5 s in hidden
  runs), the status line every 60 s, and the per-slot change lines at most one per slot per 10 s with ` (+n changes not logged)`
  on the next one.
- **Residuals** (accepted for the default): frees that bypass RemoveEntityNow (a world teardown: covered by `LoadOrSetup`, which
  releases first, plus G3 only); player_sync's pose writes racing a removal begun on another thread (the write already past its
  test); redirect 2b unproven; pick bits 8, 16 and 32 off; the line of sight (bit 16) stopping on her vehicle while she rides.

### 16.8 Ray layers (M4)

The raycast (0x141C20CE0; `(world, const double ray[6], result[0x40 each], max, filter, flag) -> hits`) takes a filter whose +8
is ONE 7-bit layer (0x141C3E930 packs +0x10 / +0xC / +8 into the query word), not a mask; the names come from the game's layer
table (0x144ADE240, `{const char* name, u64 kind}` per layer, byte-checked by name):

| Layer | Name | Who casts it |
|---|---|---|
| 0x20 | vs Eye blocker | the visual sense (0x142E4F486), a layer-only filter at 0x1425B7F86; the line-of-sight estimate (bit 16) and the PLACE probe since M4 |
| 0x2F | Ray vs Static | the static probe (0x142A94BAF); the self-test's second ray |
| 0x34 | vs AI hearing | the aural sense (0x142E81692); M3f's ray copied this filter; the self-test's control |

A result entry (0x40 bytes, initialised by 0x14240B7E0): +8 the hit position (three doubles; M3f read another field), +0x30 the
fraction along the ray, +0x38 the body hit. `ecombat::WorldRay(from, to, trim, hit, len, layer = 0x20)`; the `kPRay` group
byte-checks the five new sites with the old ones. Run 192344's self-test (layer 0x34): 0 hits in 10 attempts, so bits 16 / 32 never
came on.

**The self-test** (`erules::LosSelfTest`, the tick, until decided): the same vertical ray from our Sam's chest to his root - 5 m on
layers 0x20, 0x2F and 0x34: ok when the eye-blocker layer hits within 0.75 m of his root; ok (static only) when only 0x2F does
(the ground here is not an eye blocker; the estimate still runs on 0x20); otherwise it tries again, the second time 1 m beside him
(a ray starting inside his own body may report it; tolerance 1.5 m), up to 10 attempts. A ray fault fails it at once. Line, every
attempt: `[enemy] tgt los self-test: L32 hits n z z32, L47 hits n z z47, L52 hits n (control) vs root r; attempt k -- <verdict>`
(the layers in decimal) with the verdict `ok`, `ok (static only: the ground here is not an eye blocker)` (either with ` (1 m
beside)`), `trying again`, `failed: the raycast misses on L47 too; pick 16/32 off` or `failed: the raycast is unchecked or the
probes are off; pick 16/32 off`. A verdict flip of the estimate logs `[enemy] tgt los id=XXXXX <clear | blocked | ...> (hits n;
d m; hit (x, y, z))`.

### 16.9 The defaults gate (`two-games-enemy-target-defaults`, M4)

The launcher's Local test files and NO ini key (`launcherini local-test` only): what players get. The gate
(`tools/testenv/enemy-target-gate.py`) picks `--mode defaults` itself when the run's `session-host-deployed.ini` has no
`enemy_target_pick` line (else `probe`, the explicit keys of 16.6). Steps (about 200 s, timeout 300; one player's teleports at
least 700 ms apart):
- **CFG**: both games' `[config] enemy_partner_stim=1 (default: on with enemy_hits) ... enemy_target_pick=71 (default: on with
  enemy_hits) enemy_target_redirect=35 (default: on with enemy_hits)` and `[config] enemy_owner=1 (default: on with enemy_hits)`.
- **CHK**: the byte checks; the host's `tgt destroy guard: RemoveEntityNow hook on (byte checks 6/6)` (the guest never installs
  it); the stimulus made on the host and refused on the guest (host only); redirect 32 in. **SEH**: the crash-reporter guard test,
  20 create / remove cycles.
- **TO** (take first): cp 04004 re-calmed (calm #1 on 0202B) with her stimulus on while she is 150 m away and our Sam 150 m
  behind 0202B; she comes to 30 m, then 25 m in front of it. PASS: the summaries' `take-first` > 0, a `camp cp 04004 -> guest`
  take after the first take-first line, and no `tgt id=0202B -> her` between them; flagged but no refusal counted: INCONCLUSIVE;
  otherwise FAIL, and the gate prints `take first FAILED: ship pick 7` (the default pick becomes 7; the decision goes to the
  user). A forced back follows (`enemy_own -5 1`).
- **ENG**: our Sam 20 m in front of 0202B (within 25 m: no take, take first off): the camp alerts on the host.
- **TF1** and **TB** as in 16.6 (op 11 codes 4 and 2), with the default key (redirect 35, bit 32 on).
- **TS** (op 12, the simulate: `rmhook::Simulate(body)`, the detour's own path on `kWatchStim` only, nothing freed): the
  `pstim the game is removing the partner body ... simulated (op 12)` line with faults 0, `pstim removed` after it, then `12 0`
  (`tgt op 12 0: the simulated removal ended`) and `pstim made` within 3 s; no `[enemy]` FAULT after op 12.
- **TG** (review; op 12 2, the worker guard's trip simulated on her live body: `GameRemoving(body, false)` with the trip's
  fields as G3 sets them, her agent "changed"): `tgt op 12 2: the worker guard's trip simulated ...`, the parked line (not
  simulated), `pstim removed`, `pstim the gone mark on the partner body .. cleared` and `pstim made` within 4 s of the removal
  (the mark's 1 s, the dead agent's 2 s); no FAULT.
- **The scenario's waits** (review): one `waitnew` right after each of ops 12 and 13, on the last line of its sequence (`pstim
  removed`, then `pstim made` for 12 0 and 12 2): a `waitnew` searches from the start of the step before it, so a second one
  would miss the lines the action's next ticks wrote. The gate grades the lines between and their order.
- **TR** (op 13, the last step: `world->vt+0x20(world, body, 0, 0)`, the child loop's own removal call, on the game thread after
  its checks): `tgt op 13: called; guard calls a -> b, matched m -> m+1 (thread t, the game thread)` logged before real_body's
  `[real] the real body entity .. is being removed by the game (seen before the free)`, the parked line (not simulated) and
  `pstim removed` after op 13, no FAULT, and the log going on >= 3 s after it (the game alive). INFO: `pstim made` on her new
  body.
- Reused: checks, spv1, faults, seh test, seh, made, host only, cycles, TF1, TB (all but sight), bit 32 filter / live, rays TF1 /
  TB, soft; `destroy guard` (both modes); **cpu** (INFO): the last summary's `guard calls n (n/s) ... cls n/s psr n/s`. Not
  applicable: TA, CL, CH, CS, TX, TE, TF0, TB sight (only TF1 and TB count as missing arms).

**What the next runs must show.** (1) The probe run (`two-games-enemy-target`, pick 55): the self-test `L32 hits 1 z` at the root
(or L47), `L52 hits 0`, ok; `tgt pick 16 ... on` and `32 ... on`; the sight flip lines with real hit positions; TB sight PASS,
TF0 INFO, TE valid; everything that passed before still passes; the destroy guard on; no FAULT, the seh log only the self-test.
(2) The defaults run: CFG, CHK, TO, ENG / TF1, TB, TS, TG and TR pass; TR's `matched` up by 1 with the op-13 line before the
real_body line, then `pstim removed`, no AV; both games run to the end. (2b) `two-games-enemy-camp` (the P1c ownership gate: its
takes, backs and outcomes), which now runs under the new defaults (her stimulus on, take first): the defaults scenario does not
cover `enemy-own` (its one take is no proof of the camp gate). (3) Only then the default flip ships (pick 71, or 7 if TO fails),
then the docs and the release.

## 17. Round 28 P1: the enemy attack probe

`native/mod/enemy_phit.cpp` (key `enemy_phit_probe`, default 0; `enemy_tgt 14`; scenario `two-games-enemy-attacks-probe`).
Logs only. Question: how does a MULE's melee (kick 0x16F, push 0x170 / 0x15E, rod 0x16D / 0x16E, tackle 0x171) or a paired
grab reach a body, and would it reach her partner body on the host (her capsule is on layer 10; MULE melee filters layer 0x1D)?
- Detours (lazy: at `enemy_tgt 14 3` / `14 1` in a hidden run, after vhit's start-up check of the same sphere prologue;
  outside hidden runs `14 3` is the status only, no hook goes in mid-game): the sphere query
  0x1429934E0 (every wrapper: 0x1429933B0, 0x142993440, 0x142993C70, 0x14294B000; the caller through the wrapper's frame),
  the capsule query 0x14298A3F0 (DSWeaponEntity shape-1 strikes, which bypass the sphere), MeleeAttackEventInstance Start
  0x1424BAA70 (engaged = 0; actors at +0x60 / +0x68, entity = [actor+0x60] - 0x20).
- Per call: site, attacker id (P+0x20), attack id (P+0x0C), radius, amount (and the resource default), layer, thread, result,
  and the geometric gap to a standing body (r 0.35 m, h 1.8 m) at the live partner body's root and at our Sam's.
- The mod's own calls (partner_tackle, enemy_combat) are flagged by their return address in the mod's image.
- Summary per attacker / site, the attack ids, grabs (at pbody / Sam / other) and our Sam's jumps (> 3 m in a tick).
What E2 takes from it: the site set (one sphere detour, or the capsule too), the thread, layer / radius, and whether grabs bind
the host's Sam (then E2 blocks the grab at 0x1424BAA70 or relays it).

Results (run 20261127-002430, the host; section 20 builds on them):
* MultiRodThrust 0x16E and MultiRodSwing 0x16D go through the capsule query 0x14298A3F0 from the sites 0x142917C22 /
  0x142917F81, on worker threads, layer 0x1D, r 0.5. 12 of 12 overlapped her partner body (gap < 0); none reached the guest.
* MuleKick 0x16F goes through the sphere 0x1429934E0 from the site 0x142B53F99 (its queries span 266-281 ms).
* ElectricZone 0x17B is a sphere on the main thread (never relayed). No grab engaged.
* Her capsule (layer 10) never matches layer 0x1D, so "reached her" can only be the probe's geometric gap test.
* Amount -1 resolves to 0.0: the receiver derives the damage from the attack's parameters.
* Earlier (run 20261126-235739): a MULE whose target pick was her turned about 110 deg to face the host's Sam 155 m away and kicked
  at him. The melee facing / turn goal follows the local player, as the rifle aim did before the v0.39 aim redirect.

## 18. Round 28 P3: the BT field census (`bt_probe`; read only)

`native/mod/bt_sync.cpp` (pure part `bt_rules.hpp`, tests `tests/bt_rules_tests.cpp`). It reads only, through
partner::mem::Read: no game call, no hook, no write, nothing on the link. Every address is byte-checked on first use
("[bt] byte checks: N/N ok; ..."). A failed group is off with "[bt] byte check FAILED: ...", and without the gazer list the probe refuses.

What it reads:
* The gazer manager `[0x147BEBEC0]`: the live gazers' actor ids (+0x78 count, +0x80 ids). Each id is resolved through the actor registry's groups (read directly).
* Each gazer: its state, position and +0x1B4 flags (0x50 react, 0x400000 no kill list, 0x2000000 caught, 0x4000000 respawn).
* Each gazer's locator. Gazer id = crc32c(locator +0x88 GUID). Field id = crc32c(scene +0x98 GUID), the scene being locator +0x80.
* The field map +0x1750 (killed +0, killed ids +8, timers +0x10, total +0x20; killed == total means cleared, message 0x324D8FD4).
* The concentration meter (+0x230) and the "not perceivable" byte (+0x23B).
* The hunter manager `[0x147BECBD0]` +0x140: an active hunter area, meaning this game's player was noticed.
* The catcher manager `[0x147BEE060]`: records of 0x110 (+0xF0 inactive, +0xF4 health).

The ids are crc32c hashes of static archive GUIDs, so both games print the same numbers for the same field.
`bt_rules.hpp` has the archive's 25 area-200 fields (locator count and print), and every live field is matched against it.

* `session.ini bt_probe=0|1|2` (default 0): 1 = the census once a second from the first world; 2 = also one dump when gazers appear.
* `action bt_probe <op> [seconds]` (hidden runs, or bt_probe != 0):
  * 0 stop: "[bt] probe stop (...): censuses, max gazers, noticed, conc max, perceived yes/no".
  * 1 the census: "[bt] #n gazers N (...) fields F locfp= fieldfp= killfp= nearest me ... hunter ... catchers ...", plus "[bt] #n live fields: ..." and change lines, at most 16 a second.
  * 2 one dump: "[bt] dump gazer / field / hunter / catcher / registry ...", ending with "[bt] dump done".
* Scenario `two-games-bt-census`: both games at the bt211_01 field (place `bt-field-mknot-s`, the guest at (-1046, 36)), timefall
  on the host only (`dev_weather 1`, run 2); a dump on both, then the host's `dev_enemies 3` (ResetAllGazers, its first run in a
  BT area) and a second dump on both (plan Q4: the +0x1750 field records before / after the reset); then the host at
  (-978, 58), 9.3 m from gazer 40AB1A93, while the guest stays 66 m from it; the host leaves the field and comes back after the
  reset (`goto mknot`, then `bt-field-mknot-s`), then 20 s 3 m from the gazer (-983.6, 58.1). The hunter area / concentration /
  gazer flag change lines are read from the logs afterwards (not run steps: a failed optional step still fails the run). The
  bt209 leg north of the city is left out until a point there is validated.

Results (runs 20261127-000239 and -002916):
* Both games load the same 35 bt211_01 gazers from the same locators: locfp DBE6C47C on both (the archive's print), fieldfp and
  killfp equal until the host's reset; per locator, equal positions and flags. The actor ids differ (locator 40AB1A93 is 1000F
  on the host, 10010 on the guest), so any sync keys by the field id and the locator hash, never by actor id.
* Each game streams the gazers around its own player (the host back in the city: 0; the guest still at the field: 35).
* A gazer senses only the local player: the host 9.3 m from 40AB1A93 set its near bit 0x1000 (flags 00090200 -> 00011200); the
  guest's copy, with the host's puppet 9.3 m from it, stayed 00090200.
* The hunter manager stayed `none` in every census (12 s at 9.3 m, still, god mode): the planned NOTICED-by-hunter signal never
  fired, so B1's NOTICED is the near bit's rise.
* `dev_enemies 3` (ResetAllGazers) changed the host's fieldfp only (EE2FFFB0 -> 7A29972D): every record's total became
  0x7FFFFFFF, the live gazers did not change; the guest's stayed EE2FFFB0.

## 19. Round 28 P4: the Odradek probe (`odra`, `odra_replay`; `odradek_probe`, default 0)

`native/mod/odradek_sync.cpp` (pure part `odra_rules.hpp`, tests `tests/odra_rules_tests.cpp`; debug actions in
[debug-actions.md](debug-actions.md) "Odradek probe"; scenario `odradek-probe`, solo). Local only: no wire messages.

* One byte-checked detour on the scan state machine FUN_14282B530(inventory, dt), called from the local player's
  MsgEntityUpdate (0x1427D3A76), installed at start-up with the other detours. It acts only for the local player's inventory.
* The state machine (inv +0x4850): 0 idle, 1 arm (waits for the arm entity's +0x348 == 0x14, 2 s timeout), 2 body, 3 charge
  (+0x4934 counts down), 4 expanding (the wave grows; wave +0x2BD set moves on to 5), 5 marks shown (while a +0x48D8 mark entry
  is live), then 0. The pulse (the survey component's FUN_1433123C0 call, the DSPlayerSystem origin) is the 3 -> 4 step.
* Sampled into a lock-free ring (drained on the game thread into `[odra] ...` lines): the state, the wave (+0x4EF8 / +0x4F00,
  its +0x2BD / +0x2C0 / +0x2C1), the survey component DSOdradekSurveyEffectComponent (+0x244 active, +0x245 finished, +0x246,
  +0xC0 origin, +0x228) and the DecalManager centre (+0xE0).
* The local scan (`odra 2`): the native trigger's writes (0x142805F80: +0x4C79 |= 0x20, +0x4934 = 0.4f, +0x493C = 4.0f) just
  before the machine runs, only in state 0 / 5 with the Odradek present, a wave, and the body ready (`ScanRequest`).
* The replay (`odra 3`, `odra_replay`): after the machine ran, comp +0x246 = 1, comp +0xF0 = the scan direction,
  FUN_1433123C0(comp, origin), inside the entity update (the survey call is only safe there). Guards (`AcceptScan`): local
  state 0, survey idle, wave non-null, within 300 m, at most one per 1.5 s. Mode 1 first moves the finished wave there
  (FUN_141E0B020, only while wave +0x2BD != 0). Each replay logs `replay done seq n ... mode m` and, when its survey ends,
  `replay survey ended seq n mode m`.
* P4 (the probe and its replay) never calls the AI stimulus FUN_14298B170 (enemies would see the flash) or MULE manager +0x1B8,
  and never writes DSPlayerSystem +0x205D8. O3's system step (mask 32) does write +0x205D8 / +0x205F4 / +0x205F8 from the same
  detour (19.1).
* A request the machine did not take within 3 s expires (`[odra] scan|replay request expired`). After the mod's emergency
  stop the detour passes straight through, pending requests are dropped and new ones refused.

### 19.1 Round 28 O3: the partner's Odradek scan on both screens (`odradek_scan_sync`, default 1)

`native/mod/odradek_sync.cpp` / `odra_rules.hpp` (tests `tests/odra_rules_tests.cpp`); scenarios `odradek-probe` (one game, the
O3 section) and `two-games-odradek-scan`. Proven in run 20261127-025035 (`two-games-odradek-scan` PASS: each game's scan
shown on the other's screen, `[odra] partner scan shown ... mode=full` and `mode=visual`); on by default since then (the launcher
writes no key). Both games must run it: nothing is sent or shown before the partner's SOD1 HELLO with cap 0x01, so an older or
key-off partner gets nothing.

Why the P4 replay drew nothing: the visible scan does not come from the pulse states or the survey component. The scan machine's
per-frame tail at 0x14282C542 runs on every call in any state and, while the selected wave is non-null and wave +0x2BD == 0,
draws the scan (the shader globals, the sensors [0x147BFDFF0] / [0x147BFD940], the decal ring, DSPlayerSystem +0x205F0, the front
[0x147BF09D8] +0x1F8). The replay re-ran states 3 / 4 with +0x2BD already 1. O3 restarts the wave itself with the partner's
transform, inside the detour on the worker thread. No DSOdradek*Entity is created and the arm / body bits are not touched: Sam
plays no animation or arm sound.

Start steps (`odra 6 <mask>`): 1 wave (xform, 28C, 250, 2C0, the reset FUN_1432FC7A0, 2C1), 2 EmitDir, 4 slot (shader slot
parity), 8 sensor (three sensor calls and the block writes), 16 front (the 15-dword copy), 32 system (DSPlayerSystem origin,
angle, yaw), 64 survey (246, F0, the survey call). State 0 (idle): 0x7F ("full"); state 5 (the local marks shown): 0x5F
("visual", the system step skipped). Other states wait (busy_local_scan, wave_running, busy_survey, no_wave, bad_state). All
calls and writes run inside one `__try`; a fault turns the start path off ("[odra] partner scan FAULT").

Wire: SOD1 on channel 6 (reliable, `link::SendCombat`; link.cpp routes "SOD1" to its own queue, `link::PopOdradek`):
* HELLO, 8 B: "SOD1", version 1, type 1, caps, 0. Caps bit `odrarules::kCapOdradekScan` = 0x01 (unknown bits masked).
* SCAN, 46 B: "SOD1", version 1, type 2, seq u16 @6, flags @8 (bit 1 test), 0 @9, origin 3 doubles @10, dir 2 floats @34,
  the sender's world fingerprint u32 @42 (`esync::Gate().guids`, 0 when it has none). Strict decode (exact size, version,
  reserved 0, known flags, finite origin within 1e7 and not all zero, dir length^2 0.81..1.21).
* link.cpp drops (counts) a SOD1 message over `link::kOdradekMax` (64 B) on receipt, and `PopOdradek` drops a head larger than
  its buffer instead of leaving it to block the queue (the status line's `link drops N (oversize N)`).
* The message's link generation is the authority: one of a newer session than the module's starts that session first (its
  once-only HELLO is kept), only older ones are dropped.
* The HELLO needs the key on, the link up and channel 6 proved by the partner's SEH1 beacon (`shots::PeerBeacon`); a SCAN also
  needs the partner's HELLO with cap 0x01. Caps 0 is announced when the key goes off; a new link generation resets the state.
  The beacon goes also with `shots_sync=0` and no enemy sync (shot_sync.cpp `g_beacon_want`: the beacon alone, parts 0, in a
  two-game session with odradek_scan_sync or bt_sync on), so unticking "Show my partner's gunfire" does not turn the scan sync off (scenario
  `two-games-round28-gunfire-off`).
* Two-game sessions only: with role solo / echo the key is turned off (`[odra] scan sync off: needs a two-game session`; no
  detour unless odradek_probe=1).
* `odra 2` (this game's own scan) is also allowed with odradek_scan_sync alone in a hidden run, so `two-games-round28-defaults`
  drives a real scan with the shipped keys (odradek_probe=0, the watch off). "partner scan not sent" is logged for the first 5
  and on each new reason, then only counted (the status line's `not sent`).

Sender: the detour sees its own 3 -> 4 edge, reads the origin and direction and pushes them to an outbox of 8; Tick sends SCAN.
Receiver (Tick, up to 16 a tick): decode, `AdmitRemote` (queue, off, no_hello, other_world (both fingerprints known and
different), no_player, too_far > 500 m, duplicate, stale seq; a test scan skips the hello and seq checks), then a one-slot
handoff to the detour (`RemoteStart`). Only the latest scan is kept: a newer one supersedes the pending one ("dropped:
superseded"); a pending one expires after 10 s ("dropped: stale"). Until the detour takes it, a waiting partner scan is checked
again every tick (`KeepPending`): a load (the stop gates), a new world fingerprint here, no local player or the player now over
500 m from it drops it ("dropped: a load" / "another world here" / "too_far (the local player moved)"; the status line's
`rechecked drops`), and so does a change of the local inventory (a load). A scan never starts at an old origin after a load or
fast travel.

Ops: `odra 5 <m> [mask]` a local test partner scan m ahead (probe), `6 <mask>`, `7` the status line ("scan sync: key .., start
path .. (mask 0x..), ..."), `8 <m>` a test scan sent to the partner. Lines: `hello sent caps=0x01`, `partner hello caps=0x01`,
`partner scan sent|received|queued: <why>|shown ... mode=<full|visual> steps=0x..|dropped: <why>`.

Open risks: the wave's own Start / Edge sounds play at the partner's origin; the system step overwrites DSPlayerSystem
205D8 / 205F4 / 205F8 (local in-wave tests may fire around the partner's origin; skipped in state 5); the sensors' roles are
inferred; the slot step's parity (the mask tests 1 / 126 isolate it); SOD1 waits behind a full SCB1 queue (delayed, not lost);
the survey step may reveal local items around the partner's origin.

Round 50 (r14, Discord "Guest's Odradek scan is not functional"): `odradek_scan_watch` (default 1, log only; odradek_sync.cpp
`OwnStep` / `R1Tick`): our own scan's start (native or `odra 2`), pulse, stall, end without a pulse, the marks shown / ended, a
partner scan started over our own marks (the open risk above, now logged), and the R1 probe (an XInput RB press with no scan within
700 ms logs the native trigger's gates, at most once per 10 s, skipped while carried; 4 byte checks on the trigger's slot loop and
g1). Runs `20261213-192611-two-games-odradek-guest-r1` (Fragile, self view) and `20261213-192755-two-games-odradek-guest-r1-sam` PASS:
the guest's real pad RB scanned every time (docs/hidden-testing.md "Odradek guest R1"). The report's cause is not found.
r14 fixer: a 0/5 -> 1..4 that the partner's scan made in the same tick (RemoteRun started it on our Odradek just before
`OwnStep`) is no longer logged as "own scan started (native)", counted or credited to an RB press (it would have shown a
successful scan of hers where her own failed); the status line (`odra 7`) counts those starts apart ("start(s) by the partner's
scan on this Odradek (not counted as hers)").

## 20. Round 28 E2: the PHIT relay (MULE melee hurts her) and redirect bit 64

`native/mod/enemy_phit.cpp` (the relay beside P1's probe; pure part `enemy_phit_rules.hpp`, tests
`tests/enemy_phit_rules_tests.cpp`), `enemy_wire.*` (SCB1 type 12), `enemy_combat.cpp` (`ecombat::PhitApply`), `enemy_target.cpp`
(bit 64). Scenario `two-games-enemy-attacks`. Mode 1 proven in run 20261127-033043: MULE 02029's stun baton (0x16D
MultiRodSwing) relayed, `[phit] PHIT applied ... health 1000.0 -> 988.1 (hurt)` on the guest; `enemy_partner_melee=1` is the
default since then. Mode 2 applies but does not hurt (below). Both games must run it (the guest's hello), so an older or key-off
partner gets nothing.

Keys (`cfgval::SetPartnerMeleeKey`; the launcher writes neither):
* `enemy_partner_melee` (default 1): 0 off; 1 the MULE's mirror as the attacker with the game's own amount (-1), the mode that
  works; 2 no attacker, the attack entry's +0x28 amount (f32 in 1..1000, else i32, else 10; capped at 100). Mode 2 is unproven
  and does not hurt in our test: run 20261127-033043's local apply test (`enemy_tgt 14 8 2`, then `14 6 0x16F`) logged `PHIT
  applied #0 ... MuleKick: health 988.1 -> 988.1 (no drop), damage messages 1 (amount 10.0)`. Use 1. `two-games-enemy-attacks`
  accepts hurt or no drop for its mode-2 leg and still requires the mode-2 struck line.
* `enemy_melee_face` (default 0): redirect bit 64 (unproven, below).

Capability: the guest sends a hello (SCB1 type 12, kind 3, flags `kPhitCapApply`) once per link session and world, again when
what it says changes, and then only every 30 s; it says "applies PHIT" only while her key is on, the world gate is up and her
combat drain and apply group run (`ecombat::PhitApplyReady`: DrainsCombat and the apply byte checks), and sends flags 0 once
when that stops. The host is armed only when its key is on, it is not stopped, the link is up, the sphere or capsule detour is
in, the guest's last hello of the current link session said "applies", and the partner body is live. An older host counts each
hello as one bad SCB1 message (one per session, then one per 30 s) and does nothing else. SCB1 is drained by ecombat (enemy
hits, default on).

Host: with the key on the sphere 0x1429934E0 and capsule 0x14298A3F0 detours go in at start-up on the host only (after vhit's
byte checks of the same sphere prologue); unarmed they pass straight through. The guest gets none from the key, and the grab
detour 0x1424BAA70 goes in only with the probe's ops (`enemy_tgt 14 1 / 3`). A query is a candidate when the attacker id
(P+0x20) is a MULE (0x2xxx), the attack (P+0x0C) is 0x16D..0x171, the return address is outside the mod, and the shape's gap to
her standing capsule (0.35 m x 1.8 m, from the bodies record) is <= 0. Candidates go to a lock-free ring (worker threads). The
tick drops stale ones (> 1 s), a repeat of the same MULE and attack (a sliding 300 ms window on the query's own time: one long
kick is one PHIT), a MULE she owns or a frozen mirror, then the rate cap (3 per MULE, 8 in all per second), and sends the PHIT. Her push 0x15E and ElectricZone 0x17B are never relayed; grabs
at her body are logged only (`[phit] grab engaged at her body`).

Wire (SCB1 type 12, 40 B, strict `PhitOk`): 0 id | 4 seq | 8 u16 attack | 10 kind (1 sphere, 2 capsule, 3 hello) | 11 flags |
12 i16 contact point cm x3 (relative to her feet, within 8 m) | 18 i16 dir q15 x2 | 22 u16 depth mm | 24 i32 her feet mm x3 |
36 sender ms.

Guest: first her own freshness test: a strike more than 1 s behind the best (her ms - the host's sender ms) seen is a backlog
(channel 6 is reliable, so a stall's strikes arrive at once) and is refused (`PHIT stale`, `stale_rx`). Then `PhitDecide`, in
order: off, no_peer, not_valid, no_sam, not_on_foot (Q(sam+0x70) != 0), down, cutscene, dodged (her live feet over 4 m from the
feet the host sent, plus the dodge test's offset), no_owner (mode 1 needs the mirror). Then her own dedupe (MULE + attack,
300 ms, `deduped_rx`) and rate cap (3 per MULE, 8 in all per second, `capped_rx`): what lands in one tick is capped here too. Then
`ecombat::PhitApply`: CtxCreate(owner, attack), P+0x0C and P+0x18 stamped, `vhit::QueryHit` at her chest (r 0.5) with a callback
that keeps only our Sam. Her health is watched for up to 1 s: `PHIT applied #n ... health a -> b (hurt|no drop)`. After 3 faults
the relay stops. Mode 1 needs the exemption in enemy_sync's `MirrorAttackerFilter`: `ephit::IsOwnApply(ctx)` keeps this game's
own apply (otherwise the mirror filter drops it). The shield and any earlier samdmg filter can still drop an apply.

Bit 64 (`enemy_melee_face`): a detour on the MeleeAttack state Enter 0x142B44B20 (prologue byte-checked, state vtable
0x143DBA370 checked per call). While the relay is armed, the slot's pick is her, both records are fresh and `MeleeFaceWants`
(within 6 m horizontally, 3 m vertically), it writes her feet into the target place (state+0x20) before the original runs.
Line: `[enemy] tgt melee face 64: in|not in; enters N, at her N, not her N, far N, other vt N, raw calls N` (raw calls: every call of the hooked Enter, before any filter). Unverified: the kick's facing may
come from elsewhere (P1 run 20261126-235739: a MULE whose pick was her kicked at the host's Sam 155 m away).
Status (round 28 rerun): site in, never exercised. MULE 02029 used only the stun baton (0x16D/0x16E), and the baton and
MuleTackle (0x171) go through attack select 0x142B48F20 and the DSWeaponEntity sweep, never this state (static RE: only
MuleKick 0x16F and MulePush 0x170 enter it). 0 enters, so bit 64 stays unproven; proving it needs a run with a 0x16F/0x170
PHIT. The baton needs no facing hook: it already turned to her and hit her body.

Ops (`enemy_tgt 14`, hidden runs, enemy_partner_melee != 0): 5 <m> the dodge test, 6 <attack> a local apply test on the guest
(from enemy_look's MULE, `PHIT struck #0 ... (test)`), 7 the relay status, 8 <0|1|2|-1> the apply mode for this run.
Op 6 reads our Sam from the relay's last tick; the guest has no hook, so its no-hook Tick path sets it too (before the
fix it stayed 0 there and op 6 always said "no Sam").

Open risks: amount -1 resolved to 0 in the P1 run, and run 033043's mode-1 damage message said amount 0.0 too, yet her health
dropped (1000.0 -> 988.1); mode 2, meant as the fallback, did not hurt (amount 10.0, no drop); the receiver match (our
Sam or a receiver whose ReceiverEntity is our Sam) is assumed; the dodge and the candidate test use the host's bodies record (a
tick old or more).

## 21. Round 28 B1: the BT field sync (`bt_sync`; default 2)

`native/mod/bt_sync.cpp` (beside P3's census; pure part `bt_rules.hpp`, tests `tests/bt_rules_tests.cpp`); scenario
`two-games-bt-field`; the action `bt_sync` ([debug-actions.md](debug-actions.md) "Bt sync"). Proven in run 20261127-032816
(`two-games-bt-field` PASS: FIELD compared equal, the host's RESET applied on the guest, NOTICED (near) relayed both ways with
the toast); `bt_sync=2` is the default since then (the launcher writes no key). Both games must run it (the BTS1 HELLO), so an
older or key-off partner gets nothing. No game
effect on the receiver (B2, the host's BTs sensing her, needs the stimulus / knowledge injection and is not done).

From the probes (section 18; runs 20261127-000239 / -002916): both games stream the same 35 bt211_01 gazers from the same
locators (equal prints), with different actor ids, so everything is keyed by the field id and the locator GUID hash. The near
bit 0x1000 is set only for the game's own player, so "the BTs sense the partner" can only come from the partner's own game.

Levels: 0 nothing (no detour, no messages); 1 the voidout detour, HELLO, FIELD, NOTICED and VOID (a received RESET is logged
"not applied: bt_sync=1 here"); 2 also the host's RESET applied on the guest. Only with role host or guest (`[bt] sync off:
needs a two-game session`); if both games claim the same role the relay stays off.

Capability: nothing is sent before the partner's SEH1 beacon (`shots::PeerBeacon`; channel 6 is up there). The BTS1 HELLO goes
first (caps: field 1, noticed 2, void 4, reset-apply 8), and nothing but a HELLO is taken before the partner's HELLO. Round 31
review (wire 1): the partner's HELLO also proves channel 6, so a game that gets it before its own beacon poll sends its own HELLO
at once, before the feature modules' hello handlers run; the feature sends (`FeatSend`) never go before this game's HELLO. A partner
with bt_sync=0 or an older build never says hello: `[bt] sync: no partner hello after 15 s ... relay off`. A message of a newer
link session than this module's starts that session first (its once-only HELLO is kept); only older ones count as stale.

Messages (BTS1 on channel 6 via `link::SendCombat`; link.cpp routes "BTS1" to its own queue, `link::PopBtMessage`; header 12 B
`'BTS1' | type | version 1 | n | 0 | u32 seq`; strict decoders):
* HELLO, 20 B.
* FIELD, 36 + 16n B (n <= 6): the record summary and the 6 biggest live fields, compared on each game: `[bt] field compare #n:
  records equal|DIFFER ...; bt211_01 35/35 print equal` (on a change and every 30 s).
* RESET, 20 B: detected by polling (the same record set, every record now unset, not all before, nothing killed). With
  bt_sync=2 the guest applies the host's RESET through ResetAllGazers (0x1429A7220 / 0x1429A17A0, byte-checked with its rip and
  jmp; on the game thread, SEH-guarded) only when the epoch is newer, the record set equals its last census, a live local
  player is there now and no load is in progress (refused "loading ..."). Since the round 28 defaults review also only on a
  sandboxed save (`automation::SavesRedirected()`: a host-save guest, a test save, a hidden run; with host_save=0 she plays on
  her own real save, refused "this game plays on its own real save", and her hello leaves out the reset-apply cap 8), and not
  while Sam is asleep, a menu / cutscene / scripted scene runs (dev_tools' Playing tests) or she is in the hunter area. The census state is cleared whenever the player is
  gone (the title, a load) or the manager check fails, so a RESET is never checked against a census from before a load. The host owns the
  field state: a guest's RESET is only logged there. A reset seen within 5 s of applying one is not sent back.
* NOTICED, 52 B: this game's own gazer raising its near bit for this player (kind, field id, locator hash, gazer and player
  positions, the game's distance; one per field per 5 s, the same locator again after 15 s). The other game logs `[bt] partner
  sensed (near): ... here: live (id ..) | not streamed here` and shows a toast ("A BT senses your partner", at most every 8 s).
  A rise seen while the gazer's state is not 0 or a position is unreadable is held, not consumed: the near bit is stored clear,
  so a later census (state 0, positions read) sends it (`[bt] near here, not sent yet: ...`, once per gazer). This is a
  behaviour change from round 28's first version, which consumed such a rise for good; a rise held by the notice gate is
  still consumed. Read-only diagnostics, once per gazer and again after a reset: `[bt] near check: ...` for a gazer within
  25 m (the game's +0x204 distance or ours: state, flags, trigger, both distances, pos_ok, me_ok), `[bt] near already set
  when first seen`, and `[bt] census: N gazer(s) without an actor skipped` (the most so far).
* VOID, 44 B: a pass-through MinHook detour on the voidout FUN_14299B1B0 (its 44-byte prologue byte-checked; installed at
  start-up; the caller named from the return address, 4 known E8 sites) records each call into a locked ring of 8, relayed as a
  notice only (`[bt] partner voidout ... notice only (no game effect)`). Corrected in round 30 (section 22): the four callers
  are 1 "scripted / timed" (FUN_14299B3B0, from the timer list), 2 "gazer catch", 3 "corpse necrosis (manager, 3 s)" and
  4 "MULE corpse (necrosis)" (round 28 called them FUN_14299B3B0, gazer catch, manager (pending area) and catcher; the 4th is
  not the BT catcher). A corpse voidout is not the partner's player, so the toast now waits for the partner's GameOver
  (`[bt] partner voidout verdict: ...`, section 22).

Ops (`bt_sync`, refused with bt_sync=0): 0 the status line (`[bt] sync status ... bad N, stale N, unsent N`), 1 FIELD at the
next census; hidden runs: 3 a test VOID, 4 a test NOTICED.

Round 28 rerun (w2b): NOTICED (near) was unproven. In run w2b the host stood 9.3 m from gazer 40AB1A93 twice (before and after the
reset) and the game reacted (the orange Odradek), but the sync logged nothing: no rise, no "near not set". The run could not
tell "the bit never rose", "rose but held (state / position)" and "position unreadable" apart, so two-games-bt-field now
runs `action bt_probe 1` on both games beside the sync (diagnostic) and the lines above were added. Run 20261127-032816 then
logged `NOTICED sent (near)` on each game (gazer 40AB1A93 at 9.3 m) and `partner sensed (near)` on the other, so NOTICED is
proven and bt_sync defaults to 2.

Open risks: the hello waits for the SEH1 beacon (it goes also with shots_sync=0: shot_sync.cpp `g_beacon_want`, the beacon
alone with parts 0); the guest's own near bit is not yet seen in a
run (the scenario turns on rain on both); the reset detection is a heuristic; ResetAllGazers resets every record (and, read in
round 30, clears the manager's +0x1780 and its crater slot +0x2B0, so a RESET cancels a pending corpse voidout); the reason
pairs (13 / 14 / 3 / 16) are read from the code, but the real voidout path has not run in a run; the detour's return is assumed
to fit in rax (the function returns void); the toast reuses SetVehicleNotice.

## 22. Round 30 BT S0: the voidout fixes, the ride's hunter-area exit, the world probes

`native/mod/bt_sync.cpp` (pure part `bt_rules.hpp`, tests `tests/bt_rules_tests.cpp`), `native/mod/ride_together.cpp` (F6);
scenario `bt-world-probe` (solo, hidden run). Default behaviour is unchanged except the VOID labels and verdict and F6.

Fixes:
* The voidout sources keep their wire numbers, renamed after reading their callers [V code]: 1 `kVoidSrcScripted` "scripted /
  timed" (FUN_14299B3B0, whose only caller is the timer list FUN_142B21CA0), 2 `kVoidSrcCatch` "gazer catch" (FUN_14299EFB0,
  message 0x682DFB3B), 3 `kVoidSrcCorpseNecrosis` "corpse necrosis (manager, 3 s)" (the manager update FUN_1429A3F50: a human
  corpse on the list +0x1760, FUN_1429A1230 sets +0x1780 bit 0, the voidout 3 s later), 4 `kVoidSrcMuleCorpse` "MULE corpse
  (necrosis)" (FUN_142A97650, queued by the MULE actor FUN_142AA2230).
* The VOID verdict (`btrules::VoidVerdict`): a received VOID waits up to 5 s for the partner's GameOver, the SEH1 beacon's
  `player_down == 1` (game state bit 13), seen before or after it. Then `[bt] partner voidout verdict: the partner went down
  (GameOver) within 5 s: toast; source ...` and "Your partner was voided out"; otherwise `[bt] partner voidout verdict: no
  GameOver from the partner within 5 s: log only; source ...`. A test VOID: `[bt] partner voidout verdict: a test: toast`. It
  replaces round 28's per-source toast while the down channel is up. The down channel (`shots::DownChannel()`, round 30
  review): the partner's GameOver reaches us only from its enemy_sync down tick, in its beacon's byte 22, sent only while OUR
  beacon carries kPartRestrain; both sides need enemy_sync, enemy_hits and enemy_restrain_relay (kPartRestrain = hits part +
  restrain relay + carry ready), which are on by default only with host_save. Without it (either side off, an older partner,
  no beacon) no GameOver can come, so the verdict is at once round 28's rule by source: the gazer catch and the scripted /
  timed voidout toast (`[bt] partner voidout verdict: no down channel (restrain part off here or there): toast by source;
  source ...`), the corpse sources and unknown callers are logged only (`... no down channel (...): log only; source ...`).
  A GameOver already seen within 5 s still gives the "partner" verdict. A new link session drops the VOIDs still pending
  (`[bt] partner voidout verdict: n pending dropped (a new link session): log only`).
* RESET (ResetAllGazers 0x1429A17A0) clears the manager's +0x1760, +0x1770 and +0x1780 (`44 89 B6 80 17 00 00` at
  0x1429A19D4, verified) and resets the crater slot +0x2B0 (FUN_14299C2D0 at 0x1429A19DB), so a RESET applied on the guest
  cancels a pending corpse voidout there.
* F6 (the ride): while carried, the hunter manager's area [0x147BECBD0] +0x140 going from none to up ends the ride as ours
  (`hunter area (BTs found Sam)`: he is put beside the vehicle), read through `bt::HunterAreaUp()` every 100 ms (the census
  byte checks' hunter group). An area already up when the carry began does not count. The comment that claimed a tar grab ends
  the ride by its health drop is corrected: the health shield (H_SetHealth) drops every decrease of the carried Sam but our own
  vehicle hit's allowance, so "a health drop" never saw a BT.

The world probes (`bt_probe` ops 9..14; hidden runs only, nothing installed or called otherwise; 10, 11 and 14 also need a
sandboxed save, `automation::SavesRedirected()`). Their own byte checks run on the first op: `[bt] probe byte checks: n/n ok;
threads ok, kill ok, crater ok, weather ok, hunter ok` (16 code sites, 8 rip / call targets and the gazer vtable slot
0x143DA5848).
* P1, `bt_probe 9`: the first call installs a pass-through MinHook detour on the gazer update FUN_142995210 (rcx the actor,
  xmm1 float dt; reached only through the vtable slot). It counts calls on the Tick thread and on other threads (atomics only).
  The next `bt_probe 9` logs `[bt] gz update threads: tick N, other M (threads k)`. "other 0" means the gazers update on the
  game thread, so a write from Tick cannot race the update.
* P2, `bt_probe 10 <hi16> <lo16>` (e.g. `10 0x40AB 0x1A93`, the action's numbers stop at 1e9; `0 0` = the nearest live
  gazer): arms a kill for that gazer, applied inside the detour before the original, the update's own rain-gone kill
  (0x1429957C8): +0xCC = 0x01322187, +0xD0 = +0x08, +0x180 = 0, +0x1B4 |= 8. It is applied only when state 0, +0x180 > 0,
  +0x2B0 > 0 and the flags lack 0x1 / 0x8 (`btrules::KillGuard`, checked when armed and again in the detour). 2 s after:
  `[bt] probe kill loc 40AB1A93: applied, the update ran to its end|returned early|unread (+0x2B0 v), death edge seen|not
  seen (field killed +n)|n/a (+0x1B4 0x400000: no kill list)|n/a (no field record), list a -> b, field killed x -> y`.
  Corrected by the round 30 review: +0x2B0 after the update cannot show the death edge, since every update that is not an
  early return ends with the copy FUN_14299A3D0 (0x142996A45) that writes +0x180 (0 after the kill) into +0x2B0; it only says
  the update ran to its end. The death branch (0x142995D04) posts its messages and ends with FUN_1429A31A0 (0x142995FA6,
  skipped when +0x1B4 has 0x400000), which kills into the field record, so "death edge seen" is the field's kill count rising
  (+0x1B4 read right after the update). Refusals: `[bt] probe kill loc ..: refused: ...`,
  `refused in the update: ...`, `not applied (the gazer did not update in 10 s)`.
* P3, `bt_probe 11 <m>` (default 200): the guarded crater m ahead of Sam. A lazy detour on the GameOver flow FUN_14341F840
  (8 arguments passed verbatim) drops a call only while a thread-local flag is set. The op checks the function starts with
  our jmp (0xE9), then calls the voidout FUN_14299B1B0(mgr, pos, 0, 0) with the flag set (cleared in `__finally`; the VOID
  relay skips it). It then checks that one call was dropped, or that the early return FUN_143409690([0x147C0D6C0], 4) held
  (replicated with reads). If neither: `[bt] FATAL-GUARD: ...` and P3 is refused for the rest of the run. The gate
  (`btrules::CraterGate`): the manager has its resource (+0x68), the crater slot +0x2B0 is empty, and Sam is at least the far
  distance ([+0x68] +0x54) from the spot. Logs `[bt] probe crater at (x y z) m 200: flow dropped 1, crater entity 0x..
  (+0x2B0)`, then `[bt] probe crater +n s: +0x2B0 0x..` each second for 20 s.
* P4, `bt_probe 12`: `[bt] weather: area <slot>, regions n (rain only a, heavy b, sunny c, mix d, other e), rain here x, mgr
  timefall t area a`, then `[bt] weather rows (region:type/+4/+8): ...`. Rows: [0x147BF83B8] + ((i32 +0x64A0 * 0x40 + 0x18 +
  region) * 0x5C). "rain here" is FUN_142E0C3F0([[0x144C73850]], Sam's position), the gazer update's own read (about -2..2).
  The manager's +0x238 / +0x239 are FUN_1429A3F50's timefall-here and in-BT-area bytes.
* P7, `bt_probe 14 <m>` (default 30; never during a carry): FUN_1429B8D60(hunter manager, pos, gold 0, 0) m ahead (`[bt] probe
  hunter area at (..) m 30: FUN_1429B8D60 returned 0x.., +0x140 0x.. -> 0x..`), then each second for 30 s `[bt] probe hunter
  +n s: +0x140 0x.. at (x y z), spawns s gold g; game state 0x.. (GameOver yes|no, stopping yes|no), Sam health h, Sam d m from
  it`. Whether Sam gets pulled is not known yet: the game state, the health and Sam's distance to the area are the indicators.
* 13 is not built. EmergencyStop: the update detour passes straight through, an armed kill is dropped, no more craters.

Open: P2's "field killed" may lag the 2 s wait (then the death edge reads "not seen"; FUN_1429A31A0 is called in the branch
itself, so a lag is not expected, but it is not proven in a run). The kill's message / stat path (0x523D4DC0 / 0x74FB05EE through FUN_142F21230)
is not taken (rain-gone has no stats). P3's crater slot is released by the game at a time not yet seen (the 20 s watch shows
it). The thread-local gate drops the flow only on the probe's own thread and call, but the flow's tail (clearing +0x4B) is
skipped with it.

## 23. Round 30 release A: riding on the trucks' sides (removed in round 31)

Round 30 tapped the enemy sync for the side-ride pose library: the host's `SendCaptures` and the guest's `SeatShowTick`
passed seated side MULEs' joint frames to `realbody::LearnSideFrame` (through `truckv3::SeatHostEntry`). Round 31 removed
side riding at the user's request (it did not work well with the players' vehicles; docs/real-partner-body.md 24.19), and
these taps with it. The enemy sync and the V3 trucks are as in round 29 again.

What stayed: S0's hunter-area exit (section 22, F6) ends a ride on the cab seat; the BT work of sections 22 and 24 is
unchanged.

## 24. Round 30 BT S1 / S2: the partner's trouble as markers, and gazer kills in both worlds

`native/mod/bt_sync.cpp` (the end of its anonymous namespace), `native/mod/bt_world.cpp` (the one gazer update hook),
`native/mod/bt_markers.cpp` and `overlay/overlay_tags.cpp` (the markers); the pure parts are in `bt_rules.hpp` (tests in
`tests/bt_rules_tests.cpp`). Scenarios: `two-games-bt-trouble` and `two-games-bt-kill`. Section 23 is the ride; this BT work
was planned as "section 23" and moved here.

Config (session.ini, each needs bt_sync 1 or 2 and a two-game session):
* `bt_trouble=0|1` (default 1): TROUBLE and GZST are sent and taken.
* `bt_markers=0|1` (default 0 since round 40, native UI only; was 1): the partner's trouble is drawn as small marks in this game's world (with bt_trouble).
* `bt_kill=0|1|2` (default 2): 2 kills go both ways and a partner's kill is applied here; 1 they are sent but not applied; 0
  off. It is capped by bt_sync (bt_sync=1 applies nothing). Log at start: `[config] bt_trouble=.. bt_markers=.. bt_kill=..`
  and `[bt] sync: TROUBLE / GZST on|off; KILL on (partner kills applied here)|relayed, not applied|off`.

Wire (BTS1 on channel 6, the header as in section 21). The new types go only to a partner whose hello names them (caps 0x10
TROUBLE, 0x20 GZST, 0x40 KILL, 0x80 "kills applied here"), so an older build never gets one. `kBtsMaxSize` is now 240 B (the
link's BTS1 slot is 256 B). After the hello: `[bt] sync: TROUBLE on, GZST on, KILL on (partner kills applied here: yes|no; mine
applied there: yes|no)`.
* 6 TROUBLE, 44 B: kind (1 HUNTED, 2 PULLED, 3 CAUGHT, 4 CATCHER, 5 CLEAR), flags (1 gold, 2 vehicle, 4 carried, 8 test), the
  episode, a position, the catcher's health in percent, the catcher class (0 for now), the field and locator of a holding gazer.
* 7 GZST, 16 + 28 B per gazer (up to 8): each gazer's field, locator, state, mode (+0x1A8), bits (1 near, 2 just realized, 4
  react, 8 caught, 0x10 dead, 0x20 test), position and approach (+0xB4).
* 8 KILL, 48 B: field, locator, reason (+0xCC), world print (the enemy sync's GUID print), cause (1 the player, 2 a player's
  weapon (stats reason), 3 a test), flags (1 the sender plays on a sandboxed save, 0x80 test), position, the sender's time.

### S1: the partner's trouble (no game changes on the receiver)

The sender reads its census once a second:
* HUNTED: the hunter manager's area is up (+0x140), gold from +0x244.
* CAUGHT: a live gazer within 10 m of Sam has +0x1B4 bit 0x2000000.
* CATCHER: a catcher record is active (+0xF0 clear), has an entity and health (+0xF4); the position is its entity's.
* The priority is CATCHER, then CAUGHT, then HUNTED. A message goes on each change, on a catcher health step, and once a second
  as a keepalive. CLEAR goes once when it ends. PULLED is never sent: no pull reading exists yet.
* GZST lists the gazers that sense, react to or hold this player (near, react or caught; "just realized" alone is not enough,
  since idle gazers have it too), nearest first, on a change and once a second while any. A gazer that stopped goes once more
  with its bits now, so the partner drops its mark.

The receiver:
* Logs `[bt] partner trouble: HUNTED|CATCHER hp 60%|CAUGHT|CLEAR (episode n[, test][, gold][, carried]) at (..), you d m` on
  a change of kind or episode, or a catcher health change of 10 points.
* With the markers on (`bt_markers=1`; the default is 0 since round 40), shows no toast: the markers show it. It logs `[bt] partner trouble
  toast (once this episode n): <text>: not shown (the markers show it)`. With the markers off it shows at most one toast per
  episode, only for "Your partner was caught by a BT" or "Your partner is fighting a catcher" (through the old 8 s gate):
  `[bt] partner trouble toast (once this episode n): ...`.
* Logs `[bt] partner gazer state: loc .. (field ..) bits near react ..; here: live (id .., you d m from it)|not streamed here`
  when a gazer's bits change.
* With the markers on and a partner that sends GZST, the old NOTICED toast ("A BT senses your partner") is replaced by the
  marks (`[bt] partner sensed: no toast (the markers show it)`).
* Marks (no text): a small amber diamond over this game's own copy of a gazer sensing the partner; a dark ring of 6 m on the
  ground round the partner while they are hunted (gold for a golden hunt), on the partner body when it is shown, else on the
  sent position; a ring with a health bar over the catcher they fight. Each goes 3 s after its last refresh (`[bt] partner
  trouble: no TROUBLE for 3 s (no CLEAR came): its markers are gone`); at most 8. They are hidden in menus, cutscenes, loads
  and while Sam is asleep, as the name tags are, and fade out from 100 m to 150 m. Evidence: `[bt] markers: n drawn (gazer a,
  tar b, catcher c); k kept` the first time and then every 5 s while drawn.

Ops (hidden runs only): `bt_sync 5` the test sequence (HUNTED, CATCHER 100 / 60 / 20 %, CLEAR over 6 s, each flagged a test;
`[bt] TROUBLE sent (test): ...`), `bt_sync 6` a test GZST of the nearest live gazer here (`[bt] GZST sent (test): loc ..`).

### S2: gazer kills in both worlds

The hook (`bt_world.cpp`): one MinHook detour on the gazer update FUN_142995210, shared with the probes bt_probe 9 / 10 (section
22). Run S0 showed the update runs only on the game thread. It is installed when the partner's hello names KILL (`[bt] gazer
update hook in (FUN_142995210, for the kill relay)`), after its byte checks: `[bt] world byte checks: n/m ok; hook ok, kill ok,
bt-allowed ok, player id ok, scene owner ok` (the prologue and vtable slot, the update's own kill 0x1429957C8, its death edge
0x142995D04 and +0x2B0 copy 0x142996A45, FUN_14299C1A0 "BT gameplay allowed" and its call site, the registry's player id call
at 0x142995FC9, the +0x3A8 read at 0x142995BF9, and their rip targets). Inside the detour there are atomics, guarded reads and
the guarded four-store kill only. Before the original, a kill armed for that gazer is applied as the update's own rain-gone
kill. After it, a death edge (the last update's health above 0, now not) goes into a ring of 32 that the game thread drains.

The relay rule (`btrules::KillRelay`). A kill is sent only when a player caused it: the killer (+0xD0) is this game's player,
or the reason is one of the two stats reasons (0x523D4DC0, 0x74FB05EE). It is never sent when:
* the rain under it ended (0x01322187) or a crater killed it (0x5414860D): each world keeps its own;
* it is a partner kill applied here (tagged "mirror", never sent back);
* it is the probe's kill;
* it is an echo (the partner killed that locator within 10 s);
* it came within 5 s of a reset.
Logs `[bt] KILL sent[ (test)]: loc .. (field .., reason .., cause .., world .., sandboxed|real save)` or `[bt] kill here: loc
.. (...): not sent: <why>`.

The receiver's gate (`btrules::KillApplyGate`), checked 4 times a second for each pending kill (at most 16):
* Refused, with `[bt] partner kill loc ..: not applied: <why>`:
  * bt_kill is below 2 here.
  * The guest plays on her own real save: Must-NOT 5, a partner never writes a real-save guest's world.
  * The host refuses a guest's kill unless it came from a sandboxed save, the world prints are equal and the FIELD compare
    says "records equal".
  * It was held for 60 s.
  * It already ended here.
* Held, with `[bt] partner kill loc ..: held: <why>` (logged when the reason changes):
  * a load, menu, cutscene or Sam asleep;
  * Sam rides as a passenger;
  * BT gameplay is off here (FUN_14299C1A0 says no or is unknown);
  * the gazer is not streamed in here, not active, or not updated yet;
  * its distance is unknown, or it is within 15 m of this game's player.
* Applied: `[bt] partner kill loc ..: armed (id .., field ..; d m from you, +0x3A8 0x.. (the locator's scene), after t s)`, then 2 s after the update took it `[bt] partner kill applied loc .. (id
  .., field ..; from the host|guest, reason .., cause ..; d m from you, +0x3A8 0x..): death edge seen (field killed +1), list a
  -> b`. The applied kill's own death edge is logged here as `kill here: ... not sent: a partner kill applied here`.

Op (hidden runs, a sandboxed save): `bt_sync 7 <hi16> <lo16>` (e.g. `7 0x40AB 0x1A93`; `0 0` = the nearest live gazer) arms a
real kill of that gazer here, tagged a test: `[bt] test kill loc ..: armed`, its death edge goes as KILL (cause "a test"), and
2 s later `[bt] test kill loc ..: applied here, death edge seen (field killed +1), list a -> b`.

Status (`bt_sync 0`) adds after `bad N, stale N, unsent N`: `trouble sent a got b, gzst sent c got d, kill sent e (not sent f)
got g (applied h, refused i, pending j), world events lost k`.

Must-NOT (plan section 4), as built: nothing received in S1 changes the game; S2 writes only the four stores of the game's own
rain-gone kill, to this game's own copy, and never on a real-save guest. No GameOver flow, no message aimed at Sam or the
puppet, no pull, drag or BB stress, no crater, no catcher is added for the partner.

Open:
* Not yet run in a game: both scenarios are new.
* The host's apply needs the enemy sync's GUID print on both games (`esync::Gate().guids`). With enemy_sync off, or before its
  print is done, a guest's kill is refused ("another world").
* The natural trouble readings (the hunter area, the caught bit 0x2000000, an active catcher record) have not been seen in a
  two-game run; only the test sequence is gated. The catcher class is 0 (P12 not done). PULLED is not sent (P11 not done).
* A natural player kill has not been relayed in a run (only the test kill); the killer id and the stats reasons come from the
  code.

### S2 review fixes (round 30)

* **The armed gazer must still be the same one.** `btworld::ArmKill` takes the gazer's actor id (+0x08) and keeps it with the
  slot. The detour reads +0x08 again (a guarded read) before the kill. If it changed (the actor was freed and another made at
  that address), nothing is written and the outcome is "stale" (-3): `[bt] partner kill loc ..: not applied: refused in the
  update: another gazer at that address (its id changed)`.
* **A load takes armed kills back**: an armed partner kill is disarmed when a load starts (`[bt] partner kill loc ..: not
  applied: a load (disarmed)`), and the test kill too (`[bt] test kill loc ..: not applied (a load: disarmed)`).
* **A lost outcome ends the wait**: when the update took the kill but its event was dropped (the ring of 32 was full), the kill
  is finished after 12 s: `[bt] partner kill loc ..: not applied: its outcome was lost (the event ring was full)` (and
  `[bt] test kill loc ..: not applied (its outcome was lost: the event ring was full)`).
* **A kill goes only to a partner that applies kills** (cap 0x80): else `[bt] kill here: ...: not sent: the partner does not
  apply kills (its bt_kill, or its real save)`.
* **The test kill's "nearest" gazer** (`bt_sync 7 0 0`) is the nearest one the kill can take: a dying one, or one with flags
  0x9, is skipped (KillGuard would refuse it in the update).
* **No trouble toast with the markers on** (S1 above).

### S2 fix: +0x3A8 no longer refuses a kill (round 30)

The first two-game run refused every partner kill: "a scene owns the gazer here (+0x3A8 set: a mission group)". The guess
behind that guard was wrong.
* **What +0x3A8 is.** It is the scene that owns the gazer's own locator, here the BT field's scene (bt211_01). The gazer
  virtual FUN_142994B40 (vtable slot 0x143DA5820) clears +0x3A8 and +0x3B0, then, when the gazer has a locator ([actor+0x18],
  a DSGazerGameActorLocator), sets both to [locator+0x80], the locator's scene. A gazer spawned without a locator keeps
  +0x3A8 at 0 and gets the nearest area of the gazer manager in +0x3B0. Only the reset path and the constructor write 0 to it.
* **So every placed gazer has it.** The kill's field accounting (0x1429A3212) reads that same locator scene and skips the
  field record when it is null, and the mod keys gazers by their locator. Every gazer the relay can match has +0x3A8 set. The
  host's own test kill never looked at +0x3A8, and it applied on such a gazer.
* **What the game does with it.** The update asks whether that scene is active (the timefall test, 0x14299559E), needs its
  byte +0x2E8 to be 1 before an idle gazer wakes (the byte-checked site 0x142995BF9), and scripts reach a scene's gazers by
  comparing it (message 0x58305569 turns on their respawn). None of this makes it a mission group.
* **The change.** `btrules::KillApplyGate` no longer refuses on it, and bt_sync no longer refuses a kill when the +0x3A8 byte
  check fails (that check only names the read now). The value is still read and logged: the armed line says `+0x3A8 0x..
  (the locator's scene)`, or `(NOT the locator's scene: logged only)` if it differs from [[actor+0x18]+0x80] (that would mean
  a re-used actor, which ArmKill's actor id check already stops), or `(unread or 0)`.
* **The test.** two-games-bt-kill now waits for the armed line with +0x3A8 set and equal to the locator's scene, on the guest
  in leg 1 and on the host in leg 2, before the applied line. A refusal or an unequal value fails it.

## 25. Round 31 stage 0: the probes

`native/mod/bt_probe_r31.cpp` / `.hpp` (shared helpers `bt_probe_internal.hpp`), reached from bt_sync's `bt_probe` for ops 15
and up. These are research tools for the round 31 BT features (the forecast on the guest, rain spots, the hunt and PULLED, tar,
the gazer mirror, the voidout blast, craters, catchers, the sky, the kill look). Nothing here changes normal play: every op is
refused outside hidden runs, and nothing is installed or called before one of them. The full list of ops and their arguments
is in [debug-actions.md](debug-actions.md) (Bt probe).

The rules:
* `bt_probe` now takes up to 5 numbers (op and four arguments). The action line's numbers stop at 1e9, so op 36 takes a
  reason code (0..3) instead of the raw hash.
* The ops marked (s) need a sandboxed save: 18, 19, 22, 23, 25, 26, 29, 30, 33, 34, 35 and 36.
* The byte checks run on the first op: 94 code sites, 29 rel32 call targets and 13 data constants in 13 groups (`[bt] r31
  probe byte checks: n/n ok; ...`). A failed group refuses only its own ops (`[bt] r31 probe byte check FAILED: ...`). All
  of them, plus three constants the code relies on (139 checks), were checked against ds.exe before the build; no address
  had to be guessed.
* Reads are guarded and game writes go through WriteProcessMemory. Game calls run under SEH on the game thread (a fault logs
  FAULTED instead of crashing).
* The detours are pass-through: they count, copy into a lock-free ring that the Tick drains, and use atomics only. An
  emergency stop sends every detour straight through and ends every op at once, in the stop itself (after a tick fault no Tick
  runs again): the forecast restore, the tar record, the fade and the blast ref, the sky bit and the spot's guard page. A load
  ends every op but 35.
* Each op that changes the game puts it back: 18 lets the job regenerate the region (or writes it from the Tick when the job
  does not run), 19 removes its guard page, 26 removes its record, 29 restores the effector's fade, 34 clears the sky bit.
* 35 is a real voidout, so it is the last step of a run only. 27 (the echo role's hunt mirror) is not built.

What the maps had wrong (read again in ds.exe while building):
* The forecast slot is read at 0x142E0C4D6 (`movsxd r8, [rcx+0x64A0]`). The hash constant 43758.5453 is a double at
  0x143DB73E0.
* The gazer actor's vt+0x10 only copies into actor +0x28 / +0x40, so op 23 turns the gazer's entity with TrySetTransform.
* A tar mesh record is 0x20 bytes: f64 position, f32 radius at +0x18, f32 height at +0x1C. The mesh list is +0xC0 / +0xD0
  and the circle list +0x60 / +0x70.
* The kill stats path (stat 0x79 / 0x7A) has no killer check. The territory position is at +0x20. [param+0x50] is set as soon
  as the +0xD0 list is non-empty (mov bl,1 at 0x14280AF41, before any inside test), so it is not an inside cue (review).
* [param+0x848] is the per-update tar max: the locomotion writes it (0x14280AFCF), folds it into the smoothed +0x844
  (0x14280B054..0x14280B0A1) and clears it at 0x14280B0C7 on every path, so a Tick reads 0 there. Ops 25 and 26 read +0x844
  (review).
* A rain spot is 0x30 bytes: cell x / y floats, radius in cells at +0x10, life at +0x18, owner at +0x20, kind at +0x28. The
  spot update only compares the owner, it never dereferences it.
* [comp+0x160]+0x90 is an int32 index (movsxd at 0x1429D66F6), not the agitation: ops 20 and 22 read the float
  [[comp+0x198]+0x58] + idx*0x30 + 0x20 (0x1429D66D6, 0x1429D6701, 0x1429D670C) and log the index with it (review). Op 26's "fact in_tar" is the count of FUN_1426EC610 calls. Op 31 does not
  read whether a territory's unit is loaded (that needs a game call nobody has checked yet). Op 35 calls
  FUN_14299B1B0(mgr, Sam, 1, 0).

The scenarios (one batch):
`pwsh -File tools\testenv\Run-Batch.ps1 -Scenarios bt-r31-probe-a,bt-r31-probe-a2,bt-r31-probe-a3,bt-r31-probe-b,bt-r31-probe-b2,bt-r31-probe-b3,bt-r31-probe-b4,two-games-bt-weather-probe -SeedSaves complete-100 -GuestSeed profile-only -Id round31-s0`.
The design planned two 600 s runs, but the harness caps a run at 360 s, so they are split:
* `bt-r31-probe-a`: 16 (install), 15, 17, 20, 21, 24, 28, 31, then 18 heavy rain and 18 sun. No dev_weather.
* `bt-r31-probe-a2`: 18 sun then 18 heavy rain for 90 s (the comeback), then 19 rain and dry spots.
* `bt-r31-probe-a3`: dev_weather 1, then 20 (one dump), 34, 23, 16's counts, and 22 (both variants) last.
* `bt-r31-probe-b`: dev_weather 1, 32 for the whole run, 25 0, 25 1 with 24, 26 on list 0 and list 1 (Sam is walked out
  30 m and back with dev_goto).
* `bt-r31-probe-b2`: 16's counters, five blasts (29), two craters (30) with 28, then 32 on, 33 bring, 31, 33 kill, 31, 16's counts.
* `bt-r31-probe-b3`: 36 with codes 1 and 3, a crater (30), a save, a reload of the run's newest save, then 28 and 15.
* `bt-r31-probe-b4`: 35 alone. No optional step (a failed one fails the run): one bounded wait on `[bt] void real: done (..)`,
  which the probe always writes within 150 s.
* `two-games-bt-weather-probe`: 15 on both games three times, 60 s apart, then the host's dev_weather 1 and 15 again.

The unknowns and the line that answers each:

| Unknown | Op | Line to read |
|---|---|---|
| The job thread | 16 | `[bt] threads FUN_142E183F0 (the forecast job): tick N, other M`, and `[bt] wx job state at 17CF0: ...` |
| Whether the guest write sticks | 18 | `[bt] wx apply +t: eff0 e raw x at Sam` (e stays the state) |
| The rain-gone comeback | 18 (a2) | `[bt] wx apply gazer loc L: +0xCC 0x01322187 +0x180 h` under sun, then health back or new actors under rain |
| Spot expiry and the owner key | 19 | `[bt] wx spot +t: ... ours yes/no life l` and `[bt] wx spot owner: never touched` (or `TOUCHED`) |
| The regionmap and mask on both games | 15 two-games | both games' `[bt] wx2: slot s mask M ...` and `[bt] wx2 here: region r raw x` |
| The hash | 17 | `[bt] wx hash: n regions, m slots, k mismatches (.. truncation-shifted s, golden lines g)`; the golden vectors: `[bt] wx golden: T .. region .. type .. slot .. game ..` |
| Gazer mirror visibility (ARMED) | 22 | `[bt] gz mirror +t loc L: ... vis +0xB0 v` and the screenshots |
| The agitation var and the writhe | 20 / 22 | `[bt] gz dump loc L: ... agit a (graph var idx i)` and `[bt] gz mirror +t loc L: ... agit a (idx i) (+0x80 1 +0x7C 10.0)` (a moves with the writhe; i stays) |
| The yaw write | 23 | `[bt] gz yaw loc L: entity yaw a -> b, next frame c` (c == b) |
| The action whitelist | 21 | `[bt] gz action 0x..` lines and `[bt] gz trace done (...)` |
| The hunt end reason | 25 | `[bt] hunt end: caller <e29e0, e5d50, c6cf0, d9080 or other> site 0x..`, or `[bt] hunt self done (30 s): end seen no` (the hunt outlasted the window) |
| PULLED fields | 25 v1 / 24 | `[bt] hunt self +t: hands .. pull ..` and `[bt] crowd i: ... +0x8B8 ...` |
| The tar list and its side effects | 26 | `[bt] tar rec +t: inside yes/no (..), +0x844 v (+0x848 raw), list non-empty +0x50 .., fact in_tar ..` and `[bt] tar rec out (..): .. +0x844 max inside a, outside b` (a rises and b stays near 0: the record makes tar; cargo: the screenshots) |
| The effector GUID and the fade | 29 | `[bt] fx effector res .. guid@+0x08 .. match m, +0x28 FadeStart +0x2C FadeRange`, `[bt] fx effector inst .. w v`, the screenshots |
| The crater record path | 30 | `[bt] crater add +9 s: gen g ..., active a entity 0x..` |
| Crater persistence | b3 | `[bt] crater: n records` before the save and after the reload |
| The gazer-voidout crater | 35 (b4) | `[bt] void real: done (<how>, ..)`: after `[bt] void real: after the respawn:`, the crater lines (or the `no load` / `Sam not back` path) |
| The catcher class and edges | 31 / 32 / 33 | `[bt] cat rec i: type t ...`, `[bt] cat notify id .. hash 0x..`, `[bt] cat bring: record n (was m), type t` |
| The drop total | 32 | `[bt] cat drop at (..) param 0x.. total n` |
| The sky | 34 | `[bt] sky +t: 6508 v 6518 0x..` and the before / during / after screenshots |
| The kill look | 36 | `[bt] kill look loc L reason r: death anim (screenshot), stats d ...` |

### 25.1 The first batch (2026-11-27, runs `20261127-205038` .. `-210425`)

Three of eight passed (b, b2, b4). Every run's byte checks were 139/139, except two-games (138/139: see the fixes). Results:
* **Forecast job (16): settled.** The job FUN_142E183F0 ran on worker threads in all 2854 calls (`tick 0, other 2854 (threads
  8+)`); its pre-job FUN_142E17CF0 ran on the game thread (2854 calls). Zero of 2854 is not "never": WX's detour must use
  atomics only and be safe on any thread, as designed. Other job functions did run on the game thread now and then (crowd
  update B E5D50 tick 1 / other 992, the gazer AI action C49D0 tick 5 / other 254), so hooks there must be safe on both.
* **Region map on both games (15): settled for one read.** Host and guest had the same slot (2), mask, clock, grid hash and
  region map, and all 63 forecast rows were identical. Only the sampled values (hold, frac, rain) differ. So the forecast is
  the same on both games when the clock and save match; WX still has to send the rows, because a guest on another save or
  clock would not match. Reads 2 and 3 and the read after dev_weather were not reached.
* **Hunt end (25): settled.** The game's own hunt ended from crowd update B (`hunt end: caller e5d50 site 0x1429E6D32`), on a
  worker thread. With the crowd flag written (variant 1) the hunt did not end in 30 s; that leftover hunt (hm+0x140) cleared
  about 0.14 s after op 26 moved Sam 29 m away (goto at 65.875, hm140 0 at 66.016).
* **PULLED (25 v1 / 24): not seen.** The hunt's hands, pull and grab (hm+0x00/+0x04/+0x10/+0x14) and the crowd's
  +0x230..+0x244 stayed 0 in all 112 samples, and no hands show in the screenshot. What moved: the crowd's member count
  c+0x2B0 (printed as "hands" on the `[bt] crowd` line, 0-3 over 120 samples) and the hunt-self "members" (1-2). No grab
  happened, so PULLED's fields are still unproven.
* **Tar (26): settled.** A record we add makes tar on its own, and the record was removed cleanly. Health stayed 1000.
  * Rise inside: list 0 (mesh) went from 0.012 to 1.000 in about 18.5 s; list 1 (circle) reached 0.80 in 3.3 s, and on
    re-entry went from 0.03 to 0.999 in about 13 s.
  * Fall outside: list 0 about 0.9 s (goto at 65.875, 0.000 at 66.750), list 1 about 0.35 s.
  * The summary's "outside" maximum (1.000 on list 0, 0.610 on list 1) is a one-sample lag: the first sample after Sam left
    still reads the inside value. It is not the leftover hunt; a summary should skip about 1 s after Sam leaves.
  * The in-tar call FUN_1426EC610 (the gazer fact): on list 0 it counted only while op 25's hunt was still up (1 to 109),
    then a 19-call burst at re-entry (72.5 to 73.0, while +0x848 read 1.0), then stayed flat at 128 for 18 s inside. On list
    1 it rose steadily (1 to 695) while Sam was inside. So list 0 does not keep the gazer fact going and list 1 does, which
    supports preferring list 0. Stage 4's "hm+0x140 stays none" gate must allow for that short burst at entry.
* **Voidout blast (29): partly.** The blast alone never reached the GameOver flow (flow calls 0, health 1000) at 300, 600 and
  1000 m. The screen went fully white at +2 s and +5 s at every distance (the base blast's flash). The effector was created
  once per blast, but the GUID was read at the wrong offset (it starts at +0x08), so the fade was never written and the
  fade test is still open. "ref released no": the probe passed a single 8-byte slot to the game's ref functions, which use a
  24-byte node, so the add wrote past it. Fixed.
* **Crater add (30): settled.** The pending-list add was a record with an entity by +9 s (the first check), at the spot, r 40.
  IsDisableCrater (flags 1) gives a record with no entity.
* **Catcher (31 / 33): partly.** The bring made three type-1 catchers and the spawn notify 0x63db9ed5 was seen. The records
  went from 3 to 0 by themselves within 15 s, so the kill found nothing. bt_sync's census reads the same record list and agreed
  (catchers 3/3, then 2/2 at 146.0, 1/1 at 149.1, 0/0 from 150.1; its `catcher 0 actor 0E002 ACTIVE` at 149.1 is a slot
  change as the list shrank, not a live actor), and no catcher shows in the 20 s screenshot. The cause is open: the list may
  be only a spawn queue, or the catchers despawned (Sam was about 160 m from them, 236 m from the territory). A probe must
  read the three ids' components / entities after the records drop. The drop total was not reached.
* **Real voidout (35): partly.** The flow ran (flow calls 1) and the GameOver showed the game's Load menu (it lists Checkpoint
  and Autosave entries); nothing was chosen, so there was no load and no respawn in 120 s, and the GameOver flow added no
  crater record in that time. The load path is untested. The rerun's `pad A` loads the top entry, a Manual Save from
  2024/10/24 that predates the voidout, so "0 records" after it cannot tell "no crater from a gazer voidout" from "the save
  predates it", and that respawn is not the game's checkpoint respawn.
* **Not reached:** the hash (17, so no golden lines yet), the forecast write (18), spots (19), the gazer dump, trace, mirror
  and yaw (20-23), the sky (34), the kill look (36) and crater persistence (b3).

What failed and what changed for the rerun:
* `waitnew` only sees lines written since the previous step started, so a second `waitnew` after an op that logs at once
  always fails (a, two-games). Each such op now gets one `waitnew` right after it; two-games sends 15 to each game separately.
* a3: op 22 said the nearest gazer (58.9 m) had no DSGazerComponent; that message also covers "no entity at actor+0x68",
  so which one is unknown (stage 5's apply waits for the rerun's `[bt] gz pick:` line). Op 22 now picks the nearest gazer beyond 40 m that has one, op 23
  the nearest with an entity, and both log the nearest one skipped (`[bt] gz pick: ...`). The scenario dumps the gazers (20)
  first, and runs 34, 23 and the counts before 22.
* b3: op 36 refused because the local player id is 0, which it treated as unknown. The local Sam's id really is 0 (bt_sync's
  own "me 00000" lines). Op 36 now reads the id itself (the same registry call as bt_world) and accepts 0; a killer of 0 is
  written through `btworld::kKillerZero`. Note: btrules::KillRelay also treats id 0 as "no player" (see the findings).
* two-games: bt_sync's voidout hook puts a jmp on the voidout's first bytes, so the void byte check failed there (ops 29 and
  35 off, bt_probe 11's crater group too). The check now accepts our own hook: the jmp must lead to bt_sync's detour, the moved
  bytes are compared in MinHook's trampoline and the rest in place.
* b2: the GUID is read at +0x08 and the log shows FadeStart / FadeRange; the blast's ref uses a 24-byte node; the catcher is
  killed right after the bring, with the catcher log and the thread counters on.
* b4: A is pressed on the Load menu until the load begins.
* a2 failed on the Steam offline dialog (no code change).

**The rerun** (runs `20261127-215040` .. `-220817`): 6 of 8 passed, and 139/139 byte checks passed on both games.

Settled:
* **Threads.** The forecast job, catcher tick, notify and effector creator run on workers.
* **Forecast rows.** A written row sticks for 60 s with 0 skips, but the regeneration restore does NOT bring the guest's
  own forecast back (eff0 keeps the written value). WX now saves the guest's rows and writes them back.
* **Both games.** The region map is equal on both games, but the guest does not follow a change on the host, and the slot
  timeline drifts (WXROW's clock field carries the slot phase). The drift shows at read 3, before any change: between reads
  2 and 3 the host's clock moved 28 and the guest's 60, and mgr238, +0x6508 and climate already differed (so a guest's
  "mgr238 1" cannot prove WX worked). The host's "last 430354 -> 430420" afterwards is dev_weather's own kForecastReset, not
  drift.
* **The hash.** 119 / 2016 slots mismatch, so kForecastGolden is not filled and WX sends rows.
* **Spots.** Life 10 s, gone at 0, owner never touched. A dry spot un-arms gazers, so it is never mirrored on a real save.
  The kind-2 spot ran only in rain op 18 had already forced, so rain from a spot in a dry region is not shown (stage 3's
  gate has a dry-region leg).
* **Hunt end.** It comes from crowd update B; PULLED was never seen, so it is set only by test op `bt_sync 8`.
* **Tar.** The hm+0xC0 / +0xD0 list gives the tar feel (+0x844 to 1.0) with 0 in-tar fact calls.
* **The flash.** The effector fade 150/450 removes the flash at 600 m and beyond and keeps it at 300 m.
* **Craters.** The crater add works. Whether a gazer voidout makes a crater is **still open**: b4 again loaded a save that
  predates the voidout (the clock after the respawn is the start state's 430354), so its 0 records rule out only a crater
  added before the reload. b4 now forces a checkpoint save before the voidout and continues from it.
* **Catchers.** They vanish 12-16 s after a far spawn (rerun: 147.6 / 150.6 / 151.6 after 135.6), with the edge hash
  0x2FC57393; FUN_142A928C0(1) does not kill them, and no drop was reached.
* **The kill look.** Both reasons set the dead bit 0x8 and count in the field; 0x5414860D changes no stats and 0x74FB05EE
  credits the local player. The death animation is **not** shown: the two targets were unrealized gazers under sun (58.9 m,
  81.9 m; no entity), the screenshots show only Sam, and "death anim (screenshot)" is fixed text in the probe's line.
* **KillRelay.** The player id really is 0, so `player_id != 0` stays and test rows were added.

New ds.exe facts:
* A gazer has an entity and a DSGazerComponent only in state 2.
* State 2 needs ARMED (rain) and this game's player within [[actor+0x10]+0x80]+0x70, about 50 m (kept to 60 m; score at
  0x142995C94). A gazer sensing its player is state 0 with NEAR.
* Flag 0x1 means realized (0x1429956A8), not dead; the dead bit is 0x8 (health +0x180 <= 0).
* Stage 5's mirror therefore needs a realized copy, the receiver 25-60 m from the gazer in rain.

Still open:
* a3: no gazer was realized at 59 m. The scenario now walks to 29.6 m and 46 m, and op 20 logs the realize range.
* b3: coop_session 5 needed a host session. In a hidden solo run with the save redirect it now calls the pause menu's Load
  itself.
* The sky write works but showed no change in rain.
* b4: the gazer-voidout crater (above).

Review fixes before the next rerun: op 22 now re-checks state 2, the picked entity and the component's back pointer before
every write (leaving state 2 frees the entity and DSGazerComponent while the actor id stays, and a WriteProcessMemory write
does not fail on freed heap), and writes the gazer's own +0x80 / +0x7C back at the end, keeping the drops on until they read
back (`[bt] gz mirror back loc L after n s: .. back yes`). BlastGate drops partner blasts nearer than 300 m on a real-save
guest until a near-blast leg (0 / 30 / 90 m, dev_god 0) passes: probe 29 tested only 300 m and beyond, under dev_god 2.

**Rerun 2** (runs `20261127-230816` .. `-231201`): 3 of 3 passed, and no build stage waits on a probe any more.
* a3: gazer 40AB1A93 realized at 29.6 m and stayed realized at 48 m (realize range 50 m). The agitation graph var (idx 38)
  went 0 -> 1.0, and the gazer's own +0x80 / +0x7C read back (`back yes`, both mirrors). Kind 2 sets the react bit 0x10, and
  the game rewrites kind every update. The yaw sticks (90 -> 135). An idle realized gazer sends only action 0x68A02F9F, so
  there is nothing to whitelist. Clearing ARMED hides the gazer (+0xB0 0.00 for 18 s) and lets it drift 3.3 m: never clear
  it. The screenshots never framed the gazer, and a "Lou's stress level" notice on two shots is unattributed. The stage 5
  gate aims at the partner's body and compares against a control leg.
* b3: a crater record survives a save and load (same position, radius, gen and yaw, new entity). Kills persist too.
* b4: a gazer voidout followed by a checkpoint continue leaves 0 crater records. In ds.exe the pending-list grow
  FUN_142A6A260 has only two callers, the catcher annihilation FUN_142A003D0 and the save reader. So CR sends only catcher
  voidouts, and a gazer voidout is a blast only.
* Sky: the +0x6518 bit 0 is read only at 0x142E1D6B3, where it forces +0x6508 = 1. In rain +0x6508 is already 1, so the
  write cannot show there. It gets a solo gate under sun, and is dropped if nothing changes.
* Kill look: rerun 2 again hit unrealized gazers, so the death animation is still unproven. The stage 8 gate kills a
  realized gazer on screen.

## 26. Round 31: full BT sync

Round 31 makes the two games share what the BTs do, not only the field state of section 21. The partner's weather, the rain
over a hunt, the tar of a hunt, a gazer reacting to the partner, a voidout's blast and crater, a catcher's rise and fall, the
look of a partner kill, a field's respawn and the tarred sky: each is a small module under native/mod (bt_<x>.cpp, its pure
rules in bt_<x>_rules.hpp, its tests in tests/bt_<x>_tests.cpp) on top of bt_sync's BTS1 relay (link channel 6). bt_sync only
routes: each module's caps go into the hello, BTS1 types 9..16 go to its OnMsg, the world edges to OnWorldEvent, the TickCtx
to Tick, the test ops `bt_sync 8..13` to its Command, and EmergencyStop to its EmergencyStop. Section 25 holds the probes
(bt_probe_r31.cpp) whose proven calls, byte checks and SEH wrappers the modules copy.

The rules every module keeps:
* A guest on her own real save (host_save=0) gets nothing written to her world beyond cosmetic effects (a mark, a turned
  gazer, a played blast far away). Nothing goes to the game's servers.
* Every game call runs on the game thread under SEH; reads are guarded; writes use the guarded write helpers.
* Every site is byte-checked before first use. A failed group turns off only its own feature, with one log line.
* Whatever a module put into the game is taken back on a load, link loss, the partner gone, the feature turned off, and
  EmergencyStop (which runs at once after a tick fault: no later Tick comes).

| Feature | Module | Key (as built) | After its gate | Gate scenarios |
| --- | --- | --- | --- | --- |
| 26.1 weather | bt_wx | bt_weather=1 (sent, compared) | 2 (applied on a sandboxed guest) | two-games-bt-weather, -realsave |
| 26.2 hunts, rain spots | bt_hunt | HUNT on with bt_sync; bt_rain=0 | bt_rain 1 | two-games-bt-trouble, two-games-bt-trouble-dry |
| 26.3 tar felt | bt_tar | bt_tar=0 | 1 | tar-feel-echo, two-games-bt-trouble-tar, -realsave |
| 26.4 gazer mirror | bt_mirror | bt_gazer_mirror=0 | 1 | two-games-bt-gazer, -realsave |
| 26.5 voidout, crater | bt_void | bt_void=1 (the blast) | no change (2 = 1 this round: CR DROPPED) | two-games-bt-void, -void-crater, -void-realsave |
| 26.6 catchers | bt_catcher | bt_catcher=1, bt_crystals=0 | no change | two-games-bt-trouble-catcher |
| 26.7 kill look, respawn, sky | bt_extra | bt_kill_look=0, bt_respawn=0, bt_sky=0 | 1 each, if its gate passes | two-games-bt-kill-look, -kill-respawn, -realsave, bt-sky-sun |

As shipped (v0.45.0, after gate batches 1..4 of 2026-11-28): bt_weather=2, bt_rain=1, bt_tar=1, bt_gazer_mirror=1, bt_void=1,
bt_catcher=1, bt_kill_look=1, bt_respawn=1 (config.hpp). Dropped this round: CR, the crater record (bt_void 2 acts as 1; it
made a mission-progress server write on the guest, 26.5), RW crystals (bt_crystals=0) and the sky (bt_sky=0: the tarred sky
moved each colour channel by less than 10, under the sky's own drift). The gazer of the mirror and the kill look was never
visible in a hidden run's shots (BTs show only while scanning); both pass on their log lines. Tar and cargo: the 5 worn pieces of
tar-feel-echo wear the same with no tar at that spot (run 20261128-075827: leg B -837.474, leg C -836.074 over 20 s), so the tar
adds none; kRealSaveOk stays false all the same (a real-save guest never gets a tar record).

The test ops (hidden runs only; [debug-actions.md](debug-actions.md) "Bt sync"): 8 bt_hunt, 9 bt_void, 10 bt_catcher,
11 bt_extra, 12 bt_tar, 13 bt_mirror. The host_save=0 legs: a hidden run always redirects the saves, and testenv refuses an
added host_save line, so `bt_test_real_save=1` (a guest in a hidden run only; config.hpp) makes bt_sync's SandboxedHere()
false: RealSave(), TickCtx.real_save and the hello (no kCapResetApply) then say "her own real save". It only ever takes writes
away. Some modules also keep their own stand-in op (`bt_sync 8 -1 1`, `9 1 4`, `11 2 1`, `12 0 1`, `13 1`), which tests only
that module's gate.

Integration notes (round 31): the tar marker's ring takes the hunt's own radius (bt_hunt's TarRingRadius, 3..30 m, smaller
while PULLED; 6 m when none); TROUBLE's catcher mark gives way to bt_catcher's while bt_catcher shows a partner catcher (one
catcher key in bt_markers); the host's crater gate reads bt_sync's FIELD compare (internal::RecordsEqual()).

The partner counts as gone (WorldEvent::partner_gone) when the link is up but the partner's SEH1 beacon is older than 12 s.
The beacon goes every 5 s, so the first gate batch's 5 s limit read an on-time beacon as "gone" now and then (bt_hunt,
bt_wx, bt_mirror and bt_void all logged a spurious "partner gone"). 12 s is two missed beacons.
A reconnect clears the partner's beacon, and the partner's BTS1 hello comes back before the first new beacon. With no beacon
yet on this link session, the partner counts as gone only 12 s after bt_sync first sees the partner on it (run
20261128-010942: `[link] CONNECTED` at 91.656, a spurious `wx: not applied: partner gone (held for 10 s)` at 91.672, the
first beacon at 95.687). Before, every reconnect gave bt_wx a 10 s hold and bt_hunt, bt_mirror and bt_void a "partner gone".

### 26.1 Weather (WX: the host's forecast on a sandboxed guest; bt_wx)

**What it does.** Both games keep their own weather forecast: per region, 32 slots ahead of rain or sun (the "eff" row). The
two forecasts drift apart, so the host's rain was often the guest's sun. With WX the host sends its forecast rows, and a
sandboxed guest (her saves redirected: host_save=1) plays the host's forecast for as long as the link holds. When the link or
the partner goes, or a load starts, the guest gets her own rows back exactly as they were. A guest on her own real save
(host_save=0) is never written: she only compares and logs. Nothing goes to a game server.

**Module.** native/mod/bt_wx.cpp / .hpp (st::bt::wx), the pure part in bt_wx_rules.hpp (st::btrules::wx), on the shared
codecs in bt_rules.hpp (WxSchedule, WXROW, WXBEAT, WxAssembler, WxApplyGate). Config `bt_weather=0|1|2`, built **1**:
* 0: off.
* 1: the host sends its rows; both games send beats; the guest compares only.
* 2: a sandboxed guest also applies them. It needs bt_sync 2 as well; at bt_sync 1 it compares only.

Flip the default to 2 after the gate `two-games-bt-weather` passes.

**Caps.** kCapWx 0x100: this game takes part. The host sends WXROW and WXBEAT; a guest sends WXBEAT, so the guest offers 0x100
too. kCapWxApply 0x200: a sandboxed guest at bt_weather 2 and bt_sync 2 applies the rows. A failed byte check offers 0.

**The weather system** ws = [0x147BF83B8] (its RIP load at 0x142E1FE34 is checked).
* slot: i32 at +0x64A0 (1..3); region mask: u64 at +0x48; clock: f32 at +0x64A8; last: f32 at +0x64AC.
* instant grid: byte at +0x6515. Job state: [[ws+0x6998]+0x28]; 0 is idle and 0x7111BEEF is done.
* row r of slot s = ws + 0x8A0 + (s*0x40 + r)*0x5C. Fields: +0x00 type (never written); +0x04 / +0x08 window start / end;
  +0x0C base[32]; +0x2C eff[32] (the job's output); +0x4C..+0x54 forced; +0x58 bits.

**The detours** (MinHook, put in lazily once the partner's hello names WX).
* The forecast job FUN_142E183F0 runs on worker threads.
* The pre-job FUN_142E17CF0 runs on the game thread right before the job is queued.
* The detours make no game calls, allocate nothing and log nothing. They share data with the game thread through two seqlocks
  of atomic u64 words (this game's own rows, and the host's snapshot to apply). The saved rows sit behind a try-lock: a run
  that cannot take it skips once.
* On every game, after the job, the job detour copies this game's own eff rows into the "own" seqlock, at most every 250 ms.

**The host.**
* A new gen (the rows, the mask or the slot changed) goes at once as WXROW (BTS1 type 9) in 3 chunks of up to 25 rows, at most
  once a second. The current gen goes again every 10 s; that resend repairs a lost chunk and refreshes the phase.
* The WXROW clock field carries the host's **slot phase** = host clock - host last, clamped to 0..600 s, not the host's clock.
  The clocks drift between games (PF 5 read 3: +28 s against +60 s over the same minute).
* WXBEAT (type 10) goes every 2 s from both games. It carries slot, state, gen, clock, crc and the raw rain and region at
  Sam's spot. A host beat for the same slot, in any state other than loading, keeps the guest's snapshot fresh.

**The guest.**
* The assembler takes a snapshot only once all chunks of one gen are in and the crc matches. Her phase is anchored to her own
  clock when the snapshot arrives; a resend re-anchors it.
* The gate (WxGate) checks the real save first: a guest on her own real save gets "this game plays on its own real save
  (host_save=0)", whatever bt_weather says. Then WxApplyGate: bt_weather 2, the link up, not loading, a complete snapshot, the
  slot equal, the snapshot under 10 s old (WXBEAT keeps it fresh) and the mask equal. Otherwise hold, or restore if applied.
* After a "partner gone" restore, no new apply for 10 s.

**Apply** (in the job detour, before the original).
* The first time for a slot, it saves her own masked rows (+0x04..+0x5B, 0x58 bytes each) and logs eff0 at Sam's region.
* Each masked row then gets:
  * base[32] = the host's eff;
  * window start = her own clock - the phase; window end = start + 32*600;
  * forced = 0 and bits &= ~5 (bit 1, her own dry spots, stays).
* Only the parts that differ are written, through the guarded write helper, so a steady apply writes nothing.
* On the first apply, +0x6515 = 1, once.
* After the original, bit 0 of +0x58 (the shift's random roll) is cleared again.
* A slot change writes the old slot's saved rows back before the new slot's rows are saved. A new weather system (a load
  replaced ws) drops the saved rows unwritten.

**Restore.**
* It runs on link loss, partner gone, a load start, a stale snapshot, another slot, a mask change, bt_weather below 2, and
  EmergencyStop.
* The saved rows (+0x04..+0x5B of each masked row, eff0 included) are written back, but only into the ws they came from.
  This differs from the design's regeneration restore, which left eff0 at the written value (PF 3).
* Who writes it:
  * normally the pre-job detour (the game thread, the job idle), or the job detour before its original;
  * the Tick, under SEH, only when no detour wrote it for 3 s and the job state is 0 or 0x7111BEEF.
* EmergencyStop runs synchronously after a tick fault, so no later Tick will come.
  * It sets the detours to pass through and leaves them hooked, and allows no new writes.
  * The pre-job detour still writes a pending restore, even in pass-through.
  * If the pre-job hook is not in, EmergencyStop writes the rows itself, waiting at most 100 ms for the job to go idle.

**Byte checks** (once, before any hook). They are the probe's wx sites, copied from bt_probe_r31.cpp:
* the job entry, its jmp at 0x142E045A0, 0x142E0C4D6, 0x142E19BA3, 0x142E1FE79, FUN_142E0C6B0 and FUN_142E0C3F0;
* the RIP load 0x142E1FE34 -> 0x147BF83B8.

A failure turns WX off with one line. The pre-job site has its own check: a failure there drops only the pre-job hook, and
the restore then comes from the job detour or the Tick.

**Log lines** (each is rate-limited).
* `[bt] wx: bt_weather=N as the host|guest: ...; waits for the partner's hello` / `[bt] wx: off (bt_weather=0)`
* `[bt] wx: byte checks n/m ok; wx ok|OFF, the pre-job ok|off`; on a failure, `[bt] wx: r31 byte check FAILED: wx (<site>): wx off`
* `[bt] wx: partner hello (caps 0x..): WX on; the guest applies the rows | the guest compares only | the host sends its rows`
* `[bt] wx: hooks in: the forecast job FUN_142E183F0 (...), the pre-job FUN_142E17CF0 in|OUT; <what this game does>`
* The host: `[bt] wx sent: slot S gen G, N regions (K messages), crc C (phase P s)`
* The guest:
  * `[bt] wx: the host's forecast in: slot S gen G crc C, N regions, phase P s`
  * `[bt] wx: own rows saved before the first write: slot S, N regions (eff0 E at Sam's region R)`. E is the saved eff0 at
    Sam's region; the line waits for that region to be read (at most 10 s, then `? at Sam's region -1`), so it can come
    after the first `wx applied` line
  * `[bt] wx applied: slot S gen G crc C (first: instant)`, then `[bt] wx applied: gen G` per new gen
  * `[bt] wx restored: <why> (own rows written back: eff0 E)`, where E is the saved eff0 at Sam's region
  * `[bt] wx: not applied: <why>` (once per reason, at most every 10 s)
* `[bt] wx compare: schedule equal|DIFFER (k regions)|unknown (...); rain host x at host, here y at Sam; region host a here b; eff0 host c here d; mgr238 here m (gen G, <verdict>)`.
  It comes every 30 s, and at most every 5 s when the schedule verdict or a rain band changes. The bands are: below -0.5,
  -0.5..0, above 0, and not read. 99.000 means not read. mgr238 is information only, because it differs between the games
  with no change made (PF 5).
* Faults: `[bt] wx: N guarded writes failed`, `[bt] wx: own rows dropped, nothing written back: the weather system was
  replaced (a load)`, `[bt] wx: EmergencyStop: ...`.

Status line: `wx: host bt_weather=N gen G, sent R rows B beats, got B beats`, or `wx: guest bt_weather=N <verdict>; got ...;
applies A writes W skips K; saved yes|no; restores R`.

### 26.2 Partner hunts and rain spots (HUNT, PULLED, RS and the tar marker; bt_hunt)

**What it does.** When BTs hunt one player (the hunter area is up and the tar crowd is round her), the other player's game is
told. It logs the hunt, draws the tar ring round the partner and, with `bt_rain=1`, makes it rain round the partner in the
receiving game too. When a test hunt "pulls" her (the drag into the tar), the partner's TROUBLE marker says PULLED.

**Sender.** A two-game session (host or guest) with `bt_sync` 1 or 2 reads the hunter manager (hm = [0x147BECBD0]) at 20 Hz on
the game thread, with guarded reads only:

* the area at hm+0x140 is up;
* the local crowd comes from hm+0x50 (count) and hm+0x58 (list). Each comp is the entry minus 0x230, and it is local when comp+0x48
  is hm+0x140 - 0x20. Each comp gives the centre (+0x260, f64[3]), the radius (+0x278) and the members (+0x2B0);
* the gold byte is hm+0x244.

btrules::HuntTracker sends BTS1 type 11 HUNT (56 B) at about 4 Hz while the hunt is up, at once on a flag edge, and one CLEAR when
it ends. HUNT goes once the partner's hello offered cap 0x400, the hunt reads passed their byte checks, and no load is running. A
load, link loss or the partner gone ends the episode: a CLEAR goes on a load, while the link is still up.

**PULLED.** PULLED is sent **only** from the test op `bt_sync 8`, from 2 s to 6 s of it, with level 1.10, hands 1, strength
0.60 and the deep flag. The natural reading (hm+0x00 hands > 0, or the grab byte hm+0x14 != 0) has never been seen non-zero
(probe-findings 12). The sender logs that reading once per episode but does not send it. bt_sync's 1 Hz TroubleCensus asks
`hunt::PulledNow()`, so TROUBLE says PULLED for the same 4 s.

**Receiver.** btrules::HuntView logs UP once per episode, PULLED when its flag rises, and CLEAR once with the episode's length.
No HUNT for 3 s counts as a CLEAR. On each UP it calls `btmarks::Tar` (the tar ring round the partner; gold and test flags
carried). On a CLEAR it calls `btmarks::ClearTrouble` when the partner has no TROUBLE of its own.

**Rain spots (RS).** With `bt_rain=1` and `bt_sync=2` (bt_sync 1 only logs), the receiver keeps a kind-2 rain spot r 50 m on the
hunt's centre. The call is FUN_142E14F60(weather system, pos, radius, life, owner, 0); it takes the weather lock itself, and the
owner key is never dereferenced. The spot is refreshed every 2 s while the gate makes it. The spot has 8 slots, each with its own
static 16-byte owner key; bt_catcher's catcher spot shares them through `hunt::SpotWant` / `SpotDrop`. btrules::RainSpotGate
decides each refresh:

* **drop:** bt_rain 0, the source ended (a CLEAR, or no HUNT for 3 s), or a bad radius.
* **drop on a real save** (a guest with host_save=0), at any distance (review, safety 1): `this game plays on its own real save
  (host_save=0): a rain spot is timefall there`. A rain spot is real timefall at that place: her cargo, vehicles and structures
  inside it age or decay and her BTs there arm, which is world state in her own save, not a cosmetic effect (the same reason as
  WX and the dry spot). bt_hunt's SpotsOff refuses before any slot is booked, so the UP line says `rain spot: none (...)`; the
  catcher's spot gets the same refusal through `hunt::SpotWant`. The 3 s real-save life and the r + 110 m margin stay in
  bt_rules.hpp as a second lock only.
* **hold:** not playing (a menu or a load).
* **make:** in any other case.

Three rules this module adds:

* **The ARMED-gazer rule.** Before a slot's first spot, a gazer of this game's that is ARMED (flags 0x80000) within 150 m
  (horizontal) **holds** the spot. ARMED comes with this game's own rain, so the spot would add nothing there. The rule is not
  checked again once the spot is made, because the spot's own rain arms the gazers under it (the leg D pass line). An unarmed
  gazer (0x10004 under sun) never blocks a spot.
* All distances to a spot are horizontal, since the spot is a column.
* There are no spots from FIELD (it carries no rain state) and no kind-0 dry spots this stage.

The spot life is 10 s, or 3 s on a real save. After the last refresh the slot drains: the module polls the spot list (ws+0x90
count, ws+0x98 entries of 0x30 B: +0x18 life, +0x20 owner) at 1 Hz until its owner is gone. It gives up after 15 s ("still
listed"). Only then is the slot free again, so an owner key never names two spots at once.

On the first spot of a slot, and 10 s later, the module reads the raw rain level at the spot (FUN_142E0C3F0): "rain spot check
-0 s / +10 s". A dry region reads about -0.5 (region 43 under sun; a kind-0 dry spot about +0.45); the kind-2 spot about
-1.0, heavy rain -1.5. The first gate batch showed the spot working in the dry region: -0.5 before it, about -1.0 after, and
the gazers under it went ARMED about 6 s after the spot.

**Safety.**

* Every game call runs on the game thread under SEH: the spot call and the raw rain read, each copied from bt_probe_r31.cpp
  ops 19 / 25.
* Every site is byte-checked on first use, in three groups: hunt reads, spot, rain read. A failed group turns off only its part,
  with one log line. The spot call faulting turns spots off for the run.
* No game-server write. A real-save guest gets no rain spot at all (review, safety 1).

**Restore.**

* A load: every slot is freed (no refresh again), the test ends and the view resets.
* Link loss or the relay off: every slot is let go (no refresh again) and the view resets; link loss also ends the test. A slot
  that made a spot drains and stays watched (a read only) until its spot is gone, so "rain spot gone" still comes.
* The partner gone: only the spots are let go, the same way. The sender and the view stay: sending writes nothing to the game,
  and a partner that is really gone stops sending HUNT, so the view expires in 3 s. (Before, a spurious "partner gone" cut a
  test HUNT short with no CLEAR and dropped the drain watch, so "rain spot gone" never came.)
* EmergencyStop (an atomic, any thread, synchronous): no spot is ever refreshed again. Each spot dies within its life by itself
  (10 s or 3 s, probe-findings 4), so EmergencyStop needs no game call.

**Config.**

* HUNT has no key of its own: it is on with `bt_sync` 1 or 2 in a two-game session and the partner's cap 0x400.
* `bt_rain` (0 / 1) turns the rain spots on. It is built **0**, and flipped to **1** once `two-games-bt-trouble-dry` (leg D)
  passes. If leg D fails, RS is dropped and HUNT ships with the markers only.
* `bt_rain_cargo` (0 / 1, default 1; round 40 M6 G55; the launcher does not write it): whether a rain spot may wear this
  game's own cargo. A spot is real timefall here, so with 0 it is **held** (`bt_rain_cargo=0: our Sam is within its radius +
  110 m (his cargo would wear)`) while our Sam is within r + 110 m (`kSpotRealMarginM`) or his distance is unknown, and every
  spot gets the short life (3 s, `RainSpotLifeFor`), so one made far away is gone before he can reach it. 1 keeps round 31's
  behaviour. Unit-tested (`st_bt_rules_tests`); no hidden run with 0.

**Log lines** (each starts `[bt] hunt:`, and each is rate-limited: 12 lines a second, 30 for edges):

* Install / hello:
  * `HUNT on (bt_sync N; ...); rain spots off|on (bt_rain=N)`
  * `partner hello: HUNT both ways; rain spots here on|off (...)`
* Byte checks:
  * `byte checks: n/m ok; hunt ok|OFF, spot ok|OFF, rain read ok|OFF`
  * `byte check FAILED: <group> (<site>): <what>`
* Sender:
  * `HUNT sent[ (test)]: UP (episode N) at (x y z) r R m, hands, members, level, strength[, gold][, PULLED (deep)] (seq S)`
  * `HUNT sent[ (test)]: CLEAR (episode N, T s) (seq S)`
  * `HUNT NOT sent ...`
  * `HUNT episode N ended unsent (why)`
  * `natural pull read here: ...` (logged only)
  * `the hunter area is up but no local crowd was read`
* Test:
  * `test HUNT: episode N at (...): UP r 12 m, PULLED level 1.10 from 2 s to 6 s, CLEAR at S s`
  * `test HUNT done after S s`
  * `test HUNT ended (why)`
  * `real-save rehearsal on|off: ...`
* Receiver:
  * `partner hunt UP at (...) r R m, hands, members, level (episode N[, gold][, vehicle][, test]), you D m; rain spot: slot K | none (why)`
  * `partner PULLED level L (hands, strength, dir, episode N, deep, test)`
  * `partner hunt CLEAR (episode N, T s[, test])`
  * `partner hunt: no HUNT for 3 s (no CLEAR came): the hunt is taken as ended`
  * `a bad HUNT (n B) dropped`
* Spots:
  * `rain spot on|on again: hunt at (...) r 50 m, you D m (slot K, life 10 s[, real save|, real-save rehearsal])`
  * `rain spot held: <why> (...)`
  * `rain spot off: <why> (hunt slot K, n refreshes; watching the list for its end | it never made a spot)`
  * `rain spot gone: slot K (spots N) T s after its last refresh (hunt)`
  * `rain spot still listed 15 s after its last refresh ...`
  * `rain spot gone unverified ...`
  * `rain spot call FAULTED (...): rain spots off for this run`
  * `rain spot check -0 s|+10 s: raw V at the spot (...)`
  * `<why>: N rain spots let go, M watched until gone (...)` (link lost, partner gone, the relay is off) or
    `load: N rain spots let go, M no longer watched (...)`

**Status** (in the BT status line): `hunt: send <why|ok> (ep, up, clear, unsent[, TEST]); got N bad N, partner UP|none; spots
on|off|on (real-save gate): live, drain, made, held, gone`.

### 26.3 The partner's tar, felt here (TF; bt_tar)

**In plain words.** When the partner is caught in a BT hunt, their game sends HUNT (BTS1 type 11: the hunt's centre and radius,
from bt_hunt). With bt_tar=1, this game puts one tar record of its own at that place into the hunter manager's tar list, so
Sam sinks and slows in it as in a real hunt's tar. The record goes out when the hunt ends, and nothing else in the game is
touched. There is no hunt here, no BTs, no pull and no fact call; the game only reads the record.

**How.**
- The hunter manager is hm = [0x147BECBD0]. Its tar list 0 is a count at hm+0xC0 (cap 10) and ptr[10] at hm+0xD0, edited
  under the SRW lock at hm+0x130 (exclusive).
- The record is this module's own 0x20 bytes, alignas(16): f64 pos[3], f32 radius at +0x18, f32 height at +0x1C (2.0).
  The game's reader is FUN_1429BE1F0.
- Sam is inside when the 2D distance is under max(r-0.5, 1.0) and z is under pos.z+height. There is no lower bound.
  Sam's level is [Sam+0x54C0]+0x844 (smoothed); +0x848 is the per-update max.
- Probe 26 (PF 13) measured it: 0.84 in 3.7 s, 1.0 inside, 0 in-tar fact calls, health and game state unchanged, and a clean
  removal. List 1 is never used.
- The record's centre is the HUNT's centre (x, y, z). Its radius is the HUNT's, clamped to 1..100 m. A moved centre (> 0.5 m)
  or a radius change (> 0.25 m) is rewritten under the lock.

**The gate (bt_tar_rules.hpp FeelGate, in TarFeelGate's order).** No record goes in, or the one that is in goes out, when:
- bt_tar=0 here, or there is no HUNT source (bt_sync 2 with the partner's hello offering cap 0x400, or the hidden-run test op
  bt_sync 12);
- the hunt ended: a CLEAR, or no HUNT for 3 s;
- a load, or Sam rides as a passenger;
- this game is a real-save guest (host_save=0): refused while kRealSaveOk is false;
- the hunter manager is not ready (+0x138), the tar is more than 300 m away, the game is not being played, or the list is full;
- the link drops, the partner is gone, EmergencyStop runs, or the game takes the record out of its list (re-added after 1 s
  if the gate lets it).

**A real-save guest.** The record is world state, so a host_save=0 guest gets none at this stage. The guest logs "not felt"
with the cargo read across the hunt. kRealSaveOk (bt_tar_rules.hpp) is a one-line change once the gate's reads show
`cargo d 0.000` with at least one carried piece: the tar must not wear the cargo. The read that decides it is a clean one
(Sam does not move while the record is in: tar-feel-echo leg B, the two-game guest), with the no-record control at the same
spot at 0. Run `20261128-020913` (tar-feel-echo, every feel line passed) read `cargo d -632.983 (22 pieces)` across an
episode in which dev_goto moved Sam 8 m (5 m down) into a record 7 m above him: not yet clean, but not 0, so kRealSaveOk
stays false until a clean read and its control both read 0. The `+t` and record-out lines now carry the cargo read so far,
the most-worn piece and how far Sam moved, to show when the wear comes.

**Byte checks.** These are bt_probe_r31.cpp's tar group (kGTar, 8 sites), as they are. They run once, at the partner's hello
when it offers cap 0x400 at bt_sync 2 (bt_tar.cpp OnHello), or on the first tick of a bt_sync 12 test (the echo). A failed site turns bt_tar off for the
session with one line. The cargo read is the baggage manager [0x147BF4968] (shot_sync.cpp's check). If that check fails, the
feature still runs and the cargo text says n/a.

**Restores.** The record is taken out of hm+0xD0 under hm+0x130:
- on the CLEAR or the quiet hunt, a load start, link loss, the partner gone, or bt_tar off;
- on EmergencyStop (any thread, synchronous). The record is first moved 100 km down (its own memory, so never "inside"),
  then the lock is tried 50 times, 1 ms apart, and the record is taken out of the list.
- If the manager changed (a load) or the lock stayed busy, the record is moved down the same way and left. Its memory is this
  module's static, so the game's reader never reads freed memory.

### 26.4 Gazer reactions (GM: the gazer mirror, realized copies 25-60 m; bt_mirror)

**What it does.** Say a gazer senses your partner in her game (it is NEAR her, reacting to her, or holding her). If your own
game has a realized copy of that gazer 25-60 m from you, your copy reacts the same way. It agitates, takes her gazer's kind,
and turns toward her body. Its own FOUND and catch never fire from that. Nearer than the gazer's trigger radius + 5 m (about
25 m), your game's own gazer AI decides, as before. The mirror never starts a hunt or a GameOver in your game.

Config key: `bt_gazer_mirror=0|1` (built 0; flip to 1 after the `two-games-bt-gazer` gate passes). It also needs `bt_sync`:
at 1 it sends only, at 2 it also mirrors, and only in a two-game session.

**Realized copies only** (round 31 PF facts 1-3, rerun 2):
* A gazer has an entity and a DSGazerComponent only in state 2 (actor+0x24).
* State 2 needs rain (ARMED) and this game's player within about 50 m. It is kept to 60 m.
* A gazer that senses its own player is state 0 with NEAR.
* Flags +0x1B4: 0x1 realized, 0x8 dead (bt_rules.hpp kFlagRealized / kFlagDead; GzBits sets kGzDead from 0x8 only).

**Sender** (both roles, 4 Hz, game thread, reads only), from bt_world's census:
* It sends this game's gazers that sense this game's player (NEAR, react or caught, and not dead), nearest first, at most 6.
* ds.exe leaves NEAR (0x1000 in +0x1B4) set after its player walks away (first gate batch: GZST2 went on with the host 113 m
  away, so the guest's mirror never ended). So a sensing bit counts only while this game's player is within the gazer's
  trigger radius + 10 m (30 m when the trigger is unknown), by the module's own distance; the game's +0x204 is used only when
  ours is unknown. Out of reach the bits are cleared, so a return is a new rise and FOUND goes out again. Once per change it
  logs `[bt] mirror: sending loc L (field ..): flags .., you X m from it (game Y m, reach Z m)` or
  `[bt] mirror: not sent: loc L: <why> (...)` (out of reach (its sensing bit is still set), it no longer senses you, or its
  position is unreadable). bt_sync's own round 30 GZST census still trusts the bit as it is (not changed this round).
* GZST2 (BTS1 type 12, 16 + 36n bytes) carries for each one:
  * field, locator, state;
  * mode +0x1A8, kind +0x214, action hash +0x200, blend +0x20C;
  * the agitation (the graph var for a state-2 gazer, else 1.0 while it senses);
  * edges (FOUND / CAUGHT, kept 1 s);
  * the census position, the yaw, and the distance +0x204.
* It is sent only while the partner's hello offers cap 0x800. Nothing is sent when nothing senses: the receiver's 2 s quiet
  rule releases the mirrors.

**Receiver** (game thread). It keeps the latest entry per field and locator (16 entries). A gate runs at 4 Hz per gazer
(bt_mirror_rules.hpp `Gate`, which supersedes bt_rules.hpp's stage-1 GzMirrorGate) and checks, in order:
1. bt_gazer_mirror is on, bt_sync is 2, and no load is in progress.
2. An entry arrived within the last 2 s.
3. The partner's gazer senses her.
4. The gazer is live here and the world is being played.
5. State 2 here ("held: not realized here" otherwise).
6. Not dead here (flags 0x8 or health +0x180 <= 0), and it does not hold this game's player.
7. A DSGazerComponent exists.
8. The distance is known and at most 60 m.
9. Hysteresis: on above trigger + 5 m, released below trigger + 2 m.
10. At most 6 records.

**The writes.** kind and the agitation pair are written right after the gazer's own update, inside bt_world's detour
(`mirror::AfterUpdate`, slot kAfterMirror):
* kind (+0x214) is the partner's kind byte. It needs no restore: the game rewrites it every update.
* The agitation pair is comp+0x80 = 1 and comp+0x7C = 10.0, written while the partner's agitation is above 0.5. The gazer's
  own pair is saved first.

The yaw is written from Tick through game::TrySetTransform (bt_probe 23's proven call, on the same game thread). It turns the
gazer toward the partner's body at most 90 deg/s, and every row of the rotation turns by the same angle.

**Every write re-checks its target** first, because leaving state 2 frees the entity and the component while the actor keeps
its id. The check: the actor id equals the mirrored one, the state is 2, the entity +0x68 is unchanged, and the component's
back pointer comp+0x110 - 0xE8 is the actor. If it fails, nothing is written, the drops for that actor end, and the next Tick
releases the mirror (`off: loc L (not realized here any more: ...)`).

**The drops.** Two detours drop messages for mirrored gazers only. They run on any thread and use atomics only:
* FUN_1429C49D0, DSGazerComponent MsgDsAiAction, drops FOUND 0x6221E6CB and catch 0x5A7E4B1D.
* FUN_14299EFB0, the actor message, drops caught 0x682DFB3B.

0x68A02F9F (the idle action) and everything else pass. A drop also requires the component's back pointer and the id to still
match. Both hooks go in on the first mirror that writes, or neither does. If they are not in, every mirror turns only.

**Per save kind.** The host and a sandboxed guest get kind, the agitation pair, the yaw and the drops. A real-save guest
(host_save=0) gets only the yaw (`turn_only`, a cosmetic transform write): no kind (its react bit's effects, BB stress among
them, are unread), no agitation and no drop hooks (her gazers keep their own FOUND and catch). `bt_sync 13 1` rehearses this
in a hidden run.

**Release and restore.** A mirror is released on:
* 2 s with no GZST2 for it;
* the gate going off (the partner's gazer no longer senses her, this game's player within trigger + 2 m, beyond 60 m,
  dead here, and the rest);
* the per-write re-check failing;
* a death edge (bt_world event);
* link loss or the partner gone;
* a load;
* EmergencyStop.

The agitation pair is written back on a re-checked component and read back once a second, up to 5 s (`back loc L after n s:
... back yes|back NO`). The drops stay on for that gazer until the pair reads back. A load writes nothing, since it frees the
gazers, and clears the drops at once. EmergencyStop runs synchronously (no later Tick): the detours go straight through, the
AfterUpdate slot is cleared, and each saved pair is written back on a re-checked component (guarded writes). The yaw is not
restored: it is cosmetic and the game's own AI turns the gazer from there. 0 game-server writes.

**Byte checks** (once, game thread): the agitation sites 0x1429D66C1 / 0x1429D66E1 / 0x1429D66EA / 0x1429D66D6 / 0x1429D66F6
/ 0x1429D6701 and the actor's vt+0x10 slot 0x143DA5778 -> FUN_1422F8AA0 (core: the feature off when one fails), and the drop
functions' prologues with their case compares 0x1429C4BC4 / 0x1429C4BCF / 0x14299F207 (drops: if one fails, every mirror turns
only). One `byte check FAILED` line per failed group.

**Log lines** (every one starts `[bt] mirror:` and goes through one 16-a-second budget):
* `byte checks n/m ok; core ok|OFF, drops ok|OFF` (once), `byte check FAILED: <site>: ...`.
* `GM on (bt_gazer_mirror=1, bt_sync N) ...` (Install), `partner hello: GZST2 offered (cap 0x800) ...|no GZST2 ...`.
* `drop hooks in: ...` or `drop hook ... not in (...): every mirror turns only` (once). Review (crash 1): both targets are
  byte-checked again right before the hooks go in (a bt_probe 16 / 21 / 22 hook made after the first Tick's check changes their
  bytes: `byte check FAILED at the hook: ...`), and a hook is removed only when this module created it (MH_ERROR_ALREADY_CREATED:
  `bt_probe holds it: left alone`).
* `on: loc L kind K agit A (field F name), you D m from it (trigger T m), own +0x80 u +0x7C f[ (real save: turn only)| (turn only: why)]`.
* `+S loc L: flags .. kind .. agit .. (idx ..) (+0x80 .. +0x7C ..) vis .. dist .., drops f/c/k, writes n, yaw writes n, hm140 0x.., state s, game 0x..`
  (once a second for 10 s, then every 10 s).
* `turn loc L: yaw a -> b (toward the partner's body at w, d m away; at most 90 deg/s)` (the first yaw write).
* `calm loc L: the partner's agitation a: own pair written back` (the pair off while still mirrored).
* `off: loc L (why): s s, writes n, yaw writes n, drops f/c/k, GameOver yes|no; own pair written back|the pair never written|...`.
* `back loc L after n s: +0x80 u +0x7C f vs own u f: back yes|back NO|<stale>`, or `back loc L: not checked (why)`.
* `held: loc L not realized here (...)` (once per change of reason, else every 10 s), `refused: loc L: why`.
* `dropped FOUND f, catch c, caught k (mirrored gazers only)` (every 10 s while it changes).
* `load: n mirrors taken back ...`, `link lost|the partner is gone: n mirrors taken back`, `emergency stop: ...`.
* Status: `mirror: drops in|drops not in; on n (turn only n) back n; got n bad n, sent n, started n refused n, drops f/c/k; last L why`.

### 26.5 Voidout blasts and craters (VB: the faded flash, CR: the crater record; bt_void)

**What it does.** When your partner voids out, you see the blast at their place: the dome of the annihilation, and a flash
that is full within 150 m of you and fades out over the next 450 m. So a voidout far away does not blind you. That part (VB)
is cosmetic and runs on every save. A guest on her own real save (host_save=0) sees it only from 300 m out, until the near leg
of the gate (with vehicles) has passed. When the voidout came from a catcher (a catcher's annihilation), the crater it leaves
can also be added to the other world (CR). That happens only with bt_void=2, only on the host or a sandboxed guest
(host_save=1), never on a real-save guest. A crater is permanent: it stays in the save it lands on. A gazer voidout (a BT
grabbing you) leaves no crater in the base game (PF 17), so it never asks for one here.

**CR is DROPPED this round.** In the first gate batch (run 20261128-012033-two-games-bt-void-crater) the crater record worked
on the sandboxed guest (live after 8.1 s, its entity at +9 s, gone after the host's load), but 1.2 s after it went live the
guest's game sent a game-server write, urn:otgc_set_mission_progress. No other hidden run has that write, and this round allows
none. So bt_void_rules.hpp kCraterDropped is true: CraterGate runs its own rows first (a real-save guest still logs its own
reason), then refuses every crater with "CR dropped this round (...)". bt_void=2 offers no kCapWorldApply and acts as 1. The
append code stays but cannot be reached; setting kCraterDropped to false turns it back on, once a crater is shown to make no
write. That run also played a 150 m blast at the same spot, so two-games-bt-void now checks for no OTGC write right after its
150 m leg: a write there would mean the blast, not the crater, was the cause.

Module: native/mod/bt_void.cpp (namespace st::bt::voidout); its pure glue is bt_void_rules.hpp; the gates are BlastGate,
FlashFade and CraterApplyGate in bt_rules.hpp. Wire: VOID2 (BTS1 type 13, 60 B) on channel 6; VOID v1 is still sent by
bt_sync. Caps: kCapVoid2 0x1000 (bt_void >= 1, bt_sync >= 1), kCapWorldApply 0x2000 (bt_void 2, bt_sync 2, the host or a
sandboxed guest; not offered while CR is dropped).

Config: `bt_void=0|1|2` (default 1: the blast only; 2 would add the crater record, but it is DROPPED this round, so 2
acts as 1 and its install line says "the crater record DROPPED this round (refused: bt_void 2 acts as 1)"), `bt_void_flash_m` (default 150, 0..5000: the
distance the flash stays full; FadeRange is always 450).

**Sender (game thread).**
* Every voidout of this game (bt_sync's FUN_14299B1B0 detour, drained in SyncTick) goes as VOID2: source (VoidSource), reason,
  flags gazer / baggage / far, crater radius 0, the distance to Sam, a counter id and the world print (esync::Gate().guids).
  It goes only to a partner whose hello offers kCapVoid2.
* A catcher's crater: a MinHook pass-through on the catcher crater FUN_142A003D0(cm, id). It goes in at the first tick that can
  send. Inside the call (any thread) it only reads, guarded: the catcher record by id (position +0x68, class +0x28) before, and
  after it the pending crater record whose generation (cm+0x2A8) the call made (position +0x18, radius +0x30, flags +0x58). It
  hands that to the game thread through a 4-slot ring. The tick sends it as a VOID2 with source 5 (catcher annihilation),
  flags catcher + crater wanted, the class + 1 and the record's radius (default 107 when unread). If the generation did not
  move, nothing is sent.
* If the same catch also ran FUN_14299B1B0, the partner gets two VOID2s; it plays one blast (the second is a repeat) and
  still gates the crater.

**Receiver: the blast (game thread).**
* Each VOID2 is logged (`partner VOID2 #n: ...`) and queued (4 deep). It is dropped as a repeat when a queued, played or local
  voidout lies within 5 s and 100 m (a corpse that voided out in both worlds).
* Each tick the queue head goes through BlastGate. bt_sync 1 here: dropped (logged only). bt_void 0, a bad position, a load or
  10 s in the queue: dropped. A real-save guest (or the stand-in): dropped within 300 m or at an unknown distance. Held while
  the world is not played, while another partner blast plays, or while the gazer manager has no voidout resource (+0x68).
* Play is bt_probe 29's sequence without the GameOver: the resource [[0x147BEBEC0]+0x68], its far blast (+0x30) when the
  distance is at least its far distance (+0x54), else the near one (+0x28). Then vt+0x80(res, {pos, identity rotation}),
  FUN_14234F3E0(e, 0) and the world's vt+0x18(world, e, 0, 0, 0). Then a 24-byte ref node of our own (FUN_14191C790), so the
  entity is ours to let go.
* The flash: while the 9 s window is open, a pass-through detour on the effector creator FUN_141CAD420 (put in at the first
  blast) checks the resource's GUID (1d2c4389-a492-de42-85f4-f43997bf6efb at +0x08) and writes FadeStart bt_void_flash_m /
  FadeRange 450 at +0x28 / +0x2C. Before that it saves what was there (11500 / 11800 as shipped; when ours are already there,
  it saves the shipped values).
* At 9 s the window closes and the saved values go back, but only while ours are still there (a resource freed or reused by a
  load is left alone). At 12 s the near check compares four readings with those taken at play: Sam's health (within 0.5),
  the GameOver flow counter (hidden runs: bt_sync's FlowGate), the hunter area hm+0x140, and the GameOver bit. At 16 s the
  ref is released (FUN_14191C810; a no-op when the game already cleared the node).

**Receiver: the crater (game thread).** A VOID2 that wants a crater is queued (4 deep) and goes through CraterApplyGate,
with the gazer row pinned off. The rules:
* bt_sync 2 and bt_void 2 here.
* A catcher voidout only.
* A guest: only on a sandboxed save. The host: only from a sandboxed guest, with equal world prints, and only when the BT
  records compare equal.
* A test crater only on a sandboxed save.
* Not after 60 s. Refused in a load. Held while the world is not played or Sam rides as a passenger.

Apply is bt_probe 30's append to the catcher manager's pending list (cm+0x290 count / +0x294 cap / +0x298 data, 0x60-byte
records), under its lock cm+0xE8:
* the generation is ++cm+0x2A8, and the list grows through FUN_142A6A260 when it is full;
* the record holds pos +0x18, radius +0x30, delay 8.1 s +0x44, gen +0x48, area FUN_14262A8C0([0x147BE6318]) & 0xFFFF +0x50,
  a random yaw +0x54, and flags +0x58 (bit 0 IsDisableCrater when Sam is within r + 10 m);
* the dirty flag cm+0x2AC is set.

The game makes the record live after 8.1 s. At +9 s the module logs it from the live list (cm+0x280, active +0x3C, the entity
[rec] - 0x20). After the next load ends, it looks for the record by place (1 m) and radius from 8 s to 30 s and logs
"kept" or "gone". This is information only: a crater is never taken back.

**Byte checks** (once, before first use; a failed group turns off only what needs it, with one FAILED line):
* blast: the voidout's sites 0x14299B1F6..0x14299B2E3, FUN_14234F3E0, the ref add / release, the RIP targets, the identity
  rotation 0x144591D70 and the FUN_14299B1B0 prologue (VoidPrologueOk).
* fx: FUN_141CAD420 and its only call 0x141BB69D0.
* crater: the lock, generation, radius 107 / delay 8.1 (code and data), the area id, the pending append and grow, the record
  slot, the dirty flag and the merge FUN_142A74D90.
* catcher hook: FUN_142A003D0, its only call 0x142A57C3F, and the catcher record's key, class and position reads.

The blast needs both blast and fx (no blast without the faded flash). The crater add needs crater plus bt_sync's catcher
manager. The catcher crater send needs crater and catcher hook. When bt_probe hooked FUN_141CAD420 or FUN_142A003D0 first in
the session, MinHook refuses ours: one line, and that part stays off.

**Restores.**
* Load start: both queues and the catcher ring are dropped; a playing blast closes its window (fade restored) and releases its
  ref.
* Link lost or partner gone: the queues are dropped and the window closed; the ref goes at 16 s as usual.
* EmergencyStop (synchronous, any thread): both detours pass straight through, the fade is restored (waiting up to 200 ms for a
  write in flight), and the ref is released when on the game thread (else the static node stays and the game clears it with
  the entity).
* A fault in the blast or the ref call ends partner blasts for the session; a fault in the crater append ends craters.
* Nothing is ever written to the game server.

**Log lines** (all `[bt] void: ...`, at most 24 at once and 1 a second after that; the overflow is counted in the status):
* `byte checks n/m ok: blast ok|OFF, fx .., crater .., catcher hook ..`, `byte check FAILED: <group>: <site> (<effect>)`
* `hook FUN_141CAD420 (the effector creator): in (pass-through)` (or MinHook's status)
* `partner hello: VOID2 yes|no, craters applied there yes|no`
* `local voidout at (x y z) (source, reason, flags 0x..): VOID2 #n sent`
* `catcher crater gen g at (..) r R (class, its pending record): VOID2 #n sent`
* `partner VOID2 #n: <source> at (..), D m from the partner, flags 0x.., crater r R`
* `partner voidout blast at (..) D m from you: far|near resource, flash fade 150/450 m (source s, VOID2 #n, entity 0x..)`
* `partner voidout blast held: <why>` / `partner voidout blast dropped: <why>`
* `voidout flash window closed (9 s): fade restored (FadeStart 11500 FadeRange 11800)` (or `no effector made in the window`)
* `partner blast near check +12 s (D m from you): unchanged` (or `CHANGED: health a -> b, ...`)
* `partner voidout blast done (16 s): ref released`
* `crater record added: (..) r R (pending i, delay 8.1 s, area A, flags f, gen g; source, VOID2 #n)` /
  `crater not added: <why>` / `crater held: <why>`
* `crater record active +9 s: gen g, active a, entity 0x..`
* `crater record kept after the load: ..` / `crater record gone after the load: .. (a host-held guest reloads the host's save)`
* `EmergencyStop: detours through, fade .., ref ..`

Status (`[bt] sync status`): `void: bt_void=N VB on|OFF|DEAD CR on|off|DEAD|DROPPED; rx, sent, blasts, craters, dropped, refused, cat
calls, log dropped`.

### 26.6 Catchers (CS: the partner's catcher state and edges; RW crystals DROPPED; bt_catcher)

**What it does.** When a catcher (the big tar BT: Quad / lion, Hunter and the rest) rises in your game, your partner sees it:
a log line, the catcher marker with its health bar over it, and (with bt_rain=1) bt_hunt's rain spot round it. When it dies or
sinks, the partner's copy goes. Nothing is spawned in the partner's world and nothing is written to either game: it is a view
of your fight.

**Sender (game thread, 4 Hz).** bt_catcher.cpp reads the catcher manager [0x147BEE060] (through bt_sync's kCatcher group):
count at +0x88, records at +0x90, 0x110 bytes each. Per record: key +0x20 (the actor id the notify matches), class u8 +0x28
(sent as class+1), pos f64[3] +0x68 (z up), bar f64[3] +0xB0 (about 7 m over pos), gone byte +0xF0, hp f32 +0xF4, sub +0x100.
A record is sent only once it has a sane, non-zero position (a new one reads (0,0,0) for about a second). Each pass sends up
to 4 records in one CATCH (BTS1 type 14, 16 + 32n bytes, cap 0x4000): the edges first, then the live ones in turn.

**Edges.** SPAWN when the notify FUN_142A1C0E0 fires hash 0x63DB9ED5, or when the record diff first sees a positioned active
record. GONE when the notify fires 0x2FC57393, or when a record seen active goes inactive or leaves the list. DEFEAT
0x4C8F5A9D and ANNIHILATE 0x033DB880 are mapped too, but no probe ever produced a defeat, so they are unproven. The notify
hook is a MinHook pass-through, put in lazily on the first positioned record. It only pushes {id, hash, tick} into a
lock-free ring, which the game thread drains. If its byte checks fail, or bt_probe's hook on the same function went in first,
the record diff alone gives the edges, and one log line says which.

**Receiver (game thread).** Each CATCH entry updates a view of up to 8 partner catchers. It logs SPAWN, each 10-point hp step
and GONE. An entry with no CATCH for 3 s expires. The primary catcher gets the marker and the spot; it is the one in combat
first, then the lowest hp, then the oldest.
* The marker goes 3 m over its bar (btmarks::Catcher).
* At bt_sync 2 it gets bt_hunt's rain spot: SpotWant(catcher, pos, 130 m). The wire carries no radius, so 130 m is fixed.
* With bt_markers=0 a HUD line shows instead ("Your partner is fighting a catcher (lion) 63%"; since round 40 the first
  time only, without the %, as a line in the game's info log). Before round 40 it showed again at every
  20-point step; now those steps go to the dev banner only (`overlay_banners=1`), inside the BT sync's one-toast-per-8-s limit.

**RW (crystals): DROPPED this round.** REWARD (type 15, cap 0x8000) is never offered. A received one is refused with one log
line. bt_crystals stays 0.

**Byte checks (once, before any use).**
* The records group: key +0x20 at 0x142A1C11F, class at 0x142A1C18C, pos +0x68 at 0x142A87950, bar +0xB0 at 0x142A7CDFF,
  hp +0xF4 at 0x142A7CE1F and sub +0x100 at 0x142A7CE38. A failure turns the catcher sync off.
* The notify group: the notify entry 0x142A1C0E0, its record id 0x142A1C16F, the GONE hash 0x142A1C1F4 and the SPAWN hash
  0x142A1C35C. A failure turns only the hook off.

**Config.** `bt_catcher` (default 1, kept): 0 turns the module off, so the hello offers no CATCH cap and nothing is sent or
shown. Sending also needs bt_sync >= 1, a two-game role and the partner's hello offering cap 0x4000. The rain spot also needs
bt_sync 2 and bt_hunt's own gate (bt_rain, RainSpotGate). `bt_crystals` stays 0.

**Restore.** Nothing is written to the game, so there is nothing to put back. The module's own state is cleared as follows.
* On a load the sender's tracks are dropped (the partner's view expires in 3 s) and the test catcher ends.
* On a load, link loss or partner gone the view is cleared, the trouble markers are cleared (btmarks::ClearTrouble) and the
  rain spot is dropped (it dies within its life).
* With the feature off nothing starts. When bt_sync drops below 1 the sending stops and the partner's view expires.
* EmergencyStop (any thread, synchronous) sets the detour to pass straight through and stops all sending. The marker expires
  3 s after its last refresh and bt_hunt's spot within its life, both by themselves.

**Log lines** (all rate-limited):
* `[bt] catcher: byte checks n/m ok; records ok|OFF, notify ok|OFF`; `[bt] catcher: byte check FAILED: <site>: ...`;
* `[bt] catcher: notify hook FUN_142A1C0E0 in (pass-through; ...)` / `[bt] catcher: notify hook not in: <why>; the record diff alone`;
* `[bt] catcher: the partner sends and takes CATCH (caps 0x....)` (or `takes no CATCH`);
* sender: `[bt] catcher: SPAWN|GONE key XXXXXXXX <class> (<look>) at (x y z), hp n% (...)`,
  `[bt] catcher: notify id ... hash 0x... (<name>, thread tick|other)`, `[bt] catcher: CATCH sent (n entries: ...)`,
  `[bt] catcher: CATCH not sent (...)`, `[bt] catcher: load: n tracked catchers dropped (...)`;
* receiver: `[bt] partner catcher: Quad (lion) SPAWN at (x y z), you d m, hp 100% (key ...)`,
  `[bt] partner catcher: Quad (lion) hp 60% at ...`, `[bt] partner catcher: Quad (lion) GONE (key ...)`,
  `[bt] partner catcher: ... expired (no CATCH for 3 s, ...)`,
  `[bt] partner catcher: n taken back (<why>): markers and the rain spot gone`, `[bt] catcher: a bad CATCH (n B) dropped`,
  `[bt] catcher: CATCH ignored: bt_catcher=0 here`;
* rain spot: `[bt] catcher: rain spot wanted: ... r 130 m ...`, `[bt] catcher: rain spot refused by bt_hunt (...); asked again in 10 s`,
  `[bt] catcher: rain spot dropped (<why>)`, and bt_hunt's own `[bt] hunt: rain spot on: catcher at (...) r 130 m`;
* HUD (markers off): `[bt] catcher: HUD: Your partner is fighting a catcher (lion) 63% (...)`;
* RW: `[bt] catcher: crystals not given: not built this round (REWARD ...)`.

### 26.7 Kill look, respawn and sky (bt_extra)

**What it does.** Three small parts, all built off (bt_kill_look=0, bt_respawn=0, bt_sky=0) until their gates pass.
* The kill look: when your partner kills a BT, your copy dies with the kill reason 0x5414860D, which gives the field's count
  and the dead bit and leaves your stats alone, instead of the rain-gone reason 0x01322187.
* RESPAWN: when the host's game respawns a field's gazers, a sandboxed guest respawns her copy of that field too.
* SKY: while your partner is in BT trouble near you, your sky shows the BT start look.

Every log line starts "[bt] extra:". Each part keeps its own budget of 8 lines per 10 s (btrules::extra::LineBudget). When
lines were dropped, the next one ends "(n lines dropped before)".

**Byte checks** (the first BT tick after Install, read only). One line:
`[bt] extra: byte checks: n/m ok; kill look ok|OFF, respawn ok|OFF, sky ok|OFF`.
A failed site logs `[bt] extra: byte check FAILED: <site> (<part> off)` and turns off only that part.
* Kill look: the four stats sites, plus the stats-object RIP 0x142995F35 -> 0x147BFD960.
* Respawn:
  * the prologue of EnableRespawnGazers 0x1429A76D0;
  * its message build at 0x1429A7716 (`BA 08 .. 69 55 30 58`: actor type 8, message 0x58305569);
  * the handler's case at 0x14299F1E6 and its scene compare and flag set at 0x14299F3BE (`+0x3A8 == msg+0x18`, then
    `+0x1B4 |= 0x4000000`);
  * GetUUIDHashOfGazerScene 0x1429A71E0 (crc32c over the 16 GUID bytes);
  * the RIPs to the registry 0x147BBB8C0 and the broadcast FUN_1422FA510;
  * bt_world's +0x3A8 scene read.
* Sky: SetStartControlFlags FUN_142E1FED0 and its RIP to 0x147BF83B8, plus the bit's only reader at 0x142E1D6B3
  (`F6 87 18 65 00 00 01 74 07 C6 87 08 65 00 00 01`).

**The kill look** (bt_kill_look, built with 0; default 1 as shipped, see "As shipped").
* bt_sync.cpp's partner-kill apply (ProcessKills) asks `extra::KillLookReason()` right before btworld::ArmKill.
* The answer is 0x5414860D only when all of these hold: bt_kill_look=1, the stats checks passed, this is not a real-save game,
  and there was no EmergencyStop. Otherwise it is 0, which keeps 0x01322187.
* It is never 0x74FB05EE or 0x523D4DC0. Those credit the local player's stats (+1 / +1); a static_assert keeps them out.
* The first armed kill opens a window and reads stats 0x79 and 0x7A. They are read from [0x147BFD960]+0x10: the value at
  +0x4F8+id*4, XOR the masks at +0x8C8+((id>>3)&7)*4 and +0x8A8+(id&7)*4.
  `[bt] extra: kill look armed: reason 0x5414860D (stats 0x79 a 0x7A b)`
* Each applied kill: bt_world's event, tag mirror, applied, with our reason. It records the flags after the update, the state
  and the entity.
  `[bt] extra: kill applied: loc L (id I) reason 0x5414860D killer K, flags 0xF, realized yes|no (state S, entity 0xE), death edge yes|no`
  "realized" is flag 0x1 or state 2. The dead bit is 0x8 (bt_rules.hpp kFlagRealized 0x1, kFlagDead 0x8 since stage 5).
* 5 s after the last applied kill, or 15 s after the arm when none was applied:
  `[bt] extra: kill look (5 s after the last applied kill): n applied (realized m), stats d D79 / D7A (0x79 a -> b, 0x7A c -> d)`
* A load drops the window without a stats read: `kill look window dropped (a load): ..`.
* Nothing to restore: the kill is the game's own update kill (bt_world's ArmKill). The real-save refusal stays KillApplyGate's.
* **The guard for leg K:** KillGuard (bt_rules.hpp) allows only state 0 and refuses flags & 0x9, so a realized gazer (state 2,
  flag 0x1) took no partner kill. KillGuard now has `allow_realized`: state 2 is taken and only the killed bit 0x8 refuses.
  It is passed only while the kill look is on: bt_sync's KillApplyGate input asks `extra::KillLookOn()` (KillLookReason's
  answer without arming its window), and bt_world's KillNow passes it only for a slot armed with `allow_realized` (review: keyed
  on that ArmKill flag, not on the reason 0x5414860D, which bt_probe 36 code 3 arms too): bt_sync's partner-kill arm passes it
  when KillLookReason() is not 0, every other caller (bt_probe 36 included) false. With
  bt_kill_look=0 every kill keeps the state-0 rule. Whether the update's kill path gives a state-2 gazer its
  death is unprobed: leg K is that test (FAULTED / FATAL-GUARD in its nologs).

**RESPAWN** (bt_respawn, default 0; BTS1 type 16, 24 B: scene hash | field id | sender ms; cap kCapWorldApply 0x2000).
* **The host.** A MinHook pass-through detour on EnableRespawnGazers 0x1429A76D0(scene).
  * It goes in once: bt_respawn=1, the host, bt_sync 2, not loading, checks ok.
    `[bt] extra: respawn hook in (EnableRespawnGazers FUN_1429A76D0, pass-through: ..)`, or `respawn hook FAILED: <MinHook status> ..`.
  * The detour only reads: it takes crc32c over scene+0x98 under SEH, pushes field<<32|flags into a lock-free 16-slot ring, and
    calls the original. If all 16 slots are full: `respawn: n calls lost`.
  * The tick drains the slots. The scene hash is GetUUIDHashOfGazerScene's crc32c over the scene GUID, so it is the same
    value as the census field id (btrules::GuidHash).
  * RespawnSendWhyNot gates the send: bt_respawn, the checks, the host, bt_sync 2, the partner's hello, a guest partner at
    bt_sync 2, her cap 0x2000 (review, wire 2: an older build such as v0.44 decodes no type 16, and a real-save guest applies
    none: `not sent: the guest applies no respawn (no cap 0x2000)`), a field read, and 5 s since that field's last send.
    `[bt] extra: respawn on (host): field F (natural|test, bt_sync 11): NAME; sent to the guest (seq n; she applies: ..)`
    or `..; not sent: WHY`.
  * The host's own world is never written: the game made the call, the detour passes it through.
* **The guest.** OnMsg checks the size and logs
  `[bt] extra: RESPAWN received: field F NAME (scene hash H[, NOT the field id]), host ms t`.
  * It queues up to 4, one per field; a 5th logs `respawn not applied: field F: 4 pending already`.
  * Each tick, RespawnApplyGate decides:
    * refuse on bt_respawn 0, not the guest, a real save (host_save=0, or the test stand-in), 60 s held, or a load;
    * hold while not playing, or while the field's scene is not loaded here;
    * a second RESPAWN for the same field within 10 s is refused.
  * The scene must match: a gazer of that field whose +0x3A8 (the handler's compare) is its own locator's scene
    [[actor+0x18]+0x80], and whose scene GUID hashes to the field.
  * On apply it calls FUN_1429A76D0(scene) on the game thread under SEH:
    `[bt] extra: respawn applied: field F (EnableRespawnGazers 0x1429A76D0 on scene 0xS, NAME; n gazers of it here, the respawn flag on k before; x s after it came)`
    then 2 s later: `respawn after 2 s: field F: the respawn flag 0x4000000 on n of m gazers here`.
  * Other outcomes: `respawn held: field F: WHY`, or `respawn not applied: field F: WHY`.
  * A fault logs `respawn apply FAULTED: ..` and turns the apply off for the run.
* **Restore:** none for the respawn itself, which is world state the game owns.
  * A load, link loss, the partner gone, or the feature off drops the pending queue, the field rings, the slots and the 2 s
    follow-up: `respawn: n pending dropped (why)`.
  * EmergencyStop sets the detour to pass through (atomics only).
* The guest's hello offers cap 0x2000 only on a sandboxed guest at bt_sync 2 with bt_respawn=1 and the respawn checks passed.
  The host sends whatever the caps say, and a real-save guest logs her refusal.
* The side effects of the call are unprobed. The default goes to 1 only after the gate and one natural respawn on the host.

**SKY** (bt_sky, default 0; kSkyRealSaveOk false).
* SkyWhyNot gates it:
  * bt_sky=1, the checks, and not a real-save guest (until bt-sky-sun passes);
  * a partner, not loading, playing, and not carried;
  * the partner's trouble is HUNTED, PULLED, CAUGHT or a catcher (kTrHunted..kTrCatcher);
  * the partner is within 150 m.
* While all of that holds, it calls SetStartControlFlags FUN_142E1FED0(1) every 0.1 s on the game thread under SEH. The call
  sets +0x6518 |= 1 and a 0.2 s timer at +0x651C; the bit's only reader (0x142E1D6B3) forces +0x6508 = 1 for that update.
  `[bt] extra: sky on: the partner's KIND N m away (6508 u 6518 0xX)`
* **Restore:** stop calling.
  `[bt] extra: sky off (why): n calls (the bit's 0.2 s timer clears it)`
  then 1 s later: `sky after 1 s: 6508 u 6518 0xX (bit 0 cleared by the game | bit 0 still set: cleared by the module | the clear FAILED)`.
  The module's clear is a guarded write that takes back only our own bit 0, as bt_probe_r31's SkyEnd does.
  The weather update FUN_142E1D600 zeroes +0x6508 at the start of each update (0x142E1D66F) and sets it again from bit 0, so a
  read in the tick of the clear (bt_probe 34's `sky done` line) still shows 6508 1; the next update's read (the after-1-s line,
  or a `bt_probe 15` dump) shows 0. The game clears bit 0 itself when the +0x651C timer runs out (0x142E1DC63).
* A load, link loss, the partner gone, the feature off and EmergencyStop all stop the calls. EmergencyStop writes nothing.
* A fault logs `sky call FAULTED (..): the sky is off for this run`.

**Status line** (in "[bt] r31 status:"):
`extra[ (stopped)]: kill look on|off|OFF (n applied, m realized[, stats d x/y]); respawn hooked|on|off|OFF (tx a rx b ok c no d nat e[, FAULTED]); sky calling|on|off|OFF (n calls)`.
With every key 0 it reads `extra: off (bt_kill_look=0 bt_respawn=0 bt_sky=0)`.

**Config keys** (stranded_together.ini, [bt]):
* `bt_kill_look`: built with 0, 1 since its gate passed. A partner's kill on a REALIZED gazer (state 2) first ran in release
  round 20 (20261221-231631-two-games-bt-damage: "realized yes (state 2 ..), death edge yes").
* `bt_respawn=0`. It goes to 1 after two-games-bt-kill-respawn passes and one natural respawn is logged on the host.
* `bt_sky=0`. It goes to 1, together with kSkyRealSaveOk = true, only if bt-sky-sun passes. Otherwise SKY is DROPPED and its
  code is removed.

### 26.8 The host's gazers sense the partner's body; host-only gazers on her side (round 46, M12 G103 + G104; bt_sense)

**Why.** The gazer update FUN_142995210 keeps the distance to the local player only: +0x204 is the distance to
FUN_14283EC70()+0x270, and the NEAR bit 0x1000 is set at 0x142995C6A when state 0, +0x204 <= [+0x388]+0x98 (the trigger
radius), +0x3B0 is set and the flags lack 0x400000. No partner body ever enters that test, so there is no stimulus to inject;
bt_sense applies the same rule itself (reads only, no new ds.exe call site or hook).

**Sensing** (both roles, 4 Hz; `btrules::sense::Sense`). Per gazer of bt_sync's census: not loading, playing, the partner's
place fresh; state 0 or 2; not dead (flags 0x8, or health <= 0; NaN is unknown); not skipped (+0x1B4 0x400000); the trigger
radius known; on at <= trigger, kept to trigger + 2 m. Tracks for at most 32 gazers (`TrackTable`), a rise / fall each:
`[bt] sense: <role>: rise #n: this game's gazer loc L (field F name) senses the partner's body d m from it (trigger T m, state
S, flags 0xF), you D m from it; its realized copy reacts here (bt_mirror)` and `fall: gazer loc L ...`.

**The reaction.** While on and bt_sync 2, each tick the gazer goes to bt_mirror as a local entry, `mirror::LocalSense(Gz2Entry,
now)`: bits kGzNear (| kGzRealized for state 2), the kind from +0x214, agitation 255. A partner GZST2 entry for the same gazer
fresher than 500 ms is kept instead. bt_mirror's own gate, writes and drops (26.4) do the rest: the realized copy 25-60 m from
the local player gets the agitation pair (comp +0x80 = 1, +0x7C = 10), kind, the turn toward the partner's body, and its FOUND
0x6221E6CB / catch 0x5A7E4B1D / caught 0x682DFB3B messages are dropped (no hunt, no catch, no GameOver); released 2 s after the
last entry and read back. Its `on:` line ends `(source: this game's own gazer senses the partner's body)`; the status counts
local entries and local starts. The host posts `A BT senses <guest>` in his info log (nativeui::Post, once per 30 s).

**HGZ** (the host only; BTS1 type 17, header 12 + sender ms + flags + pad + u16 near_n + her place f32x3 = 32 B, then 24 B
per entry: field, loc, place f32x3, bits, state, u16 distance in dm; at most 8; `kHgSensesHer 1, kHgNearHost 2, kHgRealized 4,
kHgTest 8`; flags `kHfTest 1, kHfEnd 2`; decode strict: near_n >= n, pad 0, known bits, finite floats). Once a second while
any (at once on a new rise): his live gazers within 60 m of her body, the nearest 8. Then one end message. Sent only when
scene_sync says the guest takes it (`kCap2BtSense` 0x100000 in her scene CAPS). `[bt] sense: host: HGZ sent #n: m of his k live
gazers within 60 m of her body (s sense her) ...`, `HGZ end sent`.

**Her side.** Each entry against her own census by field + locator: `[bt] sense: guest: the host's gazer loc L ... d m from
you: live in your world too | NOT in your world (host only)[; it senses you in his world]`. A "senses her" rise: one info-log
line `A BT in <host>'s world senses you` (30 s), or `no line for loc L: your own copy of it senses you (your game warns you
itself)` when her copy's NEAR bit is set within trigger + 10 m. Host-only entries start an episode (`host-only episode #n:
...`, ended 5 s after the last: `ended: none listed for 5 s (x s long)`), with one info-log line `BTs in <host>'s world near
you, not in yours: route D` and, on a host_save=1 guest with bt_sense_marker=1, one user marker (`MarkDecide`: add, move at
10 m and 1 s, remove on the episode's end, a load, link loss, a save, the session's end; the pool through dev_tools' byte-
checked MapMarkerPool / Add / Remove; a route letter none of her markers uses; ping_relay skips it).

**Proof.** `two-games-bt-sense`: `20261206-051339` PASS (final build), `20261206-051114` PASS (an earlier build). Leg B: gazer
40AB1A93 (field 390B7DE4 bt211_01, trigger 20.0 m, state 2, flags 0x90A01) sensed her body at 9.1 m with the host 46.7 m away
and her GZST2 off; its copy mirrored from that alone (310 writes, the turn, released after 2 s, back yes). Her own copy's NEAR
bit sensed her as well (no line). Leg D: the test host-only entry (`bt_sense 1 20`): episode #1, marker D0, both lines,
removed 15.1 s after placement. A hunt from the host's sensing: the user decided (b) on 2026-12-06; round 47 built the start
(FUN_1429B8D60 at her body), round 48 the hold that makes it last (the crowd's target id comp+0x140 set to the game's own "no
actor" 0x1FFFFF while she is within its reach; docs/coop-session.md "A real hunt from her body"). Not built: host-only mirror
copies, the scene activation relay. Gazers with 0x400000 are never sensed (the game's own rule; scripted gazers may carry it).

**Config keys** (session.ini): `bt_sense=1` (needs bt_sync), `bt_sense_marker=1`. Status: `[bt] r31 status:` adds `hgz n` to
the message counts and a `sense:` part (`bt_sense 0`).

### 26.9 Open-world catcher fights shared by life (round 46, M12 G105; bt_catlink)

**Why a link.** No lever freezes a catcher's AI, so each world runs its own (design35b S3b). The host's catcher is the real one;
her paired copy follows its life, and her hits on her copy are measured and relayed to his.

**Reverse-engineered facts** (byte-checked at install: `[bt] catlink: byte checks 8/8 ok; measure ok, retreat ok, command ok`).
* Catcher manager `[0x147BEE060]`: records count +0x88, data +0x90, 0x110 bytes each: entity ref +0, key +0x20, type +0x28
  (class1 = type + 1: type 1 is the Quad / lion, seen in boss-probe-catcher), place +0x68, gone +0xF0, hp % +0xF4.
* DSCatcherBaseComponent: max +0x138, life +0x13C, key +0x58, the parameter resource +0x60 (radius at +0x20: 140 m), the
  distance retreat +0x269, grabbed +0x26E, dismiss +0x271 (set only by the DsNotify 0x3DC0213F), a timer +0x290, the ratio step
  +0x2C4.
* The damage apply 0x142A68DA0(comp, P) (prologue `40 55 53 41 55 41 56 48 8D AC 24 58 FF FF FF 48 81 EC A8 01 00 00`; reached
  through the gate jmp at 0x142A25A7F) has a floor of 0.01 and is the only writer of +0x13C; the catcher update FUN_142A56D30
  reads it only. Round 47 (M13 D2): the floor is 0 when the parsed info flags (+0x2C) have 0x80 and not 0x2000 (FUN_1429F0E60
  sets 0x80 when the attack resource +0x90 bit 6 is clear: the hematic attacks 0x0E..0x10, 0x168..0x16A BloodGrenadeBlast). At 0
  the apply sets the killed flag 0x200, records the death hit (+0x538 place, +0x550 part) and posts the health message
  0x25B051A2 (ratio 0) to the entity through FUN_14235C990; the catcher's handlers (FUN_142A31050 and others) start the death
  action, and its anim event 0x3F3 (FUN_142A241D0) posts DEFEAT 0x4C8F5A9D through FUN_142A1C0E0(cm, key, hash, 0). A raw write of
  0 skips all of that. The damage amount is FUN_14298C710's: with res +0x90 bit 8 clear it is FUN_14298C7E0(res, point, owner,
  ...), where a blast (res flag 0x80) with an owner falls off from the owner's place (owner +200): an owner far away gives 0; no
  owner, no falloff. The DamageInfo amount +0x78 is not used for these attacks.
* The single-target retreat: FUN_142A6CF20(cm, key, &0x3DC0213F, 0, 0) (prologue `4C 8B DC 55 53 49 8D 6B A9 48 81 EC B8 00 00
  00`; the call site 0x142A92A88 in the command checked for its rel32). The catcher command FUN_142A928C0(u8): 0 the open-world
  bring, 1 all retreat (it loads 0x147BEE060 at 0x142A928DC).

**The host** (BHT1 class catcher_base 5 / quad 4 with kBhtMeasured, handed over by boss_share's DrainBht; kind 3 her hit, kind 4
a test): `HostGate` (the link on, a live record of the key with its component, not dismissed, 10 a second, the amount capped to
min(25, max / 4)), the seq ring (64, dupes answered `dup`), life written `max(life - d, floor)` (floor 1 with
`boss_hits_lethal=0`; with `boss_hits_lethal=1`, the default, down to 0.01, and a hit that ends it is FINISHED by one real
hematic DamageInfo, 0x168 with no owner, handed to the catcher through `ecombat::BossApply`, the game's OnHit, so the game's apply
takes it to 0 and runs its death and DEFEAT: round 47 D2, docs/coop-session.md "Her hit may finish his catcher"), read back, the result back as BHT1 with the HitR byte. A catcher retreating by distance still takes hits;
only a dismissed one is gone.

**Her side** (host_save=1): `KeepPairs` / `PairCatchers` (same class, 60 m, nearest first, one to one, a valid pair kept) against
bt_catcher's CATCH view of his catchers (`catcher::PartnerCatchers`, test entries skipped) and her own records
(`catcher::OwnRecords`), her dismissed or already-retreated ones left out. `FollowLife` (his hp % times her max, clamped to [1,
max], when it differs by 0.5 or more). The measure detour (installed at the first pair): for her paired comps only, life raised
to max, the original apply, the drop read (`Measure`: none, one-shot, bad values refused), life and +0x2C4 restored (unless the
game set life <= 0), the hit pushed to a lock-free ring and relayed on the game thread. `RetreatDue`: her paired catcher retreats
once when his is gone from her view, the link is down or the partner is gone; a load clears the pairs without a call.

**Proof.** `20261206-054245-two-games-catcher-link` PASS (hidden-testing.md, round 46 G105): three Quads paired by place, three
relayed test hits applied once each on his 0E001 (100 -> 85), her follow to 85, her three catchers dismissed by the single-target
call. Not built: the one-sided puppet (M13 G106), design35b guards 1-3, other catcher classes (Octopus, Whale, Titan), the S3-0
census entries in BST1. Not proven: a real hit through the detour; the automatic retreat when his catcher ends.

## 27. Round 34 probes (P0a / P0b: bosses, read only)

Before any boss is synced or buffed, round 34 asks where each boss's damage comes from and what its meters do. Nothing here
writes to the game or calls a game function; everything is on only with the dev tools (`dev_tools=1` or a hidden run).

* `enemy_census` flags 4 (each listed actor's entity components: RTTI name, vtable, known damage-class getter) and 8 (boss
  vitals: the Cliff and Higgs actors' meters, the catcher's and the Titan's health), docs/debug-actions.md "Enemy census".
* `boss_probe=1` (session.ini, default 0): the damage amount FUN_14298C710 and stun amount FUN_14298C3D0 pass-through
  detours log each call site once and a 10 s summary per site; the boss vitals at 1 Hz within 300 m; the DSGameState bits
  15 / 16 / 32 / 34 / 42 on change. docs/debug-actions.md "Boss probe" has the exact lines.
* Probe scenarios (hidden, `# select: probe`): `boss-probe-ww1` (point 13, the WW1 order 39 / id 320 started, story_area 500,
  censuses 5 / 15 / 30 s after the arrival, a few rounds, story_area -1), `boss-probe-beach` (order 65 / id 615, story_area
  600), `boss-probe-catcher` (complete-100, a catcher brought by `bt_probe 33 0`, not `bt_sync 10`, which spawns nothing),
  `two-games-boss-probe-ww1` (the host as boss-probe-ww1, the guest follows by section follow, censuses on both).
* Not yet seen in a run: the vitals offsets (from the decompile), the Titan's +0x880 pointer, whether WW1's soldiers are
  type-1 (MULE-like) actors, the name of game state bit 42.

## 28. Bosses (round 34)

Round 34 F (boss sync) and G (the boss buff), adapted to what the probes showed (section 27; runs 20261128-21xxxx): in WW1
(area 500) both worlds run the mission and each has its own DSCliffGameActor (actor 2E000); enemy sync already turns on
there; lethal hits are refused; Cliff never came within 300 m of the player in the probes. So no boss is shared this round
(round 34: `boss_shared_classes` was empty by default; since round 35 it is `cliff`, section 31): each world kept its own Cliff ("local"), the guest sees the host's Cliff's
health in the co-op banner, and the buff stays at 1.0 unless a dev key asks for it.

Nothing here writes boss state to either world, calls a game function or a game server, starts an order or a mission on the
guest, or relays NotifyBeatBoss 0x1433CA050 / NotifyBossBattle 0x1433CA0C0 or game state bits 15 / 16 into the guest's
world. BST1 carries the sender's bits 15 / 16 / 32 / 34 / 42 for the logs only.

Files: `native/mod/boss_sync.cpp/.hpp` (census, BST1, modes, banner, snapshot), `native/mod/boss_buff.cpp/.hpp` (the two
applier detours), `native/mod/boss_rules.hpp` (pure: modes, pairing, the partner rule, the scale, the banner gate, the BST1
codec; `tests/boss_rules_tests.cpp`), `enemy::BossActors` (enemy_census.cpp: the Cliff / Higgs actors from the census's
byte-checked registry walk), link.cpp (BST1 split out of channel 6 into its own queue, `link::PopBoss`).

### Keys (session.ini)

| key | default | meaning |
|---|---|---|
| `boss_sync` | 1 | the census, BST1, the modes, the banner and the buff (0: none of it) |
| `boss_shared_classes` | `cliff` (round 35; round 34: empty) | the classes that may be shared (`cliff,higgs,...`); `none`: no boss is shared |
| `boss_status_banner` | 1 | the guest: the host's boss health in the co-op banner while the boss is local or host_only |
| `boss_hits_lethal` | 0 | round 35 S1 (section 31): the host's apply of her relayed Cliff hits; 0: his life stays >= 1 (lethal refused, the lethal guard) |
| `boss_share` | 1 | round 35 S1 (section 31): the shared Cliff (needs `boss_sync`, `cliff` in `boss_shared_classes` and both games capable) |
| `boss_buff` | 1 | the buff's applier detours |
| `boss_health_mult` | 1.25 | x health = x 1/mult damage on the authoritative copy (clamped 1.0 to 2.0) |
| `boss_buff_classes` | cliff,higgs | the classes detoured and buffed (Titan and Warrior: no hooks this round) |
| `boss_buff_when` | 1 | 1: shared mode only (both players' damage reaches one boss); 2: whenever a partner is present |
| `boss_buff_test_partner` | 0 | dev: with `boss_buff_when=2`, a partner counts as present (needs dev_tools=1 or a hidden run) |

All are in the scenario ini allow-list (testenv_core ScenarioIniKeyAllowed). The `[config]` lines:
`[config] boss_sync=%d boss_shared_classes=%s boss_status_banner=%d boss_hits_lethal=%d boss_share=%d` and
`[config] boss_buff=%d boss_health_mult=%.2f boss_buff_classes=%s boss_buff_when=%d boss_buff_test_partner=%d`.

Installed for role host or guest, and for role solo in a hidden run (no BST1 then); nothing for role none or echo.

### Census (both games, game thread, 1 Hz)

`enemy::BossActors(full, ...)`: a full registry walk every 5 s in a linear section, while a boss was seen in the last 60 s or
while the partner reports one, else every 30 s; in between the kept actor objects are read again. The first full walk logs its
cost (`[boss] census: a full registry walk took %.1f ms (%d actors, %d Cliff / Higgs)`). Cliff's life is +0x160 (round 35:
ForceReset 0x142FF25D0 fills +0x160 / +0x164 / +0x168 from his DSCliffConfig at actor+0xB8, +0x20 MaxLife / +0x24 MaxStamina /
+0x2C MaxEndurance; 0x142FE9C10, called by the applier, takes the hits off +0x160 and kills him at 0; the applier itself takes
max(entry+0, entry+8) off +0x168, his endurance. Round 34 read +0x168 here: its census, BST1 health, banner and watchdog showed
the endurance, 1000), Higgs' +0x158. The max: Cliff's config +0x20 (14000 at WW1) when that object's RTTI is DSCliffConfig
(0x144CAE510), else the highest value seen per actor id in this area (`boss::LifeOf`, tested). On a change of the bosses, their
whole life or phase:

    [boss] census (host|guest|solo): cliff:2E000:14000/14000 (m160 %.0f m164 %.0f m168 %.0f s1F4 %d)
    [boss] census (host|guest|solo): higgs:XXXXX:h/max (m158 %.0f s154 %d)
    [boss] census (host|guest|solo): none

### BST1 (channel 6)

Version 2: a 20 B header (`'BST1' | u8 version 2 | u8 n 0..8 | u8 flags (1: from the guest) | u8 0 | u32 seq | u32
sender_ms | u16 area | u16 0`) and n 48 B entries (class, phase, gs bits, actor id, guid (zero this round), position in mm,
health, max). Sent once the partner's SEH1 beacon proves channel 6 and this game's world is ready: every 1 s while it sees a
boss, else the header alone (n 0: its area) every 5 s, and at once after an area change. An entry that would not encode (e.g.
an actor id of 0) is left out, never the whole message. A message from the wrong side (both games the host, or both the guest)
is dropped. The lines:

    [boss] status from host|guest: %s id %05X health %.0f/%.0f phase %d     (per boss, on a change or every 10 s)
    [boss] status from host|guest: no boss (area %u)                        (on a change)
    [boss] status from %s dropped: both games are the %s (check the roles)  (once)
    [boss] status: waiting for the partner's SEH1 beacon (it proves channel 6) before BST1
    [boss] a bad BST1 message (%zu B, version %u) dropped (%llu so far)
    [boss] status: a BST1 not sent (%s; %llu so far)

### Modes

Per boss, the same rule on both games over the two censuses (the peer's is its newest BST1 under 12 s old): `boss::HostMode`
/ `GuestMode` (Decide: none, the host has none; host_only, the guest has none; shared, the pair has the same id (or is the
only one of its class on both sides), she has one of its class and the class is in `boss_shared_classes`; else local).
`bosssync::ForceLocal(id)` pins a boss to local until this game's area changes.

    [boss] mode %s id %05X %s (host %s, guest %s)                 (on a change; the ids, or none)
    [boss] mode none id %05X (gone: host none, guest none)
    [boss] mode forced local: id %05X until the next section edge

`bosssync::Snapshot` (both worlds' bosses, `host_side` per entry) and `bosssync::ModeName(id)` serve the boss watch.

### The guest's banner

`boss_status_banner=1`, the guest: the host's first boss whose mode is local or host_only, as `<host>'s Cliff: 80%` (the
host's STN1 name, else "Host") through `coop::SetVehicleNotice` (info, 6 s): the first value at once, then a change of 20
points or more (or 0) after 3 s, any other change after 20 s (`boss::BannerGate`); never while the watchdog's F3 banner is up
(`bosswatch::BannerUntil`: one notice slot). `[boss] banner shown: %s`.

### The buff (design G)

Two MinHook detours, byte-checked at start-up (a mismatch: that class off):

* Cliff, the applier 0x142FB6FB0 (`48 89 5C 24 20 56 48 81 EC 80 00 00 00 0F B7 42 0C 48 8B D9 B9 06 01 00 00`): entry
  floats +0 / +4 / +8 scaled before the original; the boss is the actor at comp+0x60 (its id at +8); the attack at entry+0xC.
* Higgs, the applier 0x142FEA2E0 (`48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 30 48 8B 59 48 48 8B E9`): entry
  +0x40 scaled; the boss id at [comp+0x48]+0x314; the attack at entry+0x5C.

The scale per boss is `boss::Scale(cfg, class, authoritative, partner, mode)`: 1 / `boss_health_mult` when the buff is on,
the class is in `boss_buff_classes`, this game's copy is authoritative (shared / host_only: the host's; local: each its own),
a partner is present (the link up, the partner's BST1 fresh, the same area, its SEH1 beacon under 20 s old) or the test
partner counts, and (`boss_buff_when=2` or the mode is shared); else 1.0. boss_sync hands the scales to the hooks every
second (a lock-free table: a read torn by an update gives 1.0). Only finite values with 0 < v < 9999 are scaled (the kill
sentinels stay), once per applier call (`boss::Reentry`). A fault inside the hook's work is caught (SEH) and stops the buff
(the detours pass through). The lines:

    [enemy] boss buff: byte checks %u/%u ok (%s); scale %.2f with a partner, classes %s, when %s
    [enemy] boss buff OFF for %s: byte check FAILED: %s
    [enemy] boss buff: the %s detour not hooked (%s)
    [enemy] boss buff off (boss_buff=0): no detours
    [enemy] boss buff: scale %.2f for %s id %05X: mode %s, authoritative %d, partner %d%s      (on a change; " (the test partner)")
    [enemy] boss buff: scale 1.00 for %s: mode %s (the buff applies where both players' damage reaches one boss)   (once)
    [enemy] boss scale id %05X %s attack 0x%X: damage %.1f -> %.1f, stun %.1f -> %.1f          (the first 20 scaled hits)
    [enemy] boss scale summary: %u hits, damage %.1f -> %.1f in %.0f s                         (every 10 s with hits)
    [enemy] boss buff FAULT in %s: the buff stopped (the detours pass through)
    [enemy] boss buff stopped after a fault: %llu hits were scaled before it

And boss_sync's own: `[boss] sync on (%s): census at 1 Hz, BST1 %s, shared classes %s, banner %d, buff %d%s (read only: no
boss state is written to either world)`, `[boss] sync off (boss_sync=0): ...`, `[boss] census off: the enemy census is off
(its byte checks)`, `[boss] boss_buff_test_partner=1 ignored: it needs boss_buff_when=2 and dev_tools=1 (or a hidden run)`.

### Proof in a hidden run

`boss-buff-ww1` (solo, `# select: probe`): `boss_buff_when=2`, `boss_buff_test_partner=1`, dev_tools=1; the WW1 order and
story_area 500 as boss-probe-ww1. Required: the install line with 2/2 checks, `[boss] census (solo): cliff:...`, the mode
host_only line and `[enemy] boss buff: scale 0.80 for cliff id ...: mode host_only, authoritative 1, partner 1 (the test
partner)`. Optional: a `[enemy] boss scale id ... cliff ...: damage A -> 0.8 A` line, and the census line's life (+0x160)
falling; round 35 P reaches Cliff for it as boss-fight-ww1 does (section 30), those steps optional here.

### Not proven yet

* That Cliff can be reached and hit in a hidden run (he stayed beyond 300 m), so the scaled-hit lines are unseen.
* Which thread runs the appliers (the hooks need no particular one; their lines go through LogLater).
* Higgs: never spawned in a probe (Q5); his detour and offsets come from the decompile only.
* Shared mode: round 34 had no freeze lever for the guest's copy, so `boss_shared_classes` stayed empty. Round 35 S1 (section 31)
  built and proved the shared Cliff, and `cliff` is its default since round 35.
* `boss_hits_lethal` changes nothing this round (no boss hits are relayed; round 35 S1: it gates her relayed Cliff hits).

## 29. Sections (round 34)

Round 34 E and H, adapted to the probes (section 27; runs 20261128-21xxxx). In WW1 (area 500) both worlds run the mission, the
enemy gate goes on with equal ids, and the soldiers come in waves (about 100-110 DSMuleGameActor, each with the warrior damage
component DSWarriorDamageComponent, vtable 0x143DC4988, and no DSMuleDamageComponent). About 1 in 4 wave soldiers enters with
an error above 20 m (up to 60 m): a wave soldier that differs between the worlds. Each world has its own Cliff (section 28).

Nothing here writes to a save, calls a game server, starts an order or a mission on the guest, or relays NotifyBeatBoss /
NotifyBossBattle or game state bits 15 / 16 into the guest's world. No fallback ever touches the host's mission, a save or a
game state bit: each one only reduces sync.

Files: `native/mod/enemy_sync.cpp/.hpp` (section awareness, far entries, the dead mirror in a section, the fire loop, the
stall test, the watchdog's accessors), `native/mod/enemy_combat.cpp/.hpp` (the section key at both lethal sites, the section
tag, the HIT events, "no effect", the warrior component's vtable), `native/mod/enemy_rules.hpp` (`SectionFarEntry`,
`SectionDeadReleaseDue`; `tests/enemy_rules_tests.cpp`), `native/mod/boss_watch.cpp/.hpp` (the watchdog), `native/mod/boss_rules.hpp`
(`boss::Watch`, `boss::Escalation`; `tests/boss_rules_tests.cpp`).

### Keys (session.ini)

| key | default | meaning |
|---|---|---|
| `enemy_hits_lethal_section` | 1 | her lethal rounds count in a linear section (erules::LethalAllowed with `enemy_hits_lethal`): the host's ApplyGate and the guest's refusal each use their own key. Design E3: 0 until `two-games-section-enemy-ww1` passed with it on (run 20261128-224229: the guest's lethal test HITs killed soldier 0200C, `cause guest HIT`), then 1 (v0.48.0) |
| `boss_watch` | 1 | the watchdog: the verdicts B1-B5 in the log and F1 (release a statue mirror) |
| `boss_fallback` | 1 | F2 (section local AI for an id) and F3 (enemy sync off for the section, the banner); 0: the verdicts and F1 only |

`[config] enemy_hits_lethal_section=1 boss_watch=1 boss_fallback=1` at start-up (the defaults).

### Section awareness (both games)

The enemy tick reads the area (game::ReadArea) every tick; a linear section is any area SectionLabel names. On each entry or
exit:

* `[enemy] section: in WW1 (area 500): enemy sync on|waiting|off` (` (the boss watch turned it off for this section)` after F3)
* `[enemy] section: out of WW1 (now area 100): enemy sync on|waiting|off`

In a section the HIT / HITRES / OUTCOME lines end in ` (section WW1)`; the 5 s mirrors line adds `; far entries N, dead
released N`.

### Lethal hits in a section

`erules::LethalAllowed(enemy_hits_lethal, enemy_hits_lethal_section, in_section)` at both sites. The host refuses as before
(`HIT refused ... : lethal (...; lethal %d, enemy_hits_lethal %d, section key %d) (section WW1)`); the guest's notice says which
key: `[enemy] hits: her lethal rounds are refused here (enemy_hits_lethal_section=0|enemy_hits_lethal=0; attack 0x.. does
damage)`.

The guest's mirror of a soldier the host's OUTCOME says is dead, in a section:

* `[enemy] mirror id=XXXXX dead on the host (section WW1): it lies dead with the host's frames, released in 3 s (hidden and asleep here)`
* 3 s later (`erules::SectionDeadReleaseDue`) it is released through the usual path, which hides it and puts it to sleep:
  `[enemy] mirror dead: id XXXXX hidden (released dead; the host's is dead; a88 0x.. -> 0x..)`. The hide now checks that the
  actor is still that in-use MULE first (`... NOT hidden (...: the actor is no longer that in-use MULE: nothing called)`), sets
  only the bits not set yet, and reads a88 back (`NOT hidden (...; ..., a call FAULTED | the bits did not take)`). It keeps
  the bits it set: the show and wake later (a revive, sync off, F3, a link or world change, a reset, a fault) clears only
  those, never a hide or sleep the game set itself.

A HIT applied whose target shows no change after 10 ticks (health, stamina and state the same; the game swallowed it, e.g. a
warrior particle hit) is no fault: `[enemy] HITRES applied, no effect id=XXXXX (#n): health h stamina s state u unchanged after
10 ticks (...; n in all)`.

The warrior damage component: its vtable is byte-checked at install (`[enemy] hits: the warrior damage component's vtable ok
(...)`, or `[enemy] hits: byte check FAILED: DSWarriorDamageComponent's vtable (the warrior vitals stay unread; not fatal)`).
It is used for reads only; the outcome setter keeps the MULE component check.

### Far entries

A mirror that enters more than 25 m from her copy in a section (`erules::SectionFarEntry`) is still placed at the host's place;
logged once per id: `[enemy] mirror entry far in section WW1: id XXXXX err E m (a wave soldier that differs between worlds:
placed at the host's)`.

### The fire loop (hidden runs, the guest)

`enemy_look -12 <s, 0 = 90; -1 stops it> [attack]` fires at the nearest live mirror until the host's OUTCOME dead for one of
them or the timeout. attack 0: her rifle (`enemy_look <id> 5 1.0`, then `shots 4 2 2`, every 4.5 s); else test HITs of that
attack (`enemy_hit_send <attack> 4 <id>`, every 1.5 s). Lines: `[enemy] fire loop on: test HITs (enemy_hit_send)|her rifle
(enemy_look, shots 4 2 2), up to N s (...)`, `[enemy] fire loop: target id XXXXX (...)`, `[enemy] fire loop: burst n at id
XXXXX (...): ...`, `[enemy] fire loop: id XXXXX dead (the host's OUTCOME) after T s, n bursts`, `[enemy] fire loop: timeout
after T s (...)`, `[enemy] fire loop: stopped (...)`.

### The watchdog (boss_watch, design H)

`native/mod/boss_watch.cpp`: 1 Hz on the game thread of both games (role host or guest), only while this game is in a section
or a boss is known (bosssync::Snapshot); otherwise every watch starts again. One `boss::Watch` per mirror (B1, B3) and per
boss class (B2, B4, B5). A cutscene here or on the partner (esync::CutsceneNow, scene::GetCutSync), its 2 s tail and a world
not ready on either game suppress all of it (`bosssync::BothWorldsReady`: this game's world, and the partner's newest BST1
under 12 s old, or its SEH1 beacon under 20 s old before any BST1). B1 never sees the mirrors held without frames on purpose
(the round-23 down hold and keep, a V3 seat).

| verdict | severity | condition | fallback |
|---|---|---|---|
| B1 statue | BROKEN | a mirror whose newest frame is older than 3 s, for 5 s | F1 |
| B2 two bosses | BROKEN in shared mode, a note in local | the same class in both worlds, not mirrored, for 5 s | F2 (BROKEN only) |
| B3 hits lost | BROKEN | >= 5 HITs sent (the link took them) in 10 s with no HITRES at all and none applied, or a refusal of values, of lethal while the partner's BST1 area is ours, or of world twice in 10 s (any other refusal answers its HIT) | F2 |
| B4 host stall | warning | the host's boss moved < 0.2 m, no damage, no phase change for 30 s with a player within 40 m | none |
| B5 divergence | warning | in local mode, her boss more than 30 m from the host's for 10 s | none |

* F1: that mirror released now through the usual release path.
* F2: that id local until the next section edge (bosssync::ForceLocal for a boss; esync::SectionLocal: released and never
  entered again). Its HIT events are skipped from then on, and a verdict on an id already local takes nothing more: one
  target never makes F3 alone. When B1's F1 and a BROKEN B3 / B2 rise in one step, both are taken.
* F3 (F2 on two ids in one section, or a watchdog FAULT): enemy sync off on this game for the section (the gate reads off,
  every mirror released, and the SEH1 beacon carries no enemy parts, so the partner's gate reads off too: both games run
  their own enemies) and the banner "Enemy sync off for this fight: each game runs its own enemies" (warn, 8 s).
* The next section edge (GetSectionEvents' edges, which move on the host only, plus this game's own area changes: on the
  guest her own area changes alone) ends F2 and F3; it clears the notice only while F3's own banner is still up. After a
  watchdog FAULT only this edge check still runs, so the fault's F3 ends there too (a fault in the edge check itself
  restores sync at once: `[enemy] boss watch FAULT: the section edge check stopped too (any F3 ended now)`).

Lines:

* `[enemy] boss watch: installed (boss_watch=1 boss_fallback=1; ...)` / `[enemy] boss watch: off (boss_watch=0)`
* `[enemy] boss watch on: id XXXXX cliff at (x, y, z), authority local, partner D m` (once per boss)
* `[enemy] boss watch: BROKEN|warning|note B1 statue|B2 two bosses|B3 hits lost|B4 host stall|B5 divergence id XXXXX (evidence)`;
  the evidence: B1 `frame age A s for F s; a mirror`, B2 `a cliff in both worlds, not mirrored, mode M for F s`, B3 `N HITs sent
  in 10 s, none|some applied[, a refusal of lethal / values / world]`, B4 `moved D m, no damage, no phase change for F s, a
  player within 40 m`, B5 `her cliff D m from the host's for F s`
* `[enemy] boss fallback: release mirror|section local AI|sync off for [class ]id XXXXX (B.. ...)`
* `[enemy] boss fallback: <F> for id XXXXX not taken (boss_fallback=0)`
* `[enemy] section local: id XXXXX never entered again until the next section edge (boss watch F2: ...)`
* `[enemy] section sync off: F2 twice (until the next section edge)`, then `[enemy] sync off in section WW1: F2 twice (banner shown)`
* `[enemy] boss fallback ended: a section edge, WW1 -> ? (area 500 -> 100)` and `[enemy] section sync restored: a section edge,
  ... (n local id(s) cleared, sync back on the gate)`
* `[enemy] boss watch FAULT: the watch stopped (F3: enemy sync off for this section | boss_fallback=0: nothing else changed)`

### The stall test (hidden runs)

The lease gives a silent mirror back after 1.5 s (near) or 3 s (far), before B1 could ever hold, so `enemy_stall_test <s>` (0
ends it, at most 120) does both halves: on the host no SEN1 for s seconds (`[enemy] stall test: SEN1 not sent for S s (hidden
runs)`), on the guest the mirrors' silence release held for s seconds (`[enemy] stall test: the mirrors' silence release held
for S s (hidden runs; a statue for the boss watch's B1)`); `[enemy] stall test: ended (...)` when it runs out. B1 needs about
8-9 s, so the scenario uses 12 s on both games.

### Proof in hidden runs

* `two-games-section-enemy-ww1`: `enemy_hits_lethal_section=1` on both; the WW1 order started (required: the soldiers come
  with the mission) and the WW1 entry of `two-games-boss-probe-ww1` (each game skips its intro once); the section line on both
  with enemy sync on, >= 3 mirrors; the fire loop with 0x47 until a HITRES applied, then 0x01 until the host's OUTCOME dead
  caused by her HIT (`cause guest HIT #n`, waitnew: the soldiers also kill each other), her OUTCOME, the dead-on-host line and
  the dead mirror hidden; story_area -1: every mirror released, the section left. nolog: FAULT, a refusal of world or lethal,
  NOT hidden, an F2 / F3.
* `two-games-boss-watch-forced`: the host with `enemy_hits_lethal_section=0`, the guest with 1. The stall test (B1, F1, the
  lease release, the mirrors back), the fire loop with 0x01 (the host refuses lethal: B3, F2, then B3 on the next mirror: F3
  with the banner); story_area -1: the fallback ended and sync restored.

### Not proven yet

* None of round 34 E / H has run in a hidden run: every line above is from the code.
* That a lethal test HIT (0x01) kills a WW1 soldier through its warrior component (the swallowed-particle case would log "no
  effect"), and the dead-mirror hide in a section.
* Her rifle in WW1 (the fire loop's attack 0): Sam may hold no weapon there.
* F2 / F3 and the banner (boss_sync's own banner waits while F3's is up).
* On the guest GetSectionEvents does not move (scene_sync counts edges on the host only): her fallbacks end at her own area
  change. The host leaving a section first is no B3 for its lethal refusals once its BST1 (sent at once on its area change)
  says another area; the second or so before that BST1 arrives is not covered.
* "Her local hits on non-mirrored boss-class entities" (design H's inputs) are not counted: B3 sees only the relayed HITs.

## 30. Round 35 P: reaching, hitting and holding Cliff (probe tooling, hidden runs)

These are tools for the round 35 runs that fight Cliff (WW1, story point 13) and test a freeze lever on him. `shots 11`, `enemy_look -13` and the boss lever work in hidden runs only (`automation::Enabled()`). Two parts are not gated that way:

* `anim_census -13` only reads, and it runs wherever `anim_census` runs.
* The life fix (`boss::LifeOf`, `enemy::CliffMaxLife`) is live in real host and guest sessions too. That is intended (critic C1): round 34's census, BST1, banner and watchdog read his endurance as his life.

Every game address that is newly called or read is byte-checked first.

### His life

In `enemy::BossActors` (section 28), Cliff's life is m[0] = +0x160. For Higgs it is +0x158. `life_max` is his DSCliffConfig +0x20, and `f1F8` / `s1FC` are his flags and battle phase.

The census vitals (`enemy_census` flag 8 and `boss_probe`'s 1 Hz vitals) now start with the life:

    [boss] vitals DSCliffGameActor actor 2E000: life 14000.00/14000 m160 14000.00 m164 2500.00 m168 1000.00 s1F4 %d f1F8 0x%08X s1FC %d, %.1f m

The field reads `life <+0x160>/<config +0x20, or ? when unread>`. The m160 / m164 / m168 fields stay so older patterns still match.

boss_sync's census, the BST1 health and max, the guest's banner percent and the watchdog's host health all follow this life (`boss::LifeOf`).

### Aim and reach

* `shots 11 <x> <y> <z>` points the steered aim (`shots 4 <deg> 1|2`) at a world point for 60 s. It logs:

      [shots] aim at point %.2f %.2f %.2f (the steered aim, shots 4 <deg> 1|2, points there for 60 s)

* `enemy_look -13 <m> [aim height m, default 1.4]` works on the nearest boss of `enemy::BossActors`, Cliff or Higgs. (enemy_look's other modes walk MULEs only.)
  * Sam goes m from it (default 18), on the line from where he stands.
  * The ground z follows the slope between the boss and Sam (`eprobe::BossLookPoint`, unit-tested) when Sam is within 60 m flat and 10 m of height: boss z + dz x (m / flat), so it is extrapolated past Sam when he stands nearer than m, and clamped to 2 m beyond the two heights. Otherwise, or with Sam on top of the boss, it is the boss's z.
  * The dev_goto tracker places him (`dev::GotoFacing`): PlaceOn mode 1 at that z + 0.5, placed again while the ground streams in. It never uses the topmost-ground snap, which dropped Sam on roofs.
  * Round 35 S0: that z is the ground under the target spot when a static-layer ray finds it there (`dev::GroundUnder`, from 20 m above the slope's z to 200 m below it); otherwise the slope's z, and dev_goto's own ground check decides (a hang over no ground is no longer `settled`). In run `20261129-110523` the guest's 25 m spot was Cliff's z with no ground under it; she fell about 1000 m. The look line's Sam part ends with `the ground there`, `the ground unchecked (ray r): the slope's z` or `no ground found there: the slope's z`.
  * Sam faces the boss, and the steered aim follows its entity for 3 min (`shots::SetAimEntity`).
  * `waitworld <s> goto` waits on the move.

      [enemy] look boss id=%05X class cliff|higgs at %.1f m (life %.0f/%.0f; it stands at x, y, z; Sam to x, y, z, <ground>): <goto line>
      [enemy] look boss: no boss known (the boss census has none): refused

* `anim_census -13 <tag>` logs the nearest boss's body, so a run can read Cliff's joint count and layout (critic U3). Its lines:
  * `[census] boss tag=<tag>: id %05X cliff entity %p at %.1f m`
  * the census's body lines, including `[census]   anim ...; skeleton %p (%d joints, layout %08X, ...)`
  * `[census] done tag=<tag> (boss)`
  * `[census] boss tag=<tag>: no boss known ...` when there is none.

### The boss lever (`enemy_probe 20 <lever> [s]`)

The lever runs for 30 s by default. `enemy_probe 20 0` or `enemy_probe 9` releases it early.

It works on the nearest realized Cliff (`enemy::NearestBoss`, vtable 0x143E2C958). It refuses when:

* +0x1F8 already has bit 14;
* he is hidden or asleep (actor +0x88 bits 0 / 1), since Occupied{1} would show and wake him (0x142FF2698..0x142FF26C0);
* a cutscene runs or the world unloads (the stop rule below);
* another lever, its after-release watch or a pending restore runs, or a MULE probe test runs. Both probes arm the shots observer's owner table, which clears every count, so the MULE test refuses while a lever runs too.

| lever | what |
|---|---|
| 1 | Posts MsgGameActorSequenceOccupied{1} once (PostToActor 0x1422FB870, immediate; kOccupiedVt 0x143CFC0B8). His handler 0x142FF2660 sets +0x1F8 bit 14. |
| 2 | Lever 1, plus his start transform every tick: Cliff's own vt+0x10 0x142FE3550, then Entity_ExportedSetWorldTransform 0x142361EA0. 0x142FE3550 has the same 32-byte prologue as the MULE's kVtSet 0x142ACFEB0, but it is another function (it writes +0x320 / +0x338, the MULE's +0xEB0 / +0xEC8). The call is safe because his own vtable slot is checked. |
| 3 | Lever 2, plus +0x1F8 bit 12 (the applier's no-damage / x0.1 bit) for the duration. It is set with InterlockedOr, and set again (logged once) if the game clears it. |
| 4 | The control: nothing is posted or written. It logs the same lines, without the after-release watch. |

Each tick, before any call on him:

* **The stop rule** (`eprobe::BossLeverStopFor`, unit-tested) reads DSGameState current | requested and the local area:
  * Loading 0x400000 or AreaChanging 1 << 29: the world unloads.
  * Another area than at the start, or none readable: the area changed.
  * Cutscene 0x40, Movie 1 << 18 or InGameCutscene 1 << 19: a cutscene. His Occupied{0} calls vt+0x138 0x142DCA0F0, which hides and sleeps him while gs bit 6 is set, and an asleep entity refuses all damage (critic C5, C12).

  Any of them releases the lever at once: `[boss] lever L id X released early: <why>`.
* **Abandon:** Cliff is no longer realized with the lever's entity, or the game has begun removing it (entity +0x88 bit 31, World::RemoveEntityNow's mark before the destroy list). Nothing is called on the entity then. While the actor is still his (vtable, in use, id), the lever's own bit 12 is cleared and Occupied{0} is left pending until he is realized again. A freed or reused actor is left alone.
* **The drift** is read before this tick's set. Read right after the set, entity +0xC8 is the value just written, so the old drift was always 0. Under levers 2 and 3 it is the mover's push since the previous tick's set (`since the last set`), and `pushed` sums it. Under 1 and 4 it is his distance from where the lever started (`from his start`).
* **Occupied:** the seconds with bit 14 set are counted (`held N of M s`). The game dropping bit 14 mid-lever (a ForceReset, C6, or its own Occupied{0}) is logged once.

At the end of a lever:

* Occupied{0} is posted, but only if this lever posted Occupied{1}.
* Bit 12 is cleared only if this lever set it and the game never held it too (`eprobe::BossBit12Clear`). 0x142FC78B0 sets +0x1F4 = 1 and +0x1F8 |= 2 | 0x1000 together (C2). When +0x1F4 is 1 or +0x1F8 bit 1 is set, now or at any tick of the lever, the bit stays and that is logged.
* Actor +0x88 is read before and after. Bits the release itself set (`eprobe::BossRestoreBits`; vt+0x138 in a cutscene) are undone once he is realized and no cutscene runs. That uses his own vt+0x48 0x142FC58B0 (SetHidden: the base 0x1422F7CB0, then 0x142FF6610(!hidden)) and vt+0x50 0x1422F7FE0 (SetSleeping). It gives up after 180 s.
* Then 15 s are watched, read only: how far he moves from where he was released, his entity's rounds, +0x1F8, phase, state, life and +0x88.

"His entity's rounds" are the shots observer's count of bullets whose owner is his entity (`shots::ShotsBy`). His slot is reserved when the lever starts (`shots::ReserveOwner`), so 16 other shooters cannot starve it. Whether his DSCliffWeaponComponent's bullets carry his entity as their owner is unverified, so the line says so. When every slot was taken, the uncounted rounds of other owners are named in the line.

The lever is SEH-guarded: a fault releases it.

The byte checks run once, and all of them must pass or the lever is off:

* the 32 bytes of Cliff's vt+0x10 0x142FE3550, and the slot [0x143E2C958 + 0x10]
* the Occupied handler's 32 bytes
* the 30 bytes of his vt+0x48 0x142FC58B0, and the slot [0x143E2C958 + 0x48]
* the 18 bytes of SetSleeping 0x1422F7FE0, and the slot [0x143E2C958 + 0x50]
* the enemy probe's own checks (PostToActor, the Occupied vtable, the entity setter)

The lever's log lines:

    [boss] lever byte checks: 7/7 ok                         (or: [boss] lever byte check FAILED: <what> at 0x<va>)
    [boss] lever L id %05X on for %.0f s at (x, y, z), %.1f m: +0x1F8 0x%08X -> 0x%08X (occupied %d), a88 0x%X, phase(+0x1FC) %d, state(+0x1F4) %d, life %.0f[ (the control: nothing posted or written)]
    [boss] lever L id %05X: drift %.2f m (since the last set|from his start), +0x1F8 0x%08X (occupied %d), phase(+0x1FC) %d, state(+0x1F4) %d, life %.0f      (1 Hz)
    [boss] lever L id %05X released: max drift %.2f m (since the last set|from his start), pushed %.1f m, sets %u, his entity's rounds %u (owner unverified[; n rounds of other owners uncounted: the owner table full]), +0x1F8 0x%08X -> 0x%08X (occupied %d; held %.0f of %.0f s), a88 0x%X -> 0x%X, phase(+0x1FC) %d, state(+0x1F4) %d, life %.0f, %.0f s (<why>[; a release call FAULTED])
    [boss] lever L id %05X after release: moved %.2f m in %.0f s, his entity's rounds %u, +0x1F8 0x%08X (occupied %d), phase(+0x1FC) %d, state(+0x1F4) %d, life %.0f, a88 0x%X
    [boss] lever L id %05X after release: Cliff left the world after %.0f s (moved %.2f m so far)
    [boss] lever L id %05X released early: a cutscene|the world unloads|the area changed
    [boss] lever L id %05X: +0x1F8 bit 14 was cleared by the game (+0x1F8 0x%08X, state(+0x1F4) %d, %.1f s in)
    [boss] lever L id %05X: +0x1F8 bit 12 was cleared by the game: set again
    [boss] lever L id %05X: +0x1F8 bit 12 kept: the game holds it too (state(+0x1F4) %d, +0x1F8 0x%08X[; seen during the lever])
    [boss] lever L id %05X: the release hid|slept|hid and slept him (a88 0x%X -> 0x%X): undone once no cutscene runs
    [boss] lever L id %05X restored after the cutscene (shown and woken)|on his return (Occupied{0}): +0x1F8 0x%08X -> 0x%08X, a88 0x%X -> 0x%X[ (a call FAULTED)]
    [boss] lever L id %05X: the pending restore dropped: the actor was freed or reused (nothing restored)
    [boss] lever L id %05X: the pending restore given up after 180 s (+0x1F8 0x%08X, a88 0x%X)
    [boss] lever L id %05X ABANDONED: <why> (bit 12 cleared|kept (the game holds it too)|not the lever's, Occupied{0} pending until he is realized again|not needed)
    [boss] lever L id %05X ABANDONED: <why>; the actor was freed or reused (nothing restored)
    [boss] lever L: no Cliff known (the boss census has none): refused
    [boss] lever L: the Cliff %05X is not realized (or unreadable): refused
    [boss] lever L refused: a cutscene|the world unloads|the area changed
    [boss] lever L id %05X refused: +0x1F8 0x%08X already has Occupied (bit 14)
    [boss] lever L id %05X refused: he is hidden or asleep (a88 0x%X)
    [boss] FAULT in the boss lever ...: released

### Scenarios (`# select: probe`, `-SeedSaves story-pack`)

Both WW1 scenarios start with a 1.5 s walk (`pad none 1500 ly=32761`) to wake the pad. In run b35b (solo, point 13), every `pad` step said `the game read the pad 0 times`, with `device=1` in slot 0. The wheel never opened and LT+RT fired nothing. Why a solo hidden game sits on device 1 is not known yet (the two-game runs read the pad on `device=3`).

* `boss-fight-ww1` (solo, `boss_buff=0`):
  1. The pad walk, then gear in area 100: `dev_give 1`, `dev_give 5`, `dev_ammo 1`.
  2. Order 39 (id 320), then `story_area 500` with the intro skipped.
  3. The shield (`enemy_probe 5 1`) and `dev_god 2`, then the weapon wheel.
  4. `dev_goto` to the arrival marker (-4.9 -65.9 87.4), then to 18 m short of Cliff (11.6 -80.77 86.9). A new vitals line (`waitnew`) must put Sam within 100 m.
  5. `anim_census -13 351`, `enemy_look -13 18 1.4`, then three `shots 4 2 2`.

  Required:
  * the game reads the wheel's `pad dpad_right 900` step (`the game read the pad [1-9]`). It is checked before the bursts, so a dead pad fails there;
  * a new `[shots] enqueue: ... => ours (1)` after the first burst;
  * his life below 14000 in a new vitals or census line after the bursts.
* `boss-freeze-ww1` (solo): the same reach and one burst. Then `waitworld 30` (no cutscene), the control `enemy_probe 20 4 15`, and levers 1, 2 and 3 for 15 s each.
  * Required: each one's on, 1 Hz and released lines, and each lever's after-release line.
  * Optional:
    * Cliff alerted before the control: a vitals line with s1FC not 0, or our round. Without it, a still Cliff under a lever proves only the lever's mechanics (U1).
    * Lever 2's max drift below 0.5 m.
  * The levers run in a row on one Cliff. Occupied{1} stops his live weapon objects, and Occupied{0} only re-enables the set (C5), so his rounds under 2 and 3 are not independent of lever 1.
  * `nolog` on any ABANDONED, released early or refused line.
* `boss-buff-ww1` now uses the same reach and bursts (optional steps there). Its life check takes a new census line only.
* The order sweep needs no scenario of its own. Run b35b (`r35-reach-ww1`, 20261129-082923, point 13, read only) logged every order:

  | order | id | area |
  |---|---|---|
  | 16 | 20130 | 1100 |
  | 46 | 20430 | 1200 |
  | 54 | 500 | 510 |
  | 64 | 20610 | 1400 |
  | 65 | 615 | 600 |
  | 67 | 630 | 520 |
  | 68 | 20640 | 100 |
  | 69 | 650 | 600 |

  `story-order-sweep` and `r35-reach-ww1` were removed.
* Neither WW1 scenario waits for a second intro. Runs 20261128-212216 / 212618 and b35b saw only one cutscene after the jump. b35b's second `?waitnew 40 [self] cutscene` timed out, and a pause opened then lands in gameplay. Instead, the levers refuse in a cutscene, or end early when one starts.

### Not proven yet

* None of this has run in a hidden run. Every line above comes from the code and from static byte reads of ds.exe.
* Why the solo game's pad is on device 1 and reads nothing (b35b). The pad walk is a guess.
* That the wheel's upper-left slot holds a dev_give weapon on the point 13 save, and that Cliff fights back at 18 m.
* What Occupied, the held place and bit 12 do to his AI. The lever runs are that test.
* Whether his weapons' bullets carry his entity as their owner (his rounds could read 0 while he fires).

## 31. Round 35 S1: shared Cliff

In a two-game session where both worlds run WW1 (area 500) and each has its own Cliff (DSCliffGameActor, vtable 0x143E2C958,
actor 2E000), Cliff becomes ONE boss, the host's, when his class is in `boss_shared_classes` and both games are capable. The
host's Cliff fights as before and is the only one that takes damage; the guest's Cliff is frozen and becomes a copy of his.
Anything missing or failing gives her copy back and the pair is local again (section 28: each world its own Cliff). Higgs and
the other bosses are not shared this stage (S2 / S3).

Nothing here relays NotifyBeatBoss 0x1433CA050 / NotifyBossBattle 0x1433CA0C0 or game state bits 15 / 16 to the guest, writes
the game's save, or starts anything in her world. Her copy is never killed on her side.

Files: `native/mod/boss_share.cpp/.hpp` (the module), `native/mod/boss_share_rules.hpp` (pure: the SBS1 / BHT1 codecs, the
capability rule, the guest's step, the life clamp, the host's hit gate, the lethal room; `tests/boss_share_rules_tests.cpp`).
Hooks in existing files: boss_sync (the capability gate, BST1's flag, `bosssync::CliffShare`), enemy_combat (OnHit on her copy,
`ecombat::BossApply`), boss_buff (her copy's damage not applied, the host's lethal guards, both inside the Cliff applier detour
0x142FB6FB0), enemy_sync (the freeze, place and pose helpers, `esync::BossShareCheck`), link (BHT1's queue, the combat frame
kind 5), boss_watch (her copy counts as mirrored; F1 releases it).

### Keys

`boss_share` (default 1) turns the module on; it needs `boss_sync=1`. `boss_shared_classes` stays the per-class switch; its
default is `cliff` since round 35 (`two-games-boss-share-ww1` passed twice, WW2 and Vietnam once each, and the guest's section
safety, run 20261129-134939). `boss_hits_lethal`
(default 0) applies to the host's apply of her relayed hits: with 0 his life stays >= 1 ("The host" below). The `[config]`
line ends `boss_hits_lethal=%d boss_share=%d`. All three are allowed in a scenario's `ini` and over `launcherini`.

### Capability (boss_sync, 1 Hz)

Each game advertises in BST1's flags: the guest `kBstShareReady` (2), the host `kBstShareHost` (4), only while `boss_share` and
`boss_sync` are on, `cliff` is in its `boss_shared_classes`, and its own checks pass: the share byte checks, no hold-off, the Cliff
applier detour in (`bossbuff::Hooked`), and for the host the boss apply path (`ecombat::BossApplyReady`), for the guest the
OnHit capture (`ecombat::BossCaptureReady`). `bshare::Capability`: on when this game is capable and the partner's newest BST1
(younger than 5 s) has its flag. For a paired Cliff whose mode would be shared, boss_sync keeps it shared only when capable,
else local. Each change logs once:

    [boss] share cliff XXXXX: on (both games capable)
    [boss] share cliff XXXXX: off (<the class is not in boss_shared_classes | this game's checks did not pass | the partner does not advertise it ... | the partner's flag is stale (no BST1 for 5 s)>)

Install logs `[boss] share on (<role>): cliff is|is NOT in boss_shared_classes, byte checks ok|FAILED (not capable), gauge ok|off,
boss_hits_lethal 0|1` or `[boss] share off (boss_sync=0|boss_share=0): Cliff stays local in both games`.

### The host

* The sender: while the pair is shared and linked, `[boss] share: host sending cliff XXXXX (SBS1 10 Hz; her hits applied here,
  boss_hits_lethal n)`. Every 100 ms an SBS1 on the unreliable combat frame (kind 5): place, yaw, velocity, life, max, stamina,
  +0x1F8, state, phase and, when a pose slot is his, his pose. `[boss] share: SBS1 #n sent (...)` for #1 and every 600th. It
  stops with `[boss] share: host stopped sending cliff XXXXX (<why>; n SBS1 sent, n with his pose)`.
* The pose slot: one of the enemy pose slots (`enemy_rules` PoseAlloc kind `kBoss` = 3) is borrowed for his capture, only when
  one is free and his skinned model has the 77-joint sam layout; any MULE take wins it back (`... given up (a MULE took it):
  SBS1 without his pose for now`). Retried every 5 s.
* Hits: her BHT1 hits (and `boss_hit`) go through `bshare::HitGate` (shared, the paired id, realized, not dead (state 2), not
  phase 3, not asleep or hidden (+0x88 bits 0 / 1), the point within 8 m of his root, a known attack, sane values, at most 10 a
  second, lethal only with `boss_hits_lethal=1` or life > 1), then `ecombat::BossApply`: the HIT apply's direct path on his
  entity with the credit stamp (owner = the session's credit id, serial `0x5B......`). With `boss_hits_lethal=0` each applied
  relayed hit sets its own lethal guard (up to 8 pending, `bossbuff::SetLethalGuard`, set before the apply and dropped when the
  apply does not deliver): the handler 0x142FC8160 only queues the entry (comp +0xA8 / +0xB0) and the applier takes it later,
  so the guard lives until that hit's entry (that actor, that attack, or an entry the handler merged it into: +0x68 bit 22)
  reaches the applier, plus the rest of that queue flush (2 ms), or 1 s at most. The Cliff applier detour caps such an entry's
  life damage (+0) so that his life stays >= 1 (`bshare::LethalRoom` with his config's largest multiplier; `[boss] lethal
  guard: ...`). Entries no pending relayed hit names pass (the host's own hits, the game's scripted entries). The result goes
  back to her as a BHT1 result. Lines (his life read back once
  it moved, or after 600 ms): `[boss] her hit #n on cliff XXXXX attack 0x..: applied (life a -> b)` / `refused (<why>)`.
* A fault in the apply: `[boss] FAULT in the boss apply`, and the boss apply stops for the session.

### The guest

* The freeze: when the pair is shared, her Cliff is realized and alive, an SBS1 is younger than 500 ms and the host's Cliff is
  within 250 m of hers: `MsgGameActorSequenceOccupied{1}` posted to her Cliff (PostToActor 0x1422FB870, the message's ctor
  0x1422FD130, vtable 0x143CFC0B8), and +0x1F8 bit 14 read back: `[boss] share: her Cliff XXXXX frozen (the host's XXXXX, d m
  away; +0x1F8 0x.. -> 0x..; pose slot k|none; gauge ok|off)`, or `... NOT frozen (...): local` and a 5 s hold-off. Her copy's
  OnHit is redirected (`ecombat::SetBossMirror`) and its other damage not applied (`bossbuff::SetMirrorActor`). Never frozen
  (`her Cliff XXXXX: none (<why>)`, the pair stays local and it is tried again each tick): while her Cliff or the host's (SBS1's
  hidden / asleep flags) is hidden or asleep (+0x88 bits 0 / 1: Occupied{1} would show and wake hers, his handler 0x142FF2660
  calls vt+0x48 / vt+0x50, and nothing would hide her again), and while her Cliff's +0x1F8 already has bit 14 (the game's own
  sequence hold, which our Occupied{0} would end; or a release of ours still pending).
* The place: his SBS1 track (rendered with the MULE mirrors' delay) through `erules::Band`: within 2 m his vt+0x10 (0x142FE3550)
  then `Entity_ExportedSetWorldTransform` 0x142361EA0, beyond it the actor teleport 0x1422F8D90. Not holding (10 m after 3
  teleports in 2 s): released, 5 s hold-off.
* The pose: the host's pose (SBS1's JointFrame, layout 0xBE39C83F) pushed into a borrowed enemy pose slot
  (`[boss] share: her pose slot k applies the host's pose on XXXXX`, logged at the freeze when a slot was free, and again when
  one is borrowed after a MULE took it), with the same yield to MULEs as the host's.
* SBS1 is unreliable: a frame whose seq is at or before the newest accepted one (within 64, under 3 s) is a reorder and dropped
  whole (its life and pose too; `bshare::SbsAccept`, counted `late`); the host keeps one seq across sender restarts. While her
  copy is frozen, frames of another host Cliff id than the one it was paired with are ignored (`[boss] share: an SBS1 of the
  host's cliff XXXXX ignored: her copy follows XXXXX`), so a changed pair ends in the 3 s release.
* The life: the host's life clamped to [1, max] written into her copy's +0x160 (`[boss] share: her copy's life a -> b (the
  host's c)`, the first 40 and every 50th), and her HUD gauge posted the way the game's life function 0x142FE9C10 does, only when
  its int value changes: the message (ctor 0x14240B760, vtable 0x143DA5DF0, +0x18 = 0x17, +0x1C the HUD id from the
  DSCliffDamageComponent's [+0x58]+0x314 or 0x1FFFFF, +0x20 = 0x34D394F, +0x24 life, +0x28 max, +0x30 = 0) posted with
  0x1433BACF0 to the manager at 0x147C0AFD8, then its dtor 0x1419F0360. The component (vtable 0x143E2C8E0) is found in the
  entity's component list (+0x90 count, +0x98 list). The HUD id is read without the game's lock (an aligned u32).
* Her hits: OnHit on her copy drops every hit there and captures hers (`[boss] a hit on the Cliff mirror XXXXX (depth d, ...):
  attack 0x.. serial 0x.., ours n, ctx ..: dropped here, captured (BHT1)`, the first 4); each is relayed as a BHT1 hit (the point as an
  offset from his root, world axes, clamped to 20 m): `[boss] her hit #n on cliff XXXXX attack 0x..: sent (BHT1, <kind>, d m
  from his root)`, then the host's result `applied on the host (life a -> b)` / `refused on the host (<why>)`. Other damage on
  her copy (area, scripted) is not applied: the Cliff applier detour returns without calling the original (a void applier; its
  caller 0x142FDA110 drops the entry from the queue either way) (`[boss] her local damage on the mirror not applied (n)`).
  Zeroing the entry was not enough: the applier always runs the life function 0x142FE9C10, which compares her copy's life (the
  host's, written by us) with her copy's own phase threshold (its +0x210 never advances) and would start Cliff's escape there
  (FUN_142FE2090 with 1, "Escape").
* Re-freeze: +0x1F8 bit 14 dropped while frozen: posted again (`re-frozen`); 3 in 10 s: released, not capable until the area
  changes.
* Release (`Occupied{0}`, the hidden / asleep bits she changed restored, the pose slot returned, the OnHit redirect and the
  damage drop cleared): `[boss] share: her Cliff XXXXX released (<why>; Occupied{0} ..., +0x1F8 .. -> .., a88 .. -> ..)` on:
  not shared any more (unshared, the partner's flag stale, link loss), no SBS1 for 3 s (the host's Cliff gone; a dead host
  Cliff keeps her copy placed until his SBS1 stop), her Cliff not realized any more, the area changed, the boss watch's F1
  (`bossshare::ReleaseId`, then a 5 s hold-off), the mod's stop. While her copy is frozen a cutscene defers the release
  (Occupied{0} runs vt+0x138, which hides and sleeps him in a cutscene). A release that cannot post Occupied{0} now (a
  cutscene or an unload, he is not realized, the area changed or the mod stopped during one) leaves it pending while the actor
  is still his and bit 14 is set (`Occupied{0} pending until he is realized and no cutscene or unload runs`): posted once he is
  realized and nothing stops it (`[boss] share: her Cliff XXXXX restored after the release (<why>): Occupied{0} posted, ...`),
  dropped when the actor is freed or reused, given up after 2 min. After the mod's stop `bossshare::AfterStop` (dllmain, each
  frame) runs it.

### Wire

SBS1 (60 B + the pose, at most 660 B; unreliable combat frame kind 5, 10 Hz):

    0 'SBS1' | 4 u8 version 1 | 5 u8 class | 6 u8 flags (1 pose, 2 dead, 4 asleep, 8 hidden) | 7 u8 phase (0..3, 0xFF unknown) |
    8 u32 actor id | 12 u32 seq | 16 u32 sender_ms | 20 f32 pos[3] | 32 u16 yaw (2^16 a turn) | 34 s16 vel[3] (cm/s) |
    40 f32 life | 44 f32 max | 48 f32 stamina | 52 u32 +0x1F8 | 56 u8 state | 57 u8 0 | 58 u16 pose bytes | 60 the pose (STJ1)

BHT1 (72 B; reliable, channel 6, split out by link into `link::PopBossHit`): type 1 a hit (guest to host), 2 its result:

    0 'BHT1' | 4 u8 version 1 | 5 u8 type | 6 u8 class | 7 u8 result | 8 u32 actor id (the host's) | 12 u32 hit seq |
    16 u16 attack | 18 u8 flags (1 lethal, 2 on a part) | 19 u8 kind | 20 f32 amount | 24 f32 mult | 28 f32 a20 |
    32 u32 power bits | 36 u32 part | 40 f32 point[3] (m from his root, world axes) | 52 f32 life before | 56 f32 life after |
    60 u8 b12E | 61 u8 b180 | 62 u16 0 | 64 u32 v130 | 68 u32 v188

Both decoders are strict: any field out of range, a stray byte or a wrong size drops the message (`[boss] share: a bad SBS1
dropped (n so far)`, `a bad BHT1`). BST1 version 2 keeps its layout; flags 2 and 4 are now known.

### Byte checks

* `[boss] share byte checks: n/6 ok`: the boss lever's 7 (section 30, counted as one), PostToActor 0x1422FB870, the Occupied
  ctor 0x1422FD130, the Occupied vtable 0x143CFC0B8 (the ctor's RIP target), the actor teleport 0x1422F8D90,
  Entity_ExportedSetWorldTransform 0x142361EA0. Any failure: not capable in this game.
* `[boss] share: gauge byte checks n/14 ok`: the life function 0x142FE9C10's prologue and its 8 gauge sites (0x142FEA0B8 ctor
  call, 0x142FEA0C1 vtable, 0x142FEA0D0 0x1FFFFF, 0x142FEA0E5 0x17, 0x142FEA128 0x34D394F, 0x142FEA14F manager, 0x142FEA16C
  post call, 0x142FEA175 dtor call), the ctor, dtor and post prologues, the message vtable's first entry (0x14299DED0) and
  DSCliffDamageComponent's vtable's first entry (0x142FBF080). Every rel32 / RIP target in them was checked by hand against
  the addresses above. A failure only turns the gauge posts off (her copy's life is still written).

### Test actions and scenarios

`boss_hit`, `boss_hit_send` and `boss_share` ([debug-actions.md](debug-actions.md) "Shared Cliff"). Scenarios:
`boss-hit-ww1` (solo, the host's apply on Cliff) and `two-games-boss-share-ww1` (the whole path), both `# select: probe`
until they pass ([hidden-testing.md](hidden-testing.md) "Round 35 S1").

### Not proven yet

* None of it has run in a game. Every line above comes from the code, the decompiles and static byte reads of ds.exe.
* That Cliff's skeleton is the sam layout (77 joints) so a pose slot can carry his pose; without it SBS1 carries no pose and her
  copy stands in his own idle while placed.
* The gauge message's field offsets at runtime, and that a post outside his life function moves her HUD.
* That the solo game's credit id is found (`boss-hit-ww1` answers it) and that Cliff is awake (+0x88 bits clear) at 18 m.
* That Occupied{1} keeps her copy still while it is placed every tick (round 35 P's lever 2 is the closest proof).
* Not done this stage: hiding her copy when the host's Cliff is hidden after the freeze (before it, a hidden or asleep Cliff
  is never frozen), and blending the pose on a hold. Round 47: the hiding is done (below); the blend is not.

### Round 47: to his defeat (M13 G110 / G114)

* **The fight in a run** (WW2, `20261206-080545`, her relayed hits with the opt-in `boss_hits_lethal=1`): his max life 21000
  (DSCliffConfig +0x20; WW1 14000). His escapes come at 15750, 10500 and 5250 (`LossLifeRateToEscape` 0.25: max x (1 - 0.25 x
  (n + 1)), the life function 0x142FE9C10): the crossing hit clamps his life to the threshold, +0x1F8 gets 0x200 / 0x401CE0, his
  phase (+0x1FC) is 3 for some seconds (the host refuses her hits: `phase 3`) and +0x1F4 goes 1 / 3 / 0; he stayed within 3 m of
  where he stood, and his +0x88 bit 0 (hidden) never rose. At 0 his death 0x142FBCB20 sets +0x1F4 = 2 (f1F8 0x9420); his
  actor stays realized and its frames keep coming until the area changes. A section entered with `story_area` has no mission
  graph: no defeat cutscene, no gs bit 16 and no section end followed in 170 s (`20261206-075143`).
* **The host** logs his defeat once per sender (`[boss] share: host's cliff XXXXX defeated (state 2, life 0/21000, phase 0): SBS1
  carry the dead flag ...`; `bshare::HostDefeated`: kSbsDead or state 2, never a life of 0 alone: the life function sets 1 when he
  may not die). The applied line of the hit that took him to 0 is always logged (and her result line on the guest).
* **The guest's defeat hold** (`Profile::defeat_hold`, Cliff only; `bshare::DefeatLatch`, `GuestStep`'s `defeated` branch,
  `GaugeValue`, `DefeatHide`; unit-tested): latched once when her copy is frozen and his newest frame of the boss it follows says
  defeated. Then: a cutscene holds; the link's loss (`link_lost`), her copy unrealized or `kDefeatHoldMaxMs` (5 min, `defeat_max`)
  release it; Occupied dropped is posted again (never given up); with fresh frames of the pair it is placed (his body as he lies),
  else held where it is (stale or no frames, the pair gone from boss_sync, a phase the share does not hold, not holding). Her
  gauge is posted with 0 (the life function's own post at his death is `(int)0`) while her copy's +0x160 stays `ClampLife`'s 1.
  After 3 s without his frames her copy is hidden through his vt+0x48 (`we_hid`: a release shows it again). The area change
  (before `GuestStep`) or the world's unload releases it as before. `bossshare::MirrorWatch` reports a held copy with age 0, so
  the boss watch neither fires B1 (stale frames: F1 would give her copy back alive at life 1) nor B2 (two bosses: in run
  `20261206-075804` F2 forced the pair local).
* **The freeze-hide fix:** Cliff's profile has `hidden_follow` (his vt+0x48 0x142FC58B0, checked by the boss lever's 7 checks that
  the share's byte checks include); `ShowAfter` now undoes the hidden follow's own hide for every profile (the X7 show stays
  Higgs'). Not exercised in a run: his WW2 escapes do not hide him.
* **Test hits:** `boss_hit` / `boss_hit_send` and the host's take of a kind-4 BHT1 (`BhtKindGate`'s host_tools) now need
  `automation::Enabled()` or dev tools with `dev::RealSaveRefusal() == nullptr`. `boss_hit_send` takes an amount (v[2], at most
  `erules::kHitAmountMax`).
* **Not done:** a defeat by his own real rounds (in a two-game run `shots 4` aims at the partner body), Vietnam and WW1 to the
  defeat, the end cutscene (needs a mission: a seed inside Order 54 / 67, G26), the tank and napalm events, the pose blend.

## 32. Round 35 S2: the profile table and the shared Higgs

S2 makes the shared boss table-driven: one pure `bshare::Profile` per shareable class in `boss_share_rules.hpp` (the rules), one
`Layout` per class in `boss_share.cpp` (the game's fields), and every gate, line and call of section 31 takes the class from them.
Cliff's profile is section 31 unchanged (the same calls, the same lines). Higgs (DSHiggsGameActor, vtable 0x143E2B738) is the
second mirror profile and is **opt-in only**: `boss_shared_classes=cliff,higgs` (the default is `cliff` only). One pair is shared at a
time: the one frozen or being sent stays; otherwise the first profile whose pair is shared, else the first with a pair.

The same online gate as section 31: nothing relays NotifyBeatBoss 0x1433CA050 / NotifyBossBattle 0x1433CA0C0 or game state bits
15 / 16 to the guest, nothing writes a save. For Higgs nothing calls his SetPhase 0x142FE3320 and nothing writes his down latch
+0x174 (read only).

### The profile table

| | Cliff | Higgs |
|---|---|---|
| kind | mirror | mirror |
| log word / title | `cliff` / `Cliff` | `higgs` / `Higgs` |
| life / max | f32 +0x160 / [+0xB8]+0x20 | f32 +0x158 / by his u8 phase +0x154: +0x160, +0x164, +0x168 (phase 3 reads phase 2's) |
| SBS1 stamina | f32 +0x164 | the down latch u8 +0x174 as 0 / 1 (read only) |
| Occupied bit (SBS1 `+0x1F8` field) | +0x1F8 bit 14 | +0x150 bit 0x20 (0x142FD57F0) |
| phases held | any (3 refused by the hit gate) | 0..2 (3 or unknown: her copy held, released after `kPhaseHoldMs` 5 s; the host refuses) |
| HUD gauge posted by us | yes (section 31) | no (his HUD reads his meter itself [I]) |
| the lethal guard on a relayed hit | yes (the Cliff applier detour) | no (`LethalRule::by_phase` instead) |
| lethal rule | refused at life <= 1 unless `boss_hits_lethal=1` | phases 0 / 1: refused only at life <= 0 (his applier 0x142FEA2E0 floors at 0 and the phase ends on the host); phase 2: as Cliff's |
| attacks | any a hit carries (`erules::AttackOk`) | his handler's allow-list: 0x104-0x106, 0x10B, 0x117-0x119, 0x11D-0x11F, 0x124-0x129, 0x15C |
| immune | never read | entity +0x88 bit 8 (his hit handler 0x142FC8CE0 drops a hit while it is set): `HitR::immune` |
| hidden follow | yes since round 47 (the freeze-hide fix) | yes (Higgs teleports by hiding [I]) |
| defeat hold (round 47) | yes (his death, +0x1F4 = 2) | no |
| shown after a release (X7) | no | yes |
| her local damage skipped | the Cliff applier detour (`bossbuff::SetMirrorActor`) | the Higgs applier detour 0x142FEA2E0 (`bossbuff::SetMirrorHiggs`, X8) |
| test attack (`boss_hit 0`) | 0x47 | 0x104 |
| BHT1 amount cap (X18) | `erules::kHitAmountMax` | `erules::kHitAmountMax` |
| damage taken from (`amount_from_entry`) | the relayed amount | the attack's own entry (the relayed amount and its cap are not used); an apply that leaves his life unchanged is `HitR::no_change`: `no change (life a -> a: ...)` on the host, `no change on the host` on her side |

A link profile (`ShareKind::link`, life points measured on her side, `kBhtMeasured`) has a slot in the table (`amount_cap`,
`amount_cap_frac`: the cap is the smaller of the two, `bshare::AmountCap` / `CapMeasured`); none is listed this stage (S3:
Titan and the catchers are not built).

### Capability: BST1 byte 7

BST1's header byte 7 (reserved until S1) is the share mask: bit n = `boss::Class` n, only the known classes (`kBstShareMaskKnown`
0x3E), and nonzero only together with a share flag (`boss::ShareMaskOk`; the decoder drops anything else as a bad BST1). Each game
sends `bshare::AdvertiseMask`: its `boss_shared_classes`, the profile table's classes and the classes whose own checks pass. A
pair is capable when this game's checks pass for its class (`bossshare::ChecksOk(cls)`: the common gates, the class's byte checks,
boss_buff's applier detour for the class, the role's path) and the partner's newest BST1 has its flag and the class's bit
(`bshare::PeerCapable`). An older peer sends byte 7 = 0: nothing is capable with it (it never shared anything but Cliff, and S1
games drop a nonzero byte 7 as a bad BST1, so an S1 / S2 pair never shares). The capability line names the class:
`[boss] share higgs XXXXX: on (both games capable)` (Cliff's line unchanged).

Install, with higgs in `boss_shared_classes` (after Cliff's own line, which then reads `cliff is NOT in boss_shared_classes`):

    [boss] share Higgs byte checks: n/14 ok[ (the shared Higgs is off in this game)]
    [boss] share Higgs byte check FAILED: <what> at 0x...
    [boss] share on (<role>): higgs is in boss_shared_classes, byte checks ok|FAILED (not capable), his applier detour in|NOT in (not capable: boss_buff=0 or its byte check) (her copy's local damage skipped)

The 15 checks: PostToActor, the Occupied ctor and its vtable, the actor teleport, Entity_ExportedSetWorldTransform (section 31's),
his vt+0x10 0x1422F8AA0 (32 bytes) and its vtable slot, vtable +0x40 = the actor teleport 0x1422F8D90, vt+0x48 0x142FC58E0
(SetHidden) and its slot, vt+0x50 0x142FDD890 (SetSleeping) and its slot, his Occupied handler's thunk 0x142FF2A40 (`E9 AB 2D FE
FF`) and its body 0x142FD57F0, and (review fix) his message-handler table's entry at 0x144CAC710 that routes Occupied (RTTI
0x144AF1C60) to that thunk.

### X18: a BHT1 hit's kind, before the hit gate

`bshare::BhtKindGate` on the host, before `HitGate`: a class without a profile is `not shared`; a test hit (kind 4) is refused
while the host's debug tools are off (`a test hit (kind 4) while the host's debug tools are off`); a measured amount
(`kBhtMeasured`, BHT1 flag 4, now a known flag) on a mirror class, or none on a link class, is `a measured amount on a mirror class
(or none on a link class)`. Then `HitGate` adds the class's phase (`PhaseOk`), immune, attack, amount cap and lethal rules. New
results (appended on the wire: an older peer drops them as a bad BHT1): `immune`, `test_off`, `kind`.

### Higgs on the guest

* The freeze is Cliff's (section 31) with his Occupied bit: `[boss] share: her Higgs XXXXX frozen (the host's XXXXX, d m away;
  +0x150 0x.. -> 0x..; pose slot k[ none: his own idle]; gauge his own HUD)`. Never frozen in phase 3 or an unknown phase
  (`her Higgs XXXXX: none (a phase the share does not hold (Higgs: 3, or unknown))`), hers or the host's (SBS1's phase).
* Frozen, a phase beyond 2 (the host's ending, or hers) holds her copy where it is: no place, no life (released on the area
  change or when his SBS1 stop).
* The hidden follow: while placed, her copy is hidden through his own vt+0x48 when the host's SBS1 says he is hidden, and shown
  again when his shows, only when we hid it (`bshare::HiddenFollow`): `[boss] share: her Higgs XXXXX hidden|shown again (the
  host's is hidden|visible): vt+0x48 called` (the first 20 and every 50th).
* X7: his Occupied{0} (0x142FD57F0 with msg+0x10 = 0) in phases 0 / 1 calls vt+0x48(0) then vt+0x48(1) and leaves him hidden.
  The release's own restore (section 31: the +0x88 bits the release set are undone) shows him again; when her copy is still
  hidden after the release and the hidden follow had hidden it, it is always shown: `[boss] share: her Higgs XXXXX shown after
  the release (the hidden follow had hidden her copy): vt+0x48(0) called`; else, when it is hidden (one from before) and the
  host's newest SBS1 has him visible, it is shown once: `[boss] share: her Higgs XXXXX shown after the release (Occupied{0} left
  her copy hidden; the host's is visible): vt+0x48(0) called, a88 0x.. -> 0x..`; else `... left hidden after the release (no
  SBS1 of the host's to compare | the host's is hidden too)`.
* X8: the Higgs applier detour (boss_buff, 0x142FEA2E0) returns without calling the original for her frozen copy's entries (its
  entity [comp+0x48], or the actor id at that entity's +0x314): her copy's life is the host's, and his applier's phase-0/1 floor
  and its type-6 tar kill never run on it. The same line as Cliff's: `[boss] her local damage on the mirror not applied (n)`. A
  fault in the check: `the Higgs applier detour (the mirror check)` (boss_buff's detour fault line).
* Her life: the host's life clamped to [1, her phase's max] into +0x158. Her phase is never written (S2a): a phase change on the
  host leaves her copy's phase and max behind until the release.
* Her hits: only his allow-listed attacks are sent; any other is dropped before the wire: `[boss] her hit #n on higgs XXXXX attack
  0x..: not an attack Higgs takes (not sent)`. The rest as Cliff's, with `higgs` in the lines.

### Higgs on the host

The sender and the hit lines are Cliff's with `higgs` (`[boss] share: host sending higgs XXXXX (SBS1 10 Hz; ...)`, `[boss] hit
test #n higgs XXXXX attack 0x104: applied (life a -> b)`, `[boss] her hit #n on higgs ...`). No lethal guard is set for him; the
by-phase rule refuses only the hits that would take him below what his own applier allows. The status line (`boss_share`) adds
`, class higgs, hidden follow n hides n shows` when the pair is his.

### Test actions and scenarios

`boss_hit <attack | 0> [count] [class]` (class 0 any, 1 cliff, 2 higgs; attack 0 the profile's test attack), `boss_hit_send`
(her copy's profile), `boss_share`, and `story_order_id` (route C: a mission by its id; [debug-actions.md](debug-actions.md),
[dev-tools.md](dev-tools.md)). Scenarios, both `# select: probe`: `boss-probe-higgs-order-id` (solo, story point 14:
`story_order_id 0 / 5 / 1 20615`, the post-game Higgs mission, then the census) and `two-games-boss-share-higgs` (the whole
path with `boss_shared_classes=higgs` on both) ([hidden-testing.md](hidden-testing.md) "Round 35 S2").

### Not proven yet

* None of it has run in a game. The Higgs fields, vtable slots, signatures and his Occupied body were read from ds.exe (Ghidra
  :8089 and static byte reads); the [I] items are inferences.
* That mission 20615 starts from story point 14 by its id, and that its fight loads Higgs in both games (round 35's route A probe
  found his arena loads without his fight scene).
* That his skeleton is the 77-joint sam layout (else no pose: her copy stands in his own idle while placed).
* That Occupied{1} keeps her Higgs still while placed, and that his teleports show as SBS1's hidden flag.
* That entity +0x88 bit 8 is the only drop in his hit handler (the gate reads it; it is not byte-checked).
* Her copy's phase is never advanced: after a host phase change her max (and the life clamp) is the old phase's.

## 33. Round 35: the puppet Higgs

Fragile's world never loads its own Higgs (the post-game rematch's mission scene runs only in the host's world, and nothing runs
story or mission tools on the guest), so the plan shows her a stand-in: Higgs' cutscene body, driven from the host's Higgs. The
design is the round 35 research's final design (design-final.md, outside the repo); this section keeps its summary and the probes.

### The design in short

* Route A+: the puppet is the proven cutscene body `demo_hgs_body_def_new` (body id 12, `body_table.cpp`), placed and posed from
  the SBS1 frames boss_share already sends (section 32), in a new `Mode::puppet`.
* Her hits: her own melee queries tested against a capsule on the puppet, sent as BHT1 and applied by the host's unchanged hit gate
  and boss apply.
* His strikes are rounds: in the solo rematch run the census named actor 28000 DSHiggsGameActor, `[shots] enqueue` showed records
  owned by his entity (attack field 0), and meanwhile attack 0x58 did 80 at Sam's receiver site 0x14271C0A1 while he stood about
  17 m away [D, strong: 0x58 is his rounds' damage]. So his fire is to be relayed by the enemy-shot relay (SEN1, replayed in her
  world), widened to one boss shooter whose mirror is the puppet; PHIT melee for Higgs only if probe 1 shows he melees.
* Rejected: spawning a real Higgs on her side (CreateSpawner on higgs_character: no null check on his actor +0x150; Validate
  refuses AI components). Deferred (needs the user): putting a Higgs in her census (it would load mission-scene content).
* Plain language: she sees his cutscene body where the host's Higgs is, copying his position and movement ten times a second, with
  his health and her hits on a line; her punches go to the host's real Higgs; his shots are copied into her world from the
  stand-in; whether they can hit her (he aims at Sam) and whether they can kill her are the user's choices, off until then.
  Proven already: the body spawns and poses, his health and place reach her, copied MULE shots hurt her. Not proven: her punches
  registering, his copied shots' damage, a punch landing on his real Higgs. Nothing runs story or mission tools on her side.

### Probe 1 (solo, read only or log only)

Tools (docs/debug-actions.md "Boss puppet"; scenario `boss-puppet-probe-higgs`, docs/hidden-testing.md "Round 35 puppet Higgs:
probe 1"):

* `boss_puppet 0` (`boss_puppet.cpp`, pure rules in `boss_puppet_rules.hpp`; the host or solo only, refused on the guest): Higgs
  from boss_sync's census (`bosssync::AnyBoss`, else `enemy::NearestBoss`), his model by the ModelOf rule (entity +0xB8), his
  Skeleton's count, layout and names against our Sam's (77 joints, BE39C83F; `realbody::ReadModelJoints`), `diff_order` (names
  found at another index: the pose is written by index), and `dev::GroundUnder` under his feet (how far he floats in a world
  without the mission content). Lines: `[bpup] his model: actor <id> entity <p> sm <p>: <n> joints, layout <hash>, names
  match|differ, order <m> (<k> differ)`, `[bpup] ground under him: <gap> m` (or `n/a ...`), `[bpup] model check: fit for the
  puppet (...)` or `[bpup] model check refused: <why>`. Answers U4 (does body 12's pose map onto him by index).
* The shots diag (`shot_sync`'s Enqueue hook, with `boss_probe=1`): the first 12 records owned by a census boss, `[shots] boss
  round: owner <p> actor <id> weapon <id> magazine <id> speed <v> origin-to-owner <d> m rec5C 0x<x>`, then a 5 s summary. The
  hook reads the census through lock-free atomics boss_sync publishes after each 1 Hz census (`bosssync::BossOfEntity`); no lock
  in the hook. Answers U1s (what the relay must replay).
* `boss_probe_zero_amount=1` (hidden runs only, solo or host): the boss probe's amount detour returns 0 for a Higgs
  attack on our Sam (return 0x14271C0A1; the attacker id / entity is a census Higgs, else attack 0x58 while the census has a
  Higgs, since the attacker field is [U] for rounds): `[boss] zero amount: attack 0x58 80.00 -> 0 (by ...)`. He killed Sam about
  16 s after the scene in the rematch run; this keeps the probe running (with `dev_god 2`). The only game change of probe 1.
* In the scenario too: `enemy_tgt 14 1 30` with `enemy_phit_probe=1` (does he also run sphere / capsule melee queries as attacker
  28000: U1m), `enemy_attack 0x58` and, with `enemy_hits=1`, `enemy_ctx 0x58 3` and `0x58 1` (his round's context owned by Sam,
  then by body 12; read only, nothing delivered), and `real_spawn 12 4 1` with a screenshot (body 12's looks; placed 4 m ahead of
  Sam, since real_spawn places by Sam, not beside Higgs).
* Open until the run: the names and order, his rounds' weapon / magazine, whether `rec5C` stays 0, whether he melees, and which
  zero-amount rule fires (the fallback by attack 0x58 may be the one).
* Probe 1's answers (run 20261129-173513-boss-puppet-probe-higgs): his model is 77 joints, layout BE39C83F, names match, order 0
  (body 12's pose maps onto him by index); his rounds are weapon 60, magazine 106, speed 70; no melee query with his attacker
  id; body 12 spawned with `real_spawn 12 4 1`.

### Build 1: the solo loopback puppet (`boss_puppet 1 / 3 / 4`)

Phase 1's build: the puppet's whole life in one game, fed by that game's own Higgs. No link, no wire change and no `Mode::puppet`
yet (phase 2); off by default: nothing runs until `boss_puppet 1`. Tools in docs/debug-actions.md "Boss puppet"; scenario
`boss-puppet-loopback-higgs` (docs/hidden-testing.md "Round 35 puppet Higgs: Build 1").

* **The loopback** (`boss_puppet 1 <dx>`; solo only, `st::Role` 4, hidden runs or `dev_tools`): his actor by `enemy::NearestBoss`
  once, then `esync::BossIsRealized` every frame (not realized: no frames, looked for again every 5 s). Every 100 ms one SBS1 built
  by the host sender's own code (`bossshare::EncodeLoopback`; `HostSend`'s body moved into `EncodeHostSbs`, shared, so the frames
  are the host's byte for byte: his flags, place, velocity, life, max, stamina and, from one `kBoss` capture slot on his model
  (`esync::BorrowBossSlot(sm, true)`), his pose), moved dx metres sideways of his facing in the encoded bytes
  (`bpup::OffsetSbsSideways`), decoded (`bshare::DecodeSbs`, `wire::DecodeJoints`) and fed to the puppet's one input path.
* **The input path** (`FeedSbs`; phase 2's guest feeds the same): `erules::SenderClock` and `erules::Track` for his place, the
  jump rule per frame, his four newest pose frames (`bpup::kPoseRing`) with when the newest came.
* **The spawn-and-keep gate** (4.1): `esync::BossStopKind()` none, Sam up, his newest place within 200 m, and an SBS1 within 1 s,
  held 2 s (the hold starts again at every `boss_puppet 1`); the link-only inputs (her area vs the host's, the host's cutscene hold, her own census) are supplied clear by the
  loopback. Then the spawn cap (`bpup::SpawnCap`: 3 spawns per area, then 60 s after the last; a refused body holds the area off;
  none after a `holo::Disable`). The area is the puppet's own `game::ReadArea` (its last valid read, kept while an area change
  runs; review fix: `esync::AreaNow()` is only updated by enemy sync's section tick, which does not run solo with `enemy_sync=0`).
  The spawn: `realbody::BeginByPathGuid` of body 12 (`demo_hgs_body_def_new`) 30 m below his
  newest place, polled by `holo::SpawnPoll` (20 s, then torn down), hidden (`partner::SetVisible(false)`), woken.
* **CheckBody** (`bpup::CheckBody`, pure, over facts read by RPM; real_body's Validate unchanged): known RTTI, not Humanoid /
  DSPlayerEntity, body 12's GUID (`realbody::ResourceIdentity`), no AI / controller components, its model by the ModelOf rule
  with a Skeleton (`realbody::ReadModelJoints`), 77 joints, BE39C83F, names match and `diff_order` 0 (`bpup::ModelRefusal`).
* **Alive checks every tick before any call** (`bpup::AliveWhy`): `holo::SpawnAlive`, `Q(e)` its vtable at live, `Q(e+0xB8)` its
  model, `Q(sm)` the model's vtable at live, `Q(sm+0x48) == e`, and the destroy guard (`rmhook::Install` when a puppet goes live,
  watch slot `kWatchPuppet`). The first failure: the slot off and free, no call on the entity; with no unload, area change or
  cutscene running its spawner reference is released (`holo::SpawnTeardown` with the entity cleared: "entity already gone", as
  real_body's partner body does), else left to the world.
* **The place guard** (`bpup::PlaceWhy`, before every `game::TrySetTransform`): finite, `|x|, |y| < kSbsCoordMax`, extrapolated
  at most 300 ms past his newest frame, within 200 m of Sam; else hidden and not moved. The jump rule (`bpup::JumpGuard`): a frame
  10 m or more from the one before hides until 2 frames each within 5 m of the one before. The place is `Track::At(now - 150
  ms)`, set with his yaw (`esync::PlaceWithYaw`, the mirrors' XfFromYaw).
* **The pose**: `PoseAlloc::kPuppet` (enemy_rules.hpp; `esync::BorrowPuppetSlot`): a free slot below slot 7 only, never slot 7
  (the probe's), and it never yields (no MULE apply, capture or boss take gets it), unit-tested; the slot in apply mode on body
  12's model. The pose at now - 150 ms (`bpup::PickPose`: of the four newest, the pair that brackets the render time,
  `wire::BlendJoints` between them; before the oldest the oldest, past the newest the newest), `realbody::PushEnemyFrame`. Review
  fix: two frames at 10 Hz rendered 150 ms behind held the older one half the time and jumped at every frame. A slot found no longer
  held (a reset, another model) is returned before it is dropped (`esync::ReturnPuppetSlot` / `ReturnBossSlot`: no-ops when a MULE
  took it), so the one-slot limit never locks out a new borrow.
* **The drive** (c1 H3): `EnemySlot::game_updates` counts the game's own animate calls on the slot's model (not the forced ones,
  `t_forcing`), taken each tick (`realbody::TakeEnemySlotGameUpdates`); `realbody::ForceEnemySlotUpdate` (DriveModel's call and
  checks) only when none came for 100 ms, shown, Sam up (`bpup::ForceDue`).
* **Show / hide** (`bpup::ShowOk`, `bpup::HideWhy`): shown once the slot is held, a frame pushed and the puppet placed with no hide
  reason. Hidden (the rules that apply in solo): no SBS1 for 1 s, he is hidden or asleep (SBS1 flags), dead, his phase 3, a
  cutscene, Sam asleep or down, the jump rule, the place guard, the stop kind or an area change, no pose slot, no pose frame in
  the last 500 ms (`bpup::PoseFresh`: his frames without his pose never keep it shown in a frozen pose).
* **Remove** (`bpup::RemoveWhy`): no SBS1 for 10 s, Sam asleep or down 1 s, `boss_puppet 3`: the slot off then free, the alive
  checks, then `holo::SpawnTeardown` (a load in flight: cancelled). An unload or area change (`bpup::ForgetWhy`): forgotten
  without game calls (the slot off and free; the entity and its spawner reference left to the world that is going). A live puppet
  forgotten so is kept as the orphan (its destroy-guard watch kept): on the first tick with the stop kind none, Sam up, the same area
  and every alive check holding (the world did not take it: a load that left it standing), it is hidden and torn down (`[bpup]
  orphan <p> still there after the load: ...`); else dropped (`[bpup] orphan <p> dropped: ...`). No new spawn while one is
  pending.
* **Faults** (section 8 of the design): `sehguard::ThreadAbsorbed()` (the faults absorbed on the calling thread; a `thread_local`
  count the detour keeps on the faulting thread) is compared around the loopback's tick, the puppet's tick (not run that frame when
  the loopback's absorbed one) and every op; a fault absorbed on a job or worker thread meanwhile (another module's detour) is not
  the puppet's. Any absorbed fault, a `TrySetTransform` or transform read that fails on a live puppet, `realbody::EnemyPoseFaulted`
  (it may be the puppet's own model faulting in the animate detour: no call on it), a forced update that faults or a spawner fault
  that disables the hologram spawner turns the puppet off for the session (`[bpup] puppet off: <why>`): the slot off, the loopback
  off, the entity left as it is (no removal on an entity a faulted call may have left locked). The mod's EmergencyStop: a fault
  inside a puppet tick or op forgets it without game calls; a fault elsewhere leaves it to `bpuppet::AfterStop` (dllmain, on the
  game thread after the stop; once, waiting through a cutscene), which hides it and tears it down when the stop kind is none and
  the alive checks hold, else forgets it (`[bpup] after the stop: ...`).
* Lines: `[bpup] loopback on: Higgs <id> entity <p>, ...`, `[bpup] spawning body 12 ...`, `[bpup] puppet live: body 12 entity <p>
  (spawn <t> s)`, `[bpup] puppet shown`, `[bpup] puppet hidden: <why>` (at a hide, and while hidden when the reason changes, at
  most once a second), `[bpup] puppet removed: <why> (...)`, `[bpup] puppet off: <why>`, `[bpup] spawn waits: <why>`, and
  `boss_puppet 4`'s `[bpup] status: state <s> visible <0|1> applies <n> place err <m> m (sets <n>, jumps <n>) pose slot <k> pushes
  <n> forced <n> game-drove <n> faults <n> absorbed <n>` (`applies`: the slot's pose writes; `place err`: the mean step from where
  it was set to where the next tick found it; `game-drove`: the game's own model updates seen), then the loopback's counts with
  `lag err <m> m` (the mean distance, while shown, from where it was set to his live place moved the offset: the one number that
  shows the puppet beside him, the render delay included).
* Open until the run: whether the game keeps updating a hidden-then-shown cutscene body (else the forced update drives it), how
  much it moves between our sets (the place error), body 12 beside his live Higgs (looks, and the lag err), and two body-12
  instances at once (`boss-puppet-loopback-higgs-body12`: the debug real body 12 beside the puppet, torn down first; design 9.1's
  second run).

### Phase 2: the puppet over the link (show only)

The host's Higgs is shown in her world as the Build 1 puppet, fed by the host's real SBS1 frames. Show only: her hits on the
puppet are not relayed (BHT1 for a puppet view stays refused `not_shared`), his strikes are not copied. Off by default:
`boss_puppet_classes=none` (both games; session.ini, `none|higgs`, a launcher-ini override key); only `higgs` can be a puppet
(`[config] boss_puppet_classes: <class> cannot be a puppet (only higgs): ignored`). Both games need it, with `boss_share=1`
(the host's feed and her SBS1 drain are boss_share's). Scenarios `two-games-boss-puppet-higgs`,
`two-games-boss-puppet-fallback`, `two-games-boss-puppet-leave`, `two-games-boss-puppet-host-dies` and
`two-games-boss-puppet-intro` (docs/hidden-testing.md "Round 35 puppet Higgs: phase 2, two games").

* **The prerequisite** (cut follow, every boss mode): the guest never follows the cutscene rows of missions 615, 20615 or 20610
  (the catalogue's `cs07_00800/850/900`, order 65, area 600; `scenerules::BossFightCutMission` parses the play name's `ldfn_` /
  `ldfp_` mission, unit-tested). In `GuestStartTick`, after the cut follow gate: `[scene] cut follow: held: refused: <name> is
  mission <id>'s boss-fight cutscene (never followed on the guest) (...)`; `storyjump::FollowCutscene` refuses it too (`[story]
  cut follow refused: ...`, `CutStart::refused`). She waits behind his cutscene as before.
* **The mode** (`boss_rules.hpp`): `Mode::puppet` (4). `boss::Decide(..., puppet_ok)`: the host has it and she does not, with
  `puppet_ok`: puppet, else host_only (as before). `puppet_ok` holds for a class in `boss::PuppetMask(config, own capability,
  the partner's BST1 byte 18, PeerFresh)`, the same rule on both games. `Authoritative`: the host. The watchdog's forced-local
  applies (`ShareView.puppet` false while forced; B2 in puppet mode is BROKEN, so F2 forces local). `bosswatch::ModeOf` reads
  `boss::ModeFromName` (it knows `puppet`). Lines: `[boss] mode puppet id <id> higgs (host <id>, guest none)`.
* **BST1 byte 18** (was 0): the puppet mask (bit n = `boss::Class` n, known bits 0x3E). The host's byte is his feed capability
  (`bossshare::PuppetFeedMask`: higgs in boss_puppet_classes, boss_share on, no hold-off, his reads' byte checks passed); hers is
  her show capability (`bpuppet::ShowMask`: configured, boss_share's SBS1 drain on (`bossshare::PuppetDrainOn`: boss_share=1,
  not stopped), the spawner and pose functions usable, body 12 not refused in this area; up after 2 s stable, held up while a
  puppet exists: `bpup::ShowCap`; a check failing while held still restarts the 2 s). The byte as sent is `boss::PuppetCap`
  (unit-tested): 0 unless boss_puppet_classes is set; a class whose boss the watchdog forced local (F2, either game) left out, so
  the partner drops to host_only as well (no guest left in puppet mode with no feed); the guest's only for the classes the host's
  fresh BST1 already offers. A change goes out at once, and so does a census turning empty or not empty (n 0 BST1 otherwise every
  5 s): `[boss] status: puppet mask <old> -> <new> (can feed|can show)`. **An old peer** (or one with
  boss_puppet_classes=none) sends byte 18 = 0, so `PuppetMask` is 0 on ours and the pair stays host_only
  (`two-games-boss-puppet-fallback`). Mixed versions (critique P11): an old peer's strict decoder drops every BST1 with byte 18
  set (not only the puppet's), so its boss status, boss_watch's `both_ready` and its banner go dark, as S1 / S2 did with byte 7.
  The guest's byte waits for the host's, so an old host never sees hers (his default shared Cliff keeps her BST1); a configured
  new host with an old guest still darkens hers (the byte is sent only while boss_puppet_classes is set, default none). The
  decoder tests cover byte 18 and 19 and the old decoder's predicate.
* **The views**: `ShareView.puppet` (puppet mode, not forced). With no pair (her world has none), the host's view names his boss
  and hers names the host's (`our_id` 0: no actor or entity here). The host's `HostTick` sends SBS1 for a puppet view as for a
  shared one: `[boss] share: host sending higgs <id> for her puppet (SBS1 10 Hz; show only: her hits are refused in this phase)`;
  `DrainBht` is unchanged (a puppet hit: refused not_shared). Phase 3 changes both: the line ends `her hits on it taken
  (boss_puppet_hits=1)` and `DrainBht` takes her puppet hits (below).
* **Host down**: while his player is down (`bpup::HostDownNow`: `esync::OurDownNow()` or game state bit 42) his SBS1 carry
  `kSbsHidden`: `[boss] share: host down: SBS1 of higgs <id> sent hidden (her puppet hides: host down)` / `... host up again: ...
  sent as he is again`. Her puppet hides with `host down` when the frame is hidden and `esync::PeerDownNow()` (the SEH1 beacon)
  says so, else `he is hidden` (`bpup::HideIn.host_down`).
* **Her feed** (`bpuppet::FeedLinkSbs`, from `DrainSbs` after a decode): only in puppet mode, only the view's host boss of its
  class (`bpup::PuppetFeedOk`: the 21-bit id and class 2; others counted as filtered, frames before her mode turns puppet too),
  the pose decoded, then Build 1's `FeedSbs`. The loopback (solo) and the link never run together. A new puppet session (her
  mode turning puppet with no puppet here) starts its own feed (no stale track, sender clock or jump guard from an earlier host or
  link generation); a change of the host's Higgs id resets it only with no puppet here (a puppet keeps its feed's age until his
  new id's first frame starts its own track, so it is not removed at once as "no SBS1 for 10 s").
* **The gate** (Build 1's, with the link inputs now real): the stop kind none, Sam up, his place within 200 m, an SBS1 within 1 s,
  her area the host's (`same_area`), not held behind his cutscene (`scene::GetView().hold`), her census without a Higgs
  (`bosssync::AnyBoss(2)`), and the mode puppet (`[bpup] spawn waits: the mode is not puppet`). The destroy guard
  (`rmhook`, `kWatchPuppet`) is installed on the guest as in Build 1.
* **Removal** (`bpup::LinkRemoveWhy`): her census gains a Higgs: at once (`[bpup] puppet removed: her census gains a Higgs`); the
  mode not puppet for 2 s (`... the mode is not puppet for 2 s`); then Build 1's rules.
* **The life line**: `<host's name>'s Higgs: N%` (or `down` with his phase-2 latch, SBS1 stamina 1; `Host` without a name), through
  the banner's notice (`coop::SetVehicleNotice`, 6 s), at most once a second and only on a 1 % change (`bpup::LifeLine`), never
  over the watchdog's banner (`bosswatch::BannerUntil`): `[bpup] life line: <text>`. boss_sync's own banner skips puppet mode
  while the feed is live (`bpuppet::FeedLive`: an SBS1 of the view's Higgs within 1 s); in puppet mode without it (she is not
  in his area yet, a boss lever, his actor not realized, the watchdog's F2 on his side) the banner "<host>'s Higgs: N%" shows from
  his BST1 as in host_only.
* Lines on the guest: `[bpup] phase 2 on (the guest): ...`, `[bpup] link: puppet mode on for the host's Higgs <id> (his SBS1
  feed the puppet here; show only)` / `[bpup] link: puppet mode off (<why>; <n> SBS1 fed, <n> filtered)`, `[bpup] link: can show
  higgs|none (<why>)`, `[bpup] life line: ...`, and `boss_puppet 4`'s extra `[bpup]   link: mode puppet|not puppet (host's Higgs
  <id>, same area <0|1>), can show higgs|none, <n> SBS1 fed, <n> filtered, <n> life lines`. On the host: `[boss] share on (...):
  higgs is in boss_puppet_classes (... can feed|cannot feed ...)`.
* Deviations from the design: the hit gate's `host_down` and a new hit result are left to phase 3 (a wire change, and phase 2
  relays no hit); her show capability does not pre-check a free pose slot (no read for it: at live a missing slot hides the
  puppet, `no free pose slot`); the life line refreshes only on a change (the notice lasts 6 s).
* Not proven yet: the two-games runs (the mode on both games, the puppet live and shown in her world, its place error over the
  link, the life line; the removal when the host leaves, the "host down" hide, the guest's hold of mission 615's fight cutscene:
  `two-games-boss-puppet-leave`, `-host-dies`, `-intro`, none run yet).

### Phase 3: her hits on the puppet (`boss_puppet_hits`, default 1)

Her own melee on the puppet reaches the host's real Higgs. On by default with the puppet: `boss_puppet_hits=1` (session.ini, a
launcher-ini override key; it only acts with `higgs` in `boss_puppet_classes`, `boss_share=1` and `boss_sync=1`;
`bpup::HitsKeyRefusal`). `[config] boss_puppet_classes=<c> boss_puppet_hits=<0|1>`. Scenario `two-games-boss-puppet-hits`
(docs/hidden-testing.md "Round 35 puppet Higgs: phase 3, her hits"). Probe 3 (`boss-puppet-probe-hits`, run 20261129-194405)
found her punch: pad X, attack 0x117 (PlayerComboA_0), a sphere of r 0.20 m from a player-state site on a worker thread,
attacker id 0, reach at most 0.75 m; a punch at the air queries too. 0x118 / 0x119 were never seen.

* **The detours** (`enemy_phit.cpp`): the guest puts the attack sphere (0x1429934E0) and capsule (0x14298A3F0) detours in at
  start-up (byte-checked, as on the host for the PHIT relay): `[phit] puppet hits on (the guest): sphere on capsule on; byte
  checks n/n ok; ...` or `[phit] puppet hits off: <why>`. They do nothing until armed. A separate candidate path from the
  host's MULE one (`PupCandidate`): not the mod's own query (`InModule`), the owner her Sam (ctx+0x68 == her entity + 0x20: her
  attacker id is 0), an attack Higgs takes (`bshare::HiggsAttackOk` and `erules::AttackOk`; `bpup::CandidateOk`). The gap is
  taken against a capsule standing at the puppet's rendered root (`bpup::PuppetGap`: `phrules::SphereGapR` / `CapsuleGapR` with
  `kHitRadiusM` 0.45 x `kHitHeightM` 1.90 [U: the size is a guess]); every one, hit or miss, goes to a 64-slot lock-free ring
  (fault-free reads, atomics, no lock, no log).
* **Arming** (`bpup::ArmWhy`, every tick on the guest after the puppet's place is set): the key, a detour in, not stopped,
  puppet mode with his feed live (`FeedLive`), the puppet live and shown, her Sam's place read, and the puppet within 30 m
  (disarmed beyond 32 m). `ephit::SetPuppetTarget` publishes her Sam and the root (a seqlock) and the armed flag (an atomic).
  `[bpup] hits armed (the puppet <d> m away; ...)` / `[bpup] hits disarmed: <why>`. A hidden puppet is never armed, so the hit
  gate's `host_down` is not needed for her real punches.
* **The drain** (game thread, `bpuppet::HitsTick`): a query older than 1 s is dropped; one hit per attack within 300 ms
  (`phrules::PhitDedupe`, sliding; `bpup::HitVerdict`), a miss logged once per swing with its gap: `[bpup] her hit on the puppet:
  attack 0x117 (sphere r 0.20, gap -0.05 m): sent` / `[bpup] her swing missed the puppet: attack 0x117 (sphere r 0.20, gap
  0.42 m)`. A hit is one `ecombat::BossHit` (his host id, the attack, kind 2 OnHit, the contact point, v184 0x3F800000, amount 0,
  mult 1, a20 1, part 0xFFFFFFFF) sent by `bossshare::SendPuppetHit`: `SendHerHit`'s body as `SendHit`, its allow-list refusal and
  its 20 m clamp kept, measured from the puppet's root. Only in puppet mode with his id the view's. `[boss] her hit #<n> on higgs
  <id> attack 0x117: sent (BHT1, her melee, <m> m from his puppet's root)`.
* **The host** (`DrainBht`): a BHT1 for the Higgs he sends SBS1 for in puppet mode is taken as on a shared copy (`a.shared`), with
  `boss_puppet_hits=1` on his side too; the rest is the shared Higgs path (`HitGate`: id, realized, 8 m, his allow-list, 10/s,
  lethal by phase; `BossApply`). `[boss] her hit #<n> on the puppet's higgs <id> attack 0x117: from her puppet (BHT1, kind <k>,
  <m> m from his root)` then the apply's `[boss] her hit #<n> on higgs <id> attack 0x117: applied|no change (life a -> b)` (his
  handler takes the amount from the attack's entry: no change is possible). `[boss] share: host sending higgs <id> for her
  puppet (SBS1 10 Hz; her hits on it taken (boss_puppet_hits=1))`.
* **Her marker**: the result (`[boss] her hit #<n> ...: applied|no change on the host`) for a puppet hit calls
  `bpuppet::OnHitResult`; one that landed adds ` - hit` to the life line for 1.5 s (`bpup::HitMarker`; a marker turning on
  shows at once, past the 1 s rate): `[bpup] life line: <host>'s Higgs: 97% - hit`.
* **The test op**: `boss_puppet 2 <attack> [n]` (the guest only, the puppet live and shown, hidden runs or dev_tools;
  `bpup::HitTestRefusal`) sends n hits (default 1, at most 20, one per 400 ms) at the puppet's chest (root + 1.2 m) through the
  same `SendPuppetHit`, kind 4 (the host's tools needed): `[bpup] hits test: 3 hit(s) of attack 0x117 ...`, `[bpup] hits test
  i/n: attack 0x117 at the puppet's chest: sent`. `boss_puppet 4` adds `[bpup]   hits: armed|not armed (<why>); <n> queries
  tested ...; <n> hits (<n> sent, <n> not), <n> misses, <n> repeats; results <n> landed, <n> refused`.
* No story tool, no BeatBoss / BossBattle relay, no gs bit 15 / 16 on the guest; no save change.
* Not proven yet [U]: the two-games run; whether 0x117 changes his life (Higgs takes the amount from the entry); the capsule's
  size against his body; her combo's 0x118 / 0x119; the feel and the latency of a punch over the link. The solo loopback has no
  hit path.

### 33.x Proven and on by default (v0.50.0)

* **Phase 3 proven** (run 20261203-182753-two-games-boss-puppet-hits, saves unchanged): the guest's `boss_puppet 2 0x117 3`
  reached the host's real Higgs, `applied (life 12000 -> 11786 -> 11571 -> 11357)` (about 214 a hit: his handler takes the
  amount from 0x117's entry); the guest got `applied on the host` and the ` - hit` marker. Her real pad X punches were tested
  against the puppet (armed at 18 m) and missed, as expected at that range. Review fix: the host's take and the guest's send
  gates are pure (`bshare::PuppetHitTaken`, `bshare::PuppetSendOk`, tests in `TestPuppetHits`).
* **No phase 4 (the user, 2026-12-03)**: his AI stays as is. He aims at the host's Sam only; his rounds are not copied into
  her world, and she is never shot by him. Phase 4 stays designed only.
* **No guest UI (the user)**: `boss_puppet_life_line=0` by default. The life line is still worked out and logged
  (`[bpup] life line: <host>'s Higgs: N% (not shown: boss_puppet_life_line=0)`), but nothing is posted. `boss_puppet_life_line=1`
  brings the banner line back.
* **No "<host> is in a boss battle" in a synced fight (the user, v0.51.0)**: the guest's moment banner for the host's boss battle
  is hidden while she is in the same fight: a shared boss (Cliff) with both games in the same area, or the puppet Higgs with his
  SBS1 feed live (`bosssync::GuestInSyncedFight`, pure `boss::SyncedFight` and `scenerules::MomentBannerShows`), held 2 s over a
  feed gap. Lines: `[scene] host boss battle banner hidden: this game is in the same synced fight`, `... back: no synced fight
  here any more` (the text shows again), `... hide over (the battle is over | the life line shows)`. A local pair (each game its
  own boss), a shared pair across two areas, or a boss only in his world without a puppet keeps it.
* **On by default**: `boss_puppet_classes` defaults to `higgs` (`none`: off). Both players need v0.50.0: an older peer drops
  every BST1 with byte 18 and loses the boss status (section 5 of the design). `two-games-boss-puppet-defaults` runs with no
  boss keys; `-leave`, `-host-dies` and `-intro` cover the teardown.

### Round 47: the story fight (M13 G109)

The Higgs story fight (Order 65, m615, Episode 9) and its DC rematch (20615). The pure part is `boss_puppet_rules.hpp` (PhaseName,
PhaseTrack, TarWhy, TarRadius, FightOn, TestOverride / OverrideArgs; `TestStoryFight` in `st_boss_puppet_rules_tests`); the module
is `boss_puppet.cpp` (LiveTick, LinkTick, TarTick, op 5) with `bt_tar`'s boss source (`bt::tar::BossTar`).

* **What his phase byte means (RE, round 47).** DSHiggsGameActor `+0x154` (u8). His actor update 0x142FF0010: when `+0x154 == 3`
  it calls SetPhase 0x142FE3320 with the byte at 0x147BFF310, which the script export Higgs_SetInitialPhase (0x142FF1620,
  registered in 0x142FAB3D0) writes, clamped to 0..2 or 0xFF. So 3 is a pending reset that lasts one update, not a fight phase;
  his AI 0x142FEE350 sets phase 2. **The tar phase is his phase 2** [I, strong]: his damage applier 0x142FEA2E0 takes the tar
  (type 6) damage down to life 0 only in phase 2 and holds every other kind at 1; the mission layer
  `M00615_vs_higgs_phase3` (the mission's own "phase 3") handles `higgs_is_in_tar`.
* **No phase hides the puppet.** The old HideWhy line `his phase 3 (not followed yet)` is gone: phases 0, 1, 2, 3 and 0xFF keep
  it shown (he still hides it when he is dead, hidden or out of the feed). Every change of his phase is logged once:
  `[bpup] his phase <a> -> <name> (change #n[, boss_puppet 5]): the puppet stays shown|hidden: <why>` (the first frame:
  `(first frame, change #0)`). The phase 4 design (his rounds in her world) stays as it is: not built (the user).
* **The tar mirror** (`boss_puppet_tar`, default 1; it needs `bt_tar>=1`; radius `boss_puppet_tar_m`, default 30, 5..100). While
  her puppet is in puppet mode (SBS1 under 1 s old), he is alive, his place is known, it is not his fistfight and his phase is 2
  (or the one reset frame 3 right after it), boss_puppet feeds `bt::tar::BossTar(up, his place, r)` every 250 ms. bt_tar puts
  its one tar record (0x20, the hunter manager's list 0) at his place in her world, under its own episodes from 0xE000
  (`kBossEpisode0`, below the test episodes), with its own gate (the FeelGate: a sandboxed guest only, as the partner's hunt).
  The boss source is refused while the bt_sync 12 test or a partner's hunt holds bt_tar's view; a partner's HUNT is not taken
  while the boss tar is up. A link loss or the partner leaving clears it. Lines: `[bpup] tar mirror on (#n): his phase 2 (the tar
  phase): a tar disc r 30 m at his place (x, y, z) in her world (bt_tar's record, its gate)`, `[bpup] tar mirror off (#n): <why>`,
  `[bt] tar: boss tar (the host's Higgs in his tar phase): UP|CLEAR at (...) r 30.0 m (episode 57344), Sam d m from it`, and
  bt_tar's own `record in ... (episode 57344, boss: the host's Higgs tar)` / `record out ... (episode 57344, boss)`.
  The disc's centre and radius are a stand-in [I]: the tar sea's real shape in m615 is not measured.
* **The hunter manager's +0x138 for the boss tar.** bt_tar's normal rule waits for `hm+0x138` (HmReady). At the Beach in the
  rematch it is never set (run 20261206-072132: `boss tar held out (the hunter manager is not ready (+0x138); ... count 0)`).
  The locomotion 0x1428097C0 reads the tar list through FUN_1429BE1F0 (call 0x14280AF02) after testing only `hm != 0`
  (0x14280AEDD `TEST RCX,RCX; JZ`). For the boss source only, a sane manager is enough once two byte checks pass: the load of
  `[0x147BECBD0]` at 0x14280AEBB (its RIP target checked) and the test / jump / call at 0x14280AEDD: `[bt] tar: boss tar: the
  locomotion's tar read needs only the manager (2/2 byte checks ok): its +0x138 is not required`; a failure keeps the old rule
  (`... byte check FAILED ...`) and the boss tar held out with its reason.
* **The fistfight** (gs bit 34, HiggsFight). The host's BST1 entry for his Higgs carries his gs byte (`boss::kGsHiggsFight` 8);
  boss_sync's ShareView now hands it on (`peer_gs`, `peer_gs_ok`) and `FightOn` reads it in puppet mode. In the fistfight the
  puppet stays shown beside his body (the pair: the puppet Higgs and the partner body of his Sam); her hold behind his cutscene
  does not hide it (GateWhy); the tar mirror is off; her hits are not armed unless `boss_puppet_fight_hits=1` (default 0, needs
  the user's choice). Lines: `[bpup] fistfight on (#n): the host's HiggsFight (gs bit 34 in his BST1): the puppet stays shown
  beside his body (the pair; ...); her hits not armed (show only: boss_puppet_fight_hits=0); the partner body <phase>` and
  `[bpup] fistfight over (#n)`.
* **Not reached with test hits.** The host's `boss_hit 0x104` bursts take his life 12000 -> 0 in about 10 s, but his phase byte
  stays 0 (census `s154 0`) and he hides at life 0 for 90 s; no HiggsFight. His phase moves are AI / script driven (the AI's
  phase 2 needs `[0x147BE7980]+0x20450` bit 0 and `FUN_14283EC70()+0x336`), so the real phase 2 / reset / fistfight frames come
  only from a real fight, which needs a seed past m610 (G26). Run 20261206-072132 and the PASS run below prove the puppet's side
  with `boss_puppet 5` (hidden runs only) standing in for his frames.
* **The shared Higgs** (boss_share, `GuestWhy` "Higgs: 3, or unknown") is unchanged: it is the other Higgs path, off by default.
* Proof: **`20261206-072913-two-games-boss-puppet-story` PASS** ([hidden-testing.md](hidden-testing.md) "Round 47 G109: the puppet through the story
  fight").

## 34. Round 45 (M11 G87 + G88): the per-GUID id table and Demens

### 34.1 Round 45: the per-GUID id table (G87)

Before round 45 the open world bound a mirror by actor id after an all-or-nothing gate: both games' enemy census prints
(`ids_fp`, `guids_fp`, count) equal, or no sync at all (section 14). One host-only mission enemy switched all sync off, the print
was never recomputed, and an enemy spawned later (an order's ambush, a reinforcement, `dev_enemies`) bound by id alone to
whatever her actor of that id was. Now, when both games carry the scene CAPS bit `kCap2EnemyIdtab` (8192; caps2 `0x3FFF`):

* **The host's table.** The host's census keeps every enemy's {actor id, GUID} pair (`ecensus::IdGuids`, sorted by id). It sends
  the table on the reliable combat channel as IDMP (SCB1 type 13, the section id map's packet: up to 48 pairs a packet, at most
  512 pairs) with its count, a table sequence, its `guids_fp` in the header and its `ids_fp` in the classes field: at the link
  start, on a census change, and every 30 s. `[enemy] idtab: sent the table #n: m pairs in k packets (count .., ids .., guids ..)`.
* **Her verdict per id.** She reassembles it (`[enemy] idtab: the host's table #n: ...`) and compares it with her own census
  (`erules::Idtab`, pure, `st_enemy_rules_tests`): `bind` (the same id with the same GUID in both worlds), `host_only` (his GUID is
  not in her world, or her actor of that id is another GUID: `collide`), `moved` (the same GUID under another id), `dup`,
  `unlisted`. Only `bind` mirrors: `LocalActor` returns nothing for any other id, so no SEN1 / SEP1 / HIT / OWN acts on it. A
  refused id is logged once (`[enemy] idtab: id=XXXXX not bound: host only (host GUID ...; her actor of this id is ANOTHER GUID:
  the id alone would have bound the wrong enemy)`); the host-only and moved lists are logged at each change (`logged only: no
  marker or puppet is drawn`: the native-UI rule). A mirror whose verdict changes is released at once (`[enemy] idtab: mirror
  id=XXXXX released: ...`).
* **The print the host's gate sees.** Once her table is complete she adopts the host's print: her SEH1 beacon and her SCB1
  headers carry his `ids_fp` / `guids_fp` / count (`[enemy] idtab: adopted the host's print (...)`), so his `FingerprintGate`
  reads `equal` without a change, and sync comes on in both games (`sync on (equal: key = actor id; idtab: bound only on the same
  GUID)`; the host: `...; idtab: the guest binds only on the same GUID`). The host keeps his first print of the world (his
  30 s re-fingerprint is skipped while she takes the table); his table follows his census. The guest's gate is
  `erules::IdtabGuestGate`: while the host has the cap and her table is not adopted, `no_table` (`the host's per-GUID id table is
  not here yet`).
* **Recomputed on census changes.** Each game hashes its enemy walk's ids each tick; a change brings the census forward to 300
  ms (otherwise every 30 s; QPC-timed, ~1-16 ms). `[enemy] idtab: our census changed: ...`. The host resends; the guest
  re-judges every id.
* **Sections** keep the equal-print gate and the section IDMP map (section 26); the table is off there (`adopted (a section: the
  equal-print gate)`).
* **Old peers:** a peer without the bit gets no IDMP and the old gate applies (`[enemy] idtab: the partner does not take the
  per-GUID id table (an older build, or enemy_idtab=0 there): the equal-print gate as before ...`). session.ini `enemy_idtab=0|1` (default 1).

### 34.2 The guest's reinforce guard

While her sync is on in the open world, her sandbox must not call its own reinforcements (they would be enemies only her world
has). Her game's script exports `DSMuleManager.RequestMuleReinforce` (0x142B2DCE0, 13 args; returns at once when its first
argument is 0) and `RequestReinforceForEachRoute` (0x142B2EB70, 12 args) are detoured (MinHook). The byte checks: each code's
first bytes, and the registration builder 0x142AE8880's name LEAs (0x142AE8AC4 / 0x142AE89D8 to the strings 0x143DB8B70 /
0x143DB8B28) and function LEAs (0x142AE8ACB / 0x142AE89DF) resolve to the two functions; any check failing leaves the guard off
(`[enemy] reinforce guard: byte check FAILED: ...: the guard OFF`). The detour refuses (returns without calling, the out list
left empty) only while role guest, sync on, not in a section; otherwise it calls the game. Refusals are logged (`[enemy]
reinforce guard: refused n reinforcement call(s) in her sandbox ...`). session.ini `enemy_reinforce_guard=0|1` (default 1). The
host's reinforcements spawn in his world and reach her through his census and table like any new enemy.

### 34.3 Round 45: Demens (G88)

`two-games-enemy-demens` ([hidden-testing.md](hidden-testing.md)) runs the hit, camp and shots checks at the Terrorist Camp
Northwest of Mountain Knot City (`terrorist-camp-nw`); Demens had never run with enemy sync. Nothing differed from the MULE camps
that needed a code change: their census, hits, outcome, ownership and rounds use the same paths.

### 34.4 Proof

Runs `20261205-231448-two-games-enemy-demens` PASS (112 steps, 106 s) and, on the final build (the 30 s census, QPC timing),
`20261205-231931-two-games-enemy-demens` PASS (112 steps, 123 s); the launcher's Local test files, complete-100 host, profile-only
guest. The numbers below are the first run's; the second matched them (census 4-5 ms; rounds n=109 replayed by the last status;
her reinforce counters 0 / 0 after the dev check):

* Both games said `kCap2EnemyIdtab`. The host sent table #1: 150 pairs in 4 packets (count 150). Her table: bound 150, host only
  0, moved 0, collide 0; she adopted the print and sync came on in both games with the idtab text.
* 13 Demens mirrors bound by GUID (5 seated in V3 trucks).
* G87 A (`enemy_sync 10 1 -1`): her GUID for id 02060 made to differ: that mirror released at once and the id refused (`ANOTHER
  GUID`); cleared: bound 150 again.
* G88: a non-lethal test HIT (0x47) on Demens 02066 applied on the host (stamina 1500 -> 1346.2), HITRES applied, lethal refused
  0. The host's Demens rounds: n=150 sent, n=134 replayed in her game (muzzle 134). Ownership: a forced take of camp cp 04000 (8
  of 13 members, epoch 1) and a forced give-back (all 8 back with OWNACK, epoch 2).
* The reinforce guard's dev check: refused, nothing called. No real reinforcement call came in the run (passed 0 / 0).
* G87 B: `dev_enemies 1` on the host only after sync was on: afterwards her frozen mirrors 13, `every one the same GUID in both
  worlds`; the nolog check `NOT the same GUID in both worlds` held.
* Saves unchanged, 0 game-server writes, the Steam stats guard on in both games, the online gate on.

**Not proven / not built:**

* `dev_enemies 1` on the host keeps every enemy's id and GUID (ResetAndResurrect): his census did not change, so the
  "new enemy after sync" path ran only through the fake (`enemy_sync 10 1`) and the unit tests. A host order with spawns was not
  run.
* `moved` ids (the same GUID under another id) are refused, not translated.
* Host-only enemies are logged only: no marker or puppet on her map (the native-UI rule; the map's user markers share their
  route letters with partner_map and pings).
* The reinforce guard is proven by its dev check only; no real reinforcement call came in a synced run.
* Demens rounds replayed on her: 76 replay hits on her Sam were kept (she was invulnerable by `dev_god`). In the open world those
  rounds can hurt her (G31); `enemy_hits_lethal` and the stealth levers stay at their defaults (the user's choice).

### 34.5 Round 45 review fix: the enemy key is not the world key

The first build returned the adopted host print from `esync::Gate().guids`, the "same world" key of other modules too, and
adopted on any complete table whose print matched his beacon (0 bound pairs still adopted). Failure: the host loads another save
and her follow is late; she adopts his NEW print against her OLD world; a BT gazer kill in her old world goes out carrying his
print, and his `ProcessKills` reads `world_equal` on his real save. Fixed:

* **Two keys.** `GateView::guids` is each game's OWN world print again (`g_fp_done ? g_guids : 0`). `GateView::key_guids` is enemy
  sync's key (`KeyGuids()`: the host's print once she adopted it). Users: `key_guids`: enemy_combat (HIT / RES / OUT headers,
  HostHit and OwnerRestrain `fp_equal`, GuestPlace's world check, SendPlace, the PHIT relay's `OnScb`), enemy_phit (SendPhit, the
  grab and strike `no world` checks, the hello's world). `guids` (world key): bt_sync (KILL send, KILL received log,
  `ProcessKills` `world_equal`), bt_void (VOID2 send / test / receive), odradek_sync (SCAN world, its kill world, the receive
  check). boss_watch reads the role only. enemy_sync's own beacon and SCB1 headers use `KeyGuids()` directly.
* **A bound share.** `erules::IdtabBoundEnough`: at least `kIdtabAdoptMinBound` (1) pair bound and the bound pairs at least
  `kIdtabAdoptPct` (50) % of the host's pairs and of hers; kept down to `kIdtabKeepPct` (25) % once adopted (no flapping on a few
  host-only spawns). `[enemy] idtab: the host's print NOT adopted: too few pairs bound (bound n of host n / hers n; ...)`.
* **His world moved on without hers.** His SEH1 beacon carries his world load counter (bytes 16..19, `Beacon::world`: 0 before,
  and while his world is not ready; an older decoder reads and ignores it). At adoption she pins {his print, his counter, her
  counter}. `erules::IdtabHostMoved`: with both counters known his counter alone decides (a reload of the same save moves it; a
  private-room visit does not); from an older host, any table or beacon print other than the pinned one. Moved is latched: the
  adoption is dropped (`the host's print dropped (the host's world moved on without hers)`) and refused until her own world
  counter changes (her follow load: `her world changed (world a -> b): the pinned host print .. cleared`). Kept over a link drop.
* **Proof.** `20261206-024901-two-games-enemy-demens` PASS (123 steps): adopted with `bound 150 of host 150 / hers 150; pinned to
  his world 1, hers 1`; G87 G `enemy_sync 10 3 1` (a test: his counter read as moved): `moved on without hers`, dropped, `sync
  off: the host's per-GUID id table is not here yet`; `10 3 0` (the pin cleared as her follow load does): adopted again, 13 frozen
  mirrors `every one the same GUID`; the HIT 0x47, rounds and ownership legs as before. `20261206-025116-two-games-bt-kill` PASS:
  the KILL both ways with `world 55AD7620 / here 55AD7620` from each game's own print, armed on both. Saves unchanged, 0
  game-server writes, the Steam stats guard on in both runs. Unit: `st_enemy_rules_tests` 1465 checks (TestIdtab: the share, the
  keep threshold, 0 bound, the moved rule with and without counters).
* **Not proven by a run:** the real paths (his real reload while her follow is late; her real world change clearing the pin) ran
  only through the test fake; in both runs her own print equalled his, so the two keys carried the same value. With the world
  key back to her own print, a BT kill / VOID2 / Odradek scan between worlds whose enemy prints differ (a host-only mission enemy)
  is refused as "another world" again, as before G87.

## 35. Round 45 (M11 G90 + G89): corpses and lethal rounds

### 35.1 The host decides every death (G90, P5)

Before round 45 the host's kill hid her mirror: the OUTCOME said dead, and at the next lease release (his frames on a corpse go
silent, his SEN1 reads the corpse asleep as "hidden", or she walks out of range) DeadRelease gave her copy back hidden and asleep
for good. Her owned-camp kill left a corpse in her world and a fainted MULE on his. A host carrying a corpse showed nothing.

Now, when both games carry the scene CAPS bit `kCap2EnemyCorpse` (16384; caps2 `0x7FFF`):

* **CORPSE on the wire.** SCB1 type 14 (`ewire::EncodeCorpses` / `DecodeCorpses`; reliable combat channel 6; 24 B an entry, at
  most 32 a message: u32 key, u16 version, u8 state, u8 flags (hidden 1, asleep 2, realized 4, a test state 8), i32 position
  mm x3, u16 yaw, u8 epoch, u8 0). The host's 2 Hz walk (`HostCorpseTick`) reads each dead enemy of his (entity dead, his
  OUTCOME dead, or a known corpse now unrealized) and gives it a state (`erules::HostCorpseState`): `lying`, `carried` (its
  entity's parent chain +0x70 reaches his Sam), `hidden` (actor +0x88 bit 0 only: a corpse may be put to sleep and still lie
  there), `unloaded`, `gone` (missing from his walk: incinerated, voided or removed), `none` (alive again). A change is sent at
  once; the whole set within 500 m of her every 5 s; a `gone` / `none` record is kept 10 s, then forgotten. A world or link change
  bumps the epoch. `[enemy] corpse id=XXXXX on the host: <was> -> <state> at (x y z), n m from her (ver ..)`.
* **Her mirror stays a corpse.** She keeps the newest SEP1 frame of a dead id as its lying pose (`its lying frame is kept here`),
  merges CORPSE by epoch and version (`erules::CorpseNewer`), and her lease asks `erules::CorpseLease` each tick for a frozen
  mirror whose host copy is dead: `keep` (frozen, shown, placed where his lies, posed with his live frames or the kept one),
  `hide` (carried by his Sam, or no lying frame yet: never a standing corpse; her +0x88 bit 0 only, restored when shown),
  `release` (his is hidden, unloaded or gone: DeadRelease as before), `usual` (the switch off, not dead, or a verdict the corpse
  never changes: a cutscene hold, taken by a game sequence, off, unrealized here, a vehicle, seated, range). The releases a
  corpse overrides: silence, his copy "hidden" (asleep), his copy far. With no record yet (an older host) it is kept only while
  the usual rules keep it. `[enemy] corpse id=XXXXX: kept lying|hidden here (kept frozen)|released hidden (the host's <state>;
  lease ..; his live frames|its kept lying frame|no lying frame yet)`.
* **Frozen again lying.** A corpse released by range (hidden and asleep here) is mirrored again when she comes back while his
  record says lying (`erules::CorpseEntry`: her copy not dead, every +0x88 bit one this game set; her sleep bit is woken before
  the freeze and restored when the freeze fails). `[enemy] corpse id=XXXXX frozen again lying: the host's corpse still lies
  there (...) (corpse entry #n)`. Each corpse entry is numbered (n counts every corpse entry of the session), its act is logged
  again for it, and the first act line after that entry ends ` (corpse entry #n)` (round 45 review fix: before, a re-entry's
  `kept lying` line was the same as the one before she left, so a test could not tell them apart).
* **Necrosis and incineration.** His corpse's necrosis voidout already reaches her as the blast only (bt_void's VB; craters are
  dropped, section 24): never a crater on the guest. Incineration (and a voidout's or the game's removal) reaches her as the
  state `gone`: her mirror is released hidden. No separate incineration event is sent.
* **Her own kills.** While lethal rounds are refused (`enemy_hits_lethal=0`: the default in round 45, an opt-out since 2026-12-06), her lethal rounds on the enemies SHE
  owns are dropped at OnHit and the MULE handler before the game applies them (`enemy_owned_lethal_guard=1`, default;
  `erules::OwnedLethalDrop`; the same detours, no new hook), so her world never makes a corpse of its own. The dropped count is in
  `enemy_sync 0` (`her owned ones dropped n`) and the first drop posts the G89 line below.
* **Lethal on (the default since 2026-12-06; run in round 47, section 35.4).** With `enemy_hits_lethal=1` the outcome carry for a dead
  verdict on her copy uses the outcome setter's k 3 (`erules::CarryOutcome(.., lethal)`; on a realized MULE the damage component's
  own state 5, else FUN_142ACEDB0(actor, 3), state dead) instead of the faint.
* session.ini `enemy_corpses=0|1` (default 1; `[config] enemy_corpses=N enemy_hits_lethal_stagger=N enemy_owned_lethal_guard=N`).
  An older peer gets no CORPSE (`[enemy] corpses: the partner does not take them ...: nothing sent`) and her dead mirror is hidden
  at its release as before. Debug op `enemy_sync 11` ([debug-actions.md](debug-actions.md)).

### 35.2 Her lethal rounds (G89)

Round 45: `enemy_hits_lethal` stayed 0 (since 2026-12-06 it is 1, the user's decision: what follows is the opt-out with
`enemy_hits_lethal=0`). Her lethal round is refused as before and the FIRST refusal of a session posts
ONE native info-log line: "Co-op: lethal rounds have no effect on enemies here (non-lethal weapons work)" (`nativeui::Post`; log
`[enemy] hits: lethal notice "..." (to the info log)`). Opt-in `enemy_hits_lethal_stagger=1` (default 0; it acts only with
`enemy_hits_lethal=0`): her lethal round goes as the Non-Lethal Assault Rifle's 0x47 with no damage amount (`erules::LethalPolicy`), so his
MULE staggers as from her non-lethal rifle and nothing lethal reaches his world; its line is "Co-op: lethal rounds only stagger
enemies here". The counts: `[enemy] hits: lethal rounds (lethal n, stagger n): staggered n, her owned ones dropped n (guard
on|off), notice posted|not yet` in `enemy_sync 0`.

### 35.3 Proof

`two-games-enemy-corpse` ([hidden-testing.md](hidden-testing.md)), run `20261205-235925-two-games-enemy-corpse` PASS (90 steps,
97 s; the launcher's Local test files, complete-100 host, profile-only guest):

* Both games said `kCap2EnemyCorpse`. Her non-lethal test HIT 0x47 on Demens 02066 applied on the host. Her lethal test HIT
  (0x01) refused and the native line posted once (`(to the info log)`); her second lethal HIT posted nothing.
* The host's lethal test hits (`enemy_hit 0x01 12 0`, about 192 damage each on 1500) killed 02066: `on the host: new -> lying at
  (-1686.2 1075.4 219.6), 8 m from her`. Hers: OUTCOME dead, `kept lying (... his live frames)`, `its lying frame is kept here`,
  `the host's is lying at (-1686.2 1075.4 219.6)` (the same place).
* She went 398 m away (the mirror released by range, hidden and asleep) and back: `frozen again lying ... (her copy's a88 0x3,
  this game's bits 0x3, woken)`, then `kept lying (the host's lying; ...; its kept lying frame)`.
* The host's test states: carried -> hers `hidden here (kept frozen)` (a88 0x0 -> 0x1); lying -> `kept lying`, `shown here`
  (0x1 -> 0x0); gone -> `released hidden`, `lease released id=02066: a corpse gone on the host`. His `dev_enemies 1`: hers `the
  host's is alive again`, records 0.
* Her status: shown lying 1, hides 2, released hidden 1, frozen again lying 1. Saves unchanged, 0 game-server writes, the Steam
  stats guard on in both games, no enemy FAULT, no byte check failed.
* Runs before it: `235054` (the 0x0D test hit did no damage on a Demens; her camp knocked her down: the probe shield added),
  `235321` (eight 0x01 hits left 153.8 health), `235454` (the lease line was logged before the record came: the regex),
  `235634` (her re-entry came in the goto's own step: `waitlog`).
* Review fix (round 45): the re-entry checks were whole-log `waitlog`s, and the `kept lying` one matched the line of the first
  kill, before she left (run `235925`: the 51.672 s line, the re-entry at 69.547 s). Now the scenario first checks no corpse
  entry happened yet (`nolog`), then waits for `frozen again lying: ... (corpse entry #1)` and `kept lying (the host's ...)
  (corpse entry #1)`, lines only a corpse entry makes. Run `20261206-030400-two-games-enemy-corpse` PASS (92 steps): `frozen
  again lying ... (corpse entry #1)` at 66.735 s, `kept lying (the host's lying; lease keep; its kept lying frame) (corpse entry
  #1)` at 66.750 s, after the goto back; saves unchanged, 0 game-server writes, the Steam stats guard on.

**Not proven / not built:**

* The screenshots do not show the corpse clearly (her camera faces her Sam; his is against a wall): the proof is the logs.
* `carried` from a real carry (the parent chain read) was not run: the test state stood in. Her mirror is hidden while he carries
  it; drawing the carried body on his partner body (G51's bag path, bag_model) is not built.
* A real incineration or necrosis voidout of a host corpse was not run (`gone` by the test state only).
* Her owned-camp lethal drop (`enemy_owned_lethal_guard`) and the stagger opt-in were not run (unit-tested only). Round 47: the
  drop ran (section 35.4, `two-games-enemy-own-lethal-off`); the stagger is still unit-tested only.
* The lethal-on carry (k 3) and a guest-owned kill showing dead on the host needed `enemy_hits_lethal=1`. Round 47: done and run
  (section 35.4).

### 35.4 Round 47 (M13 D1): she kills every enemy (the user's decision, 2026-12-06)

`enemy_hits_lethal=1` and `boss_hits_lethal=1` are the defaults (config.hpp); her kills count as the host's, in his save. The
G89 refusal, its native line, the stagger (`enemy_hits_lethal_stagger`) and the owned drop (`enemy_owned_lethal_guard`) are
opt-outs that act only with `enemy_hits_lethal=0` (`erules::LethalAllowed` at every site; st_enemy_rules_tests checks the
defaults and the opt-outs together).

* **A host-owned enemy.** Her lethal HIT is applied on the host until his OUTCOME dead (`two-games-enemy-corpse`, run
  `20261206-085122` PASS); his corpse lies on her mirror (35.1).
* **An enemy SHE owns.** Her world kills it (her copy runs it). Her SEN1 says dead; the host keeps that until its return
  (`erules::HerDeadSticky`, the host's `g_her_dead`: dead sets it, an unrealized frame keeps it, only a realized standing frame of
  hers clears it; a take, the return, any own reset and a world change end it). `[enemy] OWN id=X dead on her side (her kill #n of
  one she owns): carried as dead (k 3)|a faint (enemy_hits_lethal=0) at its return`. At the return (her OWNACK, the ack timeout,
  any forced back, a reset, the save rule) `CarryOutcomeTo` sets k 3 on his copy, read back 1 s later; when her newest frame lost
  the kill: `[enemy] OWN id=X her kill kept: her newest frame no longer says dead (state 0x..): carried as her kill` (run
  `20261206-100320`: her copy unloaded before the range back, state 0x12). His OUTCOME walk then says dead (cause host) and his
  corpse walk sends it lying (35.1). SetOutcome never sets an outcome twice (a down copy: `not carried: down here already`).
* **Her corpse is his corpse.** Her copy dead here (the entity's dead bit, or the MULE state 3 / 5: a MULE corpse need not carry
  the entity bit) is never a mirror of a live host copy (`erules::HerCorpseRefused`; `[enemy] mirror refused id=X: her own corpse
  here (MULE state n) and the host's copy is not dead: never a mirror of a live one`). Run `20261206-100745` mirrored her corpse
  60 ms before his OUTCOME dead (the entity bit was clear): fixed. Once his is dead too it is mirrored as his corpse (`[enemy]
  mirror entry id=X: her own corpse here (...) and the host's is dead too: mirrored as his corpse`): kept lying where his lies,
  released hidden by range, frozen again lying on her return (CorpseEntry's `her_dead` is HerCorpseRefused's answer).
* **The guest's test hits.** `enemy_hit <attack> [count] [id | 0 the newest enemy_look]` on the guest applies on an enemy she owns
  only (her world's own hits; hidden runs); every test hit stops at a dead target (`[enemy] hit test: X is dead here (state n): k
  hit(s) left not applied[ (an enemy she owns: her kill)]`). The camp table line (`enemy_camp 0`) ends `her kills seen n, kept n,
  pending n`.

Proof:

* `two-games-enemy-own-lethal`, run `20261206-101234-two-games-enemy-own-lethal` PASS (95 steps; the launcher's Local test
  files plus `enemy_owner=1`, complete-100 host, profile-only guest; MULE Camp Southwest of Lake Knot City): the host's forced take
  (`enemy_own 0 2`, camp cp 04004, 10 members); her six 0x01 test hits (owner her Sam) took 02029 from 1000 to 0 health, `dead
  here (state 3): 34 hit(s) left not applied (an enemy she owns: her kill)`; the host: `dead on her side (her kill #1 ...)`; the
  forced back (`enemy_own -5 1`): hers `given back here (... dead here: left lying, not frozen; ...)`, his `outcome carried: her
  dead -> dead here (k 3)`, `readback: k 3 -> now dead`, `OUTCOME id=02029 none -> dead (state 3, ...; cause host)`, `corpse
  id=02029 on the host: new -> lying at (1579.4 1013.0 174.2), 9 m from her`; hers refused once, then `mirror entry ... mirrored
  as his corpse`, `kept lying (the host's lying; ...)`; 463 m away and back: `frozen again lying ... (corpse entry #1)`. No HIT of
  hers applied on the host, no second kill or carry, no revive, camp table `carried 1, carry failed 0, ... her kills seen 1`;
  saves unchanged, 0 game-server writes, the Steam stats guard on in both games. (The game itself also played Die-Hardman's corpse
  necrosis warning on the host in run `100320`, after the carried kill.)
* `two-games-enemy-own-lethal-off`, run `20261206-101527-two-games-enemy-own-lethal-off` PASS (73 steps; `enemy_hits_lethal=0`
  on both): her ten 0x01 test hits on her owned 02029 all dropped (`her lethal round on 02029 (an enemy she owns) dropped here`,
  health 1000.0 -> 1000.0), the native line posted once, `her owned ones dropped 10 (guard on)`; the forced back carried nothing,
  no corpse on the host.
* Runs before them: `20261206-100320` (the range back: the carry and readback dead worked through the kept kill, but her game
  thread stopped for good in the 464 m teleport's load while she still owned the camp, so her OWNACK never came; not seen again in
  `101234`, whose trip came after the back), `20261206-100745` (her corpse mirrored before his OUTCOME dead: the fix above).

Not proven / not built:

* A real weapon kill: no hidden-run op equips a lethal weapon on her, and her pad rifle in the complete-100 seed is the
  Non-Lethal Assault Rifle (0x47). Her lethal rounds take the same capture path (`ReadHit`'s attack entry, damage +0x24 > 0) as
  the test HITs, which are proven.
* The guest's stall in `100320` (one thread spinning after the load, no log): not reproduced, cause unknown.
* The stagger opt-in in a run (unit-tested).

## 36. Round 45 (M11 G91 + G100 + G96): tie-ups that hold, the bola's fallback, carried down MULEs

### 36.1 Why a tied MULE got up after about 22 s (G91, RE)

The tie-up is the game's restraint gauge on the MULE's damage component (`DSMuleDamageComponent`, vtable 0x143DB9D28; on the
realized actor at +0xE90 when actor+0x24 == 2): +0x1F8 the gauge, +0x1E8 its maximum. The strand's own fill at 0x142B26584
(`8B 86 E8 01 00 00 89 86 F8 01 00 00`) sets the gauge to the maximum. The decay at 0x142B25E94: a full gauge decays only when
the byte +0x6D4 (the type's params +0x60) is non-zero; a gauge under the maximum always decays, at [+0x20C] x factor (id 0x5D)
(0x142B25ED6, `C5 FA 59 83 0C 02 00 00`); an empty gauge unties. The controller keeps a twin at actor +0x33C (its tick
0x142AD68A0). The camp's MULEs have the flag set (rate 16.000): in the runs the gauge lost about 24 every half second, so a full
gauge lasts about 21 s. That is the round-23 untie at about 22 s: the game's own decay, not a sync fault. A native tie by the
host's own strand decays the same way.

### 36.2 The tie keep (G91)

The owner (the host for his mirrors) keeps the tie his game applied for the partner:

* When the readback 1 s after the setter k 2 says `restrained` (section 26), the tie keep opens (`[enemy] tie keep id=X on`): the
  gauge is filled to the maximum once (the strand's own fill; a raise-only, SEH-guarded write) and, while `enemy_tie_keep` s last
  (session.ini, default 60, 0 off, max 600), topped up every 500 ms when the type's gauge decays. Then the keep is over and the
  game's own decay runs (it unties about 21 s later).
* Ends early (logged): the game untied it anyway (outcome no longer restrained), the MULE changed or is no longer ours (lost).
  The outcome itself stays the host's: her mirror follows his OUTCOME as before.
* Pure part: `erules::TieKeep` (wait / fill / top_up / over / untied / lost), `ClampTieKeep`, `TieGaugeOk`
  (st_enemy_rules_tests TestTieKeep). Byte checks: the three sites above (`tie keep: byte checks 3/3 ok`); any mismatch: the
  keep is off with a log line, the tie behaves as before.
* Lines: the fill (`gauge a -> b of max (filled: the strand's own fill|full already); its type's full gauge decays...|never
  decays... (decay flag, rate)`), `t=N s: still restrained` every 10 s, the end (`the keep is over after N s` / `untied in the
  game` / `lost`), the status line `[enemy] tie keep (round 45): ...` in `enemy_sync 0`.

### 36.3 The bola's fallback (G91)

A frozen copy never gets the native restrained bit, and the bola's damage message is attack 0x102 (no restraint as damage). Her
restrain watch now also takes a bola HIT as its fallback evidence: attack 0x102 within 60 m of her Sam (`erules::BolaFallback`,
`kBolaRangeM`), sent as kind 5 k 2 like the strand's (the line names `bola (fallback)`). `enemy_restrain <id> 3` sends a synthetic
bola HIT through the capture path (hidden runs). Whether a real bola shot produces a HIT at all is still not seen (36.6).

### 36.4 Carried down MULEs (G100)

* The host's 2 Hz walk also tracks each knocked-out, asleep or tied MULE (`erules::HostDownCarryState`: none / lying / carried
  (its entity's parent chain reaches his Sam, as for corpses) / unloaded / gone) and sends the changes as CORPSE entries flagged
  `kCorpseDown` (16) when the partner takes them: scene CAPS `kCap2EnemyCarry` = 32768 (caps2 `0xFFFF`). An older guest: not sent,
  logged once.
* Her side: a down record `carried` hides her mirror (kept frozen; the corpse hide path, `a88 0x0 -> 0x1`); lying again shows it
  at the drop, where his frames place it (`erules::DownCarryLease`: only for a mirror she does not own, never while seated /
  released / out of range).
* Her pick-up of a host-owned frozen mirror (the parent chain of her mirror reaches her Sam) is refused: the mirror is hidden
  again and ONE native info-log line is posted per session ("Co-op: this MULE is the host's; it can't be carried here";
  `erules::HerPickUpGuard`, `kHerPickUpText`). Her mirror's own state is never down, so her game is not expected to offer the
  pick-up; the guard is a safety net and has not been seen.
* session.ini `enemy_carry` (default 1; needs `enemy_corpses`). Debug: `enemy_sync 12` (status), `enemy_sync 12 <1..5> [id|0]`
  (host, hidden runs: a TEST state for a down MULE; 0 = the tie keep's newest), `enemy_sync 12 -1` (clear).
* Pure part: `HostDownCarryState`, `HostDownTrack`, `DownCarryLease`, `HerPickUpGuard` (st_enemy_rules_tests TestDownCarry);
  enemy_wire `kCorpseDown`, `kCorpseFlagsKnown` 0x1F (st_enemy_wire_tests).

### 36.5 G96 (single-MULE walk-aways): RE only

`DSMuleCPPositionHolder` is in the type table (entry near 0x144C16420, next to DSMuleCPIndoorLightAreaSetting); its two code
entries (0x142B311E0, 0x1419208E0) are not functions in the Ghidra database and its use by the take path is not found. Nothing
was built: no goal copy on a take. The walk-aways stay on debug-forced single takes only (whole-camp takes fight correctly).

### 36.6 Proof

`two-games-enemy-restrain-real` (complete-100, the launcher's Local test files, `enemy_owner=0`: every camp MULE a host-owned
mirror on her side), MULE Camp Southwest of Lake Knot City:

* Run `20261206-003427` **PASS** (104 steps, 138 s): both games `tie keep: byte checks 3/3 ok`; her `enemy_restrain 0 3` on
  02029 1.5 m away: the watch opened on the bola HIT (`attack 0x102 ...; the fallback's evidence`), HIT sent k 2 `bola (test)`;
  his setter k 2 called, read back restrained, `tie keep id=02029 on`, `gauge 972.4 -> 1000.0 of 1000.0 (filled ...); its type's
  full gauge decays: the game would untie it ... (decay flag 1, rate 16.000)`; `t=60 s: still restrained (gauge 976.0 of 1000.0,
  decays 1, top-ups 118)`, her OUTCOME table still `restrained ver 1` after 60 s, `the keep is over after 60.5 s (outcome now
  restrained)`; status `started 1, fills 1, top-ups 118, over 1, untied in the game 0, lost 0, faults 0`. The carried test state
  (`enemy_sync 12 2 0`): his `new -> carried by the host's Sam` (TEST), her record, `hidden here while the host's Sam carries it
  (restrained there; kept frozen)`, `corpse id=02029 hidden here`; `enemy_sync 12 1 0`: `shown again at the drop`; her status
  `hides 1, shown again 1`. `dev_give` Bola Gun (Lv. 2): 1/1 arrived. Saves unchanged, 0 game-server writes, the Steam stats guard
  on in both games, no enemy FAULT, no byte check failed.
* Run `20261206-003015` FAIL only on its optional real-input steps (the required ones passed the same way, tied 60.4 s): the host
  Sam 1.2 m from the tied MULE gets the game's "Kick" (X) prompt, not a pick-up, so Y did nothing; her equipment wheel (d-pad
  right + stick) showed page 1/2 (the repair spray), the given Bola Gun never came to her hands, so no real bola shot. Those steps
  are stills-only / dropped in the scenario now.

**Not proven / not built:**

* A real strand tie on a mirror (the virtual pad cannot drive the strand, round 23) and a real bola shot (the wheel page); the
  synthetic bola HIT through the capture path stands in.
* A real carry of a down MULE by the host (no pick-up prompt next to a tied MULE in the run: the game may offer it only for
  knocked-out ones); the test states stand in. Her pick-up refusal was never triggered.
* Whether the 60 s keep beyond the game's own ~21 s decay should be the default is the user's choice (`enemy_tie_keep`; 0 = the
  game's own decay).
* G96: no goal copy (36.5).

## 37. Round 45 (M11 G92 + G93 + G97): melee, rams, thrown cargo, MULE melee and hit feedback

### 37.1 Her melee, rams and thrown cargo on mirrors (G92)

Her hits on a frozen mirror go through the same capture as her rounds (the OnHit and MULE-handler detours, `HitBody`,
`GuestCapture`, SCB1 HIT type 4; the host applies, HITRES, OUTCOME). Round 45 adds, in `enemy_combat.cpp` and the pure
`erules` rules (`enemy_rules.hpp`, `st_enemy_rules_tests`):

* **What kind of hit** (`HitSource`, `HitSourceOf`): a round (inside a bullet's damage), melee (`MeleeAttack`: 0x10B
  PlayerTackle, 0x117..0x119 pad X combo, 0x11D..0x11F, 0x124..0x129), a vehicle ram (`RamAttack` 0x157 / 0x158, or the
  attacker is the vehicle she drives), cargo (`CargoAttack` 0x104..0x106, a swung or thrown case), other. Her pad X at a frozen
  mirror lands as PlayerComboA 0x117 with a new context serial per punch, about 230 ms after the press (run `20261206-010032`:
  10 of 20 presses 1.5 s apart, serials 0x245, 0x247 .. 0x284; every other press fell in the previous punch's recovery). Logged
  in her `her hit on mirror X (OnHit, depth n; <source>)` line and the `HIT sent ... kind ... (<source>)` line; counted in the
  status line `[enemy] hits by source (round 45): melee n, vehicle rams n, cargo n (thrown or swung by the cargo rule n), rounds
  n, other n; rams deduped n; her pushes 0x15E: body contact dropped n; hit feedback ...`.
* **Her body against a mirror is not a hit** (review fixes, `PushAttack`): 0x15E Push
  with her Sam the attacker is body contact, not her punch. It carries one long-lived context (serial 0x5 in every run), fires
  the frame `enemy_look` puts her 0.8 m into a mirror (before any press: runs `010032`, `010508`, `010709`) and every frame
  while she stands against it. Round 45 had called it her pad X and sent it (16 such HITs in `010709`, 222 captured in
  `030559`), so brushing a mirror shoved the host's MULE. Now the detour drops it (never a HIT, the mirror's hit never applied
  here either), also the one in her punch's frame (review 2: run `032042` sent that one as HIT #5 within a 250 ms punch window
  and the host applied it, but it is the same long-lived contact context, serial 0x5, not a lunge shove; her punch's own
  `MeleeAttack` HIT carries the strike). The first 3 are logged: `[enemy] her body contact on mirror X (push 0x15E serial 0x5
  part n): dropped here, not a HIT (brushing a mirror never hurts the host's MULE)`. Before, the 4-line `her hit on mirror` log was spent on these pushes at the snap, so a real punch was never logged.
* **A thrown case is hers** (`ThrownOurs`, `kThrownOursM` 40 m): a cargo attack whose context names no attacker of hers (the
  attacker is the case itself, its class a baggage by `shotw::ClassifyHit`) counts as hers while her Sam is within 40 m.
  Before, those hits were dropped as not hers. The first 6 dropped non-her hits are now logged (`[enemy] a hit on mirror X not
  hers (dropped, not sent): ...`).
* **One HIT per ram** (`RamDedupe`, `kRamDedupeMs` 800 ms, 16 slots): a ram touches a body many times in a few frames; after the
  existing serial dedupe a ram sends ONE HIT per mirror per 800 ms (`[enemy] HIT not sent id=X attack 0x157: the same ram (one HIT
  per ram per 800 ms)`).
* **Lethal**: the attack entry's damage (+0x24) decides as for rounds. 0x117 (pad X) and 0x106 (thrown case) are non-lethal and
  go; 0x157 / 0x158 (vehicle rams) are lethal (100 / 400 damage) and are refused by the default `enemy_hits_lethal=0` (the one
  native info-log line of G89). Round 47: `enemy_hits_lethal=1` is the default since 2026-12-06 (the user's decision), so a ram
  goes through like any lethal round; 0 refuses it as above.

### 37.2 The MULE melee relay's gaps (G93)

The PHIT relay (section 20) now also carries a MULE's push 0x15E, the ElectricZone 0x17B and grabs (`enemy_phit_rules.hpp`:
`PhitAttackMore`, `PhitAttackOkEx`, `PhitCandidateEx`, `PhitMoreGate`, `PhitValidEx`, `PhitDealt`; `enemy_wire`: PHIT kind 4
`kPhitGrab`, attack 0x170; `st_enemy_phit_rules_tests`, `st_enemy_wire_tests`):

* **The capability**: the scene CAPS bit `kCap2EnemyMelee` = 0x10000 (caps2 known `0x1FFFF`; `scene_rules.hpp`,
  `st_scene_rules_tests`), set while `enemy_melee_more=1` and the relay is on. The host sends the new strikes only to a guest
  that says it; an older guest gets the old set and the host logs `[phit] PHIT not sent ... (logged once)`. The hello's flags
  stay strict (kPhitCapKnown 0x01).
* **A grab is a held escape**: the host's grab start detour (0x1424BAA70, byte-checked; in on the host with
  `enemy_melee_more=1` or the MULE theft) sees a MULE grab her partner body. The host sends a PHIT kind 4 and her game applies
  the MulePush 0x170 on her real Sam (`[phit] grab relayed #n id=X: the host's MULE grabbed her body there; here a held escape
  (MulePush 0x170 on her Sam)`). The MULE theft hand-over (round 43) still runs on the same detour.
* **The mode 1 reading**: `FinishPending` now logs what the strike did from her health before and after (`dealt %.1f`), and
  says when the damage message's amount was -1 (resolved by the game, read 0): `[phit] PHIT applied #n id=X attack 0x16D
  MultiRodSwing: health 1000.0 -> 988.1 (hurt), dealt 11.9, damage messages 1 (message amount 0.0: -1 resolved by the game, read
  0); her state: on her feet`. The "logs 0 but hurts" of round 28 was the message's -1, not a lost strike.
* **The tackle 0x171** was already in the set; now proven (below). **Spears** go with M12 G101.
* **Forced strikes (hidden runs)**: `enemy_tgt 14 9 <attack | 0>` on the host queues a strike of the `enemy_look` MULE (else the
  MULE nearest her body) at her partner body through the relay's own send path (0 a grab); the sent line ends `(forced)`.
* session.ini `enemy_melee_more=0|1` (default 1; both games). The relay status adds `more on (the guest takes them) (push / zone
  sent n, not sent n; grabs sent n, not n; forced n)` on the host and `more taken (kCap2EnemyMelee) (grabs n)` on the guest.

### 37.3 Hit feedback on mirrors (G97)

On a HITRES applied, her game logs `[enemy] hit feedback played id=X (HIT #n applied there): the host's MULE's own hit reaction
on its frames, this mirror posed here | NOT posed here yet` (`FeedbackDue`, at most one per mirror per `kFeedbackGapMs` 1 s).
The feedback is the host's own MULE: its native hit reaction plays on his game and reaches her mirror through the SEP1 pose
frames. A mirror she has hit within `kHitPoseMs` 5 s gets a 500 m lead in the pose ranking (`HitPoseBoost`, `PoseCand.hit`,
`kPoseHitRankM`), so the mirror she hits is posed first even when 6 others are nearer. The posed count stays 6 (bandwidth
unchanged). session.ini `enemy_hit_feedback=0|1` (default 1; the log line and the counter; the boost is on the host).

Not built: a local zero-damage stagger on her copy and the native HUD hit marker. The game's stagger on her frozen copy would
fight the posed frames, and no native marker call has been found yet. No custom marker either (native UI only).

### 37.4 Proof

`two-games-enemy-melee` (complete-100, the launcher's Local test files, `enemy_owner=0`), MULE Camp Southwest of Lake Knot City:

* Run `20261206-010709` **PASS** (119 steps, 107 s). Both games `enemy_melee_more=1 enemy_hit_feedback=1`. Her attack entries:
  0x117 and 0x106 non-lethal, 0x157 / 0x158 lethal. G97: her test HIT 0x47 applied, `hit feedback played ... this mirror posed
  here`. G92 capture rules: 0x117 `as melee: hers`, sent `(melee)`; 0x106 `as cargo: hers`, sent `(cargo)`; 0x157 sent twice:
  the first refused as lethal (the native line), the second `the same ram`. (Not a pad X proof, see the review fixes below: the
  `her hit on mirror 02029 (OnHit, depth 0; melee): attack 0x15E` line it took was her body's push at the snap, no X was
  pressed.) Her copy's health and stamina stayed 1000. G93 forced strikes of 0202B at her real Sam (unshielded, not invulnerable):
  0x16D 1000 -> 988.1 (hurt, dealt 11.9), 0x15E (no drop), 0x17B (no drop), a grab `grab relayed`, MulePush 0x170 1000 -> 994.0
  (hurt), 0x171 (no drop); her state on her feet each time. Status: the host `push / zone sent 2, not sent 0; grabs sent 1, not
  0; forced 5`; hers `PHIT rx 5, applied 5 ... faults 0, bad 0; more taken (kCap2EnemyMelee) (grabs 1)`, `hits by source: melee
  16, ... rams deduped 1; hit feedback (enemy_hit_feedback=1): played 4 (posed here 4)`; his `hits: rx 4 applied 4`. Saves
  unchanged, 0 game-server writes, the Steam stats guard on in both games, no enemy or phit FAULT, no byte check failed.
* Run `20261206-010032` FAIL at the pad X step (its `until` waited for an OnHit melee line, and the 4 OnHit lines of the session
  were already spent on the 0x15E pushes of the snap). Round 45 read this as "her pad X is the Push" and made 0x15E melee; that
  was wrong: the same run sent a real 0x117 punch with a new serial ~230 ms after 10 of its 20 presses (the review fix below).
  Run `20261206-010508` FAIL: a `waitnew` opened after the grab line had already arrived (now `waitlog`).
* `two-games-enemy-attacks` run `20261206-011034` **PASS** (109 steps, 101 s) with the grab detour in on the host by default.
  Its guest relay-key check now accepts the guest's sphere / capsule detours being in for the puppet Higgs (on by default since
  round 35; run `20261206-010917` failed on that stale regex).
* Review fix (round 45): in `010709` the pad X step was a whole-log `until`, which ended at once on the capture test's `HIT sent
  #2 ... 0x117 ... (melee)` (`after 0 x 'pad X 120'`): no X was pressed, and the OnHit line it then checked was the Push 0x15E
  her Sam made when she was put 0.8 m from the mirror. The step is an `untilnew` now (only lines since it started). Run
  `20261206-030559-two-games-enemy-melee` **PASS** (119 steps): `after 1 x 'pad X 120': HIT sent #4 id=02029 attack 0x117 kind
  sphere/job (melee) part 2 ... serial 0x243`, and `her hit on mirror 02029 (OnHit, depth 0; melee): attack 0x117 serial
  0x243` from that punch; her copy still 1000 / 1000. (The OnHit line stays a `waitlog`: only the first 4 of a session are
  logged.) In `two-games-enemy-attacks` the `tgt melee face 64` check is a `waitnew` right after `enemy_tgt 8` (its own arm-end
  summary logs it); the old `waitlog` matched the periodic line from 11.5 s. But `030559` still sent her body's pushes as HITs
  (`HIT sent #5..#16 ... attack 0x15E ... (melee)`, all serial 0x5, applied on the host), and its `until` regex still took 0x15E.
* Review fix 2 (round 45, the push): 0x15E is body contact, always dropped (37.1; review 2 removed the 250 ms punch window). The scenario now checks,
  before the press: no `her body contact` line and no pad X line before the snap, then 2 s after it no `HIT sent ... 0x15E`
  (guest), no `HIT applied ... 0x15E` (host) and no OnHit melee line. The press: `untilnew 30 1200 ... HIT sent ... attack
  0x(11[7-9]|11[D-F]|12[4-9]|10B) kind sphere/job (melee) part [0-9]+ amount => pad X 120` (part >= 0: never the capture
  test's part -1; a push is not melee now), then a `waitnew` on the detour's own `her hit on mirror ... melee): attack 0x117`
  line, the pad X line (`waitlog`, none before), the host's `HIT applied ... attack 0x117 kind 2 part [0-9]+`, her `body
  contact` line, and the status `her pushes 0x15E: body contact dropped [1-9]..`. Run
  `20261206-032042-two-games-enemy-melee` **PASS** (127 steps, 127 s): the snap logged `her body contact on mirror 02029 (push
  0x15E serial 0x5 part 9 ...): dropped here` 3 times and nothing was sent; `after 1 x 'pad X 120'` (press at 59.02 s): `her
  hit on mirror 02029 (OnHit, depth 0; melee): attack 0x117 serial 0x243 part 2` at 59.23 s, `HIT sent #4 ... 0x117 ... (melee)
  part 2`, one push with it (`HIT sent #5 ... 0x15E ... (other)`, the same frame), the host `HIT applied #4 ... attack 0x117 kind
  2 part 2` and `#5 ... 0x15E`, nothing more; status `melee 1, ... other 235; her pushes 0x15E: body contact dropped 220, with a
  punch 15` (15 captured within 250 ms, 14 of them deduped by serial: one HIT). Her copy 1000 / 1000; G93 unchanged; saves
  unchanged, 0 game-server writes, the Steam stats guard on in both games.

**Not proven / not built:**

* A real vehicle ram and a real thrown case on a mirror (only the capture's rules on synthetic captures; rams are lethal and
  refused by default). Whether rams should knock MULEs out is the user's choice (enemy_hits_lethal).
* A real MULE grab, a real push 0x15E and a real ElectricZone 0x17B in the field (forced strikes stand in). The forced 0x17B came
  from a MULE with an attacker id; a zone with no MULE attacker is not relayed.
* A local zero-damage stagger and the native HUD hit marker (37.3); the posed count is unchanged (a hit boost instead).

## 38. Round 45 (M11 G94 + G95 + G98): the co-op pause policy, her camp alerts, the replay noise

### 38.1 The stop state (G94)

Each game reads its own game state (`game::ReadGameState`, EDSGameStateForScript) every tick in a co-op session. PauseMenu (bit
2), HandcuffDevice (bit 5: the cuff map, pad START) or SystemPause (bit 28, current or requested) is "stopped"
(`wire::StopState`, `kStopStateMask`). A stopped game sets `kPoseStopped` (0x40, pose_wire.hpp) on its live poses. When its Sam
sleeps in a menu (no live pose), it sends a 2 Hz keepalive: `kPoseStopped` alone, with the last good transform and no
`kPoseValid`, so an older receiver drops it. The receiver holds the stop "fresh" for `kStopFreshMs` 1.5 s after its newest
stopped pose (`wire::StopFresh`; `sync::PartnerStopped`). While it is fresh, her body is not removed for pose silence
("partner silent for 10 s" is skipped). Logs: `[sync] this game stopped (game state ...; Sam awake|asleep): the stop state
(kPoseStopped 0x40) to the partner (#n)`, `[sync] this game runs again after N s`, and on the receiver `[sync] partner stopped
(its pause menu, map or system pause; on its live poses | its keepalive)` / `[sync] partner runs again after N s stopped`.
A load or a teleport also sets SystemPause, so short stops of 1-3 s show up around every load (harmless: no member is hers
then, or the keep holds her camp through her load).

### 38.2 Her camps kept while her game is stopped (G94)

The cause of the old hand-back: during her map or menu the mod tick runs and her SEN1 continues, but her Sam sleeps, so no pose
went out. The host removed her body after 10 s, her place went unknown 3 s later, and a range back followed. Now, on the host,
while the partner's stop is fresh and has lasted at most `enemy_pause_keep_s` (session.ini, default 120, 0..600; 0 is the old
rules; `erules::PauseKeeps`):

* `CampIn::paused`: no take of a camp (`CampTakeBlock` "the guest is stopped ..."; `CampTakeFirst` false). A camp of hers
  stays hers: no silence, range, unrealized or proximity back. Only her refusal, a forced back and an OWNACK timeout still
  end it. The 10 s line says `kept by the guest ...: her game is stopped (the pause keep)` (`CampStaysWhy`).
* Her place is held past `kGuestPlaceHoldMs` (`HoldGuestPlace`), and the follower guard does not hide the host's followers
  (`PauseGuardHide`).
* Logs: `[enemy] pause keep on: the guest's game is stopped (...): her camps stay hers (n=N members; ...)` and `[enemy] pause
  keep over after N s: her game runs again | the cap (enemy_pause_keep_s): the ordinary rules again`.
* The game that waits gets ONE native info-log line per stop run, 3 s into it, at most once a minute (`PauseNoticeDue`,
  `nativeui::Post`): on the host, while she owns members, "Co-op: your partner paused: the fight near her waits"; on the guest,
  while the host's enemies are frozen mirrors on her screen, "Co-op: the host paused: the enemies near you wait". No banner
  (the native-UI rule).
* The host's own pause needs nothing new: his mirrors freeze on her screen (his frames stop).

Not built:

* Ownership across a host save. The reset stays: `HostOwnReset "the host's game saves"`, which needs a really frozen copy.
  The game refuses saves near camps, so no run can reach it, and keeping it would need an unfreeze / re-freeze with two
  thinking copies.
* 'Pause both' (the host's pause pausing her game): needs the user's choice. Not built and no ini key.
* Two camps at once, and a link loss mid-fight: not run.

### 38.3 Her camp alert relayed (G95)

A camp the host owns is frozen mirrors in her world, but its CP (DSMuleCPGameActor) and her world's sensor poles still run there.
When her world alerts that camp, the host's own camp never knew. The guest's 2 Hz walk (`AlertGuestTick`, CP camps only)
looks for a camp whose CP phase (+0x210) is Caution (3) or above and whose members are all her frozen mirrors of the host's.
Her Sam must be within `kAlertNearM` 150 m, and one ALERT goes per camp per `kAlertGapMs` 10 s (`erules::AlertBlock`). It sends
SCB1 type 15 ALERT (`ewire::Alert`: u32 key | u8 phase 3..5 | u8 flags (`kAlertTest`) | u16 0; up to 16 entries; strict decode),
and only to a host whose scene CAPS carry `kCap2EnemyAlert` (0x20000, caps2 `0x3FFFF`). An older host gets nothing, logged once:
`camp alert ... not sent: the host does not take camp alerts`. The host raises each member that is his, not in flight,
realized and calmer to Caution, never higher (`AlertRaiseTo`, `AlertRaises`; RisePhase 0x142ACE9D0 via `CallPhase`: escalation
only, the game's own decay brings it down). Logs: `[enemy] camp alert cp X -> host: ...` (guest), `[enemy] camp alert from the
guest (cp X, her camp's phase P): n=N members, raised R to caution, skipped S` and `[enemy] camp alert: id=X phase a -> b`
(host). session.ini `enemy_camp_alert` (default 1). Debug: `enemy_sync 13` (status), `enemy_sync 13 1 [phase]` (hidden runs,
guest: a TEST ALERT for her nearest camp of frozen mirrors).

The pole itself is not reverse engineered. The strings `SensorPole`, `HackingTargetResource_SensorPole` and `BaggageSensor*`
have no code xrefs. Her CP's phase is the signal, so any sensing of her Sam by that camp's machinery is relayed, not only the
poles. Not built: R1's proof (it needs a BEHIND run), the stealth levers' defaults (unchanged: needs the user's choice), aural
stimuli for her shots and steps (no perception lever found; section 12's stimulus on her agent was ignored), smoke (M12 G101).

### 38.4 The replay noise dropped (G98)

The bullet's post-hit update 0x1429440B0 (a vtable entry of the bullet classes 0x144441278 / 0x1444412B8, and one direct call
0x1429435AA) ends with the impact's AI noise at 0x142944424: `cmp byte [rdi+0x460], 0; jz; ...; mov cl, 3; call 0x14298B170`
(a type-3 noise event that this world's MULEs hear). With `shots_replay_noise=0` (the default) and the drop at the bullet in,
a MinHook detour clears +0x460 on our replays' bullets only (the hit flag +0x16C set; `ReplaysLive`, `OwnerDummy` on the owner
at +0x20, `ReplayRef` on the ref at +0x38), SEH-guarded, before the original runs. Two byte checks (the prologue and the noise
site) gate it. Logs: `[shots] replay noise: dropped (shots_replay_noise=0; byte checks 2/2 ok): a partner's replayed rounds alert
no MULE here`, up to 4 `[shots] a replay's impact noise dropped`, and the status line's `; replay noise dropped|kept: dropped N,
faults N`. `shots_replay_noise=1` keeps the noise.

Not built: excluding mirrors from the bullet ray (it needs the ray filter's RE), and a new muzzle effect (the replay already
counts `muzzle n`; only its visual is unproven). The BT-drop (`shots_bt_drop=0`) and cargo steps were not run (they need a
gazer and a cargo setup).

### 38.5 Proof

`two-games-enemy-pause` (complete-100, the launcher's Local test files), MULE Camp Southwest of Lake Knot City, cp 04004:

* Run `20261206-015208` **PASS** (87 steps, 100 s). A forced take of cp 04004 (n=10). Her START opened the cuff map:
  `this game stopped (game state HandcuffDevice|bit35; Sam awake)` (her Sam stayed awake in the map: the stop rode her live
  poses; the keepalive path did not run). On the host: `pause keep on ... (n=10 members ...)`; the native line "Co-op: your
  partner paused: the fight near her waits" 3 s later (on screen in still 01-host-waits); `camp cp 04004 kept by the guest ...:
  her game is stopped (the pause keep)` twice; guest-owned n=10 after 10 s; `pause keep over after 19.3 s: her game runs again
  (n=10 members hers)` (her map 17.9 s); still hers 2 s later. Then a forced back and her TEST ALERT (phase 3): `camp alert from
  the guest (a TEST) (cp 04004, her camp's phase 3): n=10 members, raised 10 to caution, skipped 0`, `id=02029 phase 0 -> 3`.
  No silence / range / unrealized back, no "partner silent for 10 s", no enemy FAULT, no byte check failed. Both games:
  `[shots] replay noise: dropped (... byte checks 2/2 ok)`. Saves unchanged, 0 game-server writes, the Steam stats guard on in
  both games.
* Runs `20261206-014253`, `-014714` and `-015010` FAIL on scenario timing only: a `waitnew` opened after its line had
  arrived (the keep line comes in the same millisecond as "partner stopped"; the alert and the status lines cross the two
  games). Now `waitlog` with an n>0 match. Run `20261206-014500` FAIL: her map opened with a "new ranked event" notice, and B
  alone left the map open (now A, B, B as in two-games-partner-map). The keep itself held in all four: guest-owned n=10 for
  26 s of map in `-014500`.

**Not proven / not built:**

* The keepalive (her Sam asleep in a pause menu), the host-side notice on her screen (his pause), the cap (120 s), a real
  (non-test) camp alert from her world, a real sensor pole.
* The replay noise drop's count in a run: `two-games-shots` step E now checks the install line and, optionally, `replay noise
  dropped: dropped [1-9]`. It was not run this round.

## 39. Round 45 (M11 G99): MULE trucks: rams on the guest, MULE exits, her drive of a MULE truck

### 39.1 The host's MULE truck rams her (the vehicle hits' direct path)

On the guest's screen a truck the host's MULE drives is her V3 follower (14.21: vehicle_drive's NPC controller, driver
0x1FFFFF), so her game's VehicleTackleEmit never lets it hit anything (no driver, ride state 2), as with the partner's
vehicles. `partner_tackle.cpp` now runs the same direct path (real-partner-body.md 25) for it: `vdrive::NpcFollowed` lists her
attached followers whose newest DRIVE frame carries kDrvNpc (nearest first, at most 4 a tick), and `RamTick` puts each through
the vehicle hits' gate (`trules::Gate`) with `partner_drives` = `trules::NpcTruckDrives` (her follower attached, the newest
kDrvNpc frame at most 1 s old, no game actor in its driver seat) and `friendly_fire` = true (partner_vehicle_damage does not
apply: it is not the partner's vehicle). The path is `trules::PathForRam`: the direct path with the truck's MULE attack slot
+0x9E0 only (VehicleTackle 0x157, 100 damage, reaction Blow), never the bracket. Amount 100 (D4-2: no instant kill; the
game's own MULE truck passes 10000 above 30 km/h). The game's attack sphere query with our callback keeps only hits within
1.5 m of her Sam. No new game address: the vehicle hits' byte checks cover it.

* Her game: `[vhit] MULE truck 0x...... (the host's MULE drives it) hit Sam (#n, ram #k): attack 0x157 speed .. km/h health
  .. -> .. (direct; .. call(s) this pass, .. damage message(s) ...; seen by ...)`. Log only (the knock-down is the game's own
  feedback); no info-log line. Gate changes: `[vhit] MULE truck 0x......: <why>` (one per change, at most one a second).
* The report: STH1 with `crash` = 2 (`trules::kHitRam`; the guest, a truck, the direct path and 0x157 only), sent only to a
  host whose scene CAPS say `kCap2TruckRam` (0x40000; caps2 `0x7FFFF`; a round-44 decoder refuses crash 2). An older host:
  nothing sent, `[vhit] MULE truck rams: the host does not take the ram reports ...: not sent` once. The host logs `[vhit] the
  partner's game reports (#n, ram #k) our MULE truck 0x...... (a MULE of ours drives it) hit their Sam: ...`; his screen shows
  her knock-down through the pose stream. Nothing changes in his world.
* session.ini `enemy_truck_rams` (default 1; the launcher writes none). It works with partner_vehicle_damage=0 too.
  Start-up: `[vhit] MULE truck rams (G99) ON (guest): ...` or `OFF: <why>` (the key, the host, the direct path's checks,
  vehicle_mule_v3=0).
* Debug (hidden runs): `vehicle_hit 3` one ram on her Sam now from the nearest followed MULE truck (the crash sphere);
  `vehicle_hit 13 [m] [right]` her Sam m (default 25) in front of it, facing it; `vehicle_hit 0` adds a `[vhit] rams:` line.
* Pure part: `NpcTruckDrives`, `PathForRam`, STH1's crash 2 (st_tackle_rules_tests 221 checks), `kCap2TruckRam`
  (st_scene_rules_tests).

### 39.2 The MULE's exit as a seat verdict

Run `20261206-021328` showed what a MULE getting out of a V3 truck does: the host's MULEs got off one by one when the truck
stopped for her, and his in-vehicle test kept saying "in a vehicle" for 10 s and more (the ride fields +0xE20 still named
0x2000F with seat 3) while each stood 5 m off and shot at her. Her mirrors stayed hidden (the occupant record no longer named
them), and once her follower stopped following, one was given back alive to her game "in a vehicle" and refused re-entry.
Three rules now (enemy_rules.hpp, enemy_sync.cpp):

* **Got out (`V3GotOut`)**: a mirror seated here (hidden, or shown at its seat) whose host place has stood clear of her truck's
  box (`truckv3::SeatClearOf`) and that no fresh occupant record (STO1) has named for 1 s counts as out of the vehicle, though
  his ride fields still name the truck. Sticky (`V3GotOutKeep`) until his own test says out or a fresh record names it again.
  `[enemy] mirror id=..... got out of V3 truck 0x...... on the host (G99): its host place clear of her truck and no occupant
  record for 1.0 s, though his ride fields still name the truck: out of the vehicle here`.
* **The exit (`SeatExitV3`, `LeaseVerdict::seat_exit`)**: once its host copy is out while the mirror is seated here, it stays
  frozen, hidden and asleep (as seated) until the host place stands clear of her truck's box, at most 3 s; then the usual
  verdict: moved out of her truck (round 29's SeatMoveOut), shown and woken, placed and posed at his frames. `[enemy] mirror
  id=.....: its host copy got out of V3 truck 0x......: <it stands clear already | kept hidden until clear (at most 3 s)>`, then
  `out of V3 truck 0x......: shown and woken again here (its host copy got out (clear of her truck after x s); ...)`.
* **The follower's lag (`SeatLagKeeps`)**: a seated mirror whose host copy is more than 5 m from her truck stays seated while
  her follower still holds the truck it sat in within 30 m (round 28's open risk: a lag over 5 m for 3 s released it "in a
  vehicle", alive). `[enemy] mirror id=.....: her follower of V3 truck 0x...... lags x m behind its host copy: kept seated`.

Pure part: st_enemy_rules_tests (1447 checks): the lag, the exit clock, the exit verdict, the got-out clock and its keep, the
corpse / carry / down-hold rules leaving `seat_exit` to the seat rule.

### 39.3 Her drive of a MULE truck (a shared vehicle again)

Nothing new was needed: a player in the driver seat ends round 23 D's hold at once (`trucks::Hold`), her game claims the
truck (VOWN, owner guest), the host's game follows it with its own unit, and when she gets out it stays shared until a
non-player drives it (`trucks::PlayerLast`). It had never run (14.13, 14.16); the new gate `two-games-truck-board` proves it.

### 39.4 Proof

* `20261206-022239-two-games-truck-ram` **PASS** (66 steps, 129 s; complete-100, the launcher's Local test files, MULE Camp
  Southwest of Lake Knot City). The patrol's MULE 0x0202E drove truck 0x02000F; her Sam put 6 m, then 7 m in front of it.
  Two REAL rams: `hit Sam (#1, ram #1): attack 0x157 speed 22.9 km/h health 1000.0 -> 881.0 (direct; 17 call(s) this pass, 2
  damage message(s) ...; seen by Sam's damage handler)` and `(#2, ram #2) ... speed 29.4 km/h health 845.3 -> 726.3`; then the
  forced `vehicle_hit 3` (#3). The host: `the partner's game reports (#1, ram #1) our MULE truck 0x02000F (a MULE of ours
  drives it) hit their Sam: attack 0x157 (direct) speed 22.9 km/h health 1000.0 -> 881.0`, #2 and #3 likewise. Four MULEs
  got off: each `got out of V3 truck 0x02000F on the host` after 1.0 s, `shown and woken again here (its host copy got out
  (clear of her truck after 0.0 s); ...)`; 0 "in a vehicle" releases (02032's ElectricZone strikes on her were then relayed by
  the PHIT relay). Saves unchanged, 0 game-server write requests (the gate failed one `otgc_set_mission_progress` of the
  guest's locally, as in `20261206-015208`), the Steam stats guard on in both games.
* Review fix (round 45): the forced ram's checks were whole-log `waitlog`s, so they matched ram #1's lines (the real one). The
  guest check now needs the forced call's own `... seen by the test (one call))`, and the host's report is a `waitnew` from
  there. Run `20261206-030758-two-games-truck-ram` **PASS** (66 steps): one real ram (#1), then the forced one `hit Sam (#2, ram
  #2) ... seen by the test (one call)` and the host's `the partner's game reports (#2, ram #2)`; saves unchanged, 0 game-server
  writes, the Steam stats guard on.
* `20261206-021328-two-games-truck-ram` PASS on the build before 39.2's got-out rule: the truck braked from 22.8 to 4 km/h for
  her partner body 9 m ahead (no real ram); the forced ram and its report passed; it showed the exit problem above.
* `20261206-022105-two-games-truck-board` **PASS** (65 steps, 96 s): her Sam beside the parked 0x020010, X: `guest: our Sam
  drives truck 0x020010 (owner host, epoch 0)`, `CLAIM`, `GRANT ... owner guest, epoch 1`; the host's `follower of truck
  0x020010 attached`, his per-second `truck 0x020010 followed: placement error` lines up to 9.5 m/s (over the follow: mean
  0.022 max 0.257 m, 0 driven teleports); her stop, X: `our Sam got off truck 0x020010 after 16.0 s`, his `follower ... detached #1 (the partner stopped driving it)`,
  `MULE truck 0x020010: driver none owner guest (... got out; shared)`, `the player got out: kept shared (a player drove it
  last) until a non-player drives it` on both, then the host's again (`GRANT ... owner host, epoch 2`). Saves unchanged, 0
  game-server writes, the Steam stats guard on. (Run `20261206-021847` FAIL on scenario timing only: a `waitnew` for the
  detach opened after the line.)

**Not built / open:** the chase redirect (enemy_target_redirect bit 16, the host's MULE trucks chasing her partner body) stays
off by default: no gate run with it yet; a ram while she drives or rides (the gate wants her on foot); a lethal ram (the
game's 10000 above 30 km/h) is not offered (needs the user's choice); her own world's MULE trucks never drive while V3 holds
them.

## 40. Issue #30: her punches on a mirror

GitHub issue #30 ("Punches not visually landing as guest"): in her fist fights her Sam ended up behind or beside the enemy and
her punches did not visibly connect, though they counted; the host's were fine. Code: `enemy_sync.cpp` (the block "issue #30"
before `DriveMirror`), `enemy_phit.cpp` (the melee lane of her attack queries), `erules::Separate` (`enemy_rules.hpp`),
`tests/enemy_rules_tests.cpp` (`TestSeparate`). Scenario `two-games-enemy-melee-diag`.

**The diagnostic** (`enemy_sync 14 <s>`, hidden runs, either game): for each enemy near our Sam (the guest: her frozen
mirrors; the host: his own, the vanilla reference) the actor's place, the drawn pelvis (joint 1) and any physics character
mover (a CapsuleComponent's or one held by the entity or any of its components; the vt+0x1C0 getter's own reads,
byte-checked: `[enemy] mirror capsule checks (issue #30): 9/9 ok`; mem::Read only), plus our Sam's own attack queries
(ephit's sphere / capsule detours, owner ctx+0x68 == Sam+0x20) against them. Its summary line gives the percentiles.

**Findings** (runs `20261209-164408`, `-164802`, `-165129`, `-165359`, `-165748`):
* The drive is not stale: the drawn pelvis stood on the actor's place (p95 0.01-0.04 m), and the place followed the host's
  within 0.09 m. Shortening the render delay or giving close mirrors pose priority would not move anything she hits.
* A MULE has no physics capsule at all: no CapsuleComponent, and none of its 50 components (nor the entity, nor its
  DSGroundMovementComponent) holds a PhysicsCharacterMover. So the static-RE lead (the set band moves only the entity's +0xC8,
  never a capsule) had nothing to act on, and a capsule sync (tried as `enemy_mirror_capsule`) was removed.
* Her Sam stood 0.27-0.4 m from a mirror's pelvis during her punches, i.e. inside its body. A vanilla MULE yields to Sam's
  body push (0x15E), but on a mirror that push is dropped (the host decides, review fix 2 of section 37), so the mirror never
  gives way and her melee step carries her into it and through to its back or side. The host's own melee on his MULE never
  put him inside one (run `-165748` H: his Sam to the pelvis p05 2.70 m).

**The fix** (`enemy_mirror_separate`, default 1): the guest's drive keeps a mirror's target 0.6 m out of her Sam's body
(horizontal; only within 1.2 m vertically; along the line between them, ahead of her facing when they coincide; never a
seated V3 truck copy; corpses and tie-ups are driven elsewhere and untouched), as a vanilla MULE's yield would. Review fix
(2026-12-09): only a standing, conscious mirror (`erules::SeparateApplies`): never one the host has down (knocked out,
asleep, tied, another down kind: its SEN1 defeat bits) or dead, never one a game sequence holds on the host (SEN1
kSeqHeld: a carry, a grab), never one whose down outcome her game merged, so a lying body never slides away from her and a
grab plays in contact (`enemy_sync 15` also logs `skipped N: not standing`). Not run with a knocked-out MULE beside her
(unit-tested); run `20261209-191511` (standing MULEs) still pushed 245 times, skipped 0. It changes only
where her copy is drawn; her HITs go to the host exactly as before (owner credit, the host applies them on his MULE).
`enemy_sync 15 <0|1|-1>` switches it for one hidden run. Start-up: `[enemy] mirror separation (issue #30): ON (...)|off
(enemy_mirror_separate=0)`.

Runs (scenario `two-games-enemy-melee-diag`, `-SeedSaves complete-100 -GuestSeed profile-only`):
* `20261209-164408` FAIL (scenario regex only: it wanted a capsule sync that found no capsule): no capsule on any mirror;
  pelvis on the actor; 7 HITs sent, 7 applied.
* `20261209-164802` **PASS**: no CapsuleComponent on a MULE; her Sam 0.27-0.39 m from the pelvis while punching.
* `20261209-165129` FAIL (scenario order: a HIT wait before her punches): the entity's mover is a DSGroundMovementComponent
  with no PhysicsCharacterMover in it.
* `20261209-165359` **PASS**: no PhysicsCharacterMover in any of a MULE's 50 components or the entity.
* `20261209-165748` **PASS**: the host reference added (H: the host's own punches, his Sam never inside his MULE, p05
  2.70 m); her B phase: 2 of her queries with her Sam inside 0.5 m of the pelvis (p05 0.66 m).
* `20261209-170438` FAIL (a `-NoBuild` run on a stale staged DLL: the checks line still said 10/10).
* `20261209-170716` **PASS**: separation A/B: B 69 pushes (largest 0.57 m), her Sam never inside 0.5 m (p05 0.60 m); 4 HITs
  sent, 4 applied with the same serials. The default was flipped on this run.
* `20261209-171514` FAIL (scenario label only: the host's summary said `separation ON` from the key; the host never
  separates, so it now says `not on the host`).
* `20261209-171719` **PASS** (the final build, the default on): A off: her Sam to the pelvis p05 2.09 m, her queries' centre
  to the pelvis p50 3.48 m; B on: 248 pushes (largest 0.58 m), p05 0.60 m (never inside), centre to the pelvis p50 0.64 p95
  1.94 m; 3 HITs sent, 3 applied (serials matched). Saves unchanged, 0 game-server writes.

**Open:** the before/after distance of her punches depends on where the host's MULE walks (it often walks off after the
snap), so the A/B percentiles vary run to run; what the runs prove is that her Sam is no longer inside a mirror. Not seen by a
person in a real fist fight yet.


## 41. Round 49 (r12-health): shared MULE vitals and gazer health

User report (2026-12-11): "issues with mules and bts health not being synced". What was not shared before this round:
* **Her mirror's vitals never followed the host.** A HIT she sent was applied on the host's MULE; her frozen copy kept
  1000 / 1000 (`two-games-enemy-hit` even checked that). OUTCOME carried health and stamina but only its defeat was applied.
* **The host's follower never followed her camp.** P1c: when she owns a camp, his frozen copies showed her moves, not her
  damage.
* **A handover reset the damage.** OWN carries no health (`f32 health` = NaN, "health not carried"), and since round 21 a
  damaged MULE can be handed over. A camp that changed owner came up at full health and stamina in the new owner's game.
  Run `20261211-205606` shows it: her given-back mirror read stamina 1000.0 again the moment it froze.
* **A gazer's partial damage stayed in one game.** Only a death went across (KILL, round 30). Catcher life (`catcher_link`)
  and Cliff's boss life (`boss_share`) were already shared and are unchanged.

### 41.1 MULE vitals (VITALS, `enemy_vitals`, default 1)

* The game that runs a MULE owns its vitals: the host for his, the guest for the ones she owns (`esync::OwnedCopies`). At
  10 Hz it reads health +0x1EC, stamina +0x1F0 and the sleep gauge +0x1F4 of its DSMuleDamageComponent (never a warrior's)
  and sends SCB1 type 16 VITALS (n 1..32, 20 B each: key, health, stamina, sleep, flags kVitFromGuest / kVitTest).
  `erules::VitalsSendDue`: never sent while at rest (full health and stamina, sleep 0); a step of 5 or more, at most every
  200 ms; back at rest once with the exact values; off rest again every 2 s (a copy that came in late).
  The host sends his 10 Hz class (`esync::NearEnemies`) minus his frozen followers.
* Sent only to a partner whose scene CAPS3 say `kCap3EnemyVitals` (0x100): an older SCB1 decoder refuses type 16.
* The other game writes them into its frozen copy's own component (`esync::FrozenCopies`: her mirrors, his followers) at
  10 Hz, only fields more than 0.5 off (`erules::VitalsWriteFor`). These are plain float stores, as the game's own revive does
  them (0x142B079C2: `mov eax,[rbx+1DC]; mov [rbx+1EC],eax; mov eax,[rbx+1E0]; mov [rbx+1F0],eax`; 0x142B079E8 clears
  +0x1F4 / +0x1F8). Both sites are byte-checked as group kGVitals; a miss turns only VITALS off (`[enemy] hits: vitals
  checks FAILED`).
* Clamps: health and stamina within [1, their max (+0x1DC / +0x1E0)]; the sleep gauge within [0, its max (+0x1E4) - 1].
  No write on a copy that is down or dead (MULE state 3 / 4 / 5), and none while the owner's health or stamina is at the floor.
  A down stays the OUTCOME's: VITALS never knocks out, wakes or kills a copy.
* Direction check: the host takes only entries flagged from the guest, the guest only the host's; another world (the guids
  fingerprint) is refused. An entry is dropped when its id is no longer a frozen copy here, on a world reset, or after 30 s.
* Because both copies now read alike all the time, a handover in either direction keeps the damage. OWN is unchanged.
* Logs: `[enemy] vitals on|off (...)`, `[enemy] VITALS sent #n`, `[enemy] VITALS applied id=X (from the host|the guest):
  health a -> b, stamina ..`, `enemy_sync 0` adds `[enemy] vitals (round 49): ..`, `enemy_sync 4` adds one
  `[enemy] vitals id=X copy: health .. ; the owner's ..` line per frozen copy.
* `enemy_vitals_test <id | 0> <health> <stamina>` (hidden runs, the owner game): writes its own MULE's component (negative:
  unchanged) so the next VITALS carries it.
* `two-games-enemy-hit` and `two-games-enemy-melee` prove "her copy untouched" and pin `enemy_vitals=0`.

### 41.2 Gazer health (BTHP, `bt_hp`, default 1)

* Either game, 5 Hz, for every locator of the last census (`g_s_locs`): reads the gazer's health +0x180. That is the update's
  own field, covered by the world byte checks' kill group. A drop of at least 2 % of the most seen health, while it stays
  above 0, is sent as BTS1 type 19 BTHP (40 B: field, loc, world, health, full, flags, sender ms). At most every 200 ms per
  gazer (`btrules::HpObserve`). A rise is the gazer's own recovery: only the baseline moves.
* Sent only to a partner whose scene CAPS3 say `kCap3BtHealth` (0x200): the BTS1 hello's caps are full, and an older BTS1
  decoder refuses type 19. Needs bt_sync and bt_kill 2.
* The receiver (`btrules::HpApplyGate`) follows the kill's rules: the guest only on a sandboxed save; the host only from a
  sandboxed guest with the same world print and equal BT records; playing, streamed in, the gazer active (KillGuard). There is
  no 15 m rule (nothing appears or vanishes). It only ever lowers, and never to 0: a death stays KILL's. Held up to 10 s
  while loading or not streamed.
* The write is one guarded float store to +0x180. The value moves this game's own baseline, so it is never sent back.
  `[bt] partner BTHP readback` logs the health 1.5 s later.
* `bt_sync 14 <hi16> <lo16>` (hidden runs, sandboxed): halves that gazer's health here; the scan sends it.
* Logs: `[bt] gazer health on|off`, `[bt] BTHP sent|received #n`, `[bt] partner BTHP applied|not written`, `[bt] hp status`
  (with `bt_sync 0`).

### 41.3 Proof

Seed complete-100, guest profile-only:
* `20261211-205606-two-games-enemy-vitals` **PASS** (`enemy_vitals=1` pinned):
  * G: her owned 02029 hit twice in her game (stamina 846.2, then 692.3). The host's follower was written to the same values
    and read back equal.
  * H: forced back. The host's own copy then ran with stamina 692.8 (her damage kept). Her new mirror froze at 1000 and was
    written to 692.8 within 60 ms.
  * The host's test write of health 600 reached her mirror (read back 600.0 / 693.2).
  * K: his test hits fainted 02029 (OUTCOME none -> faint), and her mirror fainted. Down writes skipped: 67.
* `20261211-205812-two-games-bt-hp` **PASS** (`bt_hp=1` pinned): gazer 40AB1A93 (health 2000) hurt to 1000 on the host was
  lowered to 1000 on the guest and kept 1.5 s later. Her hurt to 500 was lowered on the host and kept. Each side sent 1 and
  got 1: no echo.
* The defaults were flipped on these runs. Both passed again on the defaults (no ini line), final build:
  `20261211-210503-two-games-enemy-vitals`, `20261211-210653-two-games-bt-hp`.
* Saves unchanged and 0 game-server writes in all four.

**Open:**
* Not seen by a person in a real two-PC fight.
* The hidden runs use test hits (0x47) and the test writes, not a real rifle burst.
* The gazer side was proven with `bt_sync 14` only; release round 20 (41.4) ran real blood bullet and blood grenade hits.
* Warrior (WW1) soldiers' vitals are read only and never written.
* Gazer health is not shared with a guest on her own real save, as with kills.

### 41.4 Release round 20 (r20, B2): both players' damage (BTDM, `bt_damage`, default 1) and `bt_kill_near` (default 1)

The user: "BTs health isnt synced between players". BTHP (41.2) carried one game's health and the other took the lower value. So two
players who each took 25 % at the same moment left both copies at 75 %, not 50 %; a copy made fresh by a load or a stream-in never
learned the older damage; and damage done while the link was down was lost.

* **The message.** BTS1 type 20 BTDM (48 B: field, loc, world, epoch, the partner's epoch seen, health, own, own seen, flags, sender
  ms), only to a partner whose scene CAPS3 say `kCap3BtDamage` (0x1000000). Health and damage are fractions of that game's full
  health, so two difficulties work. With such a partner no BTHP goes; with an older one, or `bt_damage=0` on either side, BTHP stays as
  in 41.2.
* **The sum.** Each game keeps, per gazer and per life of it (the epoch), the damage its OWN player did. The receiver takes the
  partner's damage it has not seen yet off its own copy; it never adds its own back in and never takes the same damage twice. The
  copy also comes down to the partner's health less our damage the partner has not seen, which covers a fresh copy, a late join
  and a link that was down. Never raised, never written to 0 (`btrules::DmObserve`, `DmDecide`, `DmTaken`).
  When only ONE side saw the link go (3 s of silence on the host, the guest never noticed), its track starts again on a copy that
  still has the other's damage. A message that has taken nothing of ours yet therefore tells us what its copy had lost as the
  track began (1 - health - own), and that counts as ours first (r20 review: before, a gazer hurt 60 % by one player could die in
  both games with no shot fired).
* **When.** 5 Hz scan; a step of 2 % or more at most every 200 ms per gazer; the state again every 5 s while it is hurt.
* **Full health** is the game's own: parameter +0x6C times the level's factor ([[+0x48]+0x50 + level x 8]+0x24, level from
  0x142E1EF10), as its reset 0x14299E800 computes it; not "the most seen". Byte checks at 0x14299E87D, 0x14299E8C8, 0x142E1EF10;
  a failed one turns bt_damage off and BTHP stays.
* **Together they end it.** When the sum reaches 0 the copy goes to a last bit of health and the partner-kill path ends it (the kill
  look, `ArmKill`), then the partner is told by a KILL ("KILL sent (BTDM)"). A KILL is sent again, at most 3 times and 10 s apart,
  only while the partner still reports the same life of that copy, so a respawned one is not killed by it. (When the partner's life number
  was never heard: only within 30 s of the kill.)
* **`bt_kill_near`.** The partner's kill counts here also when this player stands within 15 m (before, it waited until they walked
  away). Needs the kill look. Every other rule of the kill stays (carried by a gazer, menus, loads, records, sandbox).
* **The same rules as the kill:** a guest only on a sandboxed save; the host only from a sandboxed guest in the same world with equal
  BT records. Held up to 10 s in a menu, cutscene or load, or while records differ.
* **Who.** Host and first guest. A second guest gets neither BTDM nor the capability bit (`kCap3FirstGuestOnly`).
* Actions: `bt_sync 14` / `16` / `18` (test hurts), `15` / `17` (one real hit), `0` prints `[bt] damage status`. Logs: `[bt] gazer
  damage on|off`, `[bt] gazer full health`, `[bt] gazer loc .. hurt here`, `[bt] BTDM sent`, `[bt] partner BTDM applied`, `[bt] partner BTDM
  loc ..: nothing to write`.

**Proof:** `20261221-231631-two-games-bt-damage` PASS (the launcher's ini, no key set). Health in % of full, both games:

| Leg | What | Host | Guest |
|---|---|---|---|
| D1 | one real blood bullet by the guest (attack 0x2B through the game's OnHit, a realized gazer) | 100 -> 92.5 | 100 -> 92.5 |
| D2 | one real blood bullet by each, about 0.2 s apart (the host's had arrived before the guest's landed) | 77.5 | 77.5 |
| K | the guest's real blood grenade, the host 4 m from it | his realized copy dies, no echo | dead |
| D3 | a test hurt of 30 % by both at once (each before the other's message arrived), not realized | 40 | 40 |
| D3b | the guest halves another one while the link is down | 100 -> 50 once it is back | 50 |
| D4 | the guest leaves the region and comes back (fresh copies) | 40 | 100 -> 40 |
| D5 | 30 % by both at once (messages crossing) on the 40 % left | dead | dead |

A blood grenade's blast (0x168) takes a normal gazer from 100 % to dead in one hit at that save's level, so in play the shared number
matters mostly for blood bullets. `20261221-233209-two-games-bt-hp` PASS: an older partner (`@guest ini bt_damage=0`) keeps BTHP both ways.
`20261221-233419-two-games-bt-kill`, `20261221-233619-two-games-bt-kill-respawn` PASS.

**Open:** no person has seen it in a real fight and no gun was fired. D1, D2 and K went through the game's own damage call; D3, D3b and
D5 were test writes of the health, so no run has real hits of both players crossing on the link or ending a gazer together. If BOTH
hurt the same gazer while the link is down, both copies end at the lower of the two, not the sum. "KILL again", another difficulty
in each game and a level change are unit-tested only. A gazer killed in one game while the link is down follows the old field rules.

## 42. Round 17 (R3): the actor index and the alone gates

A tester's game stuttered once a second while hosting (smooth as guest). The cause was the mod: five modules walked the game's
whole actor registry (about 12,100 actors in every world, not the ~2,900 older comments assumed) in one frame each, and every
read is a ReadProcessMemory call whose cost depends on the machine (the tester's reads are about 2.7x slower than the test
PC's). The biggest was the MULE table's registration (`enemy_target.cpp` `Register()` -> `WalkActors()`, three reads per slot):
8.5-9.5 ms once a second on the host with or without a guest here, about 23 ms there (probe runs
20261219-093325-perf-host-alone, 20261219-094051-perf-two-games; docs/hidden-testing.md "r17: the host's stutter (R3) perf
probes").

**The actor index** (`actor_index.cpp`, key `actor_index`, default 1). One resumable pass over the registry on the game thread,
spread over the frames of one period (500 ms with a partner, 2 s alone; `perf_rules.hpp` `IndexBudget`: last total x frame gap
/ period header reads a tick, 128..3000): each tick it reads the registry's group count and group array again, the current
group's object, count and slot array again, one slice of slot pointers, then one 0x28-byte header per actor (vtable +0, id
+0x08, in use +0x20). A group that moved or grew mid-visit is continued from the same slot (clamped; a miss is found next pass).
Duplicates are dropped at the end of every pass (round 17 review: also after a pass with no visible move, since an actor removed
and another added in one group between two ticks shifts the slots with the same count and array); the registry or its group array moving, a load or no world restarts the pass and marks the
current list stale. A finished pass keeps registry order (group, slot), as every walker did (CampWalk's "the first camp listing
a MULE keeps it" depends on it). A consumer takes it while it is at most `MaxAgeMs()` old (the period + the last overrun +
500 ms; consumers that make game calls on listed actors at most 1 s with a partner), else it walks as before:

| Consumer | From the index | Re-read before acting |
|---|---|---|
| enemy target (`WalkActors`, `ActorOf` / `NearestEnemy` / `GeomNow`) | in use and a human enemy id -> `g_actors`; a newer generation is copied instead of a re-walk | `ActorOf` (vtable = MULE, in use, id) and `EntityOf` (state, entity ref) on every use |
| enemy sync `WalkEnemies` (HostWalk, the guest's local list, the dev paths) | in use and a human enemy id | `ReadActor` (vtable = MULE, in use, id, state, entity) before every use; posts go by id |
| enemy sync `WalkActorsById` (CampWalk) | in use and a wanted CP id | the header read again in the walk (in use, the same id); CampWalk only reads |
| boss census `BossActors(full)` | entries whose vtable maps to Cliff / Higgs | `one(o)` reads the vtable and the 0x70 header again |
| carriers `Walk()` (full) | vtable = the cart's; their groups become the between-walk groups | the vtable again, then `ReadCar` (header, entity) |
| bots `Walk()` (full) | vtable = the bot's; their groups as above | the vtable again, then `ReadBot` (header, in use) |

The target table's own fallback walk is the bulk form now (one array read per group, one header read per actor: about 3x
cheaper), unconditionally. Because a pass spans frames, one actor can be missed in one generation: the MULE table drops a
registered MULE that a pass did not list only when the MULE manager no longer lists its id or it was missed two passes in a row
(`perf_rules.hpp` `IndexMissKeeps`; its registration time is renewed only while its entity still has the same agent, individual
and K), so a single miss does not reset its pick; `enemy_tgt 0` shows `registered n (a missed pass kept m)` (13 in 2 minutes in
20261219-130538-two-games-enemy-target-defaults: misses also include a MULE leaving the realized set, which is then dropped a
pass later). Accepted effects: a newly spawned enemy reaches enemy sync / enemy target up to one pass later (about
0.5-1 s with a partner); `ActorOf` / `NearestEnemy` / `GeomNow` no longer walk on a miss while the index is fresh. Each
consumer logs once `<tag> registry walks from the actor index (actor_index=1)`; the `[actidx]` minute line counts each one's
uses and fallbacks.

**The alone gates** (key `perf_alone`, default 1; "a partner" = the partner's HELLO, `scene::PeerHelloKnown`): the MULE
table's registration waits for a partner (`[enemy] tgt: registration waits for a partner (hosting alone; perf_alone=1)`; at
once when the HELLO comes: `[enemy] tgt: a partner linked: the MULE table registers now`); a table left by a partner who left
is retired after 5 s alone through the same tombstones as a MULE that left, and `g_table_ok` false turns every live bit off
(`Recompute`), so every detour (the redirects by `Live()`, the sense hooks by `g_pick_live`, the shoot record by `g_rec_live`)
is a pure pass-through to the game's own pick with an empty table. The other M3 parts (UpdateOwn, PlaceTick) run over the empty
table. The carriers' full walk keeps 2 s in an empty world only with a fresh index (10 s otherwise); our gear read is once a
second with no partner and no self view (partner_gear.cpp).

The cost line (`perf_cost.cpp`, key `perf_log`): docs/debug-actions.md "Perf". Not on the index yet (not in the profile): bt_sync,
enemy_combat, war_gimmicks, truck_v3, actor_census, enemy_l1_probe; the linked gear read (about 40 reads per node) is the largest
steady linked cost left (docs/open-work.md).

## 43. Round 17 (R2): the enemy menu keep

The report (the user hosts): "using a mule postbox or interacting with any inventory thing like the vehicle cargos makes all
knocked down mules revive for the guest until I close the cargo menu, then they fall again". On the guest a knocked-down MULE is
a frozen mirror posed lying from the host's SEP1 frames; its own state in her world is alive (9.4, 36.4). A terminal, a postbox,
a MULE post, a locker or the cargo menu puts that player's Sam to sleep (proven for the cargo menu in run
20261206-151738-two-games-presence and B1's watchtower UI; the cuff map leaves Sam awake, run 20261219-121410), and two paths then gave every frozen mirror
back alive (Occupied{0}); a down one ran her world's AI and stood up until it was frozen and posed lying again after the menu:

- **His menu:** his game removes her partner body 1 s after his Sam falls asleep; `HostTick` returned with no partner body ("the
  guest is in another region"): no SEN1 / SEP1, her leases went silent (1.5 s) and `PostRelease` logged "released while faint on
  the host: given back alive here".
- **Her menu:** `ein.local_ok` is false from the first menu frame, so `GuestTick` released every mirror ("every mirror released
  (no local Sam)") unless the host's Sam was down.

**The keep** (key `enemy_menu_keep`, default 1; `enemy_rules.hpp` `MenuKeepNow` / `MenuHoldsGuestPlace` / `GuestMenuKeep` /
`MenuSilenceFrom` / `MenuBackstopKeeps`). Each game tracks two menu runs every tick (`MenuTick`, before the host's and the
guest's ticks): ours (our Sam asleep while our activity is a menu, `MenuActivity`: a terminal, the cargo menu, the pause menu,
the map; or, round 17 review, asleep in the world with no menu state named at all and none of the not-a-screen states set:
`ScreenSleep` / `kSleepNotScreenGs` = the private room, a cutscene, KnotSpace, fast travel, Game Over, Faint, Annihilation, a
movie, InGameActing, a load, the Heartman room, renovation, the onsen, Setup, the system pause, an area change; because which game
state a vehicle's cargo screen, a MULE postbox or a locker sets is not proven) and the partner's (its shown activity a menu, kept
fresh by its keepalive). The cap of one run depends on its kind (`MenuRunCapMs`, round 17 review): a terminal, the cargo menu or
an unnamed screen up to the larger of `enemy_pause_keep_s` and 600 s (`MenuKeepCapMs`: sorting cargo passes 2 minutes); the pause
menu or the map `enemy_pause_keep_s` itself (default 120 s, as the pause keep: the key still limits a long pause);
`enemy_pause_keep_s=0` turns the keep off too. Every part also holds for `kMenuTailMs` = 6 s after the run ends, because after
either menu the host has her body back (his Sam up, plus `body_ui_hold`'s 1 s, plus her load, plus the next 500 ms walk) about
1-4 s later; the host's place hold holds up to `kMenuTailLiveMs` = 20 s after the menu while her live pose place is fresh (she is
here, only her body is not back yet: a stall, a load timeout or a retry; `InHostMenuTail`), and ends at once when her body is back.

| Part | Where | What |
|---|---|---|
| Host: her place | `HostTick` -> `MenuHostPlace` | her body's last place is written in HostTick whenever her body is here (moved from CampHostTick). With her body missing while either game's run keeps it (`MenuSideKeeps`: the run within its own cap, or its host tail), SEN1, the walk, the pose slots, the shooters and the camps go on from her live pose place (`sync::PartnerPosePlace`, under 1 s old: she keeps walking during his menu), else her last place. SEP1 (the MULE poses) goes on only while his game's world runs: in run 20261219-121410 it was 0/s from his map through his cargo menu, so her mirrors keep their last pose (a down one stays lying). It only STARTS while her place is still held by the 3 s rule (never a place from another region); it ends when her body is back after the menu, at the tail's end or the cap. Every callee takes `guest`, none reads `in.body`; `PartnerPlace` stays false while her body is gone (the cargo / store code expects it). |
| Host: her camps | `MenuTick`, `CampKeep()` | while her menu (or its tail) holds: `ci.paused`, the follower guard and her held place as the pause keep's (38): no silence, range, unrealized or proximity back, no take. The native pause notice is not extended to menus. |
| Guest: her menu | `GuestTick` (`GuestMenuKeep`) | her Sam asleep in a menu or an unnamed screen (`ScreenSleep`; or the first 1 s of a sleep before the game state names it, `MenuOrFirstFrames`), no load (`ReadStopGates`' mask 0), her sync on, no cutscene, the host's Sam not down (the down hold first): every frozen mirror held as it is (its own state, not `DownKeep`: nothing placed, posed or posted, a shown seated one hidden again; the apply slot keeps re-applying its last frame). After it a down mirror's silence counts from 6 s after the keep's end, the others' from its end; a SEN1 entry for it since then ends that (`MenuSilenceFrom`). |
| Guest: backstop | the lease (`MenuBackstop`) | a mirror down on the host (not dead: the corpse rules) whose verdict is `release_silence` or `release_host_hidden` while the host's activity is a fresh menu, or in its 6 s tail with no SEN1 entry for it since: kept frozen lying. Covers a v1.0.12 host (no host part) and his MULEs hiding during his menu, if they do. |

A load, a cutscene, a world or link change ends every keep with the old rules; past the cap the old rules apply. Log lines:
`[enemy] menu keep (host): <our|her> <activity | screen (no menu state named; Sam asleep)>: SEN1 goes on from her <live pose
place|last place> (n m away, up to N s; SEP1 only while this game's world runs)` / `[enemy] menu keep (host) over after N s: <her
body is back here | the menu closed and its tail ended with no body here (6 s; 20 s while her poses arrive) | the cap of the menu
run ...>`, `[enemy] menu keep (host): her <activity>: her camps stay hers ...`, `[enemy] menu keep (guest): her <activity>: n mirrors
kept frozen (down d), none given back alive (up to N s)` / `[enemy] menu keep (guest) over after N s: <her game runs again | a
load (mask ..) | the cap | ...>`, `[enemy] menu keep (guest) tail: mirror id=... not given back for silence ...`, `[enemy] menu
keep (backstop) id=...: <outcome> on the host while his <activity> ...`. `enemy_sync 3` adds the host's newest SEN1 state bits
and outcome to each mirror line and one `menu keep (round 17)` state line (docs/debug-actions.md).

Older partners: nothing on the wire changes (the activity code rides the poses and keepalives since round 48). A new host with
a v1.0.12 guest: his menu is fixed (SEN1 goes on); her own menu keeps the old release. A v1.0.12 host with a new guest: her menu
is held, and his menu is covered by the backstop.

Proof: hidden run two-games-enemy-menu (docs/hidden-testing.md "r17: B3"; on the final DLL 20261219-124742, "r17: review
fixes"). Not run: a real MULE postbox, delivery terminal, locker or vehicle cargo UI (the scenario uses the START map's cargo
menu, BaggageSelect), whose Sam-asleep mechanism is the same by B1's watchtower UI run but is not proven for those screens; the
unnamed-screen rule (`ScreenSleep`), the 20 s host tail and the pause-menu cap are unit-tested only. Not covered: the partner's
side of an unnamed screen (her keepalive goes only with a stop state or a named activity, so the host sees silence or hidden poses,
not a menu): her own keep holds her mirrors through it, but the host does not keep her camps hers or hold her place for it.

## 44. More than two players (v1.5.0)

The host has a beacon, a gate, a hit limit and answers for each guest; each guest's side is the same as with two. `enemy_owner` is off for a host
with `max_players` above 2. [coop-session.md](coop-session.md) "More than two players: structures, what the host pays, and enemies".
