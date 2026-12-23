// Friendly fire (docs/coop-session.md "Friendly fire"; the pure rules in ff_rules.hpp): the host's one session rule.
//
// The launcher's "Friendly fire" (Play > Host and the Local test card, default off) writes friendly_fire=1 into the HOST's
// session.ini only. Both games say in CAPS3 that they know the rule (kCap3FriendlyFireRule); the host adds kCap3FriendlyFireOn
// when its key is 1. The guest's game follows the host's bits, never a key of its own ("[ff] friendly fire on|off (the host's
// setting)"; on the guest one info-log line of the game's own when it turns on). Off until the partner's CAPS3 arrive.
//
// With the rule on each game decides for its OWN Sam (the victim's game):
//  - bullets: the partner's replayed rounds that hit our Sam are kept (shot_sync's policy reads BulletsHurt). A player whose
//    "Show my partner's gunfire" is off (shots_sync=0) replays nothing, so no partner bullet can hit her (logged once).
//  - FHIT (ff_melee, default 1 since run 20261208-201606): the attacker's game catches its own Sam's strike on the partner body
//    - in enemy_phit's query lane (its byte-checked sphere / capsule detours: our Sam's melee queries against a capsule at the
//    partner body's root; ephit::SetFfTarget; a real punch lands here, run 20261208-201135) and at enemy_combat's OnHit detour
//    (byte-checked; atomics and fault-free reads only: ecombat::SetFfBody) - punches and kicks, the tackle, a swung or thrown
//    case, a grenade's blast - and sends FHIT (SCN1 type 22, only to a partner whose CAPS3 say the Rule bit; one per attack
//    within 300 ms, at most 3 a second). The victim's game strikes its own Sam with that attack (ecombat::PhitApply: an attack
//    context owned by its partner body, the game's attack query at our Sam's chest keeping only our Sam; the game's own amount):
//    full damage, deaths possible. Not when our Sam is over 4 m from the strike (dodged), down, in a vehicle, carried as the
//    passenger, in a cutscene or a load.
// Vehicles keep their own per-player key (partner_vehicle_damage).
//
// The Fun mode BONK (fun_modes.cpp) uses the same query lane, with this rule on or off: while it is active, our punches and kicks on
// the nearest player's body go to fun::modes::OnOwnPunch, and no FHIT is sent for them.
#pragma once

#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "enemy_combat.hpp"

namespace st::ff {

// Start-up (dllmain, after ecombat::Install): the role and the keys; the "[ff] ..." start line.
void Install(const Config& cfg) noexcept;
// The CAPS3 bits this game sends (scene_sync's CAPS3).
std::uint32_t Caps3() noexcept;
// scene_sync (game thread): the partner's CAPS3 arrived; a new link session (off until the partner's CAPS3 again).
void OnPeerCaps3(std::uint32_t caps3) noexcept;
void OnNewLink() noexcept;
// Any thread: the effective rule (the host's).
bool On() noexcept;
// Any thread (shot_sync's damage policy): the partner's replayed bullets hurt our Sam (the rule, or shots_friendly_fire as a dev
// override in a hidden run or with dev_tools).
bool BulletsHurt() noexcept;
// scene_sync (game thread): a FHIT from the partner (SCN1 type 22, whole message).
void OnFhit(const std::uint8_t* b, std::size_t n) noexcept;
// player_sync (game thread, after ephit::Tick): the capture target, the FHIT sends, the applies and their health watch.
void Tick(const ecombat::TickIn& in, double now) noexcept;
// Any thread (enemy_combat's OnHit detour; atomics only): a hit of our own Sam's on the partner body.
struct Caught {
    std::uint16_t attack = 0;
    std::uint8_t kind = 0;   // ffrules::FhitKind
    std::uint8_t flags = 0;  // ffrules::kFhitLethal
    float amount = -1.0f;
    float pos[3] = {};
    std::uint8_t to = 0xFF;  // whose body: a player's number (BONK), 0xFF the first partner's
};
void NoteCaught(const Caught& c) noexcept;
// BONK (fun_modes.cpp; game thread): one strike on our own Sam with this attack, owned by `owner` (null: nobody), coming along `way`
// (a unit direction on the ground; 0, 0: at his chest). No gate of its own. False: `why`.
bool StrikeSam(std::uint16_t attack, game::Entity* owner, const double (&way)[2], const char** why) noexcept;
// The debug action friendly_fire (docs/debug-actions.md "Friendly fire"; game thread): 0 the status line; hidden runs or dev tools:
// 1 <attack> [owner 1 the partner body | 2 none | 3 our Sam] the apply test on our own Sam (as a received FHIT, no gates but the
// ride's; the health watch after); 2 <0 | 1> the capture probe (every hit on the partner body logged at OnHit for 60 s, the rule
// not needed); 3 <attack> a test FHIT sent to the partner as if our Sam struck its body now (the relay's own send path).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::ff
