// The Fun modes (docs/coop-session.md "Fun modes"; the table in fun_table.hpp, the pure rules in fun_rules.hpp): the shared part.
//
// The host's session.ini says which modes are on (fun_<id>=1 and the mode's options). His game makes a rule of it and sends it to
// every guest (FUN, SCN1 type 23); a guest's own fun_ keys count for nothing. While a mode is on, every game sends its own state
// (STF1: 2 Hz, 30 Hz with the rope) with its events in it. A mode acts only while its gate is open (fun_rules.hpp GateBlock): the
// partner is there under the same rule, and nobody is in a load, a cutscene, a menu and so on here.
//
// Without a fun_ key on the host nothing of this runs: no message, no hook, no log line.
//
// Who does what: this file the rule, the frames, the peers, the gate; fun_modes.cpp the modes without a file of their own;
// tether.cpp the rope's pull (and MOON BOOTS, which lives in the same detour); rope_view.cpp the rope one can see.
#pragma once

#include <cstddef>
#include <cstdint>

#include "fun_rules.hpp"

namespace st {
struct Config;
namespace game {
using Entity = void;  // (game_api.hpp)
}
}  // namespace st

namespace st::fun {

// Built once per frame by player_sync.cpp, after the partner bodies are placed.
struct TickIn {
    game::Entity* sam = nullptr;
    bool sam_ok = false;            // awake, and his place read
    double pos[3] = {};             // his place (feet)
    game::Entity* partner = nullptr;  // the first partner's live body, or nullptr
    bool net = false, host = false;   // a link session's game; it is the host
    double now_ms = 0;              // link::NowMsPrecise
};

// dllmain, after ff::Install: the keys. Then tether::Install, ropeview::Install and modes::Install.
void Install(const Config& cfg) noexcept;
// player_sync (game thread), one call a frame.
void Tick(const TickIn& in) noexcept;
// dllmain, after the per-frame tick faulted: every mode's effect ends and nothing runs again.
void EmergencyStop() noexcept;

// scene_sync (game thread): the host's FUN (the whole message, on a guest); a new link session.
void OnRule(const std::uint8_t* b, std::size_t n) noexcept;
void OnNewLink() noexcept;

// Any thread: the mode is on in the host's rule and its gate is open now.
bool Active(unsigned bit) noexcept;
// Game thread: the rule in effect (modes 0: nothing on).
const Rule& R() noexcept;

// Game thread: another player as this game knows them. `p`: 0 the host, 1..7 the guests.
struct Peer {
    bool fresh = false;         // the newest frame is under our rule and young (fun_rules.hpp FreshMs)
    double age_ms = 1e9;        // of the newest frame
    bool body = false;          // a live body of theirs is on this screen
    game::Entity* entity = nullptr;
    bool placed = false;        // pos holds their place
    double pos[3] = {};         // their feet, as their pose stream has it here
    StfFrame f;
    std::uint32_t gen = 0;      // their link session's generation
};
bool GetPeer(unsigned p, Peer* out) noexcept;  // false: us, or no frame from them yet this session
unsigned Me() noexcept;                        // our own p
std::uint16_t OwnState() noexcept;             // our own Sam's STF1 state bits as the gate read them this frame (0 with no mode on)

// Game thread: an event for the others (`target`: p, or kEveryone), in every frame for 2 s; each of them takes it once. False: no
// rule, a bad event, or 8 are still on their way.
bool PostEvent(EvKind kind, std::uint8_t target, const std::int16_t (&a)[4], std::uint32_t arg) noexcept;

// The debug action fun (docs/debug-actions.md "Fun"): 0 the status line. Hidden runs or dev tools: 1 <bit> <0|1> the mode on or off
// now (the host's rule changes for both; in a solo game a rule of its own, with the gate's partner taken as there); 2 <kind> <target>
// a test event; 3 <percent> <s> our own pace; 4 <bit> <value> the mode's first option (its range counts).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

// ---------------------------------------------------------------- fun_modes.cpp: BONK, OVERCAFFEINATED / MOLASSES, SHARED PAIN
namespace modes {
void Install(const Config& cfg) noexcept;
// Every frame, also with no mode on (a mode whose Active() went false ends its effect here). Must cost nothing then.
void Tick(const TickIn& in) noexcept;
// A partner's event for us, once, while its mode is active.
void OnEvent(unsigned from, const StfEvent& e, const TickIn& in) noexcept;
void Stop() noexcept;  // the emergency stop: put back what is changed
// friendly_fire.cpp (game thread), only while BONK is active. PunchTarget: the player's body nearest to our Sam at `sam`, the first
// partner's being `first` (0 none), and whose it is. OnOwnPunch: our punch or kick landed on that player's body.
std::uintptr_t PunchTarget(std::uintptr_t first, const double (&sam)[3], unsigned* p) noexcept;
void OnOwnPunch(unsigned p, const double (&sam)[3]) noexcept;
// The debug action fun 3: our own player's pace for a while.
bool TestPace(double percent, double seconds, char* msg, std::size_t cap) noexcept;
}  // namespace modes

}  // namespace st::fun
