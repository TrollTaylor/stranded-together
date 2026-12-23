// Shared real vehicles (design milestone M2, stage 1: identity, spawn, removal, eviction; docs/real-partner-body.md
// section 23). session.ini vehicle_sync=5 ("real"), the default with host_save=1 when every byte check below passes;
// otherwise the v0.14 solid trike / truck copies of vehicle_sync.cpp stand in (and no roadster: decision D2-1).
//
// "There is only one copy of each vehicle." Each vehicle is ONE real game vehicle in each world, bound by an identity:
//
//   identity (M2.2)   the host's game-actor id is canonical (vehicle_wire.hpp VKey). After every guest load the guest asks
//                     for the host's table (SNAP_REQ); the host sends it in chunks (SNAP, channel 3). The guest binds each
//                     host vehicle to its own unit with the same placement GUID, else the same id within 5 m; a wrong unit
//                     under that id is re-placed onto the host's spot (RequestTeleport) or removed (unit+0x198 |= 0x2000,
//                     the game's own removal request); guest units the host does not have are removed once nobody rides
//                     them.
//   spawns (M2.3)     the guest's world never originates a vehicle: a detour on the pool enqueue 0x142F654E0 drops every
//                     request the mod did not make (outside the guest's load window, where the save's own spawns replay as on
//                     the host) and forwards it (REQ; the garage slot when it came from 0x142D5CB20); the overlay shows
//                     "Summoning...". The host spawns it (the garage slot spawn 0x142D5CB20, else 0x142F830A0) and announces
//                     it (ADD, with the game's own persisted entry for it); its own spawns are seen by the pool poll and
//                     announced the same way. The guest mirrors it: the persistence loader's exact-id path (pool vfunc +0x30,
//                     0x142DCFFB0) first, else 0x142F830A0 with p6 = 0 and an id mapping, else a free unbound unit re-placed.
//   removals (M2.4)   the host's removals reach the guest (REM) and are applied there with 0x2000. A guest removal of a bound
//                     vehicle goes to the host, which applies it only when the guest owns the vehicle (the drive module's
//                     owner query) and its guard (id / GUID / position) agrees; otherwise the host announces it again and the
//                     guest mirrors it again.
//   eviction (M2.5)   the guest's victim chooser 0x142F7DB10 returns 0 (it never evicts); the host's returns 0 for a
//                     shared-active unit (the partner rides it, was within 150 m in the last 60 s, or drove it in the last
//                     10 min). Online vehicles of other players (request flag 0x800): round 44 (G85) the host admits them while the guest mirrors them (vehicle_online_share), she drops her own (D2-3).
//
// Every game address is in a start-up byte-check table (kSites in vehicle_share.cpp); a mismatch turns the real sync off
// with a one-line reason in the log and on the overlay. Game calls run on the game thread under SEH; the detours only
// refuse or pass. The mod never frees or evicts a unit itself: removals are the game's own request bit, on the guest's
// disposable world, and on the host only through the guarded owner path.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "game_api.hpp"
#include "vehicle_truck_rules.hpp"
#include "vehicle_wire.hpp"

