// The backpack and cargo of the players past the first partner, as still props on their bodies (docs/coop-session.md "More than two
// players: what they carry"). The first partner's gear is partner_gear.hpp's.
//
// Their gear frames (STC1), resource names (STR1), looks (STV1) and the backpack's pose (STK1) come with their presence
// (link::PopExtraRaw). The nearest two whose bodies stand
// here get props by distance and frame cost (extra_gear_rules.hpp), made and checked as the first partner's are (partner_gear.hpp
// StillOf ... StillAdopt) and placed on their bodies by the pose detour (realbody::PublishGear, GearSlotOf). Not drawn: weapons and
// what is held in the hands, the Odradek, the BB pod, the boots' own look.
#pragma once

#include "game_api.hpp"

namespace st {
struct Config;
}

namespace st::extragear {

void Install(const Config& cfg) noexcept;  // dllmain

struct TickIn {
    game::Entity* local = nullptr;
    bool local_active = false;   // our Sam is up
    double sam[3] = {};
    bool hold = false;           // start no load now (a body loads, this game loads, stops or clears its echoes)
    double now_ms = 0;
};
// player_sync ExtraTick (game thread), after the further players' bodies were moved: never reached in a two-player game.
void Tick(const TickIn& in) noexcept;
void EmergencyStop() noexcept;

}  // namespace st::extragear
