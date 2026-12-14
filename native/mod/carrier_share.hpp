// Round 44 (M10 G76, docs/coop-session.md "Floating carriers"): floating carriers as the fourth shared vehicle kind in a
// host_save=1 session. The pure part: carrier_rules.hpp (the gate, the identity match, the hold, the ownership, CAR1, the mirror's
// extrapolation, the place error).
//
// Both games walk their world's carriers (DSCartGameActor actors; the entity's puller +0x77C, chain +0x774, our Sam's id +0x314,
// his parent +0x70) and record each one's home (its first place after the world load). The world whose Sam pulls / rides a carrier
// (or whose vehicle tows it) holds it; the host owns every carrier and grants the guest's CLAIM unless his own Sam / vehicle holds
// his copy (the VOWN pattern: a host-validated request; RELEASE 2 s after her hold ends, the host's BACK). The owner sends CAR1
// frames (15 a second while it moves, then 3 at rest once a second; the hold, the towing vehicle's host id, the home, place,
// rotation and velocity); the other world poses its matched copy (actor id + home within 2 m) every tick with the actor teleport
// 0x1422F8D90, held asleep (only the bit we set; released 3 s after the last frame), and logs the place error. A carrier of
// the partner's with no matching copy here (a fresh deploy) is log only. No UI. Every game call is byte-checked and SEH-guarded.
#pragma once
#include <cstddef>

#include "config.hpp"
#include "game_api.hpp"

// Carrier ride (carrier_ride=1, both games' CAPS3 kCap3CarrierRide): one player rides a floating carrier while the other pulls it.
// The holds rank tow > pull > ride, so the puller owns it (the host grants her pull over his ride, takes back a carrier she only
// rides once his Sam pulls it, and one he rides once she lets go: the rider then owns it and the game's own ride slides it on a
// slope). The rider's game keeps its Sam on its copy by the game's own ride (the parent) while the owner's frames pose the copy, and
// sends SEAT (CAR1 kind 7: its Sam in the carrier's frame, at the mount, 5 a second on a change, a keepalive once a second, off at
// the get-off); the puller's game places the partner body on its own carrier times that seat (RiderTarget) and sends CAR1 30 a
// second meanwhile. After the get-off the rider's game calls the game's own detach when its Sam is still the copy's puller (the
// get-on makes the rider its puller too). The guest draws a carrier the host deployed this session (no copy in her world) with a
// spare carrier of her sandbox world; the host's world never gets one of hers.
namespace st::carshare {

// Bootstrap thread (dllmain, after the shared vehicles' Install): the gate, the byte checks, the SVM1 type 53 handler.
void Install(const Config& cfg) noexcept;
// Any thread: this game takes CAR1 (scene_sync's CAPS says kCap2Carriers only then).
bool Takes() noexcept;
// Any thread: carrier ride is on here (carrier_ride=1 and its byte checks; scene_sync's CAPS3 say kCap3CarrierRide only then).
bool TakesRide() noexcept;
// Round 50 (r14): any thread: the carrier guard is on here (carrier_guard=1; scene_sync's CAPS3 say kCap3CarrierGuard only then).
bool TakesGuard() noexcept;
// Game thread (player_sync.cpp, the partner body's target): the partner rides one of our carriers (its fresh SEAT on a copy here):
// `target` = that carrier now (led one tick along its velocity) times the seat. False: no partner seat here.
bool RiderTarget(game::WorldTransform* target) noexcept;
// Game thread, every tick (player_sync.cpp): the census, the holds, the claims / grants, the owner's frames, the mirrors.
void Tick(double now_ms) noexcept;
// Debug action "Carriers" (debug_actions.cpp; game thread): 0 status; 1 [m] the carrier census (read only); 2 [m] (dev tools and
// redirected saves only) "deploy": our nearest carrier placed 3 m beside our Sam (a stand-in for a fresh deploy, which would have
// no copy in the partner's world; a third number 256 or more: only that id); 3 <1|0> (dev) pull: the game's own cart attach 0x14265A260 (our Sam as the puller) on the
// deployed carrier, plus the dev tow (the carrier put 2.5 m behind Sam whenever it is over 4 m from him; counted apart from the
// game's own pull) / 0 detach and tow off; 4 the place-error summary (v[1] = 1 resets it); 5 the deployed carrier's distance from
// its home and from our Sam; 6 (host, dev) the stale-view tests; carrier ride: 7 [id] [m] (dev) our Sam placed beside a carrier
// (the nearest one the partner's frames pose here, else the deployed one) facing it, for the game's own ride prompt; 8 <1|0> (dev)
// the guest: the host's fresh carriers drawn with a spare even when her world has the same one / the host: the deployed carrier
// marked new this session; 9 [1] the ride summary (1 resets the seat meters); round 50 (r14, dev tools and redirected saves only):
// 11 [id] [where] the realize: the game's place mode setter 0x14265A0B0 puts the carrier into the world (mode 1) at its place
// (where 0; 1: 3 m beside our Sam; the guest with id 0: her stored copy of the carrier the host's frames name, at his place), then
// the sleep set and cleared 1 s later (what a mirror's end does: run 20261209-110429 made a dev-placed carrier rideable that way);
// 12 the put-away stand-in: the mode setter's mode 2 (stored as cargo: detached, its cargo object hidden) on the deployed carrier;
// 13 <0|1> the jump tests: 0 our deployed carrier teleported 900 m, 1 one forged frame of it 900 m away (the receiver's filter);
// 14 <s> our CAR1 muted for s seconds (the host's take-back after her frames stopped).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::carshare
