// Round 43 (M9 G68, docs/coop-session.md "World cargo"): cargo on the ground in both worlds, and the host's cargo table.
//
// Phase 1, the census: once a second each game reads the baggage manager's pieces lying in its world near its Sam (DSBaggage2 in
// use, on no holder, with an entity of its own: dropped, placed, thrown, spilled and lost cargo) and sends the nearest 24 within
// 120 m as a BAG1 census (world_cargo_rules.hpp; NameCode, the game's model, the transform, the contents' condition; on change, at
// least every 5 s; only to a partner whose scene CAPS says kCap2WorldCargo: to an older build nothing is sent, logged). The
// partner's game draws each of those pieces within 150 m of its own Sam as a collision-off prop: the baggage model entity the
// partner's carried cargo uses (partner_gear's MakeBagProp: bag_model), never a real piece; a piece that lies in this world too
// (a save both loaded: the same NameCode within 1.5 m) is not drawn twice.
// Phase 2, the host's cargo table: one entry per piece with a session id (the actor ids differ between worlds: pieces are matched by
// NameCode and position), the world(s) it lies in, who carries it (exactly one owner) and the pick-up arbitration: the host's own
// pick-up claims it for him; a guest pick-up is a request the host answers (granted only when G69's hand-over can carry it out,
// SetGrantHandler; until then refused with one line in the guest's own info log). Lost cargo lies on the ground like any other
// piece and goes in the same table.
// Neither save changes: the census reads, the props are the mod's own entities, the table lives in memory. Every read site is
// byte-checked at Install (a mismatch: off, logged). session.ini world_cargo (default 1; the launcher does not write it).
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "world_cargo_rules.hpp"