namespace st::vshare {

// Bootstrap thread, after MH_Initialize and before the frame pump is hooked (the guest's gate must be in before any world
// loads): decides the mode (host_save=1, role host or guest, vehicle_sync=5 or unset), runs the byte checks and installs
// the detours. No-op otherwise.
void Install(const Config& config) noexcept;
// The real shared vehicles are on (vehicle_sync=5 in effect). False: the v0.14 copies stand in.
bool Active() noexcept;
// Why they are off ("" when on).
const char* OffReason() noexcept;

struct TickIn {
    game::Entity* local = nullptr;       // the local Sam (read only)
    bool local_ok = false;               // awake, with a transform
    bool have_partner = false;           // the partner body's target this tick
    game::WorldTransform partner{};
};
// Game thread, every tick (sync::Tick): the channel 3 messages, the pool poll, the binding, the spawns and removals.
void Tick(const TickIn& in, double now_ms) noexcept;
// The per-frame tick faulted: the detours pass everything through from now on (the game's own behaviour), nothing more is
// sent. Any thread; idempotent.
void EmergencyStop() noexcept;

// Debug actions (debug_actions.cpp; game thread):
//   "Vehicle share" op: 0 status, 1 dump [tag], 2 summon <kind> [m], 3 snapshot now, 4 binding report, 5 <0..3> mirror
//   path for tests (0 auto, 1 exact-id only, 2 fallback only, 3 re-place only), 6 <kind> [m] hidden tests: remove the
//   nearest vehicle of that kind (0x2000), 7 eviction / gate counters,
//   9 [tag] [m] truck census (round 23 D: every truck of the pools, or within m of our Sam, with its class, driver, seat, camp,
//   place and hold; works without the shared vehicles when the pool and truck bytes match).
//   "Vehicle dump" [tag]: every in-use unit of the three pools, with its binding.
//   "Vehicle summon" <kind 1 roadster | 2 truck | 3 trike> [m ahead, default 8]: through the game's own request path (a
//   garage slot of that kind, else 0x142F830A0 with a record copied from a unit of that kind), so the guest's gate is
//   exercised.
bool Command(int op, const double (&v)[3], char* msg, std::size_t cap) noexcept;
bool DumpCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept;
bool SummonCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept;

// ---------------------------------------------------------------- API for the drive module (vehicle_drive.cpp, stage 2)
// A vehicle of this world by its identity. Game thread. Fault-free reads of the newest pool poll (10 Hz) plus a fresh
// check of the unit's id and in-use byte.
struct Unit {
    std::uintptr_t unit = 0;      // GameActorUnit*
    std::uintptr_t entity = 0;    // the vehicle entity (DSVehicle*), 0 while its actor is not spawned
    std::uint32_t local_id = 0;   // this world's id (the guest's may differ from the host's after a fallback mirror)
    vwire::VKey key;              // the shared identity (the host's id)
    bool bound = false;           // host: always; guest: bound to the host's vehicle (not only same-id)
    bool has_xf = false;
    game::WorldTransform xf{};
    std::uint32_t rider = vwire::kNoRider;  // unit+0x158
};
// By the shared key (host: the key's id is ours; guest: through the binding). False when this world has no such vehicle.
bool FindByKey(const vwire::VKey& key, Unit* out) noexcept;
bool FindByHostId(std::uint32_t host_id, Unit* out) noexcept;
// By the vehicle entity (entity+0x8A8 = its unit). False for an entity that is not a pooled vehicle of this world, or (guest)
// one that is not bound yet.
bool FindByEntity(std::uintptr_t vehicle_entity, Unit* out) noexcept;
// The guest has applied the host's table at least once since its last load (host: true while its world is ready).
bool Bound() noexcept;

// Channel 3 (vehicle_wire.hpp, "SVM1"): types 16..63 are handed to the handler registered for them (game thread, in order,
// with the link session's generation). Returns false for a type outside 16..63 or one already taken.
using Handler = void (*)(std::uint8_t type, const std::uint8_t* msg, std::size_t size, std::uint32_t generation, double now_ms);
bool RegisterHandler(std::uint8_t type, Handler handler) noexcept;
// Queues one message (a full SVM1 message: vwire::WriteHeader + body) behind everything vehicle_share sends, in order.
// Game thread. False when it does not validate (header, size) or the outbox is full (256 messages).
bool SendEvent(const std::uint8_t* msg, std::size_t size) noexcept;
// More than two players: SendEvent for one guest by her link slot (0: SendEvent, the first guest). False as well when she is not there.
// Every other sender here talks to the first guest: a further one is sent the host's vehicles, their spawns and removals, the answers to
// what she asks, the truck facts and nothing else.
bool SendEventTo(unsigned slot, const std::uint8_t* msg, std::size_t size) noexcept;

// The drive module's view, asked by the rules above (game thread). Defaults: nobody drives remotely, the host owns all.
//   guest_owns(key): the guest's game owns the vehicle now (its Sam drives it): the host applies the guest's removal of it.
//   followed(host_id): the drive module moves this vehicle in this world (a follower): the binding never re-places it.
using KeyQuery = bool (*)(const vwire::VKey& key);
using IdQuery = bool (*)(std::uint32_t host_id);
void SetGuestOwnsQuery(KeyQuery q) noexcept;
void SetFollowedQuery(IdQuery q) noexcept;
// The partner drove this vehicle now (the host's eviction refusal keeps it for 10 min).
void NotePartnerDrove(const vwire::VKey& key, double now_ms) noexcept;

// The game's own deferred vehicle teleport 0x142F7CA20 (byte-checked; game thread, SEH). False when off or it faulted.
bool RequestTeleport(std::uintptr_t vehicle_entity, const game::WorldTransform& to) noexcept;

// ---------------------------------------------------------------- stage 2 additions (vehicle_drive.cpp)
// Every shared vehicle of this world from the newest poll (host: every live unit; guest: every bound live unit, keyed by the
// host's id). Game thread. Returns how many were written (at most cap).
std::size_t SharedUnits(Unit* out, std::size_t cap) noexcept;
// The shared vehicle of that kind nearest to `pos` within `radius_m` (the partner's STM1 frames name no instance).
bool FindNear(std::uint8_t kind, const double (&pos)[3], double radius_m, Unit* out) noexcept;
// The footprints of every live vehicle with a place except the one whose unit is `except_unit` (teleport clearance).
// `host_ids` (optional, cap entries): the host's id of each (host: its own id; guest: the bound host id, 0 if unbound).
std::size_t Footprints(std::uintptr_t except_unit, vwire::Footprint* out, std::size_t cap, std::uint32_t* host_ids = nullptr) noexcept;
// The tick time (ms, the Tick's `now`) of the pool poll Footprints reads: its places change only when this does (every
// 100 ms). Game thread.
double FootprintsMs() noexcept;
// Guest: the host's vehicle `host_id` is now at `xf` (its owner's frames, or the guest's own while it owns it): the table
// entry the binding compares with moves too, so a vehicle moved by driving is never re-placed onto an old spot. Host: no-op.
void NoteHostPlace(std::uint32_t host_id, const game::WorldTransform& xf) noexcept;
// The world counter and readiness vehicle_share runs on (coop::WorldReady), and the link session it last saw.
bool WorldReadyNow(std::uint32_t* counter) noexcept;
// 1 host, 2 guest (0 off).
int Role() noexcept;

// ---------------------------------------------------------------- review fixes (game thread)
// The partner is in this world: host: the guest's last SNAP_REQ named our current world (coop's load counter; the guest's
// loaded save is the host's offer of that counter); guest: the host's newest snapshot or VOWN / REM named ours. Messages
// that change a vehicle (CLAIM, RELEASE, REM, STD1 frames) are only taken while this holds.
bool PeerInOurWorld() noexcept;
// Host: the same of the guest in link slot `slot` (0: PeerInOurWorld).
bool GuestInOurWorld(unsigned slot) noexcept;
// Guest: a host message named world `w` (the host's current one).
void NotePeerWorld(std::uint32_t w) noexcept;
// The real sharing is in effect with the partner: on, and (guest) the host's game answered with a snapshot in this world
// and has not gone silent. False: vehicle_sync shows the v0.14 copies (D2-1) and the guest's gate passes its own spawns.
bool RealInEffect() noexcept;
// The partner body's place this tick (vehicle_share's TickIn), false without one.
bool PartnerPlace(double (&pos)[3]) noexcept;
// Round 41 (M7 G61, far_apart.cpp; game thread): the host is back in range after being far (docs/coop-session.md "Far apart").
// Guest: on the next settled tick the host's table is asked for at once (not at the next 30 s period), the re-place cooldowns
// of his vehicles are cleared (one he moved while she was far is put on his spot by the next binding) and the binding after the
// answer is logged ("[vshare] guest: regroup ..."). Host / off: no-op.
void Regroup(const char* why) noexcept;
struct BindView {
    bool on = false, real = false;       // a guest with the shared vehicles on; the host answering
    std::size_t table = 0, bound = 0;    // the host's vehicles known, bound to ours
    std::uint64_t replaced = 0;          // re-placed onto the host's spot so far
    double table_ms = -1e18;             // the newest complete table (tick clock)
    std::uint32_t regroups = 0;
    bool pending = false;                // a regroup's ask or its logged binding still to come
};
BindView GuestBinding() noexcept;
// The unit is still that vehicle with that actor, read now: its entity is a vehicle of its kind whose unit is it, the unit's
// entity reference is it, the unit in use with its id.
bool UnitLive(const Unit& u) noexcept;
// A RequestTeleport target `xf` for a vehicle of `kind` is clear: neither the local Sam (0.6 m) nor another live vehicle
// (except the unit `except_unit`) in its footprint.
bool PlaceClear(std::uintptr_t except_unit, std::uint8_t kind, const game::WorldTransform& xf) noexcept;
// Host: the place a vehicle of ours has in the partner's world while its actor is not spawned here (the guest parked it out
// of our streaming range): the snapshot and ADDs carry it instead of the unit's old own place until it is cleared.
void SetPlaceOverride(std::uint32_t id, const game::WorldTransform& xf) noexcept;
void ClearPlaceOverride(std::uint32_t id) noexcept;

// ---------------------------------------------------------------- dev tools (dev_tools.cpp; docs/debug-actions.md "Dev tools")
// Game thread. The caller (dev_tools.cpp) has applied the real-save rule (dev_rules.hpp) already. These work with the shared
// vehicles on or off: without them the pool layout and the spawn path are byte-checked here on first use.
// A vehicle of `kind` (1 roadster, 2 truck, 3 trike) and `variant` (dev_rules.hpp kVehiclePairs) `dist` m ahead of our Sam,
// through 0x142F830A0 with a fresh record (rec0 = kind | variant << 6, rec2 0). Refused when its pool has no free unit (a spawn
// into a full pool would evict one of the save's vehicles). With the shared vehicles on: on the host it is the host's own
// spawn (announced to the guest by the next diff); on the guest the request goes to the host marked as a dev request
// (vwire::ReqReason::dev), which the host serves only when its own saves are sandboxed.
// round 45 (G85 proof): with `online` (the host in a co-op session only; the caller checks dev tools and redirected saves) the
// enqueue shapes the request like the game's online producers (garagerules::OnlineShapedFlags: 0x800, category 2) before its
// gate, which admits it as another player's online vehicle (or drops it); logged '[vshare] host: dev online request: ...'.
bool DevSpawn(int kind, int variant, double dist, char* msg, std::size_t cap, bool online = false) noexcept;
// Removal (the game's removal bit 0x2000) of the live vehicle nearest to our Sam within `max_m`, nobody on it; with `last`
// the newest vehicle DevSpawn made instead (wherever it is).
bool DevRemove(double max_m, bool last, char* msg, std::size_t cap) noexcept;
// Repair and recharge the vehicle nearest to our Sam within `max_m` (0 or less = 10 m; ridden or not): the game's own sequence
// of its race reset (0x142D6ED80): vehicle vt+0x118 (Repair), battery [+0x898]+8 = +0xC, 0x142F5A260, +0x34 = 0.
bool DevRepair(double max_m, char* msg, std::size_t cap) noexcept;
// The shots' aimed test (hidden runs): the nearest vehicle with an entity within max_m (0 = 30) of our Sam: its entity, place
// and life (entity +0x6E8). Game thread; false when the vehicle dev checks are off or none is near.
bool NearestVehicleLife(double max_m, std::uintptr_t* entity, double (&pos)[3], float* life) noexcept;
// Game thread, every tick (dev_tools.cpp): logs what a DevSpawn made 2 s later (unit, variant, entity +0x4C8).
void DevTick(double now_ms) noexcept;
// Game thread: the vehicle tools' byte checks (the pool / spawn sites when the shared vehicles did not check them, the
// Repair functions and their vtable slots, the battery notify, the variant read-back), run once on the first call (the dev
// tools' first tick, dev::Check) and logged then; afterwards the result, with the first mismatch for the Dev tools page.
// A Repair that faulted at run time turns `repair` off too.
struct DevChecks {
    bool pools = false, spawn = false, repair = false;
    char off[160] = {};  // "" or the first reason, e.g. "vehicle repair: truck Repair"
};
DevChecks DevCheckResult() noexcept;

// ---------------------------------------------------------------- round 23 D: MULE trucks (vehicle_truck_rules.hpp; docs/enemy-sync.md 14.10)
// session.ini vehicle_mule_log / vehicle_mule_hold, with the shared vehicles on and the truck byte checks passed (SetDriver
// 0x142F7C537 writes the entity's seat +0x63C / +0x8B0 and calls FUN_142f7f810 0x142F7F810, which writes the unit's rider +0x158
// and its +0x19D bits; 0x142F7C578 the player branch). Each 10 Hz poll classifies every truck (and any vehicle a non-player
// drives); both games send what their trucks say (STK1, SVM1 type 50) so a truck the other game's MULE drives is held here too.
// One truck as both games see it (game thread).
struct TruckInfo {
    std::uint32_t host_id = 0;                     // the host's id (0: a guest unit that is not bound)
    std::uint32_t local_id = 0;                    // this game's unit id (0: only the other game has it)
    std::uint8_t kind = 0;
    trucks::Class cls = trucks::Class::player;     // this game's class (here only)
    trucks::Model model = trucks::Model::unknown;
    bool here = false;
    std::uint32_t driver = trucks::kNoActor;       // this game's driver id
    std::int32_t seat = -1;
    char camp[24] = {};
    bool there = false;                            // the other game's facts are fresh
    trucks::Model there_model = trucks::Model::unknown;
    std::uint32_t there_driver = trucks::kNoActor;
    std::int32_t there_seat = -1;
    trucks::HoldWhy hold = trucks::HoldWhy::none;  // in effect (with the 5 s release latch)
};
// Every truck either game names now, at most cap. Game thread.
std::size_t Trucks(TruckInfo* out, std::size_t cap) noexcept;
// vehicle_drive: the truck with this host id is left to each game now (no PARK, no parked / final / far teleport, no push
// claim). `why` (optional): HoldWhyName.
bool TruckHeld(std::uint32_t host_id, const char** why) noexcept;
// enemy_sync: this game's truck rules name the actor a vehicle's driver now (vehicle_mule_hold; the newest poll).
bool TruckDriverOf(std::uint32_t actor_id) noexcept;
// The truck census lines ("[vshare] trucks tag=..."); `radius_m` <= 0: all. enemy::Census calls it before its "census done" line.
// Works with the shared vehicles off when the pool and truck bytes match (checked on first use). Game thread.
bool TruckCensus(int tag, double radius_m, char* msg, std::size_t cap) noexcept;
// session.ini vehicle_mule_log (read at Install, whether or not the shared vehicles are on).
bool MuleLog() noexcept;

// ---------------------------------------------------------------- round 44 (M10 G82 / G85; docs/coop-session.md "Garages and online vehicles")
// Guest: she mirrors the host's online vehicles (other players' vehicles, request flag 0x800) by id: the shared vehicles on and
// vehicle_online_share=1. scene_sync sends kCap2OnlineVehicles while this holds. Her own online requests stay dropped.
bool TakesOnlineVehicles() noexcept;
// Any thread: `local_id` is one of the shared vehicles (host: a live unit of ours; guest: bound to the host's id, written to
// host_id). Refreshed after each 10 Hz poll; false with the shared vehicles off.
bool BoundHostIdOfLocal(std::uint32_t local_id, std::uint32_t* host_id) noexcept;
// Game thread: the newest poll's live units per pool kind (1 roadster, 2 truck, 3 trike) and how many of them carry the in-garage
// bit (unit +0x19C & 0x10). False (all 0) with the shared vehicles off or no poll.
bool UnitCounts(std::uint16_t (&alive)[4], std::uint16_t (&garaged)[4]) noexcept;
struct OnlineStats {
    bool admitting = false;           // host: the enqueue admits online requests now
    unsigned dropped = 0, admitted = 0;  // online requests at the enqueue
    unsigned announced = 0;           // host: ADDs that carried an online entry
    unsigned mirrored = 0;            // guest: online ADDs taken from the host
};
OnlineStats OnlineVehicleStats() noexcept;

}  // namespace st::vshare
