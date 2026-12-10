// Friendly visits ("friendly invasion"; docs/coop-session.md "Friendly visits"): a Stranded Together player who allows it
// (session.ini visits=1, a host of a host-held save session) takes one random visitor at a time into its world, with no
// prompt, for visit_len_s; a visitor (visit=1 on a guest in the coop-guest sandbox) searches, joins, gets the per-visit code,
// loads the host's fresh autosave through the late join, lands next to the host, and goes back to its title at the end.
//
// The state machines are pure (visit_rules.hpp, st_visit_rules_tests); this file drives them on the game thread, at 4 Hz:
// the matchmaker (Steam lobbies, steam_lobby.cpp, visit_lobby=1; or the hidden runs' test broker, visit_test_broker=1), the
// link (link::VisitBegin / VisitEnd on the host, link::Retarget / Park on the visitor), VIS1 on channel 6 (INFO, END), and the
// co-op session's hooks (coop::HoldLateJoin, PartnerInWorld, HostSafeBlock, GuestQuitToTitle; the visitor's automatic
// teleport in the late join). Nothing runs with visits=0 and visit=0.
//
// Logs: "[visit] ..." lines (never the per-visit secret or code). Info-log lines for the player (native UI only).
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "visit_rules.hpp"

namespace st::visit {

// dllmain, after link::Start and coop::Install: the keys, the gates ("[visit] ..." start line).
void Install(const Config& cfg) noexcept;
// player_sync's tick (game thread), after coop::Tick.
void Tick(double now) noexcept;
// A visitor game (visit=1 on a guest, the visit not over): the late join's teleport is automatic.
bool VisitorActive() noexcept;
// The visitor's title label ("Looking for someone to visit...", "Joining <name>'s world...", "Visit over"), else nullptr.
const char* TitleLabel() noexcept;
// Any thread: a visit is set up or running on this game (a host between accept and finish; any visitor game): friendly fire is
// forced off (visit_rules.hpp FriendlyFireAllowed).
bool ForceFfOff() noexcept;
// Debug action "Visit" (docs/debug-actions.md): op 0 the status line; op 1 the lobby selftest (steam_lobby.hpp Command 1); op 2 (hidden
// runs, a visitor during a visit) the rule probe: a forged LDG1 spend, lethal HIT, VOWN CLAIM and CUTASK straight to the host, as a
// modified visitor would send them (the host must refuse each); op 3 the host's refusal counts.
bool Command(int op, char* msg, std::size_t cap) noexcept;

// ---- the visit ruleset, enforced on the host (visit_rules.hpp Rule; the second half)
// Any thread: the ruleset applies on this game now: a host from a visitor's accept to the link's next session after the visit's
// finish (the visitor's messages queued before the cut are refused too), a visitor game always.
// Every host-side refusal asks this; false whenever visits=0 and visit=0 (the two-player path is unchanged).
bool RulesOn() noexcept;
// Any thread (the module that refused): counted, one "[visit] host: refused (<rule>): <why>: <detail>" line.
void Refused(Rule rule, const char* detail) noexcept;
// world_share (the host): the visitor's GBUILD was created here as `hid`; BuiltThisVisit: one of hers of this visit (her REMREQ of
// it is taken).
void NoteBuilt(std::uint32_t hid) noexcept;
bool BuiltThisVisit(std::uint32_t hid) noexcept;
// enemy_combat (the host): one of the visitor's hits was applied (the thank-you counts it).
void NoteHitApplied() noexcept;

}  // namespace st::visit