namespace st::wcargo {

// Bootstrap thread (dllmain): the role, host_save and the switch; the byte checks. Logged either way.
void Install(const Config& cfg) noexcept;
// Any thread: this game takes BAG1 (world_cargo=1, host_save=1, a co-op role, the byte checks passed): scene_sync's CAPS says
// kCap2WorldCargo only then.
bool Takes() noexcept;
// r15 (B2, cargo_drop): her explicit PICK / DROP / GONE and the host's ledger on here (scene CAPS3 kCap3CargoDrop).
bool DropOn() noexcept;
// r20 (B1, cargo_hold_menu; any thread): may a mod detour of the game's can-move check 0x142CD2390 refuse this move at all? False
// under the game's force flag or for a piece an open cargo menu has taken out of its slot (cargorules::MayRefuse). Asked before
// the detour's own tests. True with cargo_hold_menu=0.
bool CanMoveMayRefuse(const void* list, const void* dst) noexcept;
// Round 50 (r14; any thread): lost_take=1 here and its sites checked: the CAPS3 say kCap3LostTake.
bool LostTakeOn() noexcept;
// r15 (B1; any thread): lost_take on here: the CAPS3 say kCap3CargoCarry (the guest sends CARRY, BAG1 17; the host decides her
// holds from it).
bool CarryOn() noexcept;
// Round 50 (r14, guest_state.cpp; game thread, the guest): the NameCodes and slot indices of her pieces the host holds for her
// (lost_take) that she still carries, at most `cap`; their count. Her saved pack leaves out those that are pack pieces (his
// piece shows again when the link drops); r14 fixer: the caller checks the slot's piece is in her pack (gstaterules::HeldInPack).
int HeldForHer(std::uint32_t* codes, std::uint32_t* idxs, int cap) noexcept;
// r15 B3 (delivery.cpp's evaluation detour, the guest; game thread): her terminal's evaluation took her piece `idx` (NameCode `code`)
// in her sandbox: its GONE (cargo_drop) says "delivered in her sandbox" for the next 60 s (delivery_lost=2 deletes his held piece).
void NoteSandboxDelivered(std::uint32_t idx, std::uint32_t code) noexcept;
// ---- r16 (B3, delivery_lost=3; the host; game thread): delivery.cpp's lost job on a hold of his piece for her
struct LostHoldView {
    int host_idx = -1;          // his slot
    std::uint16_t her_idx = 0;  // her copy's slot
    std::uint32_t code = 0;
    float at[3] = {};           // where his piece lies (hidden)
    std::uint8_t her_life = 0xFF;  // her copy's contents condition from her newest CARRY that listed it (0xFF unknown)
    bool job = false;
};
// The hold of table piece `sid` (false: none any more).
bool LostHold(std::uint16_t sid, LostHoldView* out) noexcept;
// The job pin (C4): with `on`, the hold is never shown or moved by her CARRY (only his own pick-up ends it) until LostJobEnd.
bool LostJobPin(std::uint16_t sid, bool on) noexcept;
// C5: the can-move refusal lifted for his held piece at slot `host_idx` (true) around the job's terminal path, put back (false:
// every hold's address published again; a hold that ended is not). The refusal count (every refusal since the start).
void LtSuspendRefusal(int host_idx, bool suspend) noexcept;
unsigned LtRefusals() noexcept;
// Her contents condition (a CARRY byte, 0..200) written on his held piece before his game delivers it (the B2 DROP setters).
void LostJobCondition(int host_idx, std::uint8_t life) noexcept;
// The job's end (the same call as the evaluation, C5b): `delivered` the hold ends without a show (his piece was taken; LtEnd
// `delivered`); else his piece is shown again where it lay. Either way 'released' goes to her (C7: her memo forgets the slot).
bool LostJobEnd(std::uint16_t sid, bool delivered, const char* why) noexcept;
// Game thread, every tick (player_sync.cpp): the census out, the partner's in, the props, the table.
void Tick(double now_ms) noexcept;
// Debug action "World cargo" (debug_actions.cpp; game thread): 0 status; 1 the census in the log; 2 [sid] the guest's request
// for a host piece (the nearest prop, or sid); 3 <0|1> the host's table-only test grant (dev tools and redirected saves only);
// 4 the guest's follows (GitHub issue #31, cargo_follow: her own copy of a piece follows the host's; world_cargo_rules.hpp Follows).
// 5 [NameCode] [m] the guest (dev goto: dev tools, sandboxed saves): her Sam put m (default 0.9) from her copy of the host's piece
// lying on the ground (a made copy first, cargo_spawn; else a moved one), facing it: the run's pad pick-up of it.
// 7 [NameCode] [m] the host next to his piece held for her, else the newest shown again after its hold; 8 <NameCode> [m] this
// world's pieces of a NameCode (read only); 9 (r15, the guest; dev tools) her world epoch raised without a reload (a world-ready
// edge that is not a load: the private room, a pull) and her CARRY sent now; 10 (r15, either) the newest CARRY in the log.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

// ---- the request / grant API (G69's hand-over builds on it; game thread)
// Host: asked when the table would grant a piece to the guest: true when the hand-over takes it (G69 makes the proxy on her);
// false (or no handler): refused as "not possible yet". nullptr removes it.
using GrantFn = bool (*)(const wcargorules::Entry& entry) noexcept;
void SetGrantHandler(GrantFn fn) noexcept;
// Guest: every answer the host sent (granted, refused, revoked). nullptr removes it.
using AnswerFn = void (*)(const wcargorules::Answer& answer) noexcept;
void SetAnswerHandler(AnswerFn fn) noexcept;
// Guest: asks the host for the piece with session id `sid` (0: by `code` where she saw it). The request id (resent requests get
// the same answer) in `req_id`. False: not the guest, the partner does not take BAG1, or the send failed.
bool RequestPickup(std::uint16_t sid, std::uint32_t code, const float pos[3], std::uint32_t* req_id) noexcept;
// Host: the guest's grant ends (her proxy came back to the ground, or was delivered): the piece belongs to nobody again.
bool ReleaseGrant(std::uint16_t sid, const char* why) noexcept;
// Host: a copy of the table's entry (false: no such sid, or not the host).
bool TableEntry(std::uint16_t sid, wcargorules::Entry* out) noexcept;

// ---- round 43 (M9 G69, handover.cpp): the hand-over's messages ride on BAG1 (types 4 and 5, handover_rules.hpp)
// Game thread: BAG1 messages of a type world_cargo does not know (4, 5) go to this handler (false: counted as bad). nullptr removes it.
using HandFn = bool (*)(const std::uint8_t* b, std::size_t n, double now_ms) noexcept;
void SetHandHandler(HandFn fn) noexcept;
// Round 43 (M9 G67, delivery.cpp): the delivery's BAG1 types 6 / 7 (delivery_rules.hpp) go to this handler (asked after the
// hand-over's; false from both: counted as bad). nullptr removes it.
void SetDeliveryHandler(HandFn fn) noexcept;
// Guest: the session id her census names a piece of her world with (a proxy of a piece granted to her; 0: none); asked with idx
// 0xFFFF and code = a session id, it returns that id when she carries its proxy (her props skip that piece). nullptr removes it.
using ProxySidFn = std::uint16_t (*)(std::uint16_t idx, std::uint32_t code) noexcept;
void SetProxySidFn(ProxySidFn fn) noexcept;
// Game thread: one BAG1 message to the partner (only while the partner takes BAG1). false: not sent (logged).
bool SendBag(const std::uint8_t* b, std::size_t n, const char* what) noexcept;
// Host: an answer with request id 0 (a revoke) for piece `sid` to the guest, the table's owner in it.
bool SendRevoke(std::uint16_t sid, std::uint32_t code) noexcept;
// Guest: piece `sid` in the host's current census: 1 granted to her (kOwnGuest), 0 there without it, -1 not in it (or no census);
// `rx_ms` the census' arrival (this game's clock).
int HostGranted(std::uint16_t sid, double* rx_ms) noexcept;

// ---- round 43 (M9 G71, vehicle_cargo.cpp): the host's pieces in his shared vehicles' carriers
// Game thread: BAG1 type 8 (VCAR) goes to this handler (asked after the hand-over's and the delivery's). nullptr removes it.
void SetVehicleHandler(HandFn fn) noexcept;
// ---- round 43 (M9 G73, mule_theft.cpp): BAG1 type 9 (THEFT) goes to this handler (asked last). nullptr removes it.
void SetTheftHandler(HandFn fn) noexcept;
// Both: a piece in a shared vehicle's carrier (slot idx) is neither on the ground nor on Sam: the census leaves it out, and the
// host's live "held" read of it is 0. nullptr removes it.
using SkipFn = bool (*)(std::uint16_t idx) noexcept;
void SetCarrierSkipFn(SkipFn fn) noexcept;
// Round 43 review fix: a carrier (a slot's +0x28) belongs to a live shared vehicle, read NOW (vehicle_cargo.cpp walks the shared
// units' carrier components). Used by LiveWhere; nullptr: no carrier is shared (no piece reads as in his shared vehicle).
using CarrierFn = bool (*)(std::uintptr_t carrier) noexcept;
void SetSharedCarrierFn(CarrierFn fn) noexcept;
// Round 50 (r14, vehicle_cargo_seat=1): a slot type of a shared carrier holds the driver's own pack (slot type 69, PassengerSeat):
// LiveWhere then counts a piece there as on his Sam, not in his shared vehicle. nullptr: none.
using SeatFn = bool (*)(std::uint8_t slot_type) noexcept;
void SetSeatPackFn(SeatFn fn) noexcept;
// Game thread, round 43 review fix: where the piece at slot idx (NameCode code) of this world is, from a LIVE read (held, its
// holder slot's carrier and type; Sam's carrier wins; byte-checked, fault-free reads), never from the 1 Hz census. The host's
// grant decisions (the table's claim, the hand-over's grant) use it. unknown when world cargo is off or the read fails.
wcargorules::Where LiveWhere(int idx, std::uint32_t code) noexcept;
// Host: his piece (slot idx, NameCode code) lies in his shared vehicle `vehicle` (its host id) at pos: its session id (0: the
// table is full or not the host); `granted` when the guest holds its grant (her proxy, G69).
std::uint16_t PlaceVehicle(std::uint16_t idx, std::uint32_t code, const float pos[3], std::uint8_t model, std::uint8_t kase, std::uint32_t vehicle,
                           bool* granted) noexcept;
// Host: the piece left his shared vehicle's carrier (false: it was not bound to one); the table drops its host-world binding.
bool LeftVehicle(std::uint16_t idx, std::uint32_t code, const char* why) noexcept;

}  // namespace st::wcargo
